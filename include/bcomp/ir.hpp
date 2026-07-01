#pragma once
// bcomp/ir.hpp: Representación intermedia con código de tres direcciones (TAC).

#include "config.hpp"
#include "arena.hpp"
#include <cstdint>
#include <cstring>

// ── Códigos de operación ───────────────────────────────── ──────────────────────────────────
enum class IROp : uint8_t {
    // ── Movimiento de datos ──────────────────────────── ─────────────────────────────
    MOV,        // horario de verano = src0
    LOADI,      // dst = imm (carga inmediata)

    // ── Aritmética ────────────────────────────── ──────────────────────────────
    ADD,        // horario de verano = src0 + src1
    SUB,        // horario de verano = src0 - src1
    MUL,        // horario de verano = src0 * src1
    DIV,        // horario de verano = src0 / src1  (signed)
    MOD,        // horario de verano = src0 % src1  (signed)
    NEG,        // dst = -src0

    // ── Un poco un poco ─────────────────────────────── ────────────────────────────────
    AND,        // horario de verano = src0 & src1
    OR,         // horario de verano = src0 | src1
    XOR,        // horario de verano = src0 ^ src1
    NOT,        // horario de verano = ~src0
    SHL,        // horario de verano = src0 << src1
    SHR,        // horario de verano = src0 >> src1  (arithmetic)

    // ── Comparación → el resultado es 0 o 1 ──────────────────── ────────────────────
    EQ,         // etc. = (src0 == src1)
    NE,         // etc = (src0! = src1)
    LT,         // etc. = (src0 <src1)
    LE,         // etc. = (src0 <= src1)
    GT,         // etc. = (src0 > src1)
    GE,         // etc = (src0 >= src1)

    // ── Lógico ─────────────────────────────── ────────────────────────────────
    LNOT,       // dst = !src0 (no lógico)

    // ── Memoria ─────────────────────────────── ────────────────────────────────
    LOAD,       // dst = *(bword_t*)src0 — desreferenciar un puntero
    STORE,      // *(bword_t*)dst_addr = src0 — el campo dst contiene la dirección vreg
    ALLOCA,     // dst = dirección de la ranura de la pila de N palabras; src0 = tamaño IMM en palabras

    // ── Controlar el flujo ──────────────────────────── ─────────────────────────────
    JMP,        // ir a etiqueta (src0 = ETIQUETA)
    JZ,         // si src0 == 0 ir a etiqueta (src1 = ETIQUETA)
    JNZ,        // si src0 != 0 ir a etiqueta (src1 = ETIQUETA)
    LABEL,      // definición de etiqueta (src0 = ID de ETIQUETA)

    // ── Llamadas ──────────────────────────────── ─────────────────────────────────
    // Convención de llamada (nativa B, todos los argumentos son bword_t):
    // ARG: envía un argumento (en orden)
    // CALL - función de llamada, resultado en dst
    // RET: devuelve src0 (o 0 si src0 es NINGUNO)
    ARG,        // empujar el argumento src0 para la próxima llamada
    CALL,       // dst = llamar a src0 (GLOBAL o VREG), nargs en imm
    RET,        // devolver src0

    // ── SSA ───────────────────────────────── ──────────────────────────────────
    PHI,        // nodo phi SSA; arg_vregs[]=vregs entrantes, src1.imm=índice phi_slot

    // ── Especial ─────────────────────────────── ────────────────────────────────
    NOP,        // sin operación
    ADDR_OF_LABEL, // dst = dirección de una etiqueta de código (para ir a calculado)
};

// ── Operando ───────────────────────────────── ──────────────────────────────────
enum class IROpKind : uint8_t {
    NONE, IMM, VREG, LABEL, GLOBAL
};

struct IROperand {
    IROpKind  kind  = IROpKind::NONE;
    // Unión: valor imm O vreg/índice de etiqueta O puntero de nombre global
    bword_t   imm   = 0;      // valor IMM
    uint32_t  idx   = 0;      // Índice VREG o ID de ETIQUETA
    const char* name = nullptr; // Nombre del símbolo GLOBAL (asignado por arena)

    static IROperand none()                       noexcept { return {}; }
    static IROperand make_imm(bword_t v)           noexcept { IROperand o; o.kind=IROpKind::IMM;    o.imm=v;    return o; }
    static IROperand vreg(uint32_t i)             noexcept { IROperand o; o.kind=IROpKind::VREG;   o.idx=i;    return o; }
    static IROperand label(uint32_t id)           noexcept { IROperand o; o.kind=IROpKind::LABEL;  o.idx=id;   return o; }
    static IROperand global(const char* n)        noexcept { IROperand o; o.kind=IROpKind::GLOBAL; o.name=n;   return o; }

    bool is_none()   const noexcept { return kind == IROpKind::NONE;   }
    bool is_imm()    const noexcept { return kind == IROpKind::IMM;    }
    bword_t get_imm() const noexcept { return imm; }
    bool is_vreg()   const noexcept { return kind == IROpKind::VREG;   }
    bool is_label()  const noexcept { return kind == IROpKind::LABEL;  }
    bool is_global() const noexcept { return kind == IROpKind::GLOBAL; }
};

// ── Instrucción IR ────────────────────────────── ──────────────────────────────
// Almacenamiento de argumentos en línea para instrucciones CALL (evita volver a escanear las instrucciones ARG)
static constexpr int kMaxInlineArgs = 32;

struct IRInstr {
    IROp      op   = IROp::NOP;
    IROperand dst;    // destino (puede ser NINGUNO)
    IROperand src0;   // primera fuente
    IROperand src1;   // segunda fuente (puede ser NINGUNA)
    IRInstr*  next = nullptr;
    // Para CALL: lista de vreg de argumentos en línea (arg_vregs[0]=nargs, [1..n]=user args)
    uint32_t  arg_vregs[kMaxInlineArgs];
    int       n_arg_vregs = 0;
};

// ── Función IR ─────────────────────────────── ────────────────────────────────
struct IRParam {
    const char* name;
    uint32_t    vreg_idx; // vreg asignado para este parámetro
    IRParam*    next = nullptr;
};

struct IRFunction {
    const char*  name       = nullptr;
    IRParam*     params     = nullptr;
    int          n_params   = 0;
    IRInstr*     head       = nullptr; // primera instrucción
    IRInstr*     tail       = nullptr; // última instrucción (para O(1) adjuntar)
    uint32_t     n_vregs    = 0;       // total de registros virtuales asignados
    uint32_t     n_labels   = 0;       // etiquetas totales asignadas
    bool         is_leaf    = false;   // no hay llamadas internas (sugerencia de optimización)
    IRFunction*  next       = nullptr;
};

// IRGlobal
// Una variable global o una secuencia de palabras inicializadoras.
struct IRGlobal {
    const char* name      = nullptr;
    bool        is_func   = false;   // verdadero si este es un punto de entrada de función
    bool        is_vector = false;   // verdadero si se trata de un vector (matriz)
    int         n_words   = 1;       // número de palabras (para vectores)
    bword_t*    init_vals = nullptr; // valores iniciales (matriz asignada por arena)
    int         n_inits   = 0;
    IRGlobal*   next      = nullptr;
};

struct IRProgram {
    IRFunction* functions = nullptr;
    IRFunction* func_tail = nullptr;
    IRGlobal*   globals   = nullptr;
    IRGlobal*   glob_tail = nullptr;
    int         n_funcs   = 0;
    int         n_globals = 0;
};

// ── IRBuilder ──────────────────────────────── ────────────────────────────────
// Construye instrucciones IR y las añade a una función.
// Toda la memoria proviene de la arena: asignación de montón cero.
class IRBuilder {
public:
    void init(Arena* arena) noexcept { arena_ = arena; }

    // Iniciar una nueva función
    IRFunction* begin_func(const char* name) noexcept;
    void        end_func()                   noexcept;

    // Asignar un nuevo índice de registro virtual
    uint32_t    new_vreg()  noexcept { return cur_func_ ? cur_func_->n_vregs++ : 0; }
    uint32_t    new_label() noexcept { return cur_func_ ? cur_func_->n_labels++ : 0; }

    // Emitir instrucciones: devolver el índice dst vreg (o 0 si no hay dst)
    uint32_t emit_loadi (bword_t imm)                           noexcept;
    uint32_t emit_mov   (uint32_t src)                          noexcept;
    uint32_t emit_binop (IROp op, uint32_t l, uint32_t r)      noexcept;
    uint32_t emit_binopi(IROp op, uint32_t l, bword_t imm)     noexcept;
    uint32_t emit_unop  (IROp op, uint32_t src)                 noexcept;
    uint32_t emit_load  (uint32_t ptr)                          noexcept;
    void     emit_store (uint32_t ptr, uint32_t val)            noexcept;
    uint32_t emit_alloca(int n_words)                           noexcept;
    void     emit_label (uint32_t id)                           noexcept;
    void     emit_jmp   (uint32_t label_id)                     noexcept;
    void     emit_jz    (uint32_t cond, uint32_t label_id)      noexcept;
    void     emit_jnz   (uint32_t cond, uint32_t label_id)      noexcept;
    void     emit_arg   (uint32_t val)                          noexcept;
    uint32_t emit_call  (IROperand callee, int nargs)           noexcept;
    void     emit_ret   (uint32_t val, bool has_val)            noexcept;
    uint32_t emit_global_ref(const char* name)                  noexcept;
    uint32_t emit_addr_of_label(uint32_t label_id)              noexcept;
    void     emit_nop   ()                                      noexcept;

    IRFunction* current() noexcept { return cur_func_; }

private:
    IRInstr* make_instr(IROp op) noexcept;
    void     append(IRInstr* i)  noexcept;

    Arena*      arena_    = nullptr;
    IRFunction* cur_func_ = nullptr;
};
