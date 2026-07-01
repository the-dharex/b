/*
 * brt.h: encabezado del tiempo de ejecución del lenguaje B.
 */
#ifndef BRT_H
#define BRT_H

#ifdef __cplusplus
extern "C" {
#endif

/* Tipo de palabra (coincide con la salida de bcomp) */
#if defined(_WIN64) || defined(__x86_64__) || defined(__aarch64__) || defined(__LP64__)
  typedef long long          bword_t;
  typedef unsigned long long ubword_t;
#else
  typedef int                bword_t;
  typedef unsigned int       ubword_t;
#endif

/* ── E/S ────────────────────────────────── ────────────────────────────────── */
bword_t b_putchar(bword_t __b_nargs, bword_t c);
bword_t b_getchar(bword_t __b_nargs);
bword_t b_putstr(bword_t __b_nargs, bword_t s);
bword_t b_getstr(bword_t __b_nargs, bword_t buf);
bword_t b_printf(bword_t __b_nargs, bword_t fmt, ...);

/* ── Operaciones de cadena/carácter ──────────────────── ──────────────────── */
/* char(s, n) — obtiene el n-ésimo carácter de la cadena B s */
bword_t b_char(bword_t __b_nargs, bword_t s, bword_t n);
/* lchar(s, n, c) — establece el n-ésimo carácter de la cadena B s */
bword_t b_lchar(bword_t __b_nargs, bword_t s, bword_t n, bword_t c);
/* length(s) — longitud de la cadena B en caracteres */
bword_t b_length(bword_t __b_nargs, bword_t s);
/* concat(s1, s2) — asignar nueva cadena = s1 + s2 */
bword_t b_concat(bword_t __b_nargs, bword_t s1, bword_t s2);

/* ── Memoria (herencia BCPL) ──────────────────────── ──────────────────────── */
/* getvec(n) — asigna n+1 palabras, devuelve el puntero como bword_t */
bword_t b_getvec(bword_t __b_nargs, bword_t n);
/* rlsevec(v, n) — vector de liberación de n+1 palabras */
bword_t b_rlsevec(bword_t __b_nargs, bword_t v, bword_t n);

/* ── Sistema ──────────────────────────────── ──────────────────────────────── */
bword_t b_exit(bword_t __b_nargs, bword_t code);

/* ── Inicio de tiempo de ejecución (llamar una vez al inicio del programa) ───────────────────────────── */
void brt_init(void);

/* ── E/S de archivos (original B) ──────────────────────── ───────────────────────── */
bword_t b_openr(bword_t __b_nargs, bword_t name, bword_t unit);
bword_t b_openw(bword_t __b_nargs, bword_t name, bword_t unit);
bword_t b_read(bword_t __b_nargs, bword_t fd, bword_t buf, bword_t n);
bword_t b_write(bword_t __b_nargs, bword_t fd, bword_t buf, bword_t n);
bword_t b_close(bword_t __b_nargs, bword_t fd);
bword_t b_flush(bword_t __b_nargs, bword_t fd);

#ifdef __cplusplus
}
#endif

#endif /* BRT_H */
