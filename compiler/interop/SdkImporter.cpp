#include "SdkImporter.h"

#include <clang-c/Index.h>

#include <filesystem>
#include <unordered_map>

namespace awl {

namespace {

std::string cx_to_string(CXString s) {
  const char *cstr = clang_getCString(s);
  std::string out = cstr ? cstr : "";
  clang_disposeString(s);
  return out;
}

struct VisitorCtx {
  std::unordered_map<std::string, size_t> class_index;
  SdkImportResult *result = nullptr;
};

CXChildVisitResult visit_objc_members(CXCursor cursor, CXCursor /*parent*/,
                                      CXClientData data) {
  auto *cls = static_cast<ImportedObjCClass *>(data);
  CXCursorKind kind = clang_getCursorKind(cursor);
  if (kind == CXCursor_ObjCSuperClassRef) {
    cls->superclass = cx_to_string(clang_getCursorSpelling(cursor));
  } else if (kind == CXCursor_ObjCProtocolRef) {
    cls->protocols.push_back(cx_to_string(clang_getCursorSpelling(cursor)));
  } else if (kind == CXCursor_ObjCPropertyDecl) {
    ImportedObjCMethod m;
    m.selector = cx_to_string(clang_getCursorSpelling(cursor));
    m.return_type = cx_to_string(clang_getTypeSpelling(clang_getCursorType(cursor)));
    cls->methods.push_back(std::move(m));
  } else if (kind == CXCursor_ObjCInstanceMethodDecl ||
             kind == CXCursor_ObjCClassMethodDecl) {
    ImportedObjCMethod m;
    m.selector = cx_to_string(clang_getCursorSpelling(cursor));
    m.is_class_method = (kind == CXCursor_ObjCClassMethodDecl);
    m.return_type = cx_to_string(clang_getTypeSpelling(clang_getCursorResultType(cursor)));
    int nargs = clang_Cursor_getNumArguments(cursor);
    for (int i = 0; i < nargs; ++i) {
      CXCursor arg = clang_Cursor_getArgument(cursor, static_cast<unsigned>(i));
      m.param_types.push_back(cx_to_string(clang_getTypeSpelling(clang_getCursorType(arg))));
    }
    cls->methods.push_back(std::move(m));
  }
  return CXChildVisit_Continue;
}

CXChildVisitResult visit_top_level(CXCursor cursor, CXCursor /*parent*/,
                                   CXClientData data) {
  auto *ctx = static_cast<VisitorCtx *>(data);
  CXCursorKind kind = clang_getCursorKind(cursor);

  if (kind == CXCursor_ObjCInterfaceDecl) {
    std::string name = cx_to_string(clang_getCursorSpelling(cursor));
    if (name.empty()) return CXChildVisit_Continue;
    auto it = ctx->class_index.find(name);
    size_t idx = 0;
    if (it == ctx->class_index.end()) {
      idx = ctx->result->objc_classes.size();
      ctx->class_index[name] = idx;
      ImportedObjCClass cls;
      cls.name = std::move(name);
      ctx->result->objc_classes.push_back(std::move(cls));
    } else {
      idx = it->second;
    }
    clang_visitChildren(cursor, visit_objc_members,
                        &ctx->result->objc_classes[idx]);
  } else if (kind == CXCursor_ObjCCategoryDecl) {
    // Find target class ref inside category and attach category methods/properties.
    std::string target_cls;
    clang_visitChildren(
        cursor,
        [](CXCursor c, CXCursor, CXClientData d) {
          if (clang_getCursorKind(c) == CXCursor_ObjCClassRef) {
            *static_cast<std::string *>(d) = cx_to_string(clang_getCursorSpelling(c));
            return CXChildVisit_Break;
          }
          return CXChildVisit_Continue;
        },
        &target_cls);
    if (!target_cls.empty()) {
      auto it = ctx->class_index.find(target_cls);
      size_t idx = 0;
      if (it == ctx->class_index.end()) {
        idx = ctx->result->objc_classes.size();
        ctx->class_index[target_cls] = idx;
        ImportedObjCClass cls;
        cls.name = std::move(target_cls);
        ctx->result->objc_classes.push_back(std::move(cls));
      } else {
        idx = it->second;
      }
      clang_visitChildren(cursor, visit_objc_members,
                          &ctx->result->objc_classes[idx]);
    }
  } else if (kind == CXCursor_FunctionDecl) {
    std::string name = cx_to_string(clang_getCursorSpelling(cursor));
    if (!name.empty()) {
      ImportedCFunction fn;
      fn.name = std::move(name);
      fn.return_type = cx_to_string(clang_getTypeSpelling(clang_getCursorResultType(cursor)));
      int nargs = clang_Cursor_getNumArguments(cursor);
      for (int i = 0; i < nargs; ++i) {
        CXCursor arg = clang_Cursor_getArgument(cursor, static_cast<unsigned>(i));
        fn.param_types.push_back(cx_to_string(clang_getTypeSpelling(clang_getCursorType(arg))));
      }
      ctx->result->c_functions.push_back(std::move(fn));
    }
  }
  return CXChildVisit_Continue;
}

}  // namespace

SdkImportResult import_apple_sdk_header(const std::string &sdk_path,
                                        const std::string &header_import_code,
                                        const std::string &target_triple) {
  SdkImportResult res;
  CXIndex index = clang_createIndex(/*excludeDeclarationsFromPCH=*/0,
                                    /*displayDiagnostics=*/0);
  if (!index) {
    res.error = "clang_createIndex failed";
    return res;
  }

  const char *virtual_file = "awl_sdk_bridge.m";
  CXUnsavedFile unsaved;
  unsaved.Filename = virtual_file;
  unsaved.Contents = header_import_code.c_str();
  unsaved.Length = static_cast<unsigned long>(header_import_code.size());

  std::vector<const char *> args = {
      "-x", "objective-c",
      "-fobjc-arc",
      "-target", target_triple.c_str(),
      "-isysroot", sdk_path.c_str(),
#ifdef AWL_CLANG_RESOURCE_DIR
      "-resource-dir", AWL_CLANG_RESOURCE_DIR,
#endif
  };

  CXTranslationUnit tu = nullptr;
  CXErrorCode err = clang_parseTranslationUnit2(
      index, virtual_file, args.data(), static_cast<int>(args.size()),
      &unsaved, 1,
      CXTranslationUnit_SkipFunctionBodies | CXTranslationUnit_DetailedPreprocessingRecord,
      &tu);

  if (err != CXError_Success || !tu) {
    res.error = "libclang failed to parse Apple SDK header (CXErrorCode=" +
                std::to_string(static_cast<int>(err)) + ")";
    clang_disposeIndex(index);
    return res;
  }

  unsigned num_diags = clang_getNumDiagnostics(tu);
  for (unsigned i = 0; i < num_diags; ++i) {
    CXDiagnostic d = clang_getDiagnostic(tu, i);
    CXDiagnosticSeverity sev = clang_getDiagnosticSeverity(d);
    if (sev == CXDiagnostic_Error || sev == CXDiagnostic_Fatal) {
      res.error = cx_to_string(clang_formatDiagnostic(d, clang_defaultDiagnosticDisplayOptions()));
      clang_disposeDiagnostic(d);
      clang_disposeTranslationUnit(tu);
      clang_disposeIndex(index);
      return res;
    }
    clang_disposeDiagnostic(d);
  }

  VisitorCtx ctx;
  ctx.result = &res;
  clang_visitChildren(clang_getTranslationUnitCursor(tu), visit_top_level, &ctx);

  clang_disposeTranslationUnit(tu);
  clang_disposeIndex(index);
  res.ok = true;
  return res;
}

bool apple_framework_exists_in_sdk(const std::string &sdk_path,
                                   const std::string &framework_name) {
  if (sdk_path.empty() || framework_name.empty()) return false;
  for (char c : framework_name) {
    bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == '_';
    if (!ok) return false;
  }
  namespace fs = std::filesystem;
  std::error_code ec;
  fs::path fw_dir = fs::path(sdk_path) / "System" / "Library" / "Frameworks" /
                    (framework_name + ".framework");
  return fs::is_directory(fw_dir, ec);
}

SdkImportResult import_apple_framework(const std::string &sdk_path,
                                       const std::string &framework_name,
                                       const std::string &target_triple) {
  if (!apple_framework_exists_in_sdk(sdk_path, framework_name)) {
    SdkImportResult r;
    r.error = "Apple framework '" + framework_name + "' not found in SDK '" + sdk_path + "'";
    return r;
  }
  std::string code = "#import <" + framework_name + "/" + framework_name + ".h>\n";
  return import_apple_sdk_header(sdk_path, code, target_triple);
}

}  // namespace awl
