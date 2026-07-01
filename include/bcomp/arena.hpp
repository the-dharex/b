#pragma once
// bcomp/arena.hpp

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include "config.hpp"

class Arena {
public:
    explicit Arena() noexcept : cursor_(buffer_) {}

    // Asigne objetos `count` de tipo T, inicializados con cero/valor, alineados.
    template<typename T>
    [[nodiscard]] T* alloc(std::size_t count = 1) noexcept {
        constexpr std::size_t align = alignof(T);
        auto ptr     = reinterpret_cast<std::uintptr_t>(cursor_);
        auto aligned = (ptr + align - 1u) & ~(align - 1u);
        auto end     = aligned + sizeof(T) * count;
        if (end > reinterpret_cast<std::uintptr_t>(buffer_ + kArenaSize))
            [[unlikely]] return nullptr; // OOM: nunca debería suceder con 4 MB
        cursor_ = reinterpret_cast<std::byte*>(end);
        T* result = reinterpret_cast<T*>(aligned);

        std::memset(static_cast<void*>(result), 0, sizeof(T) * count);
        return result;
    }

    // Asignar bytes sin formato (para grupo de cadenas, etc.)
    [[nodiscard]] char* alloc_bytes(std::size_t n) noexcept {
        return alloc<char>(n);
    }

    void reset() noexcept { cursor_ = buffer_; }

    [[nodiscard]] std::size_t used()  const noexcept {
        return static_cast<std::size_t>(cursor_ - buffer_);
    }
    [[nodiscard]] std::size_t total() const noexcept { return kArenaSize; }

private:
    alignas(std::max_align_t) std::byte buffer_[kArenaSize];
    std::byte* cursor_;
};

// Área global: asignación única para toda la unidad de compilación.
extern Arena g_arena;
