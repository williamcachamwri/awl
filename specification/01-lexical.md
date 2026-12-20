# 01. Lexical Grammar

## 1.1 Source Encoding and Limits

- Awl source files use the `.awl` extension and MUST be valid UTF-8.
- A UTF-8 BOM (`0xEF 0xBB 0xBF`) at byte offset 0 is skipped.
- Embedded NUL bytes (`0x00`) are a lexical error everywhere, including inside
  comments and string literals.
- Default resource budgets (configurable via compiler flags, enforced against
  hostile inputs):
  - Maximum single source file size: `64 MiB`.
  - Maximum block-comment nesting depth: `256`.
  - Maximum identifier or literal length: `65,536` bytes.

## 1.2 Whitespace and Line Endings

```ebnf
HorizontalSpace = ' ' | '\t' ;
Newline         = '\n' | '\r\n' | '\r' ;
```

`Newline` is preserved as trivia/flag on the following token because Awl uses
deterministic newline statement termination (Section 2.2).

## 1.3 Comments

```ebnf
LineComment  = "//" { UnicodeScalar - ('\n' | '\r' | '\0') } ;
BlockComment = "/*" { BlockComment | CommentChar } "*/" ;
```

Block comments nest up to depth 256. Unterminated block comments or exceeding
depth 256 produce a deterministic lexical error.

## 1.4 Identifiers

```ebnf
IdentStart = 'A'..'Z' | 'a'..'z' | '_' ;
IdentCont  = IdentStart | '0'..'9' ;
Identifier = IdentStart { IdentCont } ;
```

[Unicode identifiers beyond ASCII are intentionally deferred in v0.1 to avoid
confusable/Trojan-Source spoofing until NFC normalization and confusable
diagnostics are implemented.]

## 1.5 Keywords

Reserved keywords (cannot be used as ordinary identifiers):

- Declarations: `func`, `let`, `var`, `struct`, `class`, `enum`, `protocol`,
  `extension`, `typealias`, `import`, `module`, `init`, `deinit`, `case`
- Control flow: `if`, `else`, `while`, `for`, `in`, `switch`, `return`,
  `break`, `continue`, `defer`
- Types and literals: `true`, `false`, `nil`, `self`, `Self`, `super`, `as`, `is`
- Access and dispatch: `public`, `internal`, `private`, `final`, `override`,
  `static`, `dynamic`
- Ownership and safety: `borrow`, `inout`, `move`, `noncopyable`, `weak`,
  `unsafe`, `extern`
- Error handling: `throws`, `throw`, `try`, `catch`, `do`
- Concurrency: `async`, `await`, `actor`
- Verification: `verified`, `requires`, `ensures`, `invariant`, `decreases`,
  `assert`, `assume`

Attributes use `@` followed by an identifier (`@objc`, `@MainActor`, `@inline`,
`@export`).

## 1.6 Literals

```ebnf
IntLiteral    = DecLiteral | HexLiteral | BinLiteral | OctLiteral ;
DecLiteral    = DecDigit { DecDigit | '_' } ;
HexLiteral    = "0x" HexDigit { HexDigit | '_' } ;
BinLiteral    = "0b" ('0' | '1') { '0' | '1' | '_' } ;
OctLiteral    = "0o" OctDigit { OctDigit | '_' } ;

FloatLiteral  = DecLiteral '.' DecLiteral [ Exponent ]
              | DecLiteral Exponent ;
Exponent      = ('e' | 'E') [ '+' | '-' ] DecLiteral ;

StringLiteral = '"' { StringChar | EscapeSeq } '"' ;
EscapeSeq     = '\\' ( 'n' | 'r' | 't' | '\\' | '"' | '0'
                     | 'u' '{' HexDigit { HexDigit } '}' ) ;

BoolLiteral   = "true" | "false" ;
NilLiteral    = "nil" ;
```

Rules:

- Underscores inside numeric literals are visual separators only; trailing
  underscores are rejected.
- Integer literal overflow beyond the target integer type range is a compile-time
  semantic error (never silent truncation).
- Unescaped newlines inside `"..."` string literals are a lexical error.
- `\u{...}` must decode to a valid Unicode scalar value (`0x0..0xD7FF` or
  `0xE000..0x10FFFF`).

## 1.7 Operators and Punctuation

Punctuation:
`(` `)` `{` `}` `[` `]` `,` `:` `;` `.` `->` `...` `..<` `@` `?` `!`

Operators:
- Arithmetic (checked by default): `+` `-` `*` `/` `%`
- Arithmetic (explicit wrapping): `&+` `&-` `&*`
- Comparison: `==` `!=` `<` `<=` `>` `>=`
- Logical: `&&` `||` `!`
- Bitwise: `&` `|` `^` `~` `<<` `>>`
- Optional coalescing: `??`
- Assignment: `=` `+=` `-=` `*=` `/=` `%=` `&=` `|=` `^=` `<<=` `>>=`

No arbitrary user-defined operator precedence groups exist in v0.1. Fixed
precedence guarantees single-pass parsing without cross-module operator table
loading.
