#pragma once

#include <atomic>

namespace mv
{
/**
    Última etapa de la cadena. NO ES DESACTIVABLE (blueprint §4.2, FR-21).

    Un bug de DSP no devuelve un 500: mete ruido a fondo de escala en tus
    audífonos. Esta clase existe para que eso no pueda ocurrir nunca, y por
    eso es el único componente del proyecto con criticidad ALTA y objetivo
    de cobertura del 95 %.

    Hace tres cosas, en este orden:
      1. Scrub de NaN/Inf. Si aparece cualquier muestra no finita, silencia
         el BLOQUE COMPLETO (no sólo la muestra) y levanta la bandera de
         fallo. Un NaN suelto suele significar que el estado interno del
         motor ya está corrupto: seguir sonando sería peor.
      2. Rampa de entrada de 50 ms tras prepare(), reset() o un fallo
         (FR-23): evita el "pop" al arrancar o al cambiar de dispositivo.
      3. Limitador de picos con techo fijo en -1 dBFS.

    Seguridad de tiempo real: sin asignaciones, sin locks, sin excepciones.
*/
class SafetyLimiter
{
public:
    /** Techo fijo. No se expone como parámetro a propósito. */
    static constexpr float kCeilingDb = -1.0f;

    /** Tiempo de recuperación del limitador, en milisegundos. */
    static constexpr float kReleaseMs = 50.0f;

    /** Duración de la rampa de entrada (FR-23). */
    static constexpr float kFadeInMs = 50.0f;

    void prepare (double sampleRate) noexcept;

    /** Vuelve al estado inicial y rearma la rampa de entrada.
        Llamar tras cualquier cambio de dispositivo. La bandera de fallo
        NO se borra: sólo clearFailure() la apaga, cuando el usuario la vio. */
    void reset() noexcept;

    /** Procesa in-place. Es la última llamada de processBlock. */
    void process (float* samples, int numSamples) noexcept;

    /** true si en algún bloque se detectó NaN/Inf desde el último
        clearFailure(). La UI lo muestra como bandera de fallo (FR-20). */
    bool hasFailed() const noexcept { return failed.load (std::memory_order_relaxed); }

    void clearFailure() noexcept { failed.store (false, std::memory_order_relaxed); }

    /** Número de bloques silenciados por no ser finitos. Diagnóstico. */
    int getFailureCount() const noexcept { return failureCount.load (std::memory_order_relaxed); }

private:
    float ceiling = 1.0f; // kCeilingDb en lineal
    float gain = 1.0f;    // ganancia de reducción actual
    float releaseCoeff = 0.0f;
    float fadeGain = 0.0f; // rampa de entrada, 0 → 1
    float fadeStep = 1.0f;
    // Atómicos: los escribe el hilo de audio y los lee el de la UI.
    std::atomic<bool> failed { false };
    std::atomic<int> failureCount { 0 };
};

} // namespace mv
