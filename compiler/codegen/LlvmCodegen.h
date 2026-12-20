#pragma once

#include <cstdint>
#include <string>

#include "AwlIR.h"
#include "BinaryHardener.h"
#include "DiagnosticEngine.h"
#include "SourceManager.h"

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
  bool emit_debug_info = false;
  const SourceManager *source_manager = nullptr;
  std::string source_filename;
  std::string source_directory;
  uint32_t debug_line_offset = 0;
  HardenOptions harden;
};

// Lowers verified Awl IR into LLVM IR, runs LLVM verification and requested
// optimization level, and writes .ll, .s, or native Mach-O .o to output_path
// (or returns text in *out_text if output_path == "-").
bool generate_code(const IrModule &ir, const TypeRegistry &types,
                   const CodegenOptions &opts, DiagnosticEngine &diags,
                   std::string *out_text = nullptr);

}  // namespace awl
