#pragma once

#include <cstdint>
#include <string>

#include "AwlIR.h"
#include "DiagnosticEngine.h"

namespace awl {

enum class EmitKind : uint8_t {
  LlvmIr = 0,
  Assembly,
  Object,
};

struct CodegenOptions {
  std::string target_triple = "arm64-apple-macosx15.0.0";
  int opt_level = 0;  // 0..3
  EmitKind emit = EmitKind::Object;
  std::string output_path;
};

// Lowers verified Awl IR into LLVM IR, runs LLVM verification and requested
// optimization level, and writes .ll, .s, or native Mach-O .o to output_path
// (or returns text in *out_text if output_path == "-").
bool generate_code(const IrModule &ir, const TypeRegistry &types,
                   const CodegenOptions &opts, DiagnosticEngine &diags,
                   std::string *out_text = nullptr);

}  // namespace awl
