#pragma once

#include "AwlIR.h"

namespace awl {

struct OptStats {
  uint32_t constants_folded = 0;
  uint32_t dead_insts_removed = 0;
};

// Runs sound Awl IR optimizations (overflow-preserving constant folding and
// pure dead-code elimination). Re-verifies IR invariants afterward.
OptStats optimize_ir(IrModule &ir, const TypeRegistry &types,
                     DiagnosticEngine &diags);

}  // namespace awl
