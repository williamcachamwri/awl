#pragma once

#include <cstdint>
#include <string>
#include <unordered_set>

#include "DiagnosticEngine.h"

namespace llvm {
class Module;
}

namespace awl {

struct HardenOptions {
  // 0 = disabled
  // 1 = string encryption + symbol obfuscation + safe MBA/constant splitting
  // 2 = level 1 + LLVM IR control-flow flattening (CFF) + opaque predicates
  // 3 = level 2 + decoy CFG states + runtime anti-debug guard
  int level = 0;
  bool anti_debug = false;
  bool hide_internal_symbols = true;
  uint64_t seed = 0;  // 0 = cryptographically randomized via arc4random_buf
  std::unordered_set<std::string> preserved_symbols;
};

struct HardenStats {
  uint32_t strings_encrypted = 0;
  uint32_t functions_flattened = 0;
  uint32_t opaque_branches_inserted = 0;
  uint32_t mba_ops_transformed = 0;
  uint32_t symbols_obfuscated = 0;
  bool anti_debug_injected = false;
};

// Applies post-optimization binary hardening transforms to an LLVM Module and
// immediately validates the resulting IR via llvm::verifyModule.
// Strictly skips Objective-C metadata sections and runtime thunks so AppKit,
// libobjc, and codesign remain 100% intact.
bool harden_llvm_module(llvm::Module &mod, const HardenOptions &opts,
                        DiagnosticEngine &diags, HardenStats *stats_out = nullptr);

}  // namespace awl
