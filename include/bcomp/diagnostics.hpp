// bcomp/diagnostics.hpp: informes de errores/advertencias.

#pragma once
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>

struct Diag {
    static thread_local int         error_count;
    static thread_local const char* filename;
    static thread_local const char* src_begin_; // inicio del buffer fuente actual
    static thread_local const char* src_end_;   // fin (exclusive) del buffer fuente actual

    static void set_file(const char* f) noexcept { filename = f; }

    static void set_source(const char* src, std::size_t size) noexcept {
        src_begin_ = src;
        src_end_   = src + size;
    }

    // ── print_snippet: imprime la linea `line` del buffer fuente actual.
    static void print_snippet(uint32_t line, uint32_t col, uint32_t len) noexcept {
        if (!src_begin_ || !src_end_ || src_begin_ >= src_end_) return;
        if (line == 0 || col == 0) return;

        const char* p = src_begin_;
        uint32_t cur_line = 1;
        while (cur_line < line && p < src_end_) {
            if (*p == '\n') ++cur_line;
            ++p;
        }
        if (cur_line != line) return; // linea fuera de rango (no deberia pasar)

        const char* line_start = p;
        const char* line_end   = p;
        while (line_end < src_end_ && *line_end != '\n') ++line_end;

        std::fprintf(stderr, "  %4u | %.*s\n", line,
                     (int)(line_end - line_start), line_start);

        std::fprintf(stderr, "       | ");
        for (uint32_t i = 1; i < col; ++i) std::fputc(' ', stderr);
        std::fputc('^', stderr);
        for (uint32_t i = 1; i < len; ++i) std::fputc('~', stderr);
        std::fputc('\n', stderr);
    }

    // ── error: mensaje con linea+columna+longitud explicita del rango a subrayar.
    static void error(uint32_t line, uint32_t col, uint32_t len, const char* msg) noexcept {
        std::fprintf(stderr, "%s:%u:%u: error: %s\n", filename, line, col, msg);
        print_snippet(line, col, len);
        ++error_count;
    }

    static void error(uint32_t line, uint32_t col, const char* msg) noexcept {
        error(line, col, 1, msg);
    }

    static void error(uint32_t line, const char* msg) noexcept {
        std::fprintf(stderr, "%s:%u: error: %s\n", filename, line, msg);
        ++error_count;
    }

    static void warn(uint32_t line, uint32_t col, uint32_t len, const char* msg) noexcept {
        std::fprintf(stderr, "%s:%u:%u: warning: %s\n", filename, line, col, msg);
        print_snippet(line, col, len);
    }

    static void warn(uint32_t line, const char* msg) noexcept {
        std::fprintf(stderr, "%s:%u: warning: %s\n", filename, line, msg);
    }

    static void fatal(const char* msg) noexcept {
        std::fprintf(stderr, "bcomp: fatal: %s\n", msg);
        std::exit(1);
    }

    static void ice(const char* msg) noexcept {
        // Error interno del compilador
        std::fprintf(stderr, "bcomp: internal compiler error: %s\n", msg);
        std::exit(2);
    }

    [[nodiscard]] static bool ok() noexcept { return error_count == 0; }
};

inline thread_local int         Diag::error_count = 0;
inline thread_local const char* Diag::filename     = "<input>";
inline thread_local const char* Diag::src_begin_    = nullptr;
inline thread_local const char* Diag::src_end_      = nullptr;