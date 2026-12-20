#include "RtSafety.h"

#include <cstdlib>
#include <new>

#if defined(_MSC_VER)
#include <malloc.h>
#endif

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

// Variantes alineadas (C++17): las usa new para tipos con alignas > 16.
namespace
{
void* alignedAllocate (std::size_t size, std::align_val_t alignment) noexcept
{
    mv::test::detail::recordAllocation();
    const auto align = static_cast<std::size_t> (alignment);
#if defined(_MSC_VER)
    return _aligned_malloc (size == 0 ? 1 : size, align);
#else
    return std::aligned_alloc (align, ((size + align - 1) / align) * align);
#endif
}

void alignedFree (void* p) noexcept
{
#if defined(_MSC_VER)
    _aligned_free (p);
#else
    std::free (p);
#endif
}
} // namespace

void* operator new (std::size_t size, std::align_val_t alignment)
{
    if (void* p = alignedAllocate (size, alignment))
        return p;

    throw std::bad_alloc();
}

void* operator new[] (std::size_t size, std::align_val_t alignment)
{
    return ::operator new (size, alignment);
}

void* operator new (std::size_t size, std::align_val_t alignment, const std::nothrow_t&) noexcept
{
    return alignedAllocate (size, alignment);
}

void* operator new[] (std::size_t size, std::align_val_t alignment, const std::nothrow_t&) noexcept
{
    return alignedAllocate (size, alignment);
}

void operator delete (void* p, std::align_val_t) noexcept { alignedFree (p); }
void operator delete[] (void* p, std::align_val_t) noexcept { alignedFree (p); }
void operator delete (void* p, std::size_t, std::align_val_t) noexcept { alignedFree (p); }
void operator delete[] (void* p, std::size_t, std::align_val_t) noexcept { alignedFree (p); }
void operator delete (void* p, std::align_val_t, const std::nothrow_t&) noexcept
{
    alignedFree (p);
}
void operator delete[] (void* p, std::align_val_t, const std::nothrow_t&) noexcept
{
    alignedFree (p);
}

void operator delete (void* p) noexcept { std::free (p); }
void operator delete[] (void* p) noexcept { std::free (p); }
void operator delete (void* p, std::size_t) noexcept { std::free (p); }
void operator delete[] (void* p, std::size_t) noexcept { std::free (p); }
void operator delete (void* p, const std::nothrow_t&) noexcept { std::free (p); }
void operator delete[] (void* p, const std::nothrow_t&) noexcept { std::free (p); }
