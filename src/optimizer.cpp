// bcomp/optimizer.cpp: pases de optimización AST.

#include "bcomp/optimizer.hpp"
#include "bcomp/diagnostics.hpp"
#include <cstring>
#include <cstdlib>  // laboratorios

// ── init ─────────────────────────────────── ───────────────────────────────────
void Optimizer::init(Arena* arena, OptLevel level) noexcept {
    arena_ = arena;
    level_ = level;
}

// ── make_int ─────────────────────────────── ───────────────────────────────
Node* Optimizer::make_int(bword_t val, uint32_t line) noexcept {
    Node* n  = arena_->alloc<Node>();
    n->kind  = NK::IntLit;
    n->line  = line;
    n->ival  = val;
    return n;
}

Node* Optimizer::make_nop(uint32_t line) noexcept {
    Node* n           = arena_->alloc<Node>();
    n->kind           = NK::ExprStmt;
    n->line           = line;
    n->expr_stmt.expr = nullptr;
    return n;
}

// ── is_const: evalúa un nodo a una constante de tiempo de compilación si es posible ─────────
bool Optimizer::is_const(Node* n, bword_t* val) noexcept {
    if (!n) return false;
    if (n->kind == NK::IntLit || n->kind == NK::CharLit) {
        *val = n->ival;
        return true;
    }
    return false;
}

// ── is_pure — verdadero si la expresión no tiene efectos secundarios observables ───────────────
bool Optimizer::is_pure(Node* n) noexcept {
    if (!n) return true;
    switch (n->kind) {
        case NK::IntLit:
        case NK::CharLit:
        case NK::StrLit:
        case NK::Ident:
            return true;
        case NK::Binary:
            return is_pure(n->binary.lhs) && is_pure(n->binary.rhs);
        case NK::Unary:
        case NK::Negate:
        case NK::Not:
        case NK::Compl:
            return is_pure(n->unary.operand);
        case NK::Ternary:
            return is_pure(n->ternary.cond) &&
                   is_pure(n->ternary.then_) &&
                   is_pure(n->ternary.else_);
        case NK::Index:
            // Lectura de matriz: podría fallar, no puro para propósitos de eliminación
            return false;
        case NK::Deref:
        case NK::AddrOf:
            return false;
        default:
            return false;
    }
}

// ── has_goto — verdadero si el subárbol contiene un goto o una etiqueta ──────────────────────
bool Optimizer::has_goto(Node* n) noexcept {
    if (!n) return false;
    switch (n->kind) {
        case NK::GotoStmt:
        case NK::Label:
            return true;
        case NK::Block: {
            for (StmtList* sl = n->block.stmts; sl; sl = sl->next)
                if (has_goto(sl->stmt)) return true;
            return false;
        }
        case NK::IfStmt:
            return has_goto(n->if_stmt.then_) || has_goto(n->if_stmt.else_);
        case NK::WhileStmt:
            return has_goto(n->while_stmt.body);
        case NK::ForStmt:
            return has_goto(n->for_stmt.body);
        case NK::SwitchStmt:
            return has_goto(n->switch_stmt.body);
        default:
            return false;
    }
}

// ── fold_binary — plegado constante para operaciones binarias ──────────────────────
Node* Optimizer::fold_binary(Node* n) noexcept {
    bword_t lv = 0, rv = 0;
    if (!is_const(n->binary.lhs, &lv) || !is_const(n->binary.rhs, &rv))
        return n; // no completamente constante

    bword_t result = 0;
    bool    ok     = true;

    switch (n->binary.op) {
        case TK::Plus:     result = lv + rv;               break;
        case TK::Minus:    result = lv - rv;               break;
        case TK::Star:     result = lv * rv;               break;
        case TK::Slash:
            if (rv == 0) { ok = false; break; } // div por cero: dejar como está
            result = lv / rv;
            break;
        case TK::Percent:
            if (rv == 0) { ok = false; break; }
            result = lv % rv;
            break;
        case TK::Amp:      result = lv & rv;               break;
        case TK::Pipe:     result = lv | rv;               break;
        case TK::Caret:    result = lv ^ rv;               break;
        case TK::LtLt:
            if (rv >= 0 && rv < (bword_t)(sizeof(bword_t)*8))
                result = (bword_t)((ubword_t)lv << (int)rv);
            else { ok = false; }
            break;
        case TK::GtGt:
            if (rv >= 0 && rv < (bword_t)(sizeof(bword_t)*8))
                result = lv >> (int)rv; // desplazamiento aritmético
            else { ok = false; }
            break;
        case TK::Lt:       result = (lv <  rv) ? 1 : 0;   break;
        case TK::Gt:       result = (lv >  rv) ? 1 : 0;   break;
        case TK::LtEq:     result = (lv <= rv) ? 1 : 0;   break;
        case TK::GtEq:     result = (lv >= rv) ? 1 : 0;   break;
        case TK::EqEq:     result = (lv == rv) ? 1 : 0;   break;
        case TK::BangEq:   result = (lv != rv) ? 1 : 0;   break;
        case TK::AmpAmp:   result = (lv && rv) ? 1 : 0;   break;
        case TK::PipePipe: result = (lv || rv) ? 1 : 0;   break;
        default:           ok = false;                      break;
    }

    if (!ok) return n;
    ++stats_.folds;
    return make_int(result, n->line);
}

// ── fold_unary — plegado constante para operaciones unarias ───────────────────────
Node* Optimizer::fold_unary(Node* n) noexcept {
    bword_t v = 0;
    if (!is_const(n->unary.operand, &v)) return n;

    bword_t result = 0;
    switch (n->kind) {
        case NK::Negate: result = -v;   break;
        case NK::Not:    result = !v;   break;
        case NK::Compl:  result = ~v;   break;
        default:         return n;
    }
    ++stats_.folds;
    return make_int(result, n->line);
}

// ── simplify_algebraic - identidades que se mantienen simbólicamente ────────────────────
// Se llama después de que los hijos hayan sido optimizados.
Node* Optimizer::simplify_algebraic(Node* n) noexcept {
    if (n->kind != NK::Binary) return n;

    Node*   lhs = n->binary.lhs;
    Node*   rhs = n->binary.rhs;
    bword_t lv  = 0, rv = 0;
    bool    lc  = is_const(lhs, &lv);
    bool    rc  = is_const(rhs, &rv);

    auto replace = [&](Node* r) noexcept -> Node* {
        ++stats_.algebraic;
        return r;
    };

    switch (n->binary.op) {
        // x + 0 = x, 0 + x = x
        case TK::Plus:
            if (rc && rv == 0 && is_pure(lhs)) return replace(lhs);
            if (lc && lv == 0 && is_pure(rhs)) return replace(rhs);
            break;
        // x - 0 = x
        case TK::Minus:
            if (rc && rv == 0 && is_pure(lhs)) return replace(lhs);
            // 0 - x = -x
            if (lc && lv == 0 && is_pure(rhs)) {
                Node* neg   = arena_->alloc<Node>();
                neg->kind   = NK::Negate;
                neg->line   = n->line;
                neg->unary.operand = rhs;
                ++stats_.algebraic;
                return neg;
            }
            break;
        // x * 1 = x, 1 * x = x
        case TK::Star:
            if (rc && rv == 1 && is_pure(lhs)) return replace(lhs);
            if (lc && lv == 1 && is_pure(rhs)) return replace(rhs);
            // x * 0 = 0, 0 * x = 0 (solo si es puro)
            if (rc && rv == 0 && is_pure(lhs)) return replace(make_int(0, n->line));
            if (lc && lv == 0 && is_pure(rhs)) return replace(make_int(0, n->line));
            break;
        // x / 1 = x
        case TK::Slash:
            if (rc && rv == 1 && is_pure(lhs)) return replace(lhs);
            break;
        // x % 1 = 0 (si es puro)
        case TK::Percent:
            if (rc && rv == 1 && is_pure(lhs)) return replace(make_int(0, n->line));
            break;
        // x | 0 = x, 0 | x = x
        case TK::Pipe:
            if (rc && rv == 0 && is_pure(lhs)) return replace(lhs);
            if (lc && lv == 0 && is_pure(rhs)) return replace(rhs);
            // x | ~0 = ~0 (todos unos)
            if (rc && rv == (bword_t)~(bword_t)0 && is_pure(lhs))
                return replace(make_int(~(bword_t)0, n->line));
            if (lc && lv == (bword_t)~(bword_t)0 && is_pure(rhs))
                return replace(make_int(~(bword_t)0, n->line));
            break;
        // x y 0 = 0, 0 y x = 0
        case TK::Amp:
            if (rc && rv == 0 && is_pure(lhs)) return replace(make_int(0, n->line));
            if (lc && lv == 0 && is_pure(rhs)) return replace(make_int(0, n->line));
            // x y ~0 = x, ~0 y x = x
            if (rc && rv == (bword_t)~(bword_t)0 && is_pure(lhs)) return replace(lhs);
            if (lc && lv == (bword_t)~(bword_t)0 && is_pure(rhs)) return replace(rhs);
            break;
        // x ^ 0 = x, 0 ^ x = x
        case TK::Caret:
            if (rc && rv == 0 && is_pure(lhs)) return replace(lhs);
            if (lc && lv == 0 && is_pure(rhs)) return replace(rhs);
            break;
        // x << 0 = x, x >> 0 = x
        case TK::LtLt:
        case TK::GtGt:
            if (rc && rv == 0 && is_pure(lhs)) return replace(lhs);
            // 0 << norte = 0, 0 >> norte = 0
            if (lc && lv == 0 && is_pure(rhs)) return replace(make_int(0, n->line));
            break;
        // x == x => 1 (si es puro), x != x => 0
        case TK::EqEq:
            if (is_pure(lhs) && is_pure(rhs) && lc && rc)
                return replace(make_int(lv == rv ? 1 : 0, n->line));
            break;
        case TK::BangEq:
            if (is_pure(lhs) && is_pure(rhs) && lc && rc)
                return replace(make_int(lv != rv ? 1 : 0, n->line));
            break;
        // x && 0 = 0 (solo si lhs es puro)
        case TK::AmpAmp:
            if (rc && rv == 0 && is_pure(lhs)) return replace(make_int(0, n->line));
            if (rc && rv != 0 && is_pure(rhs)) return replace(lhs); // x && 1 = x
            if (lc && lv == 0)                 return replace(make_int(0, n->line));
            break;
        // x || 1 = 1 (solo si es puro)
        case TK::PipePipe:
            if (rc && rv != 0 && is_pure(lhs)) return replace(make_int(1, n->line));
            if (rc && rv == 0 && is_pure(rhs)) return replace(lhs); // x || 0 = x
            if (lc && lv != 0)                 return replace(make_int(1, n->line));
            break;
        default:
            break;
    }
    return n;
}

// ── Strength_reduce — reemplazar operaciones costosas por otras más baratas ─────────────────
// Sólo se aplica en O2+
Node* Optimizer::strength_reduce(Node* n) noexcept {
    if (n->kind != NK::Binary) return n;

    Node*   lhs = n->binary.lhs;
    Node*   rhs = n->binary.rhs;
    bword_t rv  = 0, lv = 0;
    bool    rc  = is_const(rhs, &rv);
    bool    lc  = is_const(lhs, &lv);

    auto shift_node = [&](Node* base, int bits, TK shiftop) noexcept -> Node* {
        Node* s = arena_->alloc<Node>();
        s->kind = NK::Binary;
        s->line = n->line;
        s->binary.op  = shiftop;
        s->binary.lhs = base;
        s->binary.rhs = make_int(bits, n->line);
        ++stats_.strength;
        return s;
    };
    auto add_node = [&](Node* a, Node* b) noexcept -> Node* {
        Node* s = arena_->alloc<Node>();
        s->kind = NK::Binary;
        s->line = n->line;
        s->binary.op  = TK::Plus;
        s->binary.lhs = a;
        s->binary.rhs = b;
        return s;
    };

    // mul/div por potencia de dos -> cambio
    auto is_pow2 = [](bword_t v) noexcept -> int {
        if (v <= 0) return -1;
        if ((v & (v-1)) != 0) return -1;
        int bits = 0;
        ubword_t uv = (ubword_t)v;
        while ((uv >>= 1)) ++bits;
        return bits;
    };

    switch (n->binary.op) {
        case TK::Star: {
            // x * 2^k -> x << k
            if (rc) {
                int k = is_pow2(rv);
                if (k >= 1) return shift_node(lhs, k, TK::LtLt);
            }
            if (lc) {
                int k = is_pow2(lv);
                if (k >= 1) return shift_node(rhs, k, TK::LtLt);
            }
            // x * 3 -> (x << 1) + x
            if (rc && rv == 3 && is_pure(lhs)) {
                ++stats_.strength;
                Node* doubled = shift_node(lhs, 1, TK::LtLt);
                return add_node(doubled, lhs);
            }
            break;
        }
        case TK::Slash: {
            // x / 2^k -> x >> k (solo para cambios positivos; la división con signo necesita atención)
            if (rc && (int)level_ >= (int)OptLevel::O3) {
                int k = is_pow2(rv);
                if (k >= 1) return shift_node(lhs, k, TK::GtGt);
            }
            break;
        }
        case TK::Percent: {
            // x % 2^k -> x & (2^k - 1) — sólo para divisores positivos conocidos en O3
            if (rc && (int)level_ >= (int)OptLevel::O3) {
                int k = is_pow2(rv);
                if (k >= 1) {
                    Node* mask = arena_->alloc<Node>();
                    mask->kind = NK::Binary;
                    mask->line = n->line;
                    mask->binary.op  = TK::Amp;
                    mask->binary.lhs = lhs;
                    mask->binary.rhs = make_int(rv - 1, n->line);
                    ++stats_.strength;
                    return mask;
                }
            }
            break;
        }
        default:
            break;
    }
    return n;
}

// ── elim_dead_branch — if(const){...} -> body o si no ─────────────────────────
Node* Optimizer::elim_dead_branch(Node* n) noexcept {
    if (n->kind != NK::IfStmt) return n;
    bword_t cv = 0;
    if (!is_const(n->if_stmt.cond, &cv)) return n;
    if (has_goto(n)) return n; // etiquetas en el interior: no es seguro quitarlas

    ++stats_.dead_branches;
    if (cv != 0) {
        // La condición siempre es verdadera: mantener entonces_, soltar otra cosa_
        return n->if_stmt.then_ ? n->if_stmt.then_ : make_nop(n->line);
    } else {
        // La condición siempre es falsa: mantener else_ (puede ser nulo -> nop)
        return n->if_stmt.else_ ? n->if_stmt.else_ : make_nop(n->line);
    }
}

// ── elim_dead_ while — mientras(0){...} -> nada ────────────────────────────────
Node* Optimizer::elim_dead_while(Node* n) noexcept {
    if (n->kind != NK::WhileStmt) return n;
    bword_t cv = 0;
    if (!is_const(n->while_stmt.cond, &cv)) return n;
    if (cv != 0) return n; // while(1) es un bucle infinito, mantenlo
    if (has_goto(n->while_stmt.body)) return n;

    ++stats_.dead_branches;
    return make_nop(n->line);
}

// ── cp_enter_scope ─────────────────────── ───────────────────────
void Optimizer::cp_enter_scope() noexcept {
    // empujar un centinela (nombre == nullptr)
    if (const_env_size_ < kMaxConst) {
        const_env_[const_env_size_++] = {nullptr, 0, false};
    }
}

void Optimizer::cp_exit_scope() noexcept {
    // volver al último centinela
    while (const_env_size_ > 0) {
        --const_env_size_;
        if (const_env_[const_env_size_].name == nullptr) break;
    }
}

void Optimizer::cp_set(const char* name, bword_t val) noexcept {
    // Actualizar si ya está presente en el alcance actual (después del último centinela)
    int start = const_env_size_ - 1;
    while (start >= 0 && const_env_[start].name != nullptr) {
        if (std::strcmp(const_env_[start].name, name) == 0) {
            const_env_[start].val   = val;
            const_env_[start].valid = true;
            return;
        }
        --start;
    }
    if (const_env_size_ < kMaxConst) {
        const_env_[const_env_size_++] = {name, val, true};
    }
}

void Optimizer::cp_kill(const char* name) noexcept {
    for (int i = 0; i < const_env_size_; ++i) {
        if (const_env_[i].name && std::strcmp(const_env_[i].name, name) == 0) {
            const_env_[i].valid = false;
        }
    }
}

bool Optimizer::cp_get(const char* name, bword_t* out) const noexcept {
    // Escaneo lineal desde arriba: victorias vinculantes más recientes
    for (int i = const_env_size_ - 1; i >= 0; --i) {
        if (const_env_[i].name && std::strcmp(const_env_[i].name, name) == 0) {
            if (const_env_[i].valid) { *out = const_env_[i].val; return true; }
            return false; // fue asesinado
        }
    }
    return false;
}

void Optimizer::cp_kill_all() noexcept {
    for (int i = 0; i < const_env_size_; ++i)
        const_env_[i].valid = false;
}

// ── opt_expr — optimiza un solo nodo de expresión ──────────────────────────────
Node* Optimizer::opt_expr(Node* n) noexcept {
    if (!n || (int)level_ == (int)OptLevel::O0) return n;

    switch (n->kind) {
        // Recurrir a binario
        case NK::Binary: {
            n->binary.lhs = opt_expr(n->binary.lhs);
            n->binary.rhs = opt_expr(n->binary.rhs);
            // plegado constante
            if ((int)level_ >= (int)OptLevel::O1) n = fold_binary(n);
            if (n->kind != NK::Binary) return n;
            // algebraico
            if ((int)level_ >= (int)OptLevel::O1) n = simplify_algebraic(n);
            if (n->kind != NK::Binary) return n;
            // reducción de fuerza
            if ((int)level_ >= (int)OptLevel::O2) n = strength_reduce(n);
            return n;
        }
        // Recurrir a unario
        case NK::Negate:
        case NK::Not:
        case NK::Compl: {
            n->unary.operand = opt_expr(n->unary.operand);
            if ((int)level_ >= (int)OptLevel::O1) n = fold_unary(n);
            return n;
        }
        // Doble negación: !!x (normalización booleana)
        // Nota: NK::No se almacena en unary.operand
        // Ternario
        case NK::Ternary: {
            n->ternary.cond  = opt_expr(n->ternary.cond);
            n->ternary.then_ = opt_expr(n->ternary.then_);
            n->ternary.else_ = opt_expr(n->ternary.else_);
            // si cond es constante, colapsa
            bword_t cv = 0;
            if ((int)level_ >= (int)OptLevel::O1 && is_const(n->ternary.cond, &cv)) {
                ++stats_.dead_branches;
                return cv ? n->ternary.then_ : n->ternary.else_;
            }
            return n;
        }
        // El LHS debe seguir siendo un valor l (Ident/Index/Deref).
        case NK::Assign: {
            // Primero elimine la variable lhs de la tabla CP para que rhs no vea el valor obsoleto
            if (n->binary.lhs && n->binary.lhs->kind == NK::Ident)
                cp_kill(n->binary.lhs->ident.name);

            // Optimizar rhs como valor
            n->binary.rhs = opt_expr(n->binary.rhs);

            // Optimice las subexpresiones lhs (índices, base de puntero) pero NO el valor l en sí
            if (n->binary.lhs) {
                if (n->binary.lhs->kind == NK::Index) {
                    n->binary.lhs->index.idx  = opt_expr(n->binary.lhs->index.idx);
                    // la base sigue siendo un valor l, déjela como está
                } else if (n->binary.lhs->kind == NK::Deref) {
                    n->binary.lhs->unary.operand = opt_expr(n->binary.lhs->unary.operand);
                }
            }

            // Actualizar la tabla CP: si lhs es un identificador simple y rhs ahora es constante, realice un seguimiento
            if ((int)level_ >= (int)OptLevel::O2 &&
                n->binary.op == TK::Eq &&
                n->binary.lhs && n->binary.lhs->kind == NK::Ident) {
                bword_t rv = 0;
                if (is_const(n->binary.rhs, &rv))
                    cp_set(n->binary.lhs->ident.name, rv);
                // else: ya matado arriba
            }
            return n;
        }
        // Identificador: sustituye el valor constante conocido
        case NK::Ident: {
            if ((int)level_ >= (int)OptLevel::O2) {
                bword_t v = 0;
                if (cp_get(n->ident.name, &v)) {
                    ++stats_.propagations;
                    return make_int(v, n->line);
                }
            }
            return n;
        }
        // Llamada: elimina todas las constantes locales (efectos secundarios desconocidos)
        case NK::Call: {
            if (n->call.func) n->call.func = opt_expr(n->call.func);
            for (ArgList* a = n->call.args; a; a = a->next)
                a->expr = opt_expr(a->expr);
            cp_kill_all();
            return n;
        }
        // Index, Deref, AddrOf: recursivo, sin pliegue
        case NK::Index:
            n->index.base = opt_expr(n->index.base);
            n->index.idx  = opt_expr(n->index.idx);
            return n;
        case NK::Deref:
        case NK::AddrOf:
            // El operando es una expresión de valor aquí (ptr para desreferenciar/dirección de)
            n->unary.operand = opt_expr(n->unary.operand);
            return n;

        case NK::PreInc:
        case NK::PreDec:
        case NK::PostInc:
        case NK::PostDec:
            // Sólo recurra a subexpresiones si el operando es un índice (base[i]).
            if (n->unary.operand) {
                if (n->unary.operand->kind == NK::Index)
                    n->unary.operand->index.idx = opt_expr(n->unary.operand->index.idx);
                // Elimine la variable de la tabla CP (su valor cambia después de inc/dec)
                if (n->unary.operand->kind == NK::Ident)
                    cp_kill(n->unary.operand->ident.name);
            }
            return n;
        default:
            return n;
    }
}

// ── opt_stmt - optimizar una declaración ───────────────────── ──────────────────────
Node* Optimizer::opt_stmt(Node* n) noexcept {
    if (!n || (int)level_ == (int)OptLevel::O0) return n;

    switch (n->kind) {
        case NK::ExprStmt:
            n->expr_stmt.expr = opt_expr(n->expr_stmt.expr);
            // Si la expresión ahora es pura y no tiene efectos secundarios, elimínela.
            if ((int)level_ >= (int)OptLevel::O2 &&
                n->expr_stmt.expr && is_pure(n->expr_stmt.expr)) {
                ++stats_.dead_stmts;
                return make_nop(n->line);
            }
            return n;

        case NK::Block: {
            cp_enter_scope();
            n->block.stmts = opt_block_stmts(n->block.stmts);
            cp_exit_scope();
            return n;
        }

        case NK::IfStmt: {
            n->if_stmt.cond  = opt_expr(n->if_stmt.cond);
            n = elim_dead_branch(n);
            if (n->kind == NK::IfStmt) {
                n->if_stmt.then_ = opt_stmt(n->if_stmt.then_);
                n->if_stmt.else_ = opt_stmt(n->if_stmt.else_);
            } else {
                n = opt_stmt(n);
            }
            return n;
        }

        case NK::WhileStmt: {
            cp_kill_all();
            n->while_stmt.cond = opt_expr(n->while_stmt.cond);
            n = elim_dead_while(n);
            if (n->kind == NK::WhileStmt) {
                cp_kill_all();
                n->while_stmt.body = opt_stmt(n->while_stmt.body);
                cp_kill_all();
            }
            return n;
        }

        case NK::ForStmt: {
            // init se ejecuta una vez con el entorno actual
            n->for_stmt.init = opt_expr(n->for_stmt.init);
            // Matar todo antes de la condición: el cuerpo del bucle modifica las variables del bucle
            cp_kill_all();
            n->for_stmt.cond = opt_expr(n->for_stmt.cond);
            // Compruebe si cond es siempre falso: for(;;0){} -> nada
            bword_t cv = 0;
            if ((int)level_ >= (int)OptLevel::O1 &&
                n->for_stmt.cond && is_const(n->for_stmt.cond, &cv) &&
                cv == 0 && !has_goto(n->for_stmt.body)) {
                ++stats_.dead_branches;
                return make_nop(n->line);
            }
            cp_kill_all();
            n->for_stmt.step = opt_expr(n->for_stmt.step);
            n->for_stmt.body = opt_stmt(n->for_stmt.body);
            cp_kill_all();
            return n;
        }

        case NK::ReturnStmt:
            n->return_stmt.expr = opt_expr(n->return_stmt.expr);
            return n;

        case NK::SwitchStmt:
            n->switch_stmt.expr = opt_expr(n->switch_stmt.expr);
            n->switch_stmt.body = opt_stmt(n->switch_stmt.body);
            return n;

        case NK::CaseStmt:
            n->case_stmt.stmt = opt_stmt(n->case_stmt.stmt);
            return n;

        case NK::DefaultStmt:
            n->default_stmt.stmt = opt_stmt(n->default_stmt.stmt);
            return n;

        case NK::Label:
            // Las etiquetas eliminan constantes (se pueden saltar desde cualquier lugar)
            cp_kill_all();
            n->label.stmt = opt_stmt(n->label.stmt);
            return n;

        case NK::GotoStmt:
            cp_kill_all();
            return n;

        case NK::AutoDecl:
            if ((int)level_ >= (int)OptLevel::O2) {
                for (AutoItem* it = n->auto_decl.items; it; it = it->next)
                    cp_kill(it->name); // marcar como desconocido hasta que se asigne
            }
            return n;

        default:
            return n;
    }
}

// ── opt_block_stmts: optimiza una lista vinculada de declaraciones, filtrando NOP ────
StmtList* Optimizer::opt_block_stmts(StmtList* sl) noexcept {
    StmtList head{};
    StmtList* tail = &head;
    for (; sl; sl = sl->next) {
        Node* s = opt_stmt(sl->stmt);
        // Filtre los NOP puros (ExprStmt con expr nula) para ajustar la producción
        bool is_nop = s && s->kind == NK::ExprStmt && s->expr_stmt.expr == nullptr;
        if (!is_nop) {
            auto* ns   = arena_->alloc<StmtList>();
            ns->stmt   = s;
            tail->next = ns;
            tail       = ns;
        }
    }
    return head.next;
}

// ── optimize_program - punto de entrada ────────────────────── ──────────────────────
StmtList* Optimizer::optimize_program(StmtList* prog) noexcept {
    if (!prog || (int)level_ == (int)OptLevel::O0) return prog;

    // Número de pasadas de punto fijo: O1=1, O2=2, O3=3
    int passes = (int)level_;

    for (int pass = 0; pass < passes; ++pass) {
        StmtList head{};
        StmtList* tail = &head;
        for (StmtList* sl = prog; sl; sl = sl->next) {
            Node* def = sl->stmt;
            if (!def) continue;

            if (def->kind == NK::FuncDef) {
                // Optimizar el cuerpo funcional
                const_env_size_ = 0; // estado de propagación claro por función
                cp_enter_scope();
                // Registrar parámetros como desconocidos (no constantes)
                def->func_def.body = opt_stmt(def->func_def.body);
                cp_exit_scope();
            }
            // Vars/vecs globales: los ivals ya son constantes en tiempo de compilación

            auto* ns   = arena_->alloc<StmtList>();
            ns->stmt   = def;
            tail->next = ns;
            tail       = ns;
        }
        prog = head.next;
    }
    return prog;
}
