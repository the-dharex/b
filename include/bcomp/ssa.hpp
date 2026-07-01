#pragma once
// bcomp/ssa.hpp: extensiones SSA para TAC IR.

#include "ir.hpp"
#include "arena.hpp"

// ── argumento PHI ────────────────────────────── ───────────────────────────────
struct PhiArg {
    uint32_t  vreg;       // valor entrante vreg
    uint32_t  pred_id;    // ID del bloque predecesor
};

// ── Bloque básico ─────────────────────────────── ────────────────────────────────
static constexpr int kMaxPhiArgs  = 16;
static constexpr int kMaxBlockPreds = 16;
static constexpr int kMaxBlocks   = 1024;

struct IRBlock {
    uint32_t  id;
    IRInstr*  head = nullptr;      // primera instrucción (puede ser PHI)
    IRInstr*  tail = nullptr;      // última instrucción (terminador)
    IRBlock*  succs[2] = {};       // hasta 2 sucesores (JMP=1, JZ/JNZ=2)
    int       n_succs = 0;
    IRBlock*  preds[kMaxBlockPreds] = {};
    int       n_preds = 0;
    IRBlock*  next = nullptr;      // lista vinculada de bloques en función
    bool      sealed = false;      // cierto después de que se conozcan todas las preds
};

// Función IR extendida con lista de bloqueo
struct IRFunctionSSA {
    const char*  name       = nullptr;
    IRParam*     params     = nullptr;
    int          n_params   = 0;
    uint32_t     n_vregs    = 0;
    IRBlock*     entry      = nullptr;
    IRBlock*     block_list = nullptr;  // todos los bloques en orden
    IRBlock*     block_tail = nullptr;
    int          n_blocks   = 0;
    IRFunctionSSA* next     = nullptr;
};

// ── SSA Builder: construye SSA IR a partir del AST ─────────────────────────────
class SSABuilder {
public:
    void init(Arena* arena) noexcept;

    IRFunctionSSA* begin_func(const char* name) noexcept;
    void           end_func()                   noexcept;

    // Gestión de bloques
    IRBlock* new_block()                         noexcept;
    void     set_current(IRBlock* b)             noexcept;
    IRBlock* current_block()                     noexcept { return cur_block_; }
    void     seal_block(IRBlock* b)              noexcept; // llamar cuando se conozcan todas las preds
    void     add_edge(IRBlock* from, IRBlock* to) noexcept;

    // Operaciones variables SSA
    void     write_var(uint32_t var_id, IRBlock* b, uint32_t vreg) noexcept;
    uint32_t read_var(uint32_t var_id, IRBlock* b)                 noexcept;

    // Emisión de instrucciones (en el bloque actual)
    uint32_t emit_loadi (bword_t imm)                           noexcept;
    uint32_t emit_binop (IROp op, uint32_t l, uint32_t r)      noexcept;
    uint32_t emit_unop  (IROp op, uint32_t src)                 noexcept;
    uint32_t emit_load  (uint32_t ptr)                          noexcept;
    void     emit_store (uint32_t ptr, uint32_t val)            noexcept;
    uint32_t emit_alloca(int n_words)                           noexcept;
    void     emit_jmp   (IRBlock* target)                       noexcept;
    void     emit_jz    (uint32_t cond, IRBlock* target)        noexcept;
    void     emit_jnz   (uint32_t cond, IRBlock* target)        noexcept;
    void     emit_arg   (uint32_t val)                          noexcept;
    uint32_t emit_call  (IROperand callee, int nargs)           noexcept;
    void     emit_ret   (uint32_t val, bool has_val)            noexcept;
    uint32_t emit_global_ref(const char* name)                  noexcept;
    uint32_t new_vreg  ()                                       noexcept;
    uint32_t new_var   ()                                       noexcept; // asignar ranura variable SSA

    IRFunctionSSA* current_func() noexcept { return cur_func_; }

    // Deconstrucción de SSA: convierta PHI en copias, devuelva IRFunción plana*
    IRFunction* deconstruct_ssa(IRFunctionSSA* f, Arena* arena) noexcept;

private:
    static constexpr int kMaxVars       = 256;  // variables escalares SSA
    static constexpr int kMaxDefs       = 4096; // total (var, bloque) → entradas vreg

    struct VarDef { uint32_t var_id; uint32_t block_id; uint32_t vreg; };
    VarDef   var_defs_[kMaxDefs];
    int      n_var_defs_ = 0;

    struct IncPhi { uint32_t var_id; IRInstr* phi_instr; IRBlock* block; };
    static constexpr int kMaxIncPhis = 512;
    IncPhi   inc_phis_[kMaxIncPhis];
    int      n_inc_phis_ = 0;

    static constexpr int kMaxPhis = 512;
    uint32_t phi_preds_[kMaxPhis][kMaxPhiArgs];
    int      phi_idx_  = 0;  // siguiente surco phi

    uint32_t read_var_recursive(uint32_t var_id, IRBlock* b) noexcept;
    IRInstr* add_phi(uint32_t var_id, IRBlock* b)            noexcept;
    bool     try_remove_trivial_phi(IRInstr* phi,
                                    uint32_t* result_vreg)   noexcept;

    uint32_t lookup_def(uint32_t var_id, uint32_t block_id)  const noexcept;
    void     set_def(uint32_t var_id, uint32_t block_id,
                     uint32_t vreg)                           noexcept;

    IRInstr* make_instr(IROp op)                             noexcept;
    void     append(IRInstr* i)                              noexcept;

    Arena*         arena_    = nullptr;
    IRFunctionSSA* cur_func_ = nullptr;
    IRBlock*       cur_block_= nullptr;
    uint32_t       n_vars_   = 0;
};
