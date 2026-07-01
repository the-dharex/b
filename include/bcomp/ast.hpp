#pragma once
// bcomp/ast.hpp: definiciones de nodos AST. Unión etiquetada, asignada a la arena.

#include <cstdint>
#include <string_view>
#include "config.hpp"

struct Node; // adelante

// ── Tipos de nodos ─────────────────────────────── ────────────────────────────────
enum class NK : uint8_t {
    // Literales
    IntLit,     // constante entera
    CharLit,    // constante de carácter (empaquetada bword_t)
    StrLit,     // literal de cadena → índice en la tabla de cadenas

    // Primario
    Ident,      // referencia de variable/función

    // Expresiones
    Unary,      // encendido, operando
    Binary,     // arriba, izquierda, derecha
    Ternary,    // cond? entonces_: más_
    Assign,     // lhs =op rhs (op = TK::Eq .. TK::EqGtGt)
    Call,       // func(argumentos...)
    Index,      // base[idx]
    PreInc,     // ++x
    PreDec,     // --desconocido
    PostInc,    // x++
    PostDec,    // desconocido--
    Deref,      // *x (unario *)
    AddrOf,     // &x (unario &)
    Negate,     // -desconocido
    Not,        // !incógnito
    Compl,      // ~x

    // Declaraciones
    Block,      // {stmts...}
    ExprStmt,   // expr;
    AutoDecl,   // nombre automático [tamaño] [ival], ...
    ExtrnDecl,  // nombre externo, ...
    IfStmt,     // si (cond) entonces [si no]
    WhileStmt,  // mientras (cond) cuerpo
    ForStmt,    // para (init;cond;paso) cuerpo
    SwitchStmt, // cuerpo del interruptor (expr)
    CaseStmt,   // expresión de caso: stmt
    DefaultStmt,// predeterminado: stmt
    GotoStmt,   // ir a expr;
    ReturnStmt, // devolver [expr];
    BreakStmt,  // mameluco;
    Label,      // nombre: stmt

    // Definiciones de nivel superior
    FuncDef,    // nombre (parámetros) cuerpo
    GlobalVar,  // nombre ival;
    GlobalVec,  // nombre[tamaño] ivals;
};

// ── Etiqueta de operador reutilizada de TK para nodos binarios/unarios ───────────────────────
#include "token.hpp"

// ── Nodo de lista de argumentos (lista vinculada) ──────────────────── ─────────────────────
struct ArgList {
    Node*    expr;
    ArgList* next;
};

// ── Artículo de declaración de variable automática ───────────────────── ──────────────────────
struct AutoItem {
    const char* name;
    int         vec_size;    // -1 = escalar
    bword_t     ival;
    AutoItem*   next;
};

// ── Lista de valores del inicializador (para definiciones globales) ─────────────────────────────────
struct IvalList {
    bword_t   val;
    bool      is_name;
    const char* name;
    IvalList* next;
};

// ── Lista vinculada de declaraciones de nodo ──────────────────────── ────────────────────────
struct StmtList {
    Node*     stmt;
    StmtList* next;
};

// ── Lista de parámetros ──────────────────────────────── ────────────────────────────────
struct ParamList {
    const char* name;
    ParamList*  next;
};

// ── Nodo AST principal ────────────────────────────── ───────────────────────────────
struct Node {
    NK       kind;
    uint32_t line;

    union {
        // IntLit / CharLit
        bword_t ival;

        // StrLit
        struct { uint32_t str_idx; } str;

        // Identificador / Etiqueta / GotoStmt
        struct { const char* name; } ident;

        // Binario / Asignar
        struct { TK op; Node* lhs; Node* rhs; } binary;

        // Unario (Negar, No, Compl, Deref, AddrOf, PreInc, PreDec, PostInc, PostDec)
        struct { TK op; Node* operand; } unary;

        // Ternario
        struct { Node* cond; Node* then_; Node* else_; } ternary;

        // Llamar
        struct { Node* func; ArgList* args; int n_args; } call;

        // Índice
        struct { Node* base; Node* idx; } index;

        // Bloquear
        struct { StmtList* stmts; } block;

        // ExprStmt
        struct { Node* expr; } expr_stmt;

        // AutoDecl
        struct { AutoItem* items; } auto_decl;

        // ExtrnDecl
        struct { const char** names; int count; } extrn_decl;

        // sistema
        struct { Node* cond; Node* then_; Node* else_; } if_stmt;

        // MientrasStmt
        struct { Node* cond; Node* body; } while_stmt;

        // ParaStmt
        struct { Node* init; Node* cond; Node* step; Node* body; } for_stmt;

        // interruptorstmt
        struct { Node* expr; Node* body; } switch_stmt;

        // CasoStmt
        struct { bword_t val; Node* stmt; } case_stmt;

        // stmtpredeterminado
        struct { Node* stmt; } default_stmt;

        // DevoluciónStmt
        struct { Node* expr; } return_stmt; // expr puede ser nulo

        // BreakStmt — sin datos

        // Ir a Stmt
        struct { const char* name; Node* expr; } goto_stmt;
        // nombre! = nullptr → simple "ir a etiqueta;"
        // expr != nullptr → calculado "goto *expr;" (extensión GCC)

        // Etiqueta
        struct { const char* name; Node* stmt; } label;

        // FunciónDef
        struct {
            const char* name;
            ParamList*  params;
            int         n_params;
            Node*       body;
        } func_def;

        // VarGlobal
        struct {
            const char* name;
            IvalList*   ivals;
        } global_var;

        // GlobalVec
        struct {
            const char* name;
            int         size;    // tamaño declarado (-1 = sin especificar)
            IvalList*   ivals;
        } global_vec;
    };
};
