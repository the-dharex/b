#pragma once
// bcomp/token.hpp: definiciones de tokens para el lenguaje B (Thompson 1972).

#include <cstdint>
#include <string_view>
#include "config.hpp"

// ── Tipos de tokens ─────────────────────────────── ───────────────────────────────
enum class TK : uint8_t {
    // Literales
    IntLit,     // 123 0777 (decimal, octal)
    CharLit,    // 'a' '*n' 'abc'
    StrLit,     // "hola*n"

    // Identificador
    Ident,

    // Palabras clave (B 1972)
    KwAuto,     // auto
    KwExtrn,    // extrn
    KwIf,       // y
    KwElse,     // demás
    KwWhile,    // mientras
    KwFor,      // a
    KwSwitch,   // cambiar
    KwCase,     // caso
    KwDefault,  // por defecto
    KwGoto,     // ir a
    KwReturn,   // devolver
    KwBreak,    // mameluco

    // Delimitadores
    LParen,     // (
    RParen,     // )
    LBrace,     // {
    RBrace,     // }
    LBrack,     // [
    RBrack,     // ]
    Semi,       // ;
    Comma,      // ,
    Colon,      // :
    Question,   // ?

    // Aritmética
    Plus,       // +
    Minus,      // -
    Star,       // *
    Slash,      // /
    Percent,    // %

    // un poco un poco
    Amp,        // &
    Pipe,       // |
    Caret,      // ^
    Tilde,      // ~
    LtLt,       // <<
    GtGt,       // >>

    // Comparación
    Lt,         // <
    Gt,         // >
    LtEq,       // <=
    GtEq,       // >=
    EqEq,       // ==
    BangEq,     // !=

    // Lógico
    AmpAmp,     // &&
    PipePipe,   // ||
    Bang,       // !

    // Incremento / Disminución
    PlusPlus,   // ++
    MinusMinus, // --

    // tarea sencilla
    Eq,         // =

    // Asignación compuesta
    EqPlus,     // =+
    EqMinus,    // =-
    EqStar,     // =*
    EqSlash,    // =/
    EqPercent,  // =%
    EqAmp,      // =&
    EqPipe,     // =|
    EqCaret,    // =^
    EqLtLt,     // =<<
    EqGtGt,     // =>>

    Eof,
    Error,
};

// ── Estructura del token ──────
struct Token {
    TK           kind  = TK::Error;
    uint32_t     line  : 20 {0};  // Línea fuente (hasta 1M)
    uint32_t     col   : 12 {0};  // columna de origen (hasta 4096)
    std::string_view lexeme;       // ver en el búfer de origen: sin asignación
    bword_t      ival  {0};        // valor entero/carácter previamente analizado
};

// ── Utilidad ───────────────────────────────── ─────────────────────────────────
[[nodiscard]] constexpr const char* tk_name(TK t) noexcept {
    switch (t) {
        case TK::IntLit:     return "IntLit";
        case TK::CharLit:    return "CharLit";
        case TK::StrLit:     return "StrLit";
        case TK::Ident:      return "Ident";
        case TK::KwAuto:     return "'auto'";
        case TK::KwExtrn:    return "'extrn'";
        case TK::KwIf:       return "'if'";
        case TK::KwElse:     return "'else'";
        case TK::KwWhile:    return "'while'";
        case TK::KwFor:      return "'for'";
        case TK::KwSwitch:   return "'switch'";
        case TK::KwCase:     return "'case'";
        case TK::KwDefault:  return "'default'";
        case TK::KwGoto:     return "'goto'";
        case TK::KwReturn:   return "'return'";
        case TK::KwBreak:    return "'break'";
        case TK::LParen:     return "'('";
        case TK::RParen:     return "')'";
        case TK::LBrace:     return "'{'";
        case TK::RBrace:     return "'}'";
        case TK::LBrack:     return "'['";
        case TK::RBrack:     return "']'";
        case TK::Semi:       return "';'";
        case TK::Comma:      return "','";
        case TK::Colon:      return "':'";
        case TK::Question:   return "'?'";
        case TK::Plus:       return "'+'";
        case TK::Minus:      return "'-'";
        case TK::Star:       return "'*'";
        case TK::Slash:      return "'/'";
        case TK::Percent:    return "'%'";
        case TK::Amp:        return "'&'";
        case TK::Pipe:       return "'|'";
        case TK::Caret:      return "'^'";
        case TK::Tilde:      return "'~'";
        case TK::LtLt:       return "'<<'";
        case TK::GtGt:       return "'>>'";
        case TK::Lt:         return "'<'";
        case TK::Gt:         return "'>'";
        case TK::LtEq:       return "'<='";
        case TK::GtEq:       return "'>='";
        case TK::EqEq:       return "'=='";
        case TK::BangEq:     return "'!='";
        case TK::AmpAmp:     return "'&&'";
        case TK::PipePipe:   return "'||'";
        case TK::Bang:       return "'!'";
        case TK::PlusPlus:   return "'++'";
        case TK::MinusMinus: return "'--'";
        case TK::Eq:         return "'='";
        case TK::EqPlus:     return "'=+'";
        case TK::EqMinus:    return "'=-'";
        case TK::EqStar:     return "'=*'";
        case TK::EqSlash:    return "'=/'";
        case TK::EqPercent:  return "'=%'";
        case TK::EqAmp:      return "'=&'";
        case TK::EqPipe:     return "'=|'";
        case TK::EqCaret:    return "'=^'";
        case TK::EqLtLt:     return "'=<<'";
        case TK::EqGtGt:     return "'=>>'" ;
        case TK::Eof:        return "<EOF>";
        case TK::Error:      return "an invalid character";
        default:             return "<unknown token>";
    }
}

[[nodiscard]] constexpr bool tk_is_assign(TK t) noexcept {
    return t >= TK::Eq && t <= TK::EqGtGt;
}