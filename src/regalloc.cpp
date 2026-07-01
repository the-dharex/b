// bcomp/regalloc.cpp: asignador de registros de escaneo lineal.

#include <cstdio>
#include "bcomp/regalloc.hpp"
#include <cstring>

// ── Registrar tablas ───────────────────────────── ──────────────────────────────

// Sistema V: asignable y guardado por la persona que llama (excluidos RAX/RSP/RBP)
const PhysReg RegAlloc::kSysVCallerSaved[] = {
    PhysReg::RCX, PhysReg::RDX, PhysReg::RSI, PhysReg::RDI,
    PhysReg::R8,  PhysReg::R9,  PhysReg::R10, PhysReg::R11,
};
const int RegAlloc::kNSysVCaller = 8;

// Sistema V: asignable guardado por el destinatario de la llamada
const PhysReg RegAlloc::kSysVCalleeSaved[] = {
    PhysReg::RBX, PhysReg::R12, PhysReg::R13, PhysReg::R14, PhysReg::R15,
};
const int RegAlloc::kNSysVCallee = 5;

// Windows: asignable guardado por la persona que llama (excluidos RAX/RSP/RBP)
const PhysReg RegAlloc::kWinCallerSaved[] = {
    PhysReg::RCX, PhysReg::RDX, PhysReg::R8,  PhysReg::R9,
    PhysReg::R10, PhysReg::R11,
};
const int RegAlloc::kNWinCaller = 6;

// Windows: asignable guardado por el destinatario de la llamada
const PhysReg RegAlloc::kWinCalleeSaved[] = {
    PhysReg::RBX, PhysReg::RDI, PhysReg::RSI,
    PhysReg::R12, PhysReg::R13, PhysReg::R14, PhysReg::R15,
};
const int RegAlloc::kNWinCallee = 7;

// ── RegAllocResult::lookup ────────────────────────── ───────────────────────────
bool RegAllocResult::lookup(uint32_t vreg, PhysReg* preg,
                            int32_t* spill_off) const noexcept {
    // Búsqueda directa por índice vreg a través del mapa de índice
    if (vreg < kMaxIntervals && vreg_to_interval[vreg] != 0xFFFF) {
        const LiveInterval& iv = intervals[vreg_to_interval[vreg]];
        *preg      = iv.preg;
        *spill_off = iv.spill_off;
        return true;
    }
    // Retorno lineal (no debería ser necesario después de init)
    for (int i = 0; i < n_intervals; ++i) {
        if (intervals[i].vreg == vreg) {
            *preg      = intervals[i].preg;
            *spill_off = intervals[i].spill_off;
            return true;
        }
    }
    return false;
}

// ── calcular_intervalos ──────────────────────────── ─────────────────────────────
void RegAlloc::compute_intervals(IRFunction* f, RegAllocResult* res) noexcept {
    if (!f->n_vregs) return;

    uint32_t n = f->n_vregs < (uint32_t)RegAllocResult::kMaxIntervals
                 ? f->n_vregs
                 : (uint32_t)RegAllocResult::kMaxIntervals;

    // Tablas asignadas por pila (sin montón)
    static constexpr uint32_t UNDEF = 0xFFFFFFFFu;
    uint32_t first_def[RegAllocResult::kMaxIntervals];
    uint32_t last_use [RegAllocResult::kMaxIntervals];
    for (uint32_t i = 0; i < n; ++i) { first_def[i] = UNDEF; last_use[i] = 0; }

    // También haga un seguimiento: el rango en vivo de este vreg cruza alguna instrucción CALL?
    bool crosses_call[RegAllocResult::kMaxIntervals];
    for (uint32_t i = 0; i < n; ++i) crosses_call[i] = false;

    // Grabar posiciones de llamadas
    static constexpr int kMaxCalls = 256;
    uint32_t call_pos[kMaxCalls];
    int      n_calls = 0;

    uint32_t pos = 0;
    for (IRParam* p = f->params; p; p = p->next) {
        uint32_t v = p->vreg_idx;
        if (v < n && first_def[v] == UNDEF) { first_def[v] = 0; last_use[v] = 0; }
    }
    for (IRInstr* ins = f->head; ins; ins = ins->next, ++pos) {
        if (ins->op == IROp::CALL && n_calls < kMaxCalls)
            call_pos[n_calls++] = pos;

        if (ins->dst.is_vreg()) {
            uint32_t v = ins->dst.idx;
            if (v < n && first_def[v] == UNDEF) first_def[v] = pos;
        }

        auto mark = [&](const IROperand& op) {
            if (!op.is_vreg()) return;
            uint32_t v = op.idx;
            if (v >= n) return;
            if (first_def[v] == UNDEF) first_def[v] = pos;
            last_use[v] = pos;
        };
        mark(ins->src0);
        mark(ins->src1);

        // LLAMAR argumentos en línea
        if (ins->op == IROp::CALL) {
            for (int ai = 0; ai < ins->n_arg_vregs; ++ai) {
                uint32_t v = ins->arg_vregs[ai];
                if (v < n) {
                    if (first_def[v] == UNDEF) first_def[v] = pos;
                    last_use[v] = pos;
                }
            }
        }
    }

    // ── Extensión del intervalo con reconocimiento de bucle ──────────────────── ─────────────────────
    {
        // ID de etiqueta de mapa -> posición de instrucción
        static constexpr int kMaxLabels = 1024;
        uint32_t label_pos[kMaxLabels];
        for (int i = 0; i < kMaxLabels; ++i) label_pos[i] = UINT32_MAX;
        uint32_t p = 0;
        for (IRInstr* ins = f->head; ins; ins = ins->next, ++p)
            if (ins->op == IROp::LABEL && ins->src0.idx < (uint32_t)kMaxLabels)
                label_pos[ins->src0.idx] = p;

        // Buscar bordes posteriores: instrucciones de rama cuyas etiquetas de destino
        // La posición es <= la propia posición de la sucursal.
        static constexpr int kMaxLoops = 256;
        uint32_t loop_start[kMaxLoops];
        uint32_t loop_end  [kMaxLoops];
        int      n_loops = 0;

        p = 0;
        for (IRInstr* ins = f->head; ins; ins = ins->next, ++p) {
            uint32_t target_label = UINT32_MAX;
            if (ins->op == IROp::JMP) target_label = ins->src0.idx;
            else if (ins->op == IROp::JZ || ins->op == IROp::JNZ) target_label = ins->src1.idx;
            else continue;
            if (target_label >= (uint32_t)kMaxLabels) continue;
            uint32_t tpos = label_pos[target_label];
            if (tpos == UINT32_MAX || tpos > p) continue; // rama directa, no un bucle
            if (n_loops < kMaxLoops) { loop_start[n_loops] = tpos; loop_end[n_loops] = p; ++n_loops; }
        }

        // Extienda cualquier intervalo que se superponga al rango de un bucle para cubrirlo por completo.
        bool changed = true;
        while (changed) {
            changed = false;
            for (uint32_t v = 0; v < n; ++v) {
                if (first_def[v] == UNDEF) continue;
                for (int li = 0; li < n_loops; ++li) {
                    bool overlaps = first_def[v] <= loop_end[li] &&
                                    last_use[v]  >= loop_start[li];
                    if (!overlaps) continue;
                    if (first_def[v] > loop_start[li]) { /* def is inside loop: leave start */ }
                    if (last_use[v] < loop_end[li]) { last_use[v] = loop_end[li]; changed = true; }
                }
            }
        }
    }

    // Marque vregs cuyo rango en vivo abarque cualquier CALL
    for (uint32_t v = 0; v < n; ++v) {
        if (first_def[v] == UNDEF) continue;
        for (int ci = 0; ci < n_calls; ++ci) {
            if (call_pos[ci] > first_def[v] && call_pos[ci] <= last_use[v]) {
                crosses_call[v] = true;
                break;
            }
        }
    }

    // Construir y ordenar intervalos
    res->n_intervals = 0;
    for (uint32_t v = 0; v < n; ++v) {
        if (first_def[v] == UNDEF) continue;
        if (res->n_intervals >= RegAllocResult::kMaxIntervals) break;
        LiveInterval& iv = res->intervals[res->n_intervals++];
        iv.vreg         = v;
        iv.start        = first_def[v];
        iv.end          = (last_use[v] >= first_def[v]) ? last_use[v] : first_def[v];
        iv.preg         = PhysReg::NONE;
        iv.spill_off    = 0;
        iv.crosses_call = crosses_call[v];
    }

    // Ordenar por inicio
    for (int i = 1; i < res->n_intervals; ++i) {
        LiveInterval tmp = res->intervals[i];
        int j = i - 1;
        while (j >= 0 && res->intervals[j].start > tmp.start) {
            res->intervals[j+1] = res->intervals[j];
            --j;
        }
        res->intervals[j+1] = tmp;
    }

    // Construir índice inverso: vreg -> índice de intervalo
    std::memset(res->vreg_to_interval, 0xFF, sizeof(res->vreg_to_interval));
    for (int i = 0; i < res->n_intervals; ++i)
        if (res->intervals[i].vreg < RegAllocResult::kMaxIntervals)
            res->vreg_to_interval[res->intervals[i].vreg] = (uint16_t)i;
}

// ── ayudantes de lista activa ─────────────────────────── ────────────────────────────
void RegAlloc::insert_active(LiveInterval* iv) noexcept {
    int pos = n_active_;
    for (int i = 0; i < n_active_; ++i) {
        if (active_[i]->end > iv->end) { pos = i; break; }
    }
    for (int i = n_active_; i > pos; --i) active_[i] = active_[i-1];
    active_[pos] = iv;
    ++n_active_;
}

void RegAlloc::expire_old(uint32_t start) noexcept {
    int keep = 0;
    for (int i = 0; i < n_active_; ++i) {
        if (active_[i]->end >= start) {
            active_[keep++] = active_[i];
        } else {
            if (active_[i]->preg != PhysReg::NONE)
                regs_free_[(int)active_[i]->preg] = true;
        }
    }
    n_active_ = keep;
}

// ── spill_at — derrame actual o restante más largo, lo que sea más largo ────────
void RegAlloc::spill_at(LiveInterval* cur) noexcept {
    // Encuentre el intervalo activo con el último punto final
    int    longest_idx = -1;
    uint32_t latest    = 0;
    for (int i = 0; i < n_active_; ++i) {
        if (active_[i]->end > latest) {
            latest      = active_[i]->end;
            longest_idx = i;
        }
    }

    if (longest_idx >= 0 && active_[longest_idx]->end > cur->end) {
        // Derrame el intervalo activo de mayor duración; dar su registro al actual
        LiveInterval* victim = active_[longest_idx];
        cur->preg        = victim->preg;
        victim->preg     = PhysReg::NONE;
        victim->spill_off= next_spill_;
        next_spill_     -= (int32_t)kWordSize;
        // Eliminar víctima de activo, insertar actual
        for (int i = longest_idx; i < n_active_ - 1; ++i)
            active_[i] = active_[i+1];
        --n_active_;
        insert_active(cur);
    } else {
        // Corriente de derrame: tiene el alcance más largo o no está activo en absoluto
        cur->preg     = PhysReg::NONE;
        cur->spill_off= next_spill_;
        next_spill_  -= (int32_t)kWordSize;
    }
}

// ── pick_register — elige el mejor registro disponible para este intervalo ──────────
// Devuelve NULL si no hay nada libre.
PhysReg RegAlloc::pick_register(const LiveInterval& iv, bool windows) noexcept {
    const PhysReg* caller_regs  = windows ? kWinCallerSaved  : kSysVCallerSaved;
    int            n_caller     = windows ? kNWinCaller       : kNSysVCaller;
    const PhysReg* callee_regs  = windows ? kWinCalleeSaved  : kSysVCalleeSaved;
    int            n_callee     = windows ? kNWinCallee       : kNSysVCallee;

    if (iv.crosses_call) {
        // Prefiere guardar la llamada: no serás golpeado durante la llamada.
        for (int i = 0; i < n_callee; ++i)
            if (regs_free_[(int)callee_regs[i]]) return callee_regs[i];
        for (int i = 0; i < n_caller; ++i)
            if (regs_free_[(int)caller_regs[i]]) return caller_regs[i];
    } else {
        // No cruza una llamada: prefiera guardar la llamada
        for (int i = 0; i < n_caller; ++i)
            if (regs_free_[(int)caller_regs[i]]) return caller_regs[i];
        for (int i = 0; i < n_callee; ++i)
            if (regs_free_[(int)callee_regs[i]]) return callee_regs[i];
    }
    return PhysReg::NONE;
}

// ── linear_scan — Poletto y Sarkar (1999) asignación de registros de escaneo lineal ────
void RegAlloc::linear_scan(RegAllocResult* res, bool windows) noexcept {
    res_tmp_    = res;
    n_active_   = 0;
    next_spill_ = -8;

    const PhysReg* caller_regs = windows ? kWinCallerSaved : kSysVCallerSaved;
    int            n_caller    = windows ? kNWinCaller     : kNSysVCaller;
    const PhysReg* callee_regs = windows ? kWinCalleeSaved : kSysVCalleeSaved;
    int            n_callee    = windows ? kNWinCallee     : kNSysVCallee;

    // Marque todos los registros como no disponibles y luego abra los conjuntos asignables.
    for (int i = 0; i < kNumPhysRegs; ++i) regs_free_[i] = false;
    for (int i = 0; i < n_caller; ++i)
        if (caller_regs[i] != PhysReg::R11) regs_free_[(int)caller_regs[i]] = true;
    for (int i = 0; i < n_callee; ++i) regs_free_[(int)callee_regs[i]] = true;
    // RAX, R11, RSP, RBP nunca son asignables (punteros de scratch/frame).
    regs_free_[(int)PhysReg::RAX] = false;
    regs_free_[(int)PhysReg::R11] = false;
    regs_free_[(int)PhysReg::RSP] = false;
    regs_free_[(int)PhysReg::RBP] = false;

    for (int idx = 0; idx < res->n_intervals; ++idx) {
        LiveInterval& iv = res->intervals[idx];
        expire_old(iv.start);

        PhysReg chosen = pick_register(iv, windows);
        if (chosen == PhysReg::NONE) {
            spill_at(&iv);
        } else {
            regs_free_[(int)chosen] = false;
            iv.preg = chosen;
            if (n_active_ < kMaxActive) insert_active(&iv);
        }
    }

    // Recopila qué registros guardados por el destinatario de la llamada realmente se utilizaron.
    res->n_callee_saved_used = 0;
    for (int i = 0; i < n_callee && res->n_callee_saved_used < RegAllocResult::kMaxCalleeSaved; ++i) {
        bool used = false;
        for (int j = 0; j < res->n_intervals && !used; ++j)
            if (res->intervals[j].preg == callee_regs[i]) used = true;
        if (used)
            res->callee_saved_used[res->n_callee_saved_used++] = callee_regs[i];
    }

    int callee_area = res->n_callee_saved_used * (int)kWordSize;
    for (int i = 0; i < res->n_intervals; ++i)
        if (res->intervals[i].preg == PhysReg::NONE)
            res->intervals[i].spill_off -= callee_area;

    int spill_bytes = -next_spill_ - 8;
    int total_bytes = callee_area + spill_bytes;
    res->stack_size = ((total_bytes + 15) / 16) * 16;
    if (res->stack_size < 0) res->stack_size = 0;
}

// ── correr ─────────────────────────────────── ────────────────────────────────────
void RegAlloc::run(IRFunction* f, RegAllocResult* result, bool target_windows) noexcept {
    std::memset(result, 0, sizeof(*result));
    if (!f || !f->head) return;
    compute_intervals(f, result);
    linear_scan(result, target_windows);
}
