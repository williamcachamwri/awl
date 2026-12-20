#include "Sema.h"

#include <algorithm>
#include <functional>

namespace awl {

namespace {

constexpr uint32_t kMaxTypeResolveDepth = 128;
constexpr uint32_t kMaxGenericDepth = 64;

uint32_t align_up(uint32_t v, uint32_t align) {
  if (align <= 1) return v;
  return (v + align - 1u) / align * align;
}

}  // namespace

Sema::Sema(const ModuleAst &mod, StringInterner &interner, TypeRegistry &types,
           DiagnosticEngine &diags)
    : mod_(mod), interner_(interner), types_(types), diags_(diags) {
  sym_result_ = interner_.intern("result");
  sym_old_ = interner_.intern("old");
  sym_underscore_ = interner_.intern("_");
  sym_print_int_ = interner_.intern("printInt");
  sym_print_float_ = interner_.intern("printFloat");
  sym_print_str_ = interner_.intern("printStr");
  sym_cstr_ = interner_.intern("cstr");
  sym_task_run_ = interner_.intern("taskRun");
  sym_task_group_ = interner_.intern("TaskGroup");
  sym_self_type_ = interner_.intern("Self");
  sym_self_ = interner_.intern("self");
}

SemaResult Sema::analyze() {
  res_.expr_types.assign(mod_.exprs.size(), types_.error_ty());
  res_.stmt_var_types.assign(mod_.stmts.size(), types_.error_ty());

  collect_top_level_decls();
  resolve_nominal_layouts();
  resolve_func_signatures();
  build_class_vtables();
  validate_protocols();

  for (DeclId did : mod_.top_level) {
    const Decl &d = mod_.decls[did];
    if (d.kind == DeclKind::Func && d.body != kInvalidStmt &&
        d.generic_params.empty()) {
      check_func_body(did);
    } else if ((d.kind == DeclKind::Struct && d.generic_params.empty()) ||
               d.kind == DeclKind::Class || d.kind == DeclKind::Enum ||
               d.kind == DeclKind::Extension) {
      for (DeclId mem_id : d.members) {
        const Decl &mem = mod_.decls[mem_id];
        if (mem.kind == DeclKind::Func && mem.body != kInvalidStmt) {
          check_func_body(mem_id);
        }
      }
    }
  }
  return std::move(res_);
}

void Sema::collect_top_level_decls() {
  for (DeclId did : mod_.top_level) {
    const Decl &d = mod_.decls[did];
    if (d.kind == DeclKind::Struct && !d.generic_params.empty()) {
      if (res_.generic_structs.count(d.name) || res_.named_types.count(d.name)) {
        diags_.error("S0001", d.span,
                     "duplicate type declaration '" +
                         std::string(interner_.str(d.name)) + "'");
        continue;
      }
      res_.generic_structs[d.name] = did;
    } else if (d.kind == DeclKind::Struct || d.kind == DeclKind::Class ||
               d.kind == DeclKind::Enum) {
      if (res_.named_types.count(d.name) || res_.generic_structs.count(d.name)) {
        diags_.error("S0001", d.span,
                     "duplicate type declaration '" +
                         std::string(interner_.str(d.name)) + "'");
        continue;
      }
      TypeInfo ti;
      ti.kind = (d.kind == DeclKind::Struct)  ? TypeKind::Struct
                : (d.kind == DeclKind::Class) ? TypeKind::Class
                                              : TypeKind::Enum;
      ti.name = d.name;
      ti.decl_id = did;
      ti.is_noncopyable = has_flag(d.flags, DeclFlags::Noncopyable);
      ti.is_objc = has_flag(d.flags, DeclFlags::ObjC);
      ti.is_final = has_flag(d.flags, DeclFlags::Final);
      if (ti.kind == TypeKind::Class) {
        ti.size = 8;
        ti.align = 8;
      }
      TypeId tid = types_.register_nominal(std::move(ti));
      res_.named_types[d.name] = tid;
    } else if (d.kind == DeclKind::Protocol) {
      if (res_.protocols.count(d.name)) {
        diags_.error("S0001", d.span,
                     "duplicate protocol declaration '" +
                         std::string(interner_.str(d.name)) + "'");
        continue;
      }
      res_.protocols[d.name] = did;
    } else if (d.kind == DeclKind::Func && !d.generic_params.empty()) {
      if (res_.generic_funcs.count(d.name) || res_.functions.count(d.name)) {
        diags_.error("S0002", d.span,
                     "duplicate function declaration '" +
                         std::string(interner_.str(d.name)) + "'");
        continue;
      }
      res_.generic_funcs[d.name] = did;
    } else if (d.kind == DeclKind::Func) {
      if (res_.functions.count(d.name) || res_.generic_funcs.count(d.name)) {
        diags_.error("S0002", d.span,
                     "duplicate function declaration '" +
                         std::string(interner_.str(d.name)) + "'");
        continue;
      }
      res_.functions[d.name] = did;
    }
  }

  // Resolve typealiases after nominal registration.
  for (DeclId did : mod_.top_level) {
    const Decl &d = mod_.decls[did];
    if (d.kind == DeclKind::TypeAlias) {
      TypeId target = resolve_type_ref(d.field_type);
      res_.named_types[d.name] = target;
    }
  }
}

bool Sema::compute_struct_layout(TypeId tid, std::vector<uint8_t> &visit_state,
                                 SourceSpan span) {
  if (tid >= visit_state.size()) return true;
  if (visit_state[tid] == 2) return true;
  if (visit_state[tid] == 1) {
    diags_.error("S0003", span,
                 "recursive value struct '" + types_.format_type(tid) +
                     "' has infinite size");
    return false;
  }
  const TypeInfo &ti_ro = types_.info(tid);
  if (ti_ro.kind != TypeKind::Struct) {
    visit_state[tid] = 2;
    return true;
  }

  visit_state[tid] = 1;
  const Decl &d = mod_.decls[ti_ro.decl_id];
  std::vector<FieldLayout> fields;
  uint32_t offset = 0;
  uint32_t max_align = 1;
  bool any_noncopyable = ti_ro.is_noncopyable;

  for (DeclId mem_id : d.members) {
    const Decl &mem = mod_.decls[mem_id];
    if (mem.kind != DeclKind::Field) continue;
    TypeId ft = resolve_type_ref(mem.field_type);
    if (ft == types_.error_ty()) continue;
    if (types_.info(ft).kind == TypeKind::Struct) {
      if (!compute_struct_layout(ft, visit_state, mem.span)) {
        visit_state[tid] = 2;
        return false;
      }
    }
    const TypeInfo &fti = types_.info(ft);
    uint32_t fa = std::max<uint32_t>(1, fti.align);
    offset = align_up(offset, fa);
    if (mem.field_init != kInvalidExpr) {
      check_expr(mem.field_init, ft);
    }
    if (mem.is_weak) {
      diags_.error("S0031", mem.span, "'weak' is only permitted on class fields and local variables");
    }
    fields.push_back(FieldLayout{mem.name, ft, offset, mem.is_mutable,
                                 mem.is_weak, mem.field_init,
                                 has_flag(mem.flags, DeclFlags::Private)});
    offset += fti.size;
    max_align = std::max(max_align, fa);
    if (fti.is_noncopyable) any_noncopyable = true;
  }

  TypeInfo &ti = types_.mut_info(tid);
  ti.fields = std::move(fields);
  ti.align = max_align;
  ti.size = align_up(offset, max_align);
  ti.is_noncopyable = any_noncopyable;
  visit_state[tid] = 2;
  return true;
}

bool Sema::compute_class_layout(TypeId tid, std::vector<uint8_t> &visit_state,
                                SourceSpan span) {
  if (tid >= visit_state.size()) return true;
  if (visit_state[tid] == 2) return true;
  if (visit_state[tid] == 1) {
    diags_.error("S0035", span,
                 "cyclic class inheritance involving '" + types_.format_type(tid) + "'");
    return false;
  }
  const TypeInfo &ti_ro = types_.info(tid);
  if (ti_ro.kind != TypeKind::Class) {
    visit_state[tid] = 2;
    return true;
  }

  visit_state[tid] = 1;
  const Decl &d = mod_.decls[ti_ro.decl_id];

  TypeId super_tid = kInvalidTypeId;
  for (TypeRefId sref : d.supertypes) {
    const TypeRef &str = mod_.types[sref];
    if (str.kind != TypeRefKind::Named) continue;
    auto nit = res_.named_types.find(str.name);
    if (nit != res_.named_types.end() && types_.info(nit->second).kind == TypeKind::Class) {
      if (super_tid != kInvalidTypeId) {
        diags_.error("S0035", str.span,
                     "multiple class inheritance is not supported on '" +
                         types_.format_type(tid) + "'");
        continue;
      }
      if (types_.info(nit->second).is_final) {
        diags_.error("S0035", str.span,
                     "cannot inherit from final class '" +
                         types_.format_type(nit->second) + "'");
        continue;
      }
      super_tid = nit->second;
      if (super_tid >= visit_state.size()) visit_state.resize(super_tid + 1, 0);
      if (!compute_class_layout(super_tid, visit_state, str.span)) {
        super_tid = kInvalidTypeId;
      }
    }
  }

  std::vector<FieldLayout> fields;
  uint32_t offset = 16;  // After 16-byte Awl header (descriptor + refcount)
  uint32_t max_align = 8;
  if (super_tid != kInvalidTypeId) {
    const TypeInfo &base_ti = types_.info(super_tid);
    fields = base_ti.fields;
    offset = base_ti.instance_size;
    max_align = std::max<uint32_t>(8, base_ti.instance_align);
  }

  for (DeclId mem_id : d.members) {
    const Decl &mem = mod_.decls[mem_id];
    if (mem.kind != DeclKind::Field) continue;
    TypeId ft = resolve_type_ref(mem.field_type);
    const TypeInfo &fti = types_.info(ft);
    uint32_t fa = std::max<uint32_t>(1, fti.align);
    offset = align_up(offset, fa);
    if (mem.is_weak) {
      bool is_opt_class =
          (fti.kind == TypeKind::Optional &&
           types_.info(fti.inner).kind == TypeKind::Class);
      if (!mem.is_mutable || !is_opt_class) {
        diags_.error("S0031", mem.span,
                     "'weak' requires a mutable ('var') optional class type (e.g. 'weak var x: MyClass?')");
      }
    }
    fields.push_back(FieldLayout{mem.name, ft, offset, mem.is_mutable,
                                 mem.is_weak, mem.field_init,
                                 has_flag(mem.flags, DeclFlags::Private)});
    offset += fti.size;
    max_align = std::max(max_align, fa);
  }

  TypeInfo &ti = types_.mut_info(tid);
  ti.super_type = super_tid;
  ti.fields = std::move(fields);
  ti.instance_align = max_align;
  ti.instance_size = align_up(offset, max_align);
  visit_state[tid] = 2;
  return true;
}

void Sema::resolve_nominal_layouts() {
  std::vector<uint8_t> visit_state(res_.named_types.size() + 64, 0);
  for (DeclId did : mod_.top_level) {
    const Decl &d = mod_.decls[did];
    if (d.kind == DeclKind::Struct && d.generic_params.empty()) {
      TypeId tid = res_.named_types[d.name];
      if (tid >= visit_state.size()) visit_state.resize(tid + 1, 0);
      compute_struct_layout(tid, visit_state, d.span);
    } else if (d.kind == DeclKind::Class) {
      TypeId tid = res_.named_types[d.name];
      if (tid >= visit_state.size()) visit_state.resize(tid + 1, 0);
      compute_class_layout(tid, visit_state, d.span);
    } else if (d.kind == DeclKind::Enum) {
      TypeId tid = res_.named_types[d.name];
      std::vector<EnumVariantInfo> variants;
      uint32_t tag = 0;
      uint32_t max_payload = 0;
      uint32_t max_payload_align = 1;
      uint32_t max_align = 4;
      bool any_noncopyable = types_.info(tid).is_noncopyable;
      for (const auto &ec : d.enum_cases) {
        EnumVariantInfo vi;
        vi.name = ec.name;
        vi.tag = tag++;
        uint32_t psize = 0;
        for (TypeRefId pt : ec.payload_types) {
          TypeId ptid = resolve_type_ref(pt);
          if (ptid == tid) {
            diags_.error("S0003", ec.span,
                         "recursive value enum '" + types_.format_type(tid) +
                             "' has infinite size");
            continue;
          }
          vi.payload_types.push_back(ptid);
          const TypeInfo &pti = types_.info(ptid);
          uint32_t pa = std::max<uint32_t>(1, pti.align);
          psize = align_up(psize, pa);
          vi.payload_offsets.push_back(psize);
          psize += pti.size;
          max_payload_align = std::max(max_payload_align, pa);
          max_align = std::max(max_align, pa);
          if (pti.is_noncopyable) any_noncopyable = true;
        }
        max_payload = std::max(max_payload, align_up(psize, max_payload_align));
        variants.push_back(std::move(vi));
      }
      TypeInfo &ti = types_.mut_info(tid);
      ti.variants = std::move(variants);
      ti.enum_payload_size = max_payload;
      ti.enum_payload_align = max_payload_align;
      ti.align = max_align;
      ti.size = (max_payload == 0)
                    ? 4u
                    : align_up(align_up(4u, max_payload_align) + max_payload, max_align);
      ti.is_noncopyable = any_noncopyable;
    }
  }
}

void Sema::resolve_single_func_sig(DeclId did, TypeId owner_type,
                                   uint32_t inherited_flags) {
  const Decl &d = mod_.decls[did];
  FuncSig sig;
  sig.decl_id = did;
  sig.name = d.name;
  sig.flags = d.flags;
  sig.owner_type = owner_type;
  sig.is_init = has_flag(d.flags, DeclFlags::Init);
  sig.is_deinit = has_flag(d.flags, DeclFlags::Deinit);
  if (!sig.is_deinit) {
    sig.flags |= inherited_flags;
  }

  if (owner_type != kInvalidTypeId) {
    std::string owner_name = types_.format_type(owner_type);
    if (sig.is_init) {
      sig.link_name = "awl_init_" + owner_name;
      res_.inits[owner_type] = did;
    } else if (sig.is_deinit) {
      sig.link_name = "awl_user_deinit_" + owner_name;
      res_.deinits[owner_type] = did;
    } else {
      sig.link_name = "awl_m_" + owner_name + "_" + std::string(interner_.str(d.name));
      res_.methods[owner_type][d.name] = did;
    }
  } else if (!d.export_name.empty()) {
    sig.link_name = d.export_name;
  } else if (has_flag(d.flags, DeclFlags::Extern) ||
             has_flag(d.flags, DeclFlags::ExportC) ||
             interner_.str(d.name) == "main") {
    sig.link_name = std::string(interner_.str(d.name));
  } else {
    sig.link_name = "awl_fn_" + std::string(interner_.str(d.name));
  }

  TypeId prev_self = current_self_ty_;
  current_self_ty_ = owner_type;
  for (const auto &p : d.params) {
    sig.param_labels.push_back(p.external_label);
    sig.param_names.push_back(p.name);
    sig.param_ownership.push_back(p.ownership);
    TypeId pt = resolve_type_ref(p.type);
    sig.param_types.push_back(pt);
    sig.param_defaults.push_back(p.default_value);
    if (p.default_value != kInvalidExpr) {
      check_expr(p.default_value, pt);
    }
  }
  if (sig.is_init || sig.is_deinit || d.return_type == kInvalidTypeRef) {
    sig.return_type = types_.void_ty();
  } else {
    sig.return_type = resolve_type_ref(d.return_type);
  }
  sig.can_throw = d.can_throw;
  if (d.error_type != kInvalidTypeRef) {
    sig.error_type = resolve_type_ref(d.error_type);
  } else if (d.can_throw) {
    sig.error_type = types_.i64_ty();
  }
  current_self_ty_ = prev_self;
  res_.func_sigs[did] = std::move(sig);
}

void Sema::resolve_func_signatures() {
  for (DeclId did : mod_.top_level) {
    const Decl &d = mod_.decls[did];
    if (d.kind == DeclKind::Func && d.generic_params.empty()) {
      resolve_single_func_sig(did, kInvalidTypeId);
    } else if ((d.kind == DeclKind::Struct && d.generic_params.empty()) ||
               d.kind == DeclKind::Class || d.kind == DeclKind::Enum) {
      auto nit = res_.named_types.find(d.name);
      if (nit == res_.named_types.end()) continue;
      TypeId tid = nit->second;
      uint32_t inherited = has_flag(d.flags, DeclFlags::MainActor)
                               ? static_cast<uint32_t>(DeclFlags::MainActor)
                               : 0u;
      for (DeclId mem_id : d.members) {
        if (mod_.decls[mem_id].kind == DeclKind::Func) {
          resolve_single_func_sig(mem_id, tid, inherited);
        }
      }
    } else if (d.kind == DeclKind::Extension) {
      TypeId tid = types_.lookup_builtin(d.name);
      if (tid == kInvalidTypeId) {
        auto nit = res_.named_types.find(d.name);
        if (nit != res_.named_types.end()) tid = nit->second;
      }
      if (tid == kInvalidTypeId) {
        diags_.error("S0005", d.span,
                     "cannot extend unknown type '" +
                         std::string(interner_.str(d.name)) + "'");
        continue;
      }
      uint32_t inherited = has_flag(d.flags, DeclFlags::MainActor)
                               ? static_cast<uint32_t>(DeclFlags::MainActor)
                               : 0u;
      for (DeclId mem_id : d.members) {
        if (mod_.decls[mem_id].kind == DeclKind::Func) {
          resolve_single_func_sig(mem_id, tid, inherited);
        }
      }
    }
  }
}

void Sema::build_class_vtables() {
  std::unordered_set<TypeId> built;
  std::function<void(TypeId)> build_one = [&](TypeId tid) {
    if (tid == kInvalidTypeId || built.count(tid)) return;
    const TypeInfo &ti_ro = types_.info(tid);
    if (ti_ro.kind != TypeKind::Class) return;
    if (ti_ro.super_type != kInvalidTypeId) {
      build_one(ti_ro.super_type);
    }
    built.insert(tid);

    std::vector<VtableEntry> vtable;
    if (ti_ro.super_type != kInvalidTypeId) {
      vtable = types_.info(ti_ro.super_type).vtable;
      // Inherit base methods into subclass lookup table if not overridden.
      auto bmit = res_.methods.find(ti_ro.super_type);
      if (bmit != res_.methods.end()) {
        for (const auto &[mname, mdid] : bmit->second) {
          if (!res_.methods[tid].count(mname)) {
            res_.methods[tid][mname] = mdid;
          }
        }
      }
    }

    const Decl &d = mod_.decls[ti_ro.decl_id];
    for (DeclId mem_id : d.members) {
      const Decl &mem = mod_.decls[mem_id];
      if (mem.kind != DeclKind::Func ||
          has_flag(mem.flags, DeclFlags::Init) ||
          has_flag(mem.flags, DeclFlags::Deinit) ||
          has_flag(mem.flags, DeclFlags::Private)) {
        continue;
      }
      auto sit = res_.func_sigs.find(mem_id);
      if (sit == res_.func_sigs.end()) continue;
      const FuncSig &sig = sit->second;
      bool is_override = has_flag(mem.flags, DeclFlags::Override);
      bool is_mfinal = ti_ro.is_final || has_flag(mem.flags, DeclFlags::Final);

      int found_slot = -1;
      for (size_t i = 0; i < vtable.size(); ++i) {
        if (vtable[i].name == mem.name) {
          found_slot = static_cast<int>(i);
          break;
        }
      }
      if (found_slot >= 0) {
        VtableEntry &slot = vtable[static_cast<size_t>(found_slot)];
        if (!is_override) {
          diags_.error("S0035", mem.span,
                       "overriding method '" + std::string(interner_.str(mem.name)) +
                           "' requires 'override' keyword");
        }
        if (slot.is_final) {
          diags_.error("S0035", mem.span,
                       "cannot override final method '" +
                           std::string(interner_.str(mem.name)) + "'");
        }
        const FuncSig &base_sig = res_.func_sigs.at(slot.decl_id);
        if (base_sig.param_types != sig.param_types ||
            base_sig.return_type != sig.return_type ||
            base_sig.can_throw != sig.can_throw) {
          diags_.error("S0035", mem.span,
                       "overriding method '" + std::string(interner_.str(mem.name)) +
                           "' has incompatible signature with superclass method");
        }
        slot.decl_id = mem_id;
        slot.link_name = sig.link_name;
        slot.is_final = is_mfinal;
      } else {
        if (is_override) {
          diags_.error("S0035", mem.span,
                       "method '" + std::string(interner_.str(mem.name)) +
                           "' marked 'override' does not override any superclass method");
        }
        vtable.push_back(VtableEntry{mem.name, mem_id, sig.link_name, is_mfinal});
      }
    }

    types_.mut_info(tid).vtable = std::move(vtable);
  };

  for (DeclId did : mod_.top_level) {
    const Decl &d = mod_.decls[did];
    if (d.kind == DeclKind::Class) {
      auto nit = res_.named_types.find(d.name);
      if (nit != res_.named_types.end()) build_one(nit->second);
    }
  }
}

void Sema::validate_protocols() {
  auto check_conformance = [&](TypeId tid, DeclId proto_did, SourceSpan span) {
    const Decl &proto = mod_.decls[proto_did];
    TypeId prev_self = current_self_ty_;
    current_self_ty_ = tid;
    bool all_ok = true;
    auto mit = res_.methods.find(tid);
    for (DeclId req_id : proto.members) {
      const Decl &req = mod_.decls[req_id];
      if (req.kind != DeclKind::Func) continue;
      auto fn_it = (mit != res_.methods.end()) ? mit->second.find(req.name)
                                               : std::unordered_map<SymbolId, DeclId>::iterator{};
      if (mit == res_.methods.end() || fn_it == mit->second.end()) {
        diags_.error("S0034", span,
                     "type '" + types_.format_type(tid) + "' does not conform to protocol '" +
                         std::string(interner_.str(proto.name)) + "': missing method '" +
                         std::string(interner_.str(req.name)) + "'");
        all_ok = false;
        continue;
      }
      const FuncSig &impl_sig = res_.func_sigs.at(fn_it->second);
      bool sig_ok = (impl_sig.param_types.size() == req.params.size()) &&
                    (impl_sig.can_throw == req.can_throw);
      if (sig_ok) {
        for (size_t i = 0; i < req.params.size(); ++i) {
          TypeId req_pt = resolve_type_ref(req.params[i].type);
          if (req_pt != impl_sig.param_types[i]) {
            sig_ok = false;
            break;
          }
        }
      }
      if (sig_ok) {
        TypeId req_ret = (req.return_type == kInvalidTypeRef)
                             ? types_.void_ty()
                             : resolve_type_ref(req.return_type);
        if (req_ret != impl_sig.return_type) sig_ok = false;
      }
      if (!sig_ok) {
        diags_.error("S0034", span,
                     "type '" + types_.format_type(tid) + "' method '" +
                         std::string(interner_.str(req.name)) +
                         "' does not match requirement of protocol '" +
                         std::string(interner_.str(proto.name)) + "'");
        all_ok = false;
      }
    }
    current_self_ty_ = prev_self;
    if (all_ok) {
      res_.conformances[tid].insert(proto_did);
    }
  };

  for (DeclId did : mod_.top_level) {
    const Decl &d = mod_.decls[did];
    if (d.supertypes.empty()) continue;
    TypeId tid = kInvalidTypeId;
    if ((d.kind == DeclKind::Struct && d.generic_params.empty()) ||
        d.kind == DeclKind::Class || d.kind == DeclKind::Enum) {
      auto nit = res_.named_types.find(d.name);
      if (nit != res_.named_types.end()) tid = nit->second;
    } else if (d.kind == DeclKind::Extension) {
      tid = types_.lookup_builtin(d.name);
      if (tid == kInvalidTypeId) {
        auto nit = res_.named_types.find(d.name);
        if (nit != res_.named_types.end()) tid = nit->second;
      }
    }
    if (tid == kInvalidTypeId) continue;
    for (TypeRefId sref : d.supertypes) {
      const TypeRef &str = mod_.types[sref];
      if (str.kind != TypeRefKind::Named) continue;
      auto pit = res_.protocols.find(str.name);
      if (pit != res_.protocols.end()) {
        check_conformance(tid, pit->second, str.span);
      }
    }
  }
}

void Sema::check_generic_constraints(const Decl &gd,
                                     const std::vector<TypeId> &args,
                                     SourceSpan span) {
  for (size_t i = 0; i < gd.generic_params.size() && i < args.size(); ++i) {
    const GenericParam &gp = gd.generic_params[i];
    for (TypeRefId cref : gp.constraints) {
      const TypeRef &ctr = mod_.types[cref];
      if (ctr.kind != TypeRefKind::Named) continue;
      auto pit = res_.protocols.find(ctr.name);
      if (pit == res_.protocols.end()) {
        diags_.error("S0034", ctr.span,
                     "unknown protocol constraint '" +
                         std::string(interner_.str(ctr.name)) + "'");
        continue;
      }
      auto cit = res_.conformances.find(args[i]);
      if (cit == res_.conformances.end() || !cit->second.count(pit->second)) {
        diags_.error("S0034", span,
                     "type '" + types_.format_type(args[i]) +
                         "' does not conform to required protocol '" +
                         std::string(interner_.str(ctr.name)) +
                         "' for generic parameter '" +
                         std::string(interner_.str(gp.name)) + "'");
      }
    }
  }
}

TypeId Sema::resolve_type_ref(TypeRefId ref, uint32_t depth) {
  if (ref == kInvalidTypeRef || ref >= mod_.types.size()) return types_.error_ty();
  if (depth > kMaxTypeResolveDepth) {
    diags_.error("S0004", mod_.types[ref].span,
                 "type resolution exceeded depth limit of 128");
    return types_.error_ty();
  }
  const TypeRef &tr = mod_.types[ref];
  if (tr.kind == TypeRefKind::Optional) {
    TypeId inner = resolve_type_ref(tr.inner, depth + 1);
    return inner == types_.error_ty() ? types_.error_ty()
                                      : types_.intern_optional(inner);
  }
  if (tr.kind == TypeRefKind::Array) {
    TypeId elem = resolve_type_ref(tr.inner, depth + 1);
    return elem == types_.error_ty() ? types_.error_ty()
                                     : types_.intern_array(elem);
  }
  if (tr.kind == TypeRefKind::Tuple) {
    std::vector<TypeId> elems;
    elems.reserve(tr.args.size());
    for (TypeRefId ar : tr.args) {
      TypeId et = resolve_type_ref(ar, depth + 1);
      if (et == types_.error_ty()) return types_.error_ty();
      elems.push_back(et);
    }
    return types_.intern_tuple(elems);
  }
  if (tr.kind == TypeRefKind::Function) {
    std::vector<TypeId> params;
    params.reserve(tr.args.size());
    for (TypeRefId pr : tr.args) {
      TypeId pt = resolve_type_ref(pr, depth + 1);
      if (pt == types_.error_ty()) return types_.error_ty();
      params.push_back(pt);
    }
    TypeId ret = (tr.ret == kInvalidTypeRef) ? types_.void_ty()
                                             : resolve_type_ref(tr.ret, depth + 1);
    if (ret == types_.error_ty()) return types_.error_ty();
    return types_.intern_function(params, ret);
  }
  if (tr.kind == TypeRefKind::Named) {
    if (tr.name == sym_self_type_ && current_self_ty_ != kInvalidTypeId) {
      return current_self_ty_;
    }
    auto gpit = type_param_env_.find(tr.name);
    if (gpit != type_param_env_.end()) return gpit->second;

    auto gsit = res_.generic_structs.find(tr.name);
    if (gsit != res_.generic_structs.end()) {
      const Decl &gd = mod_.decls[gsit->second];
      if (tr.args.size() != gd.generic_params.size()) {
        diags_.error("S0028", tr.span,
                     "generic struct '" + std::string(interner_.str(tr.name)) +
                         "' expects " + std::to_string(gd.generic_params.size()) +
                         " type argument(s), found " + std::to_string(tr.args.size()));
        return types_.error_ty();
      }
      std::vector<TypeId> resolved_args;
      resolved_args.reserve(tr.args.size());
      for (TypeRefId arg_ref : tr.args) {
        TypeId at = resolve_type_ref(arg_ref, depth + 1);
        if (at == types_.error_ty()) return types_.error_ty();
        resolved_args.push_back(at);
      }
      return instantiate_generic_struct(gsit->second, resolved_args, tr.span);
    }

    TypeId builtin = types_.lookup_builtin(tr.name);
    if (builtin != kInvalidTypeId) return builtin;
    auto it = res_.named_types.find(tr.name);
    if (it != res_.named_types.end()) return it->second;
    diags_.error("S0005", tr.span,
                 "unknown type '" + std::string(interner_.str(tr.name)) + "'");
    return types_.error_ty();
  }
  diags_.error("S0006", tr.span, "unsupported type form in current milestone");
  return types_.error_ty();
}

TypeId Sema::instantiate_generic_struct(DeclId decl_id,
                                        const std::vector<TypeId> &args,
                                        SourceSpan span) {
  std::string key = std::to_string(decl_id) + ":";
  for (size_t i = 0; i < args.size(); ++i) {
    if (i) key += ",";
    key += std::to_string(args[i]);
  }
  auto cit = generic_struct_cache_.find(key);
  if (cit != generic_struct_cache_.end()) return cit->second;

  if (generic_depth_ >= kMaxGenericDepth) {
    diags_.error("S0028", span,
                 "generic instantiation depth exceeded maximum limit of 64");
    return types_.error_ty();
  }

  const Decl &gd = mod_.decls[decl_id];
  check_generic_constraints(gd, args, span);
  std::string full_name = std::string(interner_.str(gd.name)) + "<";
  for (size_t i = 0; i < args.size(); ++i) {
    if (i) full_name += ",";
    full_name += types_.format_type(args[i]);
  }
  full_name += ">";

  TypeInfo ti;
  ti.kind = TypeKind::Struct;
  ti.name = interner_.intern(full_name);
  ti.decl_id = decl_id;
  ti.is_noncopyable = has_flag(gd.flags, DeclFlags::Noncopyable);
  ti.generic_args = args;
  TypeId tid = types_.register_nominal(std::move(ti));
  generic_struct_cache_[key] = tid;

  ++generic_depth_;
  auto saved_env = std::move(type_param_env_);
  type_param_env_.clear();
  for (size_t i = 0; i < gd.generic_params.size() && i < args.size(); ++i) {
    type_param_env_[gd.generic_params[i].name] = args[i];
  }

  std::vector<FieldLayout> fields;
  uint32_t offset = 0;
  uint32_t max_align = 1;
  bool any_noncopyable = has_flag(gd.flags, DeclFlags::Noncopyable);
  for (DeclId mem_id : gd.members) {
    const Decl &mem = mod_.decls[mem_id];
    if (mem.kind != DeclKind::Field) continue;
    TypeId ft = resolve_type_ref(mem.field_type);
    if (ft == types_.error_ty()) continue;
    const TypeInfo &fti = types_.info(ft);
    uint32_t fa = std::max<uint32_t>(1, fti.align);
    offset = align_up(offset, fa);
    if (mem.field_init != kInvalidExpr) {
      check_expr(mem.field_init, ft);
    }
    if (mem.is_weak) {
      diags_.error("S0031", mem.span, "'weak' is only permitted on class fields and local variables");
    }
    fields.push_back(FieldLayout{mem.name, ft, offset, mem.is_mutable,
                                 mem.is_weak, mem.field_init,
                                 has_flag(mem.flags, DeclFlags::Private)});
    offset += fti.size;
    max_align = std::max(max_align, fa);
    if (fti.is_noncopyable) any_noncopyable = true;
  }

  type_param_env_ = std::move(saved_env);
  --generic_depth_;

  TypeInfo &mut_ti = types_.mut_info(tid);
  mut_ti.fields = std::move(fields);
  mut_ti.align = max_align;
  mut_ti.size = align_up(offset, max_align);
  mut_ti.is_noncopyable = any_noncopyable;
  res_.instantiated_structs.push_back(tid);
  return tid;
}

void Sema::infer_generic_bindings(
    TypeRefId pattern, TypeId actual,
    const std::unordered_map<SymbolId, size_t> &gp_index,
    std::vector<TypeId> &inferred) const {
  if (pattern == kInvalidTypeRef || actual == types_.error_ty()) return;
  const TypeRef &tr = mod_.types[pattern];
  if (tr.kind == TypeRefKind::Named) {
    auto it = gp_index.find(tr.name);
    if (it != gp_index.end()) {
      if (inferred[it->second] == kInvalidTypeId) {
        inferred[it->second] = actual;
      }
      return;
    }
    if (!tr.args.empty()) {
      const TypeInfo &ati = types_.info(actual);
      if (ati.generic_args.size() == tr.args.size()) {
        for (size_t i = 0; i < tr.args.size(); ++i) {
          infer_generic_bindings(tr.args[i], ati.generic_args[i], gp_index, inferred);
        }
      }
    }
  } else if (tr.kind == TypeRefKind::Optional &&
             types_.info(actual).kind == TypeKind::Optional) {
    infer_generic_bindings(tr.inner, types_.info(actual).inner, gp_index, inferred);
  }
}

int32_t Sema::instantiate_generic_func(DeclId decl_id,
                                       const std::vector<TypeId> &args,
                                       SourceSpan span) {
  std::string key = std::to_string(decl_id) + ":";
  for (size_t i = 0; i < args.size(); ++i) {
    if (i) key += ",";
    key += std::to_string(args[i]);
  }
  auto cit = generic_func_cache_.find(key);
  if (cit != generic_func_cache_.end()) return static_cast<int32_t>(cit->second);

  if (generic_depth_ >= kMaxGenericDepth) {
    diags_.error("S0028", span,
                 "generic function instantiation depth exceeded maximum limit of 64");
    return -1;
  }

  const Decl &fn = mod_.decls[decl_id];
  check_generic_constraints(fn, args, span);
  uint32_t spec_idx = static_cast<uint32_t>(res_.specializations.size());
  res_.specializations.emplace_back();
  generic_func_cache_[key] = spec_idx;

  ++generic_depth_;
  // Save outer semantic state & expression/stmt overlays.
  auto saved_scopes = std::move(scopes_);
  auto saved_env = std::move(type_param_env_);
  auto saved_ret = current_return_ty_;
  auto saved_self = current_self_ty_;
  auto saved_err = current_error_ty_;
  auto saved_do_err = do_inferred_err_ty_;
  auto saved_in_do = in_do_block_;
  auto saved_in_try = inside_try_;
  auto saved_in_await = inside_await_;
  auto saved_in_async = in_async_func_;
  auto saved_in_ma = in_main_actor_;
  auto saved_in_init = in_init_;
  auto saved_verified = in_verified_func_;
  auto saved_unsafe = in_unsafe_block_;
  auto saved_loop = loop_depth_;
  auto saved_defer = defer_depth_;
  auto saved_defer_base = defer_loop_base_;

  auto saved_expr_types = std::move(res_.expr_types);
  auto saved_stmt_var_types = std::move(res_.stmt_var_types);
  auto saved_calls = std::move(res_.calls);
  auto saved_members = std::move(res_.member_field_idx);
  auto saved_enum_tags = std::move(res_.enum_variant_tag);
  auto saved_sw_tags = std::move(res_.switch_case_tags);
  auto saved_tup_types = std::move(res_.stmt_tuple_types);
  auto saved_closures = std::move(res_.closures);
  auto saved_fn_refs = std::move(res_.fn_refs);

  scopes_.clear();
  type_param_env_.clear();
  for (size_t i = 0; i < fn.generic_params.size() && i < args.size(); ++i) {
    type_param_env_[fn.generic_params[i].name] = args[i];
  }

  res_.expr_types.assign(mod_.exprs.size(), types_.error_ty());
  res_.stmt_var_types.assign(mod_.stmts.size(), types_.error_ty());
  res_.calls.clear();
  res_.member_field_idx.clear();
  res_.enum_variant_tag.clear();
  res_.switch_case_tags.clear();
  res_.stmt_tuple_types.clear();
  res_.closures.clear();
  res_.fn_refs.clear();

  FuncSig sig;
  sig.decl_id = decl_id;
  sig.name = fn.name;
  sig.flags = fn.flags;
  sig.link_name = "awl_spec_" + std::string(interner_.str(fn.name));
  for (TypeId at : args) sig.link_name += "_" + std::to_string(at);
  for (const auto &p : fn.params) {
    sig.param_labels.push_back(p.external_label);
    sig.param_names.push_back(p.name);
    sig.param_ownership.push_back(p.ownership);
    TypeId pt = resolve_type_ref(p.type);
    sig.param_types.push_back(pt);
    sig.param_defaults.push_back(p.default_value);
  }
  sig.return_type = (fn.return_type == kInvalidTypeRef)
                        ? types_.void_ty()
                        : resolve_type_ref(fn.return_type);
  sig.can_throw = fn.can_throw;
  if (fn.error_type != kInvalidTypeRef) {
    sig.error_type = resolve_type_ref(fn.error_type);
  } else if (fn.can_throw) {
    sig.error_type = types_.i64_ty();
  }

  res_.specializations[spec_idx].template_decl = decl_id;
  res_.specializations[spec_idx].type_args = args;
  res_.specializations[spec_idx].sig = sig;

  current_return_ty_ = sig.return_type;
  current_self_ty_ = kInvalidTypeId;
  current_error_ty_ = sig.can_throw ? sig.error_type : kInvalidTypeId;
  in_do_block_ = false;
  do_inferred_err_ty_ = kInvalidTypeId;
  inside_try_ = false;
  inside_await_ = false;
  in_async_func_ = has_flag(fn.flags, DeclFlags::Async);
  in_main_actor_ = has_flag(fn.flags, DeclFlags::MainActor);
  in_init_ = false;
  in_verified_func_ = has_flag(fn.flags, DeclFlags::Verified);
  in_unsafe_block_ = false;
  loop_depth_ = 0;
  defer_depth_ = 0;
  defer_loop_base_ = 0;

  push_scope();
  for (size_t i = 0; i < fn.params.size(); ++i) {
    bool is_mut = (fn.params[i].ownership == OwnershipMod::Inout);
    define_local(Binding{sig.param_names[i], sig.param_types[i], is_mut,
                         sig.param_ownership[i], fn.params[i].span});
  }
  bool returns = false;
  if (fn.body != kInvalidStmt) check_stmt(fn.body, returns);
  if (sig.return_type != types_.void_ty() && !returns) {
    diags_.error("S0008", fn.span,
                 "missing return in generic function '" +
                     std::string(interner_.str(fn.name)) + "'");
  }
  pop_scope();

  // Save specialization results (re-index because nested specializations may have reallocated vector!).
  GenericSpecialization &sp = res_.specializations[spec_idx];
  sp.expr_types = std::move(res_.expr_types);
  sp.stmt_var_types = std::move(res_.stmt_var_types);
  sp.calls = std::move(res_.calls);
  sp.member_field_idx = std::move(res_.member_field_idx);
  sp.enum_variant_tag = std::move(res_.enum_variant_tag);
  sp.switch_case_tags = std::move(res_.switch_case_tags);
  sp.stmt_tuple_types = std::move(res_.stmt_tuple_types);
  sp.closures = std::move(res_.closures);
  sp.fn_refs = std::move(res_.fn_refs);

  // Restore outer state.
  res_.expr_types = std::move(saved_expr_types);
  res_.stmt_var_types = std::move(saved_stmt_var_types);
  res_.calls = std::move(saved_calls);
  res_.member_field_idx = std::move(saved_members);
  res_.enum_variant_tag = std::move(saved_enum_tags);
  res_.switch_case_tags = std::move(saved_sw_tags);
  res_.stmt_tuple_types = std::move(saved_tup_types);
  res_.closures = std::move(saved_closures);
  res_.fn_refs = std::move(saved_fn_refs);

  scopes_ = std::move(saved_scopes);
  type_param_env_ = std::move(saved_env);
  current_return_ty_ = saved_ret;
  current_self_ty_ = saved_self;
  current_error_ty_ = saved_err;
  do_inferred_err_ty_ = saved_do_err;
  in_do_block_ = saved_in_do;
  inside_try_ = saved_in_try;
  inside_await_ = saved_in_await;
  in_async_func_ = saved_in_async;
  in_main_actor_ = saved_in_ma;
  in_init_ = saved_in_init;
  in_verified_func_ = saved_verified;
  in_unsafe_block_ = saved_unsafe;
  loop_depth_ = saved_loop;
  defer_depth_ = saved_defer;
  defer_loop_base_ = saved_defer_base;
  --generic_depth_;

  return static_cast<int32_t>(spec_idx);
}

void Sema::push_scope() { scopes_.emplace_back(); }
void Sema::pop_scope() {
  if (!scopes_.empty()) scopes_.pop_back();
}

bool Sema::define_local(Binding b) {
  if (scopes_.empty()) push_scope();
  auto &cur = scopes_.back();
  if (cur.count(b.name)) {
    diags_.error("S0007", b.decl_span,
                 "duplicate local variable '" +
                     std::string(interner_.str(b.name)) + "' in same scope");
    return false;
  }
  cur.emplace(b.name, std::move(b));
  return true;
}

const Sema::Binding *Sema::lookup_local(SymbolId name) const {
  for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
    auto found = it->find(name);
    if (found != it->end()) return &found->second;
  }
  return nullptr;
}

const Sema::Binding *Sema::lookup_local_with_depth(SymbolId name,
                                                   size_t &out_depth) const {
  for (size_t i = scopes_.size(); i > 0; --i) {
    auto found = scopes_[i - 1].find(name);
    if (found != scopes_[i - 1].end()) {
      out_depth = i - 1;
      return &found->second;
    }
  }
  return nullptr;
}

void Sema::record_capture(SymbolId name, TypeId type, size_t def_depth) {
  for (auto &cf : closure_stack_) {
    if (def_depth < cf.scope_base && !cf.captured_set.count(name)) {
      cf.captured_set.insert(name);
      cf.captures.push_back(ClosureCapture{name, type});
    }
  }
}

void Sema::check_contract_expr(ExprId expr, const FuncSig &sig,
                               bool allow_result) {
  push_scope();
  bool prev_ens = in_ensures_clause_;
  in_ensures_clause_ = allow_result;
  if (allow_result && sig.return_type != types_.void_ty()) {
    define_local(Binding{sym_result_, sig.return_type, false,
                         OwnershipMod::Default, mod_.exprs[expr].span});
  }
  TypeId ct = check_expr(expr, types_.bool_ty());
  if (ct != types_.bool_ty() && ct != types_.error_ty()) {
    diags_.error("S0020", mod_.exprs[expr].span,
                 "contract clause must have type Bool, found '" +
                     types_.format_type(ct) + "'");
  }
  in_ensures_clause_ = prev_ens;
  pop_scope();
}

void Sema::check_func_body(DeclId did) {
  const Decl &fn = mod_.decls[did];
  auto it = res_.func_sigs.find(did);
  if (it == res_.func_sigs.end()) return;
  const FuncSig &sig = it->second;

  current_return_ty_ = sig.return_type;
  current_self_ty_ = sig.owner_type;
  current_error_ty_ = sig.can_throw ? sig.error_type : kInvalidTypeId;
  in_do_block_ = false;
  do_inferred_err_ty_ = kInvalidTypeId;
  inside_try_ = false;
  inside_await_ = false;
  in_async_func_ = has_flag(sig.flags, DeclFlags::Async);
  in_main_actor_ = has_flag(sig.flags, DeclFlags::MainActor);
  in_init_ = sig.is_init;
  in_verified_func_ = has_flag(fn.flags, DeclFlags::Verified);
  in_unsafe_block_ = false;
  loop_depth_ = 0;
  defer_depth_ = 0;
  defer_loop_base_ = 0;

  push_scope();
  for (size_t i = 0; i < fn.params.size(); ++i) {
    bool is_mut = (fn.params[i].ownership == OwnershipMod::Inout);
    define_local(Binding{sig.param_names[i], sig.param_types[i], is_mut,
                         sig.param_ownership[i], fn.params[i].span});
  }

  for (ExprId req : fn.requires_clauses) check_contract_expr(req, sig, false);
  for (ExprId ens : fn.ensures_clauses) check_contract_expr(ens, sig, true);
  if (fn.decreases_clause != kInvalidExpr) {
    TypeId dt = synth_expr(fn.decreases_clause);
    if (!types_.is_integer(dt) && dt != types_.error_ty()) {
      diags_.error("S0021", mod_.exprs[fn.decreases_clause].span,
                   "decreases measure must have an integer type");
    }
  }

  bool returns = false;
  check_stmt(fn.body, returns);
  if (sig.return_type != types_.void_ty() && !returns) {
    diags_.error("S0008", fn.span,
                 "missing return in function '" +
                     std::string(interner_.str(fn.name)) +
                     "' returning '" + types_.format_type(sig.return_type) + "'");
  }

  pop_scope();
  current_self_ty_ = kInvalidTypeId;
  current_error_ty_ = kInvalidTypeId;
  in_do_block_ = false;
  inside_try_ = false;
  in_init_ = false;
  in_verified_func_ = false;
}

bool Sema::check_lvalue_mutable(ExprId eid, SourceSpan span) {
  if (eid == kInvalidExpr) return false;
  const Expr &e = mod_.exprs[eid];
  if (e.kind == ExprKind::Ident) {
    const Binding *b = lookup_local(e.ident);
    if (!b) return false;
    if (!b->is_mutable) {
      diags_.error("S0009", span,
                   "cannot assign to immutable binding '" +
                       std::string(interner_.str(e.ident)) + "'");
      return false;
    }
    return true;
  }
  if (e.kind == ExprKind::Self) {
    if (in_init_) return true;
    diags_.error("S0009", span, "cannot assign directly to 'self'");
    return false;
  }
  if (e.kind == ExprKind::Member) {
    TypeId base_ty = res_.expr_types[e.lhs];
    if (base_ty != types_.error_ty() &&
        (types_.info(base_ty).kind == TypeKind::Struct ||
         types_.info(base_ty).kind == TypeKind::Tuple)) {
      if (!check_lvalue_mutable(e.lhs, span)) return false;
    }
    auto fit = res_.member_field_idx.find(eid);
    if (fit != res_.member_field_idx.end()) {
      const auto &fld = types_.info(base_ty).fields[fit->second];
      bool init_self_field = in_init_ && mod_.exprs[e.lhs].kind == ExprKind::Self;
      if (!fld.is_mutable && !init_self_field) {
        diags_.error("S0009", span,
                     "cannot assign to immutable field '" +
                         std::string(interner_.str(fld.name)) + "'");
        return false;
      }
      return true;
    }
    return false;
  }
  if (e.kind == ExprKind::Index) {
    TypeId base_ty = res_.expr_types[e.lhs];
    if (base_ty != types_.error_ty() && types_.info(base_ty).kind == TypeKind::Array) {
      return true;
    }
  }
  diags_.error("S0010", span, "expression is not assignable");
  return false;
}

bool Sema::stmt_unconditionally_exits(StmtId sid) const {
  if (sid == kInvalidStmt || sid >= mod_.stmts.size()) return false;
  const Stmt &s = mod_.stmts[sid];
  switch (s.kind) {
    case StmtKind::Return:
    case StmtKind::Throw:
    case StmtKind::Break:
    case StmtKind::Continue:
      return true;
    case StmtKind::Block:
      for (StmtId c : s.stmts) {
        if (stmt_unconditionally_exits(c)) return true;
      }
      return false;
    case StmtKind::If:
      return s.else_body != kInvalidStmt &&
             stmt_unconditionally_exits(s.then_body) &&
             stmt_unconditionally_exits(s.else_body);
    default:
      return false;
  }
}

void Sema::check_stmt(StmtId sid, bool &guarantees_return) {
  guarantees_return = false;
  if (sid == kInvalidStmt || sid >= mod_.stmts.size()) return;
  const Stmt &s = mod_.stmts[sid];

  switch (s.kind) {
    case StmtKind::Block: {
      push_scope();
      for (StmtId child : s.stmts) {
        bool child_ret = false;
        check_stmt(child, child_ret);
        if (child_ret) guarantees_return = true;
      }
      pop_scope();
      break;
    }
    case StmtKind::VarDecl: {
      if (!s.var_names.empty()) {
        TypeId declared = (s.var_type != kInvalidTypeRef)
                              ? resolve_type_ref(s.var_type)
                              : kInvalidTypeId;
        TypeId tup_ty = types_.error_ty();
        if (s.init_expr == kInvalidExpr) {
          diags_.error("S0011", s.span, "tuple destructuring requires an initializer");
          break;
        }
        tup_ty = (declared != kInvalidTypeId) ? check_expr(s.init_expr, declared)
                                              : synth_expr(s.init_expr);
        res_.stmt_var_types[sid] = tup_ty;
        if (tup_ty == types_.error_ty()) break;
        const TypeInfo &tti = types_.info(tup_ty);
        if (tti.kind != TypeKind::Tuple || tti.fields.size() != s.var_names.size()) {
          diags_.error("S0018", s.span,
                       "tuple destructuring expects " + std::to_string(s.var_names.size()) +
                           "-element tuple, found '" + types_.format_type(tup_ty) + "'");
          break;
        }
        std::vector<TypeId> elem_tys;
        elem_tys.reserve(s.var_names.size());
        for (size_t i = 0; i < s.var_names.size(); ++i) {
          TypeId et = tti.fields[i].type;
          elem_tys.push_back(et);
          if (s.var_names[i] != sym_underscore_) {
            define_local(Binding{s.var_names[i], et, s.is_mutable,
                                 OwnershipMod::Default, s.span});
          }
        }
        res_.stmt_tuple_types[sid] = std::move(elem_tys);
        break;
      }
      TypeId declared = (s.var_type != kInvalidTypeRef)
                            ? resolve_type_ref(s.var_type)
                            : kInvalidTypeId;
      TypeId inferred = types_.error_ty();
      if (s.init_expr != kInvalidExpr) {
        inferred = (declared != kInvalidTypeId)
                       ? check_expr(s.init_expr, declared)
                       : synth_expr(s.init_expr);
      } else if (declared == kInvalidTypeId) {
        diags_.error("S0011", s.span,
                     "variable declaration requires a type annotation or initializer");
        inferred = types_.error_ty();
      } else {
        inferred = declared;
      }
      TypeId final_ty = (declared != kInvalidTypeId) ? declared : inferred;
      if (s.is_weak && final_ty != types_.error_ty()) {
        const TypeInfo &fti = types_.info(final_ty);
        bool is_opt_class =
            (fti.kind == TypeKind::Optional &&
             types_.info(fti.inner).kind == TypeKind::Class);
        if (!s.is_mutable || !is_opt_class) {
          diags_.error("S0031", s.span,
                       "'weak' requires a mutable ('var') optional class type (e.g. 'weak var x: MyClass?')");
        }
      }
      res_.stmt_var_types[sid] = final_ty;
      define_local(Binding{s.var_name, final_ty, s.is_mutable,
                           OwnershipMod::Default, s.span});
      break;
    }
    case StmtKind::If: {
      bool then_ret = false;
      bool else_ret = false;
      if (s.var_name != kInvalidSymbolId) {
        TypeId opt_ty = synth_expr(s.init_expr);
        TypeId inner_ty = types_.error_ty();
        if (opt_ty != types_.error_ty()) {
          if (types_.info(opt_ty).kind != TypeKind::Optional) {
            diags_.error("S0018", mod_.exprs[s.init_expr].span,
                         "'if let' requires an optional expression, found '" +
                             types_.format_type(opt_ty) + "'");
          } else {
            inner_ty = types_.info(opt_ty).inner;
          }
        }
        res_.stmt_var_types[sid] = inner_ty;
        push_scope();
        define_local(Binding{s.var_name, inner_ty, s.is_mutable,
                             OwnershipMod::Default, s.span});
        check_stmt(s.then_body, then_ret);
        pop_scope();
      } else {
        TypeId ct = check_expr(s.cond, types_.bool_ty());
        if (ct != types_.bool_ty() && ct != types_.error_ty()) {
          diags_.error("S0012", mod_.exprs[s.cond].span,
                       "if condition must have type Bool, found '" +
                           types_.format_type(ct) + "'");
        }
        check_stmt(s.then_body, then_ret);
      }
      if (s.else_body != kInvalidStmt) check_stmt(s.else_body, else_ret);
      guarantees_return = (s.else_body != kInvalidStmt) && then_ret && else_ret;
      break;
    }
    case StmtKind::Guard: {
      if (s.var_name != kInvalidSymbolId) {
        TypeId opt_ty = synth_expr(s.init_expr);
        TypeId inner_ty = types_.error_ty();
        if (opt_ty != types_.error_ty()) {
          if (types_.info(opt_ty).kind != TypeKind::Optional) {
            diags_.error("S0018", mod_.exprs[s.init_expr].span,
                         "'guard let' requires an optional expression, found '" +
                             types_.format_type(opt_ty) + "'");
          } else {
            inner_ty = types_.info(opt_ty).inner;
          }
        }
        res_.stmt_var_types[sid] = inner_ty;
        bool else_ret = false;
        check_stmt(s.else_body, else_ret);
        if (!stmt_unconditionally_exits(s.else_body)) {
          diags_.error("S0033", mod_.stmts[s.else_body].span,
                       "'guard' else body must exit scope via return, throw, break, or continue");
        }
        define_local(Binding{s.var_name, inner_ty, s.is_mutable,
                             OwnershipMod::Default, s.span});
      } else {
        TypeId ct = check_expr(s.cond, types_.bool_ty());
        if (ct != types_.bool_ty() && ct != types_.error_ty()) {
          diags_.error("S0012", mod_.exprs[s.cond].span,
                       "guard condition must have type Bool, found '" +
                           types_.format_type(ct) + "'");
        }
        bool else_ret = false;
        check_stmt(s.else_body, else_ret);
        if (!stmt_unconditionally_exits(s.else_body)) {
          diags_.error("S0033", mod_.stmts[s.else_body].span,
                       "'guard' else body must exit scope via return, throw, break, or continue");
        }
      }
      break;
    }
    case StmtKind::RepeatWhile: {
      ++loop_depth_;
      bool body_ret = false;
      check_stmt(s.then_body, body_ret);
      --loop_depth_;
      TypeId ct = check_expr(s.cond, types_.bool_ty());
      if (ct != types_.bool_ty() && ct != types_.error_ty()) {
        diags_.error("S0012", mod_.exprs[s.cond].span,
                     "repeat-while condition must have type Bool, found '" +
                         types_.format_type(ct) + "'");
      }
      break;
    }
    case StmtKind::While: {
      if (s.var_name != kInvalidSymbolId) {
        TypeId opt_ty = synth_expr(s.init_expr);
        TypeId inner_ty = types_.error_ty();
        if (opt_ty != types_.error_ty()) {
          if (types_.info(opt_ty).kind != TypeKind::Optional) {
            diags_.error("S0018", mod_.exprs[s.init_expr].span,
                         "'while let' requires an optional expression, found '" +
                             types_.format_type(opt_ty) + "'");
          } else {
            inner_ty = types_.info(opt_ty).inner;
          }
        }
        res_.stmt_var_types[sid] = inner_ty;
        push_scope();
        define_local(Binding{s.var_name, inner_ty, s.is_mutable,
                             OwnershipMod::Default, s.span});
        ++loop_depth_;
        bool body_ret = false;
        check_stmt(s.then_body, body_ret);
        --loop_depth_;
        pop_scope();
        break;
      }
      TypeId ct = check_expr(s.cond, types_.bool_ty());
      if (ct != types_.bool_ty() && ct != types_.error_ty()) {
        diags_.error("S0012", mod_.exprs[s.cond].span,
                     "while condition must have type Bool, found '" +
                         types_.format_type(ct) + "'");
      }
      for (ExprId inv : s.invariants) {
        TypeId it = check_expr(inv, types_.bool_ty());
        if (it != types_.bool_ty() && it != types_.error_ty()) {
          diags_.error("S0020", mod_.exprs[inv].span, "loop invariant must be Bool");
        }
      }
      if (s.decreases != kInvalidExpr) {
        TypeId dt = synth_expr(s.decreases);
        if (!types_.is_integer(dt) && dt != types_.error_ty()) {
          diags_.error("S0021", mod_.exprs[s.decreases].span,
                       "loop decreases measure must be integer");
        }
      }
      ++loop_depth_;
      bool body_ret = false;
      check_stmt(s.then_body, body_ret);
      --loop_depth_;
      break;
    }
    case StmtKind::ForIn: {
      TypeId elem_ty = types_.error_ty();
      if (s.init_expr != kInvalidExpr &&
          mod_.exprs[s.init_expr].kind == ExprKind::Binary &&
          (mod_.exprs[s.init_expr].binary_op == BinaryOp::RangeHalfOpen ||
           mod_.exprs[s.init_expr].binary_op == BinaryOp::RangeClosed)) {
        const Expr &rng = mod_.exprs[s.init_expr];
        TypeId lt = synth_expr(rng.lhs);
        if (lt != types_.error_ty()) {
          TypeId rt = check_expr(rng.rhs, lt);
          if (rt != types_.error_ty()) {
            if (!types_.is_integer(lt)) {
              diags_.error("S0017", rng.span,
                           "for-in range bounds must have an integer type, found '" +
                               types_.format_type(lt) + "'");
            } else {
              elem_ty = lt;
            }
          }
        }
        res_.expr_types[s.init_expr] = elem_ty;
      } else if (s.init_expr != kInvalidExpr) {
        TypeId seq_ty = synth_expr(s.init_expr);
        if (seq_ty != types_.error_ty()) {
          if (types_.info(seq_ty).kind == TypeKind::Array) {
            elem_ty = types_.info(seq_ty).inner;
          } else {
            diags_.error("S0024", s.span,
                         "'for ... in' requires an integer range or [T] array, found '" +
                             types_.format_type(seq_ty) + "'");
          }
        }
      } else {
        diags_.error("S0024", s.span,
                     "'for ... in' requires an integer range or [T] array");
      }
      res_.stmt_var_types[sid] = elem_ty;
      push_scope();
      if (s.var_name != sym_underscore_) {
        define_local(Binding{s.var_name, elem_ty, false, OwnershipMod::Default, s.span});
      }
      for (ExprId inv : s.invariants) {
        TypeId it = check_expr(inv, types_.bool_ty());
        if (it != types_.bool_ty() && it != types_.error_ty()) {
          diags_.error("S0020", mod_.exprs[inv].span, "loop invariant must be Bool");
        }
      }
      ++loop_depth_;
      bool body_ret = false;
      check_stmt(s.then_body, body_ret);
      --loop_depth_;
      pop_scope();
      break;
    }
    case StmtKind::Switch: {
      TypeId subj_ty = synth_expr(s.cond);
      if (subj_ty == types_.error_ty()) break;
      const TypeInfo &sti = types_.info(subj_ty);
      bool all_cases_return = !s.switch_cases.empty();
      bool has_default = false;
      std::vector<uint32_t> case_tags(s.switch_cases.size(), 0);

      if (sti.kind == TypeKind::Enum) {
        std::vector<bool> covered(sti.variants.size(), false);
        for (size_t ci = 0; ci < s.switch_cases.size(); ++ci) {
          const SwitchCase &sc = s.switch_cases[ci];
          bool case_ret = false;
          if (sc.is_default) {
            if (has_default) {
              diags_.error("S0026", sc.span, "duplicate 'default' case in switch");
            }
            has_default = true;
            push_scope();
            for (StmtId bs : sc.body) {
              bool r = false;
              check_stmt(bs, r);
              if (r) case_ret = true;
            }
            pop_scope();
          } else {
            if (sc.is_int_pattern) {
              diags_.error("S0018", sc.span,
                           "integer case pattern cannot match enum '" +
                               types_.format_type(subj_ty) + "'");
              all_cases_return = false;
              continue;
            }
            if (sc.enum_type_name != kInvalidSymbolId &&
                sc.enum_type_name != sti.name) {
              diags_.error("S0018", sc.span,
                           "switch case enum '" +
                               std::string(interner_.str(sc.enum_type_name)) +
                               "' does not match subject '" +
                               types_.format_type(subj_ty) + "'");
              all_cases_return = false;
              continue;
            }
            const EnumVariantInfo *found = nullptr;
            for (const auto &v : sti.variants) {
              if (v.name == sc.variant_name) {
                found = &v;
                break;
              }
            }
            if (!found) {
              diags_.error("S0019", sc.span,
                           "enum '" + types_.format_type(subj_ty) +
                               "' has no case '" +
                               std::string(interner_.str(sc.variant_name)) + "'");
              all_cases_return = false;
              continue;
            }
            if (covered[found->tag]) {
              diags_.error("S0026", sc.span,
                           "duplicate switch case '" +
                               std::string(interner_.str(sc.variant_name)) + "'");
            }
            covered[found->tag] = true;
            case_tags[ci] = found->tag;
            if (!sc.bindings.empty() &&
                sc.bindings.size() != found->payload_types.size()) {
              diags_.error("S0019", sc.span,
                           "case '" + std::string(interner_.str(sc.variant_name)) +
                               "' expects " +
                               std::to_string(found->payload_types.size()) +
                               " payload binding(s), found " +
                               std::to_string(sc.bindings.size()));
            }
            push_scope();
            for (size_t bi = 0;
                 bi < sc.bindings.size() && bi < found->payload_types.size(); ++bi) {
              if (sc.bindings[bi] != sym_underscore_) {
                define_local(Binding{sc.bindings[bi], found->payload_types[bi], false,
                                     OwnershipMod::Default, sc.span});
              }
            }
            for (StmtId bs : sc.body) {
              bool r = false;
              check_stmt(bs, r);
              if (r) case_ret = true;
            }
            pop_scope();
          }
          if (!case_ret) all_cases_return = false;
        }
        bool exhaustive = has_default;
        if (!has_default) {
          exhaustive = true;
          for (size_t vi = 0; vi < sti.variants.size(); ++vi) {
            if (!covered[vi]) {
              exhaustive = false;
              diags_.error("S0025", s.span,
                           "switch on enum '" + types_.format_type(subj_ty) +
                               "' is not exhaustive; missing case '" +
                               std::string(interner_.str(sti.variants[vi].name)) + "'");
            }
          }
        }
        res_.switch_case_tags[sid] = std::move(case_tags);
        guarantees_return = exhaustive && all_cases_return;
      } else if (types_.is_integer(subj_ty)) {
        std::vector<std::pair<bool, uint64_t>> seen_ints;
        for (const SwitchCase &sc : s.switch_cases) {
          bool case_ret = false;
          if (sc.is_default) {
            if (has_default) {
              diags_.error("S0026", sc.span, "duplicate 'default' case in switch");
            }
            has_default = true;
          } else if (sc.is_int_pattern) {
            if (!types_.fits_int_literal(subj_ty, sc.int_value, sc.is_neg_int)) {
              diags_.error("S0016", sc.span,
                           "switch case literal overflows '" +
                               types_.format_type(subj_ty) + "'");
            }
            for (const auto &p : seen_ints) {
              if (p.first == sc.is_neg_int && p.second == sc.int_value) {
                diags_.error("S0026", sc.span, "duplicate integer case in switch");
              }
            }
            seen_ints.push_back({sc.is_neg_int, sc.int_value});
          } else {
            diags_.error("S0018", sc.span,
                         "enum pattern cannot match integer type '" +
                             types_.format_type(subj_ty) + "'");
          }
          push_scope();
          for (StmtId bs : sc.body) {
            bool r = false;
            check_stmt(bs, r);
            if (r) case_ret = true;
          }
          pop_scope();
          if (!case_ret) all_cases_return = false;
        }
        if (!has_default) {
          diags_.error("S0025", s.span,
                       "switch on integer type '" + types_.format_type(subj_ty) +
                           "' requires a 'default' case");
        }
        guarantees_return = has_default && all_cases_return;
      } else {
        diags_.error("S0018", s.span,
                     "switch subject must be an enum or integer type, found '" +
                         types_.format_type(subj_ty) + "'");
      }
      break;
    }
    case StmtKind::DoCatch: {
      TypeId prev_err = current_error_ty_;
      bool prev_do = in_do_block_;
      TypeId prev_inferred = do_inferred_err_ty_;

      in_do_block_ = true;
      current_error_ty_ = kInvalidTypeId;
      do_inferred_err_ty_ = kInvalidTypeId;
      bool do_ret = false;
      check_stmt(s.then_body, do_ret);
      TypeId caught_ty = (do_inferred_err_ty_ != kInvalidTypeId)
                             ? do_inferred_err_ty_
                             : types_.i64_ty();
      res_.stmt_var_types[sid] = caught_ty;

      current_error_ty_ = prev_err;
      in_do_block_ = prev_do;
      do_inferred_err_ty_ = prev_inferred;

      push_scope();
      if (s.var_name != kInvalidSymbolId && s.var_name != sym_underscore_) {
        define_local(Binding{s.var_name, caught_ty, false, OwnershipMod::Default, s.span});
      }
      bool catch_ret = false;
      check_stmt(s.else_body, catch_ret);
      pop_scope();
      guarantees_return = do_ret && catch_ret;
      break;
    }
    case StmtKind::Return: {
      if (defer_depth_ > 0) {
        diags_.error("S0025", s.span, "cannot 'return' out of a 'defer' block");
      }
      if (s.value == kInvalidExpr) {
        if (current_return_ty_ != types_.void_ty()) {
          diags_.error("S0013", s.span,
                       "non-void function must return a value of type '" +
                           types_.format_type(current_return_ty_) + "'");
        }
      } else {
        if (current_return_ty_ == types_.void_ty()) {
          diags_.error("S0013", s.span, "void function cannot return a value");
        } else {
          check_expr(s.value, current_return_ty_);
        }
      }
      guarantees_return = true;
      break;
    }
    case StmtKind::Break:
    case StmtKind::Continue:
      if (loop_depth_ == 0 || (defer_depth_ > 0 && loop_depth_ <= defer_loop_base_)) {
        diags_.error("S0014", s.span,
                     s.kind == StmtKind::Break
                         ? (defer_depth_ > 0 ? "cannot 'break' out of a 'defer' block"
                                             : "'break' outside loop")
                         : (defer_depth_ > 0 ? "cannot 'continue' out of a 'defer' block"
                                             : "'continue' outside loop"));
      }
      break;
    case StmtKind::Unsafe: {
      bool prev = in_unsafe_block_;
      in_unsafe_block_ = true;
      check_stmt(s.then_body, guarantees_return);
      in_unsafe_block_ = prev;
      break;
    }
    case StmtKind::Assert:
    case StmtKind::Assume: {
      if (s.kind == StmtKind::Assume && !in_unsafe_block_) {
        diags_.error("S0022", s.span,
                     "'assume' is only permitted inside an 'unsafe' block");
      }
      TypeId ct = check_expr(s.cond, types_.bool_ty());
      if (ct != types_.bool_ty() && ct != types_.error_ty()) {
        diags_.error("S0020", mod_.exprs[s.cond].span,
                     "assertion/assumption condition must be Bool");
      }
      break;
    }
    case StmtKind::Assign: {
      TypeId lhs_ty = synth_expr(s.target);
      check_lvalue_mutable(s.target, s.span);
      if (lhs_ty != types_.error_ty()) {
        TypeId rhs_ty = check_expr(s.value, lhs_ty);
        if (s.assign_op != AssignOp::Assign && !types_.is_numeric(lhs_ty) &&
            rhs_ty != types_.error_ty()) {
          diags_.error("S0015", s.span,
                       "compound assignment requires numeric operand");
        }
      }
      break;
    }
    case StmtKind::Expr:
      synth_expr(s.value);
      break;
    case StmtKind::Defer: {
      uint32_t prev_base = defer_loop_base_;
      defer_loop_base_ = loop_depth_;
      ++defer_depth_;
      bool unused_ret = false;
      check_stmt(s.then_body, unused_ret);
      --defer_depth_;
      defer_loop_base_ = prev_base;
      break;
    }
    case StmtKind::Throw: {
      if (defer_depth_ > 0) {
        diags_.error("S0025", s.span, "cannot 'throw' out of a 'defer' block");
      }
      if (!in_do_block_ && current_error_ty_ == kInvalidTypeId) {
        diags_.error("S0027", s.span,
                     "'throw' is only allowed inside a 'throws' function or 'do-catch' block");
        synth_expr(s.value);
      } else if (in_do_block_) {
        if (do_inferred_err_ty_ == kInvalidTypeId) {
          do_inferred_err_ty_ = synth_expr(s.value);
        } else {
          check_expr(s.value, do_inferred_err_ty_);
        }
      } else {
        check_expr(s.value, current_error_ty_);
      }
      guarantees_return = true;
      break;
    }
  }
}

TypeId Sema::check_expr(ExprId eid, TypeId expected) {
  if (eid == kInvalidExpr || eid >= mod_.exprs.size()) return types_.error_ty();
  if (expected == kInvalidTypeId || expected == types_.error_ty()) {
    return synth_expr(eid);
  }
  const Expr &e = mod_.exprs[eid];

  // Immediate contextual literal checking (no backtracking disjunctions!)
  if (e.kind == ExprKind::IntLit && types_.is_integer(expected)) {
    if (!types_.fits_int_literal(expected, e.int_value, false)) {
      diags_.error("S0016", e.span,
                   "integer literal overflows target type '" +
                       types_.format_type(expected) + "'");
      res_.expr_types[eid] = types_.error_ty();
      return types_.error_ty();
    }
    res_.expr_types[eid] = expected;
    return expected;
  }
  if (e.kind == ExprKind::Unary && e.unary_op == UnaryOp::Neg &&
      mod_.exprs[e.lhs].kind == ExprKind::IntLit && types_.is_integer(expected)) {
    const Expr &lit = mod_.exprs[e.lhs];
    if (!types_.fits_int_literal(expected, lit.int_value, true)) {
      diags_.error("S0016", e.span,
                   "negated integer literal overflows target type '" +
                       types_.format_type(expected) + "'");
      res_.expr_types[eid] = types_.error_ty();
      return types_.error_ty();
    }
    res_.expr_types[e.lhs] = expected;
    res_.expr_types[eid] = expected;
    return expected;
  }
  if (e.kind == ExprKind::FloatLit && types_.is_float(expected)) {
    res_.expr_types[eid] = expected;
    return expected;
  }
  if (e.kind == ExprKind::NilLit && types_.info(expected).kind == TypeKind::Optional) {
    res_.expr_types[eid] = expected;
    return expected;
  }
  if (e.kind == ExprKind::ArrayLit && types_.info(expected).kind == TypeKind::Array) {
    TypeId elem_ty = types_.info(expected).inner;
    for (ExprId el : e.elements) {
      check_expr(el, elem_ty);
    }
    res_.expr_types[eid] = expected;
    return expected;
  }
  if (e.kind == ExprKind::TupleLit && types_.info(expected).kind == TypeKind::Tuple) {
    const TypeInfo &eti = types_.info(expected);
    if (e.elements.size() == eti.fields.size()) {
      for (size_t i = 0; i < e.elements.size(); ++i) {
        check_expr(e.elements[i], eti.fields[i].type);
      }
      res_.expr_types[eid] = expected;
      return expected;
    }
  }
  if (e.kind == ExprKind::Closure && types_.info(expected).kind == TypeKind::Function) {
    return check_closure(eid, expected);
  }

  // Propagate expected numeric type into homogeneous binary expressions locally.
  if (e.kind == ExprKind::Binary) {
    switch (e.binary_op) {
      case BinaryOp::Add:
      case BinaryOp::Sub:
      case BinaryOp::Mul:
      case BinaryOp::Div:
      case BinaryOp::Rem:
      case BinaryOp::AddWrap:
      case BinaryOp::SubWrap:
      case BinaryOp::MulWrap:
      case BinaryOp::BitAnd:
      case BinaryOp::BitOr:
      case BinaryOp::BitXor:
      case BinaryOp::Shl:
      case BinaryOp::Shr:
        if (types_.is_numeric(expected)) {
          TypeId lt = check_expr(e.lhs, expected);
          TypeId rt = check_expr(e.rhs, expected);
          if (lt == types_.error_ty() || rt == types_.error_ty()) {
            res_.expr_types[eid] = types_.error_ty();
            return types_.error_ty();
          }
          if ((e.binary_op == BinaryOp::BitAnd || e.binary_op == BinaryOp::BitOr ||
               e.binary_op == BinaryOp::BitXor || e.binary_op == BinaryOp::Shl ||
               e.binary_op == BinaryOp::Shr || e.binary_op == BinaryOp::AddWrap ||
               e.binary_op == BinaryOp::SubWrap || e.binary_op == BinaryOp::MulWrap ||
               e.binary_op == BinaryOp::Rem) &&
              !types_.is_integer(expected)) {
            diags_.error("S0017", e.span,
                         "operator requires integer operands, found '" +
                             types_.format_type(expected) + "'");
            res_.expr_types[eid] = types_.error_ty();
            return types_.error_ty();
          }
          res_.expr_types[eid] = expected;
          return expected;
        }
        break;
      default:
        break;
    }
  }

  TypeId actual = synth_expr(eid);
  if (actual == types_.error_ty()) return types_.error_ty();
  if (actual != expected) {
    // Allow T -> T? wrapping and safe Class upcasting (Sub -> Base, Sub -> Base?, Sub? -> Base?).
    if (types_.info(expected).kind == TypeKind::Optional &&
        (types_.info(expected).inner == actual ||
         types_.is_subclass_of(actual, types_.info(expected).inner))) {
      return expected;
    }
    if (types_.is_subclass_of(actual, expected)) {
      return expected;
    }
    if (types_.info(expected).kind == TypeKind::Optional &&
        types_.info(actual).kind == TypeKind::Optional &&
        types_.is_subclass_of(types_.info(actual).inner, types_.info(expected).inner)) {
      return expected;
    }
    diags_.error("S0018", e.span,
                 "type mismatch: expected '" + types_.format_type(expected) +
                     "', found '" + types_.format_type(actual) + "'");
    return types_.error_ty();
  }
  return actual;
}

TypeId Sema::check_closure(ExprId eid, TypeId expected) {
  const Expr &e = mod_.exprs[eid];
  const TypeInfo *exp_ti =
      (expected != kInvalidTypeId && expected != types_.error_ty() &&
       types_.info(expected).kind == TypeKind::Function)
          ? &types_.info(expected)
          : nullptr;

  if (exp_ti && e.closure_param_names.size() != exp_ti->param_types.size()) {
    diags_.error("S0019", e.span,
                 "closure expects " + std::to_string(exp_ti->param_types.size()) +
                     " parameter(s), found " +
                     std::to_string(e.closure_param_names.size()));
    res_.expr_types[eid] = types_.error_ty();
    return types_.error_ty();
  }

  std::vector<TypeId> ptypes;
  ptypes.reserve(e.closure_param_names.size());
  for (size_t i = 0; i < e.closure_param_names.size(); ++i) {
    TypeId pt = types_.error_ty();
    if (i < e.closure_param_types.size() &&
        e.closure_param_types[i] != kInvalidTypeRef) {
      pt = resolve_type_ref(e.closure_param_types[i]);
      if (exp_ti && pt != types_.error_ty() && pt != exp_ti->param_types[i]) {
        diags_.error("S0018", e.span,
                     "closure parameter type mismatch: expected '" +
                         types_.format_type(exp_ti->param_types[i]) + "', found '" +
                         types_.format_type(pt) + "'");
      }
    } else if (exp_ti) {
      pt = exp_ti->param_types[i];
    } else {
      diags_.error("S0018", e.span,
                   "closure parameter '" +
                       std::string(interner_.str(e.closure_param_names[i])) +
                       "' requires an explicit type annotation or function type context");
    }
    ptypes.push_back(pt);
  }

  TypeId ret_ty = kInvalidTypeId;
  if (e.closure_ret != kInvalidTypeRef) {
    ret_ty = resolve_type_ref(e.closure_ret);
  } else if (exp_ti) {
    ret_ty = exp_ti->return_type;
  }

  // Save enclosing function context.
  TypeId saved_ret = current_return_ty_;
  TypeId saved_err = current_error_ty_;
  bool saved_do = in_do_block_;
  bool saved_try = inside_try_;
  bool saved_await = inside_await_;
  bool saved_async = in_async_func_;
  bool saved_init = in_init_;
  uint32_t saved_loop = loop_depth_;
  uint32_t saved_defer = defer_depth_;
  uint32_t saved_defer_base = defer_loop_base_;

  current_error_ty_ = kInvalidTypeId;
  in_do_block_ = false;
  inside_try_ = false;
  inside_await_ = false;
  in_async_func_ = false;
  in_init_ = false;
  loop_depth_ = 0;
  defer_depth_ = 0;
  defer_loop_base_ = 0;

  closure_stack_.push_back(ClosureFrame{scopes_.size(), {}, {}});
  push_scope();
  for (size_t i = 0; i < e.closure_param_names.size(); ++i) {
    define_local(Binding{e.closure_param_names[i], ptypes[i], false,
                         OwnershipMod::Default, e.span});
  }

  ExprId implicit_ret = kInvalidExpr;
  const Stmt &body = mod_.stmts[e.closure_body];
  bool single_expr = (body.kind == StmtKind::Block && body.stmts.size() == 1 &&
                      mod_.stmts[body.stmts[0]].kind == StmtKind::Expr);
  if (single_expr && (ret_ty == kInvalidTypeId || ret_ty != types_.void_ty())) {
    ExprId se = mod_.stmts[body.stmts[0]].value;
    TypeId st = (ret_ty != kInvalidTypeId) ? check_expr(se, ret_ty) : synth_expr(se);
    if (ret_ty == kInvalidTypeId) ret_ty = st;
    if (ret_ty != types_.void_ty()) implicit_ret = se;
  } else {
    if (ret_ty == kInvalidTypeId) ret_ty = types_.void_ty();
    current_return_ty_ = ret_ty;
    bool body_ret = false;
    check_stmt(e.closure_body, body_ret);
    if (ret_ty != types_.void_ty() && !body_ret) {
      diags_.error("S0008", e.span,
                   "missing return in closure returning '" +
                       types_.format_type(ret_ty) + "'");
    }
  }

  pop_scope();
  ClosureFrame cf = std::move(closure_stack_.back());
  closure_stack_.pop_back();

  current_return_ty_ = saved_ret;
  current_error_ty_ = saved_err;
  in_do_block_ = saved_do;
  inside_try_ = saved_try;
  inside_await_ = saved_await;
  in_async_func_ = saved_async;
  in_init_ = saved_init;
  loop_depth_ = saved_loop;
  defer_depth_ = saved_defer;
  defer_loop_base_ = saved_defer_base;

  if (ret_ty == kInvalidTypeId) ret_ty = types_.error_ty();
  for (TypeId pt : ptypes) {
    if (pt == types_.error_ty()) {
      res_.expr_types[eid] = types_.error_ty();
      return types_.error_ty();
    }
  }
  if (ret_ty == types_.error_ty()) {
    res_.expr_types[eid] = types_.error_ty();
    return types_.error_ty();
  }

  TypeId fn_ty = types_.intern_function(ptypes, ret_ty);
  uint32_t cid = closure_counter_++;
  ClosureInfo ci;
  ci.func_type = fn_ty;
  ci.param_names = e.closure_param_names;
  ci.param_types = std::move(ptypes);
  ci.return_type = ret_ty;
  ci.captures = std::move(cf.captures);
  ci.implicit_ret_expr = implicit_ret;
  ci.link_name = "awl_clos_" + std::to_string(cid);

  if (!ci.captures.empty()) {
    TypeInfo env_ti;
    env_ti.kind = TypeKind::Class;
    env_ti.name = interner_.intern("ClosureEnv_" + std::to_string(cid));
    env_ti.size = 8;
    env_ti.align = 8;
    uint32_t offset = 16;
    uint32_t max_align = 8;
    for (const auto &cap : ci.captures) {
      const TypeInfo &cti = types_.info(cap.type);
      uint32_t fa = std::max<uint32_t>(1, cti.align);
      offset = align_up(offset, fa);
      env_ti.fields.push_back(FieldLayout{cap.name, cap.type, offset, false,
                                          false, kInvalidExpr, false});
      offset += cti.size;
      max_align = std::max(max_align, fa);
    }
    env_ti.instance_align = max_align;
    env_ti.instance_size = align_up(offset, max_align);
    ci.env_type = types_.register_nominal(std::move(env_ti));
    res_.closure_env_types.push_back(ci.env_type);
  }

  res_.closures[eid] = std::move(ci);
  res_.expr_types[eid] = fn_ty;
  return fn_ty;
}

TypeId Sema::check_indirect_call(const Expr &e, ExprId eid, TypeId fn_ty) {
  const TypeInfo &fti = types_.info(fn_ty);
  if (e.call_args.size() != fti.param_types.size()) {
    diags_.error("S0019", e.span,
                 "function value expects " + std::to_string(fti.param_types.size()) +
                     " argument(s), found " + std::to_string(e.call_args.size()));
    return types_.error_ty();
  }
  ResolvedCall rc;
  rc.kind = CallTargetKind::Indirect;
  rc.target_type = fn_ty;
  rc.receiver = e.lhs;
  for (size_t i = 0; i < fti.param_types.size(); ++i) {
    check_expr(e.call_args[i].value, fti.param_types[i]);
    rc.ordered_args.push_back(e.call_args[i].value);
  }
  res_.calls[eid] = std::move(rc);
  return fti.return_type;
}

TypeId Sema::check_call(const Expr &e, ExprId eid) {
  const Expr &callee = mod_.exprs[e.lhs];

  auto check_sig_args = [&](const FuncSig &sig, ResolvedCall &rc,
                            const std::string &display_name) -> bool {
    if (has_flag(sig.flags, DeclFlags::MainActor) && !in_main_actor_ &&
        !in_unsafe_block_) {
      diags_.error("S0029", e.span,
                   "call to @MainActor " + display_name +
                       " requires caller to be @MainActor or inside 'unsafe'");
    }
    if (has_flag(sig.flags, DeclFlags::Async)) {
      if (!in_async_func_) {
        diags_.error("S0030", e.span,
                     "cannot call async " + display_name +
                         " from a synchronous function");
      } else if (!inside_await_) {
        diags_.error("S0030", e.span,
                     "call to async " + display_name +
                         " must be marked with 'await'");
      }
    }
    if (sig.can_throw) {
      if (!inside_try_) {
        diags_.error("S0027", e.span,
                     "call to throwing " + display_name + " must be marked with 'try'");
      }
      if (!in_do_block_ && current_error_ty_ == kInvalidTypeId) {
        diags_.error("S0027", e.span,
                     "throwing call to " + display_name +
                         " is not enclosed in a 'throws' function or 'do-catch' block");
      } else if (in_do_block_) {
        if (do_inferred_err_ty_ == kInvalidTypeId) {
          do_inferred_err_ty_ = sig.error_type;
        } else if (do_inferred_err_ty_ != sig.error_type &&
                   sig.error_type != types_.error_ty()) {
          diags_.error("S0018", e.span,
                       "mismatched error type in 'do' block: expected '" +
                           types_.format_type(do_inferred_err_ty_) + "', found '" +
                           types_.format_type(sig.error_type) + "'");
        }
      } else if (current_error_ty_ != sig.error_type &&
                 sig.error_type != types_.error_ty()) {
        diags_.error("S0018", e.span,
                     "thrown error type '" + types_.format_type(sig.error_type) +
                         "' does not match function error type '" +
                         types_.format_type(current_error_ty_) + "'");
      }
      rc.can_throw = true;
      rc.error_type = sig.error_type;
    }
    size_t min_required = sig.param_types.size();
    while (min_required > 0 && min_required <= sig.param_defaults.size() &&
           sig.param_defaults[min_required - 1] != kInvalidExpr) {
      --min_required;
    }
    if (e.call_args.size() < min_required || e.call_args.size() > sig.param_types.size()) {
      diags_.error("S0019", e.span,
                   display_name + " expects " +
                       (min_required == sig.param_types.size()
                            ? std::to_string(sig.param_types.size())
                            : (std::to_string(min_required) + ".." +
                               std::to_string(sig.param_types.size()))) +
                       " argument(s), found " + std::to_string(e.call_args.size()));
      return false;
    }
    bool saved_try = inside_try_;
    bool saved_await = inside_await_;
    inside_try_ = false;
    inside_await_ = false;
    for (size_t i = 0; i < sig.param_types.size(); ++i) {
      if (i >= e.call_args.size()) {
        ExprId def_expr = sig.param_defaults[i];
        check_expr(def_expr, sig.param_types[i]);
        rc.ordered_args.push_back(def_expr);
        continue;
      }
      SymbolId expected_lbl = sig.param_labels[i];
      if (e.call_args[i].label != kInvalidSymbolId &&
          (expected_lbl == sym_underscore_ || e.call_args[i].label != expected_lbl)) {
        diags_.error("S0019", e.call_args[i].span,
                     "argument label '" +
                         std::string(interner_.str(e.call_args[i].label)) +
                         "' does not match parameter '" +
                         std::string(interner_.str(expected_lbl)) + "'");
      }
      ExprId arg_expr = e.call_args[i].value;
      if (sig.param_ownership[i] == OwnershipMod::Inout) {
        ExprId target = arg_expr;
        if (mod_.exprs[arg_expr].kind == ExprKind::Unary &&
            mod_.exprs[arg_expr].unary_op == UnaryOp::Inout) {
          target = mod_.exprs[arg_expr].lhs;
        }
        synth_expr(target);
        check_lvalue_mutable(target, e.call_args[i].span);
      }
      check_expr(arg_expr, sig.param_types[i]);
      rc.ordered_args.push_back(arg_expr);
    }
    inside_try_ = saved_try;
    inside_await_ = saved_await;
    return true;
  };

  if (callee.kind == ExprKind::Member) {
    // Check enum payload constructor call: EnumName.variant(arg0, ...)
    if (mod_.exprs[callee.lhs].kind == ExprKind::Ident) {
      auto nit = res_.named_types.find(mod_.exprs[callee.lhs].ident);
      if (nit != res_.named_types.end() &&
          types_.info(nit->second).kind == TypeKind::Enum) {
        TypeId etid = nit->second;
        const TypeInfo &eti = types_.info(etid);
        for (const auto &v : eti.variants) {
          if (v.name == callee.ident) {
            if (e.call_args.size() != v.payload_types.size()) {
              diags_.error("S0019", e.span,
                           "enum case '" + types_.format_type(etid) + "." +
                               std::string(interner_.str(v.name)) + "' expects " +
                               std::to_string(v.payload_types.size()) +
                               " payload argument(s), found " +
                               std::to_string(e.call_args.size()));
              return types_.error_ty();
            }
            ResolvedCall rc;
            rc.kind = CallTargetKind::EnumVariant;
            rc.target_type = etid;
            rc.variant_tag = v.tag;
            for (size_t i = 0; i < v.payload_types.size(); ++i) {
              check_expr(e.call_args[i].value, v.payload_types[i]);
              rc.ordered_args.push_back(e.call_args[i].value);
            }
            res_.calls[eid] = std::move(rc);
            return etid;
          }
        }
        diags_.error("S0019", callee.span,
                     "enum '" + types_.format_type(etid) + "' has no case '" +
                         std::string(interner_.str(callee.ident)) + "'");
        return types_.error_ty();
      }
    }

    TypeId base_ty = synth_expr(callee.lhs);
    if (base_ty == types_.error_ty()) return types_.error_ty();
    if (types_.info(base_ty).kind == TypeKind::Array) {
      TypeId elem_ty = types_.info(base_ty).inner;
      std::string_view mname = interner_.str(callee.ident);
      if (mname == "append") {
        if (e.call_args.size() != 1) {
          diags_.error("S0019", e.span, "array.append expects 1 argument");
          return types_.error_ty();
        }
        check_expr(e.call_args[0].value, elem_ty);
        ResolvedCall rc;
        rc.kind = CallTargetKind::ArrayAppend;
        rc.target_type = base_ty;
        rc.receiver = callee.lhs;
        rc.ordered_args.push_back(e.call_args[0].value);
        res_.calls[eid] = std::move(rc);
        return types_.void_ty();
      }
      if (mname == "pop") {
        if (!e.call_args.empty()) {
          diags_.error("S0019", e.span, "array.pop expects 0 arguments");
          return types_.error_ty();
        }
        ResolvedCall rc;
        rc.kind = CallTargetKind::ArrayPop;
        rc.target_type = base_ty;
        rc.receiver = callee.lhs;
        res_.calls[eid] = std::move(rc);
        return elem_ty;
      }
    }
    if (types_.info(base_ty).kind == TypeKind::TaskGroup) {
      std::string_view mname = interner_.str(callee.ident);
      if (mname == "add") {
        if (e.call_args.size() != 1) {
          diags_.error("S0019", e.span, "TaskGroup.add expects 1 closure argument '() -> Void'");
          return types_.error_ty();
        }
        TypeId fn_void = types_.intern_function({}, types_.void_ty());
        ExprId arg_e = e.call_args[0].value;
        check_expr(arg_e, fn_void);
        auto cit = res_.closures.find(arg_e);
        if (cit != res_.closures.end()) {
          for (const auto &cap : cit->second.captures) {
            if (!types_.is_sendable(cap.type)) {
              diags_.error("S0036", e.span,
                           "cannot capture non-Sendable type '" +
                               types_.format_type(cap.type) + "' ('" +
                               std::string(interner_.str(cap.name)) +
                               "') across concurrent TaskGroup boundary");
            }
          }
        }
        ResolvedCall rc;
        rc.kind = CallTargetKind::TaskGroupAdd;
        rc.target_type = base_ty;
        rc.receiver = callee.lhs;
        rc.ordered_args.push_back(arg_e);
        res_.calls[eid] = std::move(rc);
        return types_.void_ty();
      }
      if (mname == "waitAll") {
        if (!e.call_args.empty()) {
          diags_.error("S0019", e.span, "TaskGroup.waitAll expects 0 arguments");
          return types_.error_ty();
        }
        ResolvedCall rc;
        rc.kind = CallTargetKind::TaskGroupWait;
        rc.target_type = base_ty;
        rc.receiver = callee.lhs;
        res_.calls[eid] = std::move(rc);
        return types_.void_ty();
      }
      if (mname == "cancel") {
        if (!e.call_args.empty()) {
          diags_.error("S0019", e.span, "TaskGroup.cancel expects 0 arguments");
          return types_.error_ty();
        }
        ResolvedCall rc;
        rc.kind = CallTargetKind::TaskGroupCancel;
        rc.target_type = base_ty;
        rc.receiver = callee.lhs;
        res_.calls[eid] = std::move(rc);
        return types_.void_ty();
      }
    }
    auto mit = res_.methods.find(base_ty);
    if (mit != res_.methods.end()) {
      auto fn_it = mit->second.find(callee.ident);
      if (fn_it != mit->second.end()) {
        const FuncSig &sig = res_.func_sigs.at(fn_it->second);
        if (has_flag(sig.flags, DeclFlags::Private) && current_self_ty_ != base_ty) {
          diags_.error("S0032", callee.span,
                       "method '" + types_.format_type(base_ty) + "." +
                           std::string(interner_.str(callee.ident)) +
                           "' is private and inaccessible here");
        }
        ResolvedCall rc;
        rc.kind = CallTargetKind::Method;
        rc.func_decl = sig.decl_id;
        rc.target_type = base_ty;
        rc.receiver = callee.lhs;
        // Virtual dispatch for non-final non-private class methods (except `super.m()`
        // and final classes/methods, which devirtualize directly to CallDirect!).
        const TypeInfo &recv_ti = types_.info(base_ty);
        if (recv_ti.kind == TypeKind::Class && !recv_ti.is_final &&
            !has_flag(sig.flags, DeclFlags::Final) &&
            !has_flag(sig.flags, DeclFlags::Private) &&
            !sig.can_throw &&
            mod_.exprs[callee.lhs].kind != ExprKind::Super) {
          for (uint32_t vs = 0; vs < recv_ti.vtable.size(); ++vs) {
            if (recv_ti.vtable[vs].name == callee.ident) {
              rc.kind = CallTargetKind::VirtualMethod;
              rc.vtable_slot = vs;
              break;
            }
          }
        }
        if (!check_sig_args(sig, rc,
                            "method '" + types_.format_type(base_ty) + "." +
                                std::string(interner_.str(callee.ident)) + "'")) {
          return types_.error_ty();
        }
        res_.calls[eid] = std::move(rc);
        return sig.return_type;
      }
    }
    // Check if member is a function-typed field (e.g. `obj.callback(x)`).
    const TypeInfo &bti = types_.info(base_ty);
    if (bti.kind == TypeKind::Struct || bti.kind == TypeKind::Class ||
        bti.kind == TypeKind::Tuple) {
      for (uint32_t fi = 0; fi < bti.fields.size(); ++fi) {
        if (bti.fields[fi].name == callee.ident &&
            types_.info(bti.fields[fi].type).kind == TypeKind::Function) {
          TypeId fty = synth_expr(e.lhs);
          if (fty == types_.error_ty()) return types_.error_ty();
          return check_indirect_call(e, eid, fty);
        }
      }
    }
    diags_.error("S0019", callee.span,
                 "type '" + types_.format_type(base_ty) + "' has no method '" +
                     std::string(interner_.str(callee.ident)) + "'");
    return types_.error_ty();
  }

  if (callee.kind != ExprKind::Ident) {
    TypeId cty = synth_expr(e.lhs);
    if (cty == types_.error_ty()) return types_.error_ty();
    if (types_.info(cty).kind == TypeKind::Function) {
      return check_indirect_call(e, eid, cty);
    }
    diags_.error("S0019", callee.span,
                 "cannot call value of non-function type '" +
                     types_.format_type(cty) + "'");
    return types_.error_ty();
  }
  SymbolId name = callee.ident;

  // Local variable of function type (e.g. closure parameter or local `let f = { ... }`)
  {
    size_t depth = 0;
    if (const Binding *lb = lookup_local_with_depth(name, depth)) {
      if (lb->type != types_.error_ty() &&
          types_.info(lb->type).kind == TypeKind::Function) {
        record_capture(name, lb->type, depth);
        res_.expr_types[e.lhs] = lb->type;
        return check_indirect_call(e, eid, lb->type);
      }
    }
  }

  if (name == sym_old_) {
    if (!in_ensures_clause_) {
      diags_.error("S0020", e.span, "'old(...)' is only permitted inside an 'ensures' clause");
      return types_.error_ty();
    }
    if (e.call_args.size() != 1) {
      diags_.error("S0019", e.span, "'old' expects exactly 1 argument");
      return types_.error_ty();
    }
    TypeId inner_ty = synth_expr(e.call_args[0].value);
    ResolvedCall rc;
    rc.kind = CallTargetKind::BuiltinOld;
    rc.ordered_args.push_back(e.call_args[0].value);
    res_.calls[eid] = std::move(rc);
    return inner_ty;
  }

  if (name == sym_task_group_) {
    if (!e.call_args.empty()) {
      diags_.error("S0019", e.span, "'TaskGroup()' expects 0 arguments");
      return types_.error_ty();
    }
    ResolvedCall rc;
    rc.kind = CallTargetKind::TaskGroupNew;
    rc.target_type = types_.task_group_ty();
    res_.calls[eid] = std::move(rc);
    return types_.task_group_ty();
  }

  if (name == sym_task_run_) {
    if (!in_async_func_) {
      diags_.error("S0030", e.span,
                   "cannot call async 'taskRun' from a synchronous function");
    } else if (!inside_await_) {
      diags_.error("S0030", e.span,
                   "call to async 'taskRun' must be marked with 'await'");
    }
    if (e.call_args.size() != 1) {
      diags_.error("S0019", e.span, "'taskRun' expects 1 closure argument '() -> Int64'");
      return types_.error_ty();
    }
    TypeId fn_i64 = types_.intern_function({}, types_.i64_ty());
    ExprId arg_e = e.call_args[0].value;
    bool saved_await = inside_await_;
    inside_await_ = false;
    check_expr(arg_e, fn_i64);
    inside_await_ = saved_await;
    auto cit = res_.closures.find(arg_e);
    if (cit != res_.closures.end()) {
      for (const auto &cap : cit->second.captures) {
        if (!types_.is_sendable(cap.type)) {
          diags_.error("S0036", e.span,
                       "cannot capture non-Sendable type '" +
                           types_.format_type(cap.type) + "' ('" +
                           std::string(interner_.str(cap.name)) +
                           "') across concurrent taskRun boundary");
        }
      }
    }
    ResolvedCall rc;
    rc.kind = CallTargetKind::TaskRun;
    rc.target_type = types_.i64_ty();
    rc.ordered_args.push_back(arg_e);
    res_.calls[eid] = std::move(rc);
    return types_.i64_ty();
  }

  if (name == sym_cstr_) {
    if (!in_unsafe_block_) {
      diags_.error("S0023", e.span, "obtaining raw C string pointer via 'cstr' requires 'unsafe'");
    }
    if (e.call_args.size() != 1) {
      diags_.error("S0019", e.span, "'cstr' expects exactly 1 String argument");
      return types_.error_ty();
    }
    check_expr(e.call_args[0].value, types_.string_ty());
    ResolvedCall rc;
    rc.kind = CallTargetKind::BuiltinCStr;
    rc.ordered_args.push_back(e.call_args[0].value);
    res_.calls[eid] = std::move(rc);
    return types_.raw_ptr_ty();
  }

  // Builtin print helpers for early executable verification
  if (name == sym_print_int_ || name == sym_print_float_ || name == sym_print_str_) {
    if (e.call_args.size() != 1) {
      diags_.error("S0019", e.span, "builtin print expects exactly 1 argument");
      return types_.error_ty();
    }
    TypeId expected = (name == sym_print_int_)     ? types_.i64_ty()
                      : (name == sym_print_float_) ? types_.f64_ty()
                                                   : types_.string_ty();
    check_expr(e.call_args[0].value, expected);
    ResolvedCall rc;
    rc.kind = (name == sym_print_int_)     ? CallTargetKind::BuiltinPrintInt
              : (name == sym_print_float_) ? CallTargetKind::BuiltinPrintFloat
                                           : CallTargetKind::BuiltinPrintStr;
    rc.ordered_args.push_back(e.call_args[0].value);
    res_.calls[eid] = std::move(rc);
    return types_.void_ty();
  }

  // Explicit primitive numeric conversions: Float64(x), Int32(x), UInt32(x), etc.
  TypeId builtin_ty = types_.lookup_builtin(name);
  if (builtin_ty != kInvalidTypeId && types_.is_numeric(builtin_ty)) {
    if (e.call_args.size() != 1) {
      diags_.error("S0019", e.span, "numeric conversion expects 1 argument");
      return types_.error_ty();
    }
    TypeId src_ty = synth_expr(e.call_args[0].value);
    if (src_ty != types_.error_ty() && !types_.is_numeric(src_ty) &&
        src_ty != types_.bool_ty()) {
      diags_.error("S0018", e.span,
                   "cannot convert '" + types_.format_type(src_ty) + "' to '" +
                       types_.format_type(builtin_ty) + "'");
      return types_.error_ty();
    }
    ResolvedCall rc;
    rc.kind = CallTargetKind::PrimitiveCast;
    rc.target_type = builtin_ty;
    rc.ordered_args.push_back(e.call_args[0].value);
    res_.calls[eid] = std::move(rc);
    return builtin_ty;
  }

  // Struct / Class positional/labeled constructor or custom init
  auto tit = res_.named_types.find(name);
  if (tit != res_.named_types.end()) {
    TypeId tid = tit->second;
    const TypeInfo &ti = types_.info(tid);
    if (ti.kind == TypeKind::Struct || ti.kind == TypeKind::Class) {
      auto init_it = res_.inits.find(tid);
      if (ti.kind == TypeKind::Class && init_it != res_.inits.end()) {
        const FuncSig &isig = res_.func_sigs.at(init_it->second);
        ResolvedCall rc;
        rc.kind = CallTargetKind::ClassCtor;
        rc.func_decl = isig.decl_id;
        rc.target_type = tid;
        if (!check_sig_args(isig, rc, "initializer for '" + types_.format_type(tid) + "'")) {
          return types_.error_ty();
        }
        res_.calls[eid] = std::move(rc);
        return tid;
      }
      if (e.call_args.size() > ti.fields.size()) {
        diags_.error("S0019", e.span,
                     "constructor for '" + types_.format_type(tid) +
                         "' expects at most " + std::to_string(ti.fields.size()) +
                         " argument(s), found " + std::to_string(e.call_args.size()));
        return types_.error_ty();
      }
      ResolvedCall rc;
      rc.kind = (ti.kind == TypeKind::Struct) ? CallTargetKind::StructCtor
                                              : CallTargetKind::ClassCtor;
      rc.target_type = tid;
      for (size_t i = 0; i < ti.fields.size(); ++i) {
        if (i < e.call_args.size()) {
          if (e.call_args[i].label != kInvalidSymbolId &&
              e.call_args[i].label != ti.fields[i].name) {
            diags_.error("S0019", e.call_args[i].span,
                         "argument label '" +
                             std::string(interner_.str(e.call_args[i].label)) +
                             "' does not match field '" +
                             std::string(interner_.str(ti.fields[i].name)) + "'");
          }
          check_expr(e.call_args[i].value, ti.fields[i].type);
          rc.ordered_args.push_back(e.call_args[i].value);
        } else if (ti.fields[i].default_init != kInvalidExpr) {
          rc.ordered_args.push_back(ti.fields[i].default_init);
        } else {
          diags_.error("S0019", e.span,
                       "missing argument for field '" +
                           std::string(interner_.str(ti.fields[i].name)) +
                           "' in constructor for '" + types_.format_type(tid) + "'");
          return types_.error_ty();
        }
      }
      res_.calls[eid] = std::move(rc);
      return tid;
    }
  }

  // Generic struct type-inferred constructor: Pair(first: 1, second: 2.0)
  auto gsit = res_.generic_structs.find(name);
  if (gsit != res_.generic_structs.end()) {
    const Decl &gd = mod_.decls[gsit->second];
    std::vector<DeclId> field_decls;
    for (DeclId mid : gd.members) {
      if (mod_.decls[mid].kind == DeclKind::Field) field_decls.push_back(mid);
    }
    if (e.call_args.size() != field_decls.size()) {
      diags_.error("S0019", e.span,
                   "constructor for '" + std::string(interner_.str(name)) +
                       "' expects " + std::to_string(field_decls.size()) +
                       " argument(s), found " + std::to_string(e.call_args.size()));
      return types_.error_ty();
    }
    std::unordered_map<SymbolId, size_t> gp_idx;
    for (size_t i = 0; i < gd.generic_params.size(); ++i) {
      gp_idx[gd.generic_params[i].name] = i;
    }
    std::vector<TypeId> inferred(gd.generic_params.size(), kInvalidTypeId);
    for (size_t i = 0; i < field_decls.size(); ++i) {
      TypeId at = synth_expr(e.call_args[i].value);
      infer_generic_bindings(mod_.decls[field_decls[i]].field_type, at, gp_idx, inferred);
    }
    for (size_t i = 0; i < inferred.size(); ++i) {
      if (inferred[i] == kInvalidTypeId) {
        diags_.error("S0028", e.span,
                     "cannot infer generic type parameter '" +
                         std::string(interner_.str(gd.generic_params[i].name)) + "'");
        return types_.error_ty();
      }
    }
    TypeId tid = instantiate_generic_struct(gsit->second, inferred, e.span);
    if (tid == types_.error_ty()) return types_.error_ty();
    const TypeInfo &ti = types_.info(tid);
    ResolvedCall rc;
    rc.kind = CallTargetKind::StructCtor;
    rc.target_type = tid;
    for (size_t i = 0; i < ti.fields.size(); ++i) {
      if (e.call_args[i].label != kInvalidSymbolId &&
          e.call_args[i].label != ti.fields[i].name) {
        diags_.error("S0019", e.call_args[i].span,
                     "argument label '" +
                         std::string(interner_.str(e.call_args[i].label)) +
                         "' does not match field '" +
                         std::string(interner_.str(ti.fields[i].name)) + "'");
      }
      check_expr(e.call_args[i].value, ti.fields[i].type);
      rc.ordered_args.push_back(e.call_args[i].value);
    }
    res_.calls[eid] = std::move(rc);
    return tid;
  }

  // Generic function call with local type argument inference
  auto gfit = res_.generic_funcs.find(name);
  if (gfit != res_.generic_funcs.end()) {
    const Decl &gf = mod_.decls[gfit->second];
    if (e.call_args.size() != gf.params.size()) {
      diags_.error("S0019", e.span,
                   "generic function '" + std::string(interner_.str(name)) +
                       "' expects " + std::to_string(gf.params.size()) +
                       " argument(s), found " + std::to_string(e.call_args.size()));
      return types_.error_ty();
    }
    std::unordered_map<SymbolId, size_t> gp_idx;
    for (size_t i = 0; i < gf.generic_params.size(); ++i) {
      gp_idx[gf.generic_params[i].name] = i;
    }
    std::vector<TypeId> inferred(gf.generic_params.size(), kInvalidTypeId);
    for (size_t i = 0; i < gf.params.size(); ++i) {
      ExprId ae = e.call_args[i].value;
      TypeId at = synth_expr(ae);
      infer_generic_bindings(gf.params[i].type, at, gp_idx, inferred);
    }
    for (size_t i = 0; i < inferred.size(); ++i) {
      if (inferred[i] == kInvalidTypeId) {
        diags_.error("S0028", e.span,
                     "cannot infer generic type parameter '" +
                         std::string(interner_.str(gf.generic_params[i].name)) +
                         "' in call to '" + std::string(interner_.str(name)) + "'");
        return types_.error_ty();
      }
    }
    int32_t spec_idx = instantiate_generic_func(gfit->second, inferred, e.span);
    if (spec_idx < 0) return types_.error_ty();
    FuncSig sig_copy = res_.specializations[static_cast<size_t>(spec_idx)].sig;
    ResolvedCall rc;
    rc.kind = CallTargetKind::Function;
    rc.func_decl = gfit->second;
    rc.spec_index = spec_idx;
    if (!check_sig_args(sig_copy, rc,
                        "generic function '" + std::string(interner_.str(name)) + "'")) {
      return types_.error_ty();
    }
    res_.calls[eid] = std::move(rc);
    return sig_copy.return_type;
  }

  // Direct function call
  auto fit = res_.functions.find(name);
  if (fit == res_.functions.end()) {
    diags_.error("S0019", callee.span,
                 "undeclared function '" + std::string(interner_.str(name)) + "'");
    return types_.error_ty();
  }
  const FuncSig &sig = res_.func_sigs[fit->second];
  if (has_flag(sig.flags, DeclFlags::Extern) && !in_unsafe_block_) {
    diags_.error("S0023", e.span,
                 "calling extern foreign function '" +
                     std::string(interner_.str(name)) +
                     "' requires an 'unsafe' block");
  }
  ResolvedCall rc;
  rc.kind = CallTargetKind::Function;
  rc.func_decl = sig.decl_id;
  if (!check_sig_args(sig, rc,
                      "function '" + std::string(interner_.str(name)) + "'")) {
    return types_.error_ty();
  }
  res_.calls[eid] = std::move(rc);
  return sig.return_type;
}

TypeId Sema::synth_expr(ExprId eid) {
  if (eid == kInvalidExpr || eid >= mod_.exprs.size()) return types_.error_ty();
  const Expr &e = mod_.exprs[eid];
  TypeId result = types_.error_ty();

  switch (e.kind) {
    case ExprKind::IntLit:
      if (!types_.fits_int_literal(types_.i64_ty(), e.int_value, false)) {
        diags_.error("S0016", e.span,
                     "integer literal overflows default type 'Int64'");
        result = types_.error_ty();
      } else {
        result = types_.i64_ty();
      }
      break;
    case ExprKind::FloatLit:
      result = types_.f64_ty();
      break;
    case ExprKind::BoolLit:
      result = types_.bool_ty();
      break;
    case ExprKind::StringLit:
      result = types_.string_ty();
      break;
    case ExprKind::StringInterp: {
      for (ExprId part : e.elements) {
        TypeId pt = synth_expr(part);
        if (pt != types_.error_ty() && pt != types_.string_ty() &&
            !types_.is_numeric(pt) && pt != types_.bool_ty()) {
          diags_.error("S0018", mod_.exprs[part].span,
                       "string interpolation does not yet support type '" +
                           types_.format_type(pt) + "'");
        }
      }
      result = types_.string_ty();
      break;
    }
    case ExprKind::NilLit:
      diags_.error("S0018", e.span, "'nil' requires an explicit optional type context");
      result = types_.error_ty();
      break;
    case ExprKind::Ident: {
      size_t depth = 0;
      if (const Binding *b = lookup_local_with_depth(e.ident, depth)) {
        record_capture(e.ident, b->type, depth);
        result = b->type;
      } else if (auto fit = res_.functions.find(e.ident);
                 fit != res_.functions.end() && res_.func_sigs.count(fit->second)) {
        const FuncSig &fsig = res_.func_sigs.at(fit->second);
        res_.fn_refs[eid] = fit->second;
        result = types_.intern_function(fsig.param_types, fsig.return_type);
      } else {
        diags_.error("S0019", e.span,
                     "undeclared identifier '" +
                         std::string(interner_.str(e.ident)) + "'");
        result = types_.error_ty();
      }
      break;
    }
    case ExprKind::Self:
      if (current_self_ty_ != kInvalidTypeId) {
        if (!closure_stack_.empty()) {
          record_capture(sym_self_, current_self_ty_, 0);
        }
        result = current_self_ty_;
      } else {
        diags_.error("S0019", e.span, "'self' used outside method context");
        result = types_.error_ty();
      }
      break;
    case ExprKind::Super:
      if (current_self_ty_ != kInvalidTypeId &&
          types_.info(current_self_ty_).kind == TypeKind::Class &&
          types_.info(current_self_ty_).super_type != kInvalidTypeId) {
        result = types_.info(current_self_ty_).super_type;
      } else {
        diags_.error("S0019", e.span, "'super' is only valid inside a subclass method");
        result = types_.error_ty();
      }
      break;
    case ExprKind::Unary: {
      if (e.unary_op == UnaryOp::Neg) {
        TypeId t = synth_expr(e.lhs);
        if (t != types_.error_ty() && !types_.is_signed_int(t) && !types_.is_float(t)) {
          diags_.error("S0017", e.span,
                       "unary '-' requires signed integer or float, found '" +
                           types_.format_type(t) + "'");
          result = types_.error_ty();
        } else {
          result = t;
        }
      } else if (e.unary_op == UnaryOp::LogNot) {
        result = check_expr(e.lhs, types_.bool_ty());
      } else if (e.unary_op == UnaryOp::BitNot) {
        TypeId t = synth_expr(e.lhs);
        if (t != types_.error_ty() && !types_.is_integer(t)) {
          diags_.error("S0017", e.span, "bitwise '~' requires integer operand");
          result = types_.error_ty();
        } else {
          result = t;
        }
      } else if (e.unary_op == UnaryOp::Try) {
        bool prev_try = inside_try_;
        inside_try_ = true;
        result = synth_expr(e.lhs);
        inside_try_ = prev_try;
      } else if (e.unary_op == UnaryOp::Await) {
        if (!in_async_func_) {
          diags_.error("S0030", e.span,
                       "'await' is only allowed inside an 'async' function");
        }
        bool prev_await = inside_await_;
        inside_await_ = true;
        result = synth_expr(e.lhs);
        inside_await_ = prev_await;
      } else {
        // borrow / inout / move preserve operand type
        result = synth_expr(e.lhs);
      }
      break;
    }
    case ExprKind::Binary: {
      if (e.binary_op == BinaryOp::Coalesce) {
        TypeId lt = synth_expr(e.lhs);
        if (lt == types_.error_ty()) {
          synth_expr(e.rhs);
          result = types_.error_ty();
        } else if (types_.info(lt).kind != TypeKind::Optional) {
          diags_.error("S0018", e.span,
                       "nil-coalescing operator requires an optional left-hand operand, found '" +
                           types_.format_type(lt) + "'");
          result = types_.error_ty();
        } else {
          TypeId inner = types_.info(lt).inner;
          check_expr(e.rhs, inner);
          result = inner;
        }
        break;
      }
      if (e.binary_op == BinaryOp::LogAnd || e.binary_op == BinaryOp::LogOr) {
        check_expr(e.lhs, types_.bool_ty());
        check_expr(e.rhs, types_.bool_ty());
        result = types_.bool_ty();
        break;
      }
      if ((e.binary_op == BinaryOp::Eq || e.binary_op == BinaryOp::Ne) &&
          mod_.exprs[e.lhs].kind == ExprKind::NilLit) {
        TypeId rt = synth_expr(e.rhs);
        if (rt == types_.error_ty()) {
          result = types_.error_ty();
        } else if (types_.info(rt).kind != TypeKind::Optional) {
          diags_.error("S0018", e.span,
                       "cannot compare 'nil' with non-optional type '" +
                           types_.format_type(rt) + "'");
          result = types_.error_ty();
        } else {
          res_.expr_types[e.lhs] = rt;
          result = types_.bool_ty();
        }
        break;
      }
      // Synthesize LHS first; use LHS type as contextual type for RHS literal
      TypeId lt = synth_expr(e.lhs);
      if (lt == types_.error_ty()) {
        synth_expr(e.rhs);
        result = types_.error_ty();
        break;
      }
      TypeId rt = check_expr(e.rhs, lt);
      if (rt == types_.error_ty()) {
        result = types_.error_ty();
        break;
      }
      switch (e.binary_op) {
        case BinaryOp::Eq:
        case BinaryOp::Ne:
          result = types_.bool_ty();
          break;
        case BinaryOp::Lt:
        case BinaryOp::Le:
        case BinaryOp::Gt:
        case BinaryOp::Ge:
          if (!types_.is_numeric(lt)) {
            diags_.error("S0017", e.span,
                         "ordered comparison requires numeric type, found '" +
                             types_.format_type(lt) + "'");
            result = types_.error_ty();
          } else {
            result = types_.bool_ty();
          }
          break;
        case BinaryOp::Add:
          if (lt == types_.string_ty()) {
            result = types_.string_ty();
            break;
          }
          if (!types_.is_numeric(lt)) {
            diags_.error("S0017", e.span,
                         "arithmetic operator requires numeric operands, found '" +
                             types_.format_type(lt) + "'");
            result = types_.error_ty();
          } else {
            result = lt;
          }
          break;
        case BinaryOp::Sub:
        case BinaryOp::Mul:
        case BinaryOp::Div:
          if (!types_.is_numeric(lt)) {
            diags_.error("S0017", e.span,
                         "arithmetic operator requires numeric operands, found '" +
                             types_.format_type(lt) + "'");
            result = types_.error_ty();
          } else {
            result = lt;
          }
          break;
        case BinaryOp::Rem:
        case BinaryOp::AddWrap:
        case BinaryOp::SubWrap:
        case BinaryOp::MulWrap:
        case BinaryOp::BitAnd:
        case BinaryOp::BitOr:
        case BinaryOp::BitXor:
        case BinaryOp::Shl:
        case BinaryOp::Shr:
          if (!types_.is_integer(lt)) {
            diags_.error("S0017", e.span,
                         "integer operator requires integer operands, found '" +
                             types_.format_type(lt) + "'");
            result = types_.error_ty();
          } else {
            result = lt;
          }
          break;
        default:
          result = lt;
          break;
      }
      break;
    }
    case ExprKind::Call:
      result = check_call(e, eid);
      break;
    case ExprKind::Member: {
      // Enum variant access: EnumName.variant
      if (mod_.exprs[e.lhs].kind == ExprKind::Ident) {
        auto nit = res_.named_types.find(mod_.exprs[e.lhs].ident);
        if (nit != res_.named_types.end() &&
            types_.info(nit->second).kind == TypeKind::Enum) {
          const TypeInfo &eti = types_.info(nit->second);
          for (const auto &v : eti.variants) {
            if (v.name == e.ident) {
              if (!v.payload_types.empty()) {
                diags_.error("S0019", e.span,
                             "enum case '" + types_.format_type(nit->second) + "." +
                                 std::string(interner_.str(v.name)) +
                                 "' requires " +
                                 std::to_string(v.payload_types.size()) +
                                 " payload argument(s)");
                return types_.error_ty();
              }
              res_.enum_variant_tag[eid] = v.tag;
              res_.expr_types[eid] = nit->second;
              return nit->second;
            }
          }
          diags_.error("S0019", e.span,
                       "enum '" + types_.format_type(nit->second) +
                           "' has no case '" + std::string(interner_.str(e.ident)) + "'");
          return types_.error_ty();
        }
      }
      TypeId base_ty = synth_expr(e.lhs);
      if (base_ty == types_.error_ty()) break;
      const TypeInfo &ti = types_.info(base_ty);
      if (ti.kind == TypeKind::Array) {
        std::string_view mname = interner_.str(e.ident);
        if (mname == "count") {
          result = types_.i64_ty();
          break;
        }
        if (mname == "isEmpty") {
          result = types_.bool_ty();
          break;
        }
      }
      if (ti.kind == TypeKind::String) {
        std::string_view mname = interner_.str(e.ident);
        if (mname == "byteCount") {
          result = types_.i64_ty();
          break;
        }
        if (mname == "isEmpty") {
          result = types_.bool_ty();
          break;
        }
      }
      if (ti.kind == TypeKind::TaskGroup) {
        if (interner_.str(e.ident) == "isCancelled") {
          result = types_.bool_ty();
          break;
        }
      }
      if (ti.kind != TypeKind::Struct && ti.kind != TypeKind::Class &&
          ti.kind != TypeKind::Tuple) {
        diags_.error("S0019", e.span,
                     "type '" + types_.format_type(base_ty) +
                         "' has no member '" + std::string(interner_.str(e.ident)) + "'");
        break;
      }
      bool found = false;
      for (uint32_t i = 0; i < ti.fields.size(); ++i) {
        if (ti.fields[i].name == e.ident) {
          if (ti.fields[i].is_private && current_self_ty_ != base_ty) {
            diags_.error("S0032", e.span,
                         "field '" + types_.format_type(base_ty) + "." +
                             std::string(interner_.str(e.ident)) +
                             "' is private and inaccessible here");
          }
          res_.member_field_idx[eid] = i;
          result = ti.fields[i].type;
          found = true;
          break;
        }
      }
      if (!found) {
        diags_.error("S0019", e.span,
                     "type '" + types_.format_type(base_ty) +
                         "' has no field '" + std::string(interner_.str(e.ident)) + "'");
      }
      break;
    }
    case ExprKind::Cast: {
      TypeId src = synth_expr(e.lhs);
      TypeId dst = resolve_type_ref(e.target_type);
      if (src != types_.error_ty() && dst != types_.error_ty()) {
        bool valid = (src == dst) ||
                     (types_.is_numeric(src) && types_.is_numeric(dst)) ||
                     (src == types_.bool_ty() && types_.is_integer(dst));
        if (!valid) {
          diags_.error("S0018", e.span,
                       "invalid cast from '" + types_.format_type(src) +
                           "' to '" + types_.format_type(dst) + "'");
          dst = types_.error_ty();
        }
      }
      result = dst;
      break;
    }
    case ExprKind::Ternary: {
      check_expr(e.lhs, types_.bool_ty());
      TypeId rt = synth_expr(e.rhs);
      if (rt == types_.error_ty()) {
        synth_expr(e.else_expr);
        result = types_.error_ty();
      } else {
        TypeId et = check_expr(e.else_expr, rt);
        result = (et == types_.error_ty()) ? types_.error_ty() : rt;
      }
      break;
    }
    case ExprKind::OptionalMember: {
      TypeId opt_ty = synth_expr(e.lhs);
      if (opt_ty == types_.error_ty()) break;
      if (types_.info(opt_ty).kind != TypeKind::Optional) {
        diags_.error("S0018", e.span,
                     "optional chaining '?.' requires an optional base, found '" +
                         types_.format_type(opt_ty) + "'");
        break;
      }
      TypeId base_ty = types_.info(opt_ty).inner;
      const TypeInfo &ti = types_.info(base_ty);
      if (ti.kind != TypeKind::Struct && ti.kind != TypeKind::Class &&
          ti.kind != TypeKind::Tuple) {
        diags_.error("S0019", e.span,
                     "type '" + types_.format_type(base_ty) +
                         "' has no member '" + std::string(interner_.str(e.ident)) + "'");
        break;
      }
      bool found = false;
      for (uint32_t i = 0; i < ti.fields.size(); ++i) {
        if (ti.fields[i].name == e.ident) {
          if (ti.fields[i].is_private && current_self_ty_ != base_ty) {
            diags_.error("S0032", e.span,
                         "field '" + types_.format_type(base_ty) + "." +
                             std::string(interner_.str(e.ident)) +
                             "' is private and inaccessible here");
          }
          res_.member_field_idx[eid] = i;
          TypeId fty = ti.fields[i].type;
          result = (types_.info(fty).kind == TypeKind::Optional)
                       ? fty
                       : types_.intern_optional(fty);
          found = true;
          break;
        }
      }
      if (!found) {
        diags_.error("S0019", e.span,
                     "type '" + types_.format_type(base_ty) +
                         "' has no field '" + std::string(interner_.str(e.ident)) + "'");
      }
      break;
    }
    case ExprKind::Index: {
      TypeId base_ty = synth_expr(e.lhs);
      check_expr(e.rhs, types_.i64_ty());
      if (base_ty == types_.error_ty()) {
        result = types_.error_ty();
      } else if (types_.info(base_ty).kind != TypeKind::Array) {
        diags_.error("S0019", e.span,
                     "subscripting requires an array type, found '" +
                         types_.format_type(base_ty) + "'");
        result = types_.error_ty();
      } else {
        result = types_.info(base_ty).inner;
      }
      break;
    }
    case ExprKind::ArrayLit: {
      if (e.elements.empty()) {
        diags_.error("S0018", e.span,
                     "empty array literal '[]' requires an explicit type annotation");
        result = types_.error_ty();
      } else {
        TypeId elem_ty = synth_expr(e.elements[0]);
        for (size_t i = 1; i < e.elements.size(); ++i) {
          check_expr(e.elements[i], elem_ty);
        }
        result = (elem_ty == types_.error_ty()) ? types_.error_ty()
                                                : types_.intern_array(elem_ty);
      }
      break;
    }
    case ExprKind::TupleLit: {
      std::vector<TypeId> elem_tys;
      elem_tys.reserve(e.elements.size());
      bool ok = true;
      for (ExprId el : e.elements) {
        TypeId et = synth_expr(el);
        if (et == types_.error_ty()) ok = false;
        elem_tys.push_back(et);
      }
      result = ok ? types_.intern_tuple(elem_tys) : types_.error_ty();
      break;
    }
    case ExprKind::Closure:
      return check_closure(eid, kInvalidTypeId);
  }

  res_.expr_types[eid] = result;
  return result;
}

}  // namespace awl
