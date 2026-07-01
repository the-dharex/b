#pragma once
// bcomp/optimizer.hpp: pases de optimización AST para el compilador B.

#include "ast.hpp"
#include "arena.hpp"
#include <cstdint>

// ── Nivel de optimización ──────────────────────────── ────────────────────────────
enum class OptLevel : uint8_t {
    O0 = 0,   // sin optimización
    O1 = 1,   // plegado constante + simplificación algebraica + eliminación de código muerto
    O2 = 2,   // O1 + reducción de fuerza + propagación constante
    O3 = 3,   // O2 + sugerencias agresivas en línea + anotación de llamada de cola
};

class Optimizer {
public:
    void init(Arena* arena, OptLevel level = OptLevel::O2) noexcept;

    // Punto de entrada: optimizar todo el programa in situ, devolver una raíz posiblemente nueva
    StmtList* optimize_program(StmtList* prog) noexcept;

    // Estadísticas
    struct Stats {
        uint32_t folds;          // expresiones constantes dobladas
        uint32_t algebraic;      // simplificaciones algebraicas
        uint32_t strength;       // reducciones de fuerza
        uint32_t dead_branches;  // muerto si/mientras las ramas eliminadas
        uint32_t dead_stmts;     // declaraciones muertas eliminadas
        uint32_t propagations;   // propagaciones constantes
    };
    [[nodiscard]] const Stats& stats() const noexcept { return stats_; }

private:
    // ── Pasar corredores ──────────────────────────── ─────────────────────────────
    Node*     opt_node(Node* n) noexcept;
    Node*     opt_expr(Node* n) noexcept;
    Node*     opt_stmt(Node* n) noexcept;
    StmtList* opt_block_stmts(StmtList* sl) noexcept;

    // ── Evaluación constante ───────────────────────── ──────────────────────────
    // Devuelve verdadero si el nodo es una constante entera en tiempo de compilación (llena *val)
    static bool is_const(Node* n, bword_t* val) noexcept;
    // Crea un nodo IntLit con el valor dado
    Node*       make_int(bword_t val, uint32_t line) noexcept;
    // Hacer una operación no operativa (centinela expr_stmt nula)
    Node*       make_nop(uint32_t line) noexcept;

    // ── Pases específicos ─────────────────────────── ────────────────────────────
    Node* fold_binary(Node* n) noexcept;
    Node* fold_unary(Node* n) noexcept;
    Node* simplify_algebraic(Node* n) noexcept;
    Node* strength_reduce(Node* n) noexcept;
    Node* elim_dead_branch(Node* n) noexcept;
    Node* elim_dead_while(Node* n) noexcept;

    // ── Estado de propagación constante ────────────────────── ──────────────────────
    // Realizamos un seguimiento de una pequeña tabla plana de nombre → valor para auto vars constante comprobada
    static constexpr int kMaxConst = 64;
    struct ConstEntry { const char* name; bword_t val; bool valid; };
    ConstEntry const_env_[kMaxConst] = {};
    int        const_env_size_       = 0;

    void   cp_enter_scope() noexcept;   // marcador de empuje
    void   cp_exit_scope()  noexcept;   // pop al marcador
    void   cp_set(const char* name, bword_t val) noexcept;
    void   cp_kill(const char* name) noexcept;   // invalidar en la asignación
    bool   cp_get(const char* name, bword_t* out) const noexcept;
    void   cp_kill_all() noexcept;      // en ir a / llamada indirecta

    // ── Utilidades ────────────────────────────── ───────────────────────────────
    // Verdadero si expr no tiene efectos secundarios (es seguro eliminarlo)
    static bool is_pure(Node* n) noexcept;
    // Verdadero si n contiene algún goto o etiqueta (evita la eliminación de bloques con código inactivo)
    static bool has_goto(Node* n) noexcept;

    Arena*   arena_ = nullptr;
    OptLevel level_ = OptLevel::O2;
    Stats    stats_ = {};
};
