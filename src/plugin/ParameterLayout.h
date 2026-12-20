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

// Añadidos en la versión 2 del layout: el Modo Identidad.
inline constexpr const char* mode = "mode";
inline constexpr const char* identityPitch = "identityPitch";
inline constexpr const char* chunkMs = "chunkMs";

// Añadidos en la versión 3: el laboratorio del Modo Cuerpo.
inline constexpr const char* cepstralOrder = "cepstralOrder";
inline constexpr const char* phaseLocking = "phaseLocking";
inline constexpr const char* fftSize = "fftSize";
} // namespace ParamID

/** Pista de versión de juce::ParameterID: la del layout en que nació cada
    parámetro. Los de hoy nacieron en la 1 y se quedan en la 1 para siempre;
    los que se añadan llevarán la versión siguiente, sin tocar los viejos. */
inline constexpr int kFirstLayoutVersion = 1;
inline constexpr int kIdentityLayoutVersion = 2;
inline constexpr int kBodyLabLayoutVersion = 3;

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
