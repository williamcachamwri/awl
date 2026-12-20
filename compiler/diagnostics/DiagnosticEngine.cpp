#include "DiagnosticEngine.h"

#include <algorithm>
#include <sstream>

namespace awl {

static const char *severity_label(DiagSeverity s) {
  switch (s) {
    case DiagSeverity::Note:
      return "note";
    case DiagSeverity::Warning:
      return "warning";
    case DiagSeverity::Error:
      return "error";
  }
  return "error";
}

void DiagnosticEngine::emit(DiagSeverity severity, std::string code,
                            SourceSpan span, std::string message) {
  if (severity == DiagSeverity::Error) {
    if (error_count_ >= max_errors_) {
      ++suppressed_errors_;
      return;
    }
    ++error_count_;
  }
  diags_.push_back(Diagnostic{severity, std::move(code), std::move(message), span});
}

std::string DiagnosticEngine::format_all(const SourceManager &sm) const {
  std::ostringstream out;
  for (const auto &d : diags_) {
    const SourceFile *file = d.span.is_valid() ? sm.get_file(d.span.file_id) : nullptr;
    if (file) {
      LineColumn lc = sm.line_column(d.span.file_id, d.span.begin);
      out << file->path << ":" << lc.line << ":" << lc.column << ": "
          << severity_label(d.severity);
      if (!d.code.empty()) out << "[" << d.code << "]";
      out << ": " << d.message << "\n";

      std::string_view line = sm.line_text(d.span.file_id, lc.line);
      out << "  " << line << "\n  ";
      const size_t col0 = lc.column > 0 ? lc.column - 1 : 0;
      for (size_t i = 0; i < col0 && i < line.size(); ++i) {
        out << (line[i] == '\t' ? '\t' : ' ');
      }
      const uint32_t max_len =
          col0 < line.size() ? static_cast<uint32_t>(line.size() - col0) : 1u;
      const uint32_t caret_len =
          std::max<uint32_t>(1u, std::min<uint32_t>(d.span.length(), max_len));
      out << '^';
      for (uint32_t i = 1; i < caret_len; ++i) out << '~';
      out << "\n";
    } else {
      out << severity_label(d.severity);
      if (!d.code.empty()) out << "[" << d.code << "]";
      out << ": " << d.message << "\n";
    }
  }
  if (suppressed_errors_ > 0) {
    out << "note: suppressed " << suppressed_errors_
        << " additional error(s) after reaching diagnostic limit (" << max_errors_
        << ")\n";
  }
  return out.str();
}

void DiagnosticEngine::print_all(const SourceManager &sm, std::ostream &os) const {
  os << format_all(sm);
}

}  // namespace awl
