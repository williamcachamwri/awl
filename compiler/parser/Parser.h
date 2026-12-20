#pragma once

#include <cstdint>
#include <vector>

#include "Ast.h"
#include "DiagnosticEngine.h"
#include "Lexer.h"

namespace awl {

constexpr uint32_t kMaxParseDepth = 256;

class Parser {
 public:
  Parser(const SourceManager &sm, FileId file_id, LexResult lex,
         StringInterner &interner, DiagnosticEngine &diags);

  ModuleAst parse_module();

 private:
  struct DepthGuard {
    Parser &p;
    bool ok;
    explicit DepthGuard(Parser &parser);
    ~DepthGuard();
  };

  const Token &peek(size_t ahead = 0) const;
  const Token &advance();
  bool check(TokenKind k) const { return peek().kind == k; }
  bool match(TokenKind k);
  bool expect(TokenKind k, const char *what);
  void skip_semicolons();
  void synchronize_decl();
  void synchronize_stmt();

  DeclId parse_top_level_decl();
  DeclId parse_import_decl();
  DeclId parse_func_decl(uint32_t flags, std::vector<Attribute> attrs,
                         SourceSpan start);
  DeclId parse_aggregate_decl(DeclKind kind, uint32_t flags,
                              std::vector<Attribute> attrs, SourceSpan start);
  DeclId parse_enum_decl(uint32_t flags, std::vector<Attribute> attrs,
                         SourceSpan start);
  DeclId parse_field_decl(uint32_t flags, std::vector<Attribute> attrs,
                          SourceSpan start);
  DeclId parse_typealias_decl(uint32_t flags, std::vector<Attribute> attrs,
                              SourceSpan start);
  std::vector<GenericParam> parse_generic_params();
  std::vector<Param> parse_param_list();

  TypeRefId parse_type();
  StmtId parse_block();
  StmtId parse_stmt();
  StmtId parse_var_stmt(bool is_weak = false);
  StmtId parse_if_stmt();
  StmtId parse_guard_stmt();
  StmtId parse_while_stmt();
  StmtId parse_repeat_stmt();
  StmtId parse_for_stmt();
  StmtId parse_switch_stmt();
  StmtId parse_do_catch_stmt();
  StmtId parse_return_stmt();

  ExprId parse_expr(int min_bp = 1);
  ExprId parse_prefix();
  ExprId parse_postfix(ExprId lhs);

  static bool is_comparison_op(TokenKind k);
  static bool is_assign_op(TokenKind k, AssignOp &out);
  static bool infix_bp(TokenKind k, int &lbp, int &rbp, BinaryOp &op);

  const SourceManager &sm_;
  FileId file_id_;
  std::vector<Token> tokens_;
  StringInterner &interner_;
  DiagnosticEngine &diags_;
  ModuleAst mod_;
  size_t pos_ = 0;
  uint32_t depth_ = 0;
};

}  // namespace awl
