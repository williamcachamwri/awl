#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "AwlIR.h"

namespace awl {

enum class TrapKind : uint8_t {
  None = 0,
  Overflow,
  DivZero,
  ShiftOutOfRange,
  AssertFailed,
  NullDeref,
  UseAfterFree,
  OverRelease,
  Unreachable,
  StepBudgetExceeded,
  UnsupportedOp,
  MissingFunction,
};

struct InterpResult {
  TrapKind trap = TrapKind::None;
  int64_t int_result = 0;
  double float_result = 0.0;
  bool bool_result = false;
  bool threw_error = false;
  uint64_t retain_ops = 0;
  uint64_t release_ops = 0;
  uint64_t live_objects = 0;
  uint64_t steps_executed = 0;
  std::string trap_message;

  bool ok() const { return trap == TrapKind::None; }
};

// Reference Awl IR interpreter used for differential verification of Awl IR
// optimization passes against unoptimized IR semantics.
InterpResult interpret_ir(const IrModule &ir, const TypeRegistry &types,
                          const std::string &entry_link_name,
                          const std::vector<int64_t> &int_args = {},
                          uint64_t max_steps = 500000);

}  // namespace awl
