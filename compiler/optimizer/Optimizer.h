#pragma once

#include "AwlIR.h"

namespace awl {

struct OptStats {
  uint32_t constants_folded = 0;
  uint32_t branches_folded = 0;
  uint32_t loads_forwarded = 0;
  uint32_t arc_null_ops_removed = 0;
  uint32_t arc_pairs_contracted = 0;
  uint32_t dead_insts_removed = 0;
};

// Runs sound Awl IR optimizations (store-to-load forwarding on non-escaping
// allocas, overflow-preserving constant folding, constant-branch folding,
// sound ARC null/pair contraction, and pure DCE). Re-verifies IR afterward.
OptStats optimize_ir(IrModule &ir, const TypeRegistry &types,
                     DiagnosticEngine &diags);

}  // namespace awl
