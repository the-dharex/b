#pragma once
// bcomp/regalloc.hpp: asignador de registros de escaneo lineal (Poletto y Sarkar 1999).

#include "ir.hpp"
#include <cstdint>

enum class PhysReg : uint8_t {
    RAX = 0, RCX = 1, RDX = 2, RBX = 3,
    RSP = 4, RBP = 5, RSI = 6, RDI = 7,
    R8  = 8, R9  = 9, R10 =10, R11 =11,
    R12 =12, R13 =13, R14 =14, R15 =15,
    NONE = 255
};

static constexpr int kNumPhysRegs = 16;

struct LiveInterval {
    uint32_t vreg;
    uint32_t start;
    uint32_t end;
    PhysReg  preg;
    int32_t  spill_off;
    bool     crosses_call; // el rango en vivo abarca al menos una instrucción CALL
};

struct RegAllocResult {
    static constexpr int kMaxIntervals   = 1024;
    static constexpr int kMaxCalleeSaved = 8;

    LiveInterval intervals[kMaxIntervals];
    int          n_intervals = 0;
    int          stack_size  = 0;

    // Qué registros guardados por la persona que llama se asignaron (es necesario guardar/restaurar el prólogo)
    PhysReg callee_saved_used[kMaxCalleeSaved];
    int     n_callee_saved_used = 0;

    // Búsqueda rápida O(1): índice vreg → índice de matriz de intervalo (0xFFFF = no encontrado)
    uint16_t vreg_to_interval[kMaxIntervals];

    bool lookup(uint32_t vreg, PhysReg* preg, int32_t* spill_off) const noexcept;
};

class RegAlloc {
public:
    void run(IRFunction* f, RegAllocResult* result, bool target_windows) noexcept;

private:
    void    compute_intervals(IRFunction* f, RegAllocResult* res) noexcept;
    void    linear_scan      (RegAllocResult* res, bool windows)  noexcept;

    PhysReg pick_register(const LiveInterval& iv, bool windows) noexcept;
    void    expire_old(uint32_t start) noexcept;
    void    spill_at(LiveInterval* cur) noexcept;
    void    insert_active(LiveInterval* iv) noexcept;

    // tablas de registro ABI
    static const PhysReg kSysVCallerSaved[]; static const int kNSysVCaller;
    static const PhysReg kSysVCalleeSaved[]; static const int kNSysVCallee;
    static const PhysReg kWinCallerSaved[];  static const int kNWinCaller;
    static const PhysReg kWinCalleeSaved[];  static const int kNWinCallee;

    static constexpr int kMaxActive = 16;
    LiveInterval*   active_[kMaxActive];
    int             n_active_   = 0;
    bool            regs_free_[kNumPhysRegs] = {};
    int32_t         next_spill_ = -8;
    RegAllocResult* res_tmp_    = nullptr;
};
