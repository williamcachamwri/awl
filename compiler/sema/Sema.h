#pragma once

#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "Ast.h"
#include "DiagnosticEngine.h"
#include "TypeSystem.h"

namespace awl {

enum class CallTargetKind : uint8_t {
  Invalid = 0,
  Function,
  Method,
  VirtualMethod,
  StructCtor,
  ClassCtor,
  EnumVariant,
  PrimitiveCast,
  BuiltinPrintInt,
  BuiltinPrintFloat,
  BuiltinPrintStr,
  BuiltinCStr,
  BuiltinOld,
  ArrayAppend,
  ArrayPop,
  TaskGroupNew,
  TaskGroupAdd,
  TaskGroupWait,
  TaskGroupCancel,
  TaskRun,
  Indirect,
};

struct ResolvedCall {
  CallTargetKind kind = CallTargetKind::Invalid;
  DeclId func_decl = kInvalidDecl;
  int32_t spec_index = -1;
  TypeId target_type = kInvalidTypeId;
  ExprId receiver = kInvalidExpr;
  uint32_t variant_tag = 0;
  uint32_t vtable_slot = 0;
  bool can_throw = false;
  TypeId error_type = kInvalidTypeId;
  // Reordered argument ExprIds matching callee parameter order
  std::vector<ExprId> ordered_args;
};

struct FuncSig {
  DeclId decl_id = kInvalidDecl;
  SymbolId name = kInvalidSymbolId;
  std::string link_name;
  uint32_t flags = 0;
  TypeId owner_type = kInvalidTypeId;
  bool is_init = false;
  bool is_deinit = false;
  std::vector<SymbolId> param_labels;
  std::vector<SymbolId> param_names;
  std::vector<OwnershipMod> param_ownership;
  std::vector<TypeId> param_types;
  std::vector<ExprId> param_defaults;
  TypeId return_type = kInvalidTypeId;
  bool can_throw = false;
  TypeId error_type = kInvalidTypeId;
};

struct ClosureCapture {
  SymbolId name = kInvalidSymbolId;
  TypeId type = kInvalidTypeId;
};

struct ClosureInfo {
  TypeId func_type = kInvalidTypeId;
  TypeId env_type = kInvalidTypeId;
  std::vector<SymbolId> param_names;
  std::vector<TypeId> param_types;
  TypeId return_type = kInvalidTypeId;
  std::vector<ClosureCapture> captures;
  ExprId implicit_ret_expr = kInvalidExpr;
  std::string link_name;
};

struct GenericSpecialization {
  DeclId template_decl = kInvalidDecl;
  std::vector<TypeId> type_args;
  FuncSig sig;
  std::vector<TypeId> expr_types;
  std::vector<TypeId> stmt_var_types;
  std::unordered_map<ExprId, ResolvedCall> calls;
  std::unordered_map<ExprId, uint32_t> member_field_idx;
  std::unordered_map<ExprId, uint32_t> enum_variant_tag;
  std::unordered_map<StmtId, std::vector<uint32_t>> switch_case_tags;
  std::unordered_map<StmtId, std::vector<TypeId>> stmt_tuple_types;
  std::unordered_map<ExprId, ClosureInfo> closures;
  std::unordered_map<ExprId, DeclId> fn_refs;
};

struct SemaResult {
  std::vector<TypeId> expr_types;
  std::vector<TypeId> stmt_var_types;
  std::unordered_map<SymbolId, TypeId> named_types;
  std::unordered_map<SymbolId, DeclId> protocols;
  std::unordered_map<TypeId, std::unordered_set<DeclId>> conformances;
  std::unordered_map<SymbolId, DeclId> generic_structs;
  std::unordered_map<SymbolId, DeclId> generic_funcs;
  std::unordered_map<SymbolId, DeclId> functions;
  std::unordered_map<DeclId, FuncSig> func_sigs;
  std::unordered_map<TypeId, std::unordered_map<SymbolId, DeclId>> methods;
  std::unordered_map<TypeId, DeclId> inits;
  std::unordered_map<TypeId, DeclId> deinits;
  std::unordered_map<ExprId, ResolvedCall> calls;
  std::unordered_map<ExprId, uint32_t> member_field_idx;
  std::unordered_map<ExprId, uint32_t> enum_variant_tag;
  std::unordered_map<StmtId, std::vector<uint32_t>> switch_case_tags;
  std::unordered_map<StmtId, std::vector<TypeId>> stmt_tuple_types;
  std::unordered_map<ExprId, ClosureInfo> closures;
  std::unordered_map<ExprId, DeclId> fn_refs;
  std::vector<TypeId> closure_env_types;
  std::vector<TypeId> instantiated_structs;
  std::vector<GenericSpecialization> specializations;
};

class Sema {
 public:
  Sema(const ModuleAst &mod, StringInterner &interner, TypeRegistry &types,
       DiagnosticEngine &diags);

  SemaResult analyze();

 private:
  struct Binding {
    SymbolId name = kInvalidSymbolId;
    TypeId type = kInvalidTypeId;
    bool is_mutable = false;
    OwnershipMod ownership = OwnershipMod::Default;
    SourceSpan decl_span;
  };

  void collect_top_level_decls();
  void resolve_nominal_layouts();
  bool compute_struct_layout(TypeId tid, std::vector<uint8_t> &visit_state,
                             SourceSpan span);
  bool compute_class_layout(TypeId tid, std::vector<uint8_t> &visit_state,
                            SourceSpan span);
  void resolve_func_signatures();
  void build_class_vtables();
  void validate_protocols();
  void check_generic_constraints(const Decl &gd, const std::vector<TypeId> &args,
                                 SourceSpan span);
  void resolve_single_func_sig(DeclId did, TypeId owner_type,
                               uint32_t inherited_flags = 0);
  void check_func_body(DeclId did);
  void check_contract_expr(ExprId expr, const FuncSig &sig, bool allow_result);

  void check_stmt(StmtId sid, bool &guarantees_return);
  bool stmt_unconditionally_exits(StmtId sid) const;
  TypeId check_expr(ExprId eid, TypeId expected);
  TypeId check_closure(ExprId eid, TypeId expected);
  TypeId synth_expr(ExprId eid);
  TypeId check_call(const Expr &e, ExprId eid);
  TypeId check_indirect_call(const Expr &e, ExprId eid, TypeId fn_ty);
  bool check_lvalue_mutable(ExprId eid, SourceSpan span);

  TypeId resolve_type_ref(TypeRefId ref, uint32_t depth = 0);
  TypeId instantiate_generic_struct(DeclId decl_id,
                                    const std::vector<TypeId> &args,
                                    SourceSpan span);
  int32_t instantiate_generic_func(DeclId decl_id,
                                   const std::vector<TypeId> &args,
                                   SourceSpan span);
  void infer_generic_bindings(
      TypeRefId pattern, TypeId actual,
      const std::unordered_map<SymbolId, size_t> &gp_index,
      std::vector<TypeId> &inferred) const;
  void push_scope();
  void pop_scope();
  bool define_local(Binding b);
  const Binding *lookup_local(SymbolId name) const;
  const Binding *lookup_local_with_depth(SymbolId name, size_t &out_depth) const;
  void record_capture(SymbolId name, TypeId type, size_t def_depth);

  struct ClosureFrame {
    size_t scope_base = 0;
    std::vector<ClosureCapture> captures;
    std::unordered_set<SymbolId> captured_set;
  };

  const ModuleAst &mod_;
  StringInterner &interner_;
  TypeRegistry &types_;
  DiagnosticEngine &diags_;
  SemaResult res_;

  std::vector<std::unordered_map<SymbolId, Binding>> scopes_;
  std::vector<ClosureFrame> closure_stack_;
  uint32_t closure_counter_ = 0;
  std::unordered_map<SymbolId, TypeId> type_param_env_;
  std::unordered_map<std::string, TypeId> generic_struct_cache_;
  std::unordered_map<std::string, uint32_t> generic_func_cache_;
  uint32_t generic_depth_ = 0;
  TypeId current_return_ty_ = kInvalidTypeId;
  TypeId current_self_ty_ = kInvalidTypeId;
  TypeId current_error_ty_ = kInvalidTypeId;
  TypeId do_inferred_err_ty_ = kInvalidTypeId;
  bool in_do_block_ = false;
  bool inside_try_ = false;
  bool inside_await_ = false;
  bool in_async_func_ = false;
  bool in_main_actor_ = false;
  bool in_init_ = false;
  bool in_verified_func_ = false;
  bool in_ensures_clause_ = false;
  bool in_unsafe_block_ = false;
  uint32_t loop_depth_ = 0;
  uint32_t defer_depth_ = 0;
  uint32_t defer_loop_base_ = 0;
  SymbolId sym_result_ = kInvalidSymbolId;
  SymbolId sym_old_ = kInvalidSymbolId;
  SymbolId sym_underscore_ = kInvalidSymbolId;
  SymbolId sym_print_int_ = kInvalidSymbolId;
  SymbolId sym_print_float_ = kInvalidSymbolId;
  SymbolId sym_print_str_ = kInvalidSymbolId;
  SymbolId sym_cstr_ = kInvalidSymbolId;
  SymbolId sym_task_run_ = kInvalidSymbolId;
  SymbolId sym_task_group_ = kInvalidSymbolId;
  SymbolId sym_self_type_ = kInvalidSymbolId;
  SymbolId sym_self_ = kInvalidSymbolId;
};

}  // namespace awl
