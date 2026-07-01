#pragma once
// bcomp/irgen.hpp: baje AST → SSA IR, luego deconstruya a IR plano.

#include "ir.hpp"
#include "ssa.hpp"
#include "ast.hpp"
#include "lexer.hpp"

class IRGen {
public:
    void init(Arena* arena) noexcept;
    IRProgram* lower(StmtList* prog, Lexer* lex) noexcept;

private:
    void lower_func (Node* n) noexcept;
    bool lower_stmt (Node* n) noexcept; // false = bloque terminado, sin fallas
    void lower_block(StmtList* sl) noexcept;

    uint32_t lower_expr  (Node* n) noexcept;
    uint32_t lower_lvalue(Node* n) noexcept; // devuelve DIRECCIÓN vreg
    void     lower_assign(Node* n) noexcept;

    static constexpr int kMaxLocals = 256;
    struct Local {
        const char* name;
        uint32_t    var_id;
        uint32_t    addr_vreg;
        bool        is_ssa;
    };
    Local    locals_[kMaxLocals];
    int      n_locals_ = 0;

    void     local_clear()                                        noexcept;
    void     local_add_ssa(const char* name, uint32_t var_id)    noexcept;
    void     local_add_mem(const char* name, uint32_t addr_vreg) noexcept;
    bool     local_find(const char* name, Local* out)            const noexcept;

    static constexpr int kMaxNamedLabels = 128;
    struct NamedLabel { const char* name; IRBlock* block; };
    NamedLabel named_labels_[kMaxNamedLabels];
    int        n_named_labels_ = 0;
    IRBlock*   block_for_label(const char* name) noexcept;

    static constexpr int kMaxLoopDepth = 32;
    IRBlock* break_stack_   [kMaxLoopDepth];
    IRBlock* continue_stack_[kMaxLoopDepth];
    int      loop_depth_ = 0;
    void push_loop(IRBlock* brk, IRBlock* cont) noexcept;
    void pop_loop()                              noexcept;

    uint32_t switch_val_vreg_  = 0;
    IRBlock* switch_end_block_ = nullptr;

    const char* b_name(const char* name)         noexcept;
    const char* str_global_name(uint32_t idx)    noexcept;

    static constexpr int kMaxGlobalArrays = 256;
    const char* global_arrays_[kMaxGlobalArrays];
    int         n_global_arrays_ = 0;
    void        register_global_array(const char* name) noexcept;
    bool        is_global_array(const char* name) const noexcept;

    void add_func  (IRFunction* f) noexcept;
    void add_global(IRGlobal*   g) noexcept;

    uint32_t nargs_var_ = UINT32_MAX;

    SSABuilder   ssa_;
    Arena*       arena_ = nullptr;
    IRProgram*   prog_  = nullptr;
    Lexer*       lex_   = nullptr;
};
