#pragma once
// bcomp/codegen.hpp: interfaz de generación de código abstracto.

#include <cstdio>
#include "ast.hpp"
#include "symbol_table.hpp"
#include "lexer.hpp"

struct CodegenOpts {
    bool strip_debug   = false;
    bool verbose       = false;
    int  word_bits     = kWordBits; // 32 o 64
};

class ICodegen {
public:
    virtual ~ICodegen() = default;

    // Establecer el identificador del archivo de salida (la persona que llama lo posee)
    virtual void set_output(std::FILE* f) noexcept = 0;

    // Generar código para todo el programa.
    virtual bool emit_program(StmtList* defs, Lexer* lex,
                              const CodegenOpts& opts) noexcept = 0;
};
