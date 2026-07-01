// bcomp/main.cpp: punto de entrada, CLI y controlador de compilación.

#include "bcomp/config.hpp"
#include "bcomp/arena.hpp"
#include "bcomp/lexer.hpp"
#include "bcomp/parser.hpp"
#include "bcomp/optimizer.hpp"
#include "bcomp/driver.hpp"
#include "bcomp/diagnostics.hpp"
#include "bcomp/ir.hpp"
#include "bcomp/irgen.hpp"
#include "bcomp/codegen_x64.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>
#include <atomic>
#include <memory>
#include <algorithm>

#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  include <windows.h>
#  define PATH_SEP '\\'
#  define PATH_LIST_SEP ';'
#else
#  include <unistd.h>
#  include <sys/stat.h>
#  include <stdlib.h>   // realpath
#  include <limits.h>   // PATH_MAX
#  define PATH_SEP '/'
#  define PATH_LIST_SEP ':'
#endif

// ── Leer el archivo completo en la arena ──────
static const char* read_file(const char* path, std::size_t* out_size,
                             Arena& arena) noexcept {
    std::FILE* f = std::fopen(path, "rb");
    if (!f) Diag::fatal("cannot open input file");
    std::fseek(f, 0, SEEK_END);
    long sz = std::ftell(f);
    std::rewind(f);
    if (sz <= 0) { std::fclose(f); Diag::fatal("empty or unreadable input file"); }
    char* buf = arena.alloc_bytes(static_cast<std::size_t>(sz) + 1);
    if (!buf)  { std::fclose(f); Diag::fatal("out of arena memory reading file"); }
    std::fread(buf, 1, static_cast<std::size_t>(sz), f);
    buf[sz] = '\0';
    std::fclose(f);
    *out_size = static_cast<std::size_t>(sz);
    return buf;
}

// ── Utilidades de string (sin heap) ──────────────────────────────────────────
static int  sx_len (const char* s) noexcept { int n=0; while(s&&s[n]) ++n; return n; }
static void sx_copy(char* d, int dsz, const char* s) noexcept {
    int i=0; while(s&&s[i]&&i<dsz-1){d[i]=s[i];++i;} d[i]='\0';
}
static void sx_cat (char* d, int dsz, const char* s) noexcept {
    int u=sx_len(d); sx_copy(d+u, dsz-u, s);
}

// ── Buscar un ejecutable en PATH ──────────
static bool sx_which(const char* name, char* out, int outsz) noexcept {
    if (!name || !name[0]) return false;
    // Ruta absoluta o relativa ya dada
    if (name[0]=='/'||name[0]=='.'||(name[0]&&name[1]==':')) {
#ifdef _WIN32
        if (GetFileAttributesA(name)!=INVALID_FILE_ATTRIBUTES)
            { sx_copy(out,outsz,name); return true; }
#else
        if (access(name,X_OK)==0) { sx_copy(out,outsz,name); return true; }
#endif
        return false;
    }
    const char* path_env = getenv("PATH");
    if (!path_env) path_env = "/usr/local/bin:/usr/bin:/bin";
    const char* p = path_env;
    while (*p) {
        char dir[384]; int dl=0;
        while (*p && *p!=PATH_LIST_SEP && dl<(int)sizeof(dir)-1) dir[dl++]=*p++;
        dir[dl]='\0';
        if (*p==PATH_LIST_SEP) ++p;
        if (!dl) continue;
        char cand[512]; sx_copy(cand,sizeof(cand),dir);
        int cl=sx_len(cand);
        if (cl<(int)sizeof(cand)-1){cand[cl]=PATH_SEP;cand[cl+1]='\0';}
        sx_cat(cand,sizeof(cand),name);
#ifdef _WIN32
        if (GetFileAttributesA(cand)!=INVALID_FILE_ATTRIBUTES)
            { sx_copy(out,outsz,cand); return true; }
        sx_cat(cand,sizeof(cand),".exe");
        if (GetFileAttributesA(cand)!=INVALID_FILE_ATTRIBUTES)
            { sx_copy(out,outsz,cand); return true; }
#else
        if (access(cand,X_OK)==0) { sx_copy(out,outsz,cand); return true; }
#endif
    }
    return false;
}

// ── Encontrar el compilador C disponible en el sistema ───────────────────────
static bool find_cc(char* out_path, int path_sz,
                    char* out_name, int name_sz) noexcept {
#if defined(BCOMP_OS_WINDOWS)
    static const char* const cands[] = { "gcc","clang","cl","cc", nullptr };
#elif defined(BCOMP_OS_MACOS)
    static const char* const cands[] = { "clang","gcc","gcc-14","gcc-13","cc", nullptr };
#else
    static const char* const cands[] = { "gcc","clang","gcc-14","gcc-13","gcc-12","cc", nullptr };
#endif
    for (int i = 0; cands[i]; ++i) {
        if (!sx_which(cands[i], out_path, path_sz)) continue;
        // Nombre corto = basename sin extensión .exe
        const char* base = out_path;
        const char* sl = std::strrchr(out_path, PATH_SEP);
        if (sl) base = sl + 1;
        sx_copy(out_name, name_sz, base);
        int nl = sx_len(out_name);
        if (nl>4 && out_name[nl-4]=='.' &&
            out_name[nl-3]=='e' && out_name[nl-2]=='x' && out_name[nl-1]=='e')
            out_name[nl-4] = '\0';
        return true;
    }
    return false;
}

// ── Encontrar brt.c buscando en varios directorios ───────────────────────────
static bool find_brt_c(const char* input_path, char* out, int outsz) noexcept {
    // Directorio del propio ejecutable bcomp (ruta absoluta garantizada)
    char dir_exe[384] = "";
#ifdef _WIN32
    {
        char exe_path[MAX_PATH] = "";
        GetModuleFileNameA(nullptr, exe_path, sizeof(exe_path));
        char* sl = std::strrchr(exe_path, '\\');
        if (sl) { *sl = '\0'; sx_copy(dir_exe, sizeof(dir_exe), exe_path); }
    }
#elif defined(__linux__)
    {
        char exe_path[512] = "";
        ssize_t r = readlink("/proc/self/exe", exe_path, sizeof(exe_path)-1);
        if (r > 0) {
            exe_path[r] = '\0';
            char* sl = std::strrchr(exe_path, '/');
            if (sl) { *sl = '\0'; sx_copy(dir_exe, sizeof(dir_exe), exe_path); }
        }
    }
#elif defined(__APPLE__)
    // _NSGetExecutablePath requiere libc++; fallback relativo al CWD
#endif

    // dir_exe + \runtime  (slot relleno abajo)
    char dir_exe_rt[512] = "";
    if (dir_exe[0]) {
        sx_copy(dir_exe_rt, sizeof(dir_exe_rt), dir_exe);
#ifdef _WIN32
        sx_cat(dir_exe_rt, sizeof(dir_exe_rt), "\\runtime");
#else
        sx_cat(dir_exe_rt, sizeof(dir_exe_rt), "/runtime");
#endif
    }

    // Directorio del archivo de entrada.
    char dir_input[384] = "";
    if (input_path) {
        const char* sl  = std::strrchr(input_path, '/');
        const char* sl2 = std::strrchr(input_path, '\\');
        if (sl2 > sl) sl = sl2;
        if (sl && sl > input_path) {
            int dl = (int)(sl - input_path);
            if (dl < (int)sizeof(dir_input)-1) {
                for (int i=0;i<dl;++i) dir_input[i]=input_path[i];
                dir_input[dl] = '\0';
            }
        }
    }

    // Orden de búsqueda: rutas absolutas primero, relativas como último recurso.
    const char* prefixes[] = {
        dir_exe,                            // junto a bcomp.exe  (absoluta)
        dir_exe_rt,                         // <exe_dir>/runtime  (absoluta)
        dir_input,                          // junto al .b        (puede ser relativa)
        "runtime",                          // runtime/ desde CWD (relativa, fallback)
        "../runtime",                       // un nivel arriba    (relativa, fallback)
        "/usr/local/share/bcomp/runtime",
        "/usr/share/bcomp/runtime",
        "/opt/bcomp/runtime",
        nullptr
    };

    for (int i = 0; prefixes[i]; ++i) {
        if (!prefixes[i][0]) continue;
        char path[512];
        sx_copy(path, sizeof(path), prefixes[i]);
        sx_cat (path, sizeof(path), "/brt.c");
        std::FILE* f = std::fopen(path, "r");
        if (!f) {
            // Windows: intentar también con backslash separador
#ifdef _WIN32
            sx_copy(path, sizeof(path), prefixes[i]);
            sx_cat (path, sizeof(path), "\\brt.c");
            f = std::fopen(path, "r");
#endif
        }
        if (!f) continue;
        std::fclose(f);

        // Resolver a ruta absoluta antes de devolver para que el link command
        // funcione independientemente del CWD al momento de la invocación.
#ifdef _WIN32
        char abs_path[MAX_PATH] = "";
        if (GetFullPathNameA(path, MAX_PATH, abs_path, nullptr) > 0)
            sx_copy(out, outsz, abs_path);
        else
            sx_copy(out, outsz, path);
#else
        // realpath() exige un buffer de al menos PATH_MAX bytes cuando se le
        // pasa un destino no-nulo (POSIX.1-2008).
#ifndef PATH_MAX
#define PATH_MAX 4096
#endif
        char abs_path[PATH_MAX] = "";
        if (realpath(path, abs_path))
            sx_copy(out, outsz, abs_path);
        else
            sx_copy(out, outsz, path);
#endif
        return true;
    }
    return false;
}

// ── CLI ──────────────────────────────────────────────────────────────────────
struct Opts {
    static constexpr int kMaxInputs = 64;
    const char* inputs[kMaxInputs];
    int         n_inputs       = 0;
    const char* output         = nullptr;
    bool        verbose        = false;
    bool        strip          = false;
    bool        dump_toks      = false;
    bool        dump_ast       = false;
    bool        emit_c         = false;
    bool        keep_c         = false;
    int         opt_level      = 2;
    int         word_bits      = kWordBits;
    const char* extra_cc       = nullptr;
    bool        native         = true;
    bool        use_c_backend  = false;
    bool        emit_obj       = false;
    int         jobs           = 0; // 0 = auto (hardware_concurrency), 1 = secuencial
};

[[noreturn]] static void usage(const char* argv0) noexcept {
    std::fprintf(stderr,
        "bcomp v%d.%d — B language compiler\n"
        "Usage: %s [options] <file1.b> [file2.b ...]\n\n"
        "Output options:\n"
        "  -o <file>       Output file (executable, .o, or .c)\n"
        "  --emit-obj      Write native .o object file(s) only (no link)\n"
        "  --emit-c        Write C source only (no compile step)\n"
        "  --keep-c        Keep intermediate .c file(s) (with --c-backend)\n\n"
        "Backend (default: native x64):\n"
        "  --native        Native x64 backend — ELF64/Mach-O/PE-COFF [default]\n"
        "  --c-backend     C transpiler backend (requires gcc/clang on PATH)\n\n"
        "Optimization:\n"
        "  -O0             No optimization\n"
        "  -O1             Constant folding + dead-code elimination\n"
        "  -O2             O1 + strength reduction + constant propagation (default)\n"
        "  -O3             O2 + aggressive optimization passes\n\n"
        "Code generation:\n"
        "  --strip         Omit debug comments in generated C\n"
        "  --word32        Force 32-bit word size\n"
        "  --word64        Force 64-bit word size\n"
        "  -Xcc \"flags\"    Pass extra flags to the backend C compiler\n"
        "  -j <N>          Parallel jobs for multi-file native compilation\n"
        "                  (0 or omitted = auto-detect CPU cores, 1 = sequential)\n\n"
        "Debugging:\n"
        "  --dump-tokens   Print tokens to stderr\n"
        "  --dump-ast      Print AST summary to stderr (not yet implemented)\n"
        "  -v              Verbose: print toolchain, timings, stats\n"
        "  -h, --help      Show this help\n",
        kMajor, kMinor, argv0);
    std::exit(0);
}

static Opts parse_args(int argc, char** argv) noexcept {
    Opts o;
    for (int i = 1; i < argc; ++i) {
        const char* a = argv[i];
        if (a[0] == '-' && a[1] != '\0') {
            if      (std::strcmp(a,"-o")==0 && i+1<argc)    { o.output    = argv[++i]; }
            else if (std::strcmp(a,"-v")==0)                 { o.verbose   = true; }
            else if (std::strcmp(a,"--strip")==0)            { o.strip     = true; }
            else if (std::strcmp(a,"--word32")==0)           { o.word_bits = 32; }
            else if (std::strcmp(a,"--word64")==0)           { o.word_bits = 64; }
            else if (std::strcmp(a,"--emit-c")==0)           { o.emit_c    = true; }
            else if (std::strcmp(a,"--keep-c")==0)           { o.keep_c    = true; }
            else if (std::strcmp(a,"--dump-tokens")==0)      { o.dump_toks = true; }
            else if (std::strcmp(a,"--dump-ast")==0)         { o.dump_ast  = true; }
            else if (std::strcmp(a,"-O0")==0)                { o.opt_level = 0; }
            else if (std::strcmp(a,"-O1")==0)                { o.opt_level = 1; }
            else if (std::strcmp(a,"-O2")==0)                { o.opt_level = 2; }
            else if (std::strcmp(a,"-O3")==0)                { o.opt_level = 3; }
            else if (std::strcmp(a,"-Xcc")==0 && i+1<argc)  { o.extra_cc  = argv[++i]; }
            else if (std::strcmp(a,"-j")==0 && i+1<argc)    { o.jobs      = std::atoi(argv[++i]); }
            else if (std::strcmp(a,"--native")==0)           { o.native=true; o.use_c_backend=false; }
            else if (std::strcmp(a,"--c-backend")==0)        { o.use_c_backend=true; o.native=false; }
            else if (std::strcmp(a,"--emit-obj")==0)         { o.native=true; o.emit_obj=true; o.use_c_backend=false; }
            else if (std::strcmp(a,"-h")==0||std::strcmp(a,"--help")==0) { usage(argv[0]); }
            else {
                std::fprintf(stderr,"bcomp: unknown option '%s'\n",a);
                std::exit(1);
            }
        } else {
            if (o.n_inputs < Opts::kMaxInputs) o.inputs[o.n_inputs++] = a;
            else { std::fprintf(stderr,"bcomp: too many input files (max %d)\n",Opts::kMaxInputs); std::exit(1); }
        }
    }
    if (o.n_inputs == 0) {
        std::fprintf(stderr,"bcomp: no input file specified\n");
        usage(argv[0]);
    }
    if (o.n_inputs > 1 && (o.emit_c || o.dump_toks || o.dump_ast)) {
        std::fprintf(stderr,
            "bcomp: --emit-c/--dump-tokens/--dump-ast support a single input file only\n");
        std::exit(1);
    }
    return o;
}

// ── Derivar ruta de salida reemplazando extensión ─────────────────────────────
static const char* derive_path(const char* input, const char* new_ext) noexcept {
    char buf[512];
    const char* base = input;
    const char* sl = std::strrchr(base, '/');
    if (!sl) sl = std::strrchr(base, '\\');
    if (sl) base = sl + 1;
    const char* dot = std::strrchr(base, '.');
    int slen = dot ? (int)(dot - base) : (int)std::strlen(base);
    if (slen > 400) slen = 400;
    for (int i = 0; i < slen; ++i) buf[i] = base[i];
    buf[slen] = '\0';
    std::strncat(buf, new_ext, sizeof(buf) - (size_t)slen - 1);
    char* out = g_arena.alloc_bytes(std::strlen(buf) + 1);
    std::strcpy(out, buf);
    return out;
}

// ── Compilar un único .b -> archivo objeto nativo ─────────────────────────────
static bool compile_one_native(const Opts& cli, const char* input_path,
                                const char* obj_path, bool verbose,
                                Arena& arena) noexcept {
    Diag::set_file(input_path);

    std::size_t src_size = 0;
    const char* src = read_file(input_path, &src_size, arena);
    Diag::set_source(src, src_size);

    Lexer lex;
    lex.init({src, src_size}, &arena);

    if (cli.dump_toks) {
        Lexer dbg;
        dbg.init({src, src_size}, &arena);
        while (dbg.peek().kind != TK::Eof) {
            Token t = dbg.advance();
            std::fprintf(stderr, "%4u:%-3u %-14s '%.*s'\n",
                         t.line, t.col, tk_name(t.kind),
                         (int)t.lexeme.size(), t.lexeme.data());
        }
        src = read_file(input_path, &src_size, arena);
        lex.init({src, src_size}, &arena);
    }

    Parser parser;
    parser.init(&lex, &arena);
    StmtList* program = parser.parse_program();

    if (!Diag::ok()) {
        std::fprintf(stderr, "bcomp: %s: compilation failed with %d error(s)\n",
                     input_path, Diag::error_count);
        return false;
    }

    if (cli.opt_level > 0) {
        Optimizer opt;
        opt.init(&arena, static_cast<OptLevel>(cli.opt_level));
        program = opt.optimize_program(program);
        if (verbose) {
            const auto& s = opt.stats();
            std::fprintf(stderr,
                "bcomp: %s: opt stats: folds=%u algebraic=%u strength=%u "
                "dead_branches=%u dead_stmts=%u propagations=%u\n",
                input_path, s.folds, s.algebraic, s.strength,
                s.dead_branches, s.dead_stmts, s.propagations);
        }
    }
    if (!Diag::ok()) {
        std::fprintf(stderr, "bcomp: %s: optimization step produced errors\n", input_path);
        return false;
    }

    IRGen irgen;
    irgen.init(&arena);
    IRProgram* irprog = irgen.lower(program, &lex);
    if (!Diag::ok()) {
        std::fprintf(stderr, "bcomp: %s: IR lowering failed\n", input_path);
        return false;
    }

#if   defined(BCOMP_OS_MACOS)
    ObjFormat fmt = ObjFormat::MACHO64;
#elif defined(BCOMP_OS_WINDOWS)
    ObjFormat fmt = ObjFormat::PE_COFF;
#else
    ObjFormat fmt = ObjFormat::ELF64;
#endif

    if (verbose) {
        const char* fmt_name =
            fmt == ObjFormat::PE_COFF  ? "PE/COFF (Windows x64 ABI)"  :
            fmt == ObjFormat::MACHO64  ? "Mach-O  (SysV ABI)"         :
                                         "ELF64   (SysV ABI)";
        std::fprintf(stderr, "bcomp: object format: %s\n", fmt_name);
    }

    std::FILE* of = std::fopen(obj_path, "wb");
    if (!of) { std::fprintf(stderr, "bcomp: cannot create '%s'\n", obj_path); return false; }

    CodegenX64 x64;
    x64.init(&arena, fmt, verbose);
    bool ok = x64.emit_program(irprog, of);
    std::fclose(of);
    if (!ok) { std::fprintf(stderr, "bcomp: %s: native codegen failed\n", input_path); return false; }

    if (verbose)
        std::fprintf(stderr, "bcomp: wrote %s: %s\n",
            fmt == ObjFormat::ELF64   ? "ELF64"   :
            fmt == ObjFormat::MACHO64 ? "Mach-O"  : "PE/COFF", obj_path);
    return true;
}

// ── Invocar el linker con CreateProcess (Windows) o system() (POSIX) ─────────
static int link_native(const Opts& cli,
                       const char* const* obj_ptrs, int n_objs) noexcept {
    // 1. Encontrar compilador C
    char cc_path[512] = "";
    char cc_name[64]  = "";
    if (!find_cc(cc_path, sizeof(cc_path), cc_name, sizeof(cc_name))) {
        std::fprintf(stderr,
            "bcomp: no C compiler found on PATH\n"
            "  Tried: gcc, clang, cl, cc\n"
            "  Install MinGW-w64 (Windows) or gcc/clang (Linux/macOS)\n");
        return 1;
    }
    if (cli.verbose)
        std::fprintf(stderr, "bcomp: linker: %s (%s)\n", cc_name, cc_path);

    char brt_c[512] = "";
    if (!find_brt_c(cli.n_inputs > 0 ? cli.inputs[0] : nullptr,
                    brt_c, sizeof(brt_c))) {
        std::fprintf(stderr,
            "bcomp: cannot find runtime/brt.c\n"
            "  Searched next to the input file, runtime/, ../runtime/,\n"
            "  next to bcomp executable, and system install paths.\n"
            "  Make sure the 'runtime/' directory is present.\n");
        return 1;
    }
    if (cli.verbose)
        std::fprintf(stderr, "bcomp: runtime: %s\n", brt_c);

    // Directorio de brt.c (para -I).
    char brt_dir[512] = ".";
    {
        sx_copy(brt_dir, sizeof(brt_dir), brt_c);
        char* sl  = std::strrchr(brt_dir, '/');
        char* sl2 = std::strrchr(brt_dir, '\\');
        char* cut = (sl > sl2) ? sl : sl2;
        if (cut && cut > brt_dir) *cut = '\0';
        else sx_copy(brt_dir, sizeof(brt_dir), ".");
    }

    const char* out_exe = cli.output ? cli.output : "a.out";

    // Convertir \ -> / en rutas para evitar problemas de quoting en cmd.exe
    auto to_fwd = [](char* p) {
        for (; *p; ++p) if (*p == '\\') *p = '/';
    };

    char brt_c_fwd[512];   sx_copy(brt_c_fwd,  sizeof(brt_c_fwd),  brt_c);   to_fwd(brt_c_fwd);
    char brt_dir_fwd[512]; sx_copy(brt_dir_fwd, sizeof(brt_dir_fwd), brt_dir); to_fwd(brt_dir_fwd);

    // out_exe: si es solo un nombre (sin dir), no necesita conversión
    char out_exe_fwd[512]; sx_copy(out_exe_fwd, sizeof(out_exe_fwd), out_exe); to_fwd(out_exe_fwd);

#if defined(BCOMP_OS_WINDOWS)
    bool is_msvc = (cc_name[0]=='c' && cc_name[1]=='l' && !cc_name[2]);
#else
    bool is_msvc = false;
#endif

    char link_cmd[4096];
    int  off = 0;

    auto remaining = [&]() -> size_t {
        return (off >= (int)sizeof(link_cmd)) ? 0 : sizeof(link_cmd) - (size_t)off;
    };

    // Función helper: agrega " argumento" (con espacio delante).
    auto ap = [&](const char* s) {
        bool has_space = false;
        for (const char* p = s; *p; ++p) if (*p == ' ') { has_space = true; break; }
        if (has_space)
            off += std::snprintf(link_cmd+off, remaining(), " \"%s\"", s);
        else
            off += std::snprintf(link_cmd+off, remaining(), " %s", s);
    };

    // El ejecutable siempre entre comillas.
    off += std::snprintf(link_cmd + off, remaining(),
                         "\"%s\"", cc_path);

    if (is_msvc) {
        ap("/nologo");
        for (int i = 0; i < n_objs; ++i) ap(obj_ptrs[i]);
        ap(brt_c_fwd);
        // /I<dir> sin espacio entre flag y valor (MSVC lo admite así)
        { char t[520]; std::snprintf(t, sizeof(t), "/I%s", brt_dir_fwd); ap(t); }
        // /Fe:<out> sin espacio
        { char t[520]; std::snprintf(t, sizeof(t), "/Fe:%s", out_exe_fwd); ap(t); }
        ap("/link"); ap("/SUBSYSTEM:CONSOLE");
    } else {
        // GCC / Clang / MinGW
        for (int i = 0; i < n_objs; ++i) ap(obj_ptrs[i]);
        ap(brt_c_fwd);
        // -I<dir> sin espacio: gcc acepta "-Iruta" como un solo token
        { char t[520]; std::snprintf(t, sizeof(t), "-I%s", brt_dir_fwd); ap(t); }
        // -o y ruta como tokens separados (gcc no admite "-oruta")
        ap("-o");
        ap(out_exe_fwd);
        ap("-lm");
        ap("-w");
    }

    if (cli.verbose)
        std::fprintf(stderr, "bcomp: link: %s\n", link_cmd);

    int lrc = std::system(link_cmd);
    if (lrc != 0)
        std::fprintf(stderr, "bcomp: link failed (code %d)\n"
                              "  Command was: %s\n", lrc, link_cmd);
    return lrc;
}

// ── main ─────────────────────────────────────────────────────────────────────
int main(int argc, char** argv) {
    Opts cli = parse_args(argc, argv);

    // ── Backend nativo ────────────────────────────────────────────────────────
    if (!cli.use_c_backend) {
        char obj_paths[Opts::kMaxInputs][512];
        const char* obj_ptrs[Opts::kMaxInputs];

        for (int i = 0; i < cli.n_inputs; ++i) {
            const char* obj_path;
            if (cli.emit_obj && cli.output && cli.n_inputs == 1) {
                obj_path = cli.output;
            } else {
                obj_path = derive_path(cli.inputs[i], ".o");
            }
            std::strncpy(obj_paths[i], obj_path, sizeof(obj_paths[i]) - 1);
            obj_paths[i][sizeof(obj_paths[i]) - 1] = '\0';
            obj_ptrs[i] = obj_paths[i];
        }

        int n_threads = cli.jobs;
        if (n_threads <= 0) {
            unsigned hw = std::thread::hardware_concurrency();
            n_threads = (hw == 0) ? 1 : static_cast<int>(hw);
        }
        n_threads = std::min(n_threads, cli.n_inputs);
        n_threads = std::max(n_threads, 1);

        if (cli.verbose)
            std::fprintf(stderr, "bcomp: compiling %d file(s) with %d thread(s)\n",
                         cli.n_inputs, n_threads);

        std::vector<char> ok_flags(static_cast<size_t>(cli.n_inputs), 0);
        std::atomic<int> next_idx{0};

        auto worker = [&]() {
            auto local_arena = std::make_unique<Arena>();

            for (;;) {
                int i = next_idx.fetch_add(1, std::memory_order_relaxed);
                if (i >= cli.n_inputs) break;

                local_arena->reset(); // reusar la arena entre archivos del mismo hilo

                bool ok = compile_one_native(cli, cli.inputs[i], obj_paths[i],
                                             cli.verbose, *local_arena);
                ok_flags[static_cast<size_t>(i)] = ok ? 1 : 0;
            }
        };

        if (n_threads == 1) {
            // Camino secuencial explicito: evita crear std::thread y usa
            // la arena global, igual que el comportamiento original.
            for (int i = 0; i < cli.n_inputs; ++i) {
                bool ok = compile_one_native(cli, cli.inputs[i], obj_paths[i],
                                             cli.verbose, g_arena);
                ok_flags[static_cast<size_t>(i)] = ok ? 1 : 0;
                g_arena.reset();
            }
        } else {
            std::vector<std::thread> pool;
            pool.reserve(static_cast<size_t>(n_threads));
            for (int t = 0; t < n_threads; ++t) pool.emplace_back(worker);
            for (auto& th : pool) th.join();
        }

        bool any_failed = false;
        for (int i = 0; i < cli.n_inputs; ++i) {
            if (!ok_flags[static_cast<size_t>(i)]) any_failed = true;
        }
        if (any_failed) return 1;

        if (cli.emit_obj) return 0;

        int lrc = link_native(cli, obj_ptrs, cli.n_inputs);

        // Limpiar .o intermedios generados automáticamente
        if (!cli.emit_obj) {
            for (int i = 0; i < cli.n_inputs; ++i) {
                if (!(cli.output && cli.n_inputs == 1))
                    std::remove(obj_paths[i]);
            }
        }
        return lrc;
    }

    // ── C backend ────────────────────────────────────────────────────────────
    Driver driver;
    if (!cli.emit_c) {
        if (!driver.init(cli.verbose)) return 1;
        if (cli.verbose) driver.print_toolchain_info();
    }

    if (cli.n_inputs == 1) {
        Diag::set_file(cli.inputs[0]);
        std::size_t src_size = 0;
        const char* src = read_file(cli.inputs[0], &src_size, g_arena);
        Diag::set_source(src, src_size);

        Lexer lex;
        lex.init({src, src_size}, &g_arena);

        if (cli.dump_toks) {
            Lexer dbg;
            dbg.init({src, src_size}, &g_arena);
            while (dbg.peek().kind != TK::Eof) {
                Token t = dbg.advance();
                std::fprintf(stderr, "%4u:%-3u %-14s '%.*s'\n",
                             t.line, t.col, tk_name(t.kind),
                             (int)t.lexeme.size(), t.lexeme.data());
            }
            g_arena.reset();
            src = read_file(cli.inputs[0], &src_size, g_arena);
            lex.init({src, src_size}, &g_arena);
        }

        Parser parser;
        parser.init(&lex, &g_arena);
        StmtList* program = parser.parse_program();

        if (!Diag::ok()) {
            std::fprintf(stderr, "bcomp: compilation failed with %d error(s)\n",
                         Diag::error_count);
            return 1;
        }

        if (cli.opt_level > 0) {
            Optimizer opt;
            opt.init(&g_arena, static_cast<OptLevel>(cli.opt_level));
            program = opt.optimize_program(program);
            if (cli.verbose) {
                const auto& s = opt.stats();
                std::fprintf(stderr,
                    "bcomp: opt stats: folds=%u algebraic=%u strength=%u "
                    "dead_branches=%u dead_stmts=%u propagations=%u\n",
                    s.folds, s.algebraic, s.strength,
                    s.dead_branches, s.dead_stmts, s.propagations);
            }
        }
        if (!Diag::ok()) {
            std::fprintf(stderr, "bcomp: optimization step produced errors\n");
            return 1;
        }

        DriverOpts dopts;
        dopts.input_path     = cli.inputs[0];
        dopts.output_path    = cli.output;
        dopts.emit_c_only    = cli.emit_c;
        dopts.keep_c         = cli.keep_c;
        dopts.opt_level      = cli.opt_level;
        dopts.strip_debug    = cli.strip;
        dopts.verbose        = cli.verbose;
        dopts.word_bits      = cli.word_bits;
        dopts.extra_cc_flags = cli.extra_cc;

        int rc = driver.compile(dopts, program, &lex);

        if (cli.verbose) {
            std::fprintf(stderr,
                "bcomp: arena used: %zu / %zu bytes\n"
                "bcomp: source: %zu bytes, %u string literals\n",
                g_arena.used(), g_arena.total(), src_size, lex.string_count());
        }
        return rc;
    }

    // C backend multi-archivo
    char c_paths  [Opts::kMaxInputs][512];
    char obj_paths[Opts::kMaxInputs][512];

    for (int i = 0; i < cli.n_inputs; ++i) {
        Diag::set_file(cli.inputs[i]);
        std::size_t src_size = 0;
        const char* src = read_file(cli.inputs[i], &src_size, g_arena);
        Diag::set_source(src, src_size);

        Lexer lex;
        lex.init({src, src_size}, &g_arena);

        Parser parser;
        parser.init(&lex, &g_arena);
        StmtList* program = parser.parse_program();
        if (!Diag::ok()) {
            std::fprintf(stderr, "bcomp: %s: compilation failed with %d error(s)\n",
                         cli.inputs[i], Diag::error_count);
            return 1;
        }

        if (cli.opt_level > 0) {
            Optimizer opt;
            opt.init(&g_arena, static_cast<OptLevel>(cli.opt_level));
            program = opt.optimize_program(program);
        }
        if (!Diag::ok()) {
            std::fprintf(stderr, "bcomp: %s: optimization step produced errors\n", cli.inputs[i]);
            return 1;
        }

        const char* c_path = derive_path(cli.inputs[i], ".c");
        std::strncpy(c_paths[i], c_path, sizeof(c_paths[i]) - 1);
        c_paths[i][sizeof(c_paths[i]) - 1] = '\0';

        DriverOpts dopts;
        dopts.input_path  = cli.inputs[i];
        dopts.output_path = c_paths[i];
        dopts.emit_c_only = true;
        dopts.strip_debug = cli.strip;
        dopts.verbose     = cli.verbose;
        dopts.word_bits   = cli.word_bits;

        int rc = driver.compile(dopts, program, &lex);
        if (rc != 0) return rc;

        const char* obj_path = derive_path(cli.inputs[i], ".o");
        std::strncpy(obj_paths[i], obj_path, sizeof(obj_paths[i]) - 1);
        obj_paths[i][sizeof(obj_paths[i]) - 1] = '\0';

        // Usar find_cc para el paso de compilación .c → .o también
        char cc_path[512]="", cc_name[64]="";
        if (!find_cc(cc_path, sizeof(cc_path), cc_name, sizeof(cc_name))) {
            std::fprintf(stderr, "bcomp: no C compiler found\n"); return 1;
        }
        // Convertir backslashes en las rutas para evitar quoting en cmd.exe
        char c_fwd[512], obj_fwd[512];
        {
            sx_copy(c_fwd,   sizeof(c_fwd),   c_paths[i]);
            sx_copy(obj_fwd, sizeof(obj_fwd),  obj_paths[i]);
            for (char* p=c_fwd;   *p; ++p) if (*p=='\\')*p='/';
            for (char* p=obj_fwd; *p; ++p) if (*p=='\\')*p='/';
        }
        char cc_cmd[1024];
        std::snprintf(cc_cmd, sizeof(cc_cmd),
                      "\"%s\" -c %s -o %s -O2 -w",
                      cc_path, c_fwd, obj_fwd);
        if (cli.verbose) std::fprintf(stderr, "bcomp: cc: %s\n", cc_cmd);
        if (std::system(cc_cmd) != 0) {
            std::fprintf(stderr, "bcomp: failed to compile %s\n", c_paths[i]);
            return 1;
        }
    }

    // Enlazar todos los .o (C backend multi-archivo)
    const char* obj_ptrs[Opts::kMaxInputs];
    for (int i=0;i<cli.n_inputs;++i) obj_ptrs[i]=obj_paths[i];
    int lrc = link_native(cli, obj_ptrs, cli.n_inputs);

    if (!cli.keep_c) {
        for (int i = 0; i < cli.n_inputs; ++i) {
            std::remove(c_paths[i]);
            std::remove(obj_paths[i]);
        }
    }
    return lrc;
}