#pragma once

#include "Ast.h"
#include "DiagnosticEngine.h"
#include "Sema.h"
#include "TypeSystem.h"

namespace awl {

// Static ownership, borrowing, and definite-initialization analyzer (Section 11).
// Operates on typed AST/CFG per function and rejects:
//  - O0001: reading an uninitialized or conditionally initialized binding
//  - O0002: use after move / double move of a noncopyable or moved binding
//  - O0003: conflicting exclusive (inout) and shared/exclusive borrows in one call
//  - O0004: moving out of a borrowed parameter
//  - O0005: double destruction / invalid partial initialization
//  - O0006: returning or escaping a borrowed noncopyable binding
bool check_ownership(const ModuleAst &mod, const SemaResult &sema,
                     const StringInterner &interner, const TypeRegistry &types,
                     DiagnosticEngine &diags);

}  // namespace awl
