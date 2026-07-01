// bcomp/codegen_x64_emit.cpp — Emisión de funciones + escritores de archivos objeto.
#include "bcomp/codegen_x64.hpp"
#include "bcomp/diagnostics.hpp"
#include <cstring>
#include <cstdio>

// ─────────────────────────────────────────────────────────────────────────────
// init + emit_program
// ─────────────────────────────────────────────────────────────────────────────

void CodegenX64::init(Arena* arena, ObjFormat fmt, bool verbose) noexcept {
    arena_   = arena;
    fmt_     = fmt;
    verbose_ = verbose;
    windows_ = (fmt == ObjFormat::PE_COFF);
    obj_.init(arena);
}

bool CodegenX64::emit_program(IRProgram* prog, std::FILE* out) noexcept {
    // Emitir literales de cadena y datos globales primero
    emit_string_data(prog);
    emit_globals(prog);

    bool has_main = false;
    for (IRFunction* f = prog->functions; f; f = f->next) {
        emit_func(f);
        if (f->name && std::strcmp(f->name, "b_main") == 0) has_main = true;
    }

    if (has_main) emit_c_main_entry();

    // Escribir archivo objeto
    switch (fmt_) {
        case ObjFormat::ELF64:   return obj_.write_elf64(out);
        case ObjFormat::MACHO64: return obj_.write_macho64(out);
        case ObjFormat::PE_COFF: return obj_.write_pe_coff(out);
    }
    return false;
}

// ─────────────────────────────────────────────────────────────────────────────
// Emisión de datos globales
// ─────────────────────────────────────────────────────────────────────────────

void CodegenX64::emit_string_data(IRProgram* prog) noexcept {
    for (IRGlobal* g = prog->globals; g; g = g->next) {
        if (std::strncmp(g->name, "b_str_", 6) != 0) continue;
        uint32_t off = obj_.rodata.pos();
        obj_.add_sym(g->name, off, false, false, true);
        for (int i = 0; i < g->n_inits; ++i)
            obj_.rodata.emit64((uint64_t)g->init_vals[i]);
    }
}

void CodegenX64::emit_globals(IRProgram* prog) noexcept {
    for (IRGlobal* g = prog->globals; g; g = g->next) {
        if (std::strncmp(g->name, "b_str_", 6) == 0) continue; // ya hecho
        if (g->is_func) continue;
        bool all_zero = true;
        for (int i = 0; i < g->n_inits && all_zero; ++i)
            if (g->init_vals && g->init_vals[i] != 0) all_zero = false;

        if (all_zero && g->n_words > 0) {
            uint32_t off = obj_.bss.pos();
            for (int i = 0; i < g->n_words; ++i) obj_.bss.emit64(0);
            obj_.add_sym(g->name, off, true, false, true);
        } else {
            uint32_t off = obj_.data.pos();
            obj_.add_sym(g->name, off, true, false, true);
            for (int i = 0; i < g->n_words; ++i) {
                bword_t val = (g->init_vals && i < g->n_inits) ? g->init_vals[i] : 0;
                obj_.data.emit64((uint64_t)val);
            }
        }
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Emisión de funciones
// ─────────────────────────────────────────────────────────────────────────────

void CodegenX64::emit_func(IRFunction* f) noexcept {
    // Ejecutar el asignador de registros
    RegAllocResult ra;
    ralloc_.run(f, &ra, windows_);

    // Calcular el tamaño total del marco (frame):
    //   slots de spill (del regalloc) + slots de ALLOCA (del escaneo del IR)
    int alloca_words = 0;
    for (IRInstr* scan = f->head; scan; scan = scan->next)
        if (scan->op == IROp::ALLOCA)
            alloca_words += (int)scan->src0.imm;
    int callee_area = ra.n_callee_saved_used * (int)kWordSize;
    int frame_size = callee_area + ra.stack_size + 8
                    + 20 * (int)kWordSize
                    + alloca_words * (int)kWordSize
                    + 16; // margen de seguridad de alineación
    // Alinear a 16 bytes
    frame_size = ((frame_size + 15) / 16) * 16;
    if (frame_size < 64) frame_size = 64; // marco mínimo

    // Registrar el símbolo de la función
    uint32_t func_off = obj_.text.pos();
    bool is_main = (f->name && std::strcmp(f->name, "b_main") == 0);
    obj_.add_sym(f->name, func_off, true, true, false);

    if (verbose_)
        std::fprintf(stderr, "bcomp: x64: emit %s (vregs=%u frame=%d)\n",
                     f->name, f->n_vregs, frame_size);

    // Reiniciar el estado por función.
    next_alloca_      = -((int32_t)callee_area + (int32_t)ra.stack_size + 8
                           + 20 * (int32_t)kWordSize);
    caller_save_base_ = -((int32_t)callee_area + (int32_t)ra.stack_size + 8);
    frame_size_       = frame_size;
    std::memset(obj_.label_offsets, 0xFF, sizeof(obj_.label_offsets));
    obj_.n_patches = 0;

    // Prólogo
    emit_prologue(f, ra, frame_size);

    // Instrucciones
    {
        uint32_t pos = 0;
        for (IRInstr* ins = f->head; ins; ins = ins->next, ++pos)
            emit_instr(ins, ra, f, pos);
    }

    // Resolver etiquetas hacia adelante (forward labels)
    obj_.resolve_patches();
}

void CodegenX64::emit_prologue(IRFunction* f, const RegAllocResult& ra,
                                int frame_size) noexcept {
    x64_push(PhysReg::RBP);
    x64_mov_rr(PhysReg::RBP, PhysReg::RSP);

    if (frame_size > 0) x64_sub_ri(PhysReg::RSP, frame_size);

    // Windows: el shadow space de 32 bytes está incluido en frame_size.

    // Guardar los registros callee-saved en sus slots dedicados del marco
    for (int i = 0; i < ra.n_callee_saved_used; ++i) {
        int32_t slot = -((int32_t)(i + 1) * (int32_t)kWordSize);
        x64_mov_mr(PhysReg::RBP, slot, ra.callee_saved_used[i]);
    }

    {
        PhysReg nargs_src = arg_reg(0);
        store_vreg(0, nargs_src, ra);
    }
    int ai = 1;
    IRParam* first_user = f->params ? f->params->next : nullptr;
    for (IRParam* p = first_user; p; p = p->next, ++ai) {
        PhysReg src = arg_reg(ai);
        if (src != PhysReg::NONE) {
            store_vreg(p->vreg_idx, src, ra);
        } else {
            int stack_arg_off = 16 + (ai - n_arg_regs()) * 8;
            x64_mov_rm(kScratch0, PhysReg::RBP, stack_arg_off);
            store_vreg(p->vreg_idx, kScratch0, ra);
        }
    }
}

void CodegenX64::emit_epilogue(IRFunction* /*f*/, const RegAllocResult& ra,
                               int /*frame_size*/) noexcept {
    // Restaurar los registros callee-saved desde sus slots del marco (orden inverso)
    for (int i = ra.n_callee_saved_used - 1; i >= 0; --i) {
        int32_t slot = -((int32_t)(i + 1) * (int32_t)kWordSize);
        x64_mov_rm(ra.callee_saved_used[i], PhysReg::RBP, slot);
    }
    // `leave` = mov rsp, rbp; pop rbp  — limpia todo el marco en un solo paso
    obj_.text.emit8(0xC9); // LEAVE
    x64_ret();
}

// ─────────────────────────────────────────────────────────────────────────────
// Instrucción IR -> código máquina x86_64
// ─────────────────────────────────────────────────────────────────────────────

// Códigos de condición para Jcc / SETcc de x86_64
static constexpr uint8_t CC_E  = 0x4; // igual / cero
static constexpr uint8_t CC_NE = 0x5; // no igual
static constexpr uint8_t CC_L  = 0xC; // menor (con signo)
static constexpr uint8_t CC_LE = 0xE; // menor o igual (con signo)
static constexpr uint8_t CC_G  = 0xF; // mayor (con signo)
static constexpr uint8_t CC_GE = 0xD; // mayor o igual (con signo)
static constexpr uint8_t CC_Z  = 0x4; // cero (igual que E)
static constexpr uint8_t CC_NZ = 0x5; // no cero

void CodegenX64::emit_instr(IRInstr* ins, const RegAllocResult& ra,
                             IRFunction* f, uint32_t pos) noexcept {
    switch (ins->op) {

        case IROp::NOP: x64_nop(); break;

        case IROp::LABEL: {
            uint32_t lid = ins->src0.idx;
            obj_.def_label(lid, obj_.text.pos());
            break;
        }

        case IROp::LOADI: {
            bword_t imm = ins->src0.imm;
            x64_mov_ri(kScratch0, (int64_t)imm);
            store_vreg(ins->dst.idx, kScratch0, ra);
            break;
        }

        case IROp::MOV: {
            if (ins->src0.is_global()) {
                // LEA dst, [RIP + global_sym]
                x64_lea_rip(kScratch0, ins->src0.name, 0);
                store_vreg(ins->dst.idx, kScratch0, ra);
            } else {
                PhysReg src = load_vreg(ins->src0.idx, kScratch0, ra);
                store_vreg(ins->dst.idx, src, ra);
            }
            break;
        }

        case IROp::ADD: case IROp::SUB: case IROp::AND:
        case IROp::OR:  case IROp::XOR: {
            PhysReg lv = load_vreg(ins->src0.idx, kScratch0, ra);
            PhysReg rv = load_vreg(ins->src1.idx, kScratch1, ra);
            // dst = lv op rv — usar RAX como registro de trabajo
            x64_mov_rr(kScratch0, lv);
            switch (ins->op) {
                case IROp::ADD: x64_add_rr(kScratch0, rv); break;
                case IROp::SUB: x64_sub_rr(kScratch0, rv); break;
                case IROp::AND: x64_and_rr(kScratch0, rv); break;
                case IROp::OR:  x64_or_rr (kScratch0, rv); break;
                case IROp::XOR: x64_xor_rr(kScratch0, rv); break;
                default: break;
            }
            store_vreg(ins->dst.idx, kScratch0, ra);
            break;
        }

        case IROp::MUL: {
            // IMUL dst, src
            PhysReg lv = load_vreg(ins->src0.idx, kScratch0, ra);
            PhysReg rv = load_vreg(ins->src1.idx, kScratch1, ra);
            x64_mov_rr(kScratch0, lv);
            x64_imul_rr(kScratch0, rv);
            store_vreg(ins->dst.idx, kScratch0, ra);
            break;
        }

        case IROp::DIV:
        case IROp::MOD: {
            // IDIV: dividendo en RDX:RAX, divisor en src1
            PhysReg lv = load_vreg(ins->src0.idx, kScratch0, ra);
            PhysReg rv = load_vreg(ins->src1.idx, kScratch1, ra);
            // Mover el dividendo a RAX
            if (lv != PhysReg::RAX) x64_mov_rr(PhysReg::RAX, lv);
            // Mover el divisor a R11 si es necesario
            if (rv == PhysReg::RDX) {
                x64_mov_rr(PhysReg::R11, rv);
                rv = PhysReg::R11;
            }
            x64_idiv_r(rv); // también emite CQO
            PhysReg res = (ins->op == IROp::DIV) ? PhysReg::RAX : PhysReg::RDX;
            store_vreg(ins->dst.idx, res, ra);
            break;
        }

        case IROp::SHL:
        case IROp::SHR: {
            // SHL/SAR dst, CL — el conteo del desplazamiento debe estar en CL
            PhysReg lv = load_vreg(ins->src0.idx, kScratch0, ra);
            PhysReg rv = load_vreg(ins->src1.idx, kScratch1, ra);
            x64_mov_rr(kScratch0, lv);
            // Mover el conteo a RCX
            if (rv != PhysReg::RCX) x64_mov_rr(PhysReg::RCX, rv);
            if (ins->op == IROp::SHL) x64_shl_rcx(kScratch0);
            else                      x64_sar_rcx(kScratch0);
            store_vreg(ins->dst.idx, kScratch0, ra);
            break;
        }

        case IROp::NEG: {
            PhysReg v = load_vreg(ins->src0.idx, kScratch0, ra);
            x64_mov_rr(kScratch0, v);
            x64_neg_r(kScratch0);
            store_vreg(ins->dst.idx, kScratch0, ra);
            break;
        }
        case IROp::NOT: {
            PhysReg v = load_vreg(ins->src0.idx, kScratch0, ra);
            x64_mov_rr(kScratch0, v);
            x64_not_r(kScratch0);
            store_vreg(ins->dst.idx, kScratch0, ra);
            break;
        }
        case IROp::LNOT: {
            // !v -> (v == 0) ? 1 : 0
            PhysReg v = load_vreg(ins->src0.idx, kScratch0, ra);
            x64_test_rr(v, v);
            x64_setcc(kScratch0, CC_E);
            store_vreg(ins->dst.idx, kScratch0, ra);
            break;
        }

        case IROp::EQ: case IROp::NE:
        case IROp::LT: case IROp::LE:
        case IROp::GT: case IROp::GE: {
            PhysReg lv = load_vreg(ins->src0.idx, kScratch0, ra);
            PhysReg rv = load_vreg(ins->src1.idx, kScratch1, ra);
            x64_cmp_rr(lv, rv);
            uint8_t cc = CC_E;
            switch (ins->op) {
                case IROp::EQ: cc = CC_E;  break;
                case IROp::NE: cc = CC_NE; break;
                case IROp::LT: cc = CC_L;  break;
                case IROp::LE: cc = CC_LE; break;
                case IROp::GT: cc = CC_G;  break;
                case IROp::GE: cc = CC_GE; break;
                default: break;
            }
            x64_setcc(kScratch0, cc);
            store_vreg(ins->dst.idx, kScratch0, ra);
            break;
        }

        case IROp::LOAD: {
            PhysReg addr = load_vreg(ins->src0.idx, kScratch0, ra);
            // MOV dst, [addr]
            x64_mov_rm(kScratch0, addr, 0);
            store_vreg(ins->dst.idx, kScratch0, ra);
            break;
        }

        case IROp::STORE: {
            PhysReg addr = load_vreg(ins->dst.idx,  kScratch0, ra);
            PhysReg val  = load_vreg(ins->src0.idx, kScratch1, ra);
            x64_mov_mr(addr, 0, val);
            break;
        }

        case IROp::ALLOCA: {
            // Asignar un slot en la pila; dst = dirección relativa a RBP.
            int n_words = (int)ins->src0.imm;
            next_alloca_ -= n_words * (int32_t)kWordSize;
            // LEA scratch0, [RBP + offset]
            x64_mov_rr(kScratch0, PhysReg::RBP);
            x64_add_ri(kScratch0, next_alloca_);
            store_vreg(ins->dst.idx, kScratch0, ra);
            break;
        }

        case IROp::JMP:
            x64_jmp_rel32(ins->src0.idx);
            break;

        case IROp::JZ: {
            PhysReg cond = load_vreg(ins->src0.idx, kScratch0, ra);
            x64_test_rr(cond, cond);
            x64_jcc_rel32(CC_Z, ins->src1.idx);
            break;
        }
        case IROp::JNZ: {
            PhysReg cond = load_vreg(ins->src0.idx, kScratch0, ra);
            x64_test_rr(cond, cond);
            x64_jcc_rel32(CC_NZ, ins->src1.idx);
            break;
        }

        case IROp::ARG:
            // Los argumentos se recogen y emiten en CALL; se omite aquí.
            break;

        case IROp::CALL: {
            // ── Caller-save ──────────────────────────────────────────────────
            static const PhysReg sysv_cs[] = {
                PhysReg::RCX, PhysReg::RDX, PhysReg::RSI, PhysReg::RDI,
                PhysReg::R8,  PhysReg::R9,  PhysReg::R10
            };
            static const PhysReg win_cs[] = {
                PhysReg::RCX, PhysReg::RDX, PhysReg::R8, PhysReg::R9, PhysReg::R10
            };
            const PhysReg* cs_set = windows_ ? win_cs : sysv_cs;
            int            n_cs   = windows_ ? 5 : 7;

            struct SavedReg { PhysReg preg; int32_t slot; };
            SavedReg saved[12];
            int      n_saved = 0;

            for (int ii = 0; ii < ra.n_intervals && n_saved < 12; ++ii) {
                const LiveInterval& lv = ra.intervals[ii];
                if (lv.preg == PhysReg::NONE || !lv.crosses_call) continue;
                if (!(lv.start < pos && lv.end > pos)) continue;
                bool is_arg_reg = false;
                for (int ai2 = 0; ai2 < ins->n_arg_vregs && ai2 < n_arg_regs(); ++ai2)
                    if (arg_reg(ai2) == lv.preg) { is_arg_reg = true; break; }
                if (is_arg_reg) continue;
                bool is_caller_saved = false;
                for (int ci = 0; ci < n_cs; ++ci)
                    if (cs_set[ci] == lv.preg) { is_caller_saved = true; break; }
                if (!is_caller_saved) continue;
                bool already = false;
                for (int si = 0; si < n_saved; ++si)
                    if (saved[si].preg == lv.preg) { already = true; break; }
                if (already) continue;

                int32_t slot = caller_save_base_ - (int32_t)(n_saved * (int)kWordSize);
                x64_mov_mr(PhysReg::RBP, slot, lv.preg);
                saved[n_saved++] = { lv.preg, slot };
            }

            // Los argumentos se almacenan en línea en ins->arg_vregs[]:
            //   [0] = vreg de __b_nargs, [1..n] = vregs de argumentos del usuario
            int nfound = ins->n_arg_vregs;

            int nabi   = n_arg_regs(); // número de registros de argumentos ABI
            int n_in_regs = (nfound < nabi) ? nfound : nabi;
            
            // Empujar primero los argumentos de la pila
            int n_stack = nfound - n_in_regs;
            for (int ai = nfound - 1; ai >= n_in_regs; --ai) {
                PhysReg v = load_vreg(ins->arg_vregs[ai], kScratch1, ra);
                x64_push(v);
            }

            // Windows: shadow space (32 bytes)
            if (windows_) x64_sub_ri(PhysReg::RSP, 32);
            {
                uint32_t arg_src_val[kMaxInlineArgs]; // valores resueltos, en preparación
                PhysReg  arg_src_reg[kMaxInlineArgs]; // registro/scratch que lo contiene
                int32_t  arg_stage_slot[kMaxInlineArgs];
                for (int ai = 0; ai < n_in_regs; ++ai) {
                    PhysReg src = load_vreg(ins->arg_vregs[ai], PhysReg::R11, ra);
                    arg_src_reg[ai] = src;
                    int32_t slot = caller_save_base_
                                  - (int32_t)((n_saved + ai) * (int)kWordSize);
                    x64_mov_mr(PhysReg::RBP, slot, src);
                    arg_stage_slot[ai] = slot;
                    (void)arg_src_val;
                }
                // Fase de escritura: cargar cada valor en preparación en su registro destino.
                for (int ai = 0; ai < n_in_regs; ++ai) {
                    PhysReg target = arg_reg(ai);
                    x64_mov_rm(target, PhysReg::RBP, arg_stage_slot[ai]);
                }
            }

            // emitir la llamada
            if (ins->src1.imm == -1) {
                // Goto calculado/indirecto: JMP [reg]
                if (nfound > 0) {
                    PhysReg tgt = load_vreg(ins->arg_vregs[0], kScratch0, ra);
                    if (need_rex_b(tgt)) obj_.text.emit8(rex(false,false,false,true));
                    obj_.text.emit8(0xFF); obj_.text.emit8(modrm(3,4,reg3(tgt)));
                }
                break;
            } else if (ins->src0.is_global()) {
                x64_call_rel32(ins->src0.name);
            } else if (ins->src0.is_vreg()) {
                PhysReg fp = load_vreg(ins->src0.idx, kScratch1, ra);
                x64_call_r(fp);
            }

            // limpiar el espacio de la pila
            int stack_bytes = n_stack * 8;
            if (windows_) stack_bytes += 32;
            if (stack_bytes > 0) x64_add_ri(PhysReg::RSP, stack_bytes);

            // Resultado en RAX -> vreg de destino
            if (!ins->dst.is_none())
                store_vreg(ins->dst.idx, PhysReg::RAX, ra);

            // ── Caller-restore ───────────────────────────────────────────────
            for (int si = n_saved - 1; si >= 0; --si)
                x64_mov_rm(saved[si].preg, PhysReg::RBP, saved[si].slot);

            // Con spill-all, todos los vregs residen en memoria — no se necesita caller-save.
            break;
        }

        case IROp::RET: {
            // Mover el valor de retorno a RAX
            if (!ins->src0.is_none()) {
                PhysReg rv = load_vreg(ins->src0.idx, kScratch0, ra);
                if (rv != PhysReg::RAX) x64_mov_rr(PhysReg::RAX, rv);
            } else {
                x64_mov_ri(PhysReg::RAX, 0);
            }
            emit_epilogue(f, ra, frame_size_);
            break;
        }

        case IROp::ADDR_OF_LABEL: {
            // LEA dst, [RIP + label] — para goto calculado
            x64_mov_ri(kScratch0, 0);
            store_vreg(ins->dst.idx, kScratch0, ra);
            break;
        }

        default: break;
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Escritor de archivo objeto ELF64
// ─────────────────────────────────────────────────────────────────────────────

// Estructuras ELF64 (empaquetadas, little-endian)
struct Elf64_Ehdr {
    uint8_t  e_ident[16];
    uint16_t e_type, e_machine;
    uint32_t e_version;
    uint64_t e_entry, e_phoff;
    uint64_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize, e_phentsize, e_phnum;
    uint16_t e_shentsize, e_shnum, e_shstrndx;
};
struct Elf64_Shdr {
    uint32_t sh_name, sh_type;
    uint64_t sh_flags, sh_addr, sh_offset, sh_size;
    uint32_t sh_link, sh_info;
    uint64_t sh_addralign, sh_entsize;
};
struct Elf64_Sym {
    uint32_t st_name;
    uint8_t  st_info, st_other;
    uint16_t st_shndx;
    uint64_t st_value, st_size;
};
struct Elf64_Rela {
    uint64_t r_offset;
    uint64_t r_info;
    int64_t  r_addend;
};

static void write_le16(uint8_t* p, uint16_t v) { p[0]=v; p[1]=v>>8; }
static void write_le32(uint8_t* p, uint32_t v) {
    p[0]=v; p[1]=v>>8; p[2]=v>>16; p[3]=v>>24;
}
static void write_le64(uint8_t* p, uint64_t v) {
    write_le32(p,(uint32_t)v); write_le32(p+4,(uint32_t)(v>>32));
}

bool ObjBuilder::write_elf64(std::FILE* f) noexcept {
    // Índices de sección
    // 0=null 1=.text 2=.rodata 3=.data 4=.bss 5=.symtab 6=.strtab 7=.shstrtab
    // 8=.rela.text  9=.rela.rodata  (solo si existen reubicaciones)

    // Construir la tabla de cadenas
    // .shstrtab: cadenas de nombres de sección
    // .strtab: cadenas de nombres de símbolos
    CodeBuf shstrtab, strtab;
    shstrtab.init(text.arena); strtab.init(text.arena);

    auto add_str = [](CodeBuf& b, const char* s) -> uint32_t {
        uint32_t off = b.pos();
        while (*s) b.emit8((uint8_t)*s++);
        b.emit8(0);
        return off;
    };
    shstrtab.emit8(0); // null
    uint32_t sh_null=0, sh_text=add_str(shstrtab,".text");
    uint32_t sh_rodata=add_str(shstrtab,".rodata");
    uint32_t sh_data=add_str(shstrtab,".data");
    uint32_t sh_bss=add_str(shstrtab,".bss");
    uint32_t sh_symtab=add_str(shstrtab,".symtab");
    uint32_t sh_strtab=add_str(shstrtab,".strtab");
    uint32_t sh_shstrtab=add_str(shstrtab,".shstrtab");
    uint32_t sh_rela_text=add_str(shstrtab,".rela.text");
    uint32_t sh_rela_rodata=add_str(shstrtab,".rela.rodata");
    (void)sh_null; (void)sh_rela_rodata;

    // Construir la tabla de símbolos
    // Primero: símbolo null; luego: símbolos locales; luego: símbolos globales
    CodeBuf sym_buf; sym_buf.init(text.arena);
    // Símbolo null
    {
        uint8_t s[24]; std::memset(s,0,24);
        sym_buf.emit_bytes(s, 24);
    }
    strtab.emit8(0); // null

    // Mapa: índice de símbolo en nuestro syms[] -> índice de símbolo ELF
    uint32_t elf_sym_idx[kMaxSyms];
    int n_local_elf = 1; // empieza después del null

    auto emit_elf_sym = [&](const SymEntry& se, uint8_t binding, uint8_t type, uint16_t shndx) {
        uint8_t s[24]; std::memset(s,0,24);
        uint32_t name_off = add_str(strtab, se.name);
        write_le32(s+0, name_off);
        s[4] = (binding << 4) | (type & 0xF); // st_info
        s[5] = 0; // st_other
        write_le16((uint8_t*)s+6, shndx);
        write_le64((uint8_t*)s+8, se.offset);
        write_le64((uint8_t*)s+16, 0); // size
        sym_buf.emit_bytes(s, 24);
    };

    // Primero los símbolos locales
    for (int i = 0; i < n_syms; ++i) {
        if (syms[i].is_global) continue;
        elf_sym_idx[i] = sym_buf.pos() / 24;
        uint16_t shndx = syms[i].is_data ? 3 : 1; // .data o .text
        if (std::strncmp(syms[i].name,"b_str_",6)==0) shndx=2; // .rodata
        emit_elf_sym(syms[i], 0/*LOCAL*/, syms[i].is_func ? 2 : 1, shndx);
        ++n_local_elf;
    }
    // Los símbolos globales después
    for (int i = 0; i < n_syms; ++i) {
        if (!syms[i].is_global) continue;
        elf_sym_idx[i] = sym_buf.pos() / 24;
        uint16_t shndx = syms[i].is_data ? 3 : 1;
        emit_elf_sym(syms[i], 1/*GLOBAL*/, syms[i].is_func ? 2 : 1, shndx);
    }

    // Construir RELA para las reubicaciones de .text
    CodeBuf rela_text; rela_text.init(text.arena);
    for (int i = 0; i < n_relocs; ++i) {
        // Encontrar el índice de símbolo ELF para el destino de esta reubicación
        const char* tgt = relocs[i].sym_name;
        uint32_t elf_sidx = 0;
        bool found = false;
        for (int j = 0; j < n_syms; ++j) {
            if (std::strcmp(syms[j].name, tgt) == 0) {
                elf_sidx = elf_sym_idx[j]; found = true; break;
            }
        }
        if (!found) {
            // Símbolo externo — añadir entrada UNDEF
            elf_sidx = sym_buf.pos() / 24;
            SymEntry ext_se{ tgt, 0, true, true, false };
            emit_elf_sym(ext_se, 1, 2, 0 /*SHN_UNDEF*/);
        }

        // Emitir Elf64_Rela
        uint8_t r[24]; std::memset(r, 0, 24);
        write_le64(r+0, relocs[i].offset);
        uint32_t rtype = (relocs[i].kind == RelocKind::PLT32) ? 4 : // R_X86_64_PLT32
                         (relocs[i].kind == RelocKind::REL32) ? 2 : // R_X86_64_PC32
                         1; // R_X86_64_64
        uint64_t rinfo = ((uint64_t)elf_sidx << 32) | rtype;
        write_le64(r+8, rinfo);
        int64_t addend = relocs[i].addend;
        write_le64(r+16, (uint64_t)addend);
        rela_text.emit_bytes(r, 24);
    }

    // Diseño de las secciones
    uint64_t ehdr_size = sizeof(Elf64_Ehdr);
    uint64_t shdr_size = sizeof(Elf64_Shdr);

    // Encabezados de sección: 0=null 1=text 2=rodata 3=data 4=bss 5=symtab 6=strtab 7=shstrtab 8=rela.text
    int n_shdrs = 9;

    // Offsets (después del encabezado ELF + encabezados de sección)
    uint64_t off = ehdr_size + (uint64_t)n_shdrs * shdr_size;

    auto align_off = [](uint64_t o, uint64_t a) -> uint64_t {
        return (o + a - 1) & ~(a - 1);
    };

    off = align_off(off, 16);
    uint64_t text_off    = off; off += text.size;
    off = align_off(off, 8);
    uint64_t rodata_off  = off; off += rodata.size;
    off = align_off(off, 8);
    uint64_t data_off    = off; off += data.size;
    // .bss no tiene bytes en el archivo
    uint64_t bss_size    = bss.size;
    uint64_t symtab_off  = off = align_off(off, 8); off += sym_buf.size;
    uint64_t strtab_off  = off; off += strtab.size;
    uint64_t shstrtab_off= off; off += shstrtab.size;
    off = align_off(off, 8);
    uint64_t rela_text_off = off; off += rela_text.size;

    // Encabezado ELF
    uint8_t ehdr[64]; std::memset(ehdr, 0, 64);
    // e_ident
    ehdr[0]=0x7F; ehdr[1]='E'; ehdr[2]='L'; ehdr[3]='F';
    ehdr[4]=2; // ELFCLASS64
    ehdr[5]=1; // ELFDATA2LSB
    ehdr[6]=1; // EV_CURRENT
    // OS/ABI: 0=SystemV, 9=FreeBSD
    ehdr[7]=0;
    write_le16(ehdr+16, 1); // ET_REL
    write_le16(ehdr+18, 62); // EM_X86_64
    write_le32(ehdr+20, 1); // EV_CURRENT
    write_le64(ehdr+24, 0); // e_entry
    write_le64(ehdr+32, 0); // e_phoff
    write_le64(ehdr+40, ehdr_size); // e_shoff (inmediatamente después del encabezado)
    write_le32(ehdr+48, 0); // e_flags
    write_le16(ehdr+52, 64); // e_ehsize
    write_le16(ehdr+54, 0);  // e_phentsize
    write_le16(ehdr+56, 0);  // e_phnum
    write_le16(ehdr+58, 64); // e_shentsize
    write_le16(ehdr+60, (uint16_t)n_shdrs); // e_shnum
    write_le16(ehdr+62, 7); // e_shstrndx

    std::fwrite(ehdr, 1, 64, f);

    // Encabezados de sección (64 bytes cada uno)
    auto write_shdr = [&](uint32_t name, uint32_t type, uint64_t flags,
                          uint64_t offset, uint64_t size, uint32_t link,
                          uint32_t info, uint64_t align, uint64_t entsize) {
        uint8_t sh[64]; std::memset(sh, 0, 64);
        write_le32(sh+0,  name);
        write_le32(sh+4,  type);
        write_le64(sh+8,  flags);
        write_le64(sh+16, 0); // sh_addr
        write_le64(sh+24, offset);
        write_le64(sh+32, size);
        write_le32(sh+40, link);
        write_le32(sh+44, info);
        write_le64(sh+48, align);
        write_le64(sh+56, entsize);
        std::fwrite(sh, 1, 64, f);
    };

    write_shdr(0,0,0,0,0,0,0,0,0);                                         // 0: null
    write_shdr(sh_text,    1,6, text_off,   text.size,  0,0,16,0);          // 1: .text SHF_ALLOC|SHF_EXECINSTR
    write_shdr(sh_rodata,  1,2, rodata_off, rodata.size,0,0,8,0);           // 2: .rodata SHF_ALLOC
    write_shdr(sh_data,    1,3, data_off,   data.size,  0,0,8,0);           // 3: .data SHF_ALLOC|SHF_WRITE
    write_shdr(sh_bss,     8,3, 0,          bss_size,   0,0,8,0);           // 4: .bss SHT_NOBITS
    // .symtab: link=.strtab(6), info=primer global
    write_shdr(sh_symtab,  2,0, symtab_off, sym_buf.size, 6, (uint32_t)n_local_elf, 8, 24); // 5
    write_shdr(sh_strtab,  3,0, strtab_off, strtab.size,  0,0,1,0);        // 6: .strtab
    write_shdr(sh_shstrtab,3,0, shstrtab_off,shstrtab.size,0,0,1,0);       // 7: .shstrtab
    // .rela.text: link=.symtab(5), info=.text(1)
    write_shdr(sh_rela_text,4,0x40,rela_text_off,rela_text.size,5,1,8,24); // 8: .rela.text SHF_INFO_LINK

    // Rellenar hasta el offset de sección
    uint64_t cur = ehdr_size + (uint64_t)n_shdrs * shdr_size;
    while (cur < text_off) { std::fputc(0, f); ++cur; }

    // Escribir las secciones
    if (text.size)     std::fwrite(text.data,    1, text.size,     f);
    cur += text.size;
    while (cur < rodata_off) { std::fputc(0, f); ++cur; }
    if (rodata.size)   std::fwrite(rodata.data,  1, rodata.size,   f);
    cur += rodata.size;
    while (cur < data_off)   { std::fputc(0, f); ++cur; }
    if (data.size)     std::fwrite(data.data,    1, data.size,     f);
    cur += data.size;
    // .bss: sin bytes en el archivo
    while (cur < symtab_off) { std::fputc(0, f); ++cur; }
    if (sym_buf.size)  std::fwrite(sym_buf.data, 1, sym_buf.size,  f);
    cur += sym_buf.size;
    if (strtab.size)   std::fwrite(strtab.data,  1, strtab.size,   f);
    cur += strtab.size;
    if (shstrtab.size) std::fwrite(shstrtab.data,1, shstrtab.size, f);
    cur += shstrtab.size;
    while (cur < rela_text_off) { std::fputc(0, f); ++cur; }
    if (rela_text.size) std::fwrite(rela_text.data,1,rela_text.size,f);

    return true;
}

// ─────────────────────────────────────────────────────────────────────────────
// Escritor de archivo objeto Mach-O de 64 bits (macOS / Darwin)
//
// Diseño:
//   mach_header_64                       (32 bytes)
//   LC_SEGMENT_64 "__TEXT"               (72 + 80*n_text_sects bytes)
//     section_64 "__text"   "__TEXT"
//     section_64 "__const"  "__TEXT"     (rodata va aquí en macOS)
//   LC_SEGMENT_64 "__DATA"
//     section_64 "__data"   "__DATA"
//     section_64 "__bss"    "__DATA"
//   LC_SYMTAB                            (24 bytes)
//   [datos de sección: __text, __const, __data]
//   [entradas de reubicación]
//   [tabla de símbolos: entradas nlist_64]
//   [tabla de cadenas]
//
// Los nombres de símbolo en macOS x86_64 llevan un guion bajo de prefijo por convención.
// ─────────────────────────────────────────────────────────────────────────────

// ── Constantes de Mach-O ──────────────────────────────────────────────────────
static const uint32_t MH_MAGIC_64           = 0xFEEDFACFu;
static const uint32_t CPU_TYPE_X86_64       = 0x01000007u;
static const uint32_t CPU_SUBTYPE_X86_ALL   = 3u;
static const uint32_t MH_OBJECT             = 0x1u;
static const uint32_t MH_SUBSECTIONS_VIA_SYMBOLS = 0x2000u;
static const uint32_t LC_SEGMENT_64         = 0x19u;
static const uint32_t LC_SYMTAB             = 0x2u;
static const uint32_t S_REGULAR             = 0x0u;
static const uint32_t S_ZEROFILL            = 0x1u;
static const uint32_t S_ATTR_PURE_INSTRUCTIONS = 0x80000000u;
static const uint32_t S_ATTR_SOME_INSTRUCTIONS = 0x00000400u;
static const uint8_t  N_EXT                 = 0x01u; // símbolo externo
static const uint8_t  N_SECT               = 0x0Eu; // definido en la sección
static const uint8_t  N_UNDF               = 0x00u; // indefinido (referencia externa)

// Tipos de reubicación de X86_64
static const uint8_t  X86_64_RELOC_UNSIGNED = 0;
static const uint8_t  X86_64_RELOC_BRANCH   = 2; // relativo al PC de 32 bits para call/jump
static const uint8_t  X86_64_RELOC_SIGNED   = 1; // relativo al PC de 32 bits con signo (datos)
static const uint8_t  X86_64_RELOC_GOT_LOAD = 3;
static const uint8_t  X86_64_RELOC_GOT      = 4;

// ── Auxiliares ───────────────────────────────────────────────────────────────────
static void mo_write32(uint8_t* p, uint32_t v) {
    p[0]=v; p[1]=v>>8; p[2]=v>>16; p[3]=v>>24;
}
static void mo_write64(uint8_t* p, uint64_t v) {
    mo_write32(p,(uint32_t)v); mo_write32(p+4,(uint32_t)(v>>32));
}

bool ObjBuilder::write_macho64(std::FILE* f) noexcept {

    // ── Construir la tabla de cadenas (nombres de símbolo) ─────────────────────────
    CodeBuf strtab; strtab.init(text.arena);
    strtab.emit8(0); // índice 0 = cadena vacía

    // Auxiliar: añadir nombre a strtab, devuelve el offset
    auto add_sym_name = [&](const char* name) -> uint32_t {
        uint32_t off = strtab.pos();
        // Anteponer guion bajo solo para "main" (punto de entrada ABI de C en macOS)
        if (std::strcmp(name, "main") == 0) strtab.emit8('_');
        while (*name) strtab.emit8((uint8_t)*name++);
        strtab.emit8(0);
        return off;
    };

    // ── Construir entradas de símbolo nlist_64 (16 bytes cada una) ─────────────────────
    // nlist_64: n_strx(4) n_type(1) n_sect(1) n_desc(2) n_value(8)
    CodeBuf symtab; symtab.init(text.arena);

    // Mapa de índice de sección (base 1 en Mach-O):
    // 1 = __TEXT,__text
    // 2 = __TEXT,__const  (nuestro rodata)
    // 3 = __DATA,__data
    // 4 = __DATA,__bss
    auto emit_nlist = [&](uint32_t strx, uint8_t type, uint8_t sect,
                          uint16_t desc, uint64_t value) {
        uint8_t nl[16];
        mo_write32(nl+0,  strx);
        nl[4] = type; nl[5] = sect;
        nl[6] = (uint8_t)desc; nl[7] = (uint8_t)(desc>>8);
        mo_write64(nl+8, value);
        symtab.emit_bytes(nl, 16);
    };

    // Mapear nuestros índices de símbolo a índices nlist
    uint32_t sym_nlist_idx[kMaxSyms];

    // Primera pasada: símbolos locales definidos
    int n_local = 0;
    for (int i = 0; i < n_syms; ++i) {
        if (syms[i].is_global) continue;
        sym_nlist_idx[i] = symtab.pos() / 16;
        uint32_t strx = add_sym_name(syms[i].name);
        uint8_t  sect = syms[i].is_data ? 
                        (std::strncmp(syms[i].name,"b_str_",6)==0 ? 2 : 3) : 1;
        emit_nlist(strx, N_SECT, sect, 0, syms[i].offset);
        ++n_local;
    }

    // Segunda pasada: símbolos globales definidos
    for (int i = 0; i < n_syms; ++i) {
        if (!syms[i].is_global) continue;
        sym_nlist_idx[i] = symtab.pos() / 16;
        uint32_t strx = add_sym_name(syms[i].name);
        uint8_t  sect = syms[i].is_data ?
                        (std::strncmp(syms[i].name,"b_str_",6)==0 ? 2 : 3) : 1;
        emit_nlist(strx, N_SECT | N_EXT, sect, 0, syms[i].offset);
    }

    // Tercera pasada: símbolos externos indefinidos (referenciados pero no definidos aquí)
    // Los encontramos a partir de los destinos de reubicación
    int n_undef_start = symtab.pos() / 16;
    struct UndefSym { const char* name; uint32_t nlist_idx; };
    static constexpr int kMaxUndef = 128;
    UndefSym undef_syms[kMaxUndef];
    int n_undef = 0;

    auto find_or_add_undef = [&](const char* name) -> uint32_t {
        // Verificar si ya está en los símbolos definidos
        for (int i = 0; i < n_syms; ++i)
            if (std::strcmp(syms[i].name, name) == 0)
                return sym_nlist_idx[i];
        // Verificar si ya está en la lista de indefinidos
        for (int i = 0; i < n_undef; ++i)
            if (std::strcmp(undef_syms[i].name, name) == 0)
                return undef_syms[i].nlist_idx;
        // Añadir nuevo indefinido
        if (n_undef >= kMaxUndef) return 0;
        uint32_t idx = symtab.pos() / 16;
        uint32_t strx = add_sym_name(name);
        emit_nlist(strx, N_EXT | N_UNDF, 0, 0, 0); // N_UNDF + N_EXT = referencia externa
        undef_syms[n_undef++] = { name, idx };
        return idx;
    };

    // ── Construir entradas de reubicación de Mach-O (8 bytes cada una) ────────────────────
    // struct relocation_info { int32_t r_address; uint32_t r_info; }
    // bits de r_info: symbolnum(24) pcrel(1) length(2) extern(1) type(4)
    CodeBuf text_relocs; text_relocs.init(text.arena);
    CodeBuf rodata_relocs; rodata_relocs.init(text.arena);

    for (int i = 0; i < n_relocs; ++i) {
        const char* sym_name = relocs[i].sym_name;
        uint32_t sym_idx = find_or_add_undef(sym_name);

        uint8_t  rtype;
        uint8_t  pcrel = 1;
        uint8_t  length = 2; // 4 bytes (log2)
        uint8_t  ext = 1;    // extern = índice de símbolo
        uint32_t r_addr = relocs[i].offset;

        switch (relocs[i].kind) {
            case RelocKind::PLT32:   rtype = X86_64_RELOC_BRANCH; break;
            case RelocKind::REL32:   rtype = X86_64_RELOC_SIGNED; break;
            case RelocKind::ABS64:   rtype = X86_64_RELOC_UNSIGNED; pcrel=0; length=3; break;
            default:                 rtype = X86_64_RELOC_SIGNED; break;
        }

        uint32_t r_info = (sym_idx & 0xFFFFFF) |
                          ((uint32_t)pcrel  << 24) |
                          ((uint32_t)length << 25) |
                          ((uint32_t)ext    << 27) |
                          ((uint32_t)rtype  << 28);

        uint8_t rel[8];
        mo_write32(rel+0, r_addr);
        mo_write32(rel+4, r_info);
        text_relocs.emit_bytes(rel, 8);
    }

    int n_total_syms = symtab.pos() / 16;

    // ── Calcular los offsets de diseño ─────────────────────────────────────────────
    // Diseño de archivo objeto Mach-O:
    //   [mach_header_64]           32 bytes
    //   [comandos de carga]
    //     LC_SEGMENT_64 ""         cmd=0x19, total para todas las secciones
    //     LC_SYMTAB                24 bytes
    //   [datos de sección]
    //   [reubicaciones]
    //   [symtab]
    //   [strtab]

    // struct section_64: 68 bytes cada una (name16 + segname16 + addr8 + size8 + offset4
    //                                   + align4 + reloff4 + nreloc4 + flags4 + res1/2/3 4*3 = 68)
    int n_sections = 4; // __text, __const, __data, __bss
    uint32_t lc_seg_size = 72 + (uint32_t)n_sections * 80; // sizeof(segment_command_64) + secciones
    uint32_t lc_symtab_size = 24;
    uint32_t total_lc_size = lc_seg_size + lc_symtab_size;
    uint32_t hdr_size = 32; // mach_header_64

    uint32_t data_start = hdr_size + total_lc_size;
    // Alinear a 8
    data_start = (data_start + 7) & ~7u;

    uint32_t text_off     = data_start;
    uint32_t text_size    = text.size;
    uint32_t const_off    = text_off + text_size;
    uint32_t const_size   = rodata.size;
    uint32_t data_off     = const_off + const_size;
    uint32_t data_size    = data.size;
    // bss no tiene bytes en el archivo
    uint32_t bss_size     = bss.size;

    uint32_t text_reloc_off  = data_off + data_size;
    uint32_t n_text_relocs   = text_relocs.size / 8;
    uint32_t symtab_off      = text_reloc_off + text_relocs.size;
    uint32_t strtab_off      = symtab_off + (uint32_t)symtab.size;

    // ── Escribir mach_header_64 ──────────────────────────────────────────────────
    uint8_t mhdr[32]; std::memset(mhdr, 0, 32);
    mo_write32(mhdr+0,  MH_MAGIC_64);
    mo_write32(mhdr+4,  CPU_TYPE_X86_64);
    mo_write32(mhdr+8,  CPU_SUBTYPE_X86_ALL);
    mo_write32(mhdr+12, MH_OBJECT);
    mo_write32(mhdr+16, 2);               // ncmds
    mo_write32(mhdr+20, total_lc_size);   // sizeofcmds
    mo_write32(mhdr+24, MH_SUBSECTIONS_VIA_SYMBOLS);
    mo_write32(mhdr+28, 0);               // reservado
    std::fwrite(mhdr, 1, 32, f);

    // ── Escribir LC_SEGMENT_64 ───────────────────────────────────────────────────
    // segment_command_64: cmd(4) cmdsize(4) segname(16) vmaddr(8) vmsize(8)
    //                     fileoff(8) filesize(8) maxprot(4) initprot(4) nsects(4) flags(4)
    // Total: 72 bytes
    uint8_t seg[72]; std::memset(seg, 0, 72);
    mo_write32(seg+0,  LC_SEGMENT_64);
    mo_write32(seg+4,  lc_seg_size);
    // segname = "" (vacío, usado para archivos .o)
    // vmaddr=0, vmsize calculado a partir de todas las secciones
    uint64_t total_vm = text_size + const_size + data_size + bss_size;
    mo_write64(seg+32, total_vm);       // vmsize
    mo_write64(seg+40, data_start);     // fileoff (offset a los primeros datos de sección)
    mo_write64(seg+48, text_size + const_size + data_size); // filesize
    mo_write32(seg+56, 7);   // maxprot  (rwx)
    mo_write32(seg+60, 5);   // initprot (r-x)
    mo_write32(seg+64, (uint32_t)n_sections);
    mo_write32(seg+68, 0);   // flags
    std::fwrite(seg, 1, 72, f);

    // ── Escribir encabezados section_64 ──────────────────────────────────────────────
    // section_64: sectname(16) segname(16) addr(8) size(8) offset(4)
    //             align(4) reloff(4) nreloc(4) flags(4) reserved1/2/3(4 cada uno)
    // Total: 80 bytes
    auto write_sect = [&](const char* sname, const char* sgname,
                          uint64_t addr, uint64_t size,
                          uint32_t offset, uint32_t align,
                          uint32_t reloff, uint32_t nreloc,
                          uint32_t flags) {
        uint8_t s[80]; std::memset(s, 0, 80);
        // sectname: 16 bytes, rellenado con ceros
        for (int i = 0; sname[i] && i < 16; ++i) s[i] = (uint8_t)sname[i];
        // segname: 16 bytes
        for (int i = 0; sgname[i] && i < 16; ++i) s[16+i] = (uint8_t)sgname[i];
        mo_write64(s+32, addr);
        mo_write64(s+40, size);
        mo_write32(s+48, offset);
        mo_write32(s+52, align);  // alineación log2
        mo_write32(s+56, reloff);
        mo_write32(s+60, nreloc);
        mo_write32(s+64, flags);
        // reserved1/2/3 = 0
        std::fwrite(s, 1, 80, f);
    };

    uint64_t cur_vaddr = 0;
    write_sect("__text",  "__TEXT", cur_vaddr, text_size,  text_off,  4,
               text_reloc_off, n_text_relocs,
               S_REGULAR | S_ATTR_PURE_INSTRUCTIONS | S_ATTR_SOME_INSTRUCTIONS);
    cur_vaddr += text_size;
    write_sect("__const", "__TEXT", cur_vaddr, const_size, const_off, 3,
               0, 0, S_REGULAR);
    cur_vaddr += const_size;
    write_sect("__data",  "__DATA", cur_vaddr, data_size,  data_off,  3,
               0, 0, S_REGULAR);
    cur_vaddr += data_size;
    write_sect("__bss",   "__DATA", cur_vaddr, bss_size,   0,         3,
               0, 0, S_ZEROFILL);

    // ── Escribir LC_SYMTAB ───────────────────────────────────────────────────────
    // symtab_command: cmd(4) cmdsize(4) symoff(4) nsyms(4) stroff(4) strsize(4)
    uint8_t lcsym[24]; std::memset(lcsym, 0, 24);
    mo_write32(lcsym+0,  LC_SYMTAB);
    mo_write32(lcsym+4,  24);
    mo_write32(lcsym+8,  symtab_off);
    mo_write32(lcsym+12, (uint32_t)n_total_syms);
    mo_write32(lcsym+16, strtab_off);
    mo_write32(lcsym+20, strtab.size);
    std::fwrite(lcsym, 1, 24, f);

    // ── Rellenar hasta data_start ────────────────────────────────────────────────
    uint32_t cur_off = hdr_size + total_lc_size;
    while (cur_off < data_start) { std::fputc(0, f); ++cur_off; }

    // ── Escribir los datos de sección ────────────────────────────────────────────────
    if (text.size)   std::fwrite(text.data,   1, text.size,   f);
    if (rodata.size) std::fwrite(rodata.data, 1, rodata.size, f);
    if (data.size)   std::fwrite(data.data,   1, data.size,   f);

    // ── Escribir las reubicaciones de text ────────────────────────────────────────────
    if (text_relocs.size)
        std::fwrite(text_relocs.data, 1, text_relocs.size, f);

    // ── Escribir la tabla de símbolos ────────────────────────────────────────────────
    if (symtab.size)
        std::fwrite(symtab.data, 1, symtab.size, f);

    // ── Escribir la tabla de cadenas ────────────────────────────────────────────────
    if (strtab.size)
        std::fwrite(strtab.data, 1, strtab.size, f);

    return true;
}

// ─────────────────────────────────────────────────────────────────────────────
// Escritor PE/COFF (Windows)
// ─────────────────────────────────────────────────────────────────────────────

bool ObjBuilder::write_pe_coff(std::FILE* f) noexcept {
    // Encabezado COFF para x86-64
    static const uint16_t IMAGE_FILE_MACHINE_AMD64 = 0x8664u;

    // Secciones: .text, .rdata, .data, .bss
    int n_sections = 4;

    // Construir la tabla de símbolos y la tabla de cadenas
    CodeBuf sym_buf, str_tab;
    sym_buf.init(text.arena); str_tab.init(text.arena);
    str_tab.emit32(4); // los primeros 4 bytes = tamaño de la tabla de cadenas (se rellena después)

    // Símbolo COFF (18 bytes cada uno)
    auto emit_coff_sym = [&](const char* name, uint32_t value,
                              int16_t scnum, uint16_t type, uint8_t cls) {
        uint8_t s[18]; std::memset(s, 0, 18);
        int nlen = 0; while (name[nlen]) ++nlen;
        if (nlen <= 8) {
            std::memcpy(s, name, (size_t)nlen);
        } else {
            // Nombre largo: 0 + offset dentro de la tabla de cadenas
            uint32_t off = str_tab.pos();
            write_le32(s+4, off);
            while (*name) str_tab.emit8((uint8_t)*name++);
            str_tab.emit8(0);
        }
        write_le32(s+8,  value);
        write_le16(s+12, (uint16_t)(int16_t)scnum);
        write_le16(s+14, type);
        s[16] = cls;
        s[17] = 0; // n_aux_symbols
        sym_buf.emit_bytes(s, 18);
    };

    // Símbolos de sección (requeridos por COFF)
    emit_coff_sym(".text",  0, 1, 0, 3); // IMAGE_SYM_CLASS_STATIC
    emit_coff_sym(".rdata", 0, 2, 0, 3);
    emit_coff_sym(".data",  0, 3, 0, 3);
    emit_coff_sym(".bss",   0, 4, 0, 3);

    uint32_t coff_sym_idx[kMaxSyms];
    for (int i = 0; i < n_syms; ++i) {
        int16_t scn = 1; // .text
        if (syms[i].is_data) {
            if (std::strncmp(syms[i].name,"b_str_",6)==0) scn=2; // .rdata
            else scn=3; // .data
        }
        uint8_t cls = syms[i].is_global ? 2 : 3; // EXTERNAL o STATIC
        coff_sym_idx[i] = sym_buf.pos() / 18;
        emit_coff_sym(syms[i].name, syms[i].offset, scn, syms[i].is_func ? 0x20 : 0, cls);
    }

    const char* undef_coff_names[kMaxSyms];
    uint32_t    undef_coff_idx[kMaxSyms];
    int         n_undef_coff = 0;
    CodeBuf coff_relocs; coff_relocs.init(text.arena);
    for (int i = 0; i < n_relocs; ++i) {
        const char* tgt = relocs[i].sym_name;
        uint32_t sidx = 0;
        bool found = false;
        for (int j = 0; j < n_syms; ++j) {
            if (std::strcmp(syms[j].name, tgt) == 0) {
                sidx = coff_sym_idx[j]; found = true; break;
            }
        }
        if (!found) {
            for (int k = 0; k < n_undef_coff; ++k) {
                if (std::strcmp(undef_coff_names[k], tgt) == 0) {
                    sidx = undef_coff_idx[k]; found = true; break;
                }
            }
            if (!found) {
                sidx = sym_buf.pos() / 18;
                emit_coff_sym(tgt, 0, 0 /*IMAGE_SYM_UNDEFINED*/, 0x20 /*func*/, 2 /*EXTERNAL*/);
                if (n_undef_coff < kMaxSyms) {
                    undef_coff_names[n_undef_coff] = tgt;
                    undef_coff_idx[n_undef_coff]   = sidx;
                    ++n_undef_coff;
                }
            }
        }

        uint8_t r[10]; std::memset(r, 0, 10);
        write_le32(r+0, relocs[i].offset);
        write_le32(r+4, sidx);
        uint16_t rtype = (relocs[i].kind == RelocKind::REL32 ||
                          relocs[i].kind == RelocKind::PLT32) ? 4 : 1;
        // IMAGE_REL_AMD64_REL32=4, IMAGE_REL_AMD64_ADDR64=1
        write_le16(r+8, rtype);
        coff_relocs.emit_bytes(r, 10);
    }

    str_tab.patch32(0, str_tab.size);

    // Diseño: encabezado COFF(20) + encabezados de sección(40 cada uno) + secciones
    uint32_t hdr_size = 20 + (uint32_t)n_sections * 40;
    uint32_t off = hdr_size;
    uint32_t text_off   = off; off += text.size;
    uint32_t rodata_off = off; off += rodata.size;
    uint32_t data_off   = off; off += data.size;
    uint32_t reloc_off  = off; off += coff_relocs.size;
    uint32_t sym_off    = off; off += sym_buf.size;
    uint32_t str_off    = off; off += str_tab.size;
    (void)str_off;

    // Encabezado de archivo COFF (20 bytes)
    uint8_t fhdr[20]; std::memset(fhdr, 0, 20);
    write_le16(fhdr+0,  IMAGE_FILE_MACHINE_AMD64);
    write_le16(fhdr+2,  (uint16_t)n_sections);
    write_le32(fhdr+4,  0); // TimeDateStamp
    write_le32(fhdr+8,  sym_off);
    write_le32(fhdr+12, (uint32_t)(sym_buf.size / 18)); // NumberOfSymbols
    write_le16(fhdr+16, 0); // SizeOfOptionalHeader
    write_le16(fhdr+18, 0); // Characteristics
    std::fwrite(fhdr, 1, 20, f);

    // Encabezados de sección (40 bytes cada uno)
    auto write_coff_sec = [&](const char* name, uint32_t vsize, uint32_t raw_off,
                               uint32_t raw_size, uint32_t reloc_ptr, uint32_t n_reloc,
                               uint32_t chars) {
        uint8_t sh[40]; std::memset(sh, 0, 40);
        int nl = 0; while (name[nl] && nl < 8) { sh[nl]=name[nl]; ++nl; }
        write_le32(sh+8,  vsize);
        write_le32(sh+12, 0); // VirtualAddress
        write_le32(sh+16, raw_size);
        write_le32(sh+20, raw_off);
        write_le32(sh+24, reloc_ptr);
        write_le32(sh+28, 0); // números de línea
        write_le16(sh+32, (uint16_t)n_reloc);
        write_le16(sh+34, 0);
        write_le32(sh+36, chars);
        std::fwrite(sh, 1, 40, f);
    };

    uint32_t n_text_relocs = (uint32_t)(coff_relocs.size / 10);
    write_coff_sec(".text",  text.size,   text_off,   text.size,   reloc_off, n_text_relocs, 0x60500020u);
    write_coff_sec(".rdata", rodata.size, rodata_off, rodata.size, 0,         0,             0x40300040u);
    write_coff_sec(".data",  data.size,   data_off,   data.size,   0,         0,             0xC0300040u);
    write_coff_sec(".bss",   (uint32_t)bss.size, 0,  0,           0,         0,             0xC0300080u);

    // Escribir los datos crudos
    if (text.size)          std::fwrite(text.data,        1, text.size,        f);
    if (rodata.size)        std::fwrite(rodata.data,      1, rodata.size,      f);
    if (data.size)          std::fwrite(data.data,        1, data.size,        f);
    if (coff_relocs.size)   std::fwrite(coff_relocs.data, 1, coff_relocs.size, f);
    if (sym_buf.size)       std::fwrite(sym_buf.data,     1, sym_buf.size,     f);
    if (str_tab.size)       std::fwrite(str_tab.data,     1, str_tab.size,     f);

    return true;
}

// ─────────────────────────────────────────────────────────────────────────────
// emit_c_main_entry — emite la función C `main(int argc, char** argv)`
// que inicializa el runtime y llama a b_main(0) del usuario.
//
// Equivalente en C:
//   int main(int argc, char** argv) {
//       brt_init();
//       return (int)b_main(0);
//   }
//
// Codificación x86_64 (System V):
//   push rbp
//   mov  rbp, rsp
//   [Windows: sub rsp, 32]          ; shadow space
//   call brt_init
//   xor  rdi, rdi                   ; arg0 = 0 (nargs)   [SysV]
//   [Windows: xor rcx, rcx]
//   call b_main
//   mov  rsp, rbp
//   pop  rbp
//   ret
// ─────────────────────────────────────────────────────────────────────────────
void CodegenX64::emit_c_main_entry() noexcept {
    uint32_t main_off = obj_.text.pos();
    obj_.add_sym("main", main_off, true, true, false);

    // Añadir marcador de sección .note.GNU-stack (necesario para el enlazador de Linux)

    // push rbp
    x64_push(PhysReg::RBP);
    // mov rbp, rsp
    x64_mov_rr(PhysReg::RBP, PhysReg::RSP);

    // Windows: sub rsp, 32 (shadow space)
    if (windows_) x64_sub_ri(PhysReg::RSP, 32);

    // call brt_init  (sin argumentos)
    x64_call_rel32("brt_init");

    // Establecer arg0 = 0 (__b_nargs = 0) para b_main
    // SysV: primer argumento en RDI; Windows: primer argumento en RCX
    PhysReg nargs_reg = windows_ ? PhysReg::RCX : PhysReg::RDI;
    // XOR reg, reg  (idioma de puesta a cero, más corto que MOV reg, 0)
    obj_.text.emit8(rex(true, need_rex_r(nargs_reg), false, need_rex_b(nargs_reg)));
    obj_.text.emit8(0x31); // XOR r/m64, r64
    obj_.text.emit8(modrm(3, reg3(nargs_reg), reg3(nargs_reg)));

    // call b_main
    x64_call_rel32("b_main");
    // El resultado está en RAX — ese es nuestro valor de retorno para main(), lo dejamos ahí

    // Epílogo
    x64_mov_rr(PhysReg::RSP, PhysReg::RBP);
    x64_pop(PhysReg::RBP);
    x64_ret();
}