#include "LlvmCodegen.h"

#include <llvm/BinaryFormat/Dwarf.h>
#include <llvm/IR/DIBuilder.h>
#include <llvm/IR/DebugInfoMetadata.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/Intrinsics.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/LegacyPassManager.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/MC/TargetRegistry.h>
#include <llvm/Passes/PassBuilder.h>
#include <llvm/Support/CodeGen.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Target/TargetMachine.h>
#include <llvm/Target/TargetOptions.h>
#include <llvm/TargetParser/Triple.h>

#include <algorithm>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace awl {

namespace {

void ensure_llvm_targets_initialized() {
  static std::once_flag once;
  std::call_once(once, [] {
    llvm::InitializeNativeTarget();
    llvm::InitializeNativeTargetAsmPrinter();
    llvm::InitializeNativeTargetAsmParser();
  });
}

class LlvmEmitter {
 public:
  LlvmEmitter(llvm::LLVMContext &ctx, llvm::Module &mod,
              const IrModule &ir, const TypeRegistry &types,
              const CodegenOptions &opts)
      : ctx_(ctx), mod_(mod), ir_(ir), types_(types), opts_(opts), builder_(ctx) {}

  bool emit_module() {
    if (opts_.emit_debug_info) {
      init_debug_info();
    }
    declare_runtime_helpers();
    build_struct_types();
    build_class_types();
    build_enum_types();
    declare_functions();
    build_class_descriptors();
    if (!ir_.objc_classes.empty()) {
      predeclare_objc_ivars();
    }
    for (const IrFunction &fn : ir_.functions) {
      if (!fn.is_extern) {
        if (!emit_function(fn)) return false;
      }
    }
    builder_.SetCurrentDebugLocation(llvm::DebugLoc());
    if (!ir_.objc_classes.empty()) {
      emit_objc_class_metadata();
    }
    if (dib_) {
      dib_->finalize();
    }
    return true;
  }

 private:
  void init_debug_info() {
    mod_.addModuleFlag(llvm::Module::Warning, "Dwarf Version", 4);
    mod_.addModuleFlag(llvm::Module::Warning, "Debug Info Version",
                       llvm::DEBUG_METADATA_VERSION);
    dib_ = std::make_unique<llvm::DIBuilder>(mod_);

    std::string fname = opts_.source_filename;
    std::string fdir = opts_.source_directory;
    if (fname.empty() && opts_.source_manager &&
        opts_.source_manager->file_count() > 0) {
      if (const SourceFile *sf = opts_.source_manager->get_file(0)) {
        std::filesystem::path p(sf->path);
        std::error_code ec;
        std::filesystem::path abs_p = std::filesystem::absolute(p, ec);
        if (!ec) p = abs_p;
        fname = p.filename().string();
        fdir = p.parent_path().string();
      }
    }
    if (fname.empty()) fname = "module.awl";
    if (fdir.empty()) {
      std::error_code ec;
      fdir = std::filesystem::current_path(ec).string();
    }
    di_file_ = dib_->createFile(fname, fdir);
    di_cu_ = dib_->createCompileUnit(
        llvm::DISourceLanguageName(static_cast<uint16_t>(llvm::dwarf::DW_LANG_C99)),
        di_file_, "awlc 0.1.0-alpha", opts_.opt_level > 0, "", 0);
  }

  LineColumn resolve_line_col(SourceSpan sp, uint32_t fallback_line = 1) const {
    if (opts_.source_manager && sp.is_valid()) {
      LineColumn lc = opts_.source_manager->line_column(sp.file_id, sp.begin);
      if (opts_.debug_line_offset > 0) {
        lc.line = (lc.line > opts_.debug_line_offset)
                      ? (lc.line - opts_.debug_line_offset)
                      : 1u;
      }
      if (lc.line == 0) lc.line = 1;
      if (lc.column == 0) lc.column = 1;
      return lc;
    }
    return LineColumn{fallback_line > 0 ? fallback_line : 1u, 1u};
  }

  llvm::DIType *lower_di_type(TypeId tid) {
    if (!dib_) return nullptr;
    auto it = di_types_.find(tid);
    if (it != di_types_.end()) return it->second;
    const TypeInfo &ti = types_.info(tid);
    llvm::DIType *res = nullptr;
    switch (ti.kind) {
      case TypeKind::Void:
        res = nullptr;
        break;
      case TypeKind::Bool:
        res = dib_->createBasicType("Bool", 8, llvm::dwarf::DW_ATE_boolean);
        break;
      case TypeKind::Int8:
        res = dib_->createBasicType("Int8", 8, llvm::dwarf::DW_ATE_signed);
        break;
      case TypeKind::Int16:
        res = dib_->createBasicType("Int16", 16, llvm::dwarf::DW_ATE_signed);
        break;
      case TypeKind::Int32:
        res = dib_->createBasicType("Int32", 32, llvm::dwarf::DW_ATE_signed);
        break;
      case TypeKind::Int64:
        res = dib_->createBasicType("Int", 64, llvm::dwarf::DW_ATE_signed);
        break;
      case TypeKind::UInt8:
        res = dib_->createBasicType("UInt8", 8, llvm::dwarf::DW_ATE_unsigned);
        break;
      case TypeKind::UInt16:
        res = dib_->createBasicType("UInt16", 16, llvm::dwarf::DW_ATE_unsigned);
        break;
      case TypeKind::UInt32:
        res = dib_->createBasicType("UInt32", 32, llvm::dwarf::DW_ATE_unsigned);
        break;
      case TypeKind::UInt64:
        res = dib_->createBasicType("UInt", 64, llvm::dwarf::DW_ATE_unsigned);
        break;
      case TypeKind::Float32:
        res = dib_->createBasicType("Float32", 32, llvm::dwarf::DW_ATE_float);
        break;
      case TypeKind::Float64:
        res = dib_->createBasicType("Float64", 64, llvm::dwarf::DW_ATE_float);
        break;
      case TypeKind::RawPtr:
      case TypeKind::ObjCId:
      case TypeKind::Class:
      case TypeKind::Array:
      case TypeKind::TaskGroup:
        res = dib_->createPointerType(nullptr, 64);
        break;
      default: {
        uint64_t bits = static_cast<uint64_t>(std::max<uint32_t>(1, ti.size)) * 8ull;
        res = dib_->createBasicType(types_.format_type(tid), bits,
                                    llvm::dwarf::DW_ATE_unsigned);
        break;
      }
    }
    di_types_[tid] = res;
    return res;
  }
  llvm::Type *lower_type(TypeId tid) {
    const TypeInfo &ti = types_.info(tid);
    switch (ti.kind) {
      case TypeKind::Void: return llvm::Type::getVoidTy(ctx_);
      case TypeKind::Bool: return llvm::Type::getInt1Ty(ctx_);
      case TypeKind::Int8:
      case TypeKind::UInt8: return llvm::Type::getInt8Ty(ctx_);
      case TypeKind::Int16:
      case TypeKind::UInt16: return llvm::Type::getInt16Ty(ctx_);
      case TypeKind::Int32:
      case TypeKind::UInt32: return llvm::Type::getInt32Ty(ctx_);
      case TypeKind::Int64:
      case TypeKind::UInt64: return llvm::Type::getInt64Ty(ctx_);
      case TypeKind::Float32: return llvm::Type::getFloatTy(ctx_);
      case TypeKind::Float64: return llvm::Type::getDoubleTy(ctx_);
      case TypeKind::String: return string_ty_;
      case TypeKind::RawPtr:
      case TypeKind::ObjCId:
      case TypeKind::Class:
      case TypeKind::Array:
      case TypeKind::TaskGroup: return llvm::PointerType::getUnqual(ctx_);
      case TypeKind::Optional:
        if (types_.is_niche_optional(tid)) {
          return llvm::PointerType::getUnqual(ctx_);
        }
        return llvm::StructType::get(ctx_, {llvm::Type::getInt1Ty(ctx_),
                                            lower_type(ti.inner)});
      case TypeKind::Enum: {
        auto it = enum_tys_.find(tid);
        if (it != enum_tys_.end()) return it->second;
        return llvm::Type::getInt32Ty(ctx_);
      }
      case TypeKind::Struct: {
        auto it = struct_tys_.find(tid);
        if (it != struct_tys_.end()) return it->second;
        return llvm::StructType::get(ctx_);
      }
      case TypeKind::Tuple: {
        std::vector<llvm::Type *> elems;
        elems.reserve(ti.fields.size());
        for (const auto &f : ti.fields) elems.push_back(lower_type(f.type));
        return llvm::StructType::get(ctx_, elems);
      }
      case TypeKind::Function:
        return closure_ty_;
      default:
        return llvm::Type::getInt64Ty(ctx_);
    }
  }

  void declare_runtime_helpers() {
    llvm::Type *void_ty = llvm::Type::getVoidTy(ctx_);
    llvm::Type *i32_ty = llvm::Type::getInt32Ty(ctx_);
    llvm::Type *i64_ty = llvm::Type::getInt64Ty(ctx_);
    llvm::Type *f64_ty = llvm::Type::getDoubleTy(ctx_);
    llvm::Type *ptr_ty = llvm::PointerType::getUnqual(ctx_);

    string_ty_ = llvm::StructType::create(ctx_, {ptr_ty, i64_ty}, "awl.String");
    closure_ty_ = llvm::StructType::create(ctx_, {ptr_ty, ptr_ty}, "awl.Closure");
    obj_hdr_ty_ = llvm::StructType::create(ctx_, {ptr_ty, i64_ty}, "awl.ObjectHeader");
    type_desc_ty_ = llvm::StructType::create(
        ctx_, {ptr_ty, i32_ty, i32_ty, ptr_ty, ptr_ty, ptr_ty}, "awl.TypeDescriptor");

    trap_overflow_ = mod_.getOrInsertFunction(
        "awl_trap_overflow", llvm::FunctionType::get(void_ty, false));
    trap_div_zero_ = mod_.getOrInsertFunction(
        "awl_trap_div_zero", llvm::FunctionType::get(void_ty, false));
    trap_shift_ = mod_.getOrInsertFunction(
        "awl_trap_shift", llvm::FunctionType::get(void_ty, false));
    trap_assert_ = mod_.getOrInsertFunction(
        "awl_trap_assert", llvm::FunctionType::get(void_ty, {ptr_ty}, false));
    assert_main_actor_ = mod_.getOrInsertFunction(
        "awl_assert_main_actor", llvm::FunctionType::get(void_ty, false));

    print_i64_ = mod_.getOrInsertFunction(
        "awl_print_i64", llvm::FunctionType::get(void_ty, {i64_ty}, false));
    print_f64_ = mod_.getOrInsertFunction(
        "awl_print_f64", llvm::FunctionType::get(void_ty, {f64_ty}, false));
    print_str_ = mod_.getOrInsertFunction(
        "awl_print_str", llvm::FunctionType::get(void_ty, {ptr_ty, i64_ty}, false));

    alloc_object_ = mod_.getOrInsertFunction(
        "awl_alloc_object", llvm::FunctionType::get(ptr_ty, {ptr_ty}, false));
    retain_fn_ = mod_.getOrInsertFunction(
        "awl_retain", llvm::FunctionType::get(void_ty, {ptr_ty}, false));
    release_fn_ = mod_.getOrInsertFunction(
        "awl_release", llvm::FunctionType::get(void_ty, {ptr_ty}, false));
    weak_assign_fn_ = mod_.getOrInsertFunction(
        "awl_weak_assign", llvm::FunctionType::get(void_ty, {ptr_ty, ptr_ty}, false));
    weak_load_fn_ = mod_.getOrInsertFunction(
        "awl_weak_load_strong", llvm::FunctionType::get(ptr_ty, {ptr_ty}, false));
    weak_destroy_fn_ = mod_.getOrInsertFunction(
        "awl_weak_destroy", llvm::FunctionType::get(void_ty, {ptr_ty}, false));
    vec_new_fn_ = mod_.getOrInsertFunction(
        "awl_vec_new", llvm::FunctionType::get(ptr_ty, {i64_ty, i64_ty, i32_ty}, false));
    vec_count_fn_ = mod_.getOrInsertFunction(
        "awl_vec_count", llvm::FunctionType::get(i64_ty, {ptr_ty}, false));
    vec_push_fn_ = mod_.getOrInsertFunction(
        "awl_vec_push", llvm::FunctionType::get(void_ty, {ptr_ty, ptr_ty}, false));
    vec_elem_ptr_fn_ = mod_.getOrInsertFunction(
        "awl_vec_elem_ptr", llvm::FunctionType::get(ptr_ty, {ptr_ty, i64_ty}, false));
    vec_pop_fn_ = mod_.getOrInsertFunction(
        "awl_vec_pop", llvm::FunctionType::get(void_ty, {ptr_ty, ptr_ty}, false));
    str_concat_fn_ = mod_.getOrInsertFunction(
        "awl_str_concat",
        llvm::FunctionType::get(string_ty_, {ptr_ty, i64_ty, ptr_ty, i64_ty}, false));
    str_from_i64_fn_ = mod_.getOrInsertFunction(
        "awl_str_from_i64", llvm::FunctionType::get(string_ty_, {i64_ty}, false));
    str_from_u64_fn_ = mod_.getOrInsertFunction(
        "awl_str_from_u64", llvm::FunctionType::get(string_ty_, {i64_ty}, false));
    str_from_f64_fn_ = mod_.getOrInsertFunction(
        "awl_str_from_f64", llvm::FunctionType::get(string_ty_, {f64_ty}, false));
    str_from_bool_fn_ = mod_.getOrInsertFunction(
        "awl_str_from_bool", llvm::FunctionType::get(string_ty_, {i32_ty}, false));
    str_eq_fn_ = mod_.getOrInsertFunction(
        "awl_str_eq",
        llvm::FunctionType::get(i32_ty, {ptr_ty, i64_ty, ptr_ty, i64_ty}, false));
    tg_new_fn_ = mod_.getOrInsertFunction(
        "awl_arc_task_group_new", llvm::FunctionType::get(ptr_ty, false));
    tg_add_fn_ = mod_.getOrInsertFunction(
        "awl_arc_task_group_add_closure",
        llvm::FunctionType::get(void_ty, {ptr_ty, ptr_ty, ptr_ty}, false));
    tg_wait_fn_ = mod_.getOrInsertFunction(
        "awl_arc_task_group_wait_all", llvm::FunctionType::get(void_ty, {ptr_ty}, false));
    tg_cancel_fn_ = mod_.getOrInsertFunction(
        "awl_arc_task_group_cancel", llvm::FunctionType::get(void_ty, {ptr_ty}, false));
    tg_is_cancelled_fn_ = mod_.getOrInsertFunction(
        "awl_arc_task_group_is_cancelled", llvm::FunctionType::get(i32_ty, {ptr_ty}, false));
    task_run_i64_fn_ = mod_.getOrInsertFunction(
        "awl_async_run_i64", llvm::FunctionType::get(i64_ty, {ptr_ty, ptr_ty}, false));
  }

  void build_struct_types() {
    for (TypeId tid : ir_.struct_types) {
      struct_tys_[tid] = llvm::StructType::create(ctx_, "awl.struct." + types_.format_type(tid));
    }
    for (TypeId tid : ir_.struct_types) {
      const TypeInfo &ti = types_.info(tid);
      std::vector<llvm::Type *> field_tys;
      field_tys.reserve(ti.fields.size());
      for (const auto &f : ti.fields) field_tys.push_back(lower_type(f.type));
      struct_tys_[tid]->setBody(field_tys, /*isPacked=*/false);
    }
  }

  void build_class_types() {
    for (TypeId tid : ir_.class_types) {
      class_tys_[tid] = llvm::StructType::create(ctx_, "awl.class." + types_.format_type(tid));
    }
    for (TypeId tid : ir_.class_types) {
      const TypeInfo &ti = types_.info(tid);
      std::vector<llvm::Type *> field_tys;
      field_tys.reserve(ti.fields.size() + 1);
      field_tys.push_back(obj_hdr_ty_);
      for (const auto &f : ti.fields) field_tys.push_back(lower_type(f.type));
      class_tys_[tid]->setBody(field_tys, /*isPacked=*/false);
    }
  }

  void build_enum_types() {
    llvm::Type *i32_ty = llvm::Type::getInt32Ty(ctx_);
    for (TypeId tid : ir_.enum_types) {
      const TypeInfo &ti = types_.info(tid);
      if (ti.enum_payload_size == 0) continue;
      uint32_t pa = std::max<uint32_t>(1, ti.enum_payload_align);
      llvm::Type *unit_ty = (pa >= 8)   ? llvm::Type::getInt64Ty(ctx_)
                            : (pa >= 4) ? llvm::Type::getInt32Ty(ctx_)
                            : (pa >= 2) ? llvm::Type::getInt16Ty(ctx_)
                                        : llvm::Type::getInt8Ty(ctx_);
      uint32_t unit_sz = (pa >= 8) ? 8u : (pa >= 4) ? 4u : (pa >= 2) ? 2u : 1u;
      uint32_t count = (ti.enum_payload_size + unit_sz - 1u) / unit_sz;
      llvm::ArrayType *payload_arr = llvm::ArrayType::get(unit_ty, count);
      enum_tys_[tid] = llvm::StructType::create(
          ctx_, {i32_ty, payload_arr}, "awl.enum." + types_.format_type(tid));
    }
  }

  void build_class_descriptors() {
    llvm::Type *i32_ty = llvm::Type::getInt32Ty(ctx_);
    llvm::Type *ptr_ty = llvm::PointerType::getUnqual(ctx_);
    llvm::Constant *null_ptr =
        llvm::ConstantPointerNull::get(llvm::cast<llvm::PointerType>(ptr_ty));

    // Pass 1: create descriptor globals first so super_desc pointers can cross-reference.
    for (TypeId tid : ir_.class_types) {
      std::string cname = types_.format_type(tid);
      auto *desc_gv = new llvm::GlobalVariable(
          mod_, type_desc_ty_, true, llvm::GlobalValue::LinkOnceODRLinkage,
          nullptr, "awl.desc." + cname);
      class_descs_[tid] = desc_gv;
    }

    // Pass 2: emit vtables and fill descriptor initializers.
    for (TypeId tid : ir_.class_types) {
      const TypeInfo &ti = types_.info(tid);
      std::string cname = types_.format_type(tid);
      llvm::Constant *name_arr = llvm::ConstantDataArray::getString(ctx_, cname, true);
      auto *name_gv = new llvm::GlobalVariable(
          mod_, name_arr->getType(), true, llvm::GlobalValue::PrivateLinkage,
          name_arr, "awl.cname." + cname);
      name_gv->setUnnamedAddr(llvm::GlobalValue::UnnamedAddr::Global);

      std::string deinit_sym = "awl_deinit_" + cname;
      llvm::Constant *deinit_ptr = null_ptr;
      auto dit = funcs_.find(deinit_sym);
      if (dit != funcs_.end()) deinit_ptr = dit->second;

      llvm::Constant *super_ptr = null_ptr;
      if (ti.super_type != kInvalidTypeId) {
        auto sit = class_descs_.find(ti.super_type);
        if (sit != class_descs_.end()) super_ptr = sit->second;
      }

      llvm::Constant *vtable_ptr = null_ptr;
      if (!ti.vtable.empty()) {
        std::vector<llvm::Constant *> slots;
        slots.reserve(ti.vtable.size());
        for (const auto &ve : ti.vtable) {
          auto fit = funcs_.find(ve.link_name);
          slots.push_back((fit != funcs_.end()) ? static_cast<llvm::Constant *>(fit->second)
                                                : null_ptr);
        }
        auto *vt_arr_ty = llvm::ArrayType::get(ptr_ty, slots.size());
        auto *vt_gv = new llvm::GlobalVariable(
            mod_, vt_arr_ty, true, llvm::GlobalValue::LinkOnceODRLinkage,
            llvm::ConstantArray::get(vt_arr_ty, slots), "awl.vtable." + cname);
        vtable_ptr = vt_gv;
      }

      uint32_t inst_size = ti.instance_size < 16 ? 16u : ti.instance_size;
      uint32_t inst_align = ti.instance_align < 8 ? 8u : ti.instance_align;
      llvm::Constant *init = llvm::ConstantStruct::get(
          type_desc_ty_,
          {name_gv, llvm::ConstantInt::get(i32_ty, inst_size),
           llvm::ConstantInt::get(i32_ty, inst_align), deinit_ptr,
           super_ptr, vtable_ptr});
      class_descs_[tid]->setInitializer(init);
    }
  }

  void declare_functions() {
    for (const IrFunction &fn : ir_.functions) {
      std::vector<llvm::Type *> ptypes;
      ptypes.reserve(fn.params.size());
      for (const auto &p : fn.params) {
        if (p.ownership == OwnershipMod::Inout) {
          ptypes.push_back(llvm::PointerType::getUnqual(ctx_));
        } else {
          ptypes.push_back(lower_type(p.type));
        }
      }
      if (fn.can_throw) {
        ptypes.push_back(llvm::PointerType::getUnqual(ctx_));
      }
      llvm::Type *rty = lower_type(fn.return_type);
      if (fn.can_throw) {
        llvm::Type *i1_ty = llvm::Type::getInt1Ty(ctx_);
        if (fn.return_type == types_.void_ty()) {
          rty = i1_ty;
        } else {
          llvm::StructType *st = llvm::StructType::get(ctx_, {i1_ty, rty});
          throw_ret_tys_[fn.link_name] = st;
          rty = st;
        }
      }
      std::string sym = (fn.link_name == "main") ? "awl_user_main" : fn.link_name;
      llvm::FunctionType *fty = llvm::FunctionType::get(rty, ptypes, false);
      llvm::Function *lf = llvm::Function::Create(
          fty, llvm::Function::ExternalLinkage, sym, mod_);
      if (!fn.can_throw && fn.return_type == types_.bool_ty()) {
        lf->addRetAttr(llvm::Attribute::ZExt);
      }
      if (has_flag(fn.flags, DeclFlags::NoInline)) {
        lf->addFnAttr(llvm::Attribute::NoInline);
      }
      funcs_[fn.link_name] = lf;

      if (fn.link_name == "main" && !fn.is_extern) {
        emit_c_main_wrapper(lf, fn.return_type);
      }
    }
  }

  static uint64_t ivar_key(TypeId cls_tid, uint32_t field_idx) {
    return (static_cast<uint64_t>(cls_tid) << 32) | static_cast<uint64_t>(field_idx);
  }

  static uint32_t log2_align(uint32_t a) {
    uint32_t r = 0;
    while (a > 1u) {
      a >>= 1u;
      ++r;
    }
    return r;
  }

  void predeclare_objc_ivars() {
    llvm::Type *i32_ty = llvm::Type::getInt32Ty(ctx_);
    for (const ObjcExportedClass &oc : ir_.objc_classes) {
      for (uint32_t idx = 0; idx < oc.ivars.size(); ++idx) {
        const ObjcExportedIvar &iv = oc.ivars[idx];
        auto *gv = new llvm::GlobalVariable(
            mod_, i32_ty, /*isConstant=*/false, llvm::GlobalValue::ExternalLinkage,
            llvm::ConstantInt::get(i32_ty, iv.offset),
            "OBJC_IVAR_$_" + oc.name + "." + iv.name);
        gv->setSection("__DATA, __objc_ivar");
        gv->setAlignment(llvm::Align(4));
        objc_ivar_globals_[ivar_key(oc.class_type, idx)] = gv;
      }
    }
  }

  void emit_objc_class_metadata() {
    llvm::Type *i32_ty = llvm::Type::getInt32Ty(ctx_);
    llvm::Type *ptr_ty = llvm::PointerType::getUnqual(ctx_);
    llvm::Constant *null_ptr =
        llvm::ConstantPointerNull::get(llvm::cast<llvm::PointerType>(ptr_ty));

    // Apple ARM64 Non-Fragile ABI v2 structs (verified against Clang 21.0.0)
    llvm::StructType *class_t = llvm::StructType::create(
        ctx_, {ptr_ty, ptr_ty, ptr_ty, ptr_ty, ptr_ty}, "struct._class_t");
    llvm::StructType *class_ro_t = llvm::StructType::create(
        ctx_,
        {i32_ty, i32_ty, i32_ty, ptr_ty, ptr_ty, ptr_ty, ptr_ty, ptr_ty, ptr_ty, ptr_ty},
        "struct._class_ro_t");
    llvm::StructType *objc_method_t = llvm::StructType::create(
        ctx_, {ptr_ty, ptr_ty, ptr_ty}, "struct._objc_method");
    llvm::StructType *objc_ivar_t = llvm::StructType::create(
        ctx_, {ptr_ty, ptr_ty, ptr_ty, i32_ty, i32_ty}, "struct._ivar_t");

    auto *empty_cache = new llvm::GlobalVariable(
        mod_, ptr_ty, false, llvm::GlobalValue::ExternalLinkage, nullptr,
        "_objc_empty_cache");

    std::unordered_map<std::string, llvm::GlobalVariable *> ext_classes;
    std::unordered_map<std::string, llvm::GlobalVariable *> ext_metaclasses;
    auto get_super_class = [&](const std::string &sname) -> llvm::GlobalVariable * {
      auto it = ext_classes.find(sname);
      if (it != ext_classes.end()) return it->second;
      auto *gv = new llvm::GlobalVariable(
          mod_, class_t, false, llvm::GlobalValue::ExternalLinkage, nullptr,
          "OBJC_CLASS_$_" + sname);
      ext_classes[sname] = gv;
      return gv;
    };
    auto get_super_meta = [&](const std::string &sname) -> llvm::GlobalVariable * {
      auto it = ext_metaclasses.find(sname);
      if (it != ext_metaclasses.end()) return it->second;
      auto *gv = new llvm::GlobalVariable(
          mod_, class_t, false, llvm::GlobalValue::ExternalLinkage, nullptr,
          "OBJC_METACLASS_$_" + sname);
      ext_metaclasses[sname] = gv;
      return gv;
    };

    auto make_objc_cstr = [&](const std::string &text, const char *sec,
                              const std::string &gvname,
                              std::vector<llvm::Constant *> &used) {
      llvm::Constant *arr = llvm::ConstantDataArray::getString(ctx_, text, true);
      auto *gv = new llvm::GlobalVariable(
          mod_, arr->getType(), true, llvm::GlobalValue::PrivateLinkage, arr, gvname);
      gv->setUnnamedAddr(llvm::GlobalValue::UnnamedAddr::Global);
      gv->setSection(sec);
      gv->setAlignment(llvm::Align(1));
      used.push_back(gv);
      return gv;
    };

    std::vector<llvm::Constant *> used_globals;
    std::vector<llvm::Constant *> class_ptrs;

    for (const ObjcExportedClass &oc : ir_.objc_classes) {
      llvm::GlobalVariable *cname_gv = make_objc_cstr(
          oc.name, "__TEXT,__objc_classname,cstring_literals",
          "OBJC_CLASS_NAME_" + oc.name, used_globals);

      // Build IMP thunks `(id self, SEL _cmd, args...) -> ret` calling Awl methods.
      std::vector<llvm::Constant *> method_entries;
      for (const ObjcExportedMethod &m : oc.methods) {
        llvm::Function *awl_impl = funcs_.at(m.impl_link_name);
        std::vector<llvm::Type *> imp_ptypes;
        imp_ptypes.push_back(ptr_ty);  // self
        imp_ptypes.push_back(ptr_ty);  // _cmd
        for (TypeId pt : m.param_types) imp_ptypes.push_back(lower_type(pt));
        llvm::Type *rty = lower_type(m.return_type);
        llvm::FunctionType *imp_fty = llvm::FunctionType::get(rty, imp_ptypes, false);
        llvm::Function *imp_fn = llvm::Function::Create(
            imp_fty, llvm::GlobalValue::InternalLinkage,
            "\01-[" + oc.name + " " + m.selector + "]", mod_);
        if (m.return_type == types_.bool_ty()) {
          imp_fn->addRetAttr(llvm::Attribute::ZExt);
        }
        llvm::BasicBlock *bb = llvm::BasicBlock::Create(ctx_, "entry", imp_fn);
        builder_.SetInsertPoint(bb);
        std::vector<llvm::Value *> call_args;
        call_args.push_back(imp_fn->getArg(0));  // self
        for (unsigned ai = 2; ai < imp_fn->arg_size(); ++ai) {
          call_args.push_back(imp_fn->getArg(ai));
        }
        llvm::Value *rv = builder_.CreateCall(awl_impl, call_args);
        if (m.return_type == types_.void_ty()) builder_.CreateRetVoid();
        else builder_.CreateRet(rv);

        llvm::GlobalVariable *sel_gv = make_objc_cstr(
            m.selector, "__TEXT,__objc_methname,cstring_literals",
            "OBJC_METH_VAR_NAME_" + oc.name + "_" + m.selector, used_globals);
        llvm::GlobalVariable *type_gv = make_objc_cstr(
            m.type_encoding, "__TEXT,__objc_methtype,cstring_literals",
            "OBJC_METH_VAR_TYPE_" + oc.name + "_" + m.selector, used_globals);
        method_entries.push_back(
            llvm::ConstantStruct::get(objc_method_t, {sel_gv, type_gv, imp_fn}));
      }

      llvm::Constant *methods_ptr = null_ptr;
      if (!method_entries.empty()) {
        llvm::ArrayType *marr_ty =
            llvm::ArrayType::get(objc_method_t, method_entries.size());
        llvm::StructType *mlist_ty =
            llvm::StructType::get(ctx_, {i32_ty, i32_ty, marr_ty});
        llvm::Constant *mlist_init = llvm::ConstantStruct::get(
            mlist_ty,
            {llvm::ConstantInt::get(i32_ty, 24),
             llvm::ConstantInt::get(i32_ty, static_cast<uint32_t>(method_entries.size())),
             llvm::ConstantArray::get(marr_ty, method_entries)});
        auto *mlist_gv = new llvm::GlobalVariable(
            mod_, mlist_ty, false, llvm::GlobalValue::InternalLinkage, mlist_init,
            "_OBJC_$_INSTANCE_METHODS_" + oc.name);
        mlist_gv->setSection("__DATA, __objc_const");
        mlist_gv->setAlignment(llvm::Align(8));
        used_globals.push_back(mlist_gv);
        methods_ptr = mlist_gv;
      }

      // Metaclass RO (RO_META | RO_IS_ARC = 129, start=40, size=40)
      llvm::Constant *meta_ro_init = llvm::ConstantStruct::get(
          class_ro_t,
          {llvm::ConstantInt::get(i32_ty, 129), llvm::ConstantInt::get(i32_ty, 40),
           llvm::ConstantInt::get(i32_ty, 40), null_ptr, cname_gv, null_ptr,
           null_ptr, null_ptr, null_ptr, null_ptr});
      auto *meta_ro = new llvm::GlobalVariable(
          mod_, class_ro_t, false, llvm::GlobalValue::InternalLinkage, meta_ro_init,
          "_OBJC_METACLASS_RO_$_" + oc.name);
      meta_ro->setSection("__DATA, __objc_const");
      meta_ro->setAlignment(llvm::Align(8));

      llvm::GlobalVariable *root_meta = get_super_meta("NSObject");
      llvm::GlobalVariable *super_meta = get_super_meta(oc.superclass);
      llvm::Constant *meta_init = llvm::ConstantStruct::get(
          class_t, {root_meta, super_meta, empty_cache, null_ptr, meta_ro});
      auto *meta_gv = new llvm::GlobalVariable(
          mod_, class_t, false, llvm::GlobalValue::ExternalLinkage, meta_init,
          "OBJC_METACLASS_$_" + oc.name);
      meta_gv->setSection("__DATA, __objc_data");
      meta_gv->setAlignment(llvm::Align(8));

      // Build _OBJC_$_INSTANCE_VARIABLES_<Class> for stored @objc ivars.
      llvm::Constant *ivars_ptr = null_ptr;
      if (!oc.ivars.empty()) {
        std::vector<llvm::Constant *> ivar_entries;
        ivar_entries.reserve(oc.ivars.size());
        for (uint32_t idx = 0; idx < oc.ivars.size(); ++idx) {
          const ObjcExportedIvar &iv = oc.ivars[idx];
          llvm::GlobalVariable *ivar_off_gv =
              objc_ivar_globals_.at(ivar_key(oc.class_type, idx));
          used_globals.push_back(ivar_off_gv);
          llvm::GlobalVariable *iname_gv = make_objc_cstr(
              iv.name, "__TEXT,__objc_methname,cstring_literals",
              "OBJC_IVAR_NAME_" + oc.name + "_" + iv.name, used_globals);
          llvm::GlobalVariable *itype_gv = make_objc_cstr(
              iv.type_encoding, "__TEXT,__objc_methtype,cstring_literals",
              "OBJC_IVAR_TYPE_" + oc.name + "_" + iv.name, used_globals);
          ivar_entries.push_back(llvm::ConstantStruct::get(
              objc_ivar_t,
              {ivar_off_gv, iname_gv, itype_gv,
               llvm::ConstantInt::get(i32_ty, log2_align(iv.align)),
               llvm::ConstantInt::get(i32_ty, iv.size)}));
        }
        llvm::ArrayType *iarr_ty =
            llvm::ArrayType::get(objc_ivar_t, ivar_entries.size());
        llvm::StructType *ilist_ty =
            llvm::StructType::get(ctx_, {i32_ty, i32_ty, iarr_ty});
        llvm::Constant *ilist_init = llvm::ConstantStruct::get(
            ilist_ty,
            {llvm::ConstantInt::get(i32_ty, 32),
             llvm::ConstantInt::get(i32_ty, static_cast<uint32_t>(ivar_entries.size())),
             llvm::ConstantArray::get(iarr_ty, ivar_entries)});
        auto *ilist_gv = new llvm::GlobalVariable(
            mod_, ilist_ty, false, llvm::GlobalValue::InternalLinkage, ilist_init,
            "_OBJC_$_INSTANCE_VARIABLES_" + oc.name);
        ilist_gv->setSection("__DATA, __objc_const");
        ilist_gv->setAlignment(llvm::Align(8));
        used_globals.push_back(ilist_gv);
        ivars_ptr = ilist_gv;
      }

      // Class RO (RO_IS_ARC = 128, start=8, size=instance_size, ivars=slot 7)
      llvm::Constant *cls_ro_init = llvm::ConstantStruct::get(
          class_ro_t,
          {llvm::ConstantInt::get(i32_ty, 128),
           llvm::ConstantInt::get(i32_ty, oc.instance_start),
           llvm::ConstantInt::get(i32_ty, oc.instance_size), null_ptr, cname_gv,
           methods_ptr, null_ptr, ivars_ptr, null_ptr, null_ptr});
      auto *cls_ro = new llvm::GlobalVariable(
          mod_, class_ro_t, false, llvm::GlobalValue::InternalLinkage, cls_ro_init,
          "_OBJC_CLASS_RO_$_" + oc.name);
      cls_ro->setSection("__DATA, __objc_const");
      cls_ro->setAlignment(llvm::Align(8));

      llvm::GlobalVariable *super_cls = get_super_class(oc.superclass);
      llvm::Constant *cls_init = llvm::ConstantStruct::get(
          class_t, {meta_gv, super_cls, empty_cache, null_ptr, cls_ro});
      auto *cls_gv = new llvm::GlobalVariable(
          mod_, class_t, false, llvm::GlobalValue::ExternalLinkage, cls_init,
          "OBJC_CLASS_$_" + oc.name);
      cls_gv->setSection("__DATA, __objc_data");
      cls_gv->setAlignment(llvm::Align(8));
      class_ptrs.push_back(cls_gv);
    }

    // __DATA,__objc_classlist
    llvm::ArrayType *clist_ty = llvm::ArrayType::get(ptr_ty, class_ptrs.size());
    auto *clist_gv = new llvm::GlobalVariable(
        mod_, clist_ty, false, llvm::GlobalValue::PrivateLinkage,
        llvm::ConstantArray::get(clist_ty, class_ptrs), "OBJC_LABEL_CLASS_$");
    clist_gv->setSection("__DATA,__objc_classlist,regular,no_dead_strip");
    clist_gv->setAlignment(llvm::Align(8));
    used_globals.push_back(clist_gv);

    // __DATA,__objc_imageinfo (version = 0, flags = 64 [ClassProperties])
    llvm::StructType *img_ty = llvm::StructType::get(ctx_, {i32_ty, i32_ty});
    auto *img_gv = new llvm::GlobalVariable(
        mod_, img_ty, true, llvm::GlobalValue::PrivateLinkage,
        llvm::ConstantStruct::get(img_ty, {llvm::ConstantInt::get(i32_ty, 0),
                                           llvm::ConstantInt::get(i32_ty, 64)}),
        "L_OBJC_IMAGE_INFO");
    img_gv->setSection("__DATA,__objc_imageinfo,regular,no_dead_strip");
    img_gv->setAlignment(llvm::Align(4));
    used_globals.push_back(img_gv);

    // Prevent Mach-O dead stripping of Objective-C runtime metadata
    llvm::ArrayType *used_ty = llvm::ArrayType::get(ptr_ty, used_globals.size());
    auto *used_gv = new llvm::GlobalVariable(
        mod_, used_ty, false, llvm::GlobalValue::AppendingLinkage,
        llvm::ConstantArray::get(used_ty, used_globals), "llvm.compiler.used");
    used_gv->setSection("llvm.metadata");
  }

  void emit_c_main_wrapper(llvm::Function *user_main, TypeId ret_ty) {
    llvm::Type *i32_ty = llvm::Type::getInt32Ty(ctx_);
    llvm::FunctionType *mty = llvm::FunctionType::get(i32_ty, false);
    llvm::Function *cmain = llvm::Function::Create(
        mty, llvm::Function::ExternalLinkage, "main", mod_);
    llvm::BasicBlock *entry = llvm::BasicBlock::Create(ctx_, "entry", cmain);
    builder_.SetInsertPoint(entry);
    if (ret_ty == types_.void_ty()) {
      builder_.CreateCall(user_main);
      builder_.CreateRet(llvm::ConstantInt::get(i32_ty, 0));
    } else if (types_.is_integer(ret_ty)) {
      llvm::Value *rv = builder_.CreateCall(user_main);
      llvm::Value *code = (rv->getType() == i32_ty)
                              ? rv
                              : builder_.CreateIntCast(rv, i32_ty, true);
      builder_.CreateRet(code);
    } else {
      builder_.CreateCall(user_main);
      builder_.CreateRet(llvm::ConstantInt::get(i32_ty, 0));
    }
  }

  llvm::Value *emit_checked_arith(llvm::Function *cur_fn, IrOp op, TypeId ty,
                                  llvm::Value *lhs, llvm::Value *rhs) {
    bool is_signed = types_.is_signed_int(ty);
    llvm::Intrinsic::ID id = llvm::Intrinsic::not_intrinsic;
    if (op == IrOp::AddChecked) {
      id = is_signed ? llvm::Intrinsic::sadd_with_overflow
                     : llvm::Intrinsic::uadd_with_overflow;
    } else if (op == IrOp::SubChecked) {
      id = is_signed ? llvm::Intrinsic::ssub_with_overflow
                     : llvm::Intrinsic::usub_with_overflow;
    } else {
      id = is_signed ? llvm::Intrinsic::smul_with_overflow
                     : llvm::Intrinsic::umul_with_overflow;
    }
    llvm::Function *intr =
        llvm::Intrinsic::getOrInsertDeclaration(&mod_, id, {lhs->getType()});
    llvm::Value *agg = builder_.CreateCall(intr, {lhs, rhs});
    llvm::Value *val = builder_.CreateExtractValue(agg, 0);
    llvm::Value *ovf = builder_.CreateExtractValue(agg, 1);

    llvm::BasicBlock *trap_bb = llvm::BasicBlock::Create(ctx_, "ovf.trap", cur_fn);
    llvm::BasicBlock *cont_bb = llvm::BasicBlock::Create(ctx_, "ovf.ok", cur_fn);
    builder_.CreateCondBr(ovf, trap_bb, cont_bb);

    builder_.SetInsertPoint(trap_bb);
    builder_.CreateCall(trap_overflow_);
    builder_.CreateUnreachable();

    builder_.SetInsertPoint(cont_bb);
    return val;
  }

  llvm::Value *emit_checked_div_rem(llvm::Function *cur_fn, IrOp op, TypeId ty,
                                    llvm::Value *lhs, llvm::Value *rhs) {
    bool is_signed = types_.is_signed_int(ty);
    llvm::Value *zero = llvm::ConstantInt::get(rhs->getType(), 0);
    llvm::Value *bad = builder_.CreateICmpEQ(rhs, zero);
    if (is_signed) {
      uint32_t bits = types_.int_bit_width(ty);
      llvm::APInt min_val = llvm::APInt::getSignedMinValue(bits);
      llvm::Value *is_min =
          builder_.CreateICmpEQ(lhs, llvm::ConstantInt::get(lhs->getType(), min_val));
      llvm::Value *is_neg1 =
          builder_.CreateICmpEQ(rhs, llvm::ConstantInt::getSigned(rhs->getType(), -1));
      bad = builder_.CreateOr(bad, builder_.CreateAnd(is_min, is_neg1));
    }
    llvm::BasicBlock *trap_bb = llvm::BasicBlock::Create(ctx_, "div.trap", cur_fn);
    llvm::BasicBlock *cont_bb = llvm::BasicBlock::Create(ctx_, "div.ok", cur_fn);
    builder_.CreateCondBr(bad, trap_bb, cont_bb);

    builder_.SetInsertPoint(trap_bb);
    builder_.CreateCall(trap_div_zero_);
    builder_.CreateUnreachable();

    builder_.SetInsertPoint(cont_bb);
    if (op == IrOp::DivChecked) {
      return is_signed ? builder_.CreateSDiv(lhs, rhs)
                       : builder_.CreateUDiv(lhs, rhs);
    }
    return is_signed ? builder_.CreateSRem(lhs, rhs)
                     : builder_.CreateURem(lhs, rhs);
  }

  llvm::Value *emit_checked_shift(llvm::Function *cur_fn, IrOp op, TypeId ty,
                                  llvm::Value *lhs, llvm::Value *rhs) {
    uint32_t bits = types_.int_bit_width(ty);
    llvm::Value *limit = llvm::ConstantInt::get(rhs->getType(), bits);
    llvm::Value *bad = builder_.CreateICmpUGE(rhs, limit);
    llvm::BasicBlock *trap_bb = llvm::BasicBlock::Create(ctx_, "sh.trap", cur_fn);
    llvm::BasicBlock *cont_bb = llvm::BasicBlock::Create(ctx_, "sh.ok", cur_fn);
    builder_.CreateCondBr(bad, trap_bb, cont_bb);

    builder_.SetInsertPoint(trap_bb);
    builder_.CreateCall(trap_shift_);
    builder_.CreateUnreachable();

    builder_.SetInsertPoint(cont_bb);
    if (op == IrOp::Shl) return builder_.CreateShl(lhs, rhs);
    return types_.is_signed_int(ty) ? builder_.CreateAShr(lhs, rhs)
                                    : builder_.CreateLShr(lhs, rhs);
  }

  bool emit_function(const IrFunction &fn) {
    llvm::Function *lf = funcs_.at(fn.link_name);
    llvm::DISubprogram *sp = nullptr;
    uint32_t fn_line = 1;
    if (dib_) {
      LineColumn flc = resolve_line_col(fn.span, 1);
      fn_line = flc.line;
      std::vector<llvm::Metadata *> param_md;
      param_md.push_back(lower_di_type(fn.return_type));
      for (const auto &p : fn.params) {
        llvm::DIType *pt = lower_di_type(p.type);
        if (p.ownership == OwnershipMod::Inout) {
          pt = dib_->createPointerType(pt, 64);
        }
        param_md.push_back(pt);
      }
      llvm::DISubroutineType *sty =
          dib_->createSubroutineType(dib_->getOrCreateTypeArray(param_md));
      llvm::DISubprogram::DISPFlags sp_flags = llvm::DISubprogram::SPFlagDefinition;
      if (opts_.opt_level > 0) {
        sp_flags |= llvm::DISubprogram::SPFlagOptimized;
      }
      sp = dib_->createFunction(
          di_file_, fn.name, lf->getName(), di_file_, fn_line, sty, fn_line,
          llvm::DINode::FlagPrototyped, sp_flags);
      lf->setSubprogram(sp);
    }

    std::vector<llvm::BasicBlock *> bbs(fn.blocks.size(), nullptr);
    for (size_t i = 0; i < fn.blocks.size(); ++i) {
      bbs[i] = llvm::BasicBlock::Create(ctx_, fn.blocks[i].name, lf);
    }
    std::vector<llvm::Value *> vals(fn.value_types.size(), nullptr);
    std::unordered_map<ValueId, uint32_t> param_val_to_idx;
    std::vector<bool> param_declared(fn.params.size(), false);

    // Emit reachable blocks in Reverse Post-Order (RPO) so dominators are
    // always lowered before uses regardless of block creation order.
    std::vector<uint8_t> visited(fn.blocks.size(), 0);
    std::vector<size_t> postorder;
    postorder.reserve(fn.blocks.size());
    std::function<void(size_t)> dfs = [&](size_t b) {
      if (b >= fn.blocks.size() || visited[b]) return;
      visited[b] = 1;
      if (!fn.blocks[b].insts.empty()) {
        const IrInst &term = fn.blocks[b].insts.back();
        if (term.op == IrOp::Br) {
          dfs(term.target_bb);
        } else if (term.op == IrOp::CondBr) {
          dfs(term.else_bb);
          dfs(term.target_bb);
        }
      }
      postorder.push_back(b);
    };
    dfs(0);
    std::reverse(postorder.begin(), postorder.end());
    // Erase any unreachable LLVM blocks so LLVM IR stays minimal and valid.
    for (size_t i = 0; i < fn.blocks.size(); ++i) {
      if (!visited[i]) {
        bbs[i]->eraseFromParent();
        bbs[i] = nullptr;
      }
    }

    for (size_t bi : postorder) {
      builder_.SetInsertPoint(bbs[bi]);
      for (const IrInst &inst : fn.blocks[bi].insts) {
        bool is_param_home_store = false;
        if (sp && inst.op == IrOp::Store && inst.operands.size() == 2) {
          auto pit = param_val_to_idx.find(inst.operands[1]);
          if (pit != param_val_to_idx.end() && !param_declared[pit->second]) {
            is_param_home_store = true;
          }
        }
        if (sp) {
          if (inst.op == IrOp::Alloca || inst.op == IrOp::Param ||
              is_param_home_store) {
            // Line 0 keeps parameter homing inside the DWARF prologue so
            // debuggers stop after arguments are stored into stack slots.
            builder_.SetCurrentDebugLocation(llvm::DILocation::get(ctx_, 0, 0, sp));
          } else {
            LineColumn lc = resolve_line_col(inst.span, fn_line);
            builder_.SetCurrentDebugLocation(
                llvm::DILocation::get(ctx_, lc.line, lc.column, sp));
          }
        }
        llvm::Value *res = nullptr;
        switch (inst.op) {
          case IrOp::ConstInt:
            res = llvm::ConstantInt::get(lower_type(inst.type), inst.int_imm,
                                         types_.is_signed_int(inst.type));
            break;
          case IrOp::ConstFloat:
            res = llvm::ConstantFP::get(lower_type(inst.type), inst.float_imm);
            break;
          case IrOp::ConstBool:
            res = llvm::ConstantInt::get(llvm::Type::getInt1Ty(ctx_),
                                         inst.bool_imm ? 1 : 0);
            break;
          case IrOp::ConstString: {
            const std::string &s = ir_.string_literals[inst.aux_index];
            llvm::Value *gptr = builder_.CreateGlobalString(s, "awl.str");
            llvm::Value *len = llvm::ConstantInt::get(
                llvm::Type::getInt64Ty(ctx_), static_cast<uint64_t>(s.size()));
            llvm::Value *agg = llvm::PoisonValue::get(string_ty_);
            agg = builder_.CreateInsertValue(agg, gptr, 0);
            res = builder_.CreateInsertValue(agg, len, 1);
            break;
          }
          case IrOp::ConstNull: {
            llvm::Type *lty = lower_type(inst.type);
            if (lty->isPointerTy()) {
              res = llvm::ConstantPointerNull::get(llvm::cast<llvm::PointerType>(lty));
            } else {
              res = llvm::ConstantAggregateZero::get(lty);
            }
            break;
          }
          case IrOp::Param:
            res = lf->getArg(inst.aux_index);
            break;
          case IrOp::Alloca: {
            llvm::IRBuilder<> entry_b(&lf->getEntryBlock(),
                                      lf->getEntryBlock().begin());
            res = entry_b.CreateAlloca(lower_type(inst.type));
            break;
          }
          case IrOp::Load:
            res = builder_.CreateLoad(lower_type(inst.type), vals[inst.operands[0]]);
            break;
          case IrOp::Store:
            builder_.CreateStore(vals[inst.operands[1]], vals[inst.operands[0]]);
            break;
          case IrOp::FieldPtr: {
            TypeId base_ty = fn.value_types[inst.operands[0]];
            llvm::Type *sty = lower_type(base_ty);
            res = builder_.CreateStructGEP(sty, vals[inst.operands[0]], inst.aux_index);
            break;
          }
          case IrOp::AllocObject:
            res = builder_.CreateCall(alloc_object_, {class_descs_.at(inst.type)});
            break;
          case IrOp::ClassFieldPtr: {
            TypeId base_ty = fn.value_types[inst.operands[0]];
            if (types_.info(base_ty).is_objc) {
              auto iv_it = objc_ivar_globals_.find(ivar_key(base_ty, inst.aux_index));
              if (iv_it != objc_ivar_globals_.end()) {
                llvm::Value *off32 = builder_.CreateLoad(
                    llvm::Type::getInt32Ty(ctx_), iv_it->second);
                llvm::Value *off64 = builder_.CreateSExt(
                    off32, llvm::Type::getInt64Ty(ctx_));
                res = builder_.CreateInBoundsGEP(
                    llvm::Type::getInt8Ty(ctx_), vals[inst.operands[0]], off64);
                break;
              }
            }
            res = builder_.CreateStructGEP(class_tys_.at(base_ty),
                                           vals[inst.operands[0]],
                                           inst.aux_index + 1);
            break;
          }
          case IrOp::IsNotNull: {
            llvm::Value *ov = vals[inst.operands[0]];
            if (ov->getType()->isStructTy()) {
              res = builder_.CreateExtractValue(ov, 0);
            } else {
              res = builder_.CreateIsNotNull(ov);
            }
            break;
          }
          case IrOp::WrapNiche: {
            llvm::Type *lty = lower_type(inst.type);
            if (lty->isStructTy()) {
              llvm::Value *agg = llvm::UndefValue::get(lty);
              agg = builder_.CreateInsertValue(agg, llvm::ConstantInt::getTrue(ctx_), 0);
              res = builder_.CreateInsertValue(agg, vals[inst.operands[0]], 1);
            } else {
              res = vals[inst.operands[0]];
            }
            break;
          }
          case IrOp::UnwrapNiche: {
            llvm::Value *ov = vals[inst.operands[0]];
            if (ov->getType()->isStructTy()) {
              res = builder_.CreateExtractValue(ov, 1);
            } else {
              res = ov;
            }
            break;
          }
          case IrOp::AddChecked:
          case IrOp::SubChecked:
          case IrOp::MulChecked:
            res = emit_checked_arith(lf, inst.op, inst.type,
                                     vals[inst.operands[0]], vals[inst.operands[1]]);
            break;
          case IrOp::DivChecked:
          case IrOp::RemChecked:
            res = emit_checked_div_rem(lf, inst.op, inst.type,
                                       vals[inst.operands[0]], vals[inst.operands[1]]);
            break;
          case IrOp::AddWrap:
            res = builder_.CreateAdd(vals[inst.operands[0]], vals[inst.operands[1]]);
            break;
          case IrOp::SubWrap:
            res = builder_.CreateSub(vals[inst.operands[0]], vals[inst.operands[1]]);
            break;
          case IrOp::MulWrap:
            res = builder_.CreateMul(vals[inst.operands[0]], vals[inst.operands[1]]);
            break;
          case IrOp::FAdd:
            res = builder_.CreateFAdd(vals[inst.operands[0]], vals[inst.operands[1]]);
            break;
          case IrOp::FSub:
            res = builder_.CreateFSub(vals[inst.operands[0]], vals[inst.operands[1]]);
            break;
          case IrOp::FMul:
            res = builder_.CreateFMul(vals[inst.operands[0]], vals[inst.operands[1]]);
            break;
          case IrOp::FDiv:
            res = builder_.CreateFDiv(vals[inst.operands[0]], vals[inst.operands[1]]);
            break;
          case IrOp::Neg:
            res = types_.is_float(inst.type)
                      ? builder_.CreateFNeg(vals[inst.operands[0]])
                      : emit_checked_arith(
                            lf, IrOp::SubChecked, inst.type,
                            llvm::ConstantInt::get(lower_type(inst.type), 0),
                            vals[inst.operands[0]]);
            break;
          case IrOp::LogNot:
            res = builder_.CreateNot(vals[inst.operands[0]]);
            break;
          case IrOp::BitNot:
            res = builder_.CreateNot(vals[inst.operands[0]]);
            break;
          case IrOp::BitAnd:
            res = builder_.CreateAnd(vals[inst.operands[0]], vals[inst.operands[1]]);
            break;
          case IrOp::BitOr:
            res = builder_.CreateOr(vals[inst.operands[0]], vals[inst.operands[1]]);
            break;
          case IrOp::BitXor:
            res = builder_.CreateXor(vals[inst.operands[0]], vals[inst.operands[1]]);
            break;
          case IrOp::Shl:
          case IrOp::Shr:
            res = emit_checked_shift(lf, inst.op, inst.type,
                                     vals[inst.operands[0]], vals[inst.operands[1]]);
            break;
          case IrOp::CmpEq:
          case IrOp::CmpNe:
          case IrOp::CmpLt:
          case IrOp::CmpLe:
          case IrOp::CmpGt:
          case IrOp::CmpGe: {
            TypeId op_ty = fn.value_types[inst.operands[0]];
            llvm::Value *a = vals[inst.operands[0]];
            llvm::Value *b = vals[inst.operands[1]];
            if (types_.info(op_ty).kind == TypeKind::Optional &&
                !types_.is_niche_optional(op_ty)) {
              llvm::Value *t1 = builder_.CreateExtractValue(a, 0);
              llvm::Value *t2 = builder_.CreateExtractValue(b, 0);
              llvm::Value *same_tag = builder_.CreateICmpEQ(t1, t2);
              llvm::Value *both_nil =
                  builder_.CreateAnd(builder_.CreateNot(t1), builder_.CreateNot(t2));
              llvm::Value *p1 = builder_.CreateExtractValue(a, 1);
              llvm::Value *p2 = builder_.CreateExtractValue(b, 1);
              TypeId inner_ty = types_.info(op_ty).inner;
              llvm::Value *same_val = nullptr;
              if (types_.is_float(inner_ty)) {
                same_val = builder_.CreateFCmpOEQ(p1, p2);
              } else if (p1->getType()->isIntOrPtrTy()) {
                same_val = builder_.CreateICmpEQ(p1, p2);
              } else {
                same_val = llvm::ConstantInt::getTrue(ctx_);
              }
              llvm::Value *eq =
                  builder_.CreateOr(both_nil, builder_.CreateAnd(same_tag, same_val));
              res = (inst.op == IrOp::CmpEq) ? eq : builder_.CreateNot(eq);
            } else if (types_.is_float(op_ty)) {
              switch (inst.op) {
                case IrOp::CmpEq: res = builder_.CreateFCmpOEQ(a, b); break;
                case IrOp::CmpNe: res = builder_.CreateFCmpUNE(a, b); break;
                case IrOp::CmpLt: res = builder_.CreateFCmpOLT(a, b); break;
                case IrOp::CmpLe: res = builder_.CreateFCmpOLE(a, b); break;
                case IrOp::CmpGt: res = builder_.CreateFCmpOGT(a, b); break;
                case IrOp::CmpGe: res = builder_.CreateFCmpOGE(a, b); break;
                default: break;
              }
            } else {
              bool sg = types_.is_signed_int(op_ty);
              switch (inst.op) {
                case IrOp::CmpEq: res = builder_.CreateICmpEQ(a, b); break;
                case IrOp::CmpNe: res = builder_.CreateICmpNE(a, b); break;
                case IrOp::CmpLt: res = sg ? builder_.CreateICmpSLT(a, b) : builder_.CreateICmpULT(a, b); break;
                case IrOp::CmpLe: res = sg ? builder_.CreateICmpSLE(a, b) : builder_.CreateICmpULE(a, b); break;
                case IrOp::CmpGt: res = sg ? builder_.CreateICmpSGT(a, b) : builder_.CreateICmpUGT(a, b); break;
                case IrOp::CmpGe: res = sg ? builder_.CreateICmpSGE(a, b) : builder_.CreateICmpUGE(a, b); break;
                default: break;
              }
            }
            break;
          }
          case IrOp::Cast: {
            TypeId src_ty = fn.value_types[inst.operands[0]];
            TypeId dst_ty = inst.type;
            llvm::Value *v = vals[inst.operands[0]];
            llvm::Type *dt = lower_type(dst_ty);
            if (src_ty == dst_ty) {
              res = v;
            } else if (types_.is_integer(src_ty) && types_.is_integer(dst_ty)) {
              res = builder_.CreateIntCast(v, dt, types_.is_signed_int(src_ty));
            } else if (src_ty == types_.bool_ty() && types_.is_integer(dst_ty)) {
              res = builder_.CreateZExt(v, dt);
            } else if (types_.is_integer(src_ty) && types_.is_float(dst_ty)) {
              res = types_.is_signed_int(src_ty) ? builder_.CreateSIToFP(v, dt)
                                                 : builder_.CreateUIToFP(v, dt);
            } else if (types_.is_float(src_ty) && types_.is_integer(dst_ty)) {
              res = types_.is_signed_int(dst_ty) ? builder_.CreateFPToSI(v, dt)
                                                 : builder_.CreateFPToUI(v, dt);
            } else if (types_.is_float(src_ty) && types_.is_float(dst_ty)) {
              res = builder_.CreateFPCast(v, dt);
            } else {
              res = v;
            }
            break;
          }
          case IrOp::MoveVal:
            res = vals[inst.operands[0]];
            break;
          case IrOp::StructInit: {
            llvm::Type *sty = lower_type(inst.type);
            llvm::Value *agg = llvm::PoisonValue::get(sty);
            for (unsigned idx = 0; idx < inst.operands.size(); ++idx) {
              agg = builder_.CreateInsertValue(agg, vals[inst.operands[idx]], idx);
            }
            res = agg;
            break;
          }
          case IrOp::StructExtract:
            res = builder_.CreateExtractValue(vals[inst.operands[0]], inst.aux_index);
            break;
          case IrOp::EnumInit: {
            const TypeInfo &eti = types_.info(inst.type);
            if (eti.enum_payload_size == 0) {
              res = llvm::ConstantInt::get(llvm::Type::getInt32Ty(ctx_), inst.aux_index);
            } else {
              llvm::StructType *ety = enum_tys_.at(inst.type);
              llvm::IRBuilder<> eb(&lf->getEntryBlock(), lf->getEntryBlock().begin());
              llvm::AllocaInst *tmp = eb.CreateAlloca(ety, nullptr, "enum.tmp");
              llvm::Value *tag_ptr = builder_.CreateStructGEP(ety, tmp, 0);
              builder_.CreateStore(
                  llvm::ConstantInt::get(llvm::Type::getInt32Ty(ctx_), inst.aux_index),
                  tag_ptr);
              if (!inst.operands.empty()) {
                llvm::Value *pay_ptr = builder_.CreateStructGEP(ety, tmp, 1);
                const auto &var = eti.variants[inst.aux_index];
                llvm::Type *i8_ty = llvm::Type::getInt8Ty(ctx_);
                for (size_t pi = 0; pi < inst.operands.size(); ++pi) {
                  llvm::Value *fptr = builder_.CreateConstInBoundsGEP1_32(
                      i8_ty, pay_ptr, var.payload_offsets[pi]);
                  builder_.CreateStore(vals[inst.operands[pi]], fptr);
                }
              }
              res = builder_.CreateLoad(ety, tmp);
            }
            break;
          }
          case IrOp::EnumTag: {
            TypeId etid = fn.value_types[inst.operands[0]];
            if (types_.info(etid).enum_payload_size == 0) {
              res = vals[inst.operands[0]];
            } else {
              res = builder_.CreateExtractValue(vals[inst.operands[0]], 0);
            }
            break;
          }
          case IrOp::EnumPayload: {
            TypeId etid = fn.value_types[inst.operands[0]];
            const TypeInfo &eti = types_.info(etid);
            uint32_t tag = inst.aux_index >> 16;
            uint32_t fidx = inst.aux_index & 0xFFFFu;
            llvm::StructType *ety = enum_tys_.at(etid);
            llvm::IRBuilder<> eb(&lf->getEntryBlock(), lf->getEntryBlock().begin());
            llvm::AllocaInst *tmp = eb.CreateAlloca(ety, nullptr, "enum.ext");
            builder_.CreateStore(vals[inst.operands[0]], tmp);
            llvm::Value *pay_ptr = builder_.CreateStructGEP(ety, tmp, 1);
            llvm::Value *fptr = builder_.CreateConstInBoundsGEP1_32(
                llvm::Type::getInt8Ty(ctx_), pay_ptr,
                eti.variants[tag].payload_offsets[fidx]);
            res = builder_.CreateLoad(lower_type(inst.type), fptr);
            break;
          }
          case IrOp::CallDirect:
          case IrOp::CallExtern: {
            llvm::Function *callee = funcs_.at(inst.callee_name);
            std::vector<llvm::Value *> args;
            args.reserve(inst.operands.size());
            for (ValueId oid : inst.operands) args.push_back(vals[oid]);
            res = builder_.CreateCall(callee, args);
            break;
          }
          case IrOp::CallThrowing: {
            llvm::Function *callee = funcs_.at(inst.callee_name);
            bool has_ret = (inst.aux_index != 0);
            llvm::Value *err_slot = vals[inst.operands[0]];
            llvm::Value *ret_slot = has_ret ? vals[inst.operands[1]] : nullptr;
            size_t arg_start = has_ret ? 2 : 1;
            std::vector<llvm::Value *> args;
            args.reserve(inst.operands.size() - arg_start + 1);
            for (size_t ai = arg_start; ai < inst.operands.size(); ++ai) {
              args.push_back(vals[inst.operands[ai]]);
            }
            args.push_back(err_slot);
            llvm::Value *call_res = builder_.CreateCall(callee, args);
            if (has_ret) {
              llvm::Value *is_err = builder_.CreateExtractValue(call_res, 0);
              llvm::Value *rv = builder_.CreateExtractValue(call_res, 1);
              builder_.CreateStore(rv, ret_slot);
              res = is_err;
            } else {
              res = call_res;
            }
            break;
          }
          case IrOp::CallVirtual: {
            llvm::Type *ptr_ty = llvm::PointerType::getUnqual(ctx_);
            llvm::Value *self_ptr = vals[inst.operands[0]];
            llvm::Value *desc_slot = builder_.CreateStructGEP(obj_hdr_ty_, self_ptr, 0);
            llvm::Value *desc_ptr = builder_.CreateLoad(ptr_ty, desc_slot);
            llvm::Value *vt_slot = builder_.CreateStructGEP(type_desc_ty_, desc_ptr, 5);
            llvm::Value *vt_ptr = builder_.CreateLoad(ptr_ty, vt_slot);
            llvm::Value *fn_slot = builder_.CreateConstInBoundsGEP1_32(
                ptr_ty, vt_ptr, inst.aux_index);
            llvm::Value *fn_ptr = builder_.CreateLoad(ptr_ty, fn_slot);
            std::vector<llvm::Type *> ptys;
            std::vector<llvm::Value *> args;
            ptys.reserve(inst.operands.size());
            args.reserve(inst.operands.size());
            for (ValueId opv : inst.operands) {
              llvm::Value *av = vals[opv];
              ptys.push_back(av->getType());
              args.push_back(av);
            }
            llvm::FunctionType *fty =
                llvm::FunctionType::get(lower_type(inst.type), ptys, false);
            llvm::Value *call_v = builder_.CreateCall(fty, fn_ptr, args);
            if (inst.result != kInvalidValue) res = call_v;
            break;
          }
          case IrOp::MakeClosure: {
            llvm::Function *callee = funcs_.at(inst.callee_name);
            llvm::Value *agg = llvm::PoisonValue::get(closure_ty_);
            agg = builder_.CreateInsertValue(agg, callee, 0);
            res = builder_.CreateInsertValue(agg, vals[inst.operands[0]], 1);
            break;
          }
          case IrOp::CallIndirect: {
            llvm::Value *clos = vals[inst.operands[0]];
            llvm::Value *fn_ptr = builder_.CreateExtractValue(clos, 0);
            llvm::Value *env_ptr = builder_.CreateExtractValue(clos, 1);
            std::vector<llvm::Type *> ptys;
            std::vector<llvm::Value *> args;
            ptys.push_back(llvm::PointerType::getUnqual(ctx_));
            args.push_back(env_ptr);
            for (size_t ai = 1; ai < inst.operands.size(); ++ai) {
              llvm::Value *av = vals[inst.operands[ai]];
              ptys.push_back(av->getType());
              args.push_back(av);
            }
            llvm::FunctionType *fty =
                llvm::FunctionType::get(lower_type(inst.type), ptys, false);
            llvm::Value *call_v = builder_.CreateCall(fty, fn_ptr, args);
            if (inst.result != kInvalidValue) res = call_v;
            break;
          }
          case IrOp::PrintInt:
            builder_.CreateCall(print_i64_, {vals[inst.operands[0]]});
            break;
          case IrOp::PrintFloat:
            builder_.CreateCall(print_f64_, {vals[inst.operands[0]]});
            break;
          case IrOp::PrintStr: {
            llvm::Value *sv = vals[inst.operands[0]];
            llvm::Value *ptr = builder_.CreateExtractValue(sv, 0);
            llvm::Value *len = builder_.CreateExtractValue(sv, 1);
            builder_.CreateCall(print_str_, {ptr, len});
            break;
          }
          case IrOp::StringPtr:
            res = builder_.CreateExtractValue(vals[inst.operands[0]], 0);
            break;
          case IrOp::StringLen:
            res = builder_.CreateExtractValue(vals[inst.operands[0]], 1);
            break;
          case IrOp::StrConcat: {
            llvm::Value *s1 = vals[inst.operands[0]];
            llvm::Value *s2 = vals[inst.operands[1]];
            res = builder_.CreateCall(
                str_concat_fn_,
                {builder_.CreateExtractValue(s1, 0), builder_.CreateExtractValue(s1, 1),
                 builder_.CreateExtractValue(s2, 0), builder_.CreateExtractValue(s2, 1)});
            break;
          }
          case IrOp::StrFromVal: {
            TypeId src_ty = fn.value_types[inst.operands[0]];
            llvm::Value *v = vals[inst.operands[0]];
            if (src_ty == types_.bool_ty()) {
              llvm::Value *v32 = builder_.CreateZExt(v, llvm::Type::getInt32Ty(ctx_));
              res = builder_.CreateCall(str_from_bool_fn_, {v32});
            } else if (types_.is_float(src_ty)) {
              llvm::Value *d = (v->getType()->isFloatTy())
                                   ? builder_.CreateFPExt(v, llvm::Type::getDoubleTy(ctx_))
                                   : v;
              res = builder_.CreateCall(str_from_f64_fn_, {d});
            } else if (types_.is_unsigned_int(src_ty)) {
              llvm::Value *u64 = builder_.CreateZExtOrTrunc(v, llvm::Type::getInt64Ty(ctx_));
              res = builder_.CreateCall(str_from_u64_fn_, {u64});
            } else {
              llvm::Value *s64 = builder_.CreateSExtOrTrunc(v, llvm::Type::getInt64Ty(ctx_));
              res = builder_.CreateCall(str_from_i64_fn_, {s64});
            }
            break;
          }
          case IrOp::StrEq: {
            llvm::Value *s1 = vals[inst.operands[0]];
            llvm::Value *s2 = vals[inst.operands[1]];
            llvm::Value *eq32 = builder_.CreateCall(
                str_eq_fn_,
                {builder_.CreateExtractValue(s1, 0), builder_.CreateExtractValue(s1, 1),
                 builder_.CreateExtractValue(s2, 0), builder_.CreateExtractValue(s2, 1)});
            res = builder_.CreateICmpNE(
                eq32, llvm::ConstantInt::get(llvm::Type::getInt32Ty(ctx_), 0));
            break;
          }
          case IrOp::ArrayNew: {
            llvm::Type *i64_ty = llvm::Type::getInt64Ty(ctx_);
            llvm::Type *i32_ty = llvm::Type::getInt32Ty(ctx_);
            res = builder_.CreateCall(
                vec_new_fn_,
                {llvm::ConstantInt::get(i64_ty, inst.aux_index), vals[inst.operands[0]],
                 llvm::ConstantInt::get(i32_ty, static_cast<uint32_t>(inst.int_imm))});
            break;
          }
          case IrOp::ArrayCount:
            res = builder_.CreateCall(vec_count_fn_, {vals[inst.operands[0]]});
            break;
          case IrOp::ArrayPush: {
            llvm::Type *ety = lower_type(inst.type);
            llvm::IRBuilder<> eb(&lf->getEntryBlock(), lf->getEntryBlock().begin());
            llvm::Value *tmp = eb.CreateAlloca(ety);
            builder_.CreateStore(vals[inst.operands[1]], tmp);
            builder_.CreateCall(vec_push_fn_, {vals[inst.operands[0]], tmp});
            break;
          }
          case IrOp::ArrayElemPtr:
            res = builder_.CreateCall(vec_elem_ptr_fn_,
                                      {vals[inst.operands[0]], vals[inst.operands[1]]});
            break;
          case IrOp::ArrayPop: {
            llvm::Type *ety = lower_type(inst.type);
            llvm::IRBuilder<> eb(&lf->getEntryBlock(), lf->getEntryBlock().begin());
            llvm::Value *tmp = eb.CreateAlloca(ety);
            builder_.CreateCall(vec_pop_fn_, {vals[inst.operands[0]], tmp});
            res = builder_.CreateLoad(ety, tmp);
            break;
          }
          case IrOp::TaskGroupNew:
            res = builder_.CreateCall(tg_new_fn_);
            break;
          case IrOp::TaskGroupAdd: {
            llvm::Value *clos = vals[inst.operands[1]];
            llvm::Value *fn_p = builder_.CreateExtractValue(clos, 0);
            llvm::Value *env_p = builder_.CreateExtractValue(clos, 1);
            builder_.CreateCall(tg_add_fn_, {vals[inst.operands[0]], fn_p, env_p});
            break;
          }
          case IrOp::TaskGroupWait:
            builder_.CreateCall(tg_wait_fn_, {vals[inst.operands[0]]});
            break;
          case IrOp::TaskGroupCancel:
            builder_.CreateCall(tg_cancel_fn_, {vals[inst.operands[0]]});
            break;
          case IrOp::TaskGroupIsCancelled: {
            llvm::Value *c32 =
                builder_.CreateCall(tg_is_cancelled_fn_, {vals[inst.operands[0]]});
            res = builder_.CreateICmpNE(
                c32, llvm::ConstantInt::get(llvm::Type::getInt32Ty(ctx_), 0));
            break;
          }
          case IrOp::TaskRun: {
            llvm::Value *clos = vals[inst.operands[0]];
            llvm::Value *fn_p = builder_.CreateExtractValue(clos, 0);
            llvm::Value *env_p = builder_.CreateExtractValue(clos, 1);
            res = builder_.CreateCall(task_run_i64_fn_, {fn_p, env_p});
            break;
          }
          case IrOp::AssertCheck: {
            llvm::BasicBlock *trap_bb = llvm::BasicBlock::Create(ctx_, "assert.fail", lf);
            llvm::BasicBlock *ok_bb = llvm::BasicBlock::Create(ctx_, "assert.ok", lf);
            builder_.CreateCondBr(vals[inst.operands[0]], ok_bb, trap_bb);
            builder_.SetInsertPoint(trap_bb);
            llvm::Value *msg = builder_.CreateGlobalString("assert", "awl.assert");
            builder_.CreateCall(trap_assert_, {msg});
            builder_.CreateUnreachable();
            builder_.SetInsertPoint(ok_bb);
            break;
          }
          case IrOp::AssertMainActor:
            builder_.CreateCall(assert_main_actor_);
            break;
          case IrOp::Retain: {
            llvm::Value *v = vals[inst.operands[0]];
            if (types_.info(fn.value_types[inst.operands[0]]).kind == TypeKind::Function) {
              v = builder_.CreateExtractValue(v, 1);
            }
            builder_.CreateCall(retain_fn_, {v});
            break;
          }
          case IrOp::Release: {
            llvm::Value *v = vals[inst.operands[0]];
            if (types_.info(fn.value_types[inst.operands[0]]).kind == TypeKind::Function) {
              v = builder_.CreateExtractValue(v, 1);
            }
            builder_.CreateCall(release_fn_, {v});
            break;
          }
          case IrOp::WeakStore:
            builder_.CreateCall(weak_assign_fn_,
                                {vals[inst.operands[0]], vals[inst.operands[1]]});
            break;
          case IrOp::WeakLoad:
            res = builder_.CreateCall(weak_load_fn_, {vals[inst.operands[0]]});
            break;
          case IrOp::WeakDestroy:
            builder_.CreateCall(weak_destroy_fn_, {vals[inst.operands[0]]});
            break;
          case IrOp::ContractReq:
          case IrOp::ContractEns:
          case IrOp::AssumeAxiom:
          case IrOp::BorrowBegin:
          case IrOp::BorrowEnd:
          case IrOp::Drop:
            break;
          case IrOp::Ret:
            if (fn.can_throw) {
              llvm::Value *ok_flag = llvm::ConstantInt::getFalse(ctx_);
              if (fn.return_type == types_.void_ty()) {
                builder_.CreateRet(ok_flag);
              } else {
                llvm::StructType *st = throw_ret_tys_.at(fn.link_name);
                llvm::Value *agg = llvm::PoisonValue::get(st);
                agg = builder_.CreateInsertValue(agg, ok_flag, 0);
                agg = builder_.CreateInsertValue(agg, vals[inst.operands[0]], 1);
                builder_.CreateRet(agg);
              }
            } else if (inst.operands.empty()) {
              builder_.CreateRetVoid();
            } else {
              builder_.CreateRet(vals[inst.operands[0]]);
            }
            break;
          case IrOp::RetErr: {
            llvm::Value *err_out =
                lf->getArg(static_cast<unsigned>(lf->arg_size() - 1));
            builder_.CreateStore(vals[inst.operands[0]], err_out);
            llvm::Value *err_flag = llvm::ConstantInt::getTrue(ctx_);
            if (fn.return_type == types_.void_ty()) {
              builder_.CreateRet(err_flag);
            } else {
              llvm::StructType *st = throw_ret_tys_.at(fn.link_name);
              llvm::Value *agg = llvm::PoisonValue::get(st);
              agg = builder_.CreateInsertValue(agg, err_flag, 0);
              builder_.CreateRet(agg);
            }
            break;
          }
          case IrOp::Br:
            builder_.CreateBr(bbs[inst.target_bb]);
            break;
          case IrOp::CondBr:
            builder_.CreateCondBr(vals[inst.operands[0]], bbs[inst.target_bb],
                                  bbs[inst.else_bb]);
            break;
          case IrOp::Unreachable:
            builder_.CreateUnreachable();
            break;
        }
        if (inst.result != kInvalidValue) vals[inst.result] = res;
        if (sp && inst.op == IrOp::Param && inst.result != kInvalidValue &&
            inst.aux_index < fn.params.size()) {
          param_val_to_idx[inst.result] = inst.aux_index;
        } else if (sp && inst.op == IrOp::Store && inst.operands.size() == 2) {
          auto pit = param_val_to_idx.find(inst.operands[1]);
          if (pit != param_val_to_idx.end() && !param_declared[pit->second]) {
            uint32_t pidx = pit->second;
            param_declared[pidx] = true;
            llvm::DIType *pty = lower_di_type(fn.params[pidx].type);
            if (pty) {
              llvm::DILocalVariable *dv = dib_->createParameterVariable(
                  sp, fn.params[pidx].name, pidx + 1, di_file_, fn_line, pty, true);
              dib_->insertDeclare(
                  vals[inst.operands[0]], dv, dib_->createExpression(),
                  llvm::DILocation::get(ctx_, fn_line, 1, sp),
                  builder_.GetInsertBlock());
            }
          }
        }
      }
    }
    builder_.SetCurrentDebugLocation(llvm::DebugLoc());
    return true;
  }

  llvm::LLVMContext &ctx_;
  llvm::Module &mod_;
  const IrModule &ir_;
  const TypeRegistry &types_;
  const CodegenOptions &opts_;
  llvm::IRBuilder<> builder_;

  std::unique_ptr<llvm::DIBuilder> dib_;
  llvm::DIFile *di_file_ = nullptr;
  llvm::DICompileUnit *di_cu_ = nullptr;
  std::unordered_map<TypeId, llvm::DIType *> di_types_;

  llvm::StructType *string_ty_ = nullptr;
  llvm::StructType *closure_ty_ = nullptr;
  llvm::StructType *obj_hdr_ty_ = nullptr;
  llvm::StructType *type_desc_ty_ = nullptr;
  llvm::FunctionCallee trap_overflow_;
  llvm::FunctionCallee trap_div_zero_;
  llvm::FunctionCallee trap_shift_;
  llvm::FunctionCallee trap_assert_;
  llvm::FunctionCallee assert_main_actor_;
  llvm::FunctionCallee print_i64_;
  llvm::FunctionCallee print_f64_;
  llvm::FunctionCallee print_str_;
  llvm::FunctionCallee alloc_object_;
  llvm::FunctionCallee retain_fn_;
  llvm::FunctionCallee release_fn_;
  llvm::FunctionCallee weak_assign_fn_;
  llvm::FunctionCallee weak_load_fn_;
  llvm::FunctionCallee weak_destroy_fn_;
  llvm::FunctionCallee vec_new_fn_;
  llvm::FunctionCallee vec_count_fn_;
  llvm::FunctionCallee vec_push_fn_;
  llvm::FunctionCallee vec_elem_ptr_fn_;
  llvm::FunctionCallee vec_pop_fn_;
  llvm::FunctionCallee str_concat_fn_;
  llvm::FunctionCallee str_from_i64_fn_;
  llvm::FunctionCallee str_from_u64_fn_;
  llvm::FunctionCallee str_from_f64_fn_;
  llvm::FunctionCallee str_from_bool_fn_;
  llvm::FunctionCallee str_eq_fn_;
  llvm::FunctionCallee tg_new_fn_;
  llvm::FunctionCallee tg_add_fn_;
  llvm::FunctionCallee tg_wait_fn_;
  llvm::FunctionCallee tg_cancel_fn_;
  llvm::FunctionCallee tg_is_cancelled_fn_;
  llvm::FunctionCallee task_run_i64_fn_;
  std::unordered_map<TypeId, llvm::StructType *> struct_tys_;
  std::unordered_map<TypeId, llvm::StructType *> class_tys_;
  std::unordered_map<TypeId, llvm::StructType *> enum_tys_;
  std::unordered_map<TypeId, llvm::GlobalVariable *> class_descs_;
  std::unordered_map<uint64_t, llvm::GlobalVariable *> objc_ivar_globals_;
  std::unordered_map<std::string, llvm::StructType *> throw_ret_tys_;
  std::unordered_map<std::string, llvm::Function *> funcs_;
};

}  // namespace

bool generate_code(const IrModule &ir, const TypeRegistry &types,
                   const CodegenOptions &opts, DiagnosticEngine &diags,
                   std::string *out_text) {
  ensure_llvm_targets_initialized();

  llvm::Triple triple(opts.target_triple);
  std::string target_err;
  const llvm::Target *target = llvm::TargetRegistry::lookupTarget(triple, target_err);
  if (!target) {
    diags.error("CG0001", SourceSpan{}, "LLVM target lookup failed: " + target_err);
    return false;
  }

  llvm::TargetOptions topts;
  auto opt_lvl = llvm::CodeGenOptLevel::None;
  if (opts.opt_level == 1) opt_lvl = llvm::CodeGenOptLevel::Less;
  else if (opts.opt_level == 2) opt_lvl = llvm::CodeGenOptLevel::Default;
  else if (opts.opt_level >= 3) opt_lvl = llvm::CodeGenOptLevel::Aggressive;

  std::unique_ptr<llvm::TargetMachine> tm(target->createTargetMachine(
      triple, "generic", "", topts, llvm::Reloc::PIC_, std::nullopt, opt_lvl));
  if (!tm) {
    diags.error("CG0002", SourceSpan{}, "failed to create LLVM TargetMachine");
    return false;
  }

  llvm::LLVMContext ctx;
  llvm::Module mod("awl_module", ctx);
  mod.setTargetTriple(triple);
  mod.setDataLayout(tm->createDataLayout());

  LlvmEmitter emitter(ctx, mod, ir, types, opts);
  if (!emitter.emit_module()) return false;

  // NOTE (LLVM Verifier audit): verifyModule returns TRUE on error!
  std::string verify_err;
  llvm::raw_string_ostream verify_os(verify_err);
  if (llvm::verifyModule(mod, &verify_os)) {
    verify_os.flush();
    diags.error("CG0003", SourceSpan{},
                "internal compiler error: invalid LLVM IR generated:\n" + verify_err);
    return false;
  }

  if (opts.opt_level > 0) {
    llvm::LoopAnalysisManager lam;
    llvm::FunctionAnalysisManager fam;
    llvm::CGSCCAnalysisManager cgam;
    llvm::ModuleAnalysisManager mam;
    llvm::PassBuilder pb(tm.get());
    pb.registerModuleAnalyses(mam);
    pb.registerCGSCCAnalyses(cgam);
    pb.registerFunctionAnalyses(fam);
    pb.registerLoopAnalyses(lam);
    pb.crossRegisterProxies(lam, fam, cgam, mam);

    llvm::OptimizationLevel ol = (opts.opt_level == 1)   ? llvm::OptimizationLevel::O1
                                 : (opts.opt_level == 2) ? llvm::OptimizationLevel::O2
                                                         : llvm::OptimizationLevel::O3;
    llvm::ModulePassManager mpm = pb.buildPerModuleDefaultPipeline(ol);
    mpm.run(mod, mam);
  }

  // Post-optimization binary hardening pass (runs AFTER -O2 so LLVM's mid-level
  // optimizer cannot fold away control-flow flattening, opaque predicates, MBA,
  // or compile-time string encryption, then immediately verifies LLVM IR).
  if (opts.harden.level > 0 || opts.harden.anti_debug) {
    if (!harden_llvm_module(mod, opts.harden, diags)) {
      return false;
    }
  }

  if (opts.emit == EmitKind::LlvmIr) {
    std::string buf;
    llvm::raw_string_ostream os(buf);
    mod.print(os, nullptr);
    os.flush();
    if (opts.output_path.empty() || opts.output_path == "-") {
      if (out_text) *out_text = std::move(buf);
    } else {
      std::error_code ec;
      llvm::raw_fd_ostream out(opts.output_path, ec, llvm::sys::fs::OF_Text);
      if (ec) {
        diags.error("CG0004", SourceSpan{}, "cannot write LLVM IR: " + ec.message());
        return false;
      }
      out << buf;
    }
    return true;
  }

  llvm::CodeGenFileType cg_ft = (opts.emit == EmitKind::Assembly)
                                    ? llvm::CodeGenFileType::AssemblyFile
                                    : llvm::CodeGenFileType::ObjectFile;

  if (opts.emit == EmitKind::Assembly &&
      (opts.output_path.empty() || opts.output_path == "-")) {
    llvm::SmallString<4096> sbuf;
    llvm::raw_svector_ostream sos(sbuf);
    llvm::legacy::PassManager pm;
    if (tm->addPassesToEmitFile(pm, sos, nullptr, cg_ft)) {
      diags.error("CG0005", SourceSpan{}, "TargetMachine cannot emit assembly");
      return false;
    }
    pm.run(mod);
    if (out_text) *out_text = std::string(sbuf.str());
    return true;
  }

  std::error_code ec;
  llvm::raw_fd_ostream dest(opts.output_path, ec, llvm::sys::fs::OF_None);
  if (ec) {
    diags.error("CG0004", SourceSpan{},
                "cannot open output file '" + opts.output_path + "': " + ec.message());
    return false;
  }
  llvm::legacy::PassManager pm;
  if (tm->addPassesToEmitFile(pm, dest, nullptr, cg_ft)) {
    diags.error("CG0005", SourceSpan{}, "TargetMachine cannot emit target object file");
    return false;
  }
  pm.run(mod);
  dest.flush();
  return true;
}

}  // namespace awl
