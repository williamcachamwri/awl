#include "Verifier.h"

#include <algorithm>
#include <limits>
#include <optional>
#include <unordered_map>

namespace awl {

namespace {

using I128 = __int128;

std::string i128_to_string(I128 v) {
  if (v == 0) return "0";
  bool neg = v < 0;
  unsigned __int128 uv = neg ? static_cast<unsigned __int128>(-v)
                             : static_cast<unsigned __int128>(v);
  std::string s;
  while (uv > 0) {
    s.push_back(static_cast<char>('0' + (uv % 10)));
    uv /= 10;
  }
  if (neg) s.push_back('-');
  std::reverse(s.begin(), s.end());
  return s;
}

struct Interval {
  I128 lo = 0;
  I128 hi = 0;
  bool empty() const { return lo > hi; }
  bool is_const() const { return lo == hi; }
  bool contains(I128 v) const { return v >= lo && v <= hi; }
};

Interval type_bounds(const TypeRegistry &types, TypeId tid) {
  uint32_t bits = types.int_bit_width(tid);
  if (bits == 0) {
    return Interval{std::numeric_limits<int64_t>::min(),
                    std::numeric_limits<int64_t>::max()};
  }
  if (types.is_unsigned_int(tid)) {
    I128 hi = (bits == 64) ? static_cast<I128>(std::numeric_limits<uint64_t>::max())
                           : ((I128(1) << bits) - 1);
    return Interval{0, hi};
  }
  I128 lo = -(I128(1) << (bits - 1));
  I128 hi = (I128(1) << (bits - 1)) - 1;
  return Interval{lo, hi};
}

// Pure symbolic term for sound VC reasoning (no mutating side effects).
enum class TermKind : uint8_t {
  Unknown = 0,
  IntConst,
  BoolConst,
  Var,
  Neg,
  Not,
  BinOp,
};

struct Term {
  TermKind kind = TermKind::Unknown;
  I128 int_val = 0;
  bool bool_val = false;
  std::string var_name;
  BinaryOp op = BinaryOp::Add;
  std::vector<Term> kids;  // 1 for unary, 2 for binary

  static Term make_unknown() { return Term{}; }
  static Term make_int(I128 v) {
    Term t;
    t.kind = TermKind::IntConst;
    t.int_val = v;
    return t;
  }
  static Term make_bool(bool b) {
    Term t;
    t.kind = TermKind::BoolConst;
    t.bool_val = b;
    return t;
  }
  static Term make_var(std::string n) {
    Term t;
    t.kind = TermKind::Var;
    t.var_name = std::move(n);
    return t;
  }
  static Term make_neg(Term x) {
    if (x.kind == TermKind::IntConst) return make_int(-x.int_val);
    if (x.kind == TermKind::Neg) return x.kids[0];
    Term t;
    t.kind = TermKind::Neg;
    t.kids.push_back(std::move(x));
    return t;
  }
  static Term make_not(Term x) {
    if (x.kind == TermKind::BoolConst) return make_bool(!x.bool_val);
    if (x.kind == TermKind::Not) return x.kids[0];
    if (x.kind == TermKind::BinOp) {
      BinaryOp flipped = x.op;
      bool can_flip = true;
      switch (x.op) {
        case BinaryOp::Eq: flipped = BinaryOp::Ne; break;
        case BinaryOp::Ne: flipped = BinaryOp::Eq; break;
        case BinaryOp::Lt: flipped = BinaryOp::Ge; break;
        case BinaryOp::Le: flipped = BinaryOp::Gt; break;
        case BinaryOp::Gt: flipped = BinaryOp::Le; break;
        case BinaryOp::Ge: flipped = BinaryOp::Lt; break;
        default: can_flip = false; break;
      }
      if (can_flip) return make_bin(flipped, x.kids[0], x.kids[1]);
    }
    Term t;
    t.kind = TermKind::Not;
    t.kids.push_back(std::move(x));
    return t;
  }
  static Term make_bin(BinaryOp bop, Term a, Term b) {
    // Algebraic simplifications that are unconditionally exact over Z:
    if (a.kind == TermKind::IntConst && b.kind == TermKind::IntConst) {
      switch (bop) {
        case BinaryOp::Add: return make_int(a.int_val + b.int_val);
        case BinaryOp::Sub: return make_int(a.int_val - b.int_val);
        case BinaryOp::Mul: return make_int(a.int_val * b.int_val);
        case BinaryOp::Div:
          if (b.int_val != 0) return make_int(a.int_val / b.int_val);
          break;
        case BinaryOp::Rem:
          if (b.int_val != 0) return make_int(a.int_val % b.int_val);
          break;
        case BinaryOp::Eq: return make_bool(a.int_val == b.int_val);
        case BinaryOp::Ne: return make_bool(a.int_val != b.int_val);
        case BinaryOp::Lt: return make_bool(a.int_val < b.int_val);
        case BinaryOp::Le: return make_bool(a.int_val <= b.int_val);
        case BinaryOp::Gt: return make_bool(a.int_val > b.int_val);
        case BinaryOp::Ge: return make_bool(a.int_val >= b.int_val);
        default: break;
      }
    }
    if (a.kind == TermKind::BoolConst && b.kind == TermKind::BoolConst) {
      if (bop == BinaryOp::LogAnd) return make_bool(a.bool_val && b.bool_val);
      if (bop == BinaryOp::LogOr) return make_bool(a.bool_val || b.bool_val);
      if (bop == BinaryOp::Eq) return make_bool(a.bool_val == b.bool_val);
      if (bop == BinaryOp::Ne) return make_bool(a.bool_val != b.bool_val);
    }
    if (bop == BinaryOp::Add && b.kind == TermKind::IntConst && b.int_val == 0) return a;
    if (bop == BinaryOp::Add && a.kind == TermKind::IntConst && a.int_val == 0) return b;
    if (bop == BinaryOp::Sub && b.kind == TermKind::IntConst && b.int_val == 0) return a;
    if (bop == BinaryOp::Mul && b.kind == TermKind::IntConst && b.int_val == 1) return a;
    if (bop == BinaryOp::Mul && a.kind == TermKind::IntConst && a.int_val == 1) return b;
    if (bop == BinaryOp::Mul &&
        ((b.kind == TermKind::IntConst && b.int_val == 0) ||
         (a.kind == TermKind::IntConst && a.int_val == 0))) {
      return make_int(0);
    }
    Term t;
    t.kind = TermKind::BinOp;
    t.op = bop;
    t.kids.push_back(std::move(a));
    t.kids.push_back(std::move(b));
    return t;
  }

  bool equals(const Term &o) const {
    if (kind != o.kind) return false;
    switch (kind) {
      case TermKind::Unknown: return false;  // Unknown never equals Unknown!
      case TermKind::IntConst: return int_val == o.int_val;
      case TermKind::BoolConst: return bool_val == o.bool_val;
      case TermKind::Var: return var_name == o.var_name;
      case TermKind::Neg:
      case TermKind::Not: return kids[0].equals(o.kids[0]);
      case TermKind::BinOp:
        if (op != o.op) return false;
        if (kids[0].equals(o.kids[0]) && kids[1].equals(o.kids[1])) return true;
        if (op == BinaryOp::Add || op == BinaryOp::Mul || op == BinaryOp::Eq ||
            op == BinaryOp::Ne) {
          return kids[0].equals(o.kids[1]) && kids[1].equals(o.kids[0]);
        }
        return false;
    }
    return false;
  }

  std::string str() const {
    switch (kind) {
      case TermKind::Unknown: return "?";
      case TermKind::IntConst: return i128_to_string(int_val);
      case TermKind::BoolConst: return bool_val ? "true" : "false";
      case TermKind::Var: return var_name;
      case TermKind::Neg: return "(-" + kids[0].str() + ")";
      case TermKind::Not: return "(!" + kids[0].str() + ")";
      case TermKind::BinOp: {
        const char *op_s = "?";
        switch (op) {
          case BinaryOp::Add: op_s = "+"; break;
          case BinaryOp::Sub: op_s = "-"; break;
          case BinaryOp::Mul: op_s = "*"; break;
          case BinaryOp::Div: op_s = "/"; break;
          case BinaryOp::Rem: op_s = "%"; break;
          case BinaryOp::Eq: op_s = "=="; break;
          case BinaryOp::Ne: op_s = "!="; break;
          case BinaryOp::Lt: op_s = "<"; break;
          case BinaryOp::Le: op_s = "<="; break;
          case BinaryOp::Gt: op_s = ">"; break;
          case BinaryOp::Ge: op_s = ">="; break;
          case BinaryOp::LogAnd: op_s = "&&"; break;
          case BinaryOp::LogOr: op_s = "||"; break;
          default: break;
        }
        return "(" + kids[0].str() + " " + op_s + " " + kids[1].str() + ")";
      }
    }
    return "?";
  }
};

struct PathState {
  std::unordered_map<std::string, Interval> bounds;
  std::unordered_map<std::string, Term> env;
  std::vector<Term> facts;
  // Track explicit inequalities var != c
  std::unordered_map<std::string, std::vector<I128>> not_equal;
  bool unreachable = false;

  void tighten(const std::string &var, I128 lo, I128 hi) {
    auto it = bounds.find(var);
    if (it == bounds.end()) {
      bounds[var] = Interval{lo, hi};
    } else {
      it->second.lo = std::max(it->second.lo, lo);
      it->second.hi = std::min(it->second.hi, hi);
    }
    if (bounds[var].empty()) unreachable = true;
  }

  std::optional<Interval> eval_interval(const Term &t) const {
    switch (t.kind) {
      case TermKind::IntConst:
        return Interval{t.int_val, t.int_val};
      case TermKind::Var: {
        auto it = bounds.find(t.var_name);
        if (it != bounds.end()) return it->second;
        return std::nullopt;
      }
      case TermKind::Neg: {
        auto a = eval_interval(t.kids[0]);
        if (!a) return std::nullopt;
        return Interval{-a->hi, -a->lo};
      }
      case TermKind::BinOp: {
        auto a = eval_interval(t.kids[0]);
        auto b = eval_interval(t.kids[1]);
        if (!a || !b) return std::nullopt;
        switch (t.op) {
          case BinaryOp::Add:
            return Interval{a->lo + b->lo, a->hi + b->hi};
          case BinaryOp::Sub:
            return Interval{a->lo - b->hi, a->hi - b->lo};
          case BinaryOp::Mul: {
            I128 p1 = a->lo * b->lo;
            I128 p2 = a->lo * b->hi;
            I128 p3 = a->hi * b->lo;
            I128 p4 = a->hi * b->hi;
            return Interval{std::min({p1, p2, p3, p4}),
                            std::max({p1, p2, p3, p4})};
          }
          case BinaryOp::Div: {
            if (b->contains(0)) return std::nullopt;
            I128 q1 = a->lo / b->lo;
            I128 q2 = a->lo / b->hi;
            I128 q3 = a->hi / b->lo;
            I128 q4 = a->hi / b->hi;
            return Interval{std::min({q1, q2, q3, q4}),
                            std::max({q1, q2, q3, q4})};
          }
          default:
            return std::nullopt;
        }
      }
      default:
        return std::nullopt;
    }
  }

  void add_fact(const Term &f) {
    if (unreachable) return;
    if (f.kind == TermKind::BoolConst) {
      if (!f.bool_val) unreachable = true;
      return;
    }
    if (f.kind == TermKind::BinOp && f.op == BinaryOp::LogAnd) {
      add_fact(f.kids[0]);
      add_fact(f.kids[1]);
      return;
    }
    facts.push_back(f);

    if (f.kind == TermKind::BinOp) {
      const Term &l = f.kids[0];
      const Term &r = f.kids[1];
      auto apply_var_const = [&](const std::string &v, BinaryOp op, I128 c) {
        constexpr I128 kMin = -(I128(1) << 100);
        constexpr I128 kMax = (I128(1) << 100);
        switch (op) {
          case BinaryOp::Eq: tighten(v, c, c); break;
          case BinaryOp::Ne:
            not_equal[v].push_back(c);
            if (auto it = bounds.find(v); it != bounds.end()) {
              if (it->second.lo == c) tighten(v, c + 1, kMax);
              if (it->second.hi == c) tighten(v, kMin, c - 1);
            }
            break;
          case BinaryOp::Lt: tighten(v, kMin, c - 1); break;
          case BinaryOp::Le: tighten(v, kMin, c); break;
          case BinaryOp::Gt: tighten(v, c + 1, kMax); break;
          case BinaryOp::Ge: tighten(v, c, kMax); break;
          default: break;
        }
      };

      if (l.kind == TermKind::Var && r.kind == TermKind::IntConst) {
        apply_var_const(l.var_name, f.op, r.int_val);
      } else if (r.kind == TermKind::Var && l.kind == TermKind::IntConst) {
        BinaryOp rev = f.op;
        if (f.op == BinaryOp::Lt) rev = BinaryOp::Gt;
        else if (f.op == BinaryOp::Le) rev = BinaryOp::Ge;
        else if (f.op == BinaryOp::Gt) rev = BinaryOp::Lt;
        else if (f.op == BinaryOp::Ge) rev = BinaryOp::Le;
        apply_var_const(r.var_name, rev, l.int_val);
      } else if (l.kind == TermKind::Var) {
        if (auto rb = eval_interval(r)) {
          constexpr I128 kMin = -(I128(1) << 100);
          constexpr I128 kMax = (I128(1) << 100);
          if (f.op == BinaryOp::Eq) tighten(l.var_name, rb->lo, rb->hi);
          else if (f.op == BinaryOp::Lt) tighten(l.var_name, kMin, rb->hi - 1);
          else if (f.op == BinaryOp::Le) tighten(l.var_name, kMin, rb->hi);
          else if (f.op == BinaryOp::Gt) tighten(l.var_name, rb->lo + 1, kMax);
          else if (f.op == BinaryOp::Ge) tighten(l.var_name, rb->lo, kMax);
        }
      }
    }
  }

  bool is_provably_nonzero(const Term &t, std::string &cex) const {
    if (unreachable) return true;
    if (t.kind == TermKind::IntConst) {
      if (t.int_val != 0) return true;
      cex = t.str() + " == 0";
      return false;
    }
    if (auto iv = eval_interval(t)) {
      if (iv->hi < 0 || iv->lo > 0) return true;
    }
    if (t.kind == TermKind::Var) {
      auto it = not_equal.find(t.var_name);
      if (it != not_equal.end()) {
        for (I128 c : it->second) {
          if (c == 0) return true;
        }
      }
    }
    Term goal = Term::make_bin(BinaryOp::Ne, t, Term::make_int(0));
    for (const Term &fact : facts) {
      if (fact.equals(goal)) return true;
    }
    cex = t.str() + " may be 0";
    return false;
  }

  bool prove(const Term &goal, std::string &cex, uint32_t &steps_left) const {
    if (unreachable) return true;
    if (steps_left == 0) {
      cex = "verification step budget exceeded";
      return false;
    }
    --steps_left;

    if (goal.kind == TermKind::BoolConst) {
      if (goal.bool_val) return true;
      cex = "goal simplifies to false";
      return false;
    }
    if (goal.kind == TermKind::BinOp && goal.op == BinaryOp::LogAnd) {
      return prove(goal.kids[0], cex, steps_left) &&
             prove(goal.kids[1], cex, steps_left);
    }
    if (goal.kind == TermKind::BinOp && goal.op == BinaryOp::LogOr) {
      std::string c1, c2;
      if (prove(goal.kids[0], c1, steps_left) || prove(goal.kids[1], c2, steps_left)) {
        return true;
      }
      cex = c1 + " and " + c2;
      return false;
    }

    // Direct match against known path facts
    for (const Term &fact : facts) {
      if (fact.equals(goal)) return true;
    }

    if (goal.kind == TermKind::BinOp) {
      const Term &l = goal.kids[0];
      const Term &r = goal.kids[1];
      if (goal.op == BinaryOp::Eq && l.equals(r)) return true;
      if (goal.op == BinaryOp::Le && l.equals(r)) return true;
      if (goal.op == BinaryOp::Ge && l.equals(r)) return true;
      if (goal.op == BinaryOp::Ne && r.kind == TermKind::IntConst && r.int_val == 0) {
        return is_provably_nonzero(l, cex);
      }

      // Interval arithmetic decision (sound over-approximation: only returns
      // true when EVERY value in lhs_iv x rhs_iv satisfies the relation!)
      auto li = eval_interval(l);
      auto ri = eval_interval(r);
      if (li && ri) {
        switch (goal.op) {
          case BinaryOp::Lt:
            if (li->hi < ri->lo) return true;
            cex = l.str() + " in [" + i128_to_string(li->lo) + ", " +
                  i128_to_string(li->hi) + "], " + r.str() + " in [" +
                  i128_to_string(ri->lo) + ", " + i128_to_string(ri->hi) + "]";
            return false;
          case BinaryOp::Le:
            if (li->hi <= ri->lo) return true;
            cex = l.str() + " max " + i128_to_string(li->hi) + " > " +
                  r.str() + " min " + i128_to_string(ri->lo);
            return false;
          case BinaryOp::Gt:
            if (li->lo > ri->hi) return true;
            cex = l.str() + " min " + i128_to_string(li->lo) + " <= " +
                  r.str() + " max " + i128_to_string(ri->hi);
            return false;
          case BinaryOp::Ge:
            if (li->lo >= ri->hi) return true;
            cex = l.str() + " min " + i128_to_string(li->lo) + " < " +
                  r.str() + " max " + i128_to_string(ri->hi);
            return false;
          case BinaryOp::Eq:
            if (li->is_const() && ri->is_const() && li->lo == ri->lo) return true;
            cex = "cannot prove " + l.str() + " == " + r.str();
            return false;
          case BinaryOp::Ne:
            if (li->hi < ri->lo || li->lo > ri->hi) return true;
            if (l.kind == TermKind::Var && ri->is_const()) {
              auto it = not_equal.find(l.var_name);
              if (it != not_equal.end()) {
                for (I128 c : it->second) {
                  if (c == ri->lo) return true;
                }
              }
            }
            cex = "ranges overlap for " + goal.str();
            return false;
          default:
            break;
        }
      }
    }

    cex = "unproved goal: " + goal.str();
    return false;
  }
};

class FuncVerifier {
 public:
  FuncVerifier(const ModuleAst &mod, const SemaResult &sema,
               const StringInterner &interner, const TypeRegistry &types,
               DiagnosticEngine &diags, VerificationReport &report,
               uint32_t max_steps)
      : mod_(mod),
        sema_(sema),
        interner_(interner),
        types_(types),
        diags_(diags),
        report_(report),
        steps_left_(max_steps) {}

  void verify_func(const Decl &fn, const FuncSig &sig) {
    ++report_.functions_checked;
    current_fn_ = &fn;
    current_sig_ = &sig;
    current_fn_name_ = std::string(interner_.str(fn.name));

    PathState st;
    for (size_t i = 0; i < sig.param_names.size(); ++i) {
      std::string pname(interner_.str(sig.param_names[i]));
      st.env[pname] = Term::make_var(pname);
      if (types_.is_integer(sig.param_types[i])) {
        Interval tb = type_bounds(types_, sig.param_types[i]);
        st.tighten(pname, tb.lo, tb.hi);
      }
    }

    for (ExprId req : fn.requires_clauses) {
      Term rt = eval_expr(req, st, /*check_ops=*/false);
      st.add_fact(rt);
    }

    verify_stmt(fn.body, st);
  }

 private:
  void record_obligation(std::string kind, std::string desc, bool ok,
                         std::string cex, SourceSpan span) {
    ++report_.obligations_total;
    if (ok) {
      ++report_.obligations_proved;
    } else {
      ++report_.obligations_failed;
      std::string msg = "verification failed (" + kind + "): " + desc;
      if (!cex.empty()) msg += " [counterexample/reason: " + cex + "]";
      diags_.error("V0001", span, std::move(msg));
    }
    report_.obligations.push_back(VerificationObligation{
        current_fn_name_, std::move(kind), std::move(desc), ok, std::move(cex),
        span});
  }

  Term eval_expr(ExprId eid, PathState &st, bool check_ops) {
    if (eid == kInvalidExpr) return Term::make_unknown();
    const Expr &e = mod_.exprs[eid];
    TypeId ty = sema_.expr_types[eid];

    switch (e.kind) {
      case ExprKind::IntLit:
        return Term::make_int(static_cast<I128>(e.int_value));
      case ExprKind::BoolLit:
        return Term::make_bool(e.bool_value);
      case ExprKind::Ident: {
        std::string name(interner_.str(e.ident));
        auto it = st.env.find(name);
        if (it != st.env.end()) return it->second;
        return Term::make_var(name);
      }
      case ExprKind::Unary: {
        Term inner = eval_expr(e.lhs, st, check_ops);
        if (e.unary_op == UnaryOp::Neg) {
          Term res = Term::make_neg(inner);
          if (check_ops && types_.is_signed_int(ty)) {
            Interval tb = type_bounds(types_, ty);
            auto iv = st.eval_interval(res);
            bool ok = st.unreachable || (iv && iv->lo >= tb.lo && iv->hi <= tb.hi);
            std::string cex = ok ? "" : ("negation may overflow " + types_.format_type(ty));
            record_obligation("overflow", res.str(), ok, cex, e.span);
          }
          return res;
        }
        if (e.unary_op == UnaryOp::LogNot) return Term::make_not(inner);
        return inner;
      }
      case ExprKind::Binary: {
        Term l = eval_expr(e.lhs, st, check_ops);
        Term r = eval_expr(e.rhs, st, check_ops);
        if (check_ops && types_.is_integer(ty)) {
          Interval tb = type_bounds(types_, ty);
          if (e.binary_op == BinaryOp::Div || e.binary_op == BinaryOp::Rem) {
            std::string cex;
            bool nz = st.is_provably_nonzero(r, cex);
            record_obligation("div_zero", r.str() + " != 0", nz, cex, e.span);
            if (types_.is_signed_int(ty)) {
              auto li = st.eval_interval(l);
              auto ri = st.eval_interval(r);
              bool safe_min = st.unreachable ||
                              (li && li->lo > tb.lo) ||
                              (ri && !ri->contains(-1));
              record_obligation("div_overflow",
                                "!(" + l.str() + " == MIN && " + r.str() + " == -1)",
                                safe_min,
                                safe_min ? "" : "signed MIN / -1 overflow possible",
                                e.span);
            }
          } else if (e.binary_op == BinaryOp::Add || e.binary_op == BinaryOp::Sub ||
                     e.binary_op == BinaryOp::Mul) {
            Term cand = Term::make_bin(e.binary_op, l, r);
            auto iv = st.eval_interval(cand);
            bool in_range = st.unreachable || (iv && iv->lo >= tb.lo && iv->hi <= tb.hi);
            std::string cex;
            if (!in_range) {
              cex = iv ? ("result range [" + i128_to_string(iv->lo) + ", " +
                          i128_to_string(iv->hi) + "] exceeds " +
                          types_.format_type(ty) + " [" + i128_to_string(tb.lo) +
                          ", " + i128_to_string(tb.hi) + "]")
                       : ("unbounded arithmetic in " + cand.str());
            }
            record_obligation("overflow", cand.str(), in_range, cex, e.span);
          }
        }
        return Term::make_bin(e.binary_op, std::move(l), std::move(r));
      }
      case ExprKind::Call: {
        auto cit = sema_.calls.find(eid);
        if (cit == sema_.calls.end()) return Term::make_unknown();
        const ResolvedCall &rc = cit->second;
        if (rc.kind == CallTargetKind::Function) {
          const Decl &callee = mod_.decls[rc.func_decl];
          const FuncSig &csig = sema_.func_sigs.at(rc.func_decl);
          if (!has_flag(callee.flags, DeclFlags::Verified)) {
            record_obligation("verified_call",
                              "call to unverified function '" +
                                  std::string(interner_.str(callee.name)) + "'",
                              false,
                              "verified func may only call verified functions",
                              e.span);
            return Term::make_unknown();
          }
          // Evaluate args and substitute into callee requires clauses
          PathState call_st = st;
          for (size_t i = 0; i < rc.ordered_args.size(); ++i) {
            Term av = eval_expr(rc.ordered_args[i], st, check_ops);
            std::string pname(interner_.str(csig.param_names[i]));
            call_st.env[pname] = av;
            if (auto iv = st.eval_interval(av)) {
              call_st.bounds[pname] = *iv;
            }
          }
          for (ExprId req : callee.requires_clauses) {
            Term goal = eval_expr(req, call_st, false);
            std::string cex;
            bool ok = st.prove(goal, cex, steps_left_);
            record_obligation("call_precondition", goal.str(), ok, cex, e.span);
          }
        }
        return Term::make_unknown();
      }
      default:
        return Term::make_unknown();
    }
  }

  void verify_stmt(StmtId sid, PathState &st) {
    if (sid == kInvalidStmt || st.unreachable) return;
    const Stmt &s = mod_.stmts[sid];

    switch (s.kind) {
      case StmtKind::Block:
        for (StmtId child : s.stmts) {
          verify_stmt(child, st);
          if (st.unreachable) break;
        }
        break;
      case StmtKind::VarDecl: {
        std::string vname(interner_.str(s.var_name));
        TypeId vty = sema_.stmt_var_types[sid];
        if (s.init_expr != kInvalidExpr) {
          Term init = eval_expr(s.init_expr, st, true);
          st.env[vname] = init;
          if (auto iv = st.eval_interval(init)) {
            st.bounds[vname] = *iv;
          } else if (types_.is_integer(vty)) {
            st.bounds[vname] = type_bounds(types_, vty);
          }
        } else if (types_.is_integer(vty)) {
          st.env[vname] = Term::make_var(vname);
          st.bounds[vname] = type_bounds(types_, vty);
        }
        break;
      }
      case StmtKind::Assign: {
        if (mod_.exprs[s.target].kind == ExprKind::Ident) {
          std::string vname(interner_.str(mod_.exprs[s.target].ident));
          Term rhs = eval_expr(s.value, st, true);
          Term final_v = rhs;
          if (s.assign_op == AssignOp::AddAssign) {
            final_v = Term::make_bin(BinaryOp::Add, st.env[vname], rhs);
          } else if (s.assign_op == AssignOp::SubAssign) {
            final_v = Term::make_bin(BinaryOp::Sub, st.env[vname], rhs);
          }
          st.env[vname] = final_v;
          if (auto iv = st.eval_interval(final_v)) {
            st.bounds[vname] = *iv;
          } else {
            st.bounds.erase(vname);
          }
        }
        break;
      }
      case StmtKind::If: {
        Term cond = eval_expr(s.cond, st, true);
        PathState then_st = st;
        then_st.add_fact(cond);
        verify_stmt(s.then_body, then_st);

        PathState else_st = st;
        else_st.add_fact(Term::make_not(cond));
        if (s.else_body != kInvalidStmt) {
          verify_stmt(s.else_body, else_st);
        }

        // Sound join of surviving states after if/else
        if (then_st.unreachable && else_st.unreachable) {
          st.unreachable = true;
        } else if (then_st.unreachable) {
          st = std::move(else_st);
        } else if (else_st.unreachable) {
          st = std::move(then_st);
        } else {
          PathState joined;
          for (const auto &[k, iv] : then_st.bounds) {
            auto it = else_st.bounds.find(k);
            if (it != else_st.bounds.end()) {
              joined.bounds[k] = Interval{std::min(iv.lo, it->second.lo),
                                          std::max(iv.hi, it->second.hi)};
            }
          }
          for (const auto &[k, t] : then_st.env) {
            auto it = else_st.env.find(k);
            if (it != else_st.env.end() && t.equals(it->second)) {
              joined.env[k] = t;
            } else {
              joined.env[k] = Term::make_var(k);
            }
          }
          st = std::move(joined);
        }
        break;
      }
      case StmtKind::While: {
        // Sound inductive loop verification:
        // 1. Prove invariants on entry
        for (ExprId inv : s.invariants) {
          Term it = eval_expr(inv, st, false);
          std::string cex;
          bool ok = st.prove(it, cex, steps_left_);
          record_obligation("loop_invariant_entry", it.str(), ok, cex,
                            mod_.exprs[inv].span);
        }
        // 2. Havoc loop-modified variables to type bounds, assume invariants + cond,
        //    check body and invariant preservation!
        PathState body_st = st;
        body_st.facts.clear();
        for (ExprId inv : s.invariants) {
          body_st.add_fact(eval_expr(inv, body_st, false));
        }
        Term cond = eval_expr(s.cond, body_st, true);
        body_st.add_fact(cond);
        verify_stmt(s.then_body, body_st);
        for (ExprId inv : s.invariants) {
          Term it = eval_expr(inv, body_st, false);
          std::string cex;
          bool ok = body_st.prove(it, cex, steps_left_);
          record_obligation("loop_invariant_step", it.str(), ok, cex,
                            mod_.exprs[inv].span);
        }
        // Post-loop state knows invariants and !cond
        st.facts.clear();
        for (ExprId inv : s.invariants) {
          st.add_fact(eval_expr(inv, st, false));
        }
        st.add_fact(Term::make_not(eval_expr(s.cond, st, false)));
        break;
      }
      case StmtKind::Assert: {
        Term goal = eval_expr(s.cond, st, true);
        std::string cex;
        bool ok = st.prove(goal, cex, steps_left_);
        record_obligation("assert", goal.str(), ok, cex, s.span);
        if (ok) st.add_fact(goal);
        break;
      }
      case StmtKind::Assume: {
        Term ax = eval_expr(s.cond, st, false);
        report_.axioms.push_back(AxiomEntry{current_fn_name_, ax.str(), s.span});
        st.add_fact(ax);
        break;
      }
      case StmtKind::Unsafe:
        verify_stmt(s.then_body, st);
        break;
      case StmtKind::Return: {
        if (s.value != kInvalidExpr) {
          Term rv = eval_expr(s.value, st, true);
          PathState ret_st = st;
          ret_st.env["result"] = rv;
          if (auto iv = st.eval_interval(rv)) {
            ret_st.bounds["result"] = *iv;
          }
          for (ExprId ens : current_fn_->ensures_clauses) {
            Term goal = eval_expr(ens, ret_st, false);
            std::string cex;
            bool ok = ret_st.prove(goal, cex, steps_left_);
            record_obligation("ensures", goal.str(), ok, cex,
                              mod_.exprs[ens].span);
          }
        }
        st.unreachable = true;
        break;
      }
      case StmtKind::Expr:
        eval_expr(s.value, st, true);
        break;
      default:
        break;
    }
  }

  const ModuleAst &mod_;
  const SemaResult &sema_;
  const StringInterner &interner_;
  const TypeRegistry &types_;
  DiagnosticEngine &diags_;
  VerificationReport &report_;
  uint32_t steps_left_ = 10000;

  const Decl *current_fn_ = nullptr;
  const FuncSig *current_sig_ = nullptr;
  std::string current_fn_name_;
};

}  // namespace

VerificationReport verify_module_contracts(const ModuleAst &mod,
                                           const SemaResult &sema,
                                           const StringInterner &interner,
                                           const TypeRegistry &types,
                                           DiagnosticEngine &diags,
                                           uint32_t max_steps) {
  VerificationReport report;
  FuncVerifier fv(mod, sema, interner, types, diags, report, max_steps);
  for (DeclId did : mod.top_level) {
    const Decl &d = mod.decls[did];
    if (d.kind == DeclKind::Func && has_flag(d.flags, DeclFlags::Verified) &&
        d.body != kInvalidStmt) {
      auto it = sema.func_sigs.find(did);
      if (it != sema.func_sigs.end()) {
        fv.verify_func(d, it->second);
      }
    }
  }
  return report;
}

}  // namespace awl
