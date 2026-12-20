#include "DiagnosticEngine.h"
#include "SourceManager.h"
#include "test_harness.h"

using namespace awl;

AWL_TEST(source_manager_line_column_and_bom) {
  SourceManager sm;
  LoadError err;
  std::string content = "\xEF\xBB\xBFlet a = 1\nlet b = 2\r\nlet c = 3";
  auto id = sm.add_buffer("sample.awl", content, &err);
  AWL_CHECK(id.has_value());
  AWL_CHECK_EQ(sm.line_text(*id, 1), "let a = 1");
  AWL_CHECK_EQ(sm.line_text(*id, 2), "let b = 2");
  AWL_CHECK_EQ(sm.line_text(*id, 3), "let c = 3");

  LineColumn lc1 = sm.line_column(*id, 4);
  AWL_CHECK_EQ(lc1.line, 1u);
  AWL_CHECK_EQ(lc1.column, 5u);

  LineColumn lc2 = sm.line_column(*id, 10);
  AWL_CHECK_EQ(lc2.line, 2u);
  AWL_CHECK_EQ(lc2.column, 1u);

  LineColumn lc3 = sm.line_column(*id, 21);
  AWL_CHECK_EQ(lc3.line, 3u);
  AWL_CHECK_EQ(lc3.column, 1u);
}

AWL_TEST(source_manager_rejects_nul_and_invalid_utf8) {
  SourceManager sm;
  LoadError err;

  std::string with_nul("let a = 1", 9);
  with_nul.push_back('\0');
  with_nul += "let b = 2";
  AWL_CHECK(!sm.add_buffer("nul.awl", with_nul, &err).has_value());
  AWL_CHECK(err.message.find("NUL") != std::string::npos);

  std::string bad_utf8 = "let x = \xFF\xFE";
  AWL_CHECK(!sm.add_buffer("bad.awl", bad_utf8, &err).has_value());
  AWL_CHECK(err.message.find("UTF-8") != std::string::npos);

  // Overlong 2-byte encoding of ASCII '/' (0xC0 0xAF) must fail.
  std::string overlong = "a\xC0\xAF";
  AWL_CHECK(!sm.add_buffer("overlong.awl", overlong, &err).has_value());
}

AWL_TEST(string_interner_roundtrip_and_identity) {
  StringInterner interner;
  SymbolId a1 = interner.intern("WindowController");
  SymbolId b1 = interner.intern("NSWindow");
  SymbolId a2 = interner.intern("WindowController");
  AWL_CHECK_EQ(a1, a2);
  AWL_CHECK(a1 != b1);
  AWL_CHECK_EQ(interner.str(a1), "WindowController");
  AWL_CHECK_EQ(interner.str(b1), "NSWindow");
}

AWL_TEST(diagnostic_engine_formats_carets_and_enforces_limit) {
  SourceManager sm;
  auto id = sm.add_buffer("main.awl", "func main() {\n  let x = @bad\n}\n");
  AWL_CHECK(id.has_value());

  DiagnosticEngine diags(/*max_errors=*/2);
  diags.error("E0001", SourceSpan{*id, 24, 28}, "unexpected token");
  diags.error("E0002", SourceSpan{*id, 24, 25}, "second error");
  diags.error("E0003", SourceSpan{*id, 24, 25}, "suppressed error");

  AWL_CHECK(diags.has_errors());
  AWL_CHECK_EQ(diags.error_count(), 2u);
  AWL_CHECK(diags.limit_reached());
  std::string rendered = diags.format_all(sm);
  AWL_CHECK(rendered.find("main.awl:2:11: error[E0001]: unexpected token") != std::string::npos);
  AWL_CHECK(rendered.find("^~~~") != std::string::npos);
  AWL_CHECK(rendered.find("suppressed 1 additional error") != std::string::npos);
}

int main() { return awl::test::run_all_tests(); }
