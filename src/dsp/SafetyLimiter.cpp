#include "SafetyLimiter.h"

namespace mv
{
// ─────────────────────────────────────────────────────────────────────
// M2 · T2.4 — Implementar con TDD.
//
// Los tests ya están escritos y en ROJO en tests/SafetyLimiterTests.cpp.
// El blueprint §5 exige TDD obligatorio aquí: no escribas nada en este
// archivo sin haber visto primero fallar el test correspondiente.
//
// Orden sugerido, un test a la vez:
//   1. "silencia un bloque con NaN"        → el scrub
//   2. "silencia un bloque con Inf"        → mismo camino
//   3. "nunca supera -1 dBFS"              → el limitador
//   4. "deja pasar intacta una señal baja" → que no toque lo que no debe
//   5. "aplica rampa de entrada"           → el fade de 50 ms
//
// Nota de tiempo real: todo lo que escribas aquí corre en el hilo de
// audio. Sin new, sin locks, sin std::string, sin excepciones.
// ─────────────────────────────────────────────────────────────────────

void SafetyLimiter::prepare (double newSampleRate) noexcept
{
    sampleRate = newSampleRate;
    reset();
}

void SafetyLimiter::reset() noexcept
{
    gain = 1.0f;
    fadeGain = 0.0f;
    failed = false;
    // TODO(M2): calcular releaseCoeff a partir de kReleaseMs y sampleRate,
    //           y fadeStep a partir de kFadeInMs.
}

void SafetyLimiter::process (float* samples, int numSamples) noexcept
{
    // TODO(M2): implementar. Ahora mismo es un passthrough, así que los
    //           tests de seguridad fallan — que es exactamente el estado
    //           rojo del que debe partir M2.
    (void) samples;
    (void) numSamples;
}

} // namespace mv
