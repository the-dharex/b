// bcomp/ir.cpp: implementación del generador de IR.
#include "bcomp/ir.hpp"
#include <cstring>

// ──IRBuilder ──────────────────────────────── ─────────────────────────────────

IRInstr* IRBuilder::make_instr(IROp op) noexcept {
    IRInstr* i = arena_->alloc<IRInstr>();
    i->op = op;
    return i;
}

void IRBuilder::append(IRInstr* i) noexcept {
    if (!cur_func_) return;
    if (!cur_func_->head) { cur_func_->head = cur_func_->tail = i; }
    else { cur_func_->tail->next = i; cur_func_->tail = i; }
}

IRFunction* IRBuilder::begin_func(const char* name) noexcept {
    IRFunction* f = arena_->alloc<IRFunction>();
    f->name = name;
    cur_func_ = f;
    return f;
}

void IRBuilder::end_func() noexcept {
    cur_func_ = nullptr;
}

uint32_t IRBuilder::emit_loadi(bword_t imm) noexcept {
    uint32_t d = new_vreg();
    IRInstr* i = make_instr(IROp::LOADI);
    i->dst  = IROperand::vreg(d);
    i->src0 = IROperand::make_imm(imm);
    append(i);
    return d;
}

uint32_t IRBuilder::emit_mov(uint32_t src) noexcept {
    uint32_t d = new_vreg();
    IRInstr* i = make_instr(IROp::MOV);
    i->dst  = IROperand::vreg(d);
    i->src0 = IROperand::vreg(src);
    append(i);
    return d;
}

uint32_t IRBuilder::emit_binop(IROp op, uint32_t l, uint32_t r) noexcept {
    uint32_t d = new_vreg();
    IRInstr* i = make_instr(op);
    i->dst  = IROperand::vreg(d);
    i->src0 = IROperand::vreg(l);
    i->src1 = IROperand::vreg(r);
    append(i);
    return d;
}

uint32_t IRBuilder::emit_binopi(IROp op, uint32_t l, bword_t imm) noexcept {
    uint32_t ri = emit_loadi(imm);
    return emit_binop(op, l, ri);
}

uint32_t IRBuilder::emit_unop(IROp op, uint32_t src) noexcept {
    uint32_t d = new_vreg();
    IRInstr* i = make_instr(op);
    i->dst  = IROperand::vreg(d);
    i->src0 = IROperand::vreg(src);
    append(i);
    return d;
}

uint32_t IRBuilder::emit_load(uint32_t ptr) noexcept {
    uint32_t d = new_vreg();
    IRInstr* i = make_instr(IROp::LOAD);
    i->dst  = IROperand::vreg(d);
    i->src0 = IROperand::vreg(ptr);
    append(i);
    return d;
}

void IRBuilder::emit_store(uint32_t ptr, uint32_t val) noexcept {
    IRInstr* i = make_instr(IROp::STORE);
    i->dst  = IROperand::vreg(ptr); // DIRECCIÓN
    i->src0 = IROperand::vreg(val); // valor
    append(i);
}

uint32_t IRBuilder::emit_alloca(int n_words) noexcept {
    uint32_t d = new_vreg();
    IRInstr* i = make_instr(IROp::ALLOCA);
    i->dst  = IROperand::vreg(d);
    i->src0 = IROperand::make_imm((bword_t)n_words);
    append(i);
    return d;
}

void IRBuilder::emit_label(uint32_t id) noexcept {
    IRInstr* i = make_instr(IROp::LABEL);
    i->src0 = IROperand::label(id);
    append(i);
}

void IRBuilder::emit_jmp(uint32_t label_id) noexcept {
    IRInstr* i = make_instr(IROp::JMP);
    i->src0 = IROperand::label(label_id);
    append(i);
}

void IRBuilder::emit_jz(uint32_t cond, uint32_t label_id) noexcept {
    IRInstr* i = make_instr(IROp::JZ);
    i->src0 = IROperand::vreg(cond);
    i->src1 = IROperand::label(label_id);
    append(i);
}

void IRBuilder::emit_jnz(uint32_t cond, uint32_t label_id) noexcept {
    IRInstr* i = make_instr(IROp::JNZ);
    i->src0 = IROperand::vreg(cond);
    i->src1 = IROperand::label(label_id);
    append(i);
}

void IRBuilder::emit_arg(uint32_t val) noexcept {
    IRInstr* i = make_instr(IROp::ARG);
    i->src0 = IROperand::vreg(val);
    append(i);
}

uint32_t IRBuilder::emit_call(IROperand callee, int nargs) noexcept {
    uint32_t d = new_vreg();
    IRInstr* i = make_instr(IROp::CALL);
    i->dst  = IROperand::vreg(d);
    i->src0 = callee;
    i->src1 = IROperand::make_imm((bword_t)nargs);
    append(i);
    return d;
}

void IRBuilder::emit_ret(uint32_t val, bool has_val) noexcept {
    IRInstr* i = make_instr(IROp::RET);
    if (has_val) i->src0 = IROperand::vreg(val);
    append(i);
}

uint32_t IRBuilder::emit_global_ref(const char* name) noexcept {
    uint32_t d = new_vreg();
    IRInstr* i = make_instr(IROp::MOV);
    i->dst  = IROperand::vreg(d);
    i->src0 = IROperand::global(name);
    append(i);
    return d;
}

uint32_t IRBuilder::emit_addr_of_label(uint32_t label_id) noexcept {
    uint32_t d = new_vreg();
    IRInstr* i = make_instr(IROp::ADDR_OF_LABEL);
    i->dst  = IROperand::vreg(d);
    i->src0 = IROperand::label(label_id);
    append(i);
    return d;
}

void IRBuilder::emit_nop() noexcept {
    append(make_instr(IROp::NOP));
}
