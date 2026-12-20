#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "Ast.h"
#include "DiagnosticEngine.h"
#include "Sema.h"
#include "TypeSystem.h"

namespace awl {

struct VerificationObligation {
  std::string func_name;
  std::string kind;  // requires, ensures, div_zero, overflow, assert, call_precondition
  std::string description;
  bool proved = false;
  std::string counterexample;
  SourceSpan span;
};

struct AxiomEntry {
  std::string func_name;
  std::string description;
  SourceSpan span;
};

struct VerificationReport {
  uint32_t functions_checked = 0;
  uint32_t obligations_total = 0;
  uint32_t obligations_proved = 0;
  uint32_t obligations_failed = 0;
  std::vector<VerificationObligation> obligations;
  std::vector<AxiomEntry> axioms;
  bool all_proved() const { return obligations_failed == 0; }
};

// Independent C++20 formal verification engine for `verified func` declarations
// (Section 13 & specification/09-verification.md).
//
// Soundness rule: NEVER accepts an unproved or false obligation. Every failed
// obligation emits a hard compiler error (V0001..V0006) so verified functions
// can never silently downgrade to unverified compilation.
VerificationReport verify_module_contracts(const ModuleAst &mod,
                                           const SemaResult &sema,
                                           const StringInterner &interner,
                                           const TypeRegistry &types,
                                           DiagnosticEngine &diags,
                                           uint32_t max_steps = 10000);

}  // namespace awl
