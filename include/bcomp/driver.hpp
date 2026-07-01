#pragma once
// bcomp/driver.hpp: controlador de compilación nativo.

#include "codegen.hpp"
#include <cstdint>

// ── Límites (todos apilados/estáticos) ──────────────────────── ─────────────────────────
static constexpr int   kMaxCcPath   = 512;   // ruta máxima al binario cc
static constexpr int   kMaxTmpPath  = 512;   // ruta máxima al archivo temporal .c
static constexpr int   kMaxOutPath  = 512;   // ruta de salida máxima
static constexpr int   kMaxArgv     = 64;    // entradas máximas de argv para la invocación de cc
static constexpr int   kMaxArgBuf   = 2048;  // almacenamiento total de caracteres para todas las cadenas argv

// ── Información del objetivo ─────────────────────────────── ────────────────────────────────
struct TargetInfo {
    const char* os;        // "linux" | "macos" | "ventanas" | "desconocido"
    const char* arch;      // "x86_64" | "aarch64" | "i386" | "desconocido"
    int         word_bits; // 32 o 64
};

// ── Opciones del controlador ────────────────────────────── ───────────────────────────────
struct DriverOpts {
    const char* input_path    = nullptr; // archivo fuente .b
    const char* output_path   = nullptr; // exe de salida (nullptr = derivación automática)
    bool        emit_c_only   = false;   // --emit-c: detener después de codegen
    bool        keep_c        = false;   // --keep-c: mantiene el archivo temporal .c
    int         opt_level     = 2;       // 0-3
    bool        strip_debug   = false;
    bool        verbose       = false;
    int         word_bits     = kWordBits;
    const char* extra_cc_flags= nullptr; // banderas de paso separadas por espacios
};

// ── Constructor Argv: lista de argumentos de montón cero ────────────────────────────────────
// Almacena todas las cadenas de argumentos en un búfer de caracteres fijo y mantiene una matriz de punteros.
// Todo vive en el marco de la pila de la persona que llama.
struct ArgvBuf {
    const char* argv[kMaxArgv + 1]; // terminado en nulo
    char        buf [kMaxArgBuf];
    int         argc = 0;
    int         used = 0;           // bytes usados ​​en buf

    // Agregue un argumento de cadena. Devuelve falso si no hay espacio.
    bool push(const char* s) noexcept;
    // Agregue "-flag" + valor como argumentos separados
    bool push2(const char* flag, const char* val) noexcept;
    // Finalizar: establece argv[argc] = nullptr
    void finish() noexcept { argv[argc] = nullptr; }
};

// ── Director ────────────────────────────────── ──────────────────────────────────
class Driver {
public:
    bool init(bool verbose = false) noexcept;

    int  compile(const DriverOpts& opts,
                 StmtList*         program,
                 Lexer*            lex) noexcept;

    const char*       cc_path() const noexcept { return cc_path_; }
    const char*       cc_name() const noexcept { return cc_name_; }
    const TargetInfo& target()  const noexcept { return target_;  }

    void print_toolchain_info() const noexcept;

private:
    bool find_compiler()              noexcept;
    bool probe_compiler(const char*p) noexcept;

    // Cree una ruta temporal .c única en out_buf (tamaño >= kMaxTmpPath)
    bool make_temp_c(const char* input_path,
                     char*       out_buf) noexcept;

    bool emit_c_file(const char*       c_path,
                     StmtList*         prog,
                     Lexer*            lex,
                     const DriverOpts& opts) noexcept;

    // Compile argv y ejecute el compilador de C. Devuelve su código de salida.
    int  invoke_cc(const char*       c_src,
                   const char*       out_exe,
                   const DriverOpts& opts) noexcept;

    // Busque brt.c junto a la entrada o en el prefijo de instalación. Escribe hacia fuera (tamaño).
    bool find_brt_c(const char* input_path,
                    char*       out,
                    int         size) noexcept;

    // Localice un binario en PATH. Escribe la ruta absoluta en out (tamaño).
    // Devuelve verdadero en caso de éxito.
    static bool which(const char* name, char* out, int size) noexcept;

    // utilidades str (sin montón)
    static int  str_len(const char* s) noexcept;
    static bool str_copy(char* dst, int dsz, const char* src) noexcept;
    static bool str_cat (char* dst, int dsz, const char* src) noexcept;
    static const char* str_base(const char* path) noexcept; // nombre base
    static const char* str_ext (const char* path) noexcept; // último punto

    char       cc_path_[kMaxCcPath] = {};
    char       cc_name_[64]         = {};
    TargetInfo target_              = {};
    bool       verbose_             = false;
};
