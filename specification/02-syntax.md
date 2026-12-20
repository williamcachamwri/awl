# 02. Syntax Grammar

## 2.1 Parsing Model and Resource Bounds

Awl uses a recursive-descent parser for declarations, types, and statements,
and a Pratt parser for expressions.

Hard safety bounds enforced by the parser:

- Maximum AST nesting depth (expressions, types, blocks, patterns): `256`.
- Deterministic error recovery synchronizing on `;`, newline at statement
  boundary, `}`, and top-level declaration keywords.

## 2.2 Statement Termination

Statements terminate at `;` OR at a newline, EXCEPT when:

1. The previous token is a binary operator, `,`, `:`, `(`, `[`, `->`, or `.`.
2. The next token starts a continuation clause (`else`, `catch`, `.`, `?`, or a
   binary operator on the next line is NOT treated as continuation unless
   parenthesized - avoiding Swift's ambiguous leading-dot/unary-minus traps).

## 2.3 Module and Top-Level Grammar

```ebnf
SourceFile     = { ImportDecl | TopLevelDecl } EOF ;

ImportDecl     = "import" ModulePath ;
ModulePath     = Identifier { '.' Identifier } ;

TopLevelDecl   = Attributes Modifiers ( FuncDecl
                                      | StructDecl
                                      | ClassDecl
                                      | EnumDecl
                                      | ProtocolDecl
                                      | ExtensionDecl
                                      | TypeAliasDecl
                                      | VarDecl ) ;

Attributes     = { '@' Identifier [ '(' ArgList ')' ] } ;
Modifiers      = { "public" | "internal" | "private" | "final" | "override"
                 | "static" | "dynamic" | "async" | "verified" | "extern"
                 | "noncopyable" } ;
```

## 2.4 Declarations

```ebnf
FuncDecl       = "func" Identifier [ GenericParams ] '(' [ ParamList ] ')'
                 [ "async" ] [ ThrowsClause ] [ "->" Type ]
                 { ContractClause }
                 ( Block | ';' ) ;

ThrowsClause   = "throws" [ '(' Type ')' ] ;

ContractClause = "requires" Expr
               | "ensures" Expr
               | "decreases" Expr ;

ParamList      = Param { ',' Param } [ ',' ] ;
Param          = [ Identifier ] Identifier ':' [ OwnershipMod ] Type [ '=' Expr ] ;
OwnershipMod   = "borrow" | "inout" | "move" ;

GenericParams  = '<' GenericParam { ',' GenericParam } '>' ;
GenericParam   = Identifier [ ':' TypeConstraint { '&' TypeConstraint } ] ;
TypeConstraint = Type ;

VarDecl        = ( "let" | "var" ) Identifier [ ':' Type ] [ '=' Expr ] ;

StructDecl     = "struct" Identifier [ GenericParams ] [ ':' TypeList ]
                 '{' { MemberDecl } '}' ;

ClassDecl      = "class" Identifier [ GenericParams ] [ ':' TypeList ]
                 '{' { MemberDecl } '}' ;

EnumDecl       = "enum" Identifier [ GenericParams ] [ ':' TypeList ]
                 '{' { EnumMember } '}' ;
EnumMember     = "case" Identifier [ '(' TypeList ')' ]
               | MemberDecl ;

ProtocolDecl   = "protocol" Identifier [ ':' TypeList ]
                 '{' { ProtocolReq } '}' ;

ExtensionDecl  = "extension" Type [ ':' TypeList ] '{' { MemberDecl } '}' ;

TypeAliasDecl  = "typealias" Identifier [ GenericParams ] '=' Type ;

MemberDecl     = Attributes Modifiers ( FuncDecl | VarDecl | InitDecl | DeinitDecl ) ;
InitDecl       = "init" '(' [ ParamList ] ')' [ ThrowsClause ] Block ;
DeinitDecl     = "deinit" Block ;
```

## 2.5 Types

```ebnf
Type           = PrimaryType { '?' } ;
PrimaryType    = NamedType
               | '(' [ TypeList ] ')' [ "->" Type ]
               | '[' Type ']'
               | '[' Type ':' Type ']' ;
NamedType      = Identifier [ GenericArgs ] { '.' Identifier [ GenericArgs ] } ;
GenericArgs    = '<' Type { ',' Type } '>' ;
TypeList       = Type { ',' Type } ;
```

## 2.6 Statements

```ebnf
Block          = '{' { Stmt } '}' ;

Stmt           = VarDecl
               | IfStmt
               | WhileStmt
               | ForStmt
               | SwitchStmt
               | ReturnStmt
               | ThrowStmt
               | BreakStmt
               | ContinueStmt
               | DeferStmt
               | UnsafeBlock
               | AssertStmt
               | ExprStmt ;

IfStmt         = "if" Expr Block [ "else" ( IfStmt | Block ) ] ;
WhileStmt      = "while" Expr { "invariant" Expr | "decreases" Expr } Block ;
ForStmt        = "for" Identifier "in" Expr { "invariant" Expr } Block ;
SwitchStmt     = "switch" Expr '{' { SwitchCase } '}' ;
SwitchCase     = ( "case" Pattern | "default" ) ':' { Stmt } ;
ReturnStmt     = "return" [ Expr ] ;
ThrowStmt      = "throw" Expr ;
BreakStmt      = "break" ;
ContinueStmt   = "continue" ;
DeferStmt      = "defer" Block ;
UnsafeBlock    = "unsafe" Block ;
AssertStmt     = ( "assert" | "assume" ) Expr ;
ExprStmt       = Expr [ AssignOp Expr ] ;
```

## 2.7 Expressions and Fixed Operator Precedence

Lowest to highest binding power:

| Level | Associativity | Operators |
|---:|---|---|
| 1 | Right | `=` `+=` `-=` `*=` `/=` `%=` `&=` `\|=` `^=` `<<=` `>>=` (statement level) |
| 2 | Right | `??` |
| 3 | Left | `\|\|` |
| 4 | Left | `&&` |
| 5 | Non-assoc | `==` `!=` `<` `<=` `>` `>=` |
| 6 | Left | `..` / `..<` `...` |
| 7 | Left | `\|` |
| 8 | Left | `^` |
| 9 | Left | `&` |
| 10 | Left | `<<` `>>` |
| 11 | Left | `+` `-` `&+` `&-` |
| 12 | Left | `*` `/` `%` `&*` |
| 13 | Left | `as` `is` |
| 14 | Prefix | `-` `!` `~` `try` `await` `borrow` `inout` `move` |
| 15 | Postfix | `f(args)` `a[idx]` `a.member` `a?.member` `a!` |

Comparison operators (level 5) are non-associative: `a < b < c` is a syntax
error (write `a < b && b < c`).

```ebnf
PrimaryExpr    = IntLiteral | FloatLiteral | StringLiteral | BoolLiteral | NilLiteral
               | Identifier | "self" | "super"
               | '(' Expr ')'
               | '[' [ ExprList ] ']'
               | ClosureExpr ;

ClosureExpr    = '{' [ '(' [ ParamList ] ')' [ "->" Type ] "in" ] { Stmt } '}' ;
CallArg        = [ Identifier ':' ] Expr ;
```

## 2.8 Positive and Negative Syntax Test Obligations

Every production above must be paired with positive and negative compiler tests
under `tests/lexer/` and `tests/parser/` as implemented, including:

- Unterminated string and nested block comments.
- Nesting depth > 256 rejection.
- Chained comparison rejection (`a < b < c`).
- Invalid modifier combinations and missing delimiters with error recovery.
