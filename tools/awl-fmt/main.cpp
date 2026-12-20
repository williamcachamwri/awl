#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "DiagnosticEngine.h"
#include "Lexer.h"
#include "Parser.h"
#include "SourceManager.h"

namespace {

std::string trim_ws(std::string_view s) {
  size_t b = 0;
  while (b < s.size() && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r')) ++b;
  size_t e = s.size();
  while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r')) --e;
  return std::string(s.substr(b, e - b));
}

// Counts net brace delta on a single line outside string literals and comments.
struct BraceScan {
  int leading_closes = 0;
  int net_delta = 0;
  bool starts_with_case_or_default = false;
  bool starts_with_contract = false;
};

BraceScan scan_line_structure(const std::string &trimmed, bool &in_block_comment) {
  BraceScan bs;
  auto starts_kw = [&](std::string_view kw) {
    if (trimmed.size() < kw.size()) return false;
    if (trimmed.compare(0, kw.size(), kw) != 0) return false;
    if (trimmed.size() == kw.size()) return true;
    char next = trimmed[kw.size()];
    return !(std::isalnum(static_cast<unsigned char>(next)) || next == '_');
  };
  bs.starts_with_case_or_default = starts_kw("case") || starts_kw("default");
  bs.starts_with_contract =
      starts_kw("requires") || starts_kw("ensures") ||
      starts_kw("invariant") || starts_kw("decreases");

  bool seen_non_close = false;
  bool in_string = false;
  for (size_t i = 0; i < trimmed.size(); ++i) {
    char c = trimmed[i];
    char n = (i + 1 < trimmed.size()) ? trimmed[i + 1] : '\0';
    if (in_block_comment) {
      if (c == '*' && n == '/') {
        in_block_comment = false;
        ++i;
      }
      continue;
    }
    if (in_string) {
      if (c == '\\' && i + 1 < trimmed.size()) {
        ++i;
      } else if (c == '"') {
        in_string = false;
      }
      continue;
    }
    if (c == '/' && n == '/') break;
    if (c == '/' && n == '*') {
      in_block_comment = true;
      ++i;
      continue;
    }
    if (c == '"') {
      in_string = true;
      seen_non_close = true;
      continue;
    }
    if (c == '}') {
      if (!seen_non_close) ++bs.leading_closes;
      --bs.net_delta;
    } else if (c == '{') {
      seen_non_close = true;
      ++bs.net_delta;
    } else if (c != ' ' && c != '\t') {
      seen_non_close = true;
    }
  }
  return bs;
}

std::string normalize_inline_spacing(const std::string &trimmed, bool in_block_comment) {
  if (in_block_comment) return trimmed;
  std::string out;
  out.reserve(trimmed.size() + 8);
  bool in_str = false;
  bool in_bc = false;
  for (size_t i = 0; i < trimmed.size(); ++i) {
    char c = trimmed[i];
    char n = (i + 1 < trimmed.size()) ? trimmed[i + 1] : '\0';
    if (in_bc) {
      out.push_back(c);
      if (c == '*' && n == '/') {
        out.push_back(n);
        ++i;
        in_bc = false;
      }
      continue;
    }
    if (in_str) {
      out.push_back(c);
      if (c == '\\' && i + 1 < trimmed.size()) {
        out.push_back(trimmed[++i]);
      } else if (c == '"') {
        in_str = false;
      }
      continue;
    }
    if (c == '/' && n == '/') {
      out.append(trimmed.substr(i));
      break;
    }
    if (c == '/' && n == '*') {
      in_bc = true;
      out.push_back(c);
      out.push_back(n);
      ++i;
      continue;
    }
    if (c == '"') {
      in_str = true;
      out.push_back(c);
      continue;
    }
    if (c == ' ' || c == '\t') {
      if (!out.empty() && out.back() != ' ' && out.back() != '(' && out.back() != '[') {
        out.push_back(' ');
      }
      continue;
    }
    if (c == ',') {
      if (!out.empty() && out.back() == ' ') out.pop_back();
      out.push_back(',');
      if (n != '\0' && n != ' ' && n != '\t' && n != ')' && n != ']') {
        out.push_back(' ');
      }
      continue;
    }
    if (c == '{' && !out.empty() && out.back() != ' ' && out.back() != '(' && out.back() != '[') {
      out.push_back(' ');
      out.push_back('{');
      continue;
    }
    if ((c == ')' || c == ']') && !out.empty() && out.back() == ' ') {
      out.pop_back();
    }
    out.push_back(c);
  }
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

std::string format_awl_source(const std::string &input) {
  std::vector<std::string> lines;
  std::string cur;
  for (size_t i = 0; i < input.size(); ++i) {
    char c = input[i];
    if (c == '\r') {
      if (i + 1 < input.size() && input[i + 1] == '\n') ++i;
      lines.push_back(cur);
      cur.clear();
    } else if (c == '\n') {
      lines.push_back(cur);
      cur.clear();
    } else {
      cur.push_back(c);
    }
  }
  if (!cur.empty()) lines.push_back(cur);

  // Strip leading and trailing blank lines.
  while (!lines.empty() && trim_ws(lines.front()).empty()) lines.erase(lines.begin());
  while (!lines.empty() && trim_ws(lines.back()).empty()) lines.pop_back();

  std::ostringstream out;
  int indent = 0;
  bool in_block_comment = false;
  int consecutive_blanks = 0;

  for (const std::string &raw : lines) {
    std::string trimmed = trim_ws(raw);
    if (trimmed.empty()) {
      ++consecutive_blanks;
      if (consecutive_blanks <= 1) out << "\n";
      continue;
    }
    consecutive_blanks = 0;

    bool was_in_comment = in_block_comment;
    BraceScan bs = scan_line_structure(trimmed, in_block_comment);
    std::string normalized = normalize_inline_spacing(trimmed, was_in_comment);
    int line_indent = std::max(0, indent - bs.leading_closes);
    if (!was_in_comment && bs.starts_with_contract) {
      line_indent += 1;
    }
    for (int k = 0; k < line_indent; ++k) out << "  ";
    out << normalized << "\n";
    indent = std::max(0, indent + bs.net_delta);
  }
  return out.str();
}

bool validate_syntax(const std::string &path, const std::string &src,
                     std::ostream &err_os) {
  awl::SourceManager sm;
  awl::LoadError lerr;
  auto fid = sm.add_buffer(path, src, &lerr);
  if (!fid.has_value()) {
    err_os << "awl-fmt: " << lerr.message << "\n";
    return false;
  }
  awl::StringInterner interner;
  awl::DiagnosticEngine diags;
  awl::Lexer lexer(sm, *fid, interner, diags);
  auto lex = lexer.lex_all();
  if (diags.has_errors()) {
    diags.print_all(sm, err_os);
    return false;
  }
  awl::Parser parser(sm, *fid, std::move(lex), interner, diags);
  (void)parser.parse_module();
  if (diags.has_errors()) {
    diags.print_all(sm, err_os);
    return false;
  }
  return true;
}

void print_usage(std::ostream &os) {
  os << "Usage: awl-fmt [--check | --write] <file.awl> [more.awl ...]\n"
     << "Options:\n"
     << "  --check    Exit non-zero if any file is not canonically formatted\n"
     << "  --write    Format files in place (atomic rename)\n"
     << "  --version  Print formatter version\n"
     << "  -h, --help Show this help\n";
}

}  // namespace

int main(int argc, char **argv) {
  bool mode_check = false;
  bool mode_write = false;
  std::vector<std::string> files;

  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "--check") {
      mode_check = true;
    } else if (a == "--write" || a == "-w") {
      mode_write = true;
    } else if (a == "--version") {
      std::cout << "awl-fmt 0.1.0-alpha\n";
      return 0;
    } else if (a == "-h" || a == "--help") {
      print_usage(std::cout);
      return 0;
    } else if (!a.empty() && a[0] == '-') {
      std::cerr << "awl-fmt: unknown option '" << a << "'\n";
      return 1;
    } else {
      files.push_back(a);
    }
  }
  if (files.empty()) {
    print_usage(std::cerr);
    return 1;
  }
  if (mode_check && mode_write) {
    std::cerr << "awl-fmt: --check and --write are mutually exclusive\n";
    return 1;
  }

  int exit_code = 0;
  for (const std::string &path : files) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
      std::cerr << "awl-fmt: cannot open '" << path << "'\n";
      return 1;
    }
    std::ostringstream ss;
    ss << ifs.rdbuf();
    std::string original = ss.str();

    if (!validate_syntax(path, original, std::cerr)) {
      std::cerr << "awl-fmt: refusing to format '" << path << "' due to syntax errors\n";
      return 1;
    }

    std::string formatted = format_awl_source(original);
    if (!validate_syntax(path, formatted, std::cerr)) {
      std::cerr << "awl-fmt: internal error: formatted output failed syntax validation\n";
      return 1;
    }

    if (mode_check) {
      if (formatted != original) {
        std::cerr << "awl-fmt: needs formatting: " << path << "\n";
        exit_code = 1;
      }
    } else if (mode_write) {
      if (formatted != original) {
        std::string tmp = path + ".awlfmt." + std::to_string(getpid());
        {
          std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
          if (!ofs) {
            std::cerr << "awl-fmt: cannot write temporary file for '" << path << "'\n";
            return 1;
          }
          ofs << formatted;
        }
        std::error_code ec;
        std::filesystem::rename(tmp, path, ec);
        if (ec) {
          std::filesystem::remove(tmp, ec);
          std::cerr << "awl-fmt: rename failed for '" << path << "': " << ec.message() << "\n";
          return 1;
        }
      }
    } else {
      std::cout << formatted;
    }
  }
  return exit_code;
}
