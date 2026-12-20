#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "engine/EngineParameters.h"

#include <cmath>

namespace mv
{
/**
    EL CONTRATO del proyecto (blueprint §3.6).

    Este archivo es lo que ve el host VST y lo que se guarda en cada preset.

    REGLA DE VERSIONADO, no negociable:
        Nunca renombrar un parameterID. Sólo AÑADIR, siempre con valor por
        defecto. Un preset guardado hace seis meses tiene que seguir cargando
        cuando aparezcan parámetros nuevos.

    Renombrar un ID rompe silenciosamente todos los presets existentes y
    todas las automatizaciones del host — sin error, sin aviso: el parámetro
    simplemente vuelve a su valor por defecto y no sabes por qué.
*/
namespace ParamID
{
inline constexpr const char* pitchShift = "pitchShift";
inline constexpr const char* formantShift = "formantShift";
inline constexpr const char* breath = "breath";
inline constexpr const char* jitter = "jitter";
inline constexpr const char* dryWet = "dryWet";
inline constexpr const char* outputGain = "outputGain";
inline constexpr const char* panic = "panic";
} // namespace ParamID

/** Versión del esquema de parámetros. Súbela al añadir parámetros para
    poder migrar presets viejos si alguna vez hace falta. */
inline constexpr int kParameterLayoutVersion = 1;

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

/** Convierte semitonos a razón de frecuencia. 12 st = una octava = 2.0x.
    Es la misma fórmula para tono y para formantes — pero se aplican a
    cosas distintas, y ahí está todo el proyecto. */
inline float semitonesToRatio (float semitones) noexcept
{
    constexpr float kSemitonesPerOctave = 12.0f;
    return std::pow (2.0f, semitones / kSemitonesPerOctave);
}

} // namespace mv
