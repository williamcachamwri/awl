#pragma once

#include <string>
#include <vector>

#include "DiagnosticEngine.h"
#include "SourceManager.h"
#include "Token.h"

namespace awl {

constexpr uint32_t kMaxCommentDepth = 256;
constexpr uint32_t kMaxLiteralLength = 65536;

struct LexResult {
  std::vector<Token> tokens;
  // Decoded string literal contents indexed by Token::symbol (reusing SymbolId
  // slot for string literals via separate table or direct interning).
  std::vector<std::string> string_literals;
};

class Lexer {
 public:
  Lexer(const SourceManager &sm, FileId file_id, StringInterner &interner,
        DiagnosticEngine &diags);

  LexResult lex_all();

 private:
  char peek(size_t ahead = 0) const;
  bool at_end() const { return pos_ >= bytes_.size(); }
  char advance();
  bool match(char expected);

  void skip_whitespace_and_comments(bool &saw_newline);
  void skip_block_comment(uint32_t start_offset);
  Token lex_identifier_or_keyword(uint32_t start, uint8_t flags);
  Token lex_number(uint32_t start, uint8_t flags);
  Token lex_string(uint32_t start, uint8_t flags,
                   std::vector<std::string> &string_literals);

  const SourceManager &sm_;
  FileId file_id_;
  std::string_view bytes_;
  StringInterner &interner_;
  DiagnosticEngine &diags_;
  size_t pos_ = 0;
  std::vector<int> interp_paren_depth_;
};

}  // namespace awl
