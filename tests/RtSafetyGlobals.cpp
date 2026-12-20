#include "RtSafety.h"

#include <cstdlib>
#include <new>

/**
    Sustitucion global de operator new/delete. UNA sola unidad de traduccion.

    El estandar prohibe que las funciones de reemplazo sean `inline`
    ([replacement.functions]), asi que no pueden vivir en el header.

    Los contadores son thread_local con inicializacion constante: no dependen
    del orden de inicializacion entre unidades de traduccion (operator new
    puede llamarse antes de main) y cada hilo ve solo los suyos.
*/
namespace mv::test::detail
{
bool& trapEnabled() noexcept
{
    thread_local bool enabled = false;
    return enabled;
}

int& allocationCount() noexcept
{
    thread_local int count = 0;
    return count;
}

namespace
{
void recordAllocation() noexcept
{
    if (trapEnabled())
        ++allocationCount();
}
} // namespace
} // namespace mv::test::detail

void* operator new (std::size_t size)
{
    mv::test::detail::recordAllocation();

    if (void* p = std::malloc (size == 0 ? 1 : size))
        return p;

    throw std::bad_alloc();
}

void* operator new[] (std::size_t size) { return ::operator new (size); }

void* operator new (std::size_t size, const std::nothrow_t&) noexcept
{
    mv::test::detail::recordAllocation();
    return std::malloc (size == 0 ? 1 : size);
}

void* operator new[] (std::size_t size, const std::nothrow_t& tag) noexcept
{
    return ::operator new (size, tag);
}

void operator delete (void* p) noexcept { std::free (p); }
void operator delete[] (void* p) noexcept { std::free (p); }
void operator delete (void* p, std::size_t) noexcept { std::free (p); }
void operator delete[] (void* p, std::size_t) noexcept { std::free (p); }
void operator delete (void* p, const std::nothrow_t&) noexcept { std::free (p); }
void operator delete[] (void* p, const std::nothrow_t&) noexcept { std::free (p); }
