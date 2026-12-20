#include "TypeSystem.h"

#include <limits>

namespace awl {

TypeRegistry::TypeRegistry(StringInterner &interner) : interner_(interner) {
  error_ty_ = add_builtin(TypeKind::Error, "<error>", 0, 1);
  void_ty_ = add_builtin(TypeKind::Void, "Void", 0, 1);
  bool_ty_ = add_builtin(TypeKind::Bool, "Bool", 1, 1);
  i8_ty_ = add_builtin(TypeKind::Int8, "Int8", 1, 1);
  i16_ty_ = add_builtin(TypeKind::Int16, "Int16", 2, 2);
  i32_ty_ = add_builtin(TypeKind::Int32, "Int32", 4, 4);
  i64_ty_ = add_builtin(TypeKind::Int64, "Int64", 8, 8);
  u8_ty_ = add_builtin(TypeKind::UInt8, "UInt8", 1, 1);
  u16_ty_ = add_builtin(TypeKind::UInt16, "UInt16", 2, 2);
  u32_ty_ = add_builtin(TypeKind::UInt32, "UInt32", 4, 4);
  u64_ty_ = add_builtin(TypeKind::UInt64, "UInt64", 8, 8);
  f32_ty_ = add_builtin(TypeKind::Float32, "Float32", 4, 4);
  f64_ty_ = add_builtin(TypeKind::Float64, "Float64", 8, 8);
  // String: { ptr, i64 len } = 16B on ARM64
  string_ty_ = add_builtin(TypeKind::String, "String", 16, 8);
  raw_ptr_ty_ = add_builtin(TypeKind::RawPtr, "RawPointer", 8, 8);
  objc_id_ty_ = add_builtin(TypeKind::ObjCId, "ObjCObject", 8, 8);
  task_group_ty_ = add_builtin(TypeKind::TaskGroup, "TaskGroup", 8, 8);

  // ARM64 aliases: Int == Int64, UInt == UInt64
  builtins_[interner_.intern("Int")] = i64_ty_;
  builtins_[interner_.intern("UInt")] = u64_ty_;
  builtins_[interner_.intern("Double")] = f64_ty_;
  builtins_[interner_.intern("Float")] = f32_ty_;
}

TypeId TypeRegistry::add_builtin(TypeKind kind, const char *name, uint32_t size,
                                 uint32_t align) {
  TypeId id = static_cast<TypeId>(types_.size());
  SymbolId sym = interner_.intern(name);
  TypeInfo ti;
  ti.kind = kind;
  ti.name = sym;
  ti.size = size;
  ti.align = align;
  types_.push_back(std::move(ti));
  builtins_[sym] = id;
  return id;
}

TypeId TypeRegistry::lookup_builtin(SymbolId name) const {
  auto it = builtins_.find(name);
  return it != builtins_.end() ? it->second : kInvalidTypeId;
}

TypeId TypeRegistry::intern_optional(TypeId inner) {
  auto it = optional_cache_.find(inner);
  if (it != optional_cache_.end()) return it->second;
  const TypeInfo &inner_info = types_[inner];
  TypeInfo ti;
  ti.kind = TypeKind::Optional;
  ti.inner = inner;
  ti.is_noncopyable = inner_info.is_noncopyable;
  // Niche optimization: reference/pointer types use null as nil.
  if (inner_info.kind == TypeKind::Class || inner_info.kind == TypeKind::Array ||
      inner_info.kind == TypeKind::TaskGroup ||
      inner_info.kind == TypeKind::ObjCId || inner_info.kind == TypeKind::RawPtr) {
    ti.size = 8;
    ti.align = 8;
  } else {
    uint32_t a = std::max<uint32_t>(1, inner_info.align);
    uint32_t padded = (inner_info.size + a - 1) / a * a;
    ti.size = padded + a;
    ti.align = a;
  }
  TypeId id = static_cast<TypeId>(types_.size());
  types_.push_back(std::move(ti));
  optional_cache_[inner] = id;
  return id;
}

TypeId TypeRegistry::intern_array(TypeId elem) {
  auto it = array_cache_.find(elem);
  if (it != array_cache_.end()) return it->second;
  TypeInfo ti;
  ti.kind = TypeKind::Array;
  ti.inner = elem;
  ti.size = 8;
  ti.align = 8;
  TypeId id = static_cast<TypeId>(types_.size());
  types_.push_back(std::move(ti));
  array_cache_[elem] = id;
  return id;
}

TypeId TypeRegistry::intern_tuple(const std::vector<TypeId> &elems) {
  std::string key;
  for (size_t i = 0; i < elems.size(); ++i) {
    if (i) key += ",";
    key += std::to_string(elems[i]);
  }
  auto it = tuple_cache_.find(key);
  if (it != tuple_cache_.end()) return it->second;

  TypeInfo ti;
  ti.kind = TypeKind::Tuple;
  uint32_t offset = 0;
  uint32_t max_align = 1;
  bool any_nc = false;
  for (size_t i = 0; i < elems.size(); ++i) {
    const TypeInfo &ei = types_[elems[i]];
    uint32_t ea = std::max<uint32_t>(1, ei.align);
    offset = (offset + ea - 1u) / ea * ea;
    ti.fields.push_back(FieldLayout{interner_.intern(std::to_string(i)),
                                    elems[i], offset, true, false, kInvalidExpr, false});
    offset += ei.size;
    max_align = std::max(max_align, ea);
    if (ei.is_noncopyable) any_nc = true;
  }
  ti.align = max_align;
  ti.size = (offset + max_align - 1u) / max_align * max_align;
  ti.is_noncopyable = any_nc;
  TypeId id = static_cast<TypeId>(types_.size());
  types_.push_back(std::move(ti));
  tuple_cache_[key] = id;
  return id;
}

TypeId TypeRegistry::intern_function(const std::vector<TypeId> &params, TypeId ret) {
  std::string key;
  for (size_t i = 0; i < params.size(); ++i) {
    if (i) key += ",";
    key += std::to_string(params[i]);
  }
  key += "->" + std::to_string(ret);
  auto it = func_cache_.find(key);
  if (it != func_cache_.end()) return it->second;

  TypeInfo ti;
  ti.kind = TypeKind::Function;
  ti.param_types = params;
  ti.return_type = ret;
  ti.size = 16;   // { fn_ptr, env_ptr }
  ti.align = 8;
  TypeId id = static_cast<TypeId>(types_.size());
  types_.push_back(std::move(ti));
  func_cache_[key] = id;
  return id;
}

TypeId TypeRegistry::register_nominal(TypeInfo info) {
  TypeId id = static_cast<TypeId>(types_.size());
  types_.push_back(std::move(info));
  return id;
}

bool TypeRegistry::is_signed_int(TypeId id) const {
  if (id >= types_.size()) return false;
  switch (types_[id].kind) {
    case TypeKind::Int8:
    case TypeKind::Int16:
    case TypeKind::Int32:
    case TypeKind::Int64:
      return true;
    default:
      return false;
  }
}

bool TypeRegistry::is_unsigned_int(TypeId id) const {
  if (id >= types_.size()) return false;
  switch (types_[id].kind) {
    case TypeKind::UInt8:
    case TypeKind::UInt16:
    case TypeKind::UInt32:
    case TypeKind::UInt64:
      return true;
    default:
      return false;
  }
}

bool TypeRegistry::is_integer(TypeId id) const {
  return is_signed_int(id) || is_unsigned_int(id);
}

bool TypeRegistry::is_float(TypeId id) const {
  if (id >= types_.size()) return false;
  return types_[id].kind == TypeKind::Float32 ||
         types_[id].kind == TypeKind::Float64;
}

bool TypeRegistry::is_refcounted(TypeId id) const {
  if (id >= types_.size()) return false;
  if (types_[id].kind == TypeKind::Class || types_[id].kind == TypeKind::Array ||
      types_[id].kind == TypeKind::TaskGroup ||
      types_[id].kind == TypeKind::Function || types_[id].kind == TypeKind::ObjCId) {
    return true;
  }
  if (types_[id].kind == TypeKind::Optional && types_[id].inner < types_.size()) {
    TypeKind ik = types_[types_[id].inner].kind;
    return ik == TypeKind::Class || ik == TypeKind::Array ||
           ik == TypeKind::TaskGroup || ik == TypeKind::ObjCId;
  }
  return false;
}

bool TypeRegistry::is_awl_refcounted(TypeId id) const {
  if (id >= types_.size()) return false;
  if (types_[id].kind == TypeKind::Class || types_[id].kind == TypeKind::Array ||
      types_[id].kind == TypeKind::TaskGroup || types_[id].kind == TypeKind::Function) {
    return true;
  }
  if (types_[id].kind == TypeKind::Optional && types_[id].inner < types_.size()) {
    TypeKind ik = types_[types_[id].inner].kind;
    return ik == TypeKind::Class || ik == TypeKind::Array || ik == TypeKind::TaskGroup;
  }
  return false;
}

bool TypeRegistry::is_niche_optional(TypeId id) const {
  if (id >= types_.size() || types_[id].kind != TypeKind::Optional) return false;
  if (types_[id].inner >= types_.size()) return false;
  TypeKind ik = types_[types_[id].inner].kind;
  return ik == TypeKind::Class || ik == TypeKind::Array ||
         ik == TypeKind::TaskGroup || ik == TypeKind::ObjCId || ik == TypeKind::RawPtr;
}

bool TypeRegistry::is_noncopyable(TypeId id) const {
  if (id >= types_.size()) return false;
  return types_[id].is_noncopyable;
}

bool TypeRegistry::is_subclass_of(TypeId sub, TypeId super) const {
  if (sub == super) return true;
  if (sub >= types_.size() || super >= types_.size()) return false;
  if (types_[sub].kind != TypeKind::Class || types_[super].kind != TypeKind::Class) {
    return false;
  }
  TypeId cur = types_[sub].super_type;
  for (int steps = 0; steps < 64 && cur != kInvalidTypeId && cur < types_.size(); ++steps) {
    if (cur == super) return true;
    cur = types_[cur].super_type;
  }
  return false;
}

bool TypeRegistry::is_sendable(TypeId id, uint32_t depth) const {
  if (id >= types_.size() || depth > 32) return false;
  const TypeInfo &ti = types_[id];
  switch (ti.kind) {
    case TypeKind::Void:
    case TypeKind::Bool:
    case TypeKind::Int8:
    case TypeKind::Int16:
    case TypeKind::Int32:
    case TypeKind::Int64:
    case TypeKind::UInt8:
    case TypeKind::UInt16:
    case TypeKind::UInt32:
    case TypeKind::UInt64:
    case TypeKind::Float32:
    case TypeKind::Float64:
    case TypeKind::String:
    case TypeKind::TaskGroup:
      return true;
    case TypeKind::Optional:
      return is_sendable(ti.inner, depth + 1);
    case TypeKind::Struct:
    case TypeKind::Tuple:
      for (const auto &f : ti.fields) {
        if (!is_sendable(f.type, depth + 1)) return false;
      }
      return true;
    case TypeKind::Enum:
      for (const auto &v : ti.variants) {
        for (TypeId pt : v.payload_types) {
          if (!is_sendable(pt, depth + 1)) return false;
        }
      }
      return true;
    case TypeKind::Class:
      // A reference type is Sendable only if it has no mutable fields and all fields are Sendable.
      for (const auto &f : ti.fields) {
        if (f.is_mutable || f.is_weak || !is_sendable(f.type, depth + 1)) return false;
      }
      return true;
    case TypeKind::Array:
    case TypeKind::RawPtr:
    case TypeKind::ObjCId:
    case TypeKind::Function:
    case TypeKind::Error:
      return false;
  }
  return false;
}

uint32_t TypeRegistry::int_bit_width(TypeId id) const {
  if (id >= types_.size()) return 0;
  switch (types_[id].kind) {
    case TypeKind::Int8:
    case TypeKind::UInt8: return 8;
    case TypeKind::Int16:
    case TypeKind::UInt16: return 16;
    case TypeKind::Int32:
    case TypeKind::UInt32: return 32;
    case TypeKind::Int64:
    case TypeKind::UInt64: return 64;
    default: return 0;
  }
}

bool TypeRegistry::fits_int_literal(TypeId id, uint64_t val, bool negated) const {
  if (!is_integer(id)) return false;
  uint32_t bits = int_bit_width(id);
  if (is_unsigned_int(id)) {
    if (negated && val != 0) return false;
    if (bits == 64) return true;
    return val <= ((1ull << bits) - 1ull);
  }
  // Signed integer
  uint64_t max_pos = (bits == 64) ? static_cast<uint64_t>(std::numeric_limits<int64_t>::max())
                                  : ((1ull << (bits - 1)) - 1ull);
  uint64_t max_neg = (bits == 64) ? (1ull << 63) : (1ull << (bits - 1));
  return negated ? (val <= max_neg) : (val <= max_pos);
}

std::string TypeRegistry::format_type(TypeId id) const {
  if (id >= types_.size()) return "<invalid>";
  const TypeInfo &ti = types_[id];
  if (ti.kind == TypeKind::Optional) {
    return format_type(ti.inner) + "?";
  }
  if (ti.kind == TypeKind::Array) {
    return "[" + format_type(ti.inner) + "]";
  }
  if (ti.kind == TypeKind::Tuple) {
    std::string out = "(";
    for (size_t i = 0; i < ti.fields.size(); ++i) {
      if (i) out += ", ";
      out += format_type(ti.fields[i].type);
    }
    out += ")";
    return out;
  }
  if (ti.kind == TypeKind::Function) {
    std::string out = "(";
    for (size_t i = 0; i < ti.param_types.size(); ++i) {
      if (i) out += ", ";
      out += format_type(ti.param_types[i]);
    }
    out += ") -> " + format_type(ti.return_type);
    return out;
  }
  if (ti.name != kInvalidSymbolId) {
    return std::string(interner_.str(ti.name));
  }
  return "<anon>";
}

}  // namespace awl
