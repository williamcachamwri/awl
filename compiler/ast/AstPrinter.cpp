#include "Ast.h"

namespace awl {

namespace {

const char *binop_str(BinaryOp op) {
  switch (op) {
    case BinaryOp::Add: return "+";
    case BinaryOp::Sub: return "-";
    case BinaryOp::Mul: return "*";
    case BinaryOp::Div: return "/";
    case BinaryOp::Rem: return "%";
    case BinaryOp::AddWrap: return "&+";
    case BinaryOp::SubWrap: return "&-";
    case BinaryOp::MulWrap: return "&*";
    case BinaryOp::Eq: return "==";
    case BinaryOp::Ne: return "!=";
    case BinaryOp::Lt: return "<";
    case BinaryOp::Le: return "<=";
    case BinaryOp::Gt: return ">";
    case BinaryOp::Ge: return ">=";
    case BinaryOp::LogAnd: return "&&";
    case BinaryOp::LogOr: return "||";
    case BinaryOp::BitAnd: return "&";
    case BinaryOp::BitOr: return "|";
    case BinaryOp::BitXor: return "^";
    case BinaryOp::Shl: return "<<";
    case BinaryOp::Shr: return ">>";
    case BinaryOp::Coalesce: return "??";
    case BinaryOp::RangeHalfOpen: return "..<";
    case BinaryOp::RangeClosed: return "...";
  }
  return "?";
}

const char *unop_str(UnaryOp op) {
  switch (op) {
    case UnaryOp::Neg: return "-";
    case UnaryOp::LogNot: return "!";
    case UnaryOp::BitNot: return "~";
    case UnaryOp::Try: return "try";
    case UnaryOp::Await: return "await";
    case UnaryOp::Borrow: return "borrow";
    case UnaryOp::Inout: return "inout";
    case UnaryOp::Move: return "move";
  }
  return "?";
}

const char *ownership_str(OwnershipMod m) {
  switch (m) {
    case OwnershipMod::Default: return "";
    case OwnershipMod::Borrow: return "borrow ";
    case OwnershipMod::Inout: return "inout ";
    case OwnershipMod::Move: return "move ";
  }
  return "";
}

void indent(std::ostream &os, int n) {
  for (int i = 0; i < n; ++i) os << "  ";
}

void print_type(const ModuleAst &m, const StringInterner &in, TypeRefId id,
                std::ostream &os) {
  if (id == kInvalidTypeRef || id >= m.types.size()) {
    os << "<inferred>";
    return;
  }
  const TypeRef &t = m.types[id];
  switch (t.kind) {
    case TypeRefKind::Named:
      os << in.str(t.name);
      if (!t.args.empty()) {
        os << "<";
        for (size_t i = 0; i < t.args.size(); ++i) {
          if (i) os << ", ";
          print_type(m, in, t.args[i], os);
        }
        os << ">";
      }
      break;
    case TypeRefKind::Optional:
      print_type(m, in, t.inner, os);
      os << "?";
      break;
    case TypeRefKind::Array:
      os << "[";
      print_type(m, in, t.inner, os);
      os << "]";
      break;
    case TypeRefKind::Tuple:
      os << "(";
      for (size_t i = 0; i < t.args.size(); ++i) {
        if (i) os << ", ";
        print_type(m, in, t.args[i], os);
      }
      os << ")";
      break;
    case TypeRefKind::Function:
      os << "(";
      for (size_t i = 0; i < t.args.size(); ++i) {
        if (i) os << ", ";
        print_type(m, in, t.args[i], os);
      }
      os << ") -> ";
      print_type(m, in, t.ret, os);
      break;
  }
}

void print_expr(const ModuleAst &m, const StringInterner &in, ExprId id,
                std::ostream &os) {
  if (id == kInvalidExpr || id >= m.exprs.size()) {
    os << "<invalid_expr>";
    return;
  }
  const Expr &e = m.exprs[id];
  switch (e.kind) {
    case ExprKind::IntLit: os << e.int_value; break;
    case ExprKind::FloatLit: os << e.float_value; break;
    case ExprKind::BoolLit: os << (e.bool_value ? "true" : "false"); break;
    case ExprKind::StringInterp:
      os << "Interp(";
      for (size_t i = 0; i < e.elements.size(); ++i) {
        if (i) os << " + ";
        print_expr(m, in, e.elements[i], os);
      }
      os << ")";
      break;
    case ExprKind::NilLit: os << "nil"; break;
    case ExprKind::StringLit:
      os << "\"";
      if (e.string_index < m.string_literals.size()) {
        os << m.string_literals[e.string_index];
      }
      os << "\"";
      break;
    case ExprKind::Ident: os << in.str(e.ident); break;
    case ExprKind::Self: os << "self"; break;
    case ExprKind::Super: os << "super"; break;
    case ExprKind::Unary:
      os << "(" << unop_str(e.unary_op) << " ";
      print_expr(m, in, e.lhs, os);
      os << ")";
      break;
    case ExprKind::Binary:
      os << "(";
      print_expr(m, in, e.lhs, os);
      os << " " << binop_str(e.binary_op) << " ";
      print_expr(m, in, e.rhs, os);
      os << ")";
      break;
    case ExprKind::Call:
      print_expr(m, in, e.lhs, os);
      os << "(";
      for (size_t i = 0; i < e.call_args.size(); ++i) {
        if (i) os << ", ";
        if (e.call_args[i].label != kInvalidSymbolId) {
          os << in.str(e.call_args[i].label) << ": ";
        }
        print_expr(m, in, e.call_args[i].value, os);
      }
      os << ")";
      break;
    case ExprKind::Member:
    case ExprKind::OptionalMember:
      print_expr(m, in, e.lhs, os);
      os << (e.kind == ExprKind::OptionalMember ? "?." : ".") << in.str(e.ident);
      break;
    case ExprKind::Index:
      print_expr(m, in, e.lhs, os);
      os << "[";
      print_expr(m, in, e.rhs, os);
      os << "]";
      break;
    case ExprKind::ArrayLit:
      os << "[";
      for (size_t i = 0; i < e.elements.size(); ++i) {
        if (i) os << ", ";
        print_expr(m, in, e.elements[i], os);
      }
      os << "]";
      break;
    case ExprKind::TupleLit:
      os << "(";
      for (size_t i = 0; i < e.elements.size(); ++i) {
        if (i) os << ", ";
        print_expr(m, in, e.elements[i], os);
      }
      os << ")";
      break;
    case ExprKind::Closure:
      os << "{ (";
      for (size_t i = 0; i < e.closure_param_names.size(); ++i) {
        if (i) os << ", ";
        os << in.str(e.closure_param_names[i]);
      }
      os << ") in ... }";
      break;
    case ExprKind::Cast:
      os << "(";
      print_expr(m, in, e.lhs, os);
      os << " as ";
      print_type(m, in, e.target_type, os);
      os << ")";
      break;
    case ExprKind::Ternary:
      os << "(";
      print_expr(m, in, e.lhs, os);
      os << " ? ";
      print_expr(m, in, e.rhs, os);
      os << " : ";
      print_expr(m, in, e.else_expr, os);
      os << ")";
      break;
  }
}

void print_stmt(const ModuleAst &m, const StringInterner &in, StmtId id,
                int depth, std::ostream &os) {
  if (id == kInvalidStmt || id >= m.stmts.size()) return;
  const Stmt &s = m.stmts[id];
  indent(os, depth);
  switch (s.kind) {
    case StmtKind::Block:
      os << "Block {\n";
      for (StmtId child : s.stmts) print_stmt(m, in, child, depth + 1, os);
      indent(os, depth);
      os << "}\n";
      break;
    case StmtKind::VarDecl:
      os << (s.is_mutable ? "Var " : "Let ") << in.str(s.var_name) << ": ";
      print_type(m, in, s.var_type, os);
      if (s.init_expr != kInvalidExpr) {
        os << " = ";
        print_expr(m, in, s.init_expr, os);
      }
      os << "\n";
      break;
    case StmtKind::If:
      os << "If ";
      if (s.var_name != kInvalidSymbolId) {
        os << (s.is_mutable ? "var " : "let ") << in.str(s.var_name) << " = ";
        print_expr(m, in, s.init_expr, os);
      } else {
        print_expr(m, in, s.cond, os);
      }
      os << "\n";
      print_stmt(m, in, s.then_body, depth + 1, os);
      if (s.else_body != kInvalidStmt) {
        indent(os, depth);
        os << "Else\n";
        print_stmt(m, in, s.else_body, depth + 1, os);
      }
      break;
    case StmtKind::Guard:
      os << "Guard ";
      if (s.var_name != kInvalidSymbolId) {
        os << (s.is_mutable ? "var " : "let ") << in.str(s.var_name) << " = ";
        print_expr(m, in, s.init_expr, os);
      } else {
        print_expr(m, in, s.cond, os);
      }
      os << " else\n";
      print_stmt(m, in, s.else_body, depth + 1, os);
      break;
    case StmtKind::RepeatWhile:
      os << "RepeatWhile ";
      print_expr(m, in, s.cond, os);
      os << "\n";
      print_stmt(m, in, s.then_body, depth + 1, os);
      break;
    case StmtKind::While:
      os << "While ";
      if (s.var_name != kInvalidSymbolId) {
        os << (s.is_mutable ? "var " : "let ") << in.str(s.var_name) << " = ";
        print_expr(m, in, s.init_expr, os);
      } else {
        print_expr(m, in, s.cond, os);
      }
      os << "\n";
      for (ExprId inv : s.invariants) {
        indent(os, depth + 1);
        os << "Invariant ";
        print_expr(m, in, inv, os);
        os << "\n";
      }
      print_stmt(m, in, s.then_body, depth + 1, os);
      break;
    case StmtKind::ForIn:
      os << "For " << in.str(s.var_name) << " in ";
      print_expr(m, in, s.init_expr, os);
      os << "\n";
      for (ExprId inv : s.invariants) {
        indent(os, depth + 1);
        os << "Invariant ";
        print_expr(m, in, inv, os);
        os << "\n";
      }
      print_stmt(m, in, s.then_body, depth + 1, os);
      break;
    case StmtKind::Switch:
      os << "Switch ";
      print_expr(m, in, s.cond, os);
      os << "\n";
      for (const SwitchCase &sc : s.switch_cases) {
        indent(os, depth + 1);
        if (sc.is_default) {
          os << "Default:\n";
        } else if (sc.is_int_pattern) {
          os << "Case " << (sc.is_neg_int ? "-" : "") << sc.int_value << ":\n";
        } else {
          os << "Case ." << in.str(sc.variant_name);
          if (!sc.bindings.empty()) {
            os << "(";
            for (size_t i = 0; i < sc.bindings.size(); ++i) {
              if (i) os << ", ";
              os << in.str(sc.bindings[i]);
            }
            os << ")";
          }
          os << ":\n";
        }
        for (StmtId bs : sc.body) print_stmt(m, in, bs, depth + 2, os);
      }
      break;
    case StmtKind::DoCatch:
      os << "Do\n";
      print_stmt(m, in, s.then_body, depth + 1, os);
      indent(os, depth);
      os << "Catch";
      if (s.var_name != kInvalidSymbolId) os << " " << in.str(s.var_name);
      os << "\n";
      print_stmt(m, in, s.else_body, depth + 1, os);
      break;
    case StmtKind::Return:
      os << "Return";
      if (s.value != kInvalidExpr) {
        os << " ";
        print_expr(m, in, s.value, os);
      }
      os << "\n";
      break;
    case StmtKind::Throw:
      os << "Throw ";
      print_expr(m, in, s.value, os);
      os << "\n";
      break;
    case StmtKind::Break: os << "Break\n"; break;
    case StmtKind::Continue: os << "Continue\n"; break;
    case StmtKind::Defer:
      os << "Defer\n";
      print_stmt(m, in, s.then_body, depth + 1, os);
      break;
    case StmtKind::Unsafe:
      os << "Unsafe\n";
      print_stmt(m, in, s.then_body, depth + 1, os);
      break;
    case StmtKind::Assert:
      os << "Assert ";
      print_expr(m, in, s.cond, os);
      os << "\n";
      break;
    case StmtKind::Assume:
      os << "Assume ";
      print_expr(m, in, s.cond, os);
      os << "\n";
      break;
    case StmtKind::Assign:
      os << "Assign ";
      print_expr(m, in, s.target, os);
      os << " = ";
      print_expr(m, in, s.value, os);
      os << "\n";
      break;
    case StmtKind::Expr:
      os << "Expr ";
      print_expr(m, in, s.value, os);
      os << "\n";
      break;
  }
}

void print_decl(const ModuleAst &m, const StringInterner &in, DeclId id,
                int depth, std::ostream &os) {
  if (id == kInvalidDecl || id >= m.decls.size()) return;
  const Decl &d = m.decls[id];
  indent(os, depth);
  switch (d.kind) {
    case DeclKind::Import:
      os << "Import ";
      for (size_t i = 0; i < d.module_path.size(); ++i) {
        if (i) os << ".";
        os << in.str(d.module_path[i]);
      }
      os << "\n";
      break;
    case DeclKind::Func:
      if (has_flag(d.flags, DeclFlags::Verified)) os << "Verified ";
      if (has_flag(d.flags, DeclFlags::Extern)) os << "Extern ";
      if (has_flag(d.flags, DeclFlags::Async)) os << "Async ";
      if (has_flag(d.flags, DeclFlags::Deinit)) {
        os << "Deinit\n";
        if (d.body != kInvalidStmt) print_stmt(m, in, d.body, depth + 1, os);
        break;
      }
      os << "Func " << in.str(d.name) << "(";
      for (size_t i = 0; i < d.params.size(); ++i) {
        if (i) os << ", ";
        os << in.str(d.params[i].name) << ": "
           << ownership_str(d.params[i].ownership);
        print_type(m, in, d.params[i].type, os);
      }
      os << ") -> ";
      print_type(m, in, d.return_type, os);
      os << "\n";
      for (ExprId req : d.requires_clauses) {
        indent(os, depth + 1);
        os << "Requires ";
        print_expr(m, in, req, os);
        os << "\n";
      }
      for (ExprId ens : d.ensures_clauses) {
        indent(os, depth + 1);
        os << "Ensures ";
        print_expr(m, in, ens, os);
        os << "\n";
      }
      if (d.body != kInvalidStmt) print_stmt(m, in, d.body, depth + 1, os);
      break;
    case DeclKind::Struct:
    case DeclKind::Class:
    case DeclKind::Protocol:
    case DeclKind::Extension:
      if (has_flag(d.flags, DeclFlags::ObjC)) os << "@objc ";
      if (has_flag(d.flags, DeclFlags::Noncopyable)) os << "noncopyable ";
      os << (d.kind == DeclKind::Struct ? "Struct "
             : d.kind == DeclKind::Class ? "Class "
             : d.kind == DeclKind::Protocol ? "Protocol " : "Extension ")
         << in.str(d.name) << "\n";
      for (DeclId mem : d.members) print_decl(m, in, mem, depth + 1, os);
      break;
    case DeclKind::Enum:
      os << "Enum " << in.str(d.name) << "\n";
      for (const auto &c : d.enum_cases) {
        indent(os, depth + 1);
        os << "Case " << in.str(c.name) << "\n";
      }
      for (DeclId mem : d.members) print_decl(m, in, mem, depth + 1, os);
      break;
    case DeclKind::Field:
      os << (d.is_mutable ? "VarField " : "LetField ") << in.str(d.name) << ": ";
      print_type(m, in, d.field_type, os);
      os << "\n";
      break;
    case DeclKind::TypeAlias:
      os << "TypeAlias " << in.str(d.name) << " = ";
      print_type(m, in, d.field_type, os);
      os << "\n";
      break;
  }
}

}  // namespace

void print_ast(const ModuleAst &mod, const StringInterner &interner,
               std::ostream &os) {
  os << "Module {\n";
  for (DeclId id : mod.top_level) {
    print_decl(mod, interner, id, 1, os);
  }
  os << "}\n";
}

}  // namespace awl
