// bcomp/symbol_table.hpp.

#pragma once

#include <cstring>
#include <string_view>
#include "config.hpp"
#include "arena.hpp"

// Hachís FNV-1a
constexpr uint32_t fnv1a(std::string_view s) noexcept {
    uint32_t hash = 2166136261u;
    for (char c : s) {
        hash ^= static_cast<uint8_t>(c);
        hash *= 16777619u;
    }
    return hash;
}

// ── Tipos de símbolos ────────────────────────────── ───────────────────────────────
enum class SymKind : uint8_t {
    Undef,      // aún no definido
    Local,      // variable automática (escalar local)
    LocalVec,   // vector automático
    Param,      // parámetro de función
    Global,     // extrn/escalar de nivel superior
    GlobalVec,  // vector de nivel superior
    Function,   // definición de función
    Label,      // ir a la etiqueta
};

struct Symbol {
    const char* name;
    SymKind     kind;
    int         offset;
    int         vec_size;
    int         n_params;
    bool        defined;
};

// ── Marco de alcance ─────────────────────────────── ────────────────────────────────
struct Scope {
    Symbol*  syms[kMaxSymbols / 4];
    uint32_t keys[kMaxSymbols / 4]; // Claves hash para direccionamiento abierto
    uint32_t count;
    Scope*   parent;
};

// ── Tabla de símbolos ─────────────────
class SymTable {
public:
    void init(Arena* a) noexcept { arena_ = a; }

    // Insertar un nuevo alcance (ingresando el cuerpo de una función)
    void push_scope() noexcept {
        auto* s = arena_->alloc<Scope>();
        s->parent = current_;
        current_ = s;
    }

    void pop_scope() noexcept {
        if (current_) current_ = current_->parent;
    }

    // Busque un nombre en los ámbitos actual+principal, luego globales
    [[nodiscard]] Symbol* lookup(std::string_view name) noexcept {
        uint32_t h = fnv1a(name);
        for (Scope* s = current_; s; s = s->parent) {
            if (auto* sym = scope_find(s, name, h)) return sym;
        }
        return scope_find(&globals_, name, h);
    }

    // Insertar en el alcance actual
    Symbol* insert(std::string_view name, SymKind kind) noexcept {
        return scope_insert(current_ ? current_ : &globals_, name, kind);
    }

    Symbol* insert_global(std::string_view name, SymKind kind) noexcept {
        return scope_insert(&globals_, name, kind);
    }

    [[nodiscard]] const char* intern(std::string_view s) noexcept {
        if (s.empty()) return "";
        uint32_t h = fnv1a(s);
        uint32_t mask = kMaxSymbols - 1;
        uint32_t idx = h & mask;
        
        while (interned_[idx] != nullptr) {
            if (intern_keys_[idx] == h && 
                std::strncmp(interned_[idx], s.data(), s.size()) == 0 &&
                interned_[idx][s.size()] == '\0') {
                return interned_[idx];
            }
            idx = (idx + 1) & mask;
        }
        
        if (intern_count_ >= kMaxSymbols / 2) return nullptr; // No debería pasar con mesa grande.
        
        char* buf = arena_->alloc_bytes(s.size() + 1);
        std::memcpy(buf, s.data(), s.size());
        buf[s.size()] = '\0';
        
        interned_[idx] = buf;
        intern_keys_[idx] = h;
        intern_count_++;
        return buf;
    }

    Scope& globals() noexcept { return globals_; }

private:
    [[nodiscard]] Symbol* scope_find(Scope* s, std::string_view name, uint32_t h) noexcept {
        uint32_t mask = (kMaxSymbols / 4) - 1;
        uint32_t idx = h & mask;
        while (s->syms[idx] != nullptr) {
            if (s->keys[idx] == h && 
                std::strncmp(s->syms[idx]->name, name.data(), name.size()) == 0 &&
                s->syms[idx]->name[name.size()] == '\0') {
                return s->syms[idx];
            }
            idx = (idx + 1) & mask;
        }
        return nullptr;
    }

    Symbol* scope_insert(Scope* s, std::string_view name, SymKind kind) noexcept {
        if (s->count >= (kMaxSymbols / 4) / 2) return nullptr; // Límite del factor de carga 0,5
        
        uint32_t h = fnv1a(name);
        uint32_t mask = (kMaxSymbols / 4) - 1;
        uint32_t idx = h & mask;
        
        while (s->syms[idx] != nullptr) {
            if (s->keys[idx] == h && 
                std::strncmp(s->syms[idx]->name, name.data(), name.size()) == 0 &&
                s->syms[idx]->name[name.size()] == '\0') {
                return s->syms[idx]; // Ya existe
            }
            idx = (idx + 1) & mask;
        }
        
        auto* sym = arena_->alloc<Symbol>();
        sym->name = intern(name);
        sym->kind = kind;
        
        s->syms[idx] = sym;
        s->keys[idx] = h;
        s->count++;
        return sym;
    }

    Arena*   arena_   = nullptr;
    Scope    globals_;
    Scope*   current_ = nullptr;
    
    // Abrir grupo de pasantes de direccionamiento
    const char* interned_[kMaxSymbols] = {};
    uint32_t    intern_keys_[kMaxSymbols] = {};
    uint32_t    intern_count_ = 0;
};
