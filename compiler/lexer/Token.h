#pragma once

#include <cstdint>
#include <string_view>

#include "SourceManager.h"

namespace awl {

enum class TokenKind : uint8_t {
  Eof = 0,
  Invalid,

  // Literals and identifiers
  Identifier,
  IntLiteral,
  FloatLiteral,
  StringLiteral,
  StringInterpPart,

  // Keywords - Declarations
  KwFunc,
  KwLet,
  KwVar,
  KwStruct,
  KwClass,
  KwEnum,
  KwProtocol,
  KwExtension,
  KwTypealias,
  KwImport,
  KwModule,
  KwInit,
  KwDeinit,
  KwCase,
  KwDefault,

  // Keywords - Control flow
  KwIf,
  KwElse,
  KwGuard,
  KwWhile,
  KwRepeat,
  KwFor,
  KwIn,
  KwSwitch,
  KwReturn,
  KwBreak,
  KwContinue,
  KwDefer,

  // Keywords - Values & casts
  KwTrue,
  KwFalse,
  KwNil,
  KwSelf,
  KwSelfType,
  KwSuper,
  KwAs,
  KwIs,

  // Keywords - Access & dispatch
  KwPublic,
  KwInternal,
  KwPrivate,
  KwFinal,
  KwOverride,
  KwStatic,
  KwDynamic,

  // Keywords - Ownership & safety
  KwBorrow,
  KwInout,
  KwMove,
  KwNoncopyable,
  KwWeak,
  KwUnsafe,
  KwExtern,

  // Keywords - Errors & concurrency
  KwThrows,
  KwThrow,
  KwTry,
  KwCatch,
  KwDo,
  KwAsync,
  KwAwait,
  KwActor,

  // Keywords - Verification
  KwVerified,
  KwRequires,
  KwEnsures,
  KwInvariant,
  KwDecreases,
  KwAssert,
  KwAssume,

  // Punctuation
  LParen,
  RParen,
  LBrace,
  RBrace,
  LBracket,
  RBracket,
  Comma,
  Colon,
  Semicolon,
  Dot,
  DotDotLess,
  DotDotDot,
  Arrow,
  At,
  Question,
  QuestionQuestion,
  Bang,

  // Operators
  Plus,
  Minus,
  Star,
  Slash,
  Percent,
  AmpPlus,
  AmpMinus,
  AmpStar,
  Equal,
  EqualEqual,
  BangEqual,
  Less,
  LessEqual,
  Greater,
  GreaterEqual,
  AmpAmp,
  PipePipe,
  Amp,
  Pipe,
  Caret,
  Tilde,
  LessLess,
  GreaterGreater,
  PlusEqual,
  MinusEqual,
  StarEqual,
  SlashEqual,
  PercentEqual,
  AmpEqual,
  PipeEqual,
  CaretEqual,
  LessLessEqual,
  GreaterGreaterEqual,
};

constexpr uint8_t kTokLeadingNewline = 1u << 0;

struct Token {
  TokenKind kind = TokenKind::Eof;
  uint8_t flags = 0;
  uint16_t reserved = 0;
  uint32_t offset = 0;
  uint32_t length = 0;
  SymbolId symbol = kInvalidSymbolId;

  bool has_leading_newline() const { return (flags & kTokLeadingNewline) != 0; }
  SourceSpan span(FileId file_id) const {
    return SourceSpan{file_id, offset, offset + length};
  }
};

static_assert(sizeof(Token) == 16, "Token must remain 16 bytes for cache density");

std::string_view token_kind_name(TokenKind kind);

}  // namespace awl
