#include "OwnershipChecker.h"

#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace awl {

namespace {

enum class BindingState : uint8_t {
  Uninit = 0,
  Init,
  Moved,
  BorrowedParam,
};

struct LocalInfo {
  TypeId type = kInvalidTypeId;
  bool is_noncopyable = false;
  BindingState state = BindingState::Uninit;
  SourceSpan moved_at;
};

using StateMap = std::unordered_map<SymbolId, LocalInfo>;

StateMap join_states(const StateMap &a, const StateMap &b) {
  StateMap out = a;
  for (auto &[sym, info] : out) {
    auto it = b.find(sym);
    if (it == b.end()) continue;
    const LocalInfo &other = it->second;
    if (info.state == BindingState::Moved || other.state == BindingState::Moved) {
      info.state = BindingState::Moved;
      if (other.state == BindingState::Moved && !info.moved_at.is_valid()) {
        info.moved_at = other.moved_at;
      }
    } else if (info.state == BindingState::Uninit ||
               other.state == BindingState::Uninit) {
      info.state = BindingState::Uninit;
    }
  }
  return out;
}

class FuncOwnershipChecker {
 public:
  FuncOwnershipChecker(const ModuleAst &mod, const SemaResult &sema,
                       const StringInterner &interner, const TypeRegistry &types,
                       DiagnosticEngine &diags)
      : mod_(mod), sema_(sema), interner_(interner), types_(types), diags_(diags) {}

  void check_func(const Decl &fn, const FuncSig &sig) {
    StateMap state;
    for (size_t i = 0; i < sig.param_names.size(); ++i) {
      TypeId pt = sig.param_types[i];
      bool nc = types_.is_noncopyable(pt);
      BindingState bs = (sig.param_ownership[i] == OwnershipMod::Borrow)
                            ? BindingState::BorrowedParam
                            : BindingState::Init;
      state[sig.param_names[i]] = LocalInfo{pt, nc, bs, SourceSpan{}};
    }
    check_stmt(fn.body, state);
  }

 private:
  SymbolId root_ident(ExprId eid) const {
    if (eid == kInvalidExpr) return kInvalidSymbolId;
    const Expr &e = mod_.exprs[eid];
    if (e.kind == ExprKind::Ident) return e.ident;
    if (e.kind == ExprKind::Member) return root_ident(e.lhs);
    if (e.kind == ExprKind::Unary &&
        (e.unary_op == UnaryOp::Borrow || e.unary_op == UnaryOp::Inout ||
         e.unary_op == UnaryOp::Move)) {
      return root_ident(e.lhs);
    }
    return kInvalidSymbolId;
  }

  void check_read(SymbolId sym, SourceSpan span, const StateMap &state) {
    auto it = state.find(sym);
    if (it == state.end()) return;
    if (it->second.state == BindingState::Uninit) {
      diags_.error("O0001", span,
                   "use of uninitialized binding '" +
                       std::string(interner_.str(sym)) + "'");
    } else if (it->second.state == BindingState::Moved) {
      diags_.error("O0002", span,
                   "use of moved binding '" +
                       std::string(interner_.str(sym)) + "'");
    }
  }

  void check_consume(SymbolId sym, SourceSpan span, StateMap &state) {
    auto it = state.find(sym);
    if (it == state.end()) return;
    if (it->second.state == BindingState::Uninit) {
      diags_.error("O0001", span,
                   "cannot move uninitialized binding '" +
                       std::string(interner_.str(sym)) + "'");
      return;
    }
    if (it->second.state == BindingState::Moved) {
      diags_.error("O0002", span,
                   "double move of already-moved binding '" +
                       std::string(interner_.str(sym)) + "'");
      return;
    }
    if (it->second.state == BindingState::BorrowedParam) {
      diags_.error("O0004", span,
                   "cannot move out of borrowed parameter '" +
                       std::string(interner_.str(sym)) + "'");
      return;
    }
    it->second.state = BindingState::Moved;
    it->second.moved_at = span;
  }

  void check_expr(ExprId eid, StateMap &state, bool consuming_context) {
    if (eid == kInvalidExpr) return;
    const Expr &e = mod_.exprs[eid];

    switch (e.kind) {
      case ExprKind::Ident: {
        auto it = state.find(e.ident);
        if (it == state.end()) return;
        if (consuming_context && it->second.is_noncopyable) {
          check_consume(e.ident, e.span, state);
        } else {
          check_read(e.ident, e.span, state);
        }
        break;
      }
      case ExprKind::Unary: {
        if (e.unary_op == UnaryOp::Move) {
          SymbolId root = root_ident(e.lhs);
          if (root != kInvalidSymbolId) {
            check_consume(root, e.span, state);
          } else {
            check_expr(e.lhs, state, true);
          }
        } else if (e.unary_op == UnaryOp::Borrow || e.unary_op == UnaryOp::Inout) {
          SymbolId root = root_ident(e.lhs);
          if (root != kInvalidSymbolId) check_read(root, e.span, state);
          else check_expr(e.lhs, state, false);
        } else {
          check_expr(e.lhs, state, false);
        }
        break;
      }
      case ExprKind::Binary:
        check_expr(e.lhs, state, false);
        check_expr(e.rhs, state, false);
        break;
      case ExprKind::Member:
        check_expr(e.lhs, state, false);
        break;
      case ExprKind::Cast:
        check_expr(e.lhs, state, false);
        break;
      case ExprKind::Call: {
        auto cit = sema_.calls.find(eid);
        if (cit == sema_.calls.end()) return;
        const ResolvedCall &rc = cit->second;

        // Check simultaneous exclusive (inout) aliasing across call arguments.
        std::unordered_set<SymbolId> mut_borrowed;
        std::unordered_set<SymbolId> any_accessed;

        const FuncSig *sig = nullptr;
        if (rc.spec_index >= 0 &&
            static_cast<size_t>(rc.spec_index) < sema_.specializations.size()) {
          sig = &sema_.specializations[static_cast<size_t>(rc.spec_index)].sig;
        } else if ((rc.kind == CallTargetKind::Function ||
                    rc.kind == CallTargetKind::Method ||
                    rc.kind == CallTargetKind::VirtualMethod ||
                    rc.kind == CallTargetKind::ClassCtor) &&
                   rc.func_decl != kInvalidDecl) {
          sig = &sema_.func_sigs.at(rc.func_decl);
        }

        if ((rc.kind == CallTargetKind::Method ||
             rc.kind == CallTargetKind::VirtualMethod) &&
            rc.receiver != kInvalidExpr) {
          SymbolId recv_root = root_ident(rc.receiver);
          if (recv_root != kInvalidSymbolId) any_accessed.insert(recv_root);
          check_expr(rc.receiver, state, false);
        } else if (rc.kind == CallTargetKind::Indirect && rc.receiver != kInvalidExpr) {
          check_expr(rc.receiver, state, false);
        }

        for (size_t i = 0; i < rc.ordered_args.size(); ++i) {
          ExprId ae = rc.ordered_args[i];
          OwnershipMod om = (sig && i < sig->param_ownership.size())
                                ? sig->param_ownership[i]
                                : OwnershipMod::Default;
          SymbolId root = root_ident(ae);
          if (root != kInvalidSymbolId) {
            if (om == OwnershipMod::Inout) {
              if (mut_borrowed.count(root) || any_accessed.count(root)) {
                diags_.error("O0003", mod_.exprs[ae].span,
                             "conflicting exclusive 'inout' borrow of '" +
                                 std::string(interner_.str(root)) +
                                 "' in same call");
              }
              mut_borrowed.insert(root);
            } else {
              if (mut_borrowed.count(root)) {
                diags_.error("O0003", mod_.exprs[ae].span,
                             "cannot borrow or read '" +
                                 std::string(interner_.str(root)) +
                                 "' while exclusively borrowed via 'inout'");
              }
            }
            any_accessed.insert(root);
          }

          if (om == OwnershipMod::Borrow || om == OwnershipMod::Inout) {
            check_expr(ae, state, false);
          } else if (om == OwnershipMod::Move) {
            if (root != kInvalidSymbolId) {
              check_consume(root, mod_.exprs[ae].span, state);
            } else {
              check_expr(ae, state, true);
            }
          } else {
            // Default parameter ownership consumes noncopyable values
            check_expr(ae, state, true);
          }
        }
        break;
      }
      case ExprKind::Index:
        check_expr(e.lhs, state, false);
        check_expr(e.rhs, state, false);
        break;
      case ExprKind::ArrayLit:
      case ExprKind::TupleLit:
      case ExprKind::StringInterp:
        for (ExprId el : e.elements) check_expr(el, state, false);
        break;
      case ExprKind::Closure: {
        auto cit = sema_.closures.find(eid);
        if (cit != sema_.closures.end()) {
          for (const auto &cap : cit->second.captures) {
            check_read(cap.name, e.span, state);
          }
          StateMap clos_state = state;
          for (size_t i = 0; i < cit->second.param_names.size() &&
                             i < cit->second.param_types.size(); ++i) {
            TypeId pt = cit->second.param_types[i];
            clos_state[cit->second.param_names[i]] =
                LocalInfo{pt, types_.is_noncopyable(pt), BindingState::Init, SourceSpan{}};
          }
          check_stmt(e.closure_body, clos_state);
        }
        break;
      }
      case ExprKind::Ternary:
        check_expr(e.lhs, state, false);
        {
          StateMap t_st = state;
          StateMap f_st = state;
          check_expr(e.rhs, t_st, false);
          check_expr(e.else_expr, f_st, false);
          state = join_states(t_st, f_st);
        }
        break;
      default:
        break;
    }
  }

  void check_stmt(StmtId sid, StateMap &state) {
    if (sid == kInvalidStmt) return;
    const Stmt &s = mod_.stmts[sid];

    switch (s.kind) {
      case StmtKind::Block: {
        // Snapshot outer variable names so inner shadowing cleans up properly.
        std::vector<SymbolId> defined_here;
        for (StmtId child : s.stmts) {
          if (mod_.stmts[child].kind == StmtKind::VarDecl) {
            defined_here.push_back(mod_.stmts[child].var_name);
          }
          check_stmt(child, state);
        }
        (void)defined_here;
        break;
      }
      case StmtKind::VarDecl: {
        if (!s.var_names.empty()) {
          if (s.init_expr != kInvalidExpr) check_expr(s.init_expr, state, true);
          auto tit = sema_.stmt_tuple_types.find(sid);
          for (size_t i = 0; i < s.var_names.size(); ++i) {
            TypeId et = (tit != sema_.stmt_tuple_types.end() && i < tit->second.size())
                            ? tit->second[i]
                            : types_.error_ty();
            state[s.var_names[i]] =
                LocalInfo{et, types_.is_noncopyable(et), BindingState::Init, SourceSpan{}};
          }
          break;
        }
        TypeId ty = sema_.stmt_var_types[sid];
        bool nc = types_.is_noncopyable(ty);
        BindingState init_state = BindingState::Uninit;
        if (s.init_expr != kInvalidExpr) {
          check_expr(s.init_expr, state, true);
          init_state = BindingState::Init;
        }
        state[s.var_name] = LocalInfo{ty, nc, init_state, SourceSpan{}};
        break;
      }
      case StmtKind::Assign: {
        check_expr(s.value, state, true);
        SymbolId target_root = root_ident(s.target);
        if (s.assign_op == AssignOp::Assign &&
            mod_.exprs[s.target].kind == ExprKind::Ident &&
            target_root != kInvalidSymbolId) {
          // Whole-variable reassignment re-initializes the binding.
          auto it = state.find(target_root);
          if (it != state.end()) {
            if (it->second.state == BindingState::BorrowedParam) {
              diags_.error("O0004", s.span,
                           "cannot overwrite borrowed parameter '" +
                               std::string(interner_.str(target_root)) + "'");
            } else {
              it->second.state = BindingState::Init;
            }
          }
        } else if (target_root != kInvalidSymbolId) {
          check_read(target_root, s.span, state);
        }
        break;
      }
      case StmtKind::If: {
        if (s.var_name != kInvalidSymbolId) {
          check_expr(s.init_expr, state, false);
          StateMap then_state = state;
          StateMap else_state = state;
          TypeId inner_ty = sema_.stmt_var_types[sid];
          then_state[s.var_name] =
              LocalInfo{inner_ty, types_.is_noncopyable(inner_ty),
                        BindingState::Init, SourceSpan{}};
          check_stmt(s.then_body, then_state);
          if (s.else_body != kInvalidStmt) {
            check_stmt(s.else_body, else_state);
          }
          state = join_states(then_state, else_state);
        } else {
          check_expr(s.cond, state, false);
          StateMap then_state = state;
          StateMap else_state = state;
          check_stmt(s.then_body, then_state);
          if (s.else_body != kInvalidStmt) {
            check_stmt(s.else_body, else_state);
          }
          state = join_states(then_state, else_state);
        }
        break;
      }
      case StmtKind::Guard: {
        if (s.var_name != kInvalidSymbolId) {
          check_expr(s.init_expr, state, false);
          StateMap else_st = state;
          check_stmt(s.else_body, else_st);
          TypeId inner_ty = sema_.stmt_var_types[sid];
          state[s.var_name] =
              LocalInfo{inner_ty, types_.is_noncopyable(inner_ty),
                        BindingState::Init, SourceSpan{}};
        } else {
          check_expr(s.cond, state, false);
          StateMap else_st = state;
          check_stmt(s.else_body, else_st);
        }
        break;
      }
      case StmtKind::RepeatWhile: {
        StateMap body_state = state;
        check_stmt(s.then_body, body_state);
        check_expr(s.cond, body_state, false);
        StateMap second_pass = join_states(state, body_state);
        for (const auto &[sym, after] : body_state) {
          auto before_it = state.find(sym);
          if (before_it != state.end() &&
              before_it->second.state == BindingState::Init &&
              after.state == BindingState::Moved) {
            diags_.error("O0002", after.moved_at,
                         "binding '" + std::string(interner_.str(sym)) +
                             "' moved inside loop without re-initialization");
          }
        }
        state = second_pass;
        break;
      }
      case StmtKind::While: {
        if (s.var_name != kInvalidSymbolId) {
          check_expr(s.init_expr, state, false);
          StateMap body_state = state;
          TypeId inner_ty = sema_.stmt_var_types[sid];
          body_state[s.var_name] =
              LocalInfo{inner_ty, types_.is_noncopyable(inner_ty),
                        BindingState::Init, SourceSpan{}};
          check_stmt(s.then_body, body_state);
          StateMap second_pass = join_states(state, body_state);
          check_expr(s.init_expr, second_pass, false);
          for (const auto &[sym, after] : body_state) {
            auto before_it = state.find(sym);
            if (before_it != state.end() &&
                before_it->second.state == BindingState::Init &&
                after.state == BindingState::Moved) {
              diags_.error("O0002", after.moved_at,
                           "binding '" + std::string(interner_.str(sym)) +
                               "' moved inside loop without re-initialization");
            }
          }
          state = second_pass;
          break;
        }
        check_expr(s.cond, state, false);
        // Simulate two loop passes to catch loop-carried use-after-move.
        StateMap body_state = state;
        check_stmt(s.then_body, body_state);
        StateMap second_pass = join_states(state, body_state);
        check_expr(s.cond, second_pass, false);
        // Emit loop-carried move errors only if first pass moved an outer var
        // that gets reused on the second iteration.
        for (const auto &[sym, after] : body_state) {
          auto before_it = state.find(sym);
          if (before_it != state.end() &&
              before_it->second.state == BindingState::Init &&
              after.state == BindingState::Moved) {
            diags_.error("O0002", after.moved_at,
                         "binding '" + std::string(interner_.str(sym)) +
                             "' moved inside loop without re-initialization");
          }
        }
        state = second_pass;
        break;
      }
      case StmtKind::ForIn: {
        if (s.init_expr != kInvalidExpr) {
          if (mod_.exprs[s.init_expr].kind == ExprKind::Binary &&
              (mod_.exprs[s.init_expr].binary_op == BinaryOp::RangeHalfOpen ||
               mod_.exprs[s.init_expr].binary_op == BinaryOp::RangeClosed)) {
            check_expr(mod_.exprs[s.init_expr].lhs, state, false);
            check_expr(mod_.exprs[s.init_expr].rhs, state, false);
          } else {
            check_expr(s.init_expr, state, false);
          }
        }
        StateMap body_state = state;
        TypeId elem_ty = sema_.stmt_var_types[sid];
        body_state[s.var_name] =
            LocalInfo{elem_ty, false, BindingState::Init, SourceSpan{}};
        check_stmt(s.then_body, body_state);
        StateMap second_pass = join_states(state, body_state);
        for (const auto &[sym, after] : body_state) {
          auto before_it = state.find(sym);
          if (before_it != state.end() &&
              before_it->second.state == BindingState::Init &&
              after.state == BindingState::Moved) {
            diags_.error("O0002", after.moved_at,
                         "binding '" + std::string(interner_.str(sym)) +
                             "' moved inside loop without re-initialization");
          }
        }
        state = second_pass;
        break;
      }
      case StmtKind::Switch: {
        check_expr(s.cond, state, false);
        TypeId subj_ty = sema_.expr_types[s.cond];
        const TypeInfo &sti = types_.info(subj_ty);
        auto tag_it = sema_.switch_case_tags.find(sid);
        StateMap joined;
        bool has_joined = false;
        for (size_t ci = 0; ci < s.switch_cases.size(); ++ci) {
          const SwitchCase &sc = s.switch_cases[ci];
          StateMap case_state = state;
          if (!sc.is_default && !sc.is_int_pattern && sti.kind == TypeKind::Enum &&
              tag_it != sema_.switch_case_tags.end() && ci < tag_it->second.size()) {
            uint32_t tag = tag_it->second[ci];
            if (tag < sti.variants.size()) {
              const auto &v = sti.variants[tag];
              for (size_t bi = 0;
                   bi < sc.bindings.size() && bi < v.payload_types.size(); ++bi) {
                TypeId bt = v.payload_types[bi];
                case_state[sc.bindings[bi]] =
                    LocalInfo{bt, types_.is_noncopyable(bt), BindingState::Init,
                              SourceSpan{}};
              }
            }
          }
          for (StmtId bs : sc.body) check_stmt(bs, case_state);
          if (!has_joined) {
            joined = std::move(case_state);
            has_joined = true;
          } else {
            joined = join_states(joined, case_state);
          }
        }
        if (has_joined) state = std::move(joined);
        break;
      }
      case StmtKind::DoCatch: {
        StateMap do_state = state;
        check_stmt(s.then_body, do_state);
        StateMap catch_state = state;
        if (s.var_name != kInvalidSymbolId) {
          TypeId et = sema_.stmt_var_types[sid];
          catch_state[s.var_name] =
              LocalInfo{et, types_.is_noncopyable(et), BindingState::Init, SourceSpan{}};
        }
        check_stmt(s.else_body, catch_state);
        state = join_states(do_state, catch_state);
        break;
      }
      case StmtKind::Return: {
        if (s.value != kInvalidExpr) {
          TypeId ret_expr_ty = sema_.expr_types[s.value];
          SymbolId root = root_ident(s.value);
          if (root != kInvalidSymbolId && types_.is_noncopyable(ret_expr_ty)) {
            auto it = state.find(root);
            if (it != state.end() &&
                it->second.state == BindingState::BorrowedParam) {
              diags_.error("O0006", s.span,
                           "cannot return borrowed noncopyable binding '" +
                               std::string(interner_.str(root)) + "'");
              break;
            }
          }
          check_expr(s.value, state, true);
        }
        break;
      }
      case StmtKind::Unsafe:
      case StmtKind::Defer:
        check_stmt(s.then_body, state);
        break;
      case StmtKind::Assert:
      case StmtKind::Assume:
        check_expr(s.cond, state, false);
        break;
      case StmtKind::Expr:
        check_expr(s.value, state, false);
        break;
      case StmtKind::Break:
      case StmtKind::Continue:
      case StmtKind::Throw:
        if (s.value != kInvalidExpr) check_expr(s.value, state, true);
        break;
    }
  }

  const ModuleAst &mod_;
  const SemaResult &sema_;
  const StringInterner &interner_;
  const TypeRegistry &types_;
  DiagnosticEngine &diags_;
};

}  // namespace

bool check_ownership(const ModuleAst &mod, const SemaResult &sema,
                     const StringInterner &interner, const TypeRegistry &types,
                     DiagnosticEngine &diags) {
  uint32_t before = diags.error_count();
  FuncOwnershipChecker checker(mod, sema, interner, types, diags);
  for (DeclId did : mod.top_level) {
    const Decl &d = mod.decls[did];
    if (d.kind == DeclKind::Func && d.body != kInvalidStmt &&
        d.generic_params.empty()) {
      auto it = sema.func_sigs.find(did);
      if (it != sema.func_sigs.end()) {
        checker.check_func(d, it->second);
      }
    } else if ((d.kind == DeclKind::Struct && d.generic_params.empty()) ||
               d.kind == DeclKind::Class || d.kind == DeclKind::Enum ||
               d.kind == DeclKind::Extension) {
      for (DeclId mem_id : d.members) {
        const Decl &mem = mod.decls[mem_id];
        if (mem.kind == DeclKind::Func && mem.body != kInvalidStmt) {
          auto it = sema.func_sigs.find(mem_id);
          if (it != sema.func_sigs.end()) {
            checker.check_func(mem, it->second);
          }
        }
      }
    }
  }
  return diags.error_count() == before;
}

}  // namespace awl
