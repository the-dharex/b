// bcomp/ssa.cpp: creador de SSA (Braun et al. 2013).
#include "bcomp/ssa.hpp"
#include "bcomp/ir.hpp"
#include <cstring>
#include <cstdio>

// ─────────────────────────────────────────────────────────────────────────────
// Init/función/gestión de bloques
// ─────────────────────────────────────────────────────────────────────────────

void SSABuilder::init(Arena* arena) noexcept {
    arena_       = arena;
    cur_func_    = nullptr;
    cur_block_   = nullptr;
    n_var_defs_  = 0;
    n_inc_phis_  = 0;
    phi_idx_     = 0;
    n_vars_      = 0;
}

IRFunctionSSA* SSABuilder::begin_func(const char* name) noexcept {
    IRFunctionSSA* f = arena_->alloc<IRFunctionSSA>();
    f->name      = name;
    cur_func_    = f;
    cur_block_   = nullptr;
    n_var_defs_  = 0;
    n_inc_phis_  = 0;
    phi_idx_     = 0;
    n_vars_      = 0;
    return f;
}

void SSABuilder::end_func() noexcept {
    cur_func_  = nullptr;
    cur_block_ = nullptr;
}

IRBlock* SSABuilder::new_block() noexcept {
    IRBlock* b = arena_->alloc<IRBlock>();
    b->id      = (uint32_t)(cur_func_ ? cur_func_->n_blocks : 0);
    if (cur_func_) {
        if (!cur_func_->block_list) {
            cur_func_->block_list = cur_func_->block_tail = b;
            cur_func_->entry = b;
        } else {
            cur_func_->block_tail->next = b;
            cur_func_->block_tail = b;
        }
        ++cur_func_->n_blocks;
    }
    return b;
}

void SSABuilder::set_current(IRBlock* b) noexcept { cur_block_ = b; }

// seal_block: se llama una vez que se conocen todos los predecesores de `b`.
void SSABuilder::seal_block(IRBlock* b) noexcept {
    if (!b || b->sealed) return;
    for (int i = 0; i < n_inc_phis_; ++i) {
        if (inc_phis_[i].block != b) continue;
        IRInstr* phi = inc_phis_[i].phi_instr;
        int phi_slot = (int)phi->src1.imm;
        phi->n_arg_vregs = 0; // (re)construir argumentos nuevos ahora que se conocen las preds
        for (int pi = 0; pi < b->n_preds; ++pi) {
            uint32_t v = read_var(inc_phis_[i].var_id, b->preds[pi]);
            if (phi->n_arg_vregs < kMaxPhiArgs) {
                int slot = phi->n_arg_vregs;
                phi->arg_vregs[slot] = v;
                phi_preds_[phi_slot][slot] = b->preds[pi]->id;
                ++phi->n_arg_vregs;
            }
        }
        uint32_t result = 0;
        try_remove_trivial_phi(phi, &result);
    }
    b->sealed = true;
}

void SSABuilder::add_edge(IRBlock* from, IRBlock* to) noexcept {
    if (!from || !to) return;
    if (from->n_succs < 2) from->succs[from->n_succs++] = to;
    if (to->n_preds < kMaxBlockPreds) to->preds[to->n_preds++] = from;
}

// ─────────────────────────────────────────────────────────────────────────────
// tabla de variables SSA
// ─────────────────────────────────────────────────────────────────────────────

uint32_t SSABuilder::new_vreg() noexcept {
    if (!cur_func_) return 0;
    return cur_func_->n_vregs++;
}

uint32_t SSABuilder::new_var() noexcept { return n_vars_++; }

uint32_t SSABuilder::lookup_def(uint32_t var_id, uint32_t block_id) const noexcept {
    for (int i = n_var_defs_ - 1; i >= 0; --i)
        if (var_defs_[i].var_id == var_id && var_defs_[i].block_id == block_id)
            return var_defs_[i].vreg;
    return UINT32_MAX;
}

void SSABuilder::set_def(uint32_t var_id, uint32_t block_id, uint32_t vreg) noexcept {
    for (int i = 0; i < n_var_defs_; ++i) {
        if (var_defs_[i].var_id == var_id && var_defs_[i].block_id == block_id) {
            var_defs_[i].vreg = vreg;
            return;
        }
    }
    if (n_var_defs_ < kMaxDefs)
        var_defs_[n_var_defs_++] = { var_id, block_id, vreg };
}

void SSABuilder::write_var(uint32_t var_id, IRBlock* b, uint32_t vreg) noexcept {
    set_def(var_id, b->id, vreg);
}

// ─────────────────────────────────────────────────────────────────────────────
// read_var - Braun et al. Algoritmo 1
// ─────────────────────────────────────────────────────────────────────────────

uint32_t SSABuilder::read_var(uint32_t var_id, IRBlock* b) noexcept {
    uint32_t v = lookup_def(var_id, b->id);
    if (v != UINT32_MAX) return v;
    return read_var_recursive(var_id, b);
}

uint32_t SSABuilder::read_var_recursive(uint32_t var_id, IRBlock* b) noexcept {
    uint32_t val;
    if (!b->sealed) {
        // Bloque aún no sellado: inserte phi incompleto, complete los argumentos más tarde en el sello.
        IRInstr* phi = add_phi(var_id, b);
        val = phi->dst.idx;
        if (n_inc_phis_ < kMaxIncPhis)
            inc_phis_[n_inc_phis_++] = { var_id, phi, b };
    } else if (b->n_preds == 1) {
        val = read_var(var_id, b->preds[0]);
    } else if (b->n_preds == 0) {
        // Bloque similar a una entrada sin predecesor: B inicializa los autos a 0.
        IRBlock* saved = cur_block_;
        cur_block_ = b;
        val = emit_loadi(0);
        cur_block_ = saved;
    } else {
        // Múltiples predecesores conocidos, bloque ya sellado: inserte phi ahora
        // y complete los argumentos inmediatamente.
        IRInstr* phi = add_phi(var_id, b);
        val = phi->dst.idx;
        write_var(var_id, b, val); // romper ciclos de recursividad
        int phi_slot = (int)phi->src1.imm;
        phi->n_arg_vregs = 0;
        for (int i = 0; i < b->n_preds; ++i) {
            uint32_t pred_val = read_var(var_id, b->preds[i]);
            if (phi->n_arg_vregs < kMaxPhiArgs) {
                int slot = phi->n_arg_vregs;
                phi->arg_vregs[slot] = pred_val;
                phi_preds_[phi_slot][slot] = b->preds[i]->id;
                ++phi->n_arg_vregs;
            }
        }
        uint32_t result = 0;
        if (try_remove_trivial_phi(phi, &result)) val = result;
    }
    write_var(var_id, b, val);
    return val;
}

// ─────────────────────────────────────────────────────────────────────────────
// Ayudantes del nodo PHI
// ─────────────────────────────────────────────────────────────────────────────

IRInstr* SSABuilder::add_phi(uint32_t /*var_id*/, IRBlock* b) noexcept {
    IRInstr* phi = arena_->alloc<IRInstr>();
    phi->op      = IROp::PHI;
    uint32_t d   = new_vreg();
    phi->dst     = IROperand::vreg(d);
    int slot     = phi_idx_ < kMaxPhis ? phi_idx_++ : 0;
    phi->src1    = IROperand::make_imm((bword_t)slot);
    phi->n_arg_vregs = 0;
    // Insertar en HEAD del bloque (las PHI siempre van primero)
    if (!b->head) {
        b->head = b->tail = phi;
    } else {
        phi->next = b->head;
        b->head   = phi;
    }
    return phi;
}

// Un phi es trivial si todos sus argumentos (no propios) son el mismo vreg.
bool SSABuilder::try_remove_trivial_phi(IRInstr* phi, uint32_t* result_vreg) noexcept {
    if (!phi || phi->n_arg_vregs == 0) return false;
    uint32_t same = UINT32_MAX;
    uint32_t self = phi->dst.idx;
    for (int i = 0; i < phi->n_arg_vregs; ++i) {
        uint32_t op = phi->arg_vregs[i];
        if (op == self) continue;
        if (same == UINT32_MAX) { same = op; continue; }
        if (op != same) return false; // dos valores genuinamente diferentes: no triviales
    }
    if (same == UINT32_MAX) same = self;
    phi->op           = IROp::MOV;
    phi->src0         = IROperand::vreg(same);
    phi->n_arg_vregs  = 0;
    *result_vreg      = same;
    return true;
}

// ─────────────────────────────────────────────────────────────────────────────
// Emisión de instrucciones en el bloque actual
// ─────────────────────────────────────────────────────────────────────────────

IRInstr* SSABuilder::make_instr(IROp op) noexcept {
    IRInstr* i = arena_->alloc<IRInstr>();
    i->op = op;
    return i;
}

void SSABuilder::append(IRInstr* i) noexcept {
    if (!cur_block_) return;
    if (!cur_block_->head) { cur_block_->head = cur_block_->tail = i; }
    else { cur_block_->tail->next = i; cur_block_->tail = i; }
}

uint32_t SSABuilder::emit_loadi(bword_t imm) noexcept {
    uint32_t d = new_vreg();
    IRInstr* i = make_instr(IROp::LOADI);
    i->dst     = IROperand::vreg(d);
    i->src0    = IROperand::make_imm(imm);
    append(i);
    return d;
}

uint32_t SSABuilder::emit_binop(IROp op, uint32_t l, uint32_t r) noexcept {
    uint32_t d = new_vreg();
    IRInstr* i = make_instr(op);
    i->dst     = IROperand::vreg(d);
    i->src0    = IROperand::vreg(l);
    i->src1    = IROperand::vreg(r);
    append(i);
    return d;
}

uint32_t SSABuilder::emit_unop(IROp op, uint32_t src) noexcept {
    uint32_t d = new_vreg();
    IRInstr* i = make_instr(op);
    i->dst     = IROperand::vreg(d);
    i->src0    = IROperand::vreg(src);
    append(i);
    return d;
}

uint32_t SSABuilder::emit_load(uint32_t ptr) noexcept {
    uint32_t d = new_vreg();
    IRInstr* i = make_instr(IROp::LOAD);
    i->dst     = IROperand::vreg(d);
    i->src0    = IROperand::vreg(ptr);
    append(i);
    return d;
}

void SSABuilder::emit_store(uint32_t ptr, uint32_t val) noexcept {
    IRInstr* i = make_instr(IROp::STORE);
    i->dst     = IROperand::vreg(ptr);
    i->src0    = IROperand::vreg(val);
    append(i);
}

uint32_t SSABuilder::emit_alloca(int n_words) noexcept {
    uint32_t d = new_vreg();
    IRInstr* i = make_instr(IROp::ALLOCA);
    i->dst     = IROperand::vreg(d);
    i->src0    = IROperand::make_imm((bword_t)n_words);
    append(i);
    return d;
}

void SSABuilder::emit_jmp(IRBlock* target) noexcept {
    IRInstr* i = make_instr(IROp::JMP);
    i->src0 = IROperand::make_imm((bword_t)(uintptr_t)target);
    append(i);
    if (cur_block_ && target) add_edge(cur_block_, target);
}

void SSABuilder::emit_jz(uint32_t cond, IRBlock* target) noexcept {
    IRInstr* i = make_instr(IROp::JZ);
    i->src0    = IROperand::vreg(cond);
    i->src1    = IROperand::make_imm((bword_t)(uintptr_t)target);
    append(i);
    if (cur_block_ && target) add_edge(cur_block_, target);
}

void SSABuilder::emit_jnz(uint32_t cond, IRBlock* target) noexcept {
    IRInstr* i = make_instr(IROp::JNZ);
    i->src0    = IROperand::vreg(cond);
    i->src1    = IROperand::make_imm((bword_t)(uintptr_t)target);
    append(i);
    if (cur_block_ && target) add_edge(cur_block_, target);
}

void SSABuilder::emit_arg(uint32_t val) noexcept {
    IRInstr* i = make_instr(IROp::ARG);
    i->src0    = IROperand::vreg(val);
    append(i);
}

uint32_t SSABuilder::emit_call(IROperand callee, int nargs) noexcept {
    uint32_t d = new_vreg();
    IRInstr* i = make_instr(IROp::CALL);
    i->dst     = IROperand::vreg(d);
    i->src0    = callee;
    i->src1    = IROperand::make_imm((bword_t)nargs);
    append(i);
    return d;
}

void SSABuilder::emit_ret(uint32_t val, bool has_val) noexcept {
    IRInstr* i = make_instr(IROp::RET);
    if (has_val) i->src0 = IROperand::vreg(val);
    append(i);
}

uint32_t SSABuilder::emit_global_ref(const char* name) noexcept {
    uint32_t d = new_vreg();
    IRInstr* i = make_instr(IROp::MOV);
    i->dst     = IROperand::vreg(d);
    i->src0    = IROperand::global(name);
    append(i);
    return d;
}

// ─────────────────────────────────────────────────────────────────────────────
// deconstruct_ssa: conversión a IR plano para regalloc/codegen
// ─────────────────────────────────────────────────────────────────────────────

IRFunction* SSABuilder::deconstruct_ssa(IRFunctionSSA* f, Arena* arena) noexcept {
    IRFunction* out = arena->alloc<IRFunction>();
    out->name     = f->name;
    out->n_params = f->n_params;
    out->params   = f->params;
    out->n_vregs  = f->n_vregs;

    // ── Paso 0: división de bordes críticos ───────────────────────────────────────
    IRBlock* last_original_block = f->block_tail;
    bool     any_split = true;
    while (any_split) {
        any_split = false;
        for (IRBlock* b = f->block_list; b; b = b->next) {
            // ¿B tiene alguna PHI?
            bool has_phi = false;
            for (IRInstr* ins = b->head; ins; ins = ins->next)
                if (ins->op == IROp::PHI) { has_phi = true; break; }
            if (!has_phi) continue;

            for (int pi = 0; pi < b->n_preds; ++pi) {
                IRBlock* pred = b->preds[pi];
                if (pred->n_succs <= 1) continue; // no es una ventaja crítica

                // Crear plataforma de aterrizaje: nuevo bloque que pasa hasta b.
                IRBlock* pad = arena->alloc<IRBlock>();
                pad->id = (uint32_t)f->n_blocks++;
                // Agregar a la lista de bloques de funciones
                f->block_tail->next = pad;
                f->block_tail = pad;

                IRInstr* jmp = arena->alloc<IRInstr>();
                jmp->op   = IROp::JMP;
                jmp->src0 = IROperand::make_imm((bword_t)(uintptr_t)b);
                pad->head = pad->tail = jmp;
                pad->sealed = true;

                bool redirected = false;
                for (IRInstr* term = pred->head; term; term = term->next) {
                    if (term->op == IROp::JMP &&
                        (IRBlock*)(uintptr_t)term->src0.imm == b) {
                        term->src0 = IROperand::make_imm((bword_t)(uintptr_t)pad);
                        redirected = true;
                    } else if ((term->op == IROp::JZ || term->op == IROp::JNZ) &&
                               (IRBlock*)(uintptr_t)term->src1.imm == b) {
                        term->src1 = IROperand::make_imm((bword_t)(uintptr_t)pad);
                        redirected = true;
                    }
                }
                if (!redirected) continue; // no debería suceder; estar a la defensiva

                // b->preds[pi]==pred se convierte en pad; pad->preds=[pred]; accidente->sucs=[b].
                for (int sk = 0; sk < pred->n_succs; ++sk)
                    if (pred->succs[sk] == b) pred->succs[sk] = pad;
                pad->preds[pad->n_preds++] = pred;
                pad->succs[pad->n_succs++] = b;
                b->preds[pi] = pad;

                // Actualice las pestañas phi_preds_: cualquier phi que haga referencia al pred->id
                // como bloque fuente ahora debe hacer referencia a pad->id en su lugar.
                for (IRInstr* ins = b->head; ins; ins = ins->next) {
                    if (ins->op != IROp::PHI) continue;
                    int phi_slot = (int)ins->src1.imm;
                    for (int ai = 0; ai < ins->n_arg_vregs; ++ai)
                        if (phi_preds_[phi_slot][ai] == pred->id)
                            phi_preds_[phi_slot][ai] = pad->id;
                }

                any_split = true;
                break; // matriz preds[] mutada; reiniciar el escaneo previo de este bloque
            }
            if (any_split) break; // lista de bloqueo creciendo; reiniciar el escaneo externo también
        }
    }
    (void)last_original_block;

    uint32_t n_labels = (uint32_t)f->n_blocks;

    struct CopyPair { uint32_t dst; uint32_t src; };
    static constexpr int kMaxCopiesPerPred = 64;

    for (IRBlock* b = f->block_list; b; b = b->next) {
        // Recopile pares de copias agrupadas por predecesor para la phis de este bloque.
        for (int pi = 0; pi < b->n_preds; ++pi) {
            IRBlock* pred = b->preds[pi];
            CopyPair pairs[kMaxCopiesPerPred];
            int      n_pairs = 0;

            // Escanee TODOS los phis en b (no solo los contiguos a la cabeza; consulte la nota a continuación)
            // y recopile el par (dst, src) aportado por ESTE predecesor.
            for (IRInstr* ins = b->head; ins; ins = ins->next) {
                if (ins->op != IROp::PHI) continue;
                uint32_t phi_dst = ins->dst.idx;
                int phi_slot     = (int)ins->src1.imm;
                for (int ai = 0; ai < ins->n_arg_vregs; ++ai) {
                    if (phi_preds_[phi_slot][ai] != pred->id) continue;
                    if (n_pairs < kMaxCopiesPerPred) {
                        pairs[n_pairs++] = { phi_dst, ins->arg_vregs[ai] };
                    }
                    break; // un argumento a favor de par (phi, pred)
                }
            }
            if (n_pairs == 0) continue;

            uint32_t tmps[kMaxCopiesPerPred];
            IRInstr* phaseA_head = nullptr;
            IRInstr* phaseA_tail = nullptr;
            for (int k = 0; k < n_pairs; ++k) {
                // Omitir autocopia trivial (dst == src): no-op.
                if (pairs[k].dst == pairs[k].src) { tmps[k] = pairs[k].src; continue; }
                uint32_t tmp = f->n_vregs++;
                tmps[k] = tmp;
                IRInstr* c = arena->alloc<IRInstr>();
                c->op   = IROp::MOV;
                c->dst  = IROperand::vreg(tmp);
                c->src0 = IROperand::vreg(pairs[k].src);
                if (!phaseA_head) phaseA_head = phaseA_tail = c;
                else { phaseA_tail->next = c; phaseA_tail = c; }
            }
            out->n_vregs = f->n_vregs;

            IRInstr* phaseB_head = nullptr;
            IRInstr* phaseB_tail = nullptr;
            for (int k = 0; k < n_pairs; ++k) {
                if (pairs[k].dst == pairs[k].src) continue; // no operación omitida arriba
                IRInstr* c = arena->alloc<IRInstr>();
                c->op   = IROp::MOV;
                c->dst  = IROperand::vreg(pairs[k].dst);
                c->src0 = IROperand::vreg(tmps[k]);
                if (!phaseB_head) phaseB_head = phaseB_tail = c;
                else { phaseB_tail->next = c; phaseB_tail = c; }
            }

            if (!phaseA_head && !phaseB_head) continue; // todos eran autocopias

            // Empalme faseA -> faseB antes del terminador de pred.
            IRInstr* term = pred->tail;
            bool is_term = term && (term->op == IROp::JMP ||
                                     term->op == IROp::JZ  ||
                                     term->op == IROp::JNZ ||
                                     term->op == IROp::RET);
            // Encadenar la fase A y la fase B juntas
            IRInstr* chain_head = phaseA_head ? phaseA_head : phaseB_head;
            IRInstr* chain_tail = phaseB_head ? phaseB_tail : phaseA_tail;
            if (phaseA_head && phaseB_head) phaseA_tail->next = phaseB_head;

            if (is_term) {
                if (pred->head == term) {
                    chain_tail->next = pred->head;
                    pred->head = chain_head;
                } else {
                    IRInstr* prev = pred->head;
                    while (prev->next && prev->next != term) prev = prev->next;
                    chain_tail->next = term;
                    prev->next = chain_head;
                }
            } else {
                if (!pred->head) { pred->head = chain_head; }
                else { pred->tail->next = chain_head; }
                pred->tail = chain_tail;
            }
        }

        // Marque toda la PHI en este bloque como NOP: su trabajo se realiza mediante copias.
        for (IRInstr* ins = b->head; ins; ins = ins->next)
            if (ins->op == IROp::PHI) ins->op = IROp::NOP;
    }

    IRInstr head_sentinel; head_sentinel.next = nullptr;
    IRInstr* tail = &head_sentinel;
    auto append_instr = [&](IRInstr* i) {
        tail->next = i; i->next = nullptr; tail = i;
        if (!out->head) out->head = i;
        out->tail = i;
    };

    for (IRBlock* b = f->block_list; b; b = b->next) {
        IRInstr* lbl = arena->alloc<IRInstr>();
        lbl->op   = IROp::LABEL;
        lbl->src0 = IROperand::label(b->id);
        append_instr(lbl);

        for (IRInstr* ins = b->head; ins; ins = ins->next) {
            IRInstr* copy = arena->alloc<IRInstr>();
            *copy = *ins;
            copy->next = nullptr;

            if (copy->op == IROp::JMP) {
                auto* tgt = (IRBlock*)(uintptr_t)copy->src0.imm;
                copy->src0 = IROperand::label(tgt ? tgt->id : 0);
            } else if (copy->op == IROp::JZ || copy->op == IROp::JNZ) {
                auto* tgt = (IRBlock*)(uintptr_t)copy->src1.imm;
                copy->src1 = IROperand::label(tgt ? tgt->id : 0);
            }
            append_instr(copy);
        }
    }

    out->n_labels = n_labels;
    return out;
}
