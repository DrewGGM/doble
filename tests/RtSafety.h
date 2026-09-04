#pragma once

#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <new>

/**
    Test 5 del blueprint — la trampa de asignaciones.

    Reemplaza operator new/delete globales por versiones que cuentan. Un
    scope guard activa el conteo alrededor de la llamada que se quiere
    auditar, de modo que cualquier asignación oculta dentro del hilo de
    audio se convierte en un test rojo en vez de en un click que no sabes
    de dónde viene.

    Atrapa lo obvio (new, malloc vía new) y lo que no lo es tanto:
    std::vector::push_back y resize, std::string, std::function con captura
    grande, cualquier contenedor que crezca.

    Lo que NO atrapa: locks, E/S, llamadas al sistema. Esos siguen siendo
    responsabilidad de la revisión de código contra el checklist de §4.1.

    Uso:
        {
            mv::test::ScopedAllocationTrap trap;
            engine.process (buffer, 512, params);
            REQUIRE (trap.count() == 0);
        }
*/
namespace mv::test
{
namespace detail
{
    inline std::atomic<bool>& trapEnabled()
    {
        static std::atomic<bool> enabled { false };
        return enabled;
    }

    inline std::atomic<int>& allocationCount()
    {
        static std::atomic<int> count { 0 };
        return count;
    }
}

/** Activa el conteo mientras viva. No reentrante: no anides. */
class ScopedAllocationTrap
{
public:
    ScopedAllocationTrap()
    {
        detail::allocationCount().store (0, std::memory_order_relaxed);
        detail::trapEnabled().store (true, std::memory_order_release);
    }

    ~ScopedAllocationTrap()
    {
        detail::trapEnabled().store (false, std::memory_order_release);
    }

    int count() const noexcept
    {
        return detail::allocationCount().load (std::memory_order_relaxed);
    }

    ScopedAllocationTrap (const ScopedAllocationTrap&) = delete;
    ScopedAllocationTrap& operator= (const ScopedAllocationTrap&) = delete;
};

} // namespace mv::test

// ─────────────────────────────────────────────────────────────────────
// Sustitución global. Debe compilarse en UN solo binario de test.
// ─────────────────────────────────────────────────────────────────────
inline void* operator new (std::size_t size)
{
    if (mv::test::detail::trapEnabled().load (std::memory_order_acquire))
        mv::test::detail::allocationCount().fetch_add (1, std::memory_order_relaxed);

    if (void* p = std::malloc (size == 0 ? 1 : size))
        return p;

    throw std::bad_alloc();
}

inline void operator delete (void* p) noexcept { std::free (p); }
inline void operator delete (void* p, std::size_t) noexcept { std::free (p); }
inline void* operator new[] (std::size_t size) { return operator new (size); }
inline void operator delete[] (void* p) noexcept { std::free (p); }
inline void operator delete[] (void* p, std::size_t) noexcept { std::free (p); }
