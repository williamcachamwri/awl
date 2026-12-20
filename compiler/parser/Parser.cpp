#include "Parser.h"

#include <cstdlib>
#include <string>

namespace awl {

Parser::DepthGuard::DepthGuard(Parser &parser) : p(parser), ok(true) {
  ++p.depth_;
  if (p.depth_ > kMaxParseDepth) {
    p.diags_.error("P0001", p.peek().span(p.file_id_),
                   "nesting depth exceeds maximum limit of 256");
    ok = false;
  }
}

Parser::DepthGuard::~DepthGuard() { --p.depth_; }

Parser::Parser(const SourceManager &sm, FileId file_id, LexResult lex,
               StringInterner &interner, DiagnosticEngine &diags)
    : sm_(sm),
      file_id_(file_id),
      tokens_(std::move(lex.tokens)),
      interner_(interner),
      diags_(diags) {
  mod_.file_id = file_id;
  mod_.string_literals = std::move(lex.string_literals);
}

const Token &Parser::peek(size_t ahead) const {
  if (tokens_.empty()) {
    static const Token kEof{};
    return kEof;
  }
  size_t idx = pos_ + ahead;
  if (idx >= tokens_.size()) return tokens_.back();
  return tokens_[idx];
}

const Token &Parser::advance() {
  const Token &t = peek();
  if (pos_ + 1 < tokens_.size()) ++pos_;
  return t;
}

bool Parser::match(TokenKind k) {
  if (check(k)) {
    advance();
    return true;
  }
  return false;
}

bool Parser::expect(TokenKind k, const char *what) {
  if (check(k)) {
    advance();
    return true;
  }
  diags_.error("P0002", peek().span(file_id_),
               std::string("expected ") + what + ", found '" +
                   std::string(token_kind_name(peek().kind)) + "'");
  return false;
}

void Parser::skip_semicolons() {
  while (match(TokenKind::Semicolon)) {}
}

void Parser::synchronize_decl() {
  while (!check(TokenKind::Eof)) {
    switch (peek().kind) {
      case TokenKind::KwFunc:
      case TokenKind::KwStruct:
      case TokenKind::KwClass:
      case TokenKind::KwEnum:
      case TokenKind::KwProtocol:
      case TokenKind::KwExtension:
      case TokenKind::KwImport:
      case TokenKind::KwLet:
      case TokenKind::KwVar:
      case TokenKind::KwPublic:
      case TokenKind::KwPrivate:
      case TokenKind::KwVerified:
      case TokenKind::KwExtern:
      case TokenKind::At:
        return;
      default:
        advance();
        break;
    }
  }
}

void Parser::synchronize_stmt() {
  while (!check(TokenKind::Eof) && !check(TokenKind::RBrace)) {
    if (match(TokenKind::Semicolon)) return;
    if (peek().has_leading_newline()) return;
    advance();
  }
}

ModuleAst Parser::parse_module() {
  skip_semicolons();
  while (!check(TokenKind::Eof)) {
    size_t before = pos_;
    DeclId d = parse_top_level_decl();
    if (d != kInvalidDecl) {
      mod_.top_level.push_back(d);
    } else {
      if (pos_ == before) advance();
      synchronize_decl();
    }
    skip_semicolons();
  }
  return std::move(mod_);
}

DeclId Parser::parse_import_decl() {
  SourceSpan start = advance().span(file_id_);
  Decl d;
  d.kind = DeclKind::Import;
  d.span = start;
  if (!check(TokenKind::Identifier)) {
    diags_.error("P0003", peek().span(file_id_), "expected module name after 'import'");
    return kInvalidDecl;
  }
  d.module_path.push_back(advance().symbol);
  while (match(TokenKind::Dot)) {
    if (!check(TokenKind::Identifier)) {
      diags_.error("P0003", peek().span(file_id_), "expected identifier after '.' in import");
      return kInvalidDecl;
    }
    d.module_path.push_back(advance().symbol);
  }
  d.span.end = peek().offset;
  return mod_.add_decl(std::move(d));
}

DeclId Parser::parse_top_level_decl() {
  DepthGuard dg(*this);
  if (!dg.ok) return kInvalidDecl;

  if (check(TokenKind::KwImport)) return parse_import_decl();

  SourceSpan start = peek().span(file_id_);
  std::vector<Attribute> attrs;
  uint32_t flags = 0;
  std::string export_name;

  while (match(TokenKind::At)) {
    if (!check(TokenKind::Identifier)) {
      diags_.error("P0004", peek().span(file_id_), "expected attribute name after '@'");
      return kInvalidDecl;
    }
    Token name_tok = advance();
    Attribute a;
    a.name = name_tok.symbol;
    a.span = name_tok.span(file_id_);
    std::string_view sv = interner_.str(a.name);
    if (sv == "objc") flags |= static_cast<uint32_t>(DeclFlags::ObjC);
    if (sv == "MainActor") flags |= static_cast<uint32_t>(DeclFlags::MainActor);
    if (sv == "export") flags |= static_cast<uint32_t>(DeclFlags::ExportC);
    if (sv == "imported") flags |= static_cast<uint32_t>(DeclFlags::ImportedDecl);
    if (match(TokenKind::LParen)) {
      if (check(TokenKind::StringLiteral)) {
        Token s = advance();
        if (s.symbol < mod_.string_literals.size()) {
          a.arg_string = mod_.string_literals[s.symbol];
          if (sv == "export") export_name = a.arg_string;
        }
      } else if (check(TokenKind::Identifier)) {
        Token id_tok = advance();
        a.arg_string = std::string(interner_.str(id_tok.symbol));
        if (sv == "inline" && a.arg_string == "never") {
          flags |= static_cast<uint32_t>(DeclFlags::NoInline);
        }
      }
      expect(TokenKind::RParen, "')'");
    }
    attrs.push_back(std::move(a));
  }

  bool parsing_mods = true;
  while (parsing_mods) {
    switch (peek().kind) {
      case TokenKind::KwPublic: flags |= static_cast<uint32_t>(DeclFlags::Public); advance(); break;
      case TokenKind::KwInternal: flags |= static_cast<uint32_t>(DeclFlags::Internal); advance(); break;
      case TokenKind::KwPrivate: flags |= static_cast<uint32_t>(DeclFlags::Private); advance(); break;
      case TokenKind::KwFinal: flags |= static_cast<uint32_t>(DeclFlags::Final); advance(); break;
      case TokenKind::KwOverride: flags |= static_cast<uint32_t>(DeclFlags::Override); advance(); break;
      case TokenKind::KwStatic: flags |= static_cast<uint32_t>(DeclFlags::Static); advance(); break;
      case TokenKind::KwDynamic: flags |= static_cast<uint32_t>(DeclFlags::Dynamic); advance(); break;
      case TokenKind::KwAsync: flags |= static_cast<uint32_t>(DeclFlags::Async); advance(); break;
      case TokenKind::KwVerified: flags |= static_cast<uint32_t>(DeclFlags::Verified); advance(); break;
      case TokenKind::KwExtern: flags |= static_cast<uint32_t>(DeclFlags::Extern); advance(); break;
      case TokenKind::KwNoncopyable: flags |= static_cast<uint32_t>(DeclFlags::Noncopyable); advance(); break;
      default: parsing_mods = false; break;
    }
  }

  DeclId id = kInvalidDecl;
  switch (peek().kind) {
    case TokenKind::KwFunc:
    case TokenKind::KwInit:
    case TokenKind::KwDeinit:
      id = parse_func_decl(flags, std::move(attrs), start);
      break;
    case TokenKind::KwStruct:
      id = parse_aggregate_decl(DeclKind::Struct, flags, std::move(attrs), start);
      break;
    case TokenKind::KwClass:
      id = parse_aggregate_decl(DeclKind::Class, flags, std::move(attrs), start);
      break;
    case TokenKind::KwProtocol:
      id = parse_aggregate_decl(DeclKind::Protocol, flags, std::move(attrs), start);
      break;
    case TokenKind::KwExtension:
      id = parse_aggregate_decl(DeclKind::Extension, flags, std::move(attrs), start);
      break;
    case TokenKind::KwEnum:
      id = parse_enum_decl(flags, std::move(attrs), start);
      break;
    case TokenKind::KwLet:
    case TokenKind::KwVar:
    case TokenKind::KwWeak:
      id = parse_field_decl(flags, std::move(attrs), start);
      break;
    case TokenKind::KwTypealias:
      id = parse_typealias_decl(flags, std::move(attrs), start);
      break;
    default:
      diags_.error("P0005", peek().span(file_id_),
                   std::string("expected declaration, found '") +
                       std::string(token_kind_name(peek().kind)) + "'");
      return kInvalidDecl;
  }
  if (id != kInvalidDecl && !export_name.empty()) {
    mod_.decls[id].export_name = std::move(export_name);
  }
  return id;
}

std::vector<GenericParam> Parser::parse_generic_params() {
  std::vector<GenericParam> params;
  if (!match(TokenKind::Less)) return params;
  do {
    if (!check(TokenKind::Identifier)) {
      diags_.error("P0006", peek().span(file_id_), "expected generic parameter name");
      break;
    }
    Token t = advance();
    GenericParam gp;
    gp.name = t.symbol;
    gp.span = t.span(file_id_);
    if (match(TokenKind::Colon)) {
      do {
        gp.constraints.push_back(parse_type());
      } while (match(TokenKind::Amp));
    }
    params.push_back(std::move(gp));
  } while (match(TokenKind::Comma));
  expect(TokenKind::Greater, "'>'");
  return params;
}

std::vector<Param> Parser::parse_param_list() {
  std::vector<Param> params;
  expect(TokenKind::LParen, "'('");
  while (!check(TokenKind::RParen) && !check(TokenKind::Eof)) {
    Param p;
    p.span = peek().span(file_id_);
    if (!check(TokenKind::Identifier)) {
      diags_.error("P0007", peek().span(file_id_), "expected parameter name");
      break;
    }
    Token first = advance();
    if (check(TokenKind::Identifier)) {
      p.external_label = first.symbol;
      p.name = advance().symbol;
    } else {
      p.external_label = first.symbol;
      p.name = first.symbol;
    }
    expect(TokenKind::Colon, "':'");
    if (match(TokenKind::KwBorrow)) p.ownership = OwnershipMod::Borrow;
    else if (match(TokenKind::KwInout)) p.ownership = OwnershipMod::Inout;
    else if (match(TokenKind::KwMove)) p.ownership = OwnershipMod::Move;

    p.type = parse_type();
    if (match(TokenKind::Equal)) {
      p.default_value = parse_expr();
    }
    params.push_back(std::move(p));
    if (!match(TokenKind::Comma)) break;
  }
  expect(TokenKind::RParen, "')'");
  return params;
}

DeclId Parser::parse_func_decl(uint32_t flags, std::vector<Attribute> attrs,
                               SourceSpan start) {
  bool is_init = match(TokenKind::KwInit);
  bool is_deinit = !is_init && match(TokenKind::KwDeinit);
  if (!is_init && !is_deinit) expect(TokenKind::KwFunc, "'func'");

  Decl d;
  d.kind = DeclKind::Func;
  d.flags = flags;
  if (is_init) d.flags |= static_cast<uint32_t>(DeclFlags::Init);
  if (is_deinit) d.flags |= static_cast<uint32_t>(DeclFlags::Deinit);
  d.attributes = std::move(attrs);
  d.span = start;

  if (is_init) {
    d.name = interner_.intern("init");
  } else if (is_deinit) {
    d.name = interner_.intern("deinit");
  } else if (check(TokenKind::Identifier)) {
    d.name = advance().symbol;
  } else {
    diags_.error("P0008", peek().span(file_id_), "expected function name");
    return kInvalidDecl;
  }

  if (!is_deinit) {
    d.generic_params = parse_generic_params();
    d.params = parse_param_list();
  }

  if (match(TokenKind::KwAsync)) {
    d.flags |= static_cast<uint32_t>(DeclFlags::Async);
  }
  if (match(TokenKind::KwThrows)) {
    d.can_throw = true;
    if (match(TokenKind::LParen)) {
      d.error_type = parse_type();
      expect(TokenKind::RParen, "')'");
    }
  }
  if (match(TokenKind::Arrow)) {
    d.return_type = parse_type();
  }

  while (true) {
    if (match(TokenKind::KwRequires)) {
      d.requires_clauses.push_back(parse_expr());
    } else if (match(TokenKind::KwEnsures)) {
      d.ensures_clauses.push_back(parse_expr());
    } else if (match(TokenKind::KwDecreases)) {
      d.decreases_clause = parse_expr();
    } else {
      break;
    }
  }

  if (check(TokenKind::LBrace)) {
    d.body = parse_block();
  } else {
    match(TokenKind::Semicolon);
  }
  d.span.end = peek().offset;
  return mod_.add_decl(std::move(d));
}

DeclId Parser::parse_aggregate_decl(DeclKind kind, uint32_t flags,
                                    std::vector<Attribute> attrs,
                                    SourceSpan start) {
  advance();  // struct / class / protocol
  Decl d;
  d.kind = kind;
  d.flags = flags;
  d.attributes = std::move(attrs);
  d.span = start;

  if (!check(TokenKind::Identifier)) {
    diags_.error("P0009", peek().span(file_id_), "expected type name");
    return kInvalidDecl;
  }
  d.name = advance().symbol;
  d.generic_params = parse_generic_params();
  if (match(TokenKind::Colon)) {
    do {
      d.supertypes.push_back(parse_type());
    } while (match(TokenKind::Comma));
  }
  expect(TokenKind::LBrace, "'{'");
  skip_semicolons();
  while (!check(TokenKind::RBrace) && !check(TokenKind::Eof)) {
    size_t before = pos_;
    DeclId mem = parse_top_level_decl();
    if (mem != kInvalidDecl) {
      d.members.push_back(mem);
    } else {
      if (pos_ == before) advance();
      synchronize_stmt();
    }
    skip_semicolons();
  }
  expect(TokenKind::RBrace, "'}'");
  d.span.end = peek().offset;
  return mod_.add_decl(std::move(d));
}

DeclId Parser::parse_enum_decl(uint32_t flags, std::vector<Attribute> attrs,
                               SourceSpan start) {
  advance();  // enum
  Decl d;
  d.kind = DeclKind::Enum;
  d.flags = flags;
  d.attributes = std::move(attrs);
  d.span = start;
  if (!check(TokenKind::Identifier)) {
    diags_.error("P0009", peek().span(file_id_), "expected enum name");
    return kInvalidDecl;
  }
  d.name = advance().symbol;
  d.generic_params = parse_generic_params();
  if (match(TokenKind::Colon)) {
    do {
      d.supertypes.push_back(parse_type());
    } while (match(TokenKind::Comma));
  }
  expect(TokenKind::LBrace, "'{'");
  skip_semicolons();
  while (!check(TokenKind::RBrace) && !check(TokenKind::Eof)) {
    if (match(TokenKind::KwCase)) {
      if (!check(TokenKind::Identifier)) {
        diags_.error("P0010", peek().span(file_id_), "expected enum case name");
        synchronize_stmt();
        continue;
      }
      Token c = advance();
      EnumCase ec;
      ec.name = c.symbol;
      ec.span = c.span(file_id_);
      if (match(TokenKind::LParen)) {
        if (!check(TokenKind::RParen)) {
          do {
            ec.payload_types.push_back(parse_type());
          } while (match(TokenKind::Comma));
        }
        expect(TokenKind::RParen, "')'");
      }
      d.enum_cases.push_back(std::move(ec));
    } else {
      size_t before = pos_;
      DeclId mem = parse_top_level_decl();
      if (mem != kInvalidDecl) d.members.push_back(mem);
      else if (pos_ == before) advance();
    }
    skip_semicolons();
  }
  expect(TokenKind::RBrace, "'}'");
  d.span.end = peek().offset;
  return mod_.add_decl(std::move(d));
}

DeclId Parser::parse_field_decl(uint32_t flags, std::vector<Attribute> attrs,
                                SourceSpan start) {
  Decl d;
  d.kind = DeclKind::Field;
  d.flags = flags;
  d.attributes = std::move(attrs);
  d.span = start;
  if (match(TokenKind::KwWeak)) d.is_weak = true;
  if (match(TokenKind::KwVar)) d.is_mutable = true;
  else expect(TokenKind::KwLet, "'let' or 'var'");

  if (!check(TokenKind::Identifier)) {
    diags_.error("P0011", peek().span(file_id_), "expected variable name");
    return kInvalidDecl;
  }
  d.name = advance().symbol;
  if (match(TokenKind::Colon)) d.field_type = parse_type();
  if (match(TokenKind::Equal)) d.field_init = parse_expr();
  d.span.end = peek().offset;
  return mod_.add_decl(std::move(d));
}

DeclId Parser::parse_typealias_decl(uint32_t flags,
                                    std::vector<Attribute> attrs,
                                    SourceSpan start) {
  advance();  // typealias
  Decl d;
  d.kind = DeclKind::TypeAlias;
  d.flags = flags;
  d.attributes = std::move(attrs);
  d.span = start;
  if (!check(TokenKind::Identifier)) {
    diags_.error("P0012", peek().span(file_id_), "expected typealias name");
    return kInvalidDecl;
  }
  d.name = advance().symbol;
  d.generic_params = parse_generic_params();
  expect(TokenKind::Equal, "'='");
  d.field_type = parse_type();
  d.span.end = peek().offset;
  return mod_.add_decl(std::move(d));
}

TypeRefId Parser::parse_type() {
  DepthGuard dg(*this);
  if (!dg.ok) return kInvalidTypeRef;

  SourceSpan start = peek().span(file_id_);
  TypeRefId base = kInvalidTypeRef;

  if (match(TokenKind::LBracket)) {
    TypeRef arr;
    arr.kind = TypeRefKind::Array;
    arr.span = start;
    arr.inner = parse_type();
    expect(TokenKind::RBracket, "']'");
    arr.span.end = peek().offset;
    base = mod_.add_type(std::move(arr));
  } else if (match(TokenKind::LParen)) {
    std::vector<TypeRefId> params;
    if (!check(TokenKind::RParen)) {
      do {
        params.push_back(parse_type());
      } while (match(TokenKind::Comma));
    }
    expect(TokenKind::RParen, "')'");
    if (match(TokenKind::Arrow)) {
      TypeRef fn;
      fn.kind = TypeRefKind::Function;
      fn.span = start;
      fn.args = std::move(params);
      fn.ret = parse_type();
      fn.span.end = peek().offset;
      base = mod_.add_type(std::move(fn));
    } else if (params.size() == 1) {
      base = params[0];
    } else if (params.size() >= 2) {
      TypeRef tup;
      tup.kind = TypeRefKind::Tuple;
      tup.span = start;
      tup.args = std::move(params);
      tup.span.end = peek().offset;
      base = mod_.add_type(std::move(tup));
    } else {
      TypeRef unit;
      unit.kind = TypeRefKind::Named;
      unit.name = interner_.intern("Void");
      unit.span = start;
      base = mod_.add_type(std::move(unit));
    }
  } else if (check(TokenKind::Identifier) || check(TokenKind::KwSelfType)) {
    Token tok = advance();
    TypeRef named;
    named.kind = TypeRefKind::Named;
    named.span = tok.span(file_id_);
    named.name = (tok.kind == TokenKind::KwSelfType) ? interner_.intern("Self")
                                                     : tok.symbol;
    if (match(TokenKind::Less)) {
      do {
        named.args.push_back(parse_type());
      } while (match(TokenKind::Comma));
      expect(TokenKind::Greater, "'>'");
    }
    named.span.end = peek().offset;
    base = mod_.add_type(std::move(named));
  } else {
    diags_.error("P0013", peek().span(file_id_), "expected type");
    return kInvalidTypeRef;
  }

  while (match(TokenKind::Question)) {
    TypeRef opt;
    opt.kind = TypeRefKind::Optional;
    opt.span = start;
    opt.span.end = peek().offset;
    opt.inner = base;
    base = mod_.add_type(std::move(opt));
  }
  return base;
}

StmtId Parser::parse_block() {
  DepthGuard dg(*this);
  if (!dg.ok) return kInvalidStmt;

  SourceSpan start = peek().span(file_id_);
  expect(TokenKind::LBrace, "'{'");
  Stmt blk;
  blk.kind = StmtKind::Block;
  blk.span = start;
  skip_semicolons();
  while (!check(TokenKind::RBrace) && !check(TokenKind::Eof)) {
    size_t before = pos_;
    StmtId s = parse_stmt();
    if (s != kInvalidStmt) {
      blk.stmts.push_back(s);
    } else {
      if (pos_ == before) advance();
      synchronize_stmt();
    }
    skip_semicolons();
  }
  expect(TokenKind::RBrace, "'}'");
  blk.span.end = peek().offset;
  return mod_.add_stmt(std::move(blk));
}

StmtId Parser::parse_var_stmt(bool is_weak) {
  SourceSpan start = peek().span(file_id_);
  Stmt s;
  s.kind = StmtKind::VarDecl;
  s.span = start;
  s.is_weak = is_weak;
  if (match(TokenKind::KwVar)) s.is_mutable = true;
  else expect(TokenKind::KwLet, "'let' or 'var'");

  if (match(TokenKind::LParen)) {
    if (!check(TokenKind::RParen)) {
      do {
        if (!check(TokenKind::Identifier)) {
          diags_.error("P0014", peek().span(file_id_), "expected identifier in tuple binding");
          return kInvalidStmt;
        }
        s.var_names.push_back(advance().symbol);
      } while (match(TokenKind::Comma));
    }
    expect(TokenKind::RParen, "')'");
  } else {
    if (!check(TokenKind::Identifier)) {
      diags_.error("P0014", peek().span(file_id_), "expected variable identifier");
      return kInvalidStmt;
    }
    s.var_name = advance().symbol;
  }
  if (match(TokenKind::Colon)) s.var_type = parse_type();
  if (match(TokenKind::Equal)) s.init_expr = parse_expr();
  s.span.end = peek().offset;
  return mod_.add_stmt(std::move(s));
}

StmtId Parser::parse_if_stmt() {
  SourceSpan start = advance().span(file_id_);  // if
  Stmt s;
  s.kind = StmtKind::If;
  s.span = start;
  if (check(TokenKind::KwLet) || check(TokenKind::KwVar)) {
    s.is_mutable = match(TokenKind::KwVar);
    if (!s.is_mutable) advance();  // let
    if (!check(TokenKind::Identifier)) {
      diags_.error("P0014", peek().span(file_id_),
                   "expected binding name in 'if let'");
      return kInvalidStmt;
    }
    s.var_name = advance().symbol;
    expect(TokenKind::Equal, "'='");
    s.init_expr = parse_expr();
  } else {
    s.cond = parse_expr();
  }
  s.then_body = parse_block();
  if (match(TokenKind::KwElse)) {
    if (check(TokenKind::KwIf)) s.else_body = parse_if_stmt();
    else s.else_body = parse_block();
  }
  s.span.end = peek().offset;
  return mod_.add_stmt(std::move(s));
}

StmtId Parser::parse_guard_stmt() {
  SourceSpan start = advance().span(file_id_);  // guard
  Stmt s;
  s.kind = StmtKind::Guard;
  s.span = start;
  if (check(TokenKind::KwLet) || check(TokenKind::KwVar)) {
    s.is_mutable = match(TokenKind::KwVar);
    if (!s.is_mutable) advance();  // let
    if (!check(TokenKind::Identifier)) {
      diags_.error("P0014", peek().span(file_id_),
                   "expected binding name in 'guard let'");
      return kInvalidStmt;
    }
    s.var_name = advance().symbol;
    expect(TokenKind::Equal, "'='");
    s.init_expr = parse_expr();
  } else {
    s.cond = parse_expr();
  }
  expect(TokenKind::KwElse, "'else'");
  s.else_body = parse_block();
  s.span.end = peek().offset;
  return mod_.add_stmt(std::move(s));
}

StmtId Parser::parse_repeat_stmt() {
  SourceSpan start = advance().span(file_id_);  // repeat
  Stmt s;
  s.kind = StmtKind::RepeatWhile;
  s.span = start;
  s.then_body = parse_block();
  expect(TokenKind::KwWhile, "'while'");
  s.cond = parse_expr();
  s.span.end = peek().offset;
  return mod_.add_stmt(std::move(s));
}

StmtId Parser::parse_while_stmt() {
  SourceSpan start = advance().span(file_id_);  // while
  Stmt s;
  s.kind = StmtKind::While;
  s.span = start;
  if (check(TokenKind::KwLet) || check(TokenKind::KwVar)) {
    s.is_mutable = match(TokenKind::KwVar);
    if (!s.is_mutable) advance();  // let
    if (!check(TokenKind::Identifier)) {
      diags_.error("P0014", peek().span(file_id_),
                   "expected binding name in 'while let'");
      return kInvalidStmt;
    }
    s.var_name = advance().symbol;
    expect(TokenKind::Equal, "'='");
    s.init_expr = parse_expr();
  } else {
    s.cond = parse_expr();
  }
  while (true) {
    if (match(TokenKind::KwInvariant)) {
      s.invariants.push_back(parse_expr());
    } else if (match(TokenKind::KwDecreases)) {
      s.decreases = parse_expr();
    } else {
      break;
    }
  }
  s.then_body = parse_block();
  s.span.end = peek().offset;
  return mod_.add_stmt(std::move(s));
}

StmtId Parser::parse_for_stmt() {
  SourceSpan start = advance().span(file_id_);  // for
  Stmt s;
  s.kind = StmtKind::ForIn;
  s.span = start;
  if (!check(TokenKind::Identifier)) {
    diags_.error("P0014", peek().span(file_id_), "expected loop variable after 'for'");
    return kInvalidStmt;
  }
  s.var_name = advance().symbol;
  expect(TokenKind::KwIn, "'in'");
  s.init_expr = parse_expr();
  while (match(TokenKind::KwInvariant)) {
    s.invariants.push_back(parse_expr());
  }
  s.then_body = parse_block();
  s.span.end = peek().offset;
  return mod_.add_stmt(std::move(s));
}

StmtId Parser::parse_switch_stmt() {
  DepthGuard dg(*this);
  if (!dg.ok) return kInvalidStmt;
  SourceSpan start = advance().span(file_id_);  // switch
  Stmt s;
  s.kind = StmtKind::Switch;
  s.span = start;
  s.cond = parse_expr();
  expect(TokenKind::LBrace, "'{'");
  skip_semicolons();
  while (!check(TokenKind::RBrace) && !check(TokenKind::Eof)) {
    SwitchCase sc;
    sc.span = peek().span(file_id_);
    if (match(TokenKind::KwDefault)) {
      sc.is_default = true;
    } else if (match(TokenKind::KwCase)) {
      if (match(TokenKind::Dot)) {
        if (!check(TokenKind::Identifier)) {
          diags_.error("P0014", peek().span(file_id_), "expected enum case name after '.'");
          synchronize_stmt();
          continue;
        }
        sc.variant_name = advance().symbol;
      } else if (check(TokenKind::Minus) && peek(1).kind == TokenKind::IntLiteral) {
        advance();
        Token lit = advance();
        sc.is_int_pattern = true;
        sc.is_neg_int = true;
        // parse decimal/hex integer value
        std::string_view raw = sm_.slice(lit.span(file_id_));
        sc.int_value = std::strtoull(std::string(raw).c_str(), nullptr, 0);
      } else if (check(TokenKind::IntLiteral)) {
        Token lit = advance();
        sc.is_int_pattern = true;
        std::string_view raw = sm_.slice(lit.span(file_id_));
        sc.int_value = std::strtoull(std::string(raw).c_str(), nullptr, 0);
      } else if (check(TokenKind::Identifier) && peek(1).kind == TokenKind::Dot) {
        sc.enum_type_name = advance().symbol;
        advance();  // '.'
        if (!check(TokenKind::Identifier)) {
          diags_.error("P0014", peek().span(file_id_), "expected enum case name after '.'");
          synchronize_stmt();
          continue;
        }
        sc.variant_name = advance().symbol;
      } else {
        diags_.error("P0014", peek().span(file_id_),
                     "expected '.variant', 'Enum.variant', or integer literal in switch case");
        synchronize_stmt();
        continue;
      }

      if (!sc.is_int_pattern && match(TokenKind::LParen)) {
        if (!check(TokenKind::RParen)) {
          do {
            match(TokenKind::KwLet);
            if (!check(TokenKind::Identifier)) {
              diags_.error("P0014", peek().span(file_id_),
                           "expected binding identifier in enum case pattern");
              break;
            }
            sc.bindings.push_back(advance().symbol);
          } while (match(TokenKind::Comma));
        }
        expect(TokenKind::RParen, "')'");
      }
    } else {
      diags_.error("P0014", peek().span(file_id_), "expected 'case' or 'default' in switch");
      advance();
      continue;
    }

    expect(TokenKind::Colon, "':'");
    skip_semicolons();
    while (!check(TokenKind::KwCase) && !check(TokenKind::KwDefault) &&
           !check(TokenKind::RBrace) && !check(TokenKind::Eof)) {
      size_t before = pos_;
      StmtId bs = parse_stmt();
      if (bs != kInvalidStmt) {
        sc.body.push_back(bs);
      } else {
        if (pos_ == before) advance();
        synchronize_stmt();
      }
      skip_semicolons();
    }
    sc.span.end = peek().offset;
    s.switch_cases.push_back(std::move(sc));
  }
  expect(TokenKind::RBrace, "'}'");
  s.span.end = peek().offset;
  return mod_.add_stmt(std::move(s));
}

StmtId Parser::parse_do_catch_stmt() {
  DepthGuard dg(*this);
  if (!dg.ok) return kInvalidStmt;
  SourceSpan start = advance().span(file_id_);  // do
  Stmt s;
  s.kind = StmtKind::DoCatch;
  s.span = start;
  s.then_body = parse_block();
  expect(TokenKind::KwCatch, "'catch'");
  if (check(TokenKind::Identifier)) {
    s.var_name = advance().symbol;
  }
  s.else_body = parse_block();
  s.span.end = peek().offset;
  return mod_.add_stmt(std::move(s));
}

StmtId Parser::parse_return_stmt() {
  SourceSpan start = advance().span(file_id_);  // return
  Stmt s;
  s.kind = StmtKind::Return;
  s.span = start;
  if (!check(TokenKind::RBrace) && !check(TokenKind::Semicolon) &&
      !check(TokenKind::Eof) && !peek().has_leading_newline()) {
    s.value = parse_expr();
  }
  s.span.end = peek().offset;
  return mod_.add_stmt(std::move(s));
}

StmtId Parser::parse_stmt() {
  DepthGuard dg(*this);
  if (!dg.ok) return kInvalidStmt;

  if (check(TokenKind::LBrace)) return parse_block();
  if (check(TokenKind::KwLet) || check(TokenKind::KwVar)) return parse_var_stmt(false);
  if (match(TokenKind::KwWeak)) return parse_var_stmt(true);
  if (check(TokenKind::KwIf)) return parse_if_stmt();
  if (check(TokenKind::KwGuard)) return parse_guard_stmt();
  if (check(TokenKind::KwWhile)) return parse_while_stmt();
  if (check(TokenKind::KwRepeat)) return parse_repeat_stmt();
  if (check(TokenKind::KwFor)) return parse_for_stmt();
  if (check(TokenKind::KwSwitch)) return parse_switch_stmt();
  if (check(TokenKind::KwDo)) return parse_do_catch_stmt();
  if (check(TokenKind::KwReturn)) return parse_return_stmt();
  if (check(TokenKind::KwBreak)) {
    Stmt s;
    s.kind = StmtKind::Break;
    s.span = advance().span(file_id_);
    return mod_.add_stmt(std::move(s));
  }
  if (check(TokenKind::KwContinue)) {
    Stmt s;
    s.kind = StmtKind::Continue;
    s.span = advance().span(file_id_);
    return mod_.add_stmt(std::move(s));
  }
  if (check(TokenKind::KwThrow)) {
    SourceSpan start = advance().span(file_id_);
    Stmt s;
    s.kind = StmtKind::Throw;
    s.span = start;
    s.value = parse_expr();
    s.span.end = peek().offset;
    return mod_.add_stmt(std::move(s));
  }
  if (check(TokenKind::KwDefer)) {
    SourceSpan start = advance().span(file_id_);
    Stmt s;
    s.kind = StmtKind::Defer;
    s.span = start;
    s.then_body = parse_block();
    s.span.end = peek().offset;
    return mod_.add_stmt(std::move(s));
  }
  if (check(TokenKind::KwUnsafe)) {
    SourceSpan start = advance().span(file_id_);
    Stmt s;
    s.kind = StmtKind::Unsafe;
    s.span = start;
    s.then_body = parse_block();
    s.span.end = peek().offset;
    return mod_.add_stmt(std::move(s));
  }
  if (check(TokenKind::KwAssert) || check(TokenKind::KwAssume)) {
    bool is_assume = check(TokenKind::KwAssume);
    SourceSpan start = advance().span(file_id_);
    Stmt s;
    s.kind = is_assume ? StmtKind::Assume : StmtKind::Assert;
    s.span = start;
    s.cond = parse_expr();
    s.span.end = peek().offset;
    return mod_.add_stmt(std::move(s));
  }

  SourceSpan start = peek().span(file_id_);
  ExprId lhs = parse_expr();
  if (lhs == kInvalidExpr) return kInvalidStmt;

  AssignOp aop = AssignOp::Assign;
  if (!peek().has_leading_newline() && is_assign_op(peek().kind, aop)) {
    advance();
    Stmt s;
    s.kind = StmtKind::Assign;
    s.span = start;
    s.assign_op = aop;
    s.target = lhs;
    s.value = parse_expr();
    s.span.end = peek().offset;
    return mod_.add_stmt(std::move(s));
  }

  Stmt s;
  s.kind = StmtKind::Expr;
  s.span = start;
  s.value = lhs;
  s.span.end = peek().offset;
  return mod_.add_stmt(std::move(s));
}

bool Parser::is_comparison_op(TokenKind k) {
  switch (k) {
    case TokenKind::EqualEqual:
    case TokenKind::BangEqual:
    case TokenKind::Less:
    case TokenKind::LessEqual:
    case TokenKind::Greater:
    case TokenKind::GreaterEqual:
      return true;
    default:
      return false;
  }
}

bool Parser::is_assign_op(TokenKind k, AssignOp &out) {
  switch (k) {
    case TokenKind::Equal: out = AssignOp::Assign; return true;
    case TokenKind::PlusEqual: out = AssignOp::AddAssign; return true;
    case TokenKind::MinusEqual: out = AssignOp::SubAssign; return true;
    case TokenKind::StarEqual: out = AssignOp::MulAssign; return true;
    case TokenKind::SlashEqual: out = AssignOp::DivAssign; return true;
    case TokenKind::PercentEqual: out = AssignOp::RemAssign; return true;
    case TokenKind::AmpEqual: out = AssignOp::BitAndAssign; return true;
    case TokenKind::PipeEqual: out = AssignOp::BitOrAssign; return true;
    case TokenKind::CaretEqual: out = AssignOp::BitXorAssign; return true;
    case TokenKind::LessLessEqual: out = AssignOp::ShlAssign; return true;
    case TokenKind::GreaterGreaterEqual: out = AssignOp::ShrAssign; return true;
    default: return false;
  }
}

bool Parser::infix_bp(TokenKind k, int &lbp, int &rbp, BinaryOp &op) {
  switch (k) {
    case TokenKind::QuestionQuestion: lbp = 2; rbp = 2; op = BinaryOp::Coalesce; return true;
    case TokenKind::PipePipe: lbp = 4; rbp = 5; op = BinaryOp::LogOr; return true;
    case TokenKind::AmpAmp: lbp = 6; rbp = 7; op = BinaryOp::LogAnd; return true;
    case TokenKind::EqualEqual: lbp = 8; rbp = 9; op = BinaryOp::Eq; return true;
    case TokenKind::BangEqual: lbp = 8; rbp = 9; op = BinaryOp::Ne; return true;
    case TokenKind::Less: lbp = 8; rbp = 9; op = BinaryOp::Lt; return true;
    case TokenKind::LessEqual: lbp = 8; rbp = 9; op = BinaryOp::Le; return true;
    case TokenKind::Greater: lbp = 8; rbp = 9; op = BinaryOp::Gt; return true;
    case TokenKind::GreaterEqual: lbp = 8; rbp = 9; op = BinaryOp::Ge; return true;
    case TokenKind::DotDotLess: lbp = 10; rbp = 11; op = BinaryOp::RangeHalfOpen; return true;
    case TokenKind::DotDotDot: lbp = 10; rbp = 11; op = BinaryOp::RangeClosed; return true;
    case TokenKind::Pipe: lbp = 12; rbp = 13; op = BinaryOp::BitOr; return true;
    case TokenKind::Caret: lbp = 14; rbp = 15; op = BinaryOp::BitXor; return true;
    case TokenKind::Amp: lbp = 16; rbp = 17; op = BinaryOp::BitAnd; return true;
    case TokenKind::LessLess: lbp = 18; rbp = 19; op = BinaryOp::Shl; return true;
    case TokenKind::GreaterGreater: lbp = 18; rbp = 19; op = BinaryOp::Shr; return true;
    case TokenKind::Plus: lbp = 20; rbp = 21; op = BinaryOp::Add; return true;
    case TokenKind::Minus: lbp = 20; rbp = 21; op = BinaryOp::Sub; return true;
    case TokenKind::AmpPlus: lbp = 20; rbp = 21; op = BinaryOp::AddWrap; return true;
    case TokenKind::AmpMinus: lbp = 20; rbp = 21; op = BinaryOp::SubWrap; return true;
    case TokenKind::Star: lbp = 22; rbp = 23; op = BinaryOp::Mul; return true;
    case TokenKind::Slash: lbp = 22; rbp = 23; op = BinaryOp::Div; return true;
    case TokenKind::Percent: lbp = 22; rbp = 23; op = BinaryOp::Rem; return true;
    case TokenKind::AmpStar: lbp = 22; rbp = 23; op = BinaryOp::MulWrap; return true;
    default: return false;
  }
}

static bool parse_uint64_literal(std::string_view raw, uint64_t &out) {
  std::string clean;
  clean.reserve(raw.size());
  int base = 10;
  size_t start = 0;
  if (raw.size() >= 2 && raw[0] == '0') {
    if (raw[1] == 'x' || raw[1] == 'X') { base = 16; start = 2; }
    else if (raw[1] == 'b' || raw[1] == 'B') { base = 2; start = 2; }
    else if (raw[1] == 'o' || raw[1] == 'O') { base = 8; start = 2; }
  }
  for (size_t i = start; i < raw.size(); ++i) {
    if (raw[i] != '_') clean.push_back(raw[i]);
  }
  uint64_t val = 0;
  for (char c : clean) {
    uint64_t d = 0;
    if (c >= '0' && c <= '9') d = static_cast<uint64_t>(c - '0');
    else if (c >= 'a' && c <= 'f') d = static_cast<uint64_t>(10 + c - 'a');
    else if (c >= 'A' && c <= 'F') d = static_cast<uint64_t>(10 + c - 'A');
    else return false;
    if (val > (UINT64_MAX - d) / static_cast<uint64_t>(base)) return false;
    val = val * static_cast<uint64_t>(base) + d;
  }
  out = val;
  return true;
}

ExprId Parser::parse_prefix() {
  DepthGuard dg(*this);
  if (!dg.ok) return kInvalidExpr;

  const Token tok = peek();
  SourceSpan sp = tok.span(file_id_);

  auto make_unary = [&](UnaryOp op) -> ExprId {
    advance();
    ExprId operand = parse_expr(26);
    if (operand == kInvalidExpr) return kInvalidExpr;
    Expr e;
    e.kind = ExprKind::Unary;
    e.span = SourceSpan{file_id_, sp.begin, mod_.exprs[operand].span.end};
    e.unary_op = op;
    e.lhs = operand;
    return mod_.add_expr(std::move(e));
  };

  switch (tok.kind) {
    case TokenKind::Minus: return make_unary(UnaryOp::Neg);
    case TokenKind::Bang: return make_unary(UnaryOp::LogNot);
    case TokenKind::Tilde: return make_unary(UnaryOp::BitNot);
    case TokenKind::KwTry: return make_unary(UnaryOp::Try);
    case TokenKind::KwAwait: return make_unary(UnaryOp::Await);
    case TokenKind::KwBorrow: return make_unary(UnaryOp::Borrow);
    case TokenKind::KwInout: return make_unary(UnaryOp::Inout);
    case TokenKind::KwMove: return make_unary(UnaryOp::Move);

    case TokenKind::IntLiteral: {
      advance();
      Expr e;
      e.kind = ExprKind::IntLit;
      e.span = sp;
      if (!parse_uint64_literal(sm_.slice(sp), e.int_value)) {
        diags_.error("P0015", sp, "integer literal overflows 64-bit unsigned range");
        return kInvalidExpr;
      }
      return mod_.add_expr(std::move(e));
    }
    case TokenKind::FloatLiteral: {
      advance();
      std::string clean;
      for (char c : sm_.slice(sp)) {
        if (c != '_') clean.push_back(c);
      }
      Expr e;
      e.kind = ExprKind::FloatLit;
      e.span = sp;
      e.float_value = std::strtod(clean.c_str(), nullptr);
      return mod_.add_expr(std::move(e));
    }
    case TokenKind::KwTrue:
    case TokenKind::KwFalse: {
      advance();
      Expr e;
      e.kind = ExprKind::BoolLit;
      e.span = sp;
      e.bool_value = (tok.kind == TokenKind::KwTrue);
      return mod_.add_expr(std::move(e));
    }
    case TokenKind::KwNil: {
      advance();
      Expr e;
      e.kind = ExprKind::NilLit;
      e.span = sp;
      return mod_.add_expr(std::move(e));
    }
    case TokenKind::StringLiteral: {
      advance();
      Expr e;
      e.kind = ExprKind::StringLit;
      e.span = sp;
      e.string_index = tok.symbol;
      return mod_.add_expr(std::move(e));
    }
    case TokenKind::StringInterpPart: {
      std::vector<ExprId> parts;
      while (check(TokenKind::StringInterpPart)) {
        Token p = advance();
        Expr lit;
        lit.kind = ExprKind::StringLit;
        lit.span = p.span(file_id_);
        lit.string_index = p.symbol;
        parts.push_back(mod_.add_expr(std::move(lit)));
        ExprId sub = parse_expr();
        if (sub != kInvalidExpr) parts.push_back(sub);
      }
      if (check(TokenKind::StringLiteral)) {
        Token tail = advance();
        Expr lit;
        lit.kind = ExprKind::StringLit;
        lit.span = tail.span(file_id_);
        lit.string_index = tail.symbol;
        parts.push_back(mod_.add_expr(std::move(lit)));
      } else {
        diags_.error("P0015", peek().span(file_id_),
                     "unterminated interpolated string literal");
      }
      Expr interp;
      interp.kind = ExprKind::StringInterp;
      interp.span = SourceSpan{file_id_, sp.begin, peek().offset};
      interp.elements = std::move(parts);
      return mod_.add_expr(std::move(interp));
    }
    case TokenKind::Identifier: {
      advance();
      Expr e;
      e.kind = ExprKind::Ident;
      e.span = sp;
      e.ident = tok.symbol;
      return mod_.add_expr(std::move(e));
    }
    case TokenKind::KwSelf: {
      advance();
      Expr e;
      e.kind = ExprKind::Self;
      e.span = sp;
      return mod_.add_expr(std::move(e));
    }
    case TokenKind::KwSuper: {
      advance();
      Expr e;
      e.kind = ExprKind::Super;
      e.span = sp;
      return mod_.add_expr(std::move(e));
    }
    case TokenKind::LParen: {
      advance();
      ExprId first = parse_expr();
      if (match(TokenKind::Comma)) {
        Expr tup;
        tup.kind = ExprKind::TupleLit;
        tup.span = sp;
        if (first != kInvalidExpr) tup.elements.push_back(first);
        do {
          ExprId next = parse_expr();
          if (next != kInvalidExpr) tup.elements.push_back(next);
        } while (match(TokenKind::Comma));
        expect(TokenKind::RParen, "')'");
        tup.span.end = peek().offset;
        return mod_.add_expr(std::move(tup));
      }
      expect(TokenKind::RParen, "')'");
      return first;
    }
    case TokenKind::LBracket: {
      advance();
      Expr e;
      e.kind = ExprKind::ArrayLit;
      e.span = sp;
      if (!check(TokenKind::RBracket)) {
        do {
          ExprId elem = parse_expr();
          if (elem != kInvalidExpr) e.elements.push_back(elem);
        } while (match(TokenKind::Comma) && !check(TokenKind::RBracket));
      }
      expect(TokenKind::RBracket, "']'");
      e.span.end = peek().offset;
      return mod_.add_expr(std::move(e));
    }
    case TokenKind::LBrace: {
      advance();  // '{'
      Expr clos;
      clos.kind = ExprKind::Closure;
      clos.span = sp;
      if (match(TokenKind::LParen)) {
        if (!check(TokenKind::RParen)) {
          do {
            if (!check(TokenKind::Identifier)) {
              diags_.error("P0007", peek().span(file_id_), "expected closure parameter name");
              break;
            }
            clos.closure_param_names.push_back(advance().symbol);
            if (match(TokenKind::Colon)) {
              clos.closure_param_types.push_back(parse_type());
            } else {
              clos.closure_param_types.push_back(kInvalidTypeRef);
            }
          } while (match(TokenKind::Comma));
        }
        expect(TokenKind::RParen, "')'");
        if (match(TokenKind::Arrow)) {
          clos.closure_ret = parse_type();
        }
        expect(TokenKind::KwIn, "'in'");
      } else if (match(TokenKind::KwIn)) {
        // Zero-parameter closure: `{ in ... }`
      } else if (check(TokenKind::Identifier)) {
        // Look ahead to verify `ident (, ident)* in`
        size_t scan = 0;
        bool has_in = false;
        while (peek(scan).kind == TokenKind::Identifier) {
          ++scan;
          if (peek(scan).kind == TokenKind::Comma) {
            ++scan;
            continue;
          }
          if (peek(scan).kind == TokenKind::KwIn) {
            has_in = true;
          }
          break;
        }
        if (has_in) {
          do {
            clos.closure_param_names.push_back(advance().symbol);
            clos.closure_param_types.push_back(kInvalidTypeRef);
          } while (match(TokenKind::Comma));
          expect(TokenKind::KwIn, "'in'");
        }
      }
      Stmt blk;
      blk.kind = StmtKind::Block;
      blk.span = peek().span(file_id_);
      skip_semicolons();
      while (!check(TokenKind::RBrace) && !check(TokenKind::Eof)) {
        size_t before = pos_;
        StmtId st = parse_stmt();
        if (st != kInvalidStmt) {
          blk.stmts.push_back(st);
        } else {
          if (pos_ == before) advance();
          synchronize_stmt();
        }
        skip_semicolons();
      }
      expect(TokenKind::RBrace, "'}'");
      blk.span.end = peek().offset;
      clos.closure_body = mod_.add_stmt(std::move(blk));
      clos.span.end = peek().offset;
      return mod_.add_expr(std::move(clos));
    }
    default:
      diags_.error("P0016", sp,
                   std::string("expected expression, found '") +
                       std::string(token_kind_name(tok.kind)) + "'");
      return kInvalidExpr;
  }
}

ExprId Parser::parse_postfix(ExprId lhs) {
  while (lhs != kInvalidExpr) {
    if (!peek().has_leading_newline() && match(TokenKind::LParen)) {
      Expr call;
      call.kind = ExprKind::Call;
      call.span = mod_.exprs[lhs].span;
      call.lhs = lhs;
      if (!check(TokenKind::RParen)) {
        do {
          CallArg arg;
          arg.span = peek().span(file_id_);
          if (check(TokenKind::Identifier) && peek(1).kind == TokenKind::Colon) {
            arg.label = advance().symbol;
            advance();  // ':'
          }
          arg.value = parse_expr();
          call.call_args.push_back(arg);
        } while (match(TokenKind::Comma) && !check(TokenKind::RParen));
      }
      expect(TokenKind::RParen, "')'");
      call.span.end = peek().offset;
      lhs = mod_.add_expr(std::move(call));
    } else if (match(TokenKind::Dot)) {
      if (check(TokenKind::IntLiteral)) {
        Token idx_tok = advance();
        std::string_view raw = sm_.slice(idx_tok.span(file_id_));
        Expr m;
        m.kind = ExprKind::Member;
        m.span = SourceSpan{file_id_, mod_.exprs[lhs].span.begin, idx_tok.offset + idx_tok.length};
        m.lhs = lhs;
        m.ident = interner_.intern(raw);
        lhs = mod_.add_expr(std::move(m));
      } else if (!check(TokenKind::Identifier)) {
        diags_.error("P0017", peek().span(file_id_), "expected member name after '.'");
        return lhs;
      } else {
        Token mem = advance();
        Expr m;
        m.kind = ExprKind::Member;
        m.span = SourceSpan{file_id_, mod_.exprs[lhs].span.begin, mem.offset + mem.length};
        m.lhs = lhs;
        m.ident = mem.symbol;
        lhs = mod_.add_expr(std::move(m));
      }
    } else if (check(TokenKind::Question) && peek(1).kind == TokenKind::Dot) {
      advance();
      advance();
      if (!check(TokenKind::Identifier)) {
        diags_.error("P0017", peek().span(file_id_), "expected member name after '?.'");
        return lhs;
      }
      Token mem = advance();
      Expr m;
      m.kind = ExprKind::OptionalMember;
      m.span = SourceSpan{file_id_, mod_.exprs[lhs].span.begin, mem.offset + mem.length};
      m.lhs = lhs;
      m.ident = mem.symbol;
      lhs = mod_.add_expr(std::move(m));
    } else if (!peek().has_leading_newline() && match(TokenKind::LBracket)) {
      Expr idx;
      idx.kind = ExprKind::Index;
      idx.span = mod_.exprs[lhs].span;
      idx.lhs = lhs;
      idx.rhs = parse_expr();
      expect(TokenKind::RBracket, "']'");
      idx.span.end = peek().offset;
      lhs = mod_.add_expr(std::move(idx));
    } else {
      break;
    }
  }
  return lhs;
}

ExprId Parser::parse_expr(int min_bp) {
  DepthGuard dg(*this);
  if (!dg.ok) return kInvalidExpr;

  ExprId lhs = parse_postfix(parse_prefix());
  if (lhs == kInvalidExpr) return kInvalidExpr;

  while (true) {
    if (peek().has_leading_newline()) break;

    if (check(TokenKind::KwAs) && min_bp <= 24) {
      advance();
      TypeRefId target = parse_type();
      Expr cast;
      cast.kind = ExprKind::Cast;
      cast.span = SourceSpan{file_id_, mod_.exprs[lhs].span.begin, peek().offset};
      cast.lhs = lhs;
      cast.target_type = target;
      lhs = mod_.add_expr(std::move(cast));
      continue;
    }

    if (check(TokenKind::Question) && peek(1).kind != TokenKind::Dot && min_bp <= 1) {
      advance();  // '?'
      ExprId then_e = parse_expr(0);
      if (then_e == kInvalidExpr) return kInvalidExpr;
      expect(TokenKind::Colon, "':'");
      ExprId else_e = parse_expr(1);
      if (else_e == kInvalidExpr) return kInvalidExpr;
      Expr tern;
      tern.kind = ExprKind::Ternary;
      tern.span = SourceSpan{file_id_, mod_.exprs[lhs].span.begin,
                             mod_.exprs[else_e].span.end};
      tern.lhs = lhs;
      tern.rhs = then_e;
      tern.else_expr = else_e;
      lhs = mod_.add_expr(std::move(tern));
      continue;
    }

    int lbp = 0;
    int rbp = 0;
    BinaryOp bop = BinaryOp::Add;
    TokenKind op_tok = peek().kind;
    if (!infix_bp(op_tok, lbp, rbp, bop) || lbp < min_bp) break;

    SourceSpan op_span = advance().span(file_id_);
    ExprId rhs = parse_expr(rbp);
    if (rhs == kInvalidExpr) return kInvalidExpr;

    // Comparison operators are strictly non-associative (Section 2.7).
    if (is_comparison_op(op_tok) && !peek().has_leading_newline() &&
        is_comparison_op(peek().kind)) {
      diags_.error("P0018", peek().span(file_id_),
                   "chained comparison operators are not allowed; use '&&'");
    }

    Expr bin;
    bin.kind = ExprKind::Binary;
    bin.span = SourceSpan{file_id_, mod_.exprs[lhs].span.begin, mod_.exprs[rhs].span.end};
    bin.binary_op = bop;
    bin.lhs = lhs;
    bin.rhs = rhs;
    (void)op_span;
    lhs = mod_.add_expr(std::move(bin));
  }

  return lhs;
}

}  // namespace awl
