# Objective-C Non-Fragile ABI Audit (ARM64 Mach-O)

- Sources audited: `llvm-project` (`0cd4f3c7`, `clang/lib/CodeGen/CGObjCMac.cpp`) and `objc4` (`fb265098`, `runtime/objc-runtime-new.h`, `runtime/Messengers.subproj/objc-msg-arm64.s`).

## 1. Required Mach-O Sections (Non-Fragile ABI v2)

Clang emits into `__DATA` (linker migrates read-only sections to `__DATA_CONST` in linked binaries) and `__TEXT` for cstring metadata, marking metadata globals in `@llvm.compiler.used` (`CGObjCMac.cpp:5062-5075, 5944-6055, 7076-8511`):

| Section | Flags | Purpose |
|---|---|---|
| `__DATA,__objc_imageinfo` | `regular,no_dead_strip` | `{ uint32_t version = 0; uint32_t flags; }` (`ClassProperties = 1<<6`, `SignedClassRO = 1<<4` on arm64e) |
| `__DATA,__objc_classlist` | `regular,no_dead_strip` | Pointers to defined `_class_t` (`OBJC_LABEL_CLASS_$`) |
| `__DATA,__objc_selrefs` | `literal_pointers,no_dead_strip` | Uniqued `SEL` references (`externally_initialized`) |
| `__DATA,__objc_classrefs` | `regular,no_dead_strip` | Indirect `Class` references |
| `__DATA,__objc_superrefs` | `regular,no_dead_strip` | Current class/metaclass references for `objc_msgSendSuper2` |
| `__DATA,__objc_protolist` / `__objc_protorefs` | `coalesced,no_dead_strip` | Weak hidden `_protocol_t` definitions and `@protocol(...)` refs |
| `__DATA, __objc_const` | regular | `_class_ro_t`, `_method_list_t`, `_ivar_list_t`, `_prop_list_t`, `_protocol_list_t` |
| `__DATA, __objc_data` | regular | Mutable `_class_t` (`OBJC_CLASS_$_*`, `OBJC_METACLASS_$_*`) |
| `__DATA, __objc_ivar` | regular | Non-fragile 32-bit ivar offset globals (`OBJC_IVAR_$_Cls.ivar`) |
| `__TEXT,__objc_{classname,methname,methtype}` | `cstring_literals` | Class names, selector names, Objective-C type encodings |

## 2. Core Struct Layouts (LP64 ARM64)

- `_class_t` (40 bytes, `CGObjCMac.cpp:6966-6980`, `objc-runtime-new.h:2635-2644`):
  `{ Class isa; Class superclass; void *cache (&_objc_empty_cache); void *vtable (NULL on macOS >= 10.9); const _class_ro_t *ro; }`
- `_class_ro_t` (`CGObjCMac.cpp:6943-6961`, `objc-runtime-new.h:1598-1628`):
  `{ uint32_t flags; uint32_t instanceStart; uint32_t instanceSize; uint32_t reserved; const uint8_t *ivarLayout; const char *name; const _method_list_t *baseMethods; const _protocol_list_t *baseProtocols; const _ivar_list_t *ivars; const uint8_t *weakIvarLayout; const _prop_list_t *baseProperties; }`
  Compiler flags: `RO_META (0x1)`, `RO_ROOT (0x2)`, `RO_HAS_CXX_STRUCTORS (0x4)`, `RO_HIDDEN (0x10)`, `RO_IS_ARC (0x80)`.
- Big `_method_list_t` (`CGObjCMac.cpp:7653-7751`):
  `{ uint32_t entsize = 24; uint32_t count; struct { SEL _cmd; const char *types; IMP imp; } methods[count]; }`
- `struct objc_super2` (`objc-runtime-new.h:3219-3222`):
  `{ id receiver; Class current_class; }` passed by pointer in `x0` to `objc_msgSendSuper2` (runtime loads `current_class->superclass`).

## 3. Awl Validation Requirement

Because `libobjc` rejects unregistered class structs (`checkIsKnownClass`) and `arm64e` authenticates metadata pointers (`ObjCIsaPointers`, `ObjCSuperPointers`, `ObjCClassROPointers`, `ObjCMethodListPointer`), every Awl `@objc` export path MUST be differentially tested against Clang-emitted Mach-O objects on real Apple Silicon hardware and inspected with `otool -oV` / `nm`.
