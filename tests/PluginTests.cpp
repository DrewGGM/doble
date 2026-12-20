#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "plugin/VoiceModProcessor.h"
#include "RtSafety.h"

#include <juce_events/juce_events.h>

#include <cmath>
#include <memory>

using namespace mv;

namespace
{
constexpr double kSampleRate = 48000.0;
constexpr int kBlockSize = 512;

/** APVTS arranca un temporizador: sin MessageManager no se puede ni
    construir el procesador. */
struct ProcessorFixture
{
    juce::ScopedJuceInitialiser_GUI juce;
    std::unique_ptr<VoiceModProcessor> processor = std::make_unique<VoiceModProcessor>();

    void set (const char* id, float plainValue)
    {
        auto* parameter = processor->apvts.getParameter (id);
        REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (plainValue));
    }

    float get (const char* id) const { return processor->apvts.getRawParameterValue (id)->load(); }
};

void fillSine (juce::AudioBuffer<float>& buffer, float amplitude, int& phase)
{
    for (int i = 0; i < buffer.getNumSamples(); ++i, ++phase)
    {
        const auto value =
            amplitude
            * std::sin (juce::MathConstants<float>::twoPi * 220.0f * static_cast<float> (phase)
                        / static_cast<float> (kSampleRate));
        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
            buffer.setSample (ch, i, value);
    }
}

float peak (const juce::AudioBuffer<float>& buffer)
{
    return buffer.getMagnitude (0, buffer.getNumSamples());
}
} // namespace

// ═════════════════════════════════════════════════════════════════════
// TEST 5 del blueprint al nivel en que de verdad lo llama el host:
// processBlock entero, con lectura de atómicos, snapshot y motor.
// ═════════════════════════════════════════════════════════════════════
TEST_CASE ("processBlock no asigna memoria", "[plugin][rt-safety]")
{
    ProcessorFixture f;
    f.set (ParamID::outputGain, -6.0f);
    f.set (ParamID::pitchShift, -5.0f);
    f.processor->prepareToPlay (kSampleRate, kBlockSize);

    juce::AudioBuffer<float> buffer (1, kBlockSize);
    juce::MidiBuffer midi;
    int phase = 0;

    for (int block = 0; block < 50; ++block)
    {
        fillSine (buffer, 0.3f, phase);
        mv::test::ScopedAllocationTrap trap;
        f.processor->processBlock (buffer, midi);
        REQUIRE (trap.count() == 0);
    }
}

TEST_CASE ("El volumen de salida atenua la senal tras su rampa", "[plugin][m1]")
{
    ProcessorFixture f;
    f.set (ParamID::outputGain, -6.0f);
    f.processor->prepareToPlay (kSampleRate, kBlockSize);

    juce::AudioBuffer<float> buffer (1, kBlockSize);
    juce::MidiBuffer midi;
    int phase = 0;

    // Medio segundo: pasan la rampa de entrada y la del parámetro.
    for (int block = 0; block < 47; ++block)
    {
        fillSine (buffer, 0.5f, phase);
        f.processor->processBlock (buffer, midi);
    }

    fillSine (buffer, 0.5f, phase);
    f.processor->processBlock (buffer, midi);
    REQUIRE_THAT (peak (buffer), Catch::Matchers::WithinAbs (
                                     0.5f * juce::Decibels::decibelsToGain (-6.0f), 0.01f));
}

// ═════════════════════════════════════════════════════════════════════
// TEST de contrato (§3.6): los parameterID y sus valores por defecto son
// lo que guardan los presets y la automatización del host. Si alguien
// renombra uno, esto se pone rojo antes de que se rompa un preset.
// ═════════════════════════════════════════════════════════════════════
TEST_CASE ("Los parametros del contrato existen con su valor por defecto", "[plugin][contract]")
{
    ProcessorFixture f;

    CHECK (f.get (ParamID::pitchShift) == 0.0f);
    CHECK (f.get (ParamID::formantShift) == 0.0f);
    CHECK (f.get (ParamID::breath) == 0.0f);
    CHECK (f.get (ParamID::jitter) == 0.0f);
    CHECK (f.get (ParamID::dryWet) == 100.0f);
    CHECK (f.get (ParamID::outputGain) == 0.0f);
    CHECK (f.get (ParamID::panic) == 0.0f);
}

TEST_CASE ("El estado guardado se recupera en otra instancia", "[plugin][contract]")
{
    ProcessorFixture source;
    source.set (ParamID::pitchShift, -5.0f);
    source.set (ParamID::outputGain, -12.0f);
    source.set (ParamID::dryWet, 40.0f);

    juce::MemoryBlock state;
    source.processor->getStateInformation (state);

    ProcessorFixture target;
    target.processor->setStateInformation (state.getData(), static_cast<int> (state.getSize()));

    CHECK_THAT (target.get (ParamID::pitchShift), Catch::Matchers::WithinAbs (-5.0f, 1.0e-4f));
    CHECK_THAT (target.get (ParamID::outputGain), Catch::Matchers::WithinAbs (-12.0f, 1.0e-4f));
    CHECK_THAT (target.get (ParamID::dryWet), Catch::Matchers::WithinAbs (40.0f, 1.0e-4f));
}

// ═════════════════════════════════════════════════════════════════════
// Smoke: lo que un host hace en los primeros segundos.
// ═════════════════════════════════════════════════════════════════════
TEST_CASE ("El plugin sobrevive a tasas y bloques extremos en estereo", "[plugin][smoke]")
{
    ProcessorFixture f;

    juce::AudioProcessor::BusesLayout stereo;
    stereo.inputBuses.add (juce::AudioChannelSet::stereo());
    stereo.outputBuses.add (juce::AudioChannelSet::stereo());
    REQUIRE (f.processor->setBusesLayout (stereo));

    for (const double rate : { 44100.0, 48000.0 })
    {
        for (const int blockSize : { 16, 127, 4096 })
        {
            f.processor->prepareToPlay (rate, blockSize);
            juce::AudioBuffer<float> buffer (2, blockSize);
            juce::MidiBuffer midi;
            int phase = 0;

            for (int block = 0; block < 8; ++block)
            {
                fillSine (buffer, 0.9f, phase);
                f.processor->processBlock (buffer, midi);
            }

            for (int i = 0; i < blockSize; ++i)
            {
                REQUIRE (std::isfinite (buffer.getSample (0, i)));
                REQUIRE (buffer.getSample (0, i) == buffer.getSample (1, i));
            }
        }
    }
}

TEST_CASE ("El editor se crea y se destruye sin fugas", "[plugin][smoke]")
{
    ProcessorFixture f;
    std::unique_ptr<juce::AudioProcessorEditor> editor (f.processor->createEditor());
    REQUIRE (editor != nullptr);
    REQUIRE (editor->getWidth() > 0);
}
