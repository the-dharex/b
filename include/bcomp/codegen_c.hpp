#pragma once
// bcomp/codegen_c.hpp: backend del transpilador C89 para B.

#include "codegen.hpp"

class CodegenC final : public ICodegen {
public:
    void set_output(std::FILE* f) noexcept override { out_ = f; }

    bool emit_program(StmtList* defs, Lexer* lex,
                      const CodegenOpts& opts) noexcept override;

private:
    // ── Ayudantes de emisiones ──────────────────────── ─────────────────────────
    void emit_header(const CodegenOpts& opts) noexcept;
    void emit_string_table(Lexer* lex) noexcept;
    void emit_forward_decls(StmtList* defs) noexcept;
    void emit_global(Node* node) noexcept;
    void emit_func(Node* node) noexcept;

    // ── Emisión de declaración ──────────────────────── ────────────────────────
    void emit_stmt(Node* node, int indent) noexcept;
    void emit_block(Node* node, int indent) noexcept;
    void emit_auto_decl(Node* node, int indent) noexcept;

    // ── Emisión de expresión ─────────────────────── ────────────────────────
    void emit_expr(Node* node, int prec = 0) noexcept;
    void emit_binary(Node* node, int prec) noexcept;
    void emit_assign(Node* node, int prec) noexcept;
    void emit_call(Node* node) noexcept;
    void emit_ident(Node* node) noexcept;

    // ── Utilidades ──────────────────────────── ─────────────────────────────
    void indent(int n) noexcept;
    void out(const char* s) noexcept;
    void outf(const char* fmt, ...) noexcept;

    // Devuelve la cadena del operador para una asignación compuesta en C
    [[nodiscard]] static const char* assign_op_str(TK op) noexcept;

    // Devuelve la precedencia de un nodo de expresión para el paréntesis.
    [[nodiscard]] static int expr_prec(Node* n) noexcept;

    // Nombre de la función B → nombre C (prefijo 'b_' para funciones/variables globales)
    [[nodiscard]] const char* c_name(const char* b_name) noexcept;
    char name_buf_[256] = {};

    // Registre un nombre local (auto var o param) para que emit_ident omita el prefijo
    void reg_local(const char* name) noexcept;
    void clear_locals() noexcept;
    [[nodiscard]] bool is_local(const char* name) const noexcept;

    const char* locals_[kMaxSymbols] = {};
    int         n_locals_  = 0;

    // ── Seguimiento de destino de llamada (para codegen externo correcto) ─────────────────────
    static constexpr int kMaxCallTargets = 256;
    const char* call_targets_[kMaxCallTargets] = {};
    int         n_call_targets_ = 0;
    void scan_call_targets(StmtList* defs) noexcept;
    void scan_call_targets_stmt(Node* n) noexcept;
    void scan_call_targets_expr(Node* n) noexcept;
    [[nodiscard]] bool is_call_target(const char* name) const noexcept;

    std::FILE* out_     = nullptr;
    bool       has_main_= false; // ¿El usuario definió main()?
    int        tmp_cnt_ = 0;     // contador para nombres de variables temporales
    int        lbl_cnt_ = 0;     // contador de etiquetas generadas
};
