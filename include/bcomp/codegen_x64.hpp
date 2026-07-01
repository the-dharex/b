#pragma once
// bcomp/codegen_x64.hpp: generador de código nativo x86_64.

#include "ir.hpp"
#include "regalloc.hpp"
#include "arena.hpp"
#include <cstdint>
#include <cstdio>

// ── Formato de salida ────────────────────────────── ───────────────────────────────
enum class ObjFormat : uint8_t { ELF64, MACHO64, PE_COFF };

// ── Búfer de código: flujo de bytes creciente en la arena ───────────────────────────
struct CodeBuf {
    uint8_t* data  = nullptr;
    uint32_t size  = 0;
    uint32_t cap   = 0;
    Arena*   arena = nullptr;

    void init(Arena* a) noexcept;
    void emit8 (uint8_t  v) noexcept;
    void emit16(uint16_t v) noexcept;
    void emit32(uint32_t v) noexcept;
    void emit64(uint64_t v) noexcept;
    void emit_bytes(const uint8_t* b, uint32_t n) noexcept;
    uint32_t pos() const noexcept { return size; }
    // Parchear un valor de 32 bits en el desplazamiento `at`
    void patch32(uint32_t at, uint32_t v) noexcept;
    void patch64(uint32_t at, uint64_t v) noexcept;
private:
    void grow(uint32_t need) noexcept;
};

// ── Entrada de reubicación ───────────────────────────── ─────────────────────────────
enum class RelocKind : uint8_t {
    ABS64,      // dirección absoluta de 64 bits
    REL32,      // Relativo a la PC de 32 bits (desplazamiento desde el final del campo de reubicación)
    PLT32,      // Relativo a PLT de 32 bits (para llamadas de función a través de PLT)
    GOTPCREL32, // Relativo a GOT-PC de 32 bits
};

struct RelocEntry {
    uint32_t    offset;    // desplazamiento de bytes en la sección
    RelocKind   kind;
    const char* sym_name;  // símbolo de destino
    int64_t     addend;    // para reubicaciones RELA (ELF)
};

// ── Entrada de símbolo ────────────────────────────── ───────────────────────────────
struct SymEntry {
    const char* name;
    uint32_t    offset;    // desplazamiento de bytes en .text (o .data)
    bool        is_global; // exportado (no estático)
    bool        is_func;
    bool        is_data;
};

// ── Generador de archivos de objetos ─────────────────────────── ────────────────────────────
struct ObjBuilder {
    static constexpr int kMaxSyms   = 512;
    static constexpr int kMaxRelocs = 2048;
    static constexpr int kMaxLabels = 2048; // ID de etiqueta IR → compensación de código

    CodeBuf text;          // sección .texto
    CodeBuf rodata;        // Sección .rodata (literales de cadena, datos constantes)
    CodeBuf data;          // Sección .data (globales mutables)
    CodeBuf bss;           // Sección .bss (globales inicializados a cero)

    SymEntry   syms  [kMaxSyms];
    int        n_syms = 0;
    RelocEntry relocs[kMaxRelocs];
    int        n_relocs = 0;

    // Mapa de etiquetas por función (ID de etiqueta IR → compensación de código)
    uint32_t label_offsets[kMaxLabels];
    // Pendientes de saltos hacia adelante para parchear
    struct PatchSite { uint32_t code_off; uint32_t label_id; };
    static constexpr int kMaxPatches = 2048;
    PatchSite patches[kMaxPatches];
    int       n_patches = 0;

    void init(Arena* a) noexcept;
    void add_sym  (const char* name, uint32_t off, bool global, bool func, bool data_sym) noexcept;
    void add_reloc(uint32_t off, RelocKind kind, const char* sym, int64_t addend) noexcept;
    void def_label(uint32_t id, uint32_t code_off) noexcept;
    void add_patch(uint32_t code_off, uint32_t label_id) noexcept;
    void resolve_patches() noexcept; // arreglar saltos hacia adelante

    // Escribir el archivo objeto final
    bool write_elf64 (std::FILE* f) noexcept;
    bool write_macho64(std::FILE* f) noexcept;
    bool write_pe_coff(std::FILE* f) noexcept;
};

// ── código x86_64 ───────────────────────────── ──────────────────────────────
class CodegenX64 {
public:
    void init(Arena* arena, ObjFormat fmt, bool verbose) noexcept;

    // Generar archivo objeto para todo el programa.
    bool emit_program(IRProgram* prog, std::FILE* out) noexcept;

private:
    // ── Función codegen ─────────────────────────── ───────────────────────────
    void emit_func  (IRFunction* f) noexcept;
    void emit_prologue(IRFunction* f, const RegAllocResult& ra, int frame_size) noexcept;
    void emit_epilogue(IRFunction* f, const RegAllocResult& ra, int frame_size) noexcept;
    void emit_instr   (IRInstr* ins, const RegAllocResult& ra,
                       IRFunction* f, uint32_t pos) noexcept;

    // ── Datos globales ───────────────────────────── ──────────────────────────────
    void emit_globals(IRProgram* prog) noexcept;
    void emit_c_main_entry() noexcept;  // emitir C main() → brt_init + b_main(0);
    void emit_string_data(IRProgram* prog) noexcept;

    // ── Materialización del operando ─────────────────────── ────────────────────────
    // Cargue un vreg en un registro físico (puede emitir MOV desde la memoria si se derrama).
    // Devuelve el PhysReg real utilizado (puede ser un registro temporal).
    PhysReg load_vreg (uint32_t v, PhysReg scratch,
                       const RegAllocResult& ra) noexcept;
    void    store_vreg(uint32_t v, PhysReg src,
                       const RegAllocResult& ra) noexcept;

    // ── emisores de instrucciones x86_64 ───────────────────── ──────────────────────
    void x64_push(PhysReg r) noexcept;
    void x64_pop (PhysReg r) noexcept;
    void x64_mov_rr  (PhysReg dst, PhysReg src)         noexcept; // movimiento dst, src
    void x64_mov_ri  (PhysReg dst, int64_t imm)         noexcept; // mov horario, imm64
    void x64_mov_rm  (PhysReg dst, PhysReg base, int32_t disp) noexcept; // mov horario, [base+disp]
    void x64_mov_mr  (PhysReg base, int32_t disp, PhysReg src) noexcept; // mov [base+disp], origen
    void x64_mov_rip (PhysReg dst, const char* sym, int64_t add) noexcept; // plomo dst,[rip+sym]
    void x64_lea_rip (PhysReg dst, const char* sym, int64_t add) noexcept;
    void x64_add_rr  (PhysReg dst, PhysReg src)         noexcept;
    void x64_add_ri  (PhysReg dst, int32_t imm)         noexcept;
    void x64_sub_rr  (PhysReg dst, PhysReg src)         noexcept;
    void x64_sub_ri  (PhysReg dst, int32_t imm)         noexcept;
    void x64_imul_rr (PhysReg dst, PhysReg src)         noexcept;
    void x64_idiv_r  (PhysReg src)                      noexcept; // cqo; idiv src
    void x64_and_rr  (PhysReg dst, PhysReg src)         noexcept;
    void x64_or_rr   (PhysReg dst, PhysReg src)         noexcept;
    void x64_xor_rr  (PhysReg dst, PhysReg src)         noexcept;
    void x64_not_r   (PhysReg r)                        noexcept;
    void x64_neg_r   (PhysReg r)                        noexcept;
    void x64_shl_rcx (PhysReg dst)                      noexcept; // shl dst, cl
    void x64_sar_rcx (PhysReg dst)                      noexcept; // sar dst, cl
    void x64_cmp_rr  (PhysReg a, PhysReg b)             noexcept;
    void x64_cmp_ri  (PhysReg a, int32_t imm)           noexcept;
    void x64_test_rr (PhysReg a, PhysReg b)             noexcept;
    void x64_setcc   (PhysReg dst, uint8_t cc)          noexcept; // establecerXXal; movzx
    void x64_jmp_rel32(uint32_t label_id)               noexcept;
    void x64_jcc_rel32(uint8_t cc, uint32_t label_id)   noexcept;
    void x64_call_rel32(const char* sym)                noexcept;
    void x64_call_r  (PhysReg r)                        noexcept;
    void x64_ret     ()                                  noexcept;
    void x64_nop     ()                                  noexcept;

    // Ayudantes del prefijo REX
    uint8_t rex(bool w, bool r, bool x, bool b) noexcept;
    uint8_t modrm(uint8_t mod, uint8_t reg, uint8_t rm) noexcept;
    uint8_t sib  (uint8_t sc,  uint8_t idx, uint8_t base) noexcept;

    bool     need_rex_r(PhysReg r) noexcept { return (int)r >= 8; }
    bool     need_rex_b(PhysReg r) noexcept { return (int)r >= 8; }
    uint8_t  reg3(PhysReg r)       noexcept { return (int)r & 7; }

    // Llamar a los ayudantes de la convención
    PhysReg arg_reg(int i) noexcept; // i-ésimo registro de argumento (basado en 0)
    int     n_arg_regs()   noexcept; // registros totales de argumentos

    // Registros de scratch (no en el conjunto asignable, seguro para golpear)
    static constexpr PhysReg kScratch0 = PhysReg::RAX;
    static constexpr PhysReg kScratch1 = PhysReg::R11; // segundo rasguño

    Arena*      arena_    = nullptr;
    ObjFormat   fmt_      = ObjFormat::ELF64;
    bool        windows_  = false;   // verdadero → Microsoft x64 ABI
    bool        verbose_  = false;
    ObjBuilder  obj_;
    RegAlloc    ralloc_;
    int32_t     next_alloca_      = -8;  // ptr de impacto ALLOCA por función
    int32_t     caller_save_base_ = -8;  // base para el área de derrames para guardar llamadas (debajo del marco)
    int         frame_size_       = 0;   // tamaño del marco de la función actual (para el epílogo)
};
