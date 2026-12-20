#pragma once

#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

#include "SourceManager.h"
#include "Token.h"

namespace awl {

using ExprId = uint32_t;
using StmtId = uint32_t;
using DeclId = uint32_t;
using TypeRefId = uint32_t;

constexpr ExprId kInvalidExpr = 0xFFFFFFFFu;
constexpr StmtId kInvalidStmt = 0xFFFFFFFFu;
constexpr DeclId kInvalidDecl = 0xFFFFFFFFu;
constexpr TypeRefId kInvalidTypeRef = 0xFFFFFFFFu;

enum class OwnershipMod : uint8_t {
  Default = 0,
  Borrow,
  Inout,
  Move,
};

enum class DeclFlags : uint32_t {
  None = 0,
  Public = 1u << 0,
  Internal = 1u << 1,
  Private = 1u << 2,
  Final = 1u << 3,
  Override = 1u << 4,
  Static = 1u << 5,
  Dynamic = 1u << 6,
  Async = 1u << 7,
  Verified = 1u << 8,
  Extern = 1u << 9,
  Noncopyable = 1u << 10,
  ObjC = 1u << 11,
  MainActor = 1u << 12,
  ExportC = 1u << 13,
  Init = 1u << 14,
  Deinit = 1u << 15,
  NoInline = 1u << 16,
  ImportedDecl = 1u << 17,
};

inline uint32_t operator|(DeclFlags a, DeclFlags b) {
  return static_cast<uint32_t>(a) | static_cast<uint32_t>(b);
}
inline bool has_flag(uint32_t mask, DeclFlags f) {
  return (mask & static_cast<uint32_t>(f)) != 0;
}

struct Attribute {
  SymbolId name = kInvalidSymbolId;
  std::string arg_string;
  SourceSpan span;
};

enum class TypeRefKind : uint8_t {
  Named = 0,
  Optional,
  Array,
  Tuple,
  Function,
};

struct TypeRef {
  TypeRefKind kind = TypeRefKind::Named;
  SourceSpan span;
  SymbolId name = kInvalidSymbolId;
  TypeRefId inner = kInvalidTypeRef;
  std::vector<TypeRefId> args;  // generic args or fn params
  TypeRefId ret = kInvalidTypeRef;
};

enum class BinaryOp : uint8_t {
  Add, Sub, Mul, Div, Rem,
  AddWrap, SubWrap, MulWrap,
  Eq, Ne, Lt, Le, Gt, Ge,
  LogAnd, LogOr,
  BitAnd, BitOr, BitXor, Shl, Shr,
  Coalesce,
  RangeHalfOpen, RangeClosed,
};

enum class UnaryOp : uint8_t {
  Neg, LogNot, BitNot, Try, Await, Borrow, Inout, Move,
};

enum class AssignOp : uint8_t {
  Assign, AddAssign, SubAssign, MulAssign, DivAssign, RemAssign,
  BitAndAssign, BitOrAssign, BitXorAssign, ShlAssign, ShrAssign,
};

enum class ExprKind : uint8_t {
  IntLit = 0,
  FloatLit,
  BoolLit,
  NilLit,
  StringLit,
  StringInterp,
  Ident,
  Self,
  Super,
  Unary,
  Binary,
  Call,
  Member,
  OptionalMember,
  Index,
  ArrayLit,
  TupleLit,
  Closure,
  Cast,
  Ternary,
};

struct CallArg {
  SymbolId label = kInvalidSymbolId;
  ExprId value = kInvalidExpr;
  SourceSpan span;
};

struct Expr {
  ExprKind kind = ExprKind::IntLit;
  SourceSpan span;

  // Payload fields (kept flat; arena holds contiguous nodes)
  uint64_t int_value = 0;
  double float_value = 0.0;
  bool bool_value = false;
  uint32_t string_index = 0;
  SymbolId ident = kInvalidSymbolId;

  UnaryOp unary_op = UnaryOp::Neg;
  BinaryOp binary_op = BinaryOp::Add;
  ExprId lhs = kInvalidExpr;
  ExprId rhs = kInvalidExpr;
  ExprId else_expr = kInvalidExpr;
  TypeRefId target_type = kInvalidTypeRef;
  std::vector<CallArg> call_args;
  std::vector<ExprId> elements;
  std::vector<SymbolId> closure_param_names;
  std::vector<TypeRefId> closure_param_types;
  TypeRefId closure_ret = kInvalidTypeRef;
  StmtId closure_body = kInvalidStmt;
};

enum class StmtKind : uint8_t {
  Block = 0,
  VarDecl,
  If,
  Guard,
  While,
  RepeatWhile,
  ForIn,
  Switch,
  DoCatch,
  Return,
  Throw,
  Break,
  Continue,
  Defer,
  Unsafe,
  Assert,
  Assume,
  Assign,
  Expr,
};

struct SwitchCase {
  bool is_default = false;
  bool is_int_pattern = false;
  bool is_neg_int = false;
  uint64_t int_value = 0;
  SymbolId enum_type_name = kInvalidSymbolId;
  SymbolId variant_name = kInvalidSymbolId;
  std::vector<SymbolId> bindings;
  std::vector<StmtId> body;
  SourceSpan span;
};

struct Stmt {
  StmtKind kind = StmtKind::Expr;
  SourceSpan span;

  bool is_mutable = false;  // var vs let
  bool is_weak = false;
  SymbolId var_name = kInvalidSymbolId;
  std::vector<SymbolId> var_names;  // tuple destructuring: let (a, b) = expr
  TypeRefId var_type = kInvalidTypeRef;
  ExprId init_expr = kInvalidExpr;

  ExprId cond = kInvalidExpr;
  StmtId then_body = kInvalidStmt;
  StmtId else_body = kInvalidStmt;

  std::vector<StmtId> stmts;
  std::vector<ExprId> invariants;
  ExprId decreases = kInvalidExpr;

  AssignOp assign_op = AssignOp::Assign;
  ExprId target = kInvalidExpr;
  ExprId value = kInvalidExpr;
  std::vector<SwitchCase> switch_cases;
};

struct Param {
  SymbolId external_label = kInvalidSymbolId;
  SymbolId name = kInvalidSymbolId;
  OwnershipMod ownership = OwnershipMod::Default;
  TypeRefId type = kInvalidTypeRef;
  ExprId default_value = kInvalidExpr;
  SourceSpan span;
};

struct GenericParam {
  SymbolId name = kInvalidSymbolId;
  std::vector<TypeRefId> constraints;
  SourceSpan span;
};

struct EnumCase {
  SymbolId name = kInvalidSymbolId;
  std::vector<TypeRefId> payload_types;
  SourceSpan span;
};

enum class DeclKind : uint8_t {
  Import = 0,
  Func,
  Struct,
  Class,
  Enum,
  Protocol,
  Extension,
  Field,
  TypeAlias,
};

struct Decl {
  DeclKind kind = DeclKind::Func;
  uint32_t flags = 0;
  SourceSpan span;
  SymbolId name = kInvalidSymbolId;
  std::string export_name;
  std::vector<Attribute> attributes;

  // Import
  std::vector<SymbolId> module_path;

  // Generics / Inheritance
  std::vector<GenericParam> generic_params;
  std::vector<TypeRefId> supertypes;

  // Function
  std::vector<Param> params;
  TypeRefId return_type = kInvalidTypeRef;
  bool can_throw = false;
  TypeRefId error_type = kInvalidTypeRef;
  std::vector<ExprId> requires_clauses;
  std::vector<ExprId> ensures_clauses;
  ExprId decreases_clause = kInvalidExpr;
  StmtId body = kInvalidStmt;

  // Struct / Class / Enum / Protocol members
  std::vector<DeclId> members;
  std::vector<EnumCase> enum_cases;

  // Field / Global Var
  bool is_mutable = false;
  bool is_weak = false;
  TypeRefId field_type = kInvalidTypeRef;
  ExprId field_init = kInvalidExpr;
};

struct ModuleAst {
  FileId file_id = kInvalidFileId;
  std::vector<std::string> string_literals;
  std::vector<TypeRef> types;
  std::vector<Expr> exprs;
  std::vector<Stmt> stmts;
  std::vector<Decl> decls;
  std::vector<DeclId> top_level;

  TypeRefId add_type(TypeRef t) {
    TypeRefId id = static_cast<TypeRefId>(types.size());
    types.push_back(std::move(t));
    return id;
  }
  ExprId add_expr(Expr e) {
    ExprId id = static_cast<ExprId>(exprs.size());
    exprs.push_back(std::move(e));
    return id;
  }
  StmtId add_stmt(Stmt s) {
    StmtId id = static_cast<StmtId>(stmts.size());
    stmts.push_back(std::move(s));
    return id;
  }
  DeclId add_decl(Decl d) {
    DeclId id = static_cast<DeclId>(decls.size());
    decls.push_back(std::move(d));
    return id;
  }
};

void print_ast(const ModuleAst &mod, const StringInterner &interner,
               std::ostream &os);

}  // namespace awl
