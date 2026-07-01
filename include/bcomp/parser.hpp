#pragma once
// bcomp/parser.hpp — Pratt + analizador de descenso recursivo para B.

#include "lexer.hpp"
#include "ast.hpp"
#include "arena.hpp"
#include "diagnostics.hpp"

class Parser {
public:
    void init(Lexer* lex, Arena* arena) noexcept;

    // Analizar la unidad de traducción completa -> lista de definiciones de nivel superior.
    // Devuelve el encabezado de una StmtList de nodos FuncDef/GlobalVar/GlobalVec.
    [[nodiscard]] StmtList* parse_program() noexcept;

private:
    // ── Nivel superior ──────────────────────────── ─────────────────────────────
    Node* parse_definition() noexcept;
    Node* parse_func_def(const char* name, uint32_t line) noexcept;
    Node* parse_global_var(const char* name, uint32_t line) noexcept;
    Node* parse_global_vec(const char* name, uint32_t line) noexcept;

    // ── Declaraciones ──────────────────────────── ────────────────────────────
    Node* parse_stmt() noexcept;
    Node* parse_block() noexcept;
    Node* parse_auto_decl() noexcept;
    Node* parse_extrn_decl() noexcept;
    Node* parse_if_stmt() noexcept;
    Node* parse_while_stmt() noexcept;
    Node* parse_for_stmt() noexcept;
    Node* parse_switch_stmt() noexcept;
    Node* parse_case_stmt() noexcept;
    Node* parse_goto_stmt() noexcept;
    Node* parse_return_stmt() noexcept;

    // ── Expresiones (analizador Pratt) ──────────────────── ────────────────────
    Node* parse_expr(int min_bp = 0) noexcept;
    Node* parse_nud() noexcept;   // prefijo / atom
    Node* parse_led(Node* left, int min_bp) noexcept; // infija/postfija

    // Tablas de potencia vinculantes
    [[nodiscard]] static int  lbp(TK t) noexcept;  // poder vinculante izquierdo
    [[nodiscard]] static bool is_right_assoc(TK t) noexcept;

    // ── Ayudantes ───────────────────────────── ──────────────────────────────
    IvalList*  parse_ival_list() noexcept;
    bword_t    parse_constant() noexcept; // entero / carácter literal
    ArgList*   parse_arg_list() noexcept;
    ParamList* parse_param_list() noexcept;

    // Constructores de nodos (asignación de arena + inicio de campo)
    Node* make(NK kind, uint32_t line) noexcept;

    TK   peek_kind() const noexcept { return lex_->peek().kind; }
    bool at(TK k)   const noexcept { return peek_kind() == k; }
    bool at_eof()   const noexcept { return peek_kind() == TK::Eof; }

    Token consume() noexcept { return lex_->advance(); }
    bool  eat(TK k) noexcept { return lex_->eat(k); }
    bool  expect(TK k) noexcept { return lex_->expect(k); }

    Lexer*  lex_   = nullptr;
    Arena*  arena_ = nullptr;
};
