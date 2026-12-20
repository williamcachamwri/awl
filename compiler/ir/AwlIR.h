#pragma once

#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

#include "Ast.h"
#include "DiagnosticEngine.h"
#include "Sema.h"
#include "TypeSystem.h"

namespace awl {

using ValueId = uint32_t;
using BlockId = uint32_t;
constexpr ValueId kInvalidValue = 0xFFFFFFFFu;
constexpr BlockId kInvalidBlock = 0xFFFFFFFFu;

enum class IrOp : uint8_t {
  ConstInt = 0,
  ConstFloat,
  ConstBool,
  ConstString,
  ConstNull,
  Param,
  Alloca,
  Load,
  Store,
  FieldPtr,
  AllocObject,
  ClassFieldPtr,
  IsNotNull,
  WrapNiche,
  UnwrapNiche,

  AddChecked,
  SubChecked,
  MulChecked,
  DivChecked,
  RemChecked,
  AddWrap,
  SubWrap,
  MulWrap,
  FAdd,
  FSub,
  FMul,
  FDiv,
  Neg,
  LogNot,
  BitNot,
  BitAnd,
  BitOr,
  BitXor,
  Shl,
  Shr,
  CmpEq,
  CmpNe,
  CmpLt,
  CmpLe,
  CmpGt,
  CmpGe,
  Cast,

  MoveVal,
  BorrowBegin,
  BorrowEnd,
  Drop,
  Retain,
  Release,
  WeakStore,
  WeakLoad,
  WeakDestroy,

  StructInit,
  StructExtract,
  EnumInit,
  EnumTag,
  EnumPayload,
  CallDirect,
  CallExtern,
  CallThrowing,
  CallVirtual,
  MakeClosure,
  CallIndirect,
  PrintInt,
  PrintFloat,
  PrintStr,
  StringPtr,
  StringLen,
  StrConcat,
  StrFromVal,
  StrEq,
  ArrayNew,
  ArrayCount,
  ArrayPush,
  ArrayElemPtr,
  ArrayPop,
  TaskGroupNew,
  TaskGroupAdd,
  TaskGroupWait,
  TaskGroupCancel,
  TaskGroupIsCancelled,
  TaskRun,

  ContractReq,
  ContractEns,
  AssertCheck,
  AssertMainActor,
  AssumeAxiom,

  // Terminators
  Ret,
  RetErr,
  Br,
  CondBr,
  Unreachable,
};

inline bool is_terminator(IrOp op) {
  return op == IrOp::Ret || op == IrOp::RetErr || op == IrOp::Br ||
         op == IrOp::CondBr || op == IrOp::Unreachable;
}

inline bool has_side_effects(IrOp op) {
  switch (op) {
    case IrOp::Alloca:
    case IrOp::AllocObject:
    case IrOp::Store:
    case IrOp::AddChecked:
    case IrOp::SubChecked:
    case IrOp::MulChecked:
    case IrOp::DivChecked:
    case IrOp::RemChecked:
    case IrOp::Shl:
    case IrOp::Shr:
    case IrOp::MoveVal:
    case IrOp::BorrowBegin:
    case IrOp::BorrowEnd:
    case IrOp::Drop:
    case IrOp::Retain:
    case IrOp::Release:
    case IrOp::WeakStore:
    case IrOp::WeakLoad:
    case IrOp::WeakDestroy:
    case IrOp::CallDirect:
    case IrOp::CallExtern:
    case IrOp::CallThrowing:
    case IrOp::CallVirtual:
    case IrOp::CallIndirect:
    case IrOp::PrintInt:
    case IrOp::PrintFloat:
    case IrOp::PrintStr:
    case IrOp::ArrayNew:
    case IrOp::ArrayPush:
    case IrOp::ArrayElemPtr:
    case IrOp::ArrayPop:
    case IrOp::TaskGroupNew:
    case IrOp::TaskGroupAdd:
    case IrOp::TaskGroupWait:
    case IrOp::TaskGroupCancel:
    case IrOp::TaskGroupIsCancelled:
    case IrOp::TaskRun:
    case IrOp::StrConcat:
    case IrOp::StrFromVal:
    case IrOp::ContractReq:
    case IrOp::ContractEns:
    case IrOp::AssertCheck:
    case IrOp::AssertMainActor:
    case IrOp::AssumeAxiom:
    case IrOp::Ret:
    case IrOp::RetErr:
    case IrOp::Br:
    case IrOp::CondBr:
    case IrOp::Unreachable:
      return true;
    default:
      return false;
  }
}

struct IrInst {
  IrOp op = IrOp::Unreachable;
  ValueId result = kInvalidValue;
  TypeId type = kInvalidTypeId;
  SourceSpan span;

  uint64_t int_imm = 0;
  double float_imm = 0.0;
  bool bool_imm = false;
  uint32_t aux_index = 0;  // field index, string literal index, param index, or bool flag
  std::string callee_name;
  std::vector<ValueId> operands;
  BlockId target_bb = kInvalidBlock;
  BlockId else_bb = kInvalidBlock;
};

struct IrBlock {
  BlockId id = 0;
  std::string name;
  std::vector<IrInst> insts;
};

struct IrParam {
  std::string name;
  TypeId type = kInvalidTypeId;
  OwnershipMod ownership = OwnershipMod::Default;
};

struct IrFunction {
  std::string name;
  std::string link_name;
  uint32_t flags = 0;
  bool is_extern = false;
  bool is_verified = false;
  bool can_throw = false;
  TypeId error_type = kInvalidTypeId;
  std::vector<IrParam> params;
  TypeId return_type = kInvalidTypeId;
  std::vector<IrBlock> blocks;
  std::vector<TypeId> value_types;
  SourceSpan span;

  ValueId new_value(TypeId ty) {
    ValueId id = static_cast<ValueId>(value_types.size());
    value_types.push_back(ty);
    return id;
  }
  BlockId new_block(std::string bname) {
    BlockId id = static_cast<BlockId>(blocks.size());
    blocks.push_back(IrBlock{id, std::move(bname), {}});
    return id;
  }
};

struct ObjcExportedMethod {
  std::string selector;
  std::string type_encoding;
  std::string impl_link_name;
  std::vector<TypeId> param_types;
  TypeId return_type = kInvalidTypeId;
};

struct ObjcExportedIvar {
  std::string name;
  std::string type_encoding;
  uint32_t offset = 8;
  uint32_t size = 8;
  uint32_t align = 8;
};

struct ObjcExportedClass {
  TypeId class_type = kInvalidTypeId;
  std::string name;
  std::string superclass;
  uint32_t instance_start = 8;
  uint32_t instance_size = 8;
  std::vector<ObjcExportedIvar> ivars;
  std::vector<ObjcExportedMethod> methods;
};

struct IrModule {
  std::vector<std::string> string_literals;
  std::vector<IrFunction> functions;
  std::vector<TypeId> struct_types;
  std::vector<TypeId> class_types;
  std::vector<TypeId> enum_types;
  std::vector<ObjcExportedClass> objc_classes;
};

IrModule lower_to_ir(const ModuleAst &mod, const SemaResult &sema,
                     const StringInterner &interner, const TypeRegistry &types,
                     DiagnosticEngine &diags);

bool verify_ir(const IrModule &ir, const TypeRegistry &types,
               DiagnosticEngine &diags);

void print_ir(const IrModule &ir, const TypeRegistry &types, std::ostream &os);

}  // namespace awl
