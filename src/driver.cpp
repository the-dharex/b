// bcomp/driver.cpp: controlador de compilación nativo.

#include "bcomp/driver.hpp"
#include "bcomp/codegen_c.hpp"
#include "bcomp/diagnostics.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cerrno>

#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  include <windows.h>
#  include <io.h>
#  define PATH_SEP '\\'
#  define PATH_LIST_SEP ';'
#else
#  include <unistd.h>
#  include <sys/wait.h>
#  include <sys/stat.h>
#  include <fcntl.h>
#  define PATH_SEP '/'
#  define PATH_LIST_SEP ':'
#endif

// ─────────────────────────────────────────────────────────────────────────────
// utilidades str: todas en la pila, sin montón
// ─────────────────────────────────────────────────────────────────────────────

int Driver::str_len(const char* s) noexcept {
    if (!s) return 0;
    int n = 0; while (s[n]) ++n; return n;
}

bool Driver::str_copy(char* dst, int dsz, const char* src) noexcept {
    if (!dst || dsz <= 0) return false;
    int i = 0;
    while (src && src[i] && i < dsz - 1) { dst[i] = src[i]; ++i; }
    dst[i] = '\0';
    return !src || src[i] == '\0';
}

bool Driver::str_cat(char* dst, int dsz, const char* src) noexcept {
    int used = str_len(dst);
    return str_copy(dst + used, dsz - used, src);
}

const char* Driver::str_base(const char* path) noexcept {
    if (!path) return "";
    const char* last = path;
    for (const char* s = path; *s; ++s)
        if (*s == '/' || *s == '\\') last = s + 1;
    return last;
}

const char* Driver::str_ext(const char* path) noexcept {
    const char* base = str_base(path);
    const char* dot  = nullptr;
    for (const char* p = base; *p; ++p) if (*p == '.') dot = p;
    return dot ? dot : "";
}

// ─────────────────────────────────────────────────────────────────────────────
// ArgvBuf
// ─────────────────────────────────────────────────────────────────────────────

bool ArgvBuf::push(const char* s) noexcept {
    if (!s || argc >= kMaxArgv) return false;
    int n = 0; while (s[n]) ++n;
    if (used + n + 1 > kMaxArgBuf) return false;
    char* dst = buf + used;
    for (int i = 0; i <= n; ++i) dst[i] = s[i];
    argv[argc++] = dst;
    used += n + 1;
    return true;
}

bool ArgvBuf::push2(const char* flag, const char* val) noexcept {
    return push(flag) && push(val);
}

// ─────────────────────────────────────────────────────────────────────────────
// which - encuentra binario en PATH, sin montón
// ─────────────────────────────────────────────────────────────────────────────

bool Driver::which(const char* name, char* out, int size) noexcept {
    if (!name || !name[0]) return false;

    // Camino absoluto o relativo dado
    if (name[0] == '/' || name[0] == '.' || (name[0] && name[1] == ':')) {
#ifdef _WIN32
        if (GetFileAttributesA(name) != INVALID_FILE_ATTRIBUTES)
            { str_copy(out, size, name); return true; }
#else
        if (access(name, X_OK) == 0)
            { str_copy(out, size, name); return true; }
#endif
        return false;
    }

    const char* path_env = getenv("PATH");
    if (!path_env) path_env = "/usr/local/bin:/usr/bin:/bin";

    const char* p = path_env;
    while (*p) {
        char dir[384]; int dlen = 0;
        while (*p && *p != PATH_LIST_SEP && dlen < (int)sizeof(dir)-1)
            dir[dlen++] = *p++;
        dir[dlen] = '\0';
        if (*p == PATH_LIST_SEP) ++p;
        if (!dlen) continue;

        char cand[512];
        str_copy(cand, sizeof(cand), dir);
        int cl = str_len(cand);
        if (cl < (int)sizeof(cand)-1) { cand[cl] = PATH_SEP; cand[cl+1] = '\0'; }
        str_cat(cand, sizeof(cand), name);

#ifdef _WIN32
        if (GetFileAttributesA(cand) != INVALID_FILE_ATTRIBUTES)
            { str_copy(out, size, cand); return true; }
        str_cat(cand, sizeof(cand), ".exe");
        if (GetFileAttributesA(cand) != INVALID_FILE_ATTRIBUTES)
            { str_copy(out, size, cand); return true; }
#else
        if (access(cand, X_OK) == 0)
            { str_copy(out, size, cand); return true; }
#endif
    }
    return false;
}

// ─────────────────────────────────────────────────────────────────────────────
// probe_compiler: verifica que el binario exista
// ─────────────────────────────────────────────────────────────────────────────

bool Driver::probe_compiler(const char* name) noexcept {
    char full[kMaxCcPath];
    if (!which(name, full, sizeof(full))) return false;

#ifdef _WIN32
    str_copy(cc_path_, sizeof(cc_path_), full);
    return true;
#else
    // Fork + exec --version, redirigir E/S a /dev/null
    pid_t pid = fork();
    if (pid < 0) return false;
    if (pid == 0) {
        int dn = open("/dev/null", O_WRONLY);
        if (dn >= 0) { dup2(dn, STDOUT_FILENO); dup2(dn, STDERR_FILENO); close(dn); }
        const char* args[] = { full, "--version", nullptr };
        execv(full, const_cast<char* const*>(args));
        _exit(127);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    bool ok = WIFEXITED(status) && WEXITSTATUS(status) == 0;
    if (ok) str_copy(cc_path_, sizeof(cc_path_), full);
    return ok;
#endif
}

// ─────────────────────────────────────────────────────────────────────────────
// find_compiler
// ─────────────────────────────────────────────────────────────────────────────

bool Driver::find_compiler() noexcept {
#if defined(BCOMP_OS_MACOS)
    static const char* const cands[] = {
        "clang","gcc","gcc-14","gcc-13","gcc-12","cc", nullptr };
#elif defined(BCOMP_OS_WINDOWS)
    static const char* const cands[] = {
        "cl.exe","gcc.exe","clang.exe","cc.exe", nullptr };
#else
    static const char* const cands[] = {
        "gcc","clang","gcc-14","gcc-13","gcc-12","gcc-11","cc", nullptr };
#endif

    for (int i = 0; cands[i]; ++i) {
        if (!probe_compiler(cands[i])) continue;
        // Nombre corto = nombre base sin .exe
        str_copy(cc_name_, sizeof(cc_name_), str_base(cc_path_));
        int nl = str_len(cc_name_);
        if (nl > 4 && cc_name_[nl-4] == '.' &&
            cc_name_[nl-3] == 'e' && cc_name_[nl-2] == 'x' && cc_name_[nl-1] == 'e')
            cc_name_[nl-4] = '\0';
        return true;
    }
    return false;
}

// ─────────────────────────────────────────────────────────────────────────────
// init
// ─────────────────────────────────────────────────────────────────────────────

bool Driver::init(bool verbose) noexcept {
    verbose_ = verbose;

#if defined(BCOMP_OS_WINDOWS)
    target_.os = "windows";
#elif defined(BCOMP_OS_MACOS)
    target_.os = "macos";
#elif defined(BCOMP_OS_LINUX)
    target_.os = "linux";
#else
    target_.os = "unknown";
#endif

#if defined(__x86_64__) || defined(_M_X64)
    target_.arch = "x86_64";
#elif defined(__aarch64__) || defined(_M_ARM64)
    target_.arch = "aarch64";
#elif defined(__i386__) || defined(_M_IX86)
    target_.arch = "i386";
#elif defined(__riscv)
    target_.arch = "riscv";
#else
    target_.arch = "unknown";
#endif

    target_.word_bits = kWordBits;

    if (!find_compiler()) {
        std::fprintf(stderr,
            "bcomp: no C compiler found on PATH\n"
            "  Tried: gcc, clang, cc (and versioned variants)\n");
        return false;
    }
    return true;
}

void Driver::print_toolchain_info() const noexcept {
    std::fprintf(stderr,
        "bcomp: toolchain: %s (%s)  target: %s-%s (%d-bit)\n",
        cc_name_, cc_path_, target_.arch, target_.os, target_.word_bits);
}

// ─────────────────────────────────────────────────────────────────────────────
// make_temp_c
// ─────────────────────────────────────────────────────────────────────────────

bool Driver::make_temp_c(const char* input_path, char* out_buf) noexcept {
    const char* base = str_base(input_path ? input_path : "prog");
    const char* ext  = str_ext(base);
    char stem[128];
    int  slen = ext > base ? (int)(ext - base) : str_len(base);
    if (slen > 120) slen = 120;
    for (int i = 0; i < slen; ++i) stem[i] = base[i];
    stem[slen] = '\0';

#ifdef _WIN32
    char tmp_dir[MAX_PATH];
    GetTempPathA(MAX_PATH, tmp_dir);
    std::snprintf(out_buf, kMaxTmpPath, "%sbcomp_%s_%lu.c",
                  tmp_dir, stem, (unsigned long)GetCurrentProcessId());
#else
    char tmpl[kMaxTmpPath];
    std::snprintf(tmpl, sizeof(tmpl), "/tmp/bcomp_%s_XXXXXX", stem);
    int fd = mkstemp(tmpl);
    if (fd >= 0) {
        close(fd);
        std::snprintf(out_buf, kMaxTmpPath, "%s.c", tmpl);
        std::rename(tmpl, out_buf);
    } else {
        std::snprintf(out_buf, kMaxTmpPath, "/tmp/bcomp_%s_%d.c",
                      stem, (int)getpid());
    }
#endif
    return true;
}

// ─────────────────────────────────────────────────────────────────────────────
// find_brt_c
// ─────────────────────────────────────────────────────────────────────────────

bool Driver::find_brt_c(const char* input_path, char* out, int size) noexcept {
    static const char* const prefixes[] = {
        nullptr,   // ranura 0 = derivada de input_path
        "runtime",
        "../runtime",
        "/usr/local/share/bcomp/runtime",
        "/usr/share/bcomp/runtime",
        "/opt/bcomp/runtime",
    };

    char dir0[384] = ".";
    if (input_path) {
        const char* b   = str_base(input_path);
        int         dl  = (int)(b - input_path);
        if (dl > 0 && dl < (int)sizeof(dir0)-1) {
            for (int i = 0; i < dl; ++i) dir0[i] = input_path[i];
            dir0[dl] = '\0';
        }
    }

    for (int i = 0; i < (int)(sizeof(prefixes)/sizeof(prefixes[0])); ++i) {
        const char* pfx = (i == 0) ? dir0 : prefixes[i];
        char path[512];
        str_copy(path, sizeof(path), pfx);
        str_cat (path, sizeof(path), "/brt.c");
        std::FILE* f = std::fopen(path, "r");
        if (f) { std::fclose(f); str_copy(out, size, path); return true; }
    }
    return false;
}

// ─────────────────────────────────────────────────────────────────────────────
// emit_c_file
// ─────────────────────────────────────────────────────────────────────────────

bool Driver::emit_c_file(const char* c_path, StmtList* prog,
                         Lexer* lex, const DriverOpts& opts) noexcept {
    std::FILE* f = std::fopen(c_path, "w");
    if (!f) {
        std::fprintf(stderr, "bcomp: cannot create '%s': %s\n",
                     c_path, std::strerror(errno));
        return false;
    }
    CodegenOpts cg;
    cg.strip_debug = opts.strip_debug;
    cg.verbose     = opts.verbose;
    cg.word_bits   = opts.word_bits;

    CodegenC codegen;
    codegen.set_output(f);
    bool ok = codegen.emit_program(prog, lex, cg);
    std::fclose(f);
    if (!ok) { std::fprintf(stderr, "bcomp: codegen failed\n"); std::remove(c_path); }
    return ok;
}

// ─────────────────────────────────────────────────────────────────────────────
// invoke_cc: construye argv en la pila
// ─────────────────────────────────────────────────────────────────────────────

int Driver::invoke_cc(const char* c_src, const char* out_exe,
                      const DriverOpts& opts) noexcept {
    ArgvBuf a;

    char brt_c  [512] = {};
    char brt_dir[512] = {};
    bool has_brt = find_brt_c(opts.input_path, brt_c, sizeof(brt_c));
    if (has_brt) {
        const char* b = str_base(brt_c);
        int dl = (int)(b - brt_c);
        if (dl > 0) { for (int i=0;i<dl&&i<(int)sizeof(brt_dir)-1;++i) brt_dir[i]=brt_c[i]; }
        else { brt_dir[0]='.'; brt_dir[1]='\0'; }
    }

#if defined(BCOMP_OS_WINDOWS)
    // ruta MSVC
    if (cc_name_[0]=='c' && cc_name_[1]=='l' && !cc_name_[2]) {
        a.push(cc_path_);
        a.push("/nologo");
        a.push(opts.opt_level <= 0 ? "/Od" : opts.opt_level == 1 ? "/O1" : "/O2");
        a.push("/GR-"); a.push("/EHs-"); a.push("/W3");
        if (has_brt) { a.push2("/I", brt_dir); a.push(brt_c); }
        a.push(c_src);
        // /Fe: necesita la ruta concatenada - constrúyala en buf
        {
            char fe[kMaxOutPath + 4];
            str_copy(fe, sizeof(fe), "/Fe:");
            str_cat (fe, sizeof(fe), out_exe);
            a.push(fe);
        }
        a.push("/link"); a.push("/SUBSYSTEM:CONSOLE");
        a.finish();
        goto do_exec;
    }
#endif

    // CCG/Clang/MinGW
    a.push(cc_path_);
    a.push(c_src);
    if (has_brt) { a.push(brt_c); a.push2("-I", brt_dir); }
    a.push2("-o", out_exe);

    switch (opts.opt_level) {
        case 0: a.push("-O0"); break;
        case 1: a.push("-O1"); break;
        case 2: a.push("-O2"); break;
        default:a.push("-O3"); break;
    }
    a.push("-std=c99");
    a.push("-fno-exceptions");
    a.push("-ffunction-sections");
    a.push("-fdata-sections");
#if defined(BCOMP_OS_LINUX) || defined(BCOMP_OS_UNKNOWN)
    a.push("-Wl,--gc-sections");
    if (opts.strip_debug) a.push("-s");
#elif defined(BCOMP_OS_MACOS)
    a.push("-Wl,-dead_strip");
#endif
    a.push("-lm");
    a.push("-w");

    // Banderas adicionales: divididas en espacios en fichas individuales
    if (opts.extra_cc_flags && opts.extra_cc_flags[0]) {
        const char* p = opts.extra_cc_flags;
        while (*p) {
            while (*p == ' ') ++p;
            if (!*p) break;
            char tok[128]; int ti = 0;
            while (*p && *p != ' ' && ti < 126) tok[ti++] = *p++;
            tok[ti] = '\0';
            a.push(tok);
        }
    }

#if defined(BCOMP_OS_WINDOWS)
    do_exec:
#endif
    a.finish();

    if (verbose_) {
        std::fprintf(stderr, "bcomp: exec:");
        for (int i = 0; i < a.argc; ++i)
            std::fprintf(stderr, " %s", a.argv[i]);
        std::fputc('\n', stderr);
    }

#ifdef _WIN32
    // Windows: CreateProcess (sin shell)
    char cmdline[4096]; cmdline[0] = '\0';
    for (int i = 0; i < a.argc; ++i) {
        if (i) str_cat(cmdline, sizeof(cmdline), " ");
        str_cat(cmdline, sizeof(cmdline), "\"");
        str_cat(cmdline, sizeof(cmdline), a.argv[i]);
        str_cat(cmdline, sizeof(cmdline), "\"");
    }
    STARTUPINFOA si = {}; PROCESS_INFORMATION pi = {};
    si.cb = sizeof(si);
    if (!CreateProcessA(nullptr, cmdline, nullptr, nullptr,
                        FALSE, 0, nullptr, nullptr, &si, &pi)) {
        std::fprintf(stderr, "bcomp: CreateProcess failed (err=%lu)\n", GetLastError());
        return 1;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD ec = 1; GetExitCodeProcess(pi.hProcess, &ec);
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    return (int)ec;

#else
    // POSIX: bifurcación + ejecutivo.
    pid_t pid = fork();
    if (pid < 0) {
        std::fprintf(stderr, "bcomp: fork: %s\n", std::strerror(errno));
        return 1;
    }
    if (pid == 0) {
        execv(cc_path_, const_cast<char* const*>(a.argv));
        std::fprintf(stderr, "bcomp: exec '%s': %s\n", cc_path_, std::strerror(errno));
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    if (!WIFEXITED(status)) {
        std::fprintf(stderr, "bcomp: compiler killed (signal %d)\n", WTERMSIG(status));
        return 1;
    }
    int rc = WEXITSTATUS(status);
    if (rc != 0) std::fprintf(stderr, "bcomp: C compiler exited %d\n", rc);
    return rc;
#endif
}

// ─────────────────────────────────────────────────────────────────────────────
// compile - orquestador
// ─────────────────────────────────────────────────────────────────────────────

int Driver::compile(const DriverOpts& opts, StmtList* program, Lexer* lex) noexcept {

    // Derivar ruta de salida
    char out_path[kMaxOutPath];
    if (opts.output_path) {
        str_copy(out_path, sizeof(out_path), opts.output_path);
    } else {
        const char* base = str_base(opts.input_path ? opts.input_path : "prog");
        const char* ext  = str_ext(base);
        int slen = (ext > base) ? (int)(ext - base) : str_len(base);
        if (slen >= kMaxOutPath - 5) slen = kMaxOutPath - 5;
        for (int i = 0; i < slen; ++i) out_path[i] = base[i];
        out_path[slen] = '\0';
#ifdef _WIN32
        str_cat(out_path, sizeof(out_path), ".exe");
#endif
    }

    if (opts.emit_c_only) {
        if (verbose_) std::fprintf(stderr, "bcomp: writing C to '%s'\n", out_path);
        return emit_c_file(out_path, program, lex, opts) ? 0 : 1;
    }

    char c_path[kMaxTmpPath];
    make_temp_c(opts.input_path, c_path);

    if (verbose_) std::fprintf(stderr, "bcomp: temp C: %s\n", c_path);

    if (!emit_c_file(c_path, program, lex, opts)) return 1;

    int rc = invoke_cc(c_path, out_path, opts);

    if (!opts.keep_c)
        std::remove(c_path);
    else if (verbose_)
        std::fprintf(stderr, "bcomp: kept C at '%s'\n", c_path);

    if (rc == 0 && verbose_)
        std::fprintf(stderr, "bcomp: output: %s\n", out_path);

    return rc;
}
