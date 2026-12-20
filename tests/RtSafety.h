#pragma once

/**
    Test 5 del blueprint — la trampa de asignaciones.

    Cuenta las llamadas a operator new mientras el guard esta vivo, de modo que
    cualquier asignacion oculta dentro de una llamada que deberia ser segura en
    el hilo de audio se convierte en un test rojo, en vez de en un click que no
    sabes de donde viene.

    Atrapa lo obvio (new) y lo que no lo es tanto: std::vector::push_back y
    resize, std::string, std::function con captura grande, cualquier contenedor
    que crezca.

    Lo que NO atrapa: malloc/calloc directos (juce::HeapBlock los usa), locks,
    E/S y llamadas al sistema. Nuestro codigo de tiempo real no llama a malloc;
    lo demas sigue siendo responsabilidad de la revision contra el checklist
    del blueprint §4.1.

    Solo cuenta las asignaciones del hilo que creo el guard, que hace de
    hilo de audio. Los hilos propios de JUCE (temporizadores, mensajes) pueden
    asignar a la vez sin que eso diga nada de processBlock.

    IMPORTANTE — por que la sustitucion global vive en RtSafetyGlobals.cpp:
    el estandar prohibe declarar `inline` las funciones de reemplazo de
    operator new/delete ([replacement.functions]). Definirlas en este header
    ademas violaria la ODR al incluirlo desde varias unidades de traduccion.
    Por eso aqui solo esta el contador, y la sustitucion real esta en un unico
    .cpp.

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
/** Definidos en RtSafetyGlobals.cpp, uno por hilo. */
bool& trapEnabled() noexcept;
int& allocationCount() noexcept;
} // namespace detail

/** Activa el conteo mientras viva. No reentrante: no anides. */
class ScopedAllocationTrap
{
public:
    ScopedAllocationTrap() noexcept
    {
        detail::allocationCount() = 0;
        detail::trapEnabled() = true;
    }

    ~ScopedAllocationTrap() noexcept { detail::trapEnabled() = false; }

    int count() const noexcept { return detail::allocationCount(); }

    ScopedAllocationTrap (const ScopedAllocationTrap&) = delete;
    ScopedAllocationTrap& operator= (const ScopedAllocationTrap&) = delete;
};

} // namespace mv::test
