#include "Lexer.h"

#include <unordered_map>

namespace awl {

std::string_view token_kind_name(TokenKind kind) {
  switch (kind) {
    case TokenKind::Eof: return "eof";
    case TokenKind::Invalid: return "invalid";
    case TokenKind::Identifier: return "identifier";
    case TokenKind::IntLiteral: return "int_literal";
    case TokenKind::FloatLiteral: return "float_literal";
    case TokenKind::StringLiteral: return "string_literal";
    case TokenKind::StringInterpPart: return "string_interp_part";
    case TokenKind::KwFunc: return "func";
    case TokenKind::KwLet: return "let";
    case TokenKind::KwVar: return "var";
    case TokenKind::KwStruct: return "struct";
    case TokenKind::KwClass: return "class";
    case TokenKind::KwEnum: return "enum";
    case TokenKind::KwProtocol: return "protocol";
    case TokenKind::KwExtension: return "extension";
    case TokenKind::KwTypealias: return "typealias";
    case TokenKind::KwImport: return "import";
    case TokenKind::KwModule: return "module";
    case TokenKind::KwInit: return "init";
    case TokenKind::KwDeinit: return "deinit";
    case TokenKind::KwCase: return "case";
    case TokenKind::KwDefault: return "default";
    case TokenKind::KwIf: return "if";
    case TokenKind::KwElse: return "else";
    case TokenKind::KwGuard: return "guard";
    case TokenKind::KwWhile: return "while";
    case TokenKind::KwRepeat: return "repeat";
    case TokenKind::KwFor: return "for";
    case TokenKind::KwIn: return "in";
    case TokenKind::KwSwitch: return "switch";
    case TokenKind::KwReturn: return "return";
    case TokenKind::KwBreak: return "break";
    case TokenKind::KwContinue: return "continue";
    case TokenKind::KwDefer: return "defer";
    case TokenKind::KwTrue: return "true";
    case TokenKind::KwFalse: return "false";
    case TokenKind::KwNil: return "nil";
    case TokenKind::KwSelf: return "self";
    case TokenKind::KwSelfType: return "Self";
    case TokenKind::KwSuper: return "super";
    case TokenKind::KwAs: return "as";
    case TokenKind::KwIs: return "is";
    case TokenKind::KwPublic: return "public";
    case TokenKind::KwInternal: return "internal";
    case TokenKind::KwPrivate: return "private";
    case TokenKind::KwFinal: return "final";
    case TokenKind::KwOverride: return "override";
    case TokenKind::KwStatic: return "static";
    case TokenKind::KwDynamic: return "dynamic";
    case TokenKind::KwBorrow: return "borrow";
    case TokenKind::KwInout: return "inout";
    case TokenKind::KwMove: return "move";
    case TokenKind::KwNoncopyable: return "noncopyable";
    case TokenKind::KwWeak: return "weak";
    case TokenKind::KwUnsafe: return "unsafe";
    case TokenKind::KwExtern: return "extern";
    case TokenKind::KwThrows: return "throws";
    case TokenKind::KwThrow: return "throw";
    case TokenKind::KwTry: return "try";
    case TokenKind::KwCatch: return "catch";
    case TokenKind::KwDo: return "do";
    case TokenKind::KwAsync: return "async";
    case TokenKind::KwAwait: return "await";
    case TokenKind::KwActor: return "actor";
    case TokenKind::KwVerified: return "verified";
    case TokenKind::KwRequires: return "requires";
    case TokenKind::KwEnsures: return "ensures";
    case TokenKind::KwInvariant: return "invariant";
    case TokenKind::KwDecreases: return "decreases";
    case TokenKind::KwAssert: return "assert";
    case TokenKind::KwAssume: return "assume";
    case TokenKind::LParen: return "(";
    case TokenKind::RParen: return ")";
    case TokenKind::LBrace: return "{";
    case TokenKind::RBrace: return "}";
    case TokenKind::LBracket: return "[";
    case TokenKind::RBracket: return "]";
    case TokenKind::Comma: return ",";
    case TokenKind::Colon: return ":";
    case TokenKind::Semicolon: return ";";
    case TokenKind::Dot: return ".";
    case TokenKind::DotDotLess: return "..<";
    case TokenKind::DotDotDot: return "...";
    case TokenKind::Arrow: return "->";
    case TokenKind::At: return "@";
    case TokenKind::Question: return "?";
    case TokenKind::QuestionQuestion: return "??";
    case TokenKind::Bang: return "!";
    case TokenKind::Plus: return "+";
    case TokenKind::Minus: return "-";
    case TokenKind::Star: return "*";
    case TokenKind::Slash: return "/";
    case TokenKind::Percent: return "%";
    case TokenKind::AmpPlus: return "&+";
    case TokenKind::AmpMinus: return "&-";
    case TokenKind::AmpStar: return "&*";
    case TokenKind::Equal: return "=";
    case TokenKind::EqualEqual: return "==";
    case TokenKind::BangEqual: return "!=";
    case TokenKind::Less: return "<";
    case TokenKind::LessEqual: return "<=";
    case TokenKind::Greater: return ">";
    case TokenKind::GreaterEqual: return ">=";
    case TokenKind::AmpAmp: return "&&";
    case TokenKind::PipePipe: return "||";
    case TokenKind::Amp: return "&";
    case TokenKind::Pipe: return "|";
    case TokenKind::Caret: return "^";
    case TokenKind::Tilde: return "~";
    case TokenKind::LessLess: return "<<";
    case TokenKind::GreaterGreater: return ">>";
    case TokenKind::PlusEqual: return "+=";
    case TokenKind::MinusEqual: return "-=";
    case TokenKind::StarEqual: return "*=";
    case TokenKind::SlashEqual: return "/=";
    case TokenKind::PercentEqual: return "%=";
    case TokenKind::AmpEqual: return "&=";
    case TokenKind::PipeEqual: return "|=";
    case TokenKind::CaretEqual: return "^=";
    case TokenKind::LessLessEqual: return "<<=";
    case TokenKind::GreaterGreaterEqual: return ">>=";
  }
  return "unknown";
}

static bool is_ident_start(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static bool is_ident_cont(char c) {
  return is_ident_start(c) || (c >= '0' && c <= '9');
}

static bool is_dec_digit(char c) { return c >= '0' && c <= '9'; }

static bool is_hex_digit(char c) {
  return is_dec_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static bool is_oct_digit(char c) { return c >= '0' && c <= '7'; }

static bool is_bin_digit(char c) { return c == '0' || c == '1'; }

static TokenKind lookup_keyword(std::string_view text) {
  static const std::unordered_map<std::string_view, TokenKind> kKeywords = {
      {"func", TokenKind::KwFunc},
      {"let", TokenKind::KwLet},
      {"var", TokenKind::KwVar},
      {"struct", TokenKind::KwStruct},
      {"class", TokenKind::KwClass},
      {"enum", TokenKind::KwEnum},
      {"protocol", TokenKind::KwProtocol},
      {"extension", TokenKind::KwExtension},
      {"typealias", TokenKind::KwTypealias},
      {"import", TokenKind::KwImport},
      {"module", TokenKind::KwModule},
      {"init", TokenKind::KwInit},
      {"deinit", TokenKind::KwDeinit},
      {"case", TokenKind::KwCase},
      {"default", TokenKind::KwDefault},
      {"if", TokenKind::KwIf},
      {"else", TokenKind::KwElse},
      {"guard", TokenKind::KwGuard},
      {"while", TokenKind::KwWhile},
      {"repeat", TokenKind::KwRepeat},
      {"for", TokenKind::KwFor},
      {"in", TokenKind::KwIn},
      {"switch", TokenKind::KwSwitch},
      {"return", TokenKind::KwReturn},
      {"break", TokenKind::KwBreak},
      {"continue", TokenKind::KwContinue},
      {"defer", TokenKind::KwDefer},
      {"true", TokenKind::KwTrue},
      {"false", TokenKind::KwFalse},
      {"nil", TokenKind::KwNil},
      {"self", TokenKind::KwSelf},
      {"Self", TokenKind::KwSelfType},
      {"super", TokenKind::KwSuper},
      {"as", TokenKind::KwAs},
      {"is", TokenKind::KwIs},
      {"public", TokenKind::KwPublic},
      {"internal", TokenKind::KwInternal},
      {"private", TokenKind::KwPrivate},
      {"final", TokenKind::KwFinal},
      {"override", TokenKind::KwOverride},
      {"static", TokenKind::KwStatic},
      {"dynamic", TokenKind::KwDynamic},
      {"borrow", TokenKind::KwBorrow},
      {"inout", TokenKind::KwInout},
      {"move", TokenKind::KwMove},
      {"noncopyable", TokenKind::KwNoncopyable},
      {"weak", TokenKind::KwWeak},
      {"unsafe", TokenKind::KwUnsafe},
      {"extern", TokenKind::KwExtern},
      {"throws", TokenKind::KwThrows},
      {"throw", TokenKind::KwThrow},
      {"try", TokenKind::KwTry},
      {"catch", TokenKind::KwCatch},
      {"do", TokenKind::KwDo},
      {"async", TokenKind::KwAsync},
      {"await", TokenKind::KwAwait},
      {"actor", TokenKind::KwActor},
      {"verified", TokenKind::KwVerified},
      {"requires", TokenKind::KwRequires},
      {"ensures", TokenKind::KwEnsures},
      {"invariant", TokenKind::KwInvariant},
      {"decreases", TokenKind::KwDecreases},
      {"assert", TokenKind::KwAssert},
      {"assume", TokenKind::KwAssume},
  };
  auto it = kKeywords.find(text);
  return it != kKeywords.end() ? it->second : TokenKind::Identifier;
}

static void append_utf8(std::string &out, uint32_t cp) {
  if (cp <= 0x7Fu) {
    out.push_back(static_cast<char>(cp));
  } else if (cp <= 0x7FFu) {
    out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
    out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
  } else if (cp <= 0xFFFFu) {
    out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
    out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
    out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
  } else {
    out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
    out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
    out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
    out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
  }
}

Lexer::Lexer(const SourceManager &sm, FileId file_id, StringInterner &interner,
             DiagnosticEngine &diags)
    : sm_(sm), file_id_(file_id), interner_(interner), diags_(diags) {
  if (const SourceFile *f = sm_.get_file(file_id)) {
    bytes_ = f->content;
  }
}

char Lexer::peek(size_t ahead) const {
  if (pos_ + ahead >= bytes_.size()) return '\0';
  return bytes_[pos_ + ahead];
}

char Lexer::advance() {
  if (pos_ >= bytes_.size()) return '\0';
  return bytes_[pos_++];
}

bool Lexer::match(char expected) {
  if (at_end() || bytes_[pos_] != expected) return false;
  ++pos_;
  return true;
}

void Lexer::skip_block_comment(uint32_t start_offset) {
  uint32_t depth = 1;
  while (!at_end() && depth > 0) {
    if (peek() == '/' && peek(1) == '*') {
      pos_ += 2;
      ++depth;
      if (depth > kMaxCommentDepth) {
        diags_.error("L0002", SourceSpan{file_id_, start_offset, static_cast<uint32_t>(pos_)},
                     "block comment nesting exceeds maximum depth of 256");
        pos_ = bytes_.size();
        return;
      }
    } else if (peek() == '*' && peek(1) == '/') {
      pos_ += 2;
      --depth;
    } else {
      ++pos_;
    }
  }
  if (depth > 0) {
    diags_.error("L0001", SourceSpan{file_id_, start_offset, static_cast<uint32_t>(pos_)},
                 "unterminated block comment");
  }
}

void Lexer::skip_whitespace_and_comments(bool &saw_newline) {
  while (!at_end()) {
    char c = peek();
    if (c == ' ' || c == '\t') {
      ++pos_;
    } else if (c == '\n') {
      saw_newline = true;
      ++pos_;
    } else if (c == '\r') {
      saw_newline = true;
      ++pos_;
      if (peek() == '\n') ++pos_;
    } else if (c == '/' && peek(1) == '/') {
      pos_ += 2;
      while (!at_end() && peek() != '\n' && peek() != '\r') {
        ++pos_;
      }
    } else if (c == '/' && peek(1) == '*') {
      uint32_t start = static_cast<uint32_t>(pos_);
      pos_ += 2;
      size_t before = pos_;
      skip_block_comment(start);
      for (size_t i = before; i < pos_; ++i) {
        if (bytes_[i] == '\n' || bytes_[i] == '\r') {
          saw_newline = true;
          break;
        }
      }
    } else {
      break;
    }
  }
}

Token Lexer::lex_identifier_or_keyword(uint32_t start, uint8_t flags) {
  while (!at_end() && is_ident_cont(peek())) ++pos_;
  uint32_t len = static_cast<uint32_t>(pos_ - start);
  if (len > kMaxLiteralLength) {
    diags_.error("L0003", SourceSpan{file_id_, start, static_cast<uint32_t>(pos_)},
                 "identifier exceeds maximum length of 65536 bytes");
    return Token{TokenKind::Invalid, flags, 0, start, len, kInvalidSymbolId};
  }
  std::string_view text = bytes_.substr(start, len);
  TokenKind kind = lookup_keyword(text);
  SymbolId sym = (kind == TokenKind::Identifier) ? interner_.intern(text)
                                                 : kInvalidSymbolId;
  return Token{kind, flags, 0, start, len, sym};
}

Token Lexer::lex_number(uint32_t start, uint8_t flags) {
  auto scan_digits = [&](auto pred, bool &had_digit, bool &trailing_us) {
    had_digit = false;
    trailing_us = false;
    while (!at_end()) {
      char c = peek();
      if (pred(c)) {
        had_digit = true;
        trailing_us = false;
        ++pos_;
      } else if (c == '_') {
        trailing_us = true;
        ++pos_;
      } else {
        break;
      }
    }
  };

  if (bytes_[start] == '0' && (peek() == 'x' || peek() == 'X' ||
                               peek() == 'b' || peek() == 'B' ||
                               peek() == 'o' || peek() == 'O')) {
    char prefix = advance();
    bool had_digit = false;
    bool trailing_us = false;
    if (prefix == 'x' || prefix == 'X') {
      scan_digits(is_hex_digit, had_digit, trailing_us);
    } else if (prefix == 'b' || prefix == 'B') {
      scan_digits(is_bin_digit, had_digit, trailing_us);
    } else {
      scan_digits(is_oct_digit, had_digit, trailing_us);
    }
    uint32_t len = static_cast<uint32_t>(pos_ - start);
    if (!had_digit || trailing_us) {
      diags_.error("L0004", SourceSpan{file_id_, start, static_cast<uint32_t>(pos_)},
                   "malformed prefixed integer literal");
      return Token{TokenKind::Invalid, flags, 0, start, len, kInvalidSymbolId};
    }
    return Token{TokenKind::IntLiteral, flags, 0, start, len, kInvalidSymbolId};
  }

  // Decimal integer or float
  bool had_digit = true;
  bool trailing_us = false;
  scan_digits(is_dec_digit, had_digit, trailing_us);
  bool is_float = false;

  if (peek() == '.' && is_dec_digit(peek(1))) {
    if (trailing_us) {
      diags_.error("L0004", SourceSpan{file_id_, start, static_cast<uint32_t>(pos_)},
                   "trailing underscore before decimal point");
      return Token{TokenKind::Invalid, flags, 0, start,
                   static_cast<uint32_t>(pos_ - start), kInvalidSymbolId};
    }
    is_float = true;
    ++pos_;  // consume '.'
    bool frac_digit = false;
    scan_digits(is_dec_digit, frac_digit, trailing_us);
  }

  if (peek() == 'e' || peek() == 'E') {
    if (trailing_us) {
      diags_.error("L0004", SourceSpan{file_id_, start, static_cast<uint32_t>(pos_)},
                   "trailing underscore before exponent");
      return Token{TokenKind::Invalid, flags, 0, start,
                   static_cast<uint32_t>(pos_ - start), kInvalidSymbolId};
    }
    is_float = true;
    ++pos_;
    if (peek() == '+' || peek() == '-') ++pos_;
    bool exp_digit = false;
    scan_digits(is_dec_digit, exp_digit, trailing_us);
    if (!exp_digit) {
      diags_.error("L0005", SourceSpan{file_id_, start, static_cast<uint32_t>(pos_)},
                   "missing exponent digits in floating-point literal");
      return Token{TokenKind::Invalid, flags, 0, start,
                   static_cast<uint32_t>(pos_ - start), kInvalidSymbolId};
    }
  }

  uint32_t len = static_cast<uint32_t>(pos_ - start);
  if (trailing_us) {
    diags_.error("L0004", SourceSpan{file_id_, start, static_cast<uint32_t>(pos_)},
                 "numeric literal must not end with underscore");
    return Token{TokenKind::Invalid, flags, 0, start, len, kInvalidSymbolId};
  }
  if (len > kMaxLiteralLength) {
    diags_.error("L0003", SourceSpan{file_id_, start, static_cast<uint32_t>(pos_)},
                 "numeric literal exceeds maximum length");
    return Token{TokenKind::Invalid, flags, 0, start, len, kInvalidSymbolId};
  }
  return Token{is_float ? TokenKind::FloatLiteral : TokenKind::IntLiteral,
               flags, 0, start, len, kInvalidSymbolId};
}

Token Lexer::lex_string(uint32_t start, uint8_t flags,
                        std::vector<std::string> &string_literals) {
  std::string decoded;
  bool ok = true;
  while (!at_end()) {
    char c = advance();
    if (c == '"') {
      uint32_t len = static_cast<uint32_t>(pos_ - start);
      if (len > kMaxLiteralLength) {
        diags_.error("L0003", SourceSpan{file_id_, start, static_cast<uint32_t>(pos_)},
                     "string literal exceeds maximum length");
        return Token{TokenKind::Invalid, flags, 0, start, len, kInvalidSymbolId};
      }
      if (!ok) {
        return Token{TokenKind::Invalid, flags, 0, start, len, kInvalidSymbolId};
      }
      uint32_t idx = static_cast<uint32_t>(string_literals.size());
      string_literals.push_back(std::move(decoded));
      return Token{TokenKind::StringLiteral, flags, 0, start, len, idx};
    }
    if (c == '\n' || c == '\r') {
      diags_.error("L0006", SourceSpan{file_id_, start, static_cast<uint32_t>(pos_)},
                   "unterminated string literal");
      return Token{TokenKind::Invalid, flags, 0, start,
                   static_cast<uint32_t>(pos_ - start), kInvalidSymbolId};
    }
    if (c == '\\') {
      if (at_end()) {
        diags_.error("L0006", SourceSpan{file_id_, start, static_cast<uint32_t>(pos_)},
                     "unterminated escape sequence in string literal");
        return Token{TokenKind::Invalid, flags, 0, start,
                     static_cast<uint32_t>(pos_ - start), kInvalidSymbolId};
      }
      char esc = advance();
      switch (esc) {
        case 'n': decoded.push_back('\n'); break;
        case 'r': decoded.push_back('\r'); break;
        case 't': decoded.push_back('\t'); break;
        case '\\': decoded.push_back('\\'); break;
        case '"': decoded.push_back('"'); break;
        case '0': decoded.push_back('\0'); break;
        case '(': {
          if (interp_paren_depth_.size() >= 32) {
            diags_.error("L0007", SourceSpan{file_id_, start, static_cast<uint32_t>(pos_)},
                         "string interpolation nesting exceeds limit of 32");
            ok = false;
            break;
          }
          interp_paren_depth_.push_back(0);
          uint32_t idx = static_cast<uint32_t>(string_literals.size());
          string_literals.push_back(std::move(decoded));
          return Token{TokenKind::StringInterpPart, flags, 0, start,
                       static_cast<uint32_t>(pos_ - start), idx};
        }
        case 'u': {
          if (!match('{')) {
            diags_.error("L0007", SourceSpan{file_id_, static_cast<uint32_t>(pos_ - 2), static_cast<uint32_t>(pos_)},
                         "expected '{' after '\\u' in Unicode escape");
            ok = false;
            break;
          }
          uint32_t cp = 0;
          uint32_t digits = 0;
          bool overflow = false;
          while (!at_end() && peek() != '}') {
            char h = advance();
            if (!is_hex_digit(h)) {
              ok = false;
              break;
            }
            uint32_t v = (h >= '0' && h <= '9') ? static_cast<uint32_t>(h - '0')
                       : (h >= 'a' && h <= 'f') ? static_cast<uint32_t>(10 + h - 'a')
                                                : static_cast<uint32_t>(10 + h - 'A');
            ++digits;
            if (digits > 8 || (cp > 0x10FFFFu)) {
              overflow = true;
            } else {
              cp = (cp << 4) | v;
            }
          }
          if (!match('}') || digits == 0 || overflow || cp > 0x10FFFFu ||
              (cp >= 0xD800u && cp <= 0xDFFFu)) {
            diags_.error("L0007", SourceSpan{file_id_, start, static_cast<uint32_t>(pos_)},
                         "invalid Unicode scalar escape");
            ok = false;
          } else {
            append_utf8(decoded, cp);
          }
          break;
        }
        default:
          diags_.error("L0007",
                       SourceSpan{file_id_, static_cast<uint32_t>(pos_ - 2), static_cast<uint32_t>(pos_)},
                       std::string("invalid escape sequence '\\") + esc + "'");
          ok = false;
          break;
      }
    } else {
      decoded.push_back(c);
    }
  }
  diags_.error("L0006", SourceSpan{file_id_, start, static_cast<uint32_t>(pos_)},
               "unterminated string literal");
  return Token{TokenKind::Invalid, flags, 0, start,
               static_cast<uint32_t>(pos_ - start), kInvalidSymbolId};
}

LexResult Lexer::lex_all() {
  LexResult res;
  res.tokens.reserve(bytes_.size() / 4 + 8);

  while (true) {
    bool saw_newline = false;
    skip_whitespace_and_comments(saw_newline);
    const uint8_t flags = saw_newline ? kTokLeadingNewline : 0;
    const uint32_t start = static_cast<uint32_t>(pos_);

    if (at_end()) {
      res.tokens.push_back(Token{TokenKind::Eof, flags, 0, start, 0, kInvalidSymbolId});
      break;
    }

    char c = advance();
    if (is_ident_start(c)) {
      res.tokens.push_back(lex_identifier_or_keyword(start, flags));
      continue;
    }
    if (is_dec_digit(c)) {
      res.tokens.push_back(lex_number(start, flags));
      continue;
    }
    if (c == '"') {
      res.tokens.push_back(lex_string(start, flags, res.string_literals));
      continue;
    }

    auto emit = [&](TokenKind kind) {
      res.tokens.push_back(Token{kind, flags, 0, start,
                                 static_cast<uint32_t>(pos_ - start),
                                 kInvalidSymbolId});
    };

    switch (c) {
      case '(':
        if (!interp_paren_depth_.empty()) ++interp_paren_depth_.back();
        emit(TokenKind::LParen);
        break;
      case ')':
        if (!interp_paren_depth_.empty()) {
          if (interp_paren_depth_.back() == 0) {
            interp_paren_depth_.pop_back();
            res.tokens.push_back(lex_string(start, flags, res.string_literals));
            break;
          }
          --interp_paren_depth_.back();
        }
        emit(TokenKind::RParen);
        break;
      case '{': emit(TokenKind::LBrace); break;
      case '}': emit(TokenKind::RBrace); break;
      case '[': emit(TokenKind::LBracket); break;
      case ']': emit(TokenKind::RBracket); break;
      case ',': emit(TokenKind::Comma); break;
      case ':': emit(TokenKind::Colon); break;
      case ';': emit(TokenKind::Semicolon); break;
      case '@': emit(TokenKind::At); break;
      case '~': emit(TokenKind::Tilde); break;
      case '.':
        if (peek() == '.' && peek(1) == '<') {
          pos_ += 2;
          emit(TokenKind::DotDotLess);
        } else if (peek() == '.' && peek(1) == '.') {
          pos_ += 2;
          emit(TokenKind::DotDotDot);
        } else {
          emit(TokenKind::Dot);
        }
        break;
      case '?':
        emit(match('?') ? TokenKind::QuestionQuestion : TokenKind::Question);
        break;
      case '!':
        emit(match('=') ? TokenKind::BangEqual : TokenKind::Bang);
        break;
      case '=':
        emit(match('=') ? TokenKind::EqualEqual : TokenKind::Equal);
        break;
      case '+':
        emit(match('=') ? TokenKind::PlusEqual : TokenKind::Plus);
        break;
      case '-':
        if (match('>')) {
          emit(TokenKind::Arrow);
        } else if (match('=')) {
          emit(TokenKind::MinusEqual);
        } else {
          emit(TokenKind::Minus);
        }
        break;
      case '*':
        emit(match('=') ? TokenKind::StarEqual : TokenKind::Star);
        break;
      case '/':
        emit(match('=') ? TokenKind::SlashEqual : TokenKind::Slash);
        break;
      case '%':
        emit(match('=') ? TokenKind::PercentEqual : TokenKind::Percent);
        break;
      case '&':
        if (match('&')) emit(TokenKind::AmpAmp);
        else if (match('+')) emit(TokenKind::AmpPlus);
        else if (match('-')) emit(TokenKind::AmpMinus);
        else if (match('*')) emit(TokenKind::AmpStar);
        else if (match('=')) emit(TokenKind::AmpEqual);
        else emit(TokenKind::Amp);
        break;
      case '|':
        if (match('|')) emit(TokenKind::PipePipe);
        else if (match('=')) emit(TokenKind::PipeEqual);
        else emit(TokenKind::Pipe);
        break;
      case '^':
        emit(match('=') ? TokenKind::CaretEqual : TokenKind::Caret);
        break;
      case '<':
        if (match('<')) {
          emit(match('=') ? TokenKind::LessLessEqual : TokenKind::LessLess);
        } else if (match('=')) {
          emit(TokenKind::LessEqual);
        } else {
          emit(TokenKind::Less);
        }
        break;
      case '>':
        if (match('>')) {
          emit(match('=') ? TokenKind::GreaterGreaterEqual : TokenKind::GreaterGreater);
        } else if (match('=')) {
          emit(TokenKind::GreaterEqual);
        } else {
          emit(TokenKind::Greater);
        }
        break;
      default:
        diags_.error("L0008",
                     SourceSpan{file_id_, start, static_cast<uint32_t>(pos_)},
                     std::string("unexpected character '") + c + "'");
        emit(TokenKind::Invalid);
        break;
    }
  }
  return res;
}

}  // namespace awl
