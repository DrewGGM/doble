#include "RtSafety.h"

#include <cstdlib>
#include <new>

/**
    Sustitucion global de operator new/delete. UNA sola unidad de traduccion.

    El estandar prohibe que las funciones de reemplazo sean `inline`
    ([replacement.functions]), asi que no pueden vivir en el header.

    Los contadores usan almacenamiento estatico local a la funcion para evitar
    problemas de orden de inicializacion: operator new puede llamarse antes de
    que se inicialicen los objetos globales de otra unidad de traduccion.
*/
namespace mv::test::detail
{
std::atomic<bool>& trapEnabled() noexcept
{
    static std::atomic<bool> enabled { false };
    return enabled;
}

std::atomic<int>& allocationCount() noexcept
{
    static std::atomic<int> count { 0 };
    return count;
}

namespace
{
    void recordAllocation() noexcept
    {
        if (trapEnabled().load (std::memory_order_acquire))
            allocationCount().fetch_add (1, std::memory_order_relaxed);
    }
}
} // namespace mv::test::detail

void* operator new (std::size_t size)
{
    mv::test::detail::recordAllocation();

    if (void* p = std::malloc (size == 0 ? 1 : size))
        return p;

    throw std::bad_alloc();
}

void* operator new[] (std::size_t size)
{
    return ::operator new (size);
}

void* operator new (std::size_t size, const std::nothrow_t&) noexcept
{
    mv::test::detail::recordAllocation();
    return std::malloc (size == 0 ? 1 : size);
}

void* operator new[] (std::size_t size, const std::nothrow_t& tag) noexcept
{
    return ::operator new (size, tag);
}

void operator delete (void* p) noexcept                      { std::free (p); }
void operator delete[] (void* p) noexcept                    { std::free (p); }
void operator delete (void* p, std::size_t) noexcept         { std::free (p); }
void operator delete[] (void* p, std::size_t) noexcept       { std::free (p); }
void operator delete (void* p, const std::nothrow_t&) noexcept   { std::free (p); }
void operator delete[] (void* p, const std::nothrow_t&) noexcept { std::free (p); }
