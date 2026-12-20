#pragma once

#include "Xorshift.h"

namespace mv
{
/**
    LA FUENTE, que nunca está quieta — la micro-variación del F0 (FR-16).

    Acústica: las cuerdas vocales no son un oscilador perfecto. La tensión de
    los músculos, la presión del aire y hasta el pulso mueven el F0 unas
    décimas de porcentaje, despacio y sin patrón. Un F0 clavado es una de las
    cosas que hacen sonar sintética a una voz.

    Aquí es ruido de baja frecuencia: un punto al azar en [−1, 1] cada
    1 / kBreakpointHz segundos y, entre punto y punto, media onda de coseno,
    que no tiene esquinas. La razón de tono de cada trama se multiplica por
    1 + profundidad · 2 % · ese valor: al 100 % el F0 se pasea a ±2 % (un
    tercio de semitono) y nunca más allá, porque el coseno sólo interpola
    entre dos puntos que ya están dentro. Empieza en 0, sin salto.
*/
class PitchJitter
{
public:
    /** ±2 % a profundidad 1 (FR-16). */
    static constexpr float kMaxDeviation = 0.02f;

    /** Un punto nuevo cada 125 ms: la mayor parte de la variación queda
        por debajo de 4 Hz, la del temblor lento de una voz. Punto de
        partida para ajustar al oído (dsp-notes, M6). */
    static constexpr double kBreakpointHz = 8.0;

    /** framesPerSecond: cuántas veces por segundo se llamará a next(). */
    void prepare (double framesPerSecond) noexcept;
    void reset() noexcept;

    /** El factor de esta trama, 1 ± depth · kMaxDeviation, y avanza una
        trama. depth va de 0 (devuelve 1 exacto) a 1. */
    float next (float depth) noexcept;

private:
    static constexpr uint32_t kSeed = 0x6c078965u;

    Xorshift32 random { kSeed };
    int framesPerSegment = 1;
    int frame = 0;
    float from = 0.0f;
    float to = 0.0f;
};

} // namespace mv
