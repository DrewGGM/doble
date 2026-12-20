#pragma once

#include <cstdint>

namespace mv
{
/**
    Generador pseudoaleatorio xorshift de 32 bits (Marsaglia, 2003).

    Para el aliento y la micro-variación basta con ruido que no se repita
    al oído; lo que importa aquí es otra cosa: no asigna, no toca estado
    global ni llama al sistema, y desde la misma semilla da siempre la misma
    secuencia. Eso último es lo que deja que el Modo Cuerpo con ruido siga
    siendo testeable: mismo audio y mismos parámetros, misma salida.
*/
class Xorshift32
{
public:
    explicit Xorshift32 (uint32_t seed) noexcept { reseed (seed); }

    /** El estado 0 es un punto fijo (daría ceros para siempre). */
    void reseed (uint32_t seed) noexcept { state = seed != 0 ? seed : kFallbackSeed; }

    uint32_t next() noexcept
    {
        state ^= state << kShiftA;
        state ^= state >> kShiftB;
        state ^= state << kShiftC;
        return state;
    }

    /** Uniforme en [0, 1): los 24 bits altos, los que caben en un float. */
    float nextUnit() noexcept { return static_cast<float> (next() >> kDroppedBits) * kUnitScale; }

    /** Uniforme en [-1, 1). */
    float nextBipolar() noexcept { return 2.0f * nextUnit() - 1.0f; }

private:
    static constexpr uint32_t kShiftA = 13;
    static constexpr uint32_t kShiftB = 17;
    static constexpr uint32_t kShiftC = 5;
    static constexpr uint32_t kDroppedBits = 8;
    static constexpr float kUnitScale = 1.0f / static_cast<float> (1u << (32u - kDroppedBits));
    static constexpr uint32_t kFallbackSeed = 0x9e3779b9u;

    uint32_t state = kFallbackSeed;
};

} // namespace mv
