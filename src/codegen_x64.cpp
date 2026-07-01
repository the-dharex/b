// bcomp/codegen_x64.cpp: generador de código nativo x86_64.

#include "bcomp/codegen_x64.hpp"
#include "bcomp/diagnostics.hpp"
#include <cstring>
#include <cstdio>
#include <cstdlib>

// ─────────────────────────────────────────────────────────────────────────────
// CódigoBuf
// ─────────────────────────────────────────────────────────────────────────────

void CodeBuf::init(Arena* a) noexcept {
    arena = a; data = nullptr; size = 0; cap = 0;
}

void CodeBuf::grow(uint32_t need) noexcept {
    uint32_t newcap = cap ? cap * 2 : 4096;
    while (newcap < size + need) newcap *= 2;
    uint8_t* nb = reinterpret_cast<uint8_t*>(arena->alloc_bytes(newcap));
    if (data && size) std::memcpy(nb, data, size);
    data = nb; cap = newcap;
}

void CodeBuf::emit8(uint8_t v) noexcept {
    if (size + 1 > cap) grow(1);
    data[size++] = v;
}
void CodeBuf::emit16(uint16_t v) noexcept {
    if (size + 2 > cap) grow(2);
    data[size]   = (uint8_t)(v);
    data[size+1] = (uint8_t)(v >> 8);
    size += 2;
}
void CodeBuf::emit32(uint32_t v) noexcept {
    if (size + 4 > cap) grow(4);
    data[size]   = (uint8_t)(v);
    data[size+1] = (uint8_t)(v >> 8);
    data[size+2] = (uint8_t)(v >> 16);
    data[size+3] = (uint8_t)(v >> 24);
    size += 4;
}
void CodeBuf::emit64(uint64_t v) noexcept {
    emit32((uint32_t)v); emit32((uint32_t)(v >> 32));
}
void CodeBuf::emit_bytes(const uint8_t* b, uint32_t n) noexcept {
    if (size + n > cap) grow(n);
    std::memcpy(data + size, b, n);
    size += n;
}
void CodeBuf::patch32(uint32_t at, uint32_t v) noexcept {
    data[at]   = (uint8_t)v;
    data[at+1] = (uint8_t)(v >> 8);
    data[at+2] = (uint8_t)(v >> 16);
    data[at+3] = (uint8_t)(v >> 24);
}
void CodeBuf::patch64(uint32_t at, uint64_t v) noexcept {
    patch32(at, (uint32_t)v); patch32(at+4, (uint32_t)(v>>32));
}

// ─────────────────────────────────────────────────────────────────────────────
// Constructor de objetos
// ─────────────────────────────────────────────────────────────────────────────

void ObjBuilder::init(Arena* a) noexcept {
    text.init(a); rodata.init(a); data.init(a); bss.init(a);
    n_syms = 0; n_relocs = 0; n_patches = 0;
    std::memset(label_offsets, 0xFF, sizeof(label_offsets));
}

void ObjBuilder::add_sym(const char* name, uint32_t off,
                         bool global, bool func, bool data_sym) noexcept {
    if (n_syms >= kMaxSyms) return;
    syms[n_syms++] = { name, off, global, func, data_sym };
}

void ObjBuilder::add_reloc(uint32_t off, RelocKind kind,
                            const char* sym, int64_t addend) noexcept {
    if (n_relocs >= kMaxRelocs) return;
    relocs[n_relocs++] = { off, kind, sym, addend };
}

void ObjBuilder::def_label(uint32_t id, uint32_t code_off) noexcept {
    if (id < kMaxLabels) label_offsets[id] = code_off;
}

void ObjBuilder::add_patch(uint32_t code_off, uint32_t label_id) noexcept {
    if (n_patches < kMaxPatches)
        patches[n_patches++] = { code_off, label_id };
}

void ObjBuilder::resolve_patches() noexcept {
    for (int i = 0; i < n_patches; ++i) {
        uint32_t lid = patches[i].label_id;
        if (lid >= kMaxLabels || label_offsets[lid] == 0xFFFFFFFF) continue;
        uint32_t target  = label_offsets[lid];
        uint32_t patch_at = patches[i].code_off;
        // Relativo a la PC: objetivo - (patch_at + 4)
        int32_t rel = (int32_t)(target - (patch_at + 4));
        text.patch32(patch_at, (uint32_t)rel);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Ayudantes de codificación de instrucciones x86_64
// ─────────────────────────────────────────────────────────────────────────────

uint8_t CodegenX64::rex(bool w, bool r, bool x, bool b) noexcept {
    return 0x40 | (w ? 8 : 0) | (r ? 4 : 0) | (x ? 2 : 0) | (b ? 1 : 0);
}
uint8_t CodegenX64::modrm(uint8_t mod, uint8_t reg, uint8_t rm) noexcept {
    return (mod << 6) | ((reg & 7) << 3) | (rm & 7);
}
uint8_t CodegenX64::sib(uint8_t sc, uint8_t idx, uint8_t base) noexcept {
    return (sc << 6) | ((idx & 7) << 3) | (base & 7);
}

// Todas las emisiones van a obj_.text
#define TEXT obj_.text

void CodegenX64::x64_nop() noexcept { TEXT.emit8(0x90); }
void CodegenX64::x64_ret() noexcept { TEXT.emit8(0xC3); }

void CodegenX64::x64_push(PhysReg r) noexcept {
    if (need_rex_b(r)) TEXT.emit8(rex(false,false,false,true));
    TEXT.emit8(0x50 | reg3(r));
}
void CodegenX64::x64_pop(PhysReg r) noexcept {
    if (need_rex_b(r)) TEXT.emit8(rex(false,false,false,true));
    TEXT.emit8(0x58 | reg3(r));
}

void CodegenX64::x64_mov_rr(PhysReg dst, PhysReg src) noexcept {
    // REX.W 89 /r (MOV r/m64, r64) — o 8B para la otra dirección
    TEXT.emit8(rex(true, need_rex_r(src), false, need_rex_b(dst)));
    TEXT.emit8(0x89); // MOV r/m64, r64
    TEXT.emit8(modrm(3, reg3(src), reg3(dst)));
}

void CodegenX64::x64_mov_ri(PhysReg dst, int64_t imm) noexcept {
    if (imm >= -0x80000000LL && imm <= 0x7FFFFFFFLL) {
        // MOV r64, imm32 con signo extendido (REX.W C7 /0 id)
        TEXT.emit8(rex(true, false, false, need_rex_b(dst)));
        TEXT.emit8(0xC7);
        TEXT.emit8(modrm(3, 0, reg3(dst)));
        TEXT.emit32((uint32_t)(int32_t)imm);
    } else {
        // MOVABS r64, imm64 (REX.W B8+rd io)
        TEXT.emit8(rex(true, false, false, need_rex_b(dst)));
        TEXT.emit8(0xB8 | reg3(dst));
        TEXT.emit64((uint64_t)imm);
    }
}

void CodegenX64::x64_mov_rm(PhysReg dst, PhysReg base, int32_t disp) noexcept {
    // MOV r64, [base+disp] (REX.W 8B /r)
    TEXT.emit8(rex(true, need_rex_r(dst), false, need_rex_b(base)));
    TEXT.emit8(0x8B);
    if (disp == 0 && reg3(base) != 5) {
        TEXT.emit8(modrm(0, reg3(dst), reg3(base)));
        if (reg3(base) == 4) TEXT.emit8(sib(0, 4, 4)); // SIB para RSP
    } else if (disp >= -128 && disp <= 127) {
        TEXT.emit8(modrm(1, reg3(dst), reg3(base)));
        if (reg3(base) == 4) TEXT.emit8(sib(0, 4, 4));
        TEXT.emit8((uint8_t)(int8_t)disp);
    } else {
        TEXT.emit8(modrm(2, reg3(dst), reg3(base)));
        if (reg3(base) == 4) TEXT.emit8(sib(0, 4, 4));
        TEXT.emit32((uint32_t)disp);
    }
}

void CodegenX64::x64_mov_mr(PhysReg base, int32_t disp, PhysReg src) noexcept {
    // MOV [base+disp], r64 (REX.W 89 /r)
    TEXT.emit8(rex(true, need_rex_r(src), false, need_rex_b(base)));
    TEXT.emit8(0x89);
    if (disp == 0 && reg3(base) != 5) {
        TEXT.emit8(modrm(0, reg3(src), reg3(base)));
        if (reg3(base) == 4) TEXT.emit8(sib(0, 4, 4));
    } else if (disp >= -128 && disp <= 127) {
        TEXT.emit8(modrm(1, reg3(src), reg3(base)));
        if (reg3(base) == 4) TEXT.emit8(sib(0, 4, 4));
        TEXT.emit8((uint8_t)(int8_t)disp);
    } else {
        TEXT.emit8(modrm(2, reg3(src), reg3(base)));
        if (reg3(base) == 4) TEXT.emit8(sib(0, 4, 4));
        TEXT.emit32((uint32_t)disp);
    }
}

void CodegenX64::x64_lea_rip(PhysReg dst, const char* sym, int64_t add) noexcept {
    // LEA dst, [RIP + sym] - emitir reubicación
    TEXT.emit8(rex(true, need_rex_r(dst), false, false));
    TEXT.emit8(0x8D);
    TEXT.emit8(modrm(0, reg3(dst), 5)); // mod=0, rm=5 → RIP-relativo
    uint32_t reloc_off = TEXT.pos();
    TEXT.emit32(0); // marcador de posición
    obj_.add_reloc(reloc_off, RelocKind::REL32, sym, add - 4);
}

void CodegenX64::x64_add_rr(PhysReg dst, PhysReg src) noexcept {
    TEXT.emit8(rex(true, need_rex_r(src), false, need_rex_b(dst)));
    TEXT.emit8(0x01); TEXT.emit8(modrm(3, reg3(src), reg3(dst)));
}
void CodegenX64::x64_add_ri(PhysReg dst, int32_t imm) noexcept {
    TEXT.emit8(rex(true, false, false, need_rex_b(dst)));
    if (imm >= -128 && imm <= 127) {
        TEXT.emit8(0x83); TEXT.emit8(modrm(3, 0, reg3(dst)));
        TEXT.emit8((uint8_t)(int8_t)imm);
    } else {
        TEXT.emit8(0x81); TEXT.emit8(modrm(3, 0, reg3(dst)));
        TEXT.emit32((uint32_t)imm);
    }
}
void CodegenX64::x64_sub_rr(PhysReg dst, PhysReg src) noexcept {
    TEXT.emit8(rex(true, need_rex_r(src), false, need_rex_b(dst)));
    TEXT.emit8(0x29); TEXT.emit8(modrm(3, reg3(src), reg3(dst)));
}
void CodegenX64::x64_sub_ri(PhysReg dst, int32_t imm) noexcept {
    TEXT.emit8(rex(true, false, false, need_rex_b(dst)));
    if (imm >= -128 && imm <= 127) {
        TEXT.emit8(0x83); TEXT.emit8(modrm(3, 5, reg3(dst)));
        TEXT.emit8((uint8_t)(int8_t)imm);
    } else {
        TEXT.emit8(0x81); TEXT.emit8(modrm(3, 5, reg3(dst)));
        TEXT.emit32((uint32_t)imm);
    }
}
void CodegenX64::x64_imul_rr(PhysReg dst, PhysReg src) noexcept {
    // IMUL dst, origen (REX.W 0F AF /r)
    TEXT.emit8(rex(true, need_rex_r(dst), false, need_rex_b(src)));
    TEXT.emit8(0x0F); TEXT.emit8(0xAF);
    TEXT.emit8(modrm(3, reg3(dst), reg3(src)));
}
void CodegenX64::x64_idiv_r(PhysReg src) noexcept {
    // CQO: firmar y extender RAX a RDX:RAX
    TEXT.emit8(rex(true,false,false,false)); TEXT.emit8(0x99);
    // IDIV src
    TEXT.emit8(rex(true, false, false, need_rex_b(src)));
    TEXT.emit8(0xF7); TEXT.emit8(modrm(3, 7, reg3(src)));
}
void CodegenX64::x64_and_rr(PhysReg dst, PhysReg src) noexcept {
    TEXT.emit8(rex(true, need_rex_r(src), false, need_rex_b(dst)));
    TEXT.emit8(0x21); TEXT.emit8(modrm(3, reg3(src), reg3(dst)));
}
void CodegenX64::x64_or_rr(PhysReg dst, PhysReg src) noexcept {
    TEXT.emit8(rex(true, need_rex_r(src), false, need_rex_b(dst)));
    TEXT.emit8(0x09); TEXT.emit8(modrm(3, reg3(src), reg3(dst)));
}
void CodegenX64::x64_xor_rr(PhysReg dst, PhysReg src) noexcept {
    TEXT.emit8(rex(true, need_rex_r(src), false, need_rex_b(dst)));
    TEXT.emit8(0x31); TEXT.emit8(modrm(3, reg3(src), reg3(dst)));
}
void CodegenX64::x64_not_r(PhysReg r) noexcept {
    TEXT.emit8(rex(true,false,false,need_rex_b(r)));
    TEXT.emit8(0xF7); TEXT.emit8(modrm(3,2,reg3(r)));
}
void CodegenX64::x64_neg_r(PhysReg r) noexcept {
    TEXT.emit8(rex(true,false,false,need_rex_b(r)));
    TEXT.emit8(0xF7); TEXT.emit8(modrm(3,3,reg3(r)));
}
void CodegenX64::x64_shl_rcx(PhysReg dst) noexcept {
    TEXT.emit8(rex(true,false,false,need_rex_b(dst)));
    TEXT.emit8(0xD3); TEXT.emit8(modrm(3,4,reg3(dst)));
}
void CodegenX64::x64_sar_rcx(PhysReg dst) noexcept {
    TEXT.emit8(rex(true,false,false,need_rex_b(dst)));
    TEXT.emit8(0xD3); TEXT.emit8(modrm(3,7,reg3(dst)));
}
void CodegenX64::x64_cmp_rr(PhysReg a, PhysReg b) noexcept {
    TEXT.emit8(rex(true, need_rex_r(a), false, need_rex_b(b)));
    TEXT.emit8(0x3B);
    TEXT.emit8(modrm(3, reg3(a), reg3(b)));
}
void CodegenX64::x64_cmp_ri(PhysReg a, int32_t imm) noexcept {
    TEXT.emit8(rex(true,false,false,need_rex_b(a)));
    if (imm >= -128 && imm <= 127) {
        TEXT.emit8(0x83); TEXT.emit8(modrm(3,7,reg3(a)));
        TEXT.emit8((uint8_t)(int8_t)imm);
    } else {
        TEXT.emit8(0x81); TEXT.emit8(modrm(3,7,reg3(a)));
        TEXT.emit32((uint32_t)imm);
    }
}
void CodegenX64::x64_test_rr(PhysReg a, PhysReg b) noexcept {
    TEXT.emit8(rex(true,need_rex_r(b),false,need_rex_b(a)));
    TEXT.emit8(0x85); TEXT.emit8(modrm(3,reg3(b),reg3(a)));
}
void CodegenX64::x64_setcc(PhysReg dst, uint8_t cc) noexcept {
    // SETcc al (REX 0F 9X /0) luego MOVZX dst, al
    // Emitir para RAX primero, luego mover
    if (need_rex_b(dst)) TEXT.emit8(rex(false,false,false,true));
    TEXT.emit8(0x0F); TEXT.emit8(0x90 | cc); TEXT.emit8(modrm(3,0,reg3(dst)));
    // MOVZX r64, r8 (REX.W 0F B6 /r) — byte de extensión cero a qword
    TEXT.emit8(rex(true,need_rex_r(dst),false,need_rex_b(dst)));
    TEXT.emit8(0x0F); TEXT.emit8(0xB6);
    TEXT.emit8(modrm(3,reg3(dst),reg3(dst)));
}

void CodegenX64::x64_jmp_rel32(uint32_t label_id) noexcept {
    TEXT.emit8(0xE9);
    uint32_t patch_at = TEXT.pos();
    TEXT.emit32(0); // marcador de posición
    obj_.add_patch(patch_at, label_id);
}
void CodegenX64::x64_jcc_rel32(uint8_t cc, uint32_t label_id) noexcept {
    TEXT.emit8(0x0F); TEXT.emit8(0x80 | cc);
    uint32_t patch_at = TEXT.pos();
    TEXT.emit32(0);
    obj_.add_patch(patch_at, label_id);
}

void CodegenX64::x64_call_rel32(const char* sym) noexcept {
    TEXT.emit8(0xE8);
    uint32_t reloc_off = TEXT.pos();
    TEXT.emit32(0);
    obj_.add_reloc(reloc_off, RelocKind::PLT32, sym, -4);
}
void CodegenX64::x64_call_r(PhysReg r) noexcept {
    if (need_rex_b(r)) TEXT.emit8(rex(false,false,false,true));
    TEXT.emit8(0xFF); TEXT.emit8(modrm(3,2,reg3(r)));
}

// ── Convención de llamada ──────────────────────────── ────────────────────────────
PhysReg CodegenX64::arg_reg(int i) noexcept {
    // Sistem V: RDI RSI RDX RCX R8 R9
    // Windows: RCX RDX R8 R9
    static const PhysReg sysv[] = {
        PhysReg::RDI, PhysReg::RSI, PhysReg::RDX,
        PhysReg::RCX, PhysReg::R8,  PhysReg::R9
    };
    static const PhysReg win[] = {
        PhysReg::RCX, PhysReg::RDX, PhysReg::R8, PhysReg::R9
    };
    if (windows_) {
        if (i < 4) return win[i];
    } else {
        if (i < 6) return sysv[i];
    }
    return PhysReg::NONE; // pasado de pila
}

int CodegenX64::n_arg_regs() noexcept {
    return windows_ ? 4 : 6;
}

// ── Cargar/almacenar vreg con soporte para derrames ──────────────────── ────────────────────
PhysReg CodegenX64::load_vreg(uint32_t v, PhysReg scratch,
                               const RegAllocResult& ra) noexcept {
    PhysReg preg; int32_t spoff;
    if (!ra.lookup(v, &preg, &spoff)) return scratch; // desconocido → rasguño
    if (preg != PhysReg::NONE) return preg;
    // Derramado: cargar desde la pila
    x64_mov_rm(scratch, PhysReg::RBP, spoff);
    return scratch;
}

void CodegenX64::store_vreg(uint32_t v, PhysReg src,
                             const RegAllocResult& ra) noexcept {
    PhysReg preg; int32_t spoff;
    if (!ra.lookup(v, &preg, &spoff)) return;
    if (preg != PhysReg::NONE) {
        if (preg != src) x64_mov_rr(preg, src);
        return;
    }
    x64_mov_mr(PhysReg::RBP, spoff, src);
}
