#pragma once

#include <string>
#include <unordered_set>
#include <vector>

namespace awl {

struct ImportedObjCMethod {
  std::string selector;
  std::string return_type;
  bool is_class_method = false;
  std::vector<std::string> param_types;
};

struct ImportedObjCClass {
  std::string name;
  std::string superclass;
  std::vector<std::string> protocols;
  std::vector<ImportedObjCMethod> methods;
};

struct ImportedCFunction {
  std::string name;
  std::string return_type;
  std::vector<std::string> param_types;
  std::string awl_return_type;
  std::vector<std::string> awl_param_types;
  bool is_variadic = false;
  bool awl_compatible = false;
};

struct SdkImportResult {
  bool ok = false;
  std::string error;
  std::vector<ImportedObjCClass> objc_classes;
  std::vector<ImportedCFunction> c_functions;
};

// Imports real Objective-C and C declarations from an Apple SDK header via
// libclang (ADR-006). Never invents framework APIs or hand-parses SDK headers.
SdkImportResult import_apple_sdk_header(const std::string &sdk_path,
                                        const std::string &header_import_code,
                                        const std::string &target_triple = "arm64-apple-macosx15.0.0");

// Verifies that an Apple framework exists inside sdk_path without inventing APIs.
bool apple_framework_exists_in_sdk(const std::string &sdk_path,
                                   const std::string &framework_name);

// Imports an Apple framework umbrella header (<Name>/<Name>.h) via libclang.
SdkImportResult import_apple_framework(const std::string &sdk_path,
                                       const std::string &framework_name,
                                       const std::string &target_triple = "arm64-apple-macosx15.0.0");

// Synthesizes real Awl `extern func` and `typealias` declarations from a
// libclang-parsed Apple SDK result, filtered to referenced symbols not already
// declared in user source.
std::string synthesize_awl_sdk_decls(
    const SdkImportResult &imported,
    const std::unordered_set<std::string> &referenced_names,
    const std::unordered_set<std::string> &already_declared);

}  // namespace awl
