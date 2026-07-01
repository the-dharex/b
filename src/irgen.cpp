// bcomp/irgen.cpp — AST -> Reducción de IR de SSA (Braun et al. 2013).

#include "bcomp/irgen.hpp"
#include "bcomp/diagnostics.hpp"
#include <cstring>
#include <cstdio>

void IRGen::init(Arena* arena) noexcept {
    arena_ = arena;
    ssa_.init(arena);
    prog_  = arena->alloc<IRProgram>();
}

const char* IRGen::b_name(const char* name) noexcept {
    int len = 0; while (name[len]) ++len;
    char* buf = arena_->alloc_bytes(len + 3);
    buf[0]='b'; buf[1]='_';
    for (int i = 0; i <= len; ++i) buf[2+i] = name[i];
    return buf;
}

const char* IRGen::str_global_name(uint32_t idx) noexcept {
    char tmp[32];
    std::snprintf(tmp, sizeof(tmp), "b_str_%u", idx);
    int len = 0; while (tmp[len]) ++len;
    char* buf = arena_->alloc_bytes(len + 1);
    for (int i = 0; i <= len; ++i) buf[i] = tmp[i];
    return buf;
}

void IRGen::register_global_array(const char* name) noexcept {
    if (n_global_arrays_ < kMaxGlobalArrays)
        global_arrays_[n_global_arrays_++] = name;
}

bool IRGen::is_global_array(const char* name) const noexcept {
    for (int i = 0; i < n_global_arrays_; ++i)
        if (std::strcmp(global_arrays_[i], name) == 0) return true;
    return false;
}

void IRGen::add_func(IRFunction* f) noexcept {
    if (!prog_->functions) prog_->functions = prog_->func_tail = f;
    else { prog_->func_tail->next = f; prog_->func_tail = f; }
    ++prog_->n_funcs;
}

void IRGen::add_global(IRGlobal* g) noexcept {
    if (!prog_->globals) prog_->globals = prog_->glob_tail = g;
    else { prog_->glob_tail->next = g; prog_->glob_tail = g; }
    ++prog_->n_globals;
}

void IRGen::local_clear() noexcept { n_locals_ = 0; }

void IRGen::local_add_ssa(const char* name, uint32_t var_id) noexcept {
    if (n_locals_ < kMaxLocals)
        locals_[n_locals_++] = { name, var_id, 0, true };
}

void IRGen::local_add_mem(const char* name, uint32_t addr_vreg) noexcept {
    if (n_locals_ < kMaxLocals)
        locals_[n_locals_++] = { name, 0, addr_vreg, false };
}

bool IRGen::local_find(const char* name, Local* out) const noexcept {
    for (int i = n_locals_ - 1; i >= 0; --i) {
        if (std::strcmp(locals_[i].name, name) == 0) {
            *out = locals_[i]; return true;
        }
    }
    return false;
}

IRBlock* IRGen::block_for_label(const char* name) noexcept {
    for (int i = 0; i < n_named_labels_; ++i)
        if (std::strcmp(named_labels_[i].name, name) == 0)
            return named_labels_[i].block;
    IRBlock* b = ssa_.new_block();
    if (n_named_labels_ < kMaxNamedLabels)
        named_labels_[n_named_labels_++] = { name, b };
    return b;
}

void IRGen::push_loop(IRBlock* brk, IRBlock* cont) noexcept {
    if (loop_depth_ < kMaxLoopDepth) {
        break_stack_   [loop_depth_] = brk;
        continue_stack_[loop_depth_] = cont;
        ++loop_depth_;
    }
}
void IRGen::pop_loop() noexcept { if (loop_depth_ > 0) --loop_depth_; }

// ─────────────────────────────────────────────────────────────────────────────
// inferior (punto de entrada del programa)
// ─────────────────────────────────────────────────────────────────────────────

IRProgram* IRGen::lower(StmtList* prog, Lexer* lex) noexcept {
    lex_ = lex;

    uint32_t n_strs = lex->string_count();
    for (uint32_t si = 0; si < n_strs; ++si) {
        IRGlobal* g  = arena_->alloc<IRGlobal>();
        g->name      = str_global_name(si);
        g->is_vector = true;
        const char* sv = lex->get_string(si);
        int slen = 0; while (sv[slen]) ++slen;
        int n_words = (slen / (int)kWordSize) + 2;
        g->n_words   = n_words;
        bword_t* vals = arena_->alloc<bword_t>(n_words);
        std::memset(vals, 0, (size_t)n_words * sizeof(bword_t));
        for (int ci = 0; ci <= slen; ++ci)
            ((char*)&vals[ci / (int)kWordSize])[ci % (int)kWordSize] = sv[ci];
        g->init_vals = vals;
        g->n_inits   = n_words;
        add_global(g);
    }

    for (StmtList* sl = prog; sl; sl = sl->next) {
        Node* n = sl->stmt;
        if (!n) continue;
        switch (n->kind) {
            case NK::FuncDef:   lower_func(n);  break;
            case NK::GlobalVar: {
                IRGlobal* g = arena_->alloc<IRGlobal>();
                g->name     = b_name(n->global_var.name);
                g->is_vector= false; g->n_words = 1;
                int ni = 0;
                for (IvalList* iv = n->global_var.ivals; iv; iv = iv->next) ++ni;
                g->n_inits = ni;
                if (ni > 0) {
                    bword_t* vals = arena_->alloc<bword_t>(ni);
                    int ii = 0;
                    for (IvalList* iv = n->global_var.ivals; iv; iv = iv->next)
                        vals[ii++] = iv->val;
                    g->init_vals = vals;
                }
                add_global(g);
                break;
            }
            case NK::GlobalVec: {
                IRGlobal* g = arena_->alloc<IRGlobal>();
                g->name     = b_name(n->global_vec.name);
                register_global_array(g->name);
                g->is_vector= true;
                int ni = 0;
                for (IvalList* iv = n->global_vec.ivals; iv; iv = iv->next) ++ni;
                g->n_inits = ni;
                int sz = n->global_vec.size;
                g->n_words = (sz < 0) ? (ni > 0 ? ni : 1) : sz + 1;
                if (ni > 0) {
                    bword_t* vals = arena_->alloc<bword_t>(ni);
                    int ii = 0;
                    for (IvalList* iv = n->global_vec.ivals; iv; iv = iv->next)
                        vals[ii++] = iv->val;
                    g->init_vals = vals;
                }
                add_global(g);
                break;
            }
            case NK::ExtrnDecl: break;
            default: break;
        }
    }
    return prog_;
}

// ─────────────────────────────────────────────────────────────────────────────
// función_inferior
// ─────────────────────────────────────────────────────────────────────────────

void IRGen::lower_func(Node* n) noexcept {
    local_clear();
    n_named_labels_ = 0;
    loop_depth_     = 0;

    const char* fname = b_name(n->func_def.name);
    IRFunctionSSA* f  = ssa_.begin_func(fname);

    IRBlock* entry = ssa_.new_block();
    ssa_.set_current(entry);
    ssa_.seal_block(entry); // la entrada no tiene predecesores

    // __b_nargs: variable SSA.
    nargs_var_ = ssa_.new_var();
    uint32_t nargs_vreg = ssa_.new_vreg();
    ssa_.write_var(nargs_var_, entry, nargs_vreg);
    IRParam* np   = arena_->alloc<IRParam>();
    np->name      = "__b_nargs";
    np->vreg_idx  = nargs_vreg;
    f->params     = np;
    f->n_params   = 1;

    int pi = 1;
    for (ParamList* p = n->func_def.params; p; p = p->next, ++pi) {
        uint32_t var_id  = ssa_.new_var();
        uint32_t p_vreg  = ssa_.new_vreg();
        ssa_.write_var(var_id, entry, p_vreg);
        local_add_ssa(p->name, var_id);

        IRParam* ip  = arena_->alloc<IRParam>();
        ip->name     = p->name;
        ip->vreg_idx = p_vreg;
        ip->next     = nullptr;
        IRParam* t = f->params;
        while (t->next) t = t->next;
        t->next = ip;
        ++f->n_params;
    }

    lower_stmt(n->func_def.body);

    // Devolución implícita 0 si el bloque actual falla sin un terminador
    IRBlock* cb = ssa_.current_block();
    bool needs_ret = cb && (!cb->tail ||
        (cb->tail->op != IROp::RET && cb->tail->op != IROp::JMP &&
         cb->tail->op != IROp::JZ  && cb->tail->op != IROp::JNZ));
    if (needs_ret) {
        uint32_t zero = ssa_.emit_loadi(0);
        ssa_.emit_ret(zero, true);
    }

    ssa_.end_func();

    IRFunction* flat = ssa_.deconstruct_ssa(f, arena_);
    add_func(flat);
}

// ─────────────────────────────────────────────────────────────────────────────
// stmt_inferior
// ─────────────────────────────────────────────────────────────────────────────

static bool block_falls_through(IRBlock* b) noexcept {
    return b && (!b->tail ||
        (b->tail->op != IROp::RET && b->tail->op != IROp::JMP));
}

bool IRGen::lower_stmt(Node* n) noexcept {
    if (!n) return true;

    switch (n->kind) {
        case NK::Block:
            lower_block(n->block.stmts);
            return true;

        case NK::ExprStmt:
            if (n->expr_stmt.expr) lower_expr(n->expr_stmt.expr);
            return true;

        case NK::AutoDecl: {
            for (AutoItem* it = n->auto_decl.items; it; it = it->next) {
                if (it->vec_size >= 0) {
                    int sz = it->vec_size == 0 ? 1 : it->vec_size;
                    uint32_t addr = ssa_.emit_alloca(sz + 1);
                    local_add_mem(it->name, addr);
                } else {
                    uint32_t var_id = ssa_.new_var();
                    uint32_t init_v = ssa_.emit_loadi(it->ival);
                    ssa_.write_var(var_id, ssa_.current_block(), init_v);
                    local_add_ssa(it->name, var_id);
                }
            }
            return true;
        }

        case NK::IfStmt: {
            uint32_t cond = lower_expr(n->if_stmt.cond);
            IRBlock* cur  = ssa_.current_block();

            IRBlock* then_b = ssa_.new_block();
            IRBlock* end_b  = ssa_.new_block();
            IRBlock* else_b = n->if_stmt.else_ ? ssa_.new_block() : end_b;

            ssa_.emit_jz(cond, else_b);
            ssa_.emit_jmp(then_b);

            ssa_.set_current(then_b);
            ssa_.seal_block(then_b);
            lower_stmt(n->if_stmt.then_);
            IRBlock* then_exit = ssa_.current_block();
            if (block_falls_through(then_exit)) {
                ssa_.emit_jmp(end_b);
            }

            if (n->if_stmt.else_) {
                ssa_.set_current(else_b);
                ssa_.seal_block(else_b);
                lower_stmt(n->if_stmt.else_);
                IRBlock* else_exit = ssa_.current_block();
                if (block_falls_through(else_exit)) {
                    ssa_.emit_jmp(end_b);
                }
            }

            ssa_.set_current(end_b);
            ssa_.seal_block(end_b);
            (void)cur;
            return true;
        }

        case NK::WhileStmt: {
            IRBlock* cond_b = ssa_.new_block();
            IRBlock* body_b = ssa_.new_block();
            IRBlock* end_b  = ssa_.new_block();

            push_loop(end_b, cond_b);

            ssa_.emit_jmp(cond_b); // caer en condición desde el bloque de entrada/pre-bucle

            // El bloque conductor permanece sin sellado hasta que se agrega el borde posterior del cuerpo.
            ssa_.set_current(cond_b);
            uint32_t cv = lower_expr(n->while_stmt.cond);
            ssa_.emit_jz(cv, end_b);
            ssa_.emit_jmp(body_b);

            ssa_.set_current(body_b);
            ssa_.seal_block(body_b);
            lower_stmt(n->while_stmt.body);
            IRBlock* body_exit = ssa_.current_block();
            if (block_falls_through(body_exit)) {
                ssa_.emit_jmp(cond_b); // borde posterior
            }

            // Todos los predecesores de cond_b ahora se conocen (bloque previo al bucle + body_exit)
            ssa_.seal_block(cond_b);

            ssa_.set_current(end_b);
            ssa_.seal_block(end_b);
            pop_loop();
            return true;
        }

        case NK::ForStmt: {
            IRBlock* cond_b = ssa_.new_block();
            IRBlock* body_b = ssa_.new_block();
            IRBlock* step_b = ssa_.new_block();
            IRBlock* end_b  = ssa_.new_block();

            push_loop(end_b, step_b);

            if (n->for_stmt.init) lower_expr(n->for_stmt.init);
            ssa_.emit_jmp(cond_b);

            ssa_.set_current(cond_b);
            if (n->for_stmt.cond) {
                uint32_t cv = lower_expr(n->for_stmt.cond);
                ssa_.emit_jz(cv, end_b);
            }
            ssa_.emit_jmp(body_b);

            ssa_.set_current(body_b);
            ssa_.seal_block(body_b);
            lower_stmt(n->for_stmt.body);
            IRBlock* body_exit = ssa_.current_block();
            if (block_falls_through(body_exit)) {
                ssa_.emit_jmp(step_b);
            }

            ssa_.set_current(step_b);
            ssa_.seal_block(step_b);
            if (n->for_stmt.step) lower_expr(n->for_stmt.step);
            ssa_.emit_jmp(cond_b);

            ssa_.seal_block(cond_b); // preds: bloque previo al bucle + step_b ahora conocido
            ssa_.set_current(end_b);
            ssa_.seal_block(end_b);
            pop_loop();
            return true;
        }

        case NK::ReturnStmt: {
            if (n->return_stmt.expr) {
                uint32_t rv = lower_expr(n->return_stmt.expr);
                ssa_.emit_ret(rv, true);
            } else {
                uint32_t zero = ssa_.emit_loadi(0);
                ssa_.emit_ret(zero, true);
            }
            return false;
        }

        case NK::BreakStmt:
            if (loop_depth_ > 0) {
                ssa_.emit_jmp(break_stack_[loop_depth_ - 1]);
            }
            return false;

        case NK::GotoStmt: {
            if (n->goto_stmt.name) {
                IRBlock* target = block_for_label(n->goto_stmt.name);
                ssa_.emit_jmp(target);
            }
            return false;
        }

        case NK::Label: {
            IRBlock* lbl_block = block_for_label(n->label.name);
            IRBlock* cur = ssa_.current_block();
            if (block_falls_through(cur)) {
                ssa_.emit_jmp(lbl_block);
            }
            ssa_.set_current(lbl_block);
            // No se puede sellar todavía; es posible que otros gotos en la función aún lo apunten.
            lower_stmt(n->label.stmt);
            return true;
        }

        case NK::SwitchStmt: {
            uint32_t sv      = lower_expr(n->switch_stmt.expr);
            IRBlock* end_b   = ssa_.new_block();
            push_loop(end_b, end_b);
            switch_val_vreg_  = sv;
            switch_end_block_ = end_b;
            lower_stmt(n->switch_stmt.body);
            IRBlock* exit = ssa_.current_block();
            if (block_falls_through(exit)) {
                ssa_.emit_jmp(end_b);
            }
            ssa_.set_current(end_b);
            ssa_.seal_block(end_b);
            pop_loop();
            return true;
        }

        case NK::CaseStmt: {
            IRBlock* match_b = ssa_.new_block();
            IRBlock* next_b  = ssa_.new_block();

            uint32_t cval = ssa_.emit_loadi(n->case_stmt.val);
            uint32_t cmp  = ssa_.emit_binop(IROp::EQ, switch_val_vreg_, cval);
            ssa_.emit_jz(cmp, next_b);
            ssa_.emit_jmp(match_b);

            ssa_.set_current(match_b);
            ssa_.seal_block(match_b);
            lower_stmt(n->case_stmt.stmt);
            IRBlock* match_exit = ssa_.current_block();
            if (block_falls_through(match_exit)) {
                ssa_.emit_jmp(next_b);
            }

            ssa_.set_current(next_b);
            ssa_.seal_block(next_b);
            return true;
        }

        case NK::DefaultStmt:
            lower_stmt(n->default_stmt.stmt);
            return true;

        case NK::ExtrnDecl:
            return true;

        default:
            return true;
    }
}

void IRGen::lower_block(StmtList* sl) noexcept {
    for (; sl; sl = sl->next) lower_stmt(sl->stmt);
}

// ─────────────────────────────────────────────────────────────────────────────
// expr_inferior
// ─────────────────────────────────────────────────────────────────────────────
uint32_t IRGen::lower_expr(Node* n) noexcept {
    if (!n) return ssa_.emit_loadi(0);

    switch (n->kind) {
        case NK::IntLit:
        case NK::CharLit:
            return ssa_.emit_loadi(n->ival);

        case NK::StrLit:
            return ssa_.emit_global_ref(str_global_name(n->str.str_idx));

        case NK::Ident: {
            Local loc;
            if (local_find(n->ident.name, &loc)) {
                if (loc.is_ssa) return ssa_.read_var(loc.var_id, ssa_.current_block());
                return loc.addr_vreg; // var de memoria: la dirección ES el valor
            }
            const char* cname = b_name(n->ident.name);
            uint32_t gaddr = ssa_.emit_global_ref(cname);
            if (is_global_array(cname)) return gaddr;
            return ssa_.emit_load(gaddr);
        }

        case NK::Assign:
            lower_assign(n);
            return lower_expr(n->binary.rhs);

        case NK::Binary: {
            if (n->binary.op == TK::AmpAmp) {
                uint32_t lv     = lower_expr(n->binary.lhs);
                IRBlock* cur    = ssa_.current_block();
                IRBlock* rhs_b  = ssa_.new_block();
                IRBlock* end_b  = ssa_.new_block();
                uint32_t res_var= ssa_.new_var();

                uint32_t zero = ssa_.emit_loadi(0);
                ssa_.write_var(res_var, cur, zero);
                ssa_.emit_jz(lv, end_b);
                ssa_.emit_jmp(rhs_b);

                ssa_.set_current(rhs_b);
                ssa_.seal_block(rhs_b);
                uint32_t rv   = lower_expr(n->binary.rhs);
                uint32_t bval = ssa_.emit_binop(IROp::NE, rv, ssa_.emit_loadi(0));
                ssa_.write_var(res_var, ssa_.current_block(), bval);
                ssa_.emit_jmp(end_b);

                ssa_.set_current(end_b);
                ssa_.seal_block(end_b);
                return ssa_.read_var(res_var, end_b);

            } else if (n->binary.op == TK::PipePipe) {
                uint32_t lv     = lower_expr(n->binary.lhs);
                IRBlock* cur    = ssa_.current_block();
                IRBlock* rhs_b  = ssa_.new_block();
                IRBlock* end_b  = ssa_.new_block();
                uint32_t res_var= ssa_.new_var();

                uint32_t one = ssa_.emit_loadi(1);
                ssa_.write_var(res_var, cur, one);
                ssa_.emit_jnz(lv, end_b);
                ssa_.emit_jmp(rhs_b);

                ssa_.set_current(rhs_b);
                ssa_.seal_block(rhs_b);
                uint32_t rv   = lower_expr(n->binary.rhs);
                uint32_t bval = ssa_.emit_binop(IROp::NE, rv, ssa_.emit_loadi(0));
                ssa_.write_var(res_var, ssa_.current_block(), bval);
                ssa_.emit_jmp(end_b);

                ssa_.set_current(end_b);
                ssa_.seal_block(end_b);
                return ssa_.read_var(res_var, end_b);
            }

            uint32_t lv = lower_expr(n->binary.lhs);
            uint32_t rv = lower_expr(n->binary.rhs);
            IROp irop = IROp::NOP;
            switch (n->binary.op) {
                case TK::Plus:    irop = IROp::ADD; break;
                case TK::Minus:   irop = IROp::SUB; break;
                case TK::Star:    irop = IROp::MUL; break;
                case TK::Slash:   irop = IROp::DIV; break;
                case TK::Percent: irop = IROp::MOD; break;
                case TK::Amp:     irop = IROp::AND; break;
                case TK::Pipe:    irop = IROp::OR;  break;
                case TK::Caret:   irop = IROp::XOR; break;
                case TK::LtLt:    irop = IROp::SHL; break;
                case TK::GtGt:    irop = IROp::SHR; break;
                case TK::EqEq:    irop = IROp::EQ;  break;
                case TK::BangEq:  irop = IROp::NE;  break;
                case TK::Lt:      irop = IROp::LT;  break;
                case TK::LtEq:    irop = IROp::LE;  break;
                case TK::Gt:      irop = IROp::GT;  break;
                case TK::GtEq:    irop = IROp::GE;  break;
                default: break;
            }
            if (irop != IROp::NOP) return ssa_.emit_binop(irop, lv, rv);
            return ssa_.emit_loadi(0);
        }

        case NK::Negate: return ssa_.emit_unop(IROp::NEG, lower_expr(n->unary.operand));
        case NK::Not:    return ssa_.emit_unop(IROp::LNOT, lower_expr(n->unary.operand));
        case NK::Compl:  return ssa_.emit_unop(IROp::NOT,  lower_expr(n->unary.operand));

        case NK::Deref: {
            uint32_t addr = lower_expr(n->unary.operand);
            return ssa_.emit_load(addr);
        }

        case NK::AddrOf:
            return lower_lvalue(n->unary.operand);

        case NK::PreInc: {
            Local loc;
            if (n->unary.operand->kind == NK::Ident &&
                local_find(n->unary.operand->ident.name, &loc) && loc.is_ssa) {
                uint32_t old = ssa_.read_var(loc.var_id, ssa_.current_block());
                uint32_t one = ssa_.emit_loadi(1);
                uint32_t nv  = ssa_.emit_binop(IROp::ADD, old, one);
                ssa_.write_var(loc.var_id, ssa_.current_block(), nv);
                return nv;
            }
            uint32_t addr = lower_lvalue(n->unary.operand);
            uint32_t old  = ssa_.emit_load(addr);
            uint32_t one  = ssa_.emit_loadi(1);
            uint32_t nv   = ssa_.emit_binop(IROp::ADD, old, one);
            ssa_.emit_store(addr, nv);
            return nv;
        }

        case NK::PreDec: {
            Local loc;
            if (n->unary.operand->kind == NK::Ident &&
                local_find(n->unary.operand->ident.name, &loc) && loc.is_ssa) {
                uint32_t old = ssa_.read_var(loc.var_id, ssa_.current_block());
                uint32_t one = ssa_.emit_loadi(1);
                uint32_t nv  = ssa_.emit_binop(IROp::SUB, old, one);
                ssa_.write_var(loc.var_id, ssa_.current_block(), nv);
                return nv;
            }
            uint32_t addr = lower_lvalue(n->unary.operand);
            uint32_t old  = ssa_.emit_load(addr);
            uint32_t one  = ssa_.emit_loadi(1);
            uint32_t nv   = ssa_.emit_binop(IROp::SUB, old, one);
            ssa_.emit_store(addr, nv);
            return nv;
        }

        case NK::PostInc: {
            Local loc;
            if (n->unary.operand->kind == NK::Ident &&
                local_find(n->unary.operand->ident.name, &loc) && loc.is_ssa) {
                uint32_t old = ssa_.read_var(loc.var_id, ssa_.current_block());
                uint32_t one = ssa_.emit_loadi(1);
                uint32_t nv  = ssa_.emit_binop(IROp::ADD, old, one);
                ssa_.write_var(loc.var_id, ssa_.current_block(), nv);
                return old;
            }
            uint32_t addr = lower_lvalue(n->unary.operand);
            uint32_t old  = ssa_.emit_load(addr);
            uint32_t one  = ssa_.emit_loadi(1);
            uint32_t nv   = ssa_.emit_binop(IROp::ADD, old, one);
            ssa_.emit_store(addr, nv);
            return old;
        }

        case NK::PostDec: {
            Local loc;
            if (n->unary.operand->kind == NK::Ident &&
                local_find(n->unary.operand->ident.name, &loc) && loc.is_ssa) {
                uint32_t old = ssa_.read_var(loc.var_id, ssa_.current_block());
                uint32_t one = ssa_.emit_loadi(1);
                uint32_t nv  = ssa_.emit_binop(IROp::SUB, old, one);
                ssa_.write_var(loc.var_id, ssa_.current_block(), nv);
                return old;
            }
            uint32_t addr = lower_lvalue(n->unary.operand);
            uint32_t old  = ssa_.emit_load(addr);
            uint32_t one  = ssa_.emit_loadi(1);
            uint32_t nv   = ssa_.emit_binop(IROp::SUB, old, one);
            ssa_.emit_store(addr, nv);
            return old;
        }

        case NK::Index: {
            uint32_t base = lower_expr(n->index.base);
            uint32_t idx  = lower_expr(n->index.idx);
            uint32_t wsz  = ssa_.emit_loadi((bword_t)kWordSize);
            uint32_t off  = ssa_.emit_binop(IROp::MUL, idx, wsz);
            uint32_t addr = ssa_.emit_binop(IROp::ADD, base, off);
            return ssa_.emit_load(addr);
        }

        case NK::Ternary: {
            uint32_t cond   = lower_expr(n->ternary.cond);
            IRBlock* then_b = ssa_.new_block();
            IRBlock* else_b = ssa_.new_block();
            IRBlock* end_b  = ssa_.new_block();
            uint32_t res_var= ssa_.new_var();

            ssa_.emit_jz(cond, else_b);
            ssa_.emit_jmp(then_b);

            ssa_.set_current(then_b);
            ssa_.seal_block(then_b);
            uint32_t tv = lower_expr(n->ternary.then_);
            ssa_.write_var(res_var, ssa_.current_block(), tv);
            ssa_.emit_jmp(end_b);

            ssa_.set_current(else_b);
            ssa_.seal_block(else_b);
            uint32_t fv = lower_expr(n->ternary.else_);
            ssa_.write_var(res_var, ssa_.current_block(), fv);
            ssa_.emit_jmp(end_b);

            ssa_.set_current(end_b);
            ssa_.seal_block(end_b);
            return ssa_.read_var(res_var, end_b);
        }

        case NK::Call: {
            if (n->call.func && n->call.func->kind == NK::Ident &&
                std::strcmp(n->call.func->ident.name, "nargs") == 0) {
                return ssa_.read_var(nargs_var_, ssa_.current_block());
            }

            uint32_t arg_vregs[kMaxInlineArgs];
            int nargs = n->call.n_args;
            arg_vregs[0] = ssa_.emit_loadi((bword_t)nargs);
            int ai = 1;
            for (ArgList* a = n->call.args; a && ai < kMaxInlineArgs; a=a->next, ++ai)
                arg_vregs[ai] = lower_expr(a->expr);

            IROperand callee;
            if (n->call.func && n->call.func->kind == NK::Ident) {
                callee = IROperand::global(b_name(n->call.func->ident.name));
            } else {
                uint32_t fp = lower_expr(n->call.func);
                callee = IROperand::vreg(fp);
            }

            uint32_t dst = ssa_.emit_call(callee, nargs);
            IRInstr* call_ins = ssa_.current_block() ? ssa_.current_block()->tail
                                                      : nullptr;
            if (call_ins && call_ins->op == IROp::CALL) {
                int total = (ai < kMaxInlineArgs) ? ai : kMaxInlineArgs;
                call_ins->n_arg_vregs = total;
                for (int i = 0; i < total; ++i)
                    call_ins->arg_vregs[i] = arg_vregs[i];
            }
            return dst;
        }

        default:
            return ssa_.emit_loadi(0);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// lower_lvalue: devuelve DIRECCIÓN vreg de un valor l
// ─────────────────────────────────────────────────────────────────────────────

uint32_t IRGen::lower_lvalue(Node* n) noexcept {
    if (!n) return ssa_.emit_loadi(0);
    switch (n->kind) {
        case NK::Ident: {
            Local loc;
            if (local_find(n->ident.name, &loc)) {
                if (loc.is_ssa) {
                    // &x en un escalar SSA: degradado a memoria.
                    uint32_t cur_val = ssa_.read_var(loc.var_id, ssa_.current_block());
                    uint32_t addr    = ssa_.emit_alloca(1);
                    ssa_.emit_store(addr, cur_val);
                    for (int i = n_locals_ - 1; i >= 0; --i) {
                        if (std::strcmp(locals_[i].name, n->ident.name) == 0) {
                            locals_[i].is_ssa    = false;
                            locals_[i].addr_vreg = addr;
                            break;
                        }
                    }
                    return addr;
                }
                return loc.addr_vreg;
            }
            return ssa_.emit_global_ref(b_name(n->ident.name));
        }
        case NK::Index: {
            uint32_t base = lower_expr(n->index.base);
            uint32_t idx  = lower_expr(n->index.idx);
            uint32_t wsz  = ssa_.emit_loadi((bword_t)kWordSize);
            uint32_t off  = ssa_.emit_binop(IROp::MUL, idx, wsz);
            return ssa_.emit_binop(IROp::ADD, base, off);
        }
        case NK::Deref:
            return lower_expr(n->unary.operand);
        default:
            return lower_expr(n);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// lower_assign
// ─────────────────────────────────────────────────────────────────────────────

void IRGen::lower_assign(Node* n) noexcept {
    Node* lhs = n->binary.lhs;
    uint32_t rhs_v = lower_expr(n->binary.rhs);

    if (n->binary.op != TK::Eq) {
        uint32_t lhs_v = lower_expr(lhs);
        IROp irop = IROp::NOP;
        switch (n->binary.op) {
            case TK::EqPlus:    irop = IROp::ADD; break;
            case TK::EqMinus:   irop = IROp::SUB; break;
            case TK::EqStar:    irop = IROp::MUL; break;
            case TK::EqSlash:   irop = IROp::DIV; break;
            case TK::EqPercent: irop = IROp::MOD; break;
            case TK::EqAmp:     irop = IROp::AND; break;
            case TK::EqPipe:    irop = IROp::OR;  break;
            case TK::EqCaret:   irop = IROp::XOR; break;
            case TK::EqLtLt:    irop = IROp::SHL; break;
            case TK::EqGtGt:    irop = IROp::SHR; break;
            default: break;
        }
        if (irop != IROp::NOP)
            rhs_v = ssa_.emit_binop(irop, lhs_v, rhs_v);
    }

    if (lhs->kind == NK::Ident) {
        Local loc;
        if (local_find(lhs->ident.name, &loc)) {
            if (loc.is_ssa) {
                ssa_.write_var(loc.var_id, ssa_.current_block(), rhs_v);
            } else {
                ssa_.emit_store(loc.addr_vreg, rhs_v);
            }
            return;
        }
        uint32_t gaddr = ssa_.emit_global_ref(b_name(lhs->ident.name));
        ssa_.emit_store(gaddr, rhs_v);
    } else {
        uint32_t addr = lower_lvalue(lhs);
        ssa_.emit_store(addr, rhs_v);
    }
}
