#pragma once
// bcomp/config.hpp: detección de plataformas y tipos fundamentales

#include <cstddef>
#include <cstdint>

// ── Detección de tamaño de palabra ─────────────────────────── ───────────────────────────
#if defined(_WIN64) || defined(__x86_64__) || defined(__aarch64__) || \
    defined(__powerpc64__) || defined(__LP64__) || defined(__LLP64__)
  static constexpr int kWordBits = 64;
#else
  static constexpr int kWordBits = 32;
#endif

/// El tipo de palabra de máquina B fundamental: todo en B es esto.
using bword_t  = intptr_t;
using ubword_t = uintptr_t;

static constexpr std::size_t kWordSize     = sizeof(bword_t);
static constexpr std::size_t kCharsPerWord = kWordSize;

// ── Límites internos del compilador ──────────────────────── ─────────────────────────
static constexpr std::size_t kArenaSize     = 8u * 1024u * 1024u; // 8 megas
static constexpr std::size_t kStrPoolSize   = 512u * 1024u;
static constexpr std::size_t kMaxSymbols    = 4096u;
static constexpr std::size_t kMaxLabels     = 512u;
static constexpr std::size_t kMaxGlobals    = 1024u;
static constexpr std::size_t kMaxParams     = 32u;
static constexpr std::size_t kMaxStringLits = 1024u;
static constexpr std::size_t kMaxInitVals   = 256u;

// ── Versión ───────────────────────────────── ──────────────────────────────────
static constexpr int kMajor = 3;
static constexpr int kMinor = 0;

// ── Etiquetas de sistema operativo/plataforma ──────────────────────────── ────────────────────────────
#if defined(_WIN32) || defined(_WIN64)
  #define BCOMP_OS_WINDOWS 1
#elif defined(__APPLE__)
  #define BCOMP_OS_MACOS   1
#elif defined(__linux__)
  #define BCOMP_OS_LINUX   1
#else
  #define BCOMP_OS_UNKNOWN 1
#endif
