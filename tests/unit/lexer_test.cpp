#include "Lexer.h"
#include "test_harness.h"

using namespace awl;

static LexResult lex_string_src(const std::string &src, SourceManager &sm,
                                StringInterner &interner,
                                DiagnosticEngine &diags) {
  auto id = sm.add_buffer("test.awl", src);
  Lexer lexer(sm, *id, interner, diags);
  return lexer.lex_all();
}

AWL_TEST(lexer_keywords_operators_and_literals) {
  SourceManager sm;
  StringInterner interner;
  DiagnosticEngine diags;

  auto res = lex_string_src(
      "verified func divide(a: UInt32, b: UInt32) -> UInt32\n"
      "  requires b != 0\n"
      "{\n"
      "  let hex = 0xFF_01\n"
      "  let flt = 3.14e-2\n"
      "  let wrap = a &+ b\n"
      "  let msg = \"hi\\n\\u{2603}\"\n"
      "  return a / b\n"
      "}\n",
      sm, interner, diags);

  AWL_CHECK(!diags.has_errors());
  AWL_CHECK_EQ(static_cast<int>(res.tokens[0].kind), static_cast<int>(TokenKind::KwVerified));
  AWL_CHECK_EQ(static_cast<int>(res.tokens[1].kind), static_cast<int>(TokenKind::KwFunc));
  AWL_CHECK_EQ(static_cast<int>(res.tokens[2].kind), static_cast<int>(TokenKind::Identifier));
  AWL_CHECK_EQ(interner.str(res.tokens[2].symbol), "divide");

  bool saw_amp_plus = false;
  bool saw_float = false;
  bool saw_string = false;
  bool saw_newline_requires = false;
  for (const auto &tok : res.tokens) {
    if (tok.kind == TokenKind::AmpPlus) saw_amp_plus = true;
    if (tok.kind == TokenKind::FloatLiteral) saw_float = true;
    if (tok.kind == TokenKind::KwRequires && tok.has_leading_newline()) {
      saw_newline_requires = true;
    }
    if (tok.kind == TokenKind::StringLiteral) {
      saw_string = true;
      AWL_CHECK_EQ(res.string_literals[tok.symbol], "hi\n\xE2\x98\x83");
    }
  }
  AWL_CHECK(saw_amp_plus);
  AWL_CHECK(saw_float);
  AWL_CHECK(saw_string);
  AWL_CHECK(saw_newline_requires);
}

AWL_TEST(lexer_nested_block_comments_and_depth_limit) {
  SourceManager sm;
  StringInterner interner;
  DiagnosticEngine diags;
  auto ok = lex_string_src("/* outer /* inner */ still outer */ let x = 1", sm,
                           interner, diags);
  AWL_CHECK(!diags.has_errors());
  AWL_CHECK_EQ(static_cast<int>(ok.tokens[0].kind), static_cast<int>(TokenKind::KwLet));

  // Exceed 256 nesting limit
  DiagnosticEngine diags2;
  std::string deep;
  for (int i = 0; i < 260; ++i) deep += "/*";
  for (int i = 0; i < 260; ++i) deep += "*/";
  lex_string_src(deep, sm, interner, diags2);
  AWL_CHECK(diags2.has_errors());
}

AWL_TEST(lexer_rejects_malformed_literals_and_escapes) {
  SourceManager sm;
  StringInterner interner;

  {
    DiagnosticEngine d;
    lex_string_src("let x = 0x_", sm, interner, d);
    AWL_CHECK(d.has_errors());
  }
  {
    DiagnosticEngine d;
    lex_string_src("let x = 123_", sm, interner, d);
    AWL_CHECK(d.has_errors());
  }
  {
    DiagnosticEngine d;
    lex_string_src("let s = \"unterminated\n", sm, interner, d);
    AWL_CHECK(d.has_errors());
  }
  {
    DiagnosticEngine d;
    // Surrogate scalar U+D800 is invalid
    lex_string_src("let s = \"\\u{D800}\"", sm, interner, d);
    AWL_CHECK(d.has_errors());
  }
  {
    DiagnosticEngine d;
    lex_string_src("/* unterminated", sm, interner, d);
    AWL_CHECK(d.has_errors());
  }
}

int main() { return awl::test::run_all_tests(); }
