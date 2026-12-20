#pragma once

#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

#include "SourceManager.h"

namespace awl {

enum class DiagSeverity : uint8_t {
  Note = 0,
  Warning = 1,
  Error = 2,
};

struct Diagnostic {
  DiagSeverity severity = DiagSeverity::Error;
  std::string code;
  std::string message;
  SourceSpan span;
};

class DiagnosticEngine {
 public:
  explicit DiagnosticEngine(uint32_t max_errors = 64)
      : max_errors_(max_errors) {}

  void emit(DiagSeverity severity, std::string code, SourceSpan span,
            std::string message);
  void error(std::string code, SourceSpan span, std::string message) {
    emit(DiagSeverity::Error, std::move(code), span, std::move(message));
  }
  void warning(std::string code, SourceSpan span, std::string message) {
    emit(DiagSeverity::Warning, std::move(code), span, std::move(message));
  }
  void note(std::string code, SourceSpan span, std::string message) {
    emit(DiagSeverity::Note, std::move(code), span, std::move(message));
  }

  bool has_errors() const { return error_count_ > 0; }
  uint32_t error_count() const { return error_count_; }
  bool limit_reached() const { return suppressed_errors_ > 0; }
  const std::vector<Diagnostic> &diagnostics() const { return diags_; }

  std::string format_all(const SourceManager &sm) const;
  void print_all(const SourceManager &sm, std::ostream &os) const;

 private:
  uint32_t max_errors_ = 64;
  uint32_t error_count_ = 0;
  uint32_t suppressed_errors_ = 0;
  std::vector<Diagnostic> diags_;
};

}  // namespace awl
