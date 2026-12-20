#include "Verifier.h"

#include <algorithm>
#include <limits>
#include <map>
#include <optional>
#include <unordered_map>
#include <unordered_set>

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

struct PathState;

// Exact linear form  k + sum(c_i * v_i)  over Z, used for relational reasoning.
struct Lin {
  std::map<std::string, I128> c;
  I128 k = 0;
};

constexpr I128 kLinLimit = I128(1) << 110;

bool lin_ok(I128 v) { return v > -kLinLimit && v < kLinLimit; }

bool lin_add_scaled(Lin &dst, const Lin &src, I128 scale) {
  I128 t = 0;
  if (__builtin_mul_overflow(src.k, scale, &t) || !lin_ok(t)) return false;
  if (__builtin_add_overflow(dst.k, t, &dst.k) || !lin_ok(dst.k)) return false;
  for (const auto &[v, co] : src.c) {
    I128 s = 0;
    if (__builtin_mul_overflow(co, scale, &s) || !lin_ok(s)) return false;
    I128 &slot = dst.c[v];
    if (__builtin_add_overflow(slot, s, &slot) || !lin_ok(slot)) return false;
    if (slot == 0) dst.c.erase(v);
  }
  return true;
}

std::optional<Lin> linearize(const Term &t, int depth = 0);

std::optional<Lin> linearize(const Term &t, int depth) {
  if (depth > 64) return std::nullopt;
  switch (t.kind) {
    case TermKind::IntConst: {
      if (!lin_ok(t.int_val)) return std::nullopt;
      Lin l;
      l.k = t.int_val;
      return l;
    }
    case TermKind::Var: {
      Lin l;
      l.c[t.var_name] = 1;
      return l;
    }
    case TermKind::Neg: {
      auto a = linearize(t.kids[0], depth + 1);
      if (!a) return std::nullopt;
      Lin out;
      if (!lin_add_scaled(out, *a, -1)) return std::nullopt;
      return out;
    }
    case TermKind::BinOp: {
      if (t.op == BinaryOp::Div || t.op == BinaryOp::Rem) {
        Lin l;
        l.c["#" + t.str()] = 1;
        return l;
      }
      if (t.op != BinaryOp::Add && t.op != BinaryOp::Sub && t.op != BinaryOp::Mul) {
        return std::nullopt;
      }
      auto a = linearize(t.kids[0], depth + 1);
      auto b = linearize(t.kids[1], depth + 1);
      if (!a || !b) return std::nullopt;
      Lin out;
      if (t.op == BinaryOp::Mul) {
        if (a->c.empty()) {
          if (!lin_add_scaled(out, *b, a->k)) return std::nullopt;
        } else if (b->c.empty()) {
          if (!lin_add_scaled(out, *a, b->k)) return std::nullopt;
        } else {
          return std::nullopt;  // non-linear
        }
        return out;
      }
      if (!lin_add_scaled(out, *a, 1)) return std::nullopt;
      if (!lin_add_scaled(out, *b, t.op == BinaryOp::Add ? 1 : -1)) return std::nullopt;
      return out;
    }
    default:
      return std::nullopt;
  }
}

// a - b - delta
std::optional<Lin> lin_diff(const Lin &a, const Lin &b, I128 delta) {
  Lin out;
  if (!lin_add_scaled(out, a, 1) || !lin_add_scaled(out, b, -1)) return std::nullopt;
  if (__builtin_sub_overflow(out.k, delta, &out.k) || !lin_ok(out.k)) return std::nullopt;
  return out;
}

// Converts a comparison term into the list of linear forms known/required >= 0.
bool comparison_to_ge0(const Term &t, std::vector<Lin> &out) {
  if (t.kind != TermKind::BinOp) return false;
  auto l = linearize(t.kids[0]);
  auto r = linearize(t.kids[1]);
  if (!l || !r) return false;
  std::optional<Lin> a, b;
  switch (t.op) {
    case BinaryOp::Lt: a = lin_diff(*r, *l, 1); break;
    case BinaryOp::Le: a = lin_diff(*r, *l, 0); break;
    case BinaryOp::Gt: a = lin_diff(*l, *r, 1); break;
    case BinaryOp::Ge: a = lin_diff(*l, *r, 0); break;
    case BinaryOp::Eq:
      a = lin_diff(*l, *r, 0);
      b = lin_diff(*r, *l, 0);
      if (!b) return false;
      break;
    default: return false;
  }
  if (!a) return false;
  out.push_back(*a);
  if (b) out.push_back(*b);
  return true;
}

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
          case BinaryOp::Rem: {
            if (b->contains(0)) return std::nullopt;
            I128 abs_lo = b->lo < 0 ? -b->lo : b->lo;
            I128 abs_hi = b->hi < 0 ? -b->hi : b->hi;
            I128 max_b = std::max(abs_lo, abs_hi);
            I128 bound = max_b - 1;
            if (a->lo >= 0) {
              return Interval{0, std::min(a->hi, bound)};
            }
            if (a->hi <= 0) {
              return Interval{std::max(a->lo, -bound), 0};
            }
            return Interval{-bound, bound};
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

  // Lower bound of a linear form under current variable bounds (nullopt if any
  // variable with non-zero coefficient is unbounded).
  std::optional<I128> lin_lower(const Lin &l) const {
    I128 lo = l.k;
    for (const auto &[v, co] : l.c) {
      auto it = bounds.find(v);
      if (it == bounds.end()) return std::nullopt;
      I128 a = 0, b = 0;
      if (__builtin_mul_overflow(co, it->second.lo, &a) ||
          __builtin_mul_overflow(co, it->second.hi, &b)) {
        return std::nullopt;
      }
      if (__builtin_add_overflow(lo, std::min(a, b), &lo)) return std::nullopt;
    }
    return lo;
  }

  bool lin_ge0_by_bounds(const Lin &g) const {
    auto lo = lin_lower(g);
    return lo && *lo >= 0;
  }

  // Sound: g >= 0 follows from bounds, or from g = f + d with fact f >= 0 and
  // d >= 0 by bounds, or from g = f1 + f2 + d.
  bool prove_lin_ge0(const Lin &g, uint32_t &steps_left) const {
    if (lin_ge0_by_bounds(g)) return true;
    std::vector<Lin> known;
    for (const Term &f : facts) comparison_to_ge0(f, known);
    for (const Lin &f : known) {
      if (steps_left == 0) return false;
      --steps_left;
      auto d = lin_diff(g, f, 0);
      if (d && lin_ge0_by_bounds(*d)) return true;
    }
    if (known.size() <= 24) {
      for (size_t i = 0; i < known.size(); ++i) {
        for (size_t j = i; j < known.size(); ++j) {
          if (steps_left == 0) return false;
          --steps_left;
          auto d1 = lin_diff(g, known[i], 0);
          if (!d1) continue;
          auto d2 = lin_diff(*d1, known[j], 0);
          if (d2 && lin_ge0_by_bounds(*d2)) return true;
        }
      }
    }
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

    // Relational linear reasoning over Z.
    {
      std::vector<Lin> required;
      if (comparison_to_ge0(goal, required)) {
        bool all = true;
        for (const Lin &g : required) {
          if (!prove_lin_ge0(g, steps_left)) {
            all = false;
            break;
          }
        }
        if (all) return true;
      }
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
    loops_.clear();

    PathState st;
    entry_env_.clear();
    for (size_t i = 0; i < sig.param_names.size(); ++i) {
      std::string pname(interner_.str(sig.param_names[i]));
      Term pvar = Term::make_var(pname);
      st.env[pname] = pvar;
      entry_env_[pname] = pvar;
      if (types_.is_integer(sig.param_types[i])) {
        Interval tb = type_bounds(types_, sig.param_types[i]);
        st.tighten(pname, tb.lo, tb.hi);
      }
    }

    for (ExprId req : fn.requires_clauses) {
      Term rt = eval_expr(req, st, /*check_ops=*/false);
      st.add_fact(rt);
    }

    if (fn.decreases_clause != kInvalidExpr) {
      record_obligation("unsupported",
                        "function-level 'decreases' (recursive termination) is not yet checked",
                        false, "remove the clause or wait for recursion support",
                        mod_.exprs[fn.decreases_clause].span);
    }

    verify_stmt(fn.body, st);

    // Falling off the end of a function is an implicit return.
    if (!st.unreachable) check_ensures(st, nullptr, fn.span);
  }

  void report_unsupported(const Decl &fn, const std::string &why) {
    current_fn_name_ = std::string(interner_.str(fn.name));
    ++report_.functions_checked;
    record_obligation("unsupported", why, false, "", fn.span);
  }

 private:
  struct LoopCtx {
    bool has_break = false;
    std::vector<ExprId> invariants;
    ExprId decreases = kInvalidExpr;
    Term m0;
    bool m0_valid = false;
  };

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

  void unsupported(const char *what, SourceSpan span) {
    record_obligation("unsupported",
                      std::string(what) + " is not modeled by the verifier",
                      false, "move this code out of the verified function", span);
  }

  // Replace a variable's value with a fresh unconstrained symbol (bounded by
  // its integer type, if any). Never touches bounds of existing symbols.
  void havoc(PathState &st, const std::string &name, TypeId ty) {
    std::string fresh = name + "@" + std::to_string(++fresh_counter_);
    st.env[name] = Term::make_var(fresh);
    if (ty != kInvalidTypeId && types_.is_integer(ty)) {
      Interval tb = type_bounds(types_, ty);
      st.bounds[fresh] = tb;
    }
  }

  void check_ensures(PathState &st, const Term *result, SourceSpan span) {
    PathState ret_st = st;
    if (result) ret_st.env["result"] = *result;
    for (ExprId ens : current_fn_->ensures_clauses) {
      Term goal = eval_expr(ens, ret_st, false);
      std::string cex;
      bool ok = ret_st.prove(goal, cex, steps_left_);
      record_obligation("ensures", goal.str(), ok, cex, mod_.exprs[ens].span);
    }
    (void)span;
  }

  // Integer arithmetic safety obligations shared by binary expressions and
  // compound assignments.
  Term arith(BinaryOp op, Term l, Term r, TypeId ty, SourceSpan span,
             PathState &st, bool check_ops) {
    if (check_ops && types_.is_integer(ty)) {
      Interval tb = type_bounds(types_, ty);
      if (op == BinaryOp::Div || op == BinaryOp::Rem) {
        std::string cex;
        bool nz = st.is_provably_nonzero(r, cex);
        record_obligation("div_zero", r.str() + " != 0", nz, cex, span);
        if (types_.is_signed_int(ty)) {
          auto li = st.eval_interval(l);
          auto ri = st.eval_interval(r);
          bool safe_min = st.unreachable || (li && li->lo > tb.lo) ||
                          (ri && !ri->contains(-1));
          record_obligation("div_overflow",
                            "!(" + l.str() + " == MIN && " + r.str() + " == -1)",
                            safe_min,
                            safe_min ? "" : "signed MIN / -1 overflow possible", span);
        }
      } else if (op == BinaryOp::Add || op == BinaryOp::Sub || op == BinaryOp::Mul) {
        Term cand = Term::make_bin(op, l, r);
        auto iv = st.eval_interval(cand);
        bool in_range = st.unreachable || (iv && iv->lo >= tb.lo && iv->hi <= tb.hi);
        if (!in_range && !st.unreachable) {
          // Relational fallback: prove tb.lo <= cand <= tb.hi linearly.
          std::string c1, c2;
          in_range = st.prove(Term::make_bin(BinaryOp::Ge, cand, Term::make_int(tb.lo)), c1,
                              steps_left_) &&
                     st.prove(Term::make_bin(BinaryOp::Le, cand, Term::make_int(tb.hi)), c2,
                              steps_left_);
        }
        std::string cex;
        if (!in_range) {
          cex = iv ? ("result range [" + i128_to_string(iv->lo) + ", " +
                      i128_to_string(iv->hi) + "] exceeds " + types_.format_type(ty) +
                      " [" + i128_to_string(tb.lo) + ", " + i128_to_string(tb.hi) + "]")
                   : ("unbounded arithmetic in " + cand.str());
        }
        record_obligation("overflow", cand.str(), in_range, cex, span);
      }
    }
    switch (op) {
      case BinaryOp::Add: case BinaryOp::Sub: case BinaryOp::Mul:
      case BinaryOp::Eq: case BinaryOp::Ne: case BinaryOp::Lt: case BinaryOp::Le:
      case BinaryOp::Gt: case BinaryOp::Ge: case BinaryOp::LogAnd: case BinaryOp::LogOr:
        return Term::make_bin(op, std::move(l), std::move(r));
      case BinaryOp::Div: case BinaryOp::Rem: {
        Term t = Term::make_bin(op, std::move(l), std::move(r));
        if (t.kind == TermKind::BinOp) {
          if (auto iv = st.eval_interval(t)) {
            st.tighten("#" + t.str(), iv->lo, iv->hi);
          }
        }
        return t;
      }
      default:
        // Wrapping and bitwise operators are not modeled symbolically.
        return Term::make_unknown();
    }
  }

  void havoc_inout_args(ExprId eid, PathState &st) {
    auto cit = sema_.calls.find(eid);
    if (cit == sema_.calls.end()) return;
    const ResolvedCall &rc = cit->second;
    if (rc.func_decl == kInvalidDecl || rc.spec_index >= 0) return;
    auto sit = sema_.func_sigs.find(rc.func_decl);
    if (sit == sema_.func_sigs.end()) return;
    const FuncSig &csig = sit->second;
    for (size_t i = 0; i < rc.ordered_args.size() && i < csig.param_ownership.size(); ++i) {
      if (csig.param_ownership[i] != OwnershipMod::Inout) continue;
      ExprId a = rc.ordered_args[i];
      if (mod_.exprs[a].kind == ExprKind::Unary && mod_.exprs[a].unary_op == UnaryOp::Inout) {
        a = mod_.exprs[a].lhs;
      }
      if (mod_.exprs[a].kind == ExprKind::Ident) {
        havoc(st, std::string(interner_.str(mod_.exprs[a].ident)), sema_.expr_types[a]);
      }
    }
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
        if (e.unary_op == UnaryOp::Neg && mod_.exprs[e.lhs].kind == ExprKind::IntLit) {
          return Term::make_int(-static_cast<I128>(mod_.exprs[e.lhs].int_value));
        }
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
        if (e.unary_op == UnaryOp::BitNot) return Term::make_unknown();
        return inner;  // borrow / inout / move / try preserve value
      }
      case ExprKind::Binary: {
        Term l = eval_expr(e.lhs, st, check_ops);
        Term r = eval_expr(e.rhs, st, check_ops);
        return arith(e.binary_op, std::move(l), std::move(r), ty, e.span, st, check_ops);
      }
      case ExprKind::Call: {
        auto cit = sema_.calls.find(eid);
        if (cit == sema_.calls.end()) return Term::make_unknown();
        const ResolvedCall &rc = cit->second;
        if (rc.kind == CallTargetKind::BuiltinOld) {
          PathState old_st = st;
          old_st.env = entry_env_;
          return eval_expr(rc.ordered_args[0], old_st, false);
        }
        if (rc.kind == CallTargetKind::Function || rc.kind == CallTargetKind::Method) {
          if (rc.spec_index >= 0) {
            record_obligation("verified_call", "call to generic function specialization",
                              false, "generic functions are not yet verifiable", e.span);
            return Term::make_unknown();
          }
          const Decl &callee = mod_.decls[rc.func_decl];
          const FuncSig &csig = sema_.func_sigs.at(rc.func_decl);
          if (!has_flag(callee.flags, DeclFlags::Verified)) {
            record_obligation("verified_call",
                              "call to unverified function '" +
                                  std::string(interner_.str(callee.name)) + "'",
                              false,
                              "verified func may only call verified functions",
                              e.span);
            for (ExprId a : rc.ordered_args) eval_expr(a, st, check_ops);
            havoc_inout_args(eid, st);
            return Term::make_unknown();
          }
          PathState call_st = st;
          call_st.facts.clear();
          for (size_t i = 0; i < rc.ordered_args.size(); ++i) {
            Term av = eval_expr(rc.ordered_args[i], st, check_ops);
            std::string pname(interner_.str(csig.param_names[i]));
            call_st.env[pname] = av;
          }
          for (ExprId req : callee.requires_clauses) {
            Term goal = eval_expr(req, call_st, false);
            std::string cex;
            bool ok = st.prove(goal, cex, steps_left_);
            record_obligation("call_precondition", goal.str(), ok, cex, e.span);
          }
          havoc_inout_args(eid, st);
          return Term::make_unknown();
        }
        if (rc.kind == CallTargetKind::PrimitiveCast) {
          // Integer conversions must not lose information to be modeled.
          Term v = eval_expr(rc.ordered_args[0], st, check_ops);
          TypeId src = sema_.expr_types[rc.ordered_args[0]];
          if (types_.is_integer(src) && types_.is_integer(ty)) {
            Interval tb = type_bounds(types_, ty);
            auto iv = st.eval_interval(v);
            bool ok = st.unreachable || (iv && iv->lo >= tb.lo && iv->hi <= tb.hi);
            record_obligation("conversion", v.str() + " fits " + types_.format_type(ty),
                              ok, ok ? "" : "value may not fit target type", e.span);
            return v;
          }
          return Term::make_unknown();
        }
        for (ExprId a : rc.ordered_args) eval_expr(a, st, check_ops);
        return Term::make_unknown();
      }
      default:
        return Term::make_unknown();
    }
  }

  void collect_written(ExprId eid, std::map<std::string, TypeId> &out) const {
    if (eid == kInvalidExpr) return;
    const Expr &e = mod_.exprs[eid];
    if (e.kind == ExprKind::Unary && e.unary_op == UnaryOp::Inout &&
        mod_.exprs[e.lhs].kind == ExprKind::Ident) {
      out[std::string(interner_.str(mod_.exprs[e.lhs].ident))] = sema_.expr_types[e.lhs];
    }
    if (e.kind == ExprKind::Call) {
      auto cit = sema_.calls.find(eid);
      if (cit != sema_.calls.end() && cit->second.func_decl != kInvalidDecl &&
          cit->second.spec_index < 0) {
        auto sit = sema_.func_sigs.find(cit->second.func_decl);
        if (sit != sema_.func_sigs.end()) {
          const auto &rc = cit->second;
          for (size_t i = 0; i < rc.ordered_args.size() &&
                             i < sit->second.param_ownership.size(); ++i) {
            if (sit->second.param_ownership[i] != OwnershipMod::Inout) continue;
            ExprId a = rc.ordered_args[i];
            if (mod_.exprs[a].kind == ExprKind::Unary) a = mod_.exprs[a].lhs;
            if (mod_.exprs[a].kind == ExprKind::Ident) {
              out[std::string(interner_.str(mod_.exprs[a].ident))] = sema_.expr_types[a];
            }
          }
        }
      }
    }
    collect_written(e.lhs, out);
    collect_written(e.rhs, out);
    for (const auto &a : e.call_args) collect_written(a.value, out);
    for (ExprId el : e.elements) collect_written(el, out);
  }

  void collect_written_stmt(StmtId sid, std::map<std::string, TypeId> &out) const {
    if (sid == kInvalidStmt) return;
    const Stmt &s = mod_.stmts[sid];
    if (s.kind == StmtKind::Assign && mod_.exprs[s.target].kind == ExprKind::Ident) {
      out[std::string(interner_.str(mod_.exprs[s.target].ident))] =
          sema_.expr_types[s.target];
    }
    collect_written(s.cond, out);
    collect_written(s.init_expr, out);
    collect_written(s.value, out);
    collect_written_stmt(s.then_body, out);
    collect_written_stmt(s.else_body, out);
    for (StmtId c : s.stmts) collect_written_stmt(c, out);
    for (const auto &sc : s.switch_cases)
      for (StmtId c : sc.body) collect_written_stmt(c, out);
  }

  PathState join(const PathState &a, const PathState &b) {
    if (a.unreachable) return b;
    if (b.unreachable) return a;
    PathState joined;
    for (const auto &[k, iv] : a.bounds) {
      auto it = b.bounds.find(k);
      if (it != b.bounds.end()) {
        joined.bounds[k] = Interval{std::min(iv.lo, it->second.lo),
                                    std::max(iv.hi, it->second.hi)};
      }
    }
    for (const auto &[k, t] : a.env) {
      auto it = b.env.find(k);
      if (it == b.env.end()) continue;
      if (t.equals(it->second)) {
        joined.env[k] = t;
        continue;
      }
      // Fresh symbol bounded by the hull of both branch values.
      std::string fresh = k + "@" + std::to_string(++fresh_counter_);
      joined.env[k] = Term::make_var(fresh);
      auto ia = a.eval_interval(t);
      auto ib = b.eval_interval(it->second);
      if (ia && ib) {
        joined.bounds[fresh] = Interval{std::min(ia->lo, ib->lo), std::max(ia->hi, ib->hi)};
      }
    }
    // Facts present on both paths remain valid.
    for (const Term &f : a.facts) {
      for (const Term &g : b.facts) {
        if (f.equals(g)) {
          joined.facts.push_back(f);
          break;
        }
      }
    }
    return joined;
  }

  void check_loop_exit_obligations(PathState &st, LoopCtx &ctx, const char *tag) {
    for (ExprId inv : ctx.invariants) {
      Term it = eval_expr(inv, st, false);
      std::string cex;
      bool ok = st.prove(it, cex, steps_left_);
      record_obligation(std::string("loop_invariant_") + tag, it.str(), ok, cex,
                        mod_.exprs[inv].span);
    }
    if (ctx.decreases != kInvalidExpr && ctx.m0_valid) {
      Term m1 = eval_expr(ctx.decreases, st, false);
      Term goal = Term::make_bin(BinaryOp::Lt, m1, ctx.m0);
      std::string cex;
      bool ok = st.prove(goal, cex, steps_left_);
      record_obligation("decreases_step", goal.str(), ok, cex,
                        mod_.exprs[ctx.decreases].span);
    }
  }

  void verify_stmt(StmtId sid, PathState &st) {
    if (sid == kInvalidStmt || st.unreachable) return;
    const Stmt &s = mod_.stmts[sid];

    switch (s.kind) {
      case StmtKind::Block: {
        // Restore bindings shadowed by declarations inside this block.
        std::vector<std::pair<std::string, std::optional<Term>>> saved;
        for (StmtId child : s.stmts) {
          const Stmt &cs = mod_.stmts[child];
          if (cs.kind == StmtKind::VarDecl) {
            std::string n(interner_.str(cs.var_name));
            auto it = st.env.find(n);
            saved.emplace_back(n, it != st.env.end() ? std::optional<Term>(it->second)
                                                     : std::nullopt);
          }
        }
        for (StmtId child : s.stmts) {
          verify_stmt(child, st);
          if (st.unreachable) break;
        }
        if (!st.unreachable) {
          for (auto it = saved.rbegin(); it != saved.rend(); ++it) {
            if (it->second) st.env[it->first] = *it->second;
            else st.env.erase(it->first);
          }
        }
        break;
      }
      case StmtKind::VarDecl: {
        std::string vname(interner_.str(s.var_name));
        TypeId vty = sema_.stmt_var_types[sid];
        Term init = (s.init_expr != kInvalidExpr) ? eval_expr(s.init_expr, st, true)
                                                  : Term::make_unknown();
        if (init.kind == TermKind::Unknown) {
          havoc(st, vname, vty);
        } else {
          st.env[vname] = init;
        }
        break;
      }
      case StmtKind::Assign: {
        Term rhs = eval_expr(s.value, st, true);
        if (mod_.exprs[s.target].kind != ExprKind::Ident) break;  // fields unmodeled
        std::string vname(interner_.str(mod_.exprs[s.target].ident));
        TypeId vty = sema_.expr_types[s.target];
        Term cur = eval_expr(s.target, st, false);
        Term final_v = Term::make_unknown();
        switch (s.assign_op) {
          case AssignOp::Assign: final_v = rhs; break;
          case AssignOp::AddAssign:
            final_v = arith(BinaryOp::Add, cur, rhs, vty, s.span, st, true); break;
          case AssignOp::SubAssign:
            final_v = arith(BinaryOp::Sub, cur, rhs, vty, s.span, st, true); break;
          case AssignOp::MulAssign:
            final_v = arith(BinaryOp::Mul, cur, rhs, vty, s.span, st, true); break;
          case AssignOp::DivAssign:
            final_v = arith(BinaryOp::Div, cur, rhs, vty, s.span, st, true); break;
          case AssignOp::RemAssign:
            final_v = arith(BinaryOp::Rem, cur, rhs, vty, s.span, st, true); break;
          default:
            final_v = Term::make_unknown(); break;
        }
        if (types_.is_float(vty)) final_v = Term::make_unknown();
        if (final_v.kind == TermKind::Unknown) {
          havoc(st, vname, vty);
        } else {
          st.env[vname] = final_v;
        }
        break;
      }
      case StmtKind::If: {
        if (s.var_name != kInvalidSymbolId) {
          unsupported("'if let'", s.span);
          st.unreachable = true;
          break;
        }
        Term cond = eval_expr(s.cond, st, true);
        PathState then_st = st;
        then_st.add_fact(cond);
        verify_stmt(s.then_body, then_st);

        PathState else_st = st;
        else_st.add_fact(Term::make_not(cond));
        if (s.else_body != kInvalidStmt) verify_stmt(s.else_body, else_st);

        if (then_st.unreachable && else_st.unreachable) {
          st.unreachable = true;
        } else {
          st = join(then_st, else_st);
        }
        break;
      }
      case StmtKind::While: {
        if (s.var_name != kInvalidSymbolId) {
          unsupported("'while let'", s.span);
          st.unreachable = true;
          break;
        }
        // 1. Invariants hold on entry.
        for (ExprId inv : s.invariants) {
          Term it = eval_expr(inv, st, false);
          std::string cex;
          bool ok = st.prove(it, cex, steps_left_);
          record_obligation("loop_invariant_entry", it.str(), ok, cex, mod_.exprs[inv].span);
        }
        std::map<std::string, TypeId> written;
        collect_written(s.cond, written);
        collect_written_stmt(s.then_body, written);

        // 2. Arbitrary iteration: havoc written variables, assume invariants + cond.
        LoopCtx ctx;
        ctx.invariants = s.invariants;
        ctx.decreases = s.decreases;
        PathState body_st = st;
        body_st.facts.clear();
        for (const auto &[n, t] : written) havoc(body_st, n, t);
        for (ExprId inv : s.invariants) body_st.add_fact(eval_expr(inv, body_st, false));
        Term cond = eval_expr(s.cond, body_st, true);
        body_st.add_fact(cond);
        if (s.decreases != kInvalidExpr) {
          ctx.m0 = eval_expr(s.decreases, body_st, false);
          ctx.m0_valid = true;
          Term nonneg = Term::make_bin(BinaryOp::Ge, ctx.m0, Term::make_int(0));
          std::string cex;
          bool ok = body_st.prove(nonneg, cex, steps_left_);
          record_obligation("decreases_nonneg", nonneg.str(), ok, cex,
                            mod_.exprs[s.decreases].span);
        }
        loops_.push_back(ctx);
        verify_stmt(s.then_body, body_st);
        LoopCtx done = loops_.back();
        loops_.pop_back();
        // 3. Invariants preserved (and measure decreased) on the back edge.
        if (!body_st.unreachable) check_loop_exit_obligations(body_st, done, "step");

        // 4. After the loop: havoc again; invariants and !cond only hold when
        //    the loop can exit solely through its condition.
        PathState post = st;
        post.facts.clear();
        for (const auto &[n, t] : written) havoc(post, n, t);
        if (!done.has_break) {
          for (ExprId inv : s.invariants) post.add_fact(eval_expr(inv, post, false));
          post.add_fact(Term::make_not(eval_expr(s.cond, post, false)));
        }
        st = std::move(post);
        break;
      }
      case StmtKind::Break:
        if (!loops_.empty()) loops_.back().has_break = true;
        st.unreachable = true;
        break;
      case StmtKind::Continue:
        if (!loops_.empty()) check_loop_exit_obligations(st, loops_.back(), "continue");
        st.unreachable = true;
        break;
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
          check_ensures(st, &rv, s.span);
        } else {
          check_ensures(st, nullptr, s.span);
        }
        st.unreachable = true;
        break;
      }
      case StmtKind::Expr:
        eval_expr(s.value, st, true);
        break;
      case StmtKind::Guard:
      case StmtKind::RepeatWhile:
      case StmtKind::ForIn:
        unsupported("'for ... in' loop", s.span);
        st.unreachable = true;
        break;
      case StmtKind::Switch:
        unsupported("'switch'", s.span);
        st.unreachable = true;
        break;
      case StmtKind::DoCatch:
        unsupported("'do-catch'", s.span);
        st.unreachable = true;
        break;
      case StmtKind::Defer:
        unsupported("'defer'", s.span);
        st.unreachable = true;
        break;
      case StmtKind::Throw:
        unsupported("'throw'", s.span);
        st.unreachable = true;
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
  uint32_t fresh_counter_ = 0;
  std::vector<LoopCtx> loops_;

  const Decl *current_fn_ = nullptr;
  const FuncSig *current_sig_ = nullptr;
  std::string current_fn_name_;
  std::unordered_map<std::string, Term> entry_env_;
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
  auto visit = [&](DeclId did) {
    const Decl &d = mod.decls[did];
    if (d.kind != DeclKind::Func || !has_flag(d.flags, DeclFlags::Verified)) return;
    if (!d.generic_params.empty()) {
      fv.report_unsupported(d, "verified generic functions are not yet supported");
      return;
    }
    if (d.body == kInvalidStmt) return;  // declaration-only contract
    auto it = sema.func_sigs.find(did);
    if (it != sema.func_sigs.end()) fv.verify_func(d, it->second);
  };
  for (DeclId did : mod.top_level) {
    const Decl &d = mod.decls[did];
    if (d.kind == DeclKind::Func) {
      visit(did);
    } else if (d.kind == DeclKind::Struct || d.kind == DeclKind::Class ||
               d.kind == DeclKind::Enum) {
      for (DeclId mem : d.members) {
        if (mod.decls[mem].kind == DeclKind::Func && !d.generic_params.empty() &&
            has_flag(mod.decls[mem].flags, DeclFlags::Verified)) {
          fv.report_unsupported(mod.decls[mem],
                                "verified methods of generic types are not yet supported");
          continue;
        }
        visit(mem);
      }
    }
  }
  return report;
}

}  // namespace awl
