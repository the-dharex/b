#pragma once
// bcomp/lexer.hpp: interfaz Lexer en lenguaje B.

#include <cstdint>
#include <string_view>
#include "token.hpp"
#include "arena.hpp"
#include "diagnostics.hpp"

class Lexer {
public:
    // Inicialice con todo el contenido del archivo fuente (terminado en NUL).
    void init(std::string_view src, Arena* arena) noexcept;

    // Devuelve el siguiente token (lookahead-1 solo mediante el patrón de vista previa/avance).
    [[nodiscard]] Token next() noexcept;

    // Devuelve el token actual sin consumir.
    [[nodiscard]] const Token& peek() const noexcept { return cur_; }

    // Consume y devuelve el token actual, avanza al siguiente.
    Token advance() noexcept;

    // Consume el token actual si su tipo coincide; devolver verdadero en caso de éxito.
    bool eat(TK kind) noexcept;

    // Como comer(), pero emite un error si el tipo no coincide.
    bool expect(TK kind) noexcept;

    [[nodiscard]] uint32_t line() const noexcept { return line_; }
    [[nodiscard]] uint32_t col()  const noexcept { return col_;  }

    // Literal de cadena interna: se almacena en la arena, devuelve el índice en str_table_
    [[nodiscard]] uint32_t intern_string(std::string_view raw_b_string) noexcept;

    // Acceda a la cadena internada por índice
    [[nodiscard]] const char* get_string(uint32_t idx) const noexcept {
        return (idx < str_count_) ? str_table_[idx] : "";
    }
    [[nodiscard]] uint32_t string_count() const noexcept { return str_count_; }

private:
    void        skip_whitespace_and_comments() noexcept;
    Token       lex_ident_or_kw() noexcept;
    Token       lex_number() noexcept;
    Token       lex_char_lit() noexcept;
    Token       lex_string_lit() noexcept;
    Token       lex_eq_compound() noexcept; // maneja =, =+, =-, =*, etc.

    // Secuencias de escape B: *n *t *0 ** *' *" *e
    [[nodiscard]] char b_escape(char c) noexcept;

    [[nodiscard]] char  cur_c()  const noexcept { return *pos_; }
    [[nodiscard]] char  peek_c() const noexcept { return *(pos_ + 1); }
    char consume_c() noexcept;

    // Búsqueda de palabras clave: hash perfecto mínimo sobre palabras clave B
    [[nodiscard]] TK kw_lookup(std::string_view s) noexcept;

    const char* src_begin_ = nullptr;
    const char* pos_       = nullptr;
    const char* end_       = nullptr;
    uint32_t    line_      = 1;
    uint32_t    col_       = 1;
    Token       cur_;
    Arena*      arena_     = nullptr;

    // Tabla de literales de cadenas (internada, asignada por arena)
    const char* str_table_[kMaxStringLits] = {};
    uint32_t    str_count_ = 0;
};
