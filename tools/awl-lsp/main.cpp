#include <algorithm>
#include <cctype>
#include <cstdint>
#include <iostream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include "Ast.h"
#include "DiagnosticEngine.h"
#include "Lexer.h"
#include "OwnershipChecker.h"
#include "Parser.h"
#include "Sema.h"
#include "SourceManager.h"
#include "TypeSystem.h"
#include "Verifier.h"

namespace {

// ---- Minimal self-contained JSON value & parser (zero third-party deps) -----
struct Json {
  enum class Kind { Null, Bool, Int, String, Array, Object };
  Kind kind = Kind::Null;
  bool bval = false;
  int64_t ival = 0;
  std::string sval;
  std::vector<Json> arr;
  std::unordered_map<std::string, Json> obj;

  const Json *get(const std::string &k) const {
    if (kind != Kind::Object) return nullptr;
    auto it = obj.find(k);
    return it == obj.end() ? nullptr : &it->second;
  }
};

struct JsonParser {
  std::string_view s;
  size_t pos = 0;

  void skip_ws() {
    while (pos < s.size() &&
           (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\r' || s[pos] == '\n')) {
      ++pos;
    }
  }

  bool parse_string(std::string &out) {
    if (pos >= s.size() || s[pos] != '"') return false;
    ++pos;
    out.clear();
    while (pos < s.size()) {
      char c = s[pos++];
      if (c == '"') return true;
      if (c == '\\' && pos < s.size()) {
        char e = s[pos++];
        switch (e) {
          case '"': out.push_back('"'); break;
          case '\\': out.push_back('\\'); break;
          case '/': out.push_back('/'); break;
          case 'n': out.push_back('\n'); break;
          case 'r': out.push_back('\r'); break;
          case 't': out.push_back('\t'); break;
          case 'b': out.push_back('\b'); break;
          case 'f': out.push_back('\f'); break;
          case 'u':
            if (pos + 4 <= s.size()) {
              unsigned cp = 0;
              for (int k = 0; k < 4; ++k) {
                char h = s[pos++];
                cp <<= 4;
                if (h >= '0' && h <= '9') cp |= static_cast<unsigned>(h - '0');
                else if (h >= 'a' && h <= 'f') cp |= static_cast<unsigned>(h - 'a' + 10);
                else if (h >= 'A' && h <= 'F') cp |= static_cast<unsigned>(h - 'A' + 10);
              }
              if (cp < 0x80) out.push_back(static_cast<char>(cp));
              else out.push_back('?');
            }
            break;
          default: out.push_back(e); break;
        }
      } else {
        out.push_back(c);
      }
    }
    return false;
  }

  bool parse_value(Json &out, int depth = 0) {
    if (depth > 64) return false;
    skip_ws();
    if (pos >= s.size()) return false;
    char c = s[pos];
    if (c == '{') {
      ++pos;
      out = Json{};
      out.kind = Json::Kind::Object;
      skip_ws();
      if (pos < s.size() && s[pos] == '}') {
        ++pos;
        return true;
      }
      while (pos < s.size()) {
        skip_ws();
        std::string key;
        if (!parse_string(key)) return false;
        skip_ws();
        if (pos >= s.size() || s[pos] != ':') return false;
        ++pos;
        Json val;
        if (!parse_value(val, depth + 1)) return false;
        out.obj[std::move(key)] = std::move(val);
        skip_ws();
        if (pos < s.size() && s[pos] == ',') {
          ++pos;
          continue;
        }
        if (pos < s.size() && s[pos] == '}') {
          ++pos;
          return true;
        }
        return false;
      }
      return false;
    }
    if (c == '[') {
      ++pos;
      out = Json{};
      out.kind = Json::Kind::Array;
      skip_ws();
      if (pos < s.size() && s[pos] == ']') {
        ++pos;
        return true;
      }
      while (pos < s.size()) {
        Json elem;
        if (!parse_value(elem, depth + 1)) return false;
        out.arr.push_back(std::move(elem));
        skip_ws();
        if (pos < s.size() && s[pos] == ',') {
          ++pos;
          continue;
        }
        if (pos < s.size() && s[pos] == ']') {
          ++pos;
          return true;
        }
        return false;
      }
      return false;
    }
    if (c == '"') {
      out = Json{};
      out.kind = Json::Kind::String;
      return parse_string(out.sval);
    }
    if (c == 't' && s.substr(pos, 4) == "true") {
      pos += 4;
      out = Json{};
      out.kind = Json::Kind::Bool;
      out.bval = true;
      return true;
    }
    if (c == 'f' && s.substr(pos, 5) == "false") {
      pos += 5;
      out = Json{};
      out.kind = Json::Kind::Bool;
      out.bval = false;
      return true;
    }
    if (c == 'n' && s.substr(pos, 4) == "null") {
      pos += 4;
      out = Json{};
      out.kind = Json::Kind::Null;
      return true;
    }
    if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
      size_t start = pos;
      if (s[pos] == '-') ++pos;
      while (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos]))) ++pos;
      if (pos < s.size() && s[pos] == '.') {
        ++pos;
        while (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos]))) ++pos;
      }
      out = Json{};
      out.kind = Json::Kind::Int;
      try {
        out.ival = std::stoll(std::string(s.substr(start, pos - start)));
      } catch (...) {
        out.ival = 0;
      }
      return true;
    }
    return false;
  }
};

std::string json_esc(std::string_view s) {
  std::string out;
  out.reserve(s.size() + 8);
  for (unsigned char c : s) {
    if (c == '"') out += "\\\"";
    else if (c == '\\') out += "\\\\";
    else if (c == '\n') out += "\\n";
    else if (c == '\r') out += "\\r";
    else if (c == '\t') out += "\\t";
    else if (c < 0x20) out += " ";
    else out.push_back(static_cast<char>(c));
  }
  return out;
}

void send_lsp_message(const std::string &body) {
  std::cout << "Content-Length: " << body.size() << "\r\n\r\n" << body;
  std::cout.flush();
}

bool read_lsp_message(std::string &out_body) {
  size_t content_len = 0;
  std::string line;
  bool got_header = false;
  while (std::getline(std::cin, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty()) {
      if (got_header) break;
      continue;
    }
    got_header = true;
    constexpr std::string_view kPrefix = "Content-Length:";
    if (line.size() >= kPrefix.size() &&
        std::equal(kPrefix.begin(), kPrefix.end(), line.begin(),
                   [](char a, char b) {
                     return std::tolower(static_cast<unsigned char>(a)) ==
                            std::tolower(static_cast<unsigned char>(b));
                   })) {
      std::string num = line.substr(kPrefix.size());
      size_t p = 0;
      while (p < num.size() && num[p] == ' ') ++p;
      content_len = static_cast<size_t>(std::strtoull(num.c_str() + p, nullptr, 10));
    }
  }
  if (!got_header || content_len == 0 || content_len > 32 * 1024 * 1024) {
    return false;
  }
  out_body.assign(content_len, '\0');
  std::cin.read(out_body.data(), static_cast<std::streamsize>(content_len));
  return std::cin.gcount() == static_cast<std::streamsize>(content_len);
}

struct DocSymbolInfo {
  std::string name;
  int kind = 12;  // 12=Function, 23=Struct, 5=Class, 10=Enum
  uint32_t line = 0;
  uint32_t col = 0;
  uint32_t end_line = 0;
  uint32_t end_col = 0;
  std::string detail;
};

struct AnalyzedDoc {
  std::string text;
  std::string diagnostics_json;
  std::vector<DocSymbolInfo> symbols;
};

AnalyzedDoc analyze_document(const std::string &uri, const std::string &text) {
  AnalyzedDoc doc;
  doc.text = text;

  awl::SourceManager sm;
  awl::LoadError lerr;
  auto fid = sm.add_buffer(uri, text, &lerr);
  if (!fid.has_value()) {
    doc.diagnostics_json =
        "[{\"range\":{\"start\":{\"line\":0,\"character\":0},\"end\":{\"line\":0,\"character\":1}},"
        "\"severity\":1,\"source\":\"awl-lsp\",\"message\":\"" +
        json_esc(lerr.message) + "\"}]";
    return doc;
  }

  awl::StringInterner interner;
  awl::DiagnosticEngine diags;
  awl::Lexer lexer(sm, *fid, interner, diags);
  auto lex = lexer.lex_all();
  awl::Parser parser(sm, *fid, std::move(lex), interner, diags);
  awl::ModuleAst ast = parser.parse_module();
  awl::TypeRegistry types(interner);
  awl::SemaResult sres;
  if (!diags.has_errors()) {
    awl::Sema sema(ast, interner, types, diags);
    sres = sema.analyze();
  }
  if (!diags.has_errors()) {
    (void)awl::check_ownership(ast, sres, interner, types, diags);
  }
  if (!diags.has_errors()) {
    (void)awl::verify_module_contracts(ast, sres, interner, types, diags);
  }

  // Collect document symbols & hover signatures
  for (awl::DeclId did : ast.top_level) {
    const awl::Decl &d = ast.decls[did];
    if (d.name == awl::kInvalidSymbolId) continue;
    DocSymbolInfo sym;
    sym.name = std::string(interner.str(d.name));
    auto b = sm.line_column(d.span.file_id, d.span.begin);
    auto e = sm.line_column(d.span.file_id, d.span.end);
    sym.line = b.line > 0 ? b.line - 1 : 0;
    sym.col = b.column > 0 ? b.column - 1 : 0;
    sym.end_line = e.line > 0 ? e.line - 1 : sym.line;
    sym.end_col = e.column > 0 ? e.column - 1 : sym.col + 1;
    if (d.kind == awl::DeclKind::Func) {
      sym.kind = 12;
      auto it = sres.func_sigs.find(did);
      if (it != sres.func_sigs.end()) {
        sym.detail = "func " + sym.name + "(...) -> " +
                     types.format_type(it->second.return_type);
      } else {
        sym.detail = "func " + sym.name;
      }
    } else if (d.kind == awl::DeclKind::Struct) {
      sym.kind = 23;
      sym.detail = "struct " + sym.name;
    } else if (d.kind == awl::DeclKind::Class) {
      sym.kind = 5;
      sym.detail = "class " + sym.name;
    } else if (d.kind == awl::DeclKind::Enum) {
      sym.kind = 10;
      sym.detail = "enum " + sym.name;
    } else if (d.kind == awl::DeclKind::Protocol) {
      sym.kind = 11;
      sym.detail = "protocol " + sym.name;
    } else if (d.kind == awl::DeclKind::TypeAlias) {
      sym.kind = 26;
      sym.detail = "typealias " + sym.name;
    } else {
      continue;
    }
    doc.symbols.push_back(std::move(sym));
  }

  // Encode LSP Diagnostics array
  std::ostringstream djs;
  djs << "[";
  const auto &dlist = diags.diagnostics();
  for (size_t i = 0; i < dlist.size(); ++i) {
    if (i) djs << ",";
    const auto &dg = dlist[i];
    uint32_t sl = 0, sc = 0, el = 0, ec = 1;
    if (dg.span.is_valid()) {
      auto blc = sm.line_column(dg.span.file_id, dg.span.begin);
      auto elc = sm.line_column(dg.span.file_id, dg.span.end);
      sl = blc.line > 0 ? blc.line - 1 : 0;
      sc = blc.column > 0 ? blc.column - 1 : 0;
      el = elc.line > 0 ? elc.line - 1 : sl;
      ec = elc.column > 0 ? elc.column - 1 : sc + 1;
      if (el == sl && ec <= sc) ec = sc + 1;
    }
    int lsp_sev = (dg.severity == awl::DiagSeverity::Error)     ? 1
                  : (dg.severity == awl::DiagSeverity::Warning) ? 2
                                                                : 3;
    djs << "{\"range\":{\"start\":{\"line\":" << sl << ",\"character\":" << sc
        << "},\"end\":{\"line\":" << el << ",\"character\":" << ec
        << "}},\"severity\":" << lsp_sev << ",\"code\":\"" << json_esc(dg.code)
        << "\",\"source\":\"awl-lsp\",\"message\":\"" << json_esc(dg.message) << "\"}";
  }
  djs << "]";
  doc.diagnostics_json = djs.str();
  return doc;
}

std::string word_at_position(const std::string &text, uint32_t target_line,
                             uint32_t target_col) {
  uint32_t line = 0;
  size_t line_start = 0;
  for (size_t i = 0; i < text.size() && line < target_line; ++i) {
    if (text[i] == '\n') {
      ++line;
      line_start = i + 1;
    }
  }
  if (line != target_line) return "";
  size_t line_end = text.find('\n', line_start);
  if (line_end == std::string::npos) line_end = text.size();
  size_t pos = line_start + std::min<size_t>(target_col, line_end - line_start);
  auto is_id = [](char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
  };
  size_t b = pos;
  while (b > line_start && is_id(text[b - 1])) --b;
  size_t e = pos;
  while (e < line_end && is_id(text[e])) ++e;
  return text.substr(b, e - b);
}

std::string id_to_json(const Json *id) {
  if (!id) return "null";
  if (id->kind == Json::Kind::Int) return std::to_string(id->ival);
  if (id->kind == Json::Kind::String) return "\"" + json_esc(id->sval) + "\"";
  return "null";
}

}  // namespace

int main(int argc, char **argv) {
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "--version") {
      std::cout << "awl-lsp 0.1.0-alpha (LSP 3.17 stdio)\n";
      return 0;
    }
    if (a == "-h" || a == "--help") {
      std::cout << "Usage: awl-lsp [--version]\n"
                << "Runs the Awl Language Server Protocol (LSP) server over stdio.\n";
      return 0;
    }
  }

  std::unordered_map<std::string, AnalyzedDoc> docs;
  bool shutdown_requested = false;
  std::string body;

  while (read_lsp_message(body)) {
    Json msg;
    JsonParser jp{body, 0};
    if (!jp.parse_value(msg) || msg.kind != Json::Kind::Object) continue;
    const Json *method_j = msg.get("method");
    const Json *id_j = msg.get("id");
    const Json *params_j = msg.get("params");
    std::string method = (method_j && method_j->kind == Json::Kind::String)
                             ? method_j->sval
                             : "";

    if (method == "initialize") {
      std::string resp =
          "{\"jsonrpc\":\"2.0\",\"id\":" + id_to_json(id_j) +
          ",\"result\":{\"capabilities\":{\"textDocumentSync\":1,"
          "\"documentSymbolProvider\":true,\"hoverProvider\":true,"
          "\"definitionProvider\":true,"
          "\"completionProvider\":{\"triggerCharacters\":[\".\"]}},"
          "\"serverInfo\":{\"name\":\"awl-lsp\",\"version\":\"0.1.0-alpha\"}}}";
      send_lsp_message(resp);
    } else if (method == "initialized") {
      // No response required for notification.
    } else if (method == "textDocument/didOpen" && params_j) {
      const Json *td = params_j->get("textDocument");
      if (td) {
        const Json *uri = td->get("uri");
        const Json *txt = td->get("text");
        if (uri && txt && uri->kind == Json::Kind::String &&
            txt->kind == Json::Kind::String) {
          docs[uri->sval] = analyze_document(uri->sval, txt->sval);
          send_lsp_message(
              "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/publishDiagnostics\","
              "\"params\":{\"uri\":\"" +
              json_esc(uri->sval) + "\",\"diagnostics\":" +
              docs[uri->sval].diagnostics_json + "}}");
        }
      }
    } else if (method == "textDocument/didChange" && params_j) {
      const Json *td = params_j->get("textDocument");
      const Json *changes = params_j->get("contentChanges");
      if (td && changes && changes->kind == Json::Kind::Array &&
          !changes->arr.empty()) {
        const Json *uri = td->get("uri");
        const Json *txt = changes->arr.back().get("text");
        if (uri && txt && uri->kind == Json::Kind::String &&
            txt->kind == Json::Kind::String) {
          docs[uri->sval] = analyze_document(uri->sval, txt->sval);
          send_lsp_message(
              "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/publishDiagnostics\","
              "\"params\":{\"uri\":\"" +
              json_esc(uri->sval) + "\",\"diagnostics\":" +
              docs[uri->sval].diagnostics_json + "}}");
        }
      }
    } else if (method == "textDocument/documentSymbol" && params_j) {
      std::string uri_s;
      if (const Json *td = params_j->get("textDocument")) {
        if (const Json *u = td->get("uri")) uri_s = u->sval;
      }
      std::ostringstream arr;
      arr << "[";
      auto it = docs.find(uri_s);
      if (it != docs.end()) {
        for (size_t i = 0; i < it->second.symbols.size(); ++i) {
          if (i) arr << ",";
          const auto &s = it->second.symbols[i];
          arr << "{\"name\":\"" << json_esc(s.name) << "\",\"detail\":\""
              << json_esc(s.detail) << "\",\"kind\":" << s.kind
              << ",\"range\":{\"start\":{\"line\":" << s.line << ",\"character\":"
              << s.col << "},\"end\":{\"line\":" << s.end_line << ",\"character\":"
              << s.end_col << "}},\"selectionRange\":{\"start\":{\"line\":"
              << s.line << ",\"character\":" << s.col << "},\"end\":{\"line\":"
              << s.line << ",\"character\":" << (s.col + s.name.size()) << "}}}";
        }
      }
      arr << "]";
      send_lsp_message("{\"jsonrpc\":\"2.0\",\"id\":" + id_to_json(id_j) +
                       ",\"result\":" + arr.str() + "}");
    } else if (method == "textDocument/hover" && params_j) {
      std::string uri_s;
      uint32_t line = 0;
      if (const Json *td = params_j->get("textDocument")) {
        if (const Json *u = td->get("uri")) uri_s = u->sval;
      }
      if (const Json *pos = params_j->get("position")) {
        if (const Json *l = pos->get("line")) line = static_cast<uint32_t>(l->ival);
      }
      std::string hover_text;
      auto it = docs.find(uri_s);
      if (it != docs.end()) {
        for (const auto &s : it->second.symbols) {
          if (line >= s.line && line <= s.end_line) {
            hover_text = s.detail;
            break;
          }
        }
      }
      if (hover_text.empty()) {
        send_lsp_message("{\"jsonrpc\":\"2.0\",\"id\":" + id_to_json(id_j) +
                         ",\"result\":null}");
      } else {
        send_lsp_message(
            "{\"jsonrpc\":\"2.0\",\"id\":" + id_to_json(id_j) +
            ",\"result\":{\"contents\":{\"kind\":\"markdown\",\"value\":\"```awl\\n" +
            json_esc(hover_text) + "\\n```\"}}}");
      }
    } else if (method == "textDocument/definition" && params_j) {
      std::string uri_s;
      uint32_t line = 0, ch = 0;
      if (const Json *td = params_j->get("textDocument")) {
        if (const Json *u = td->get("uri")) uri_s = u->sval;
      }
      if (const Json *pos = params_j->get("position")) {
        if (const Json *l = pos->get("line")) line = static_cast<uint32_t>(l->ival);
        if (const Json *c = pos->get("character")) ch = static_cast<uint32_t>(c->ival);
      }
      auto it = docs.find(uri_s);
      const DocSymbolInfo *found = nullptr;
      if (it != docs.end()) {
        std::string w = word_at_position(it->second.text, line, ch);
        if (!w.empty()) {
          for (const auto &s : it->second.symbols) {
            if (s.name == w) {
              found = &s;
              break;
            }
          }
        }
      }
      if (!found) {
        send_lsp_message("{\"jsonrpc\":\"2.0\",\"id\":" + id_to_json(id_j) +
                         ",\"result\":null}");
      } else {
        std::ostringstream loc;
        loc << "{\"uri\":\"" << json_esc(uri_s)
            << "\",\"range\":{\"start\":{\"line\":" << found->line
            << ",\"character\":" << found->col
            << "},\"end\":{\"line\":" << found->line
            << ",\"character\":" << (found->col + found->name.size()) << "}}}";
        send_lsp_message("{\"jsonrpc\":\"2.0\",\"id\":" + id_to_json(id_j) +
                         ",\"result\":" + loc.str() + "}");
      }
    } else if (method == "textDocument/completion" && params_j) {
      std::string uri_s;
      uint32_t line = 0, ch = 0;
      if (const Json *td = params_j->get("textDocument")) {
        if (const Json *u = td->get("uri")) uri_s = u->sval;
      }
      if (const Json *pos = params_j->get("position")) {
        if (const Json *l = pos->get("line")) line = static_cast<uint32_t>(l->ival);
        if (const Json *c = pos->get("character")) ch = static_cast<uint32_t>(c->ival);
      }
      std::string prefix;
      auto it = docs.find(uri_s);
      if (it != docs.end()) {
        prefix = word_at_position(it->second.text, line, ch);
      }
      std::ostringstream items;
      items << "[";
      bool first = true;
      auto emit_item = [&](const std::string &label, int kind, const std::string &detail) {
        if (!prefix.empty() && label.rfind(prefix, 0) != 0) return;
        if (!first) items << ",";
        first = false;
        items << "{\"label\":\"" << json_esc(label) << "\",\"kind\":" << kind
              << ",\"detail\":\"" << json_esc(detail) << "\"}";
      };
      if (it != docs.end()) {
        for (const auto &s : it->second.symbols) {
          int ck = (s.kind == 12) ? 3 : (s.kind == 5) ? 7 : (s.kind == 23) ? 22 : 13;
          emit_item(s.name, ck, s.detail);
        }
      }
      static const char *const kBuiltins[] = {
          "Int64", "UInt64", "Int32", "Float64", "Bool", "String", "Void",
          "TaskGroup", "taskRun", "func", "struct", "class", "enum", "protocol",
          "extension", "guard", "verified", "requires", "ensures", "async",
          "await", "weak", "override", "final", "private", "public"};
      for (const char *kw : kBuiltins) {
        emit_item(kw, 14, "Awl builtin/keyword");
      }
      items << "]";
      send_lsp_message("{\"jsonrpc\":\"2.0\",\"id\":" + id_to_json(id_j) +
                       ",\"result\":{\"isIncomplete\":false,\"items\":" + items.str() + "}}");
    } else if (method == "shutdown") {
      shutdown_requested = true;
      send_lsp_message("{\"jsonrpc\":\"2.0\",\"id\":" + id_to_json(id_j) +
                       ",\"result\":null}");
    } else if (method == "exit") {
      return shutdown_requested ? 0 : 1;
    } else if (id_j) {
      send_lsp_message("{\"jsonrpc\":\"2.0\",\"id\":" + id_to_json(id_j) +
                       ",\"error\":{\"code\":-32601,\"message\":\"Method not found\"}}");
    }
  }
  return shutdown_requested ? 0 : 0;
}
