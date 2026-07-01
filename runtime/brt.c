/*
 * brt.c: implementación del tiempo de ejecución del lenguaje B.
 */
#include "brt.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

#ifdef _WIN32
#  include <io.h>
#  include <fcntl.h>
#  include <windows.h>

/* brt_set_stream_mode: configura un stream de C para E/S en Windows. */
static void brt_set_stream_mode(FILE* stream) {
    int fd = _fileno(stream);
    HANDLE h = (HANDLE)_get_osfhandle(fd);
    DWORD console_mode;
    if (h != INVALID_HANDLE_VALUE && GetConsoleMode(h, &console_mode)) {
        /* Es una consola: dejar en modo texto, solo desactivar buffer */
        _setmode(fd, _O_TEXT);
    } else {
        /* Es un pipe o archivo: modo binario para no alterar \n */
        _setmode(fd, _O_BINARY);
    }
    setvbuf(stream, NULL, _IONBF, 0);
}

static void brt_platform_init(void) {
    brt_set_stream_mode(stdout);
    brt_set_stream_mode(stderr);
}

#else
static void brt_platform_init(void) { /* no se necesita nada en POSIX */ }
#endif

/* Punto de entrada público: llamado desde main() generado */ 
void brt_init(void) { brt_platform_init(); }

/* ── putchar/getchar ────────────────────────── ─────────────────────────── */
bword_t b_putchar(bword_t __b_nargs, bword_t c) {
    (void)__b_nargs;
    return (bword_t)putchar((int)c);
}
bword_t b_getchar(bword_t __b_nargs) {
    (void)__b_nargs;
    int c = getchar();
    return (c == EOF) ? (bword_t)-1 : (bword_t)c;
}

/* ── putstr - escribir cadena B (carácter terminado en nulo*) ─────────────────────── */
bword_t b_putstr(bword_t __b_nargs, bword_t s) {
    (void)__b_nargs;
    const char* p = (const char*)s;
    while (*p) putchar((unsigned char)*p++);
    return 0;
}

/* ── gettr - lee la línea en el vector B (caracteres almacenados como caracteres C) ─────────── */
bword_t b_getstr(bword_t __b_nargs, bword_t buf) {
    (void)__b_nargs;
    char* p = (char*)buf;
    int c;
    while ((c = getchar()) != EOF && c != '\n')
        *p++ = (char)c;
    *p = '\0';
    return buf;
}

/* ── char/lchar ───────────────────────────── ────────────────────────────── */
bword_t b_char(bword_t __b_nargs, bword_t s, bword_t n) {
    (void)__b_nargs;
    return (bword_t)(unsigned char)((const char*)s)[n];
}
bword_t b_lchar(bword_t __b_nargs, bword_t s, bword_t n, bword_t c) {
    (void)__b_nargs;
    ((char*)s)[n] = (char)c;
    return c;
}

/* ── longitud — longitud de la cadena en caracteres ────────────────────────────────── */
bword_t b_length(bword_t __b_nargs, bword_t s) {
    (void)__b_nargs;
    return (bword_t)strlen((const char*)s);
}

/* ── concat — asigna y concatena dos cadenas B ─────────────────────── */
bword_t b_concat(bword_t __b_nargs, bword_t s1, bword_t s2) {
    (void)__b_nargs;
    size_t l1 = strlen((const char*)s1);
    size_t l2 = strlen((const char*)s2);
    char* buf = (char*)malloc(l1 + l2 + 1);
    if (!buf) { fputs("brt: out of memory\n", stderr); exit(1); }
    memcpy(buf,      (const char*)s1, l1);
    memcpy(buf + l1, (const char*)s2, l2);
    buf[l1 + l2] = '\0';
    return (bword_t)buf;
}

/* ── getvec / rlsevec (herencia BCPL) ────────────────────────────────────── */
/* getvec(n): asigna n+1 palabras bword_t, devuelve el puntero como bword_t */
bword_t b_getvec(bword_t __b_nargs, bword_t n) {
    (void)__b_nargs;
    void* p = calloc((size_t)(n + 1), sizeof(bword_t));
    if (!p) { fputs("brt: getvec: out of memory\n", stderr); exit(1); }
    return (bword_t)p;
}

/* rlsevec (v, n): vector libre */
bword_t b_rlsevec(bword_t __b_nargs, bword_t v, bword_t n) {
    (void)__b_nargs;
    (void)n;
    free((void*)v);
    return 0;
}

/* ── salir ───────────────────────────────── ────────────────────────────────── */
bword_t b_exit(bword_t __b_nargs, bword_t code) {
    (void)__b_nargs;
    exit((int)code);
    return 0; /* inalcanzable */
}

/* ── printf — Printf estilo B con %d %o %s %c %% ────────────────────────── */
/*
 * Formato de impresión B:
 *   %d entero decimal
 *   %o entero octal
 *   %s cadena
 *   %c personaje
 *   %% literal %
 *   *n nueva línea en la cadena de formato
 */
bword_t b_printf(bword_t __b_nargs, bword_t fmt_w, ...) {
    (void)__b_nargs;
    const char* fmt = (const char*)fmt_w;
    va_list ap;
    va_start(ap, fmt_w);
    while (*fmt) {
        if (*fmt == '%') {
            ++fmt;
            switch (*fmt) {
                case 'd': {
                    bword_t v = va_arg(ap, bword_t);
                    fprintf(stdout, "%lld", (long long)v);
                    break;
                }
                case 'o': {
                    bword_t v = va_arg(ap, bword_t);
                    fprintf(stdout, "%llo", (unsigned long long)v);
                    break;
                }
                case 's': {
                    bword_t v = va_arg(ap, bword_t);
                    fputs((const char*)v, stdout);
                    break;
                }
                case 'c': {
                    bword_t v = va_arg(ap, bword_t);
                    putchar((int)v);
                    break;
                }
                case '%':
                    putchar('%');
                    break;
                default:
                    putchar('%');
                    putchar(*fmt);
                    break;
            }
        } else {
            putchar((unsigned char)*fmt);
        }
        ++fmt;
    }
    va_end(ap);
    /* En Windows, la salida estándar se almacena completamente en el búfer cuando no está conectada a una consola. */
#ifdef _WIN32
    fflush(stdout);
#endif
    return 0;
}

/* ── E/S de archivos ─────────────────────────────── ──────────────────────────────── */
/* B utiliza números enteros pequeños como descriptores de archivos, asignados a FILE* mediante una tabla. */
#define BRT_MAX_FD 16
static FILE* brt_fd_tab[BRT_MAX_FD];

static void brt_fd_init(void) {
    static int init = 0;
    if (init) return;
    brt_fd_tab[0] = stdin;
    brt_fd_tab[1] = stdout;
    brt_fd_tab[2] = stderr;
    init = 1;
}

bword_t b_openr(bword_t __b_nargs, bword_t name, bword_t unit) {
    (void)__b_nargs;
    (void)unit;
    brt_fd_init();
    FILE* f = fopen((const char*)name, "rb");
    if (!f) return -1;
    for (int i = 3; i < BRT_MAX_FD; ++i) {
        if (!brt_fd_tab[i]) { brt_fd_tab[i] = f; return i; }
    }
    fclose(f); return -1;
}

bword_t b_openw(bword_t __b_nargs, bword_t name, bword_t unit) {
    (void)__b_nargs;
    (void)unit;
    brt_fd_init();
    FILE* f = fopen((const char*)name, "wb");
    if (!f) return -1;
    for (int i = 3; i < BRT_MAX_FD; ++i) {
        if (!brt_fd_tab[i]) { brt_fd_tab[i] = f; return i; }
    }
    fclose(f); return -1;
}

bword_t b_read(bword_t __b_nargs, bword_t fd, bword_t buf, bword_t n) {
    (void)__b_nargs;
    brt_fd_init();
    if (fd < 0 || fd >= BRT_MAX_FD || !brt_fd_tab[fd]) return -1;
    return (bword_t)fread((void*)buf, 1, (size_t)n, brt_fd_tab[fd]);
}

bword_t b_write(bword_t __b_nargs, bword_t fd, bword_t buf, bword_t n) {
    (void)__b_nargs;
    brt_fd_init();
    if (fd < 0 || fd >= BRT_MAX_FD || !brt_fd_tab[fd]) return -1;
    return (bword_t)fwrite((const void*)buf, 1, (size_t)n, brt_fd_tab[fd]);
}

bword_t b_close(bword_t __b_nargs, bword_t fd) {
    (void)__b_nargs;
    brt_fd_init();
    if (fd < 3 || fd >= BRT_MAX_FD || !brt_fd_tab[fd]) return -1;
    fclose(brt_fd_tab[fd]);
    brt_fd_tab[fd] = NULL;
    return 0;
}

bword_t b_flush(bword_t __b_nargs, bword_t fd) {
    (void)__b_nargs;
    brt_fd_init();
    if (fd < 0 || fd >= BRT_MAX_FD || !brt_fd_tab[fd]) return -1;
    return fflush(brt_fd_tab[fd]) == 0 ? 0 : -1;
}
