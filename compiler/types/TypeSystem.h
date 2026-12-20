#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "Ast.h"
#include "SourceManager.h"

namespace awl {

using TypeId = uint32_t;
constexpr TypeId kInvalidTypeId = 0xFFFFFFFFu;

enum class TypeKind : uint8_t {
  Error = 0,
  Void,
  Bool,
  Int8,
  Int16,
  Int32,
  Int64,
  UInt8,
  UInt16,
  UInt32,
  UInt64,
  Float32,
  Float64,
  String,
  RawPtr,
  ObjCId,
  TaskGroup,
  Struct,
  Class,
  Enum,
  Optional,
  Array,
  Tuple,
  Function,
};

struct FieldLayout {
  SymbolId name = kInvalidSymbolId;
  TypeId type = kInvalidTypeId;
  uint32_t offset = 0;
  bool is_mutable = false;
  bool is_weak = false;
  ExprId default_init = kInvalidExpr;
  bool is_private = false;
};

struct EnumVariantInfo {
  SymbolId name = kInvalidSymbolId;
  uint32_t tag = 0;
  std::vector<TypeId> payload_types;
  std::vector<uint32_t> payload_offsets;
};

struct VtableEntry {
  SymbolId name = kInvalidSymbolId;
  DeclId decl_id = kInvalidDecl;
  std::string link_name;
  bool is_final = false;
};

struct TypeInfo {
  TypeKind kind = TypeKind::Error;
  SymbolId name = kInvalidSymbolId;
  DeclId decl_id = kInvalidDecl;
  bool is_noncopyable = false;
  bool is_objc = false;
  bool is_final = false;
  uint32_t size = 0;
  uint32_t align = 1;
  uint32_t instance_size = 0;      // Heap object size for Class (header + fields)
  uint32_t instance_align = 8;     // Heap object alignment for Class
  uint32_t enum_payload_size = 0;  // Max payload union bytes for Enum
  uint32_t enum_payload_align = 1; // Max payload alignment for Enum

  TypeId inner = kInvalidTypeId;       // Optional<T>
  TypeId super_type = kInvalidTypeId;  // Class inheritance
  std::vector<FieldLayout> fields;
  std::vector<VtableEntry> vtable;
  std::vector<EnumVariantInfo> variants;
  std::vector<TypeId> param_types;
  std::vector<TypeId> generic_args;
  TypeId return_type = kInvalidTypeId;
};

class TypeRegistry {
 public:
  explicit TypeRegistry(StringInterner &interner);

  TypeId error_ty() const { return error_ty_; }
  TypeId void_ty() const { return void_ty_; }
  TypeId bool_ty() const { return bool_ty_; }
  TypeId i8_ty() const { return i8_ty_; }
  TypeId i16_ty() const { return i16_ty_; }
  TypeId i32_ty() const { return i32_ty_; }
  TypeId i64_ty() const { return i64_ty_; }
  TypeId u8_ty() const { return u8_ty_; }
  TypeId u16_ty() const { return u16_ty_; }
  TypeId u32_ty() const { return u32_ty_; }
  TypeId u64_ty() const { return u64_ty_; }
  TypeId f32_ty() const { return f32_ty_; }
  TypeId f64_ty() const { return f64_ty_; }
  TypeId string_ty() const { return string_ty_; }
  TypeId raw_ptr_ty() const { return raw_ptr_ty_; }
  TypeId objc_id_ty() const { return objc_id_ty_; }
  TypeId task_group_ty() const { return task_group_ty_; }

  TypeId lookup_builtin(SymbolId name) const;
  TypeId intern_optional(TypeId inner);
  TypeId intern_array(TypeId elem);
  TypeId intern_tuple(const std::vector<TypeId> &elems);
  TypeId intern_function(const std::vector<TypeId> &params, TypeId ret);
  TypeId register_nominal(TypeInfo info);
  TypeInfo &mut_info(TypeId id) { return types_[id]; }
  const TypeInfo &info(TypeId id) const { return types_[id]; }

  bool is_integer(TypeId id) const;
  bool is_signed_int(TypeId id) const;
  bool is_unsigned_int(TypeId id) const;
  bool is_float(TypeId id) const;
  bool is_numeric(TypeId id) const { return is_integer(id) || is_float(id); }
  bool is_refcounted(TypeId id) const;
  bool is_awl_refcounted(TypeId id) const;
  bool is_niche_optional(TypeId id) const;
  bool is_noncopyable(TypeId id) const;
  bool is_subclass_of(TypeId sub, TypeId super) const;
  bool is_sendable(TypeId id, uint32_t depth = 0) const;
  uint32_t int_bit_width(TypeId id) const;
  bool fits_int_literal(TypeId id, uint64_t val, bool negated) const;
  std::string format_type(TypeId id) const;

 private:
  TypeId add_builtin(TypeKind kind, const char *name, uint32_t size,
                     uint32_t align);

  StringInterner &interner_;
  std::vector<TypeInfo> types_;
  std::unordered_map<SymbolId, TypeId> builtins_;
  std::unordered_map<TypeId, TypeId> optional_cache_;
  std::unordered_map<TypeId, TypeId> array_cache_;
  std::unordered_map<std::string, TypeId> tuple_cache_;
  std::unordered_map<std::string, TypeId> func_cache_;

  TypeId error_ty_ = 0;
  TypeId void_ty_ = 0;
  TypeId bool_ty_ = 0;
  TypeId i8_ty_ = 0;
  TypeId i16_ty_ = 0;
  TypeId i32_ty_ = 0;
  TypeId i64_ty_ = 0;
  TypeId u8_ty_ = 0;
  TypeId u16_ty_ = 0;
  TypeId u32_ty_ = 0;
  TypeId u64_ty_ = 0;
  TypeId f32_ty_ = 0;
  TypeId f64_ty_ = 0;
  TypeId string_ty_ = 0;
  TypeId raw_ptr_ty_ = 0;
  TypeId objc_id_ty_ = 0;
  TypeId task_group_ty_ = 0;
};

}  // namespace awl
