#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "plugin/VoiceModProcessor.h"
#include "RtSafety.h"

#include <juce_events/juce_events.h>

#include <cmath>
#include <cstdlib>
#include <memory>
#include <vector>

using namespace mv;

namespace
{
constexpr double kSampleRate = 48000.0;
constexpr int kBlockSize = 512;

/** APVTS arranca un temporizador: sin MessageManager no se puede ni
    construir el procesador. */
struct ProcessorFixture
{
    // Que el Modo Identidad no lance el doble-infer real de la máquina: los
    // tests no dependen de Python ni de la GPU.
    static bool hideInferProcess()
    {
        return _putenv_s ("DOBLE_INFER_DIR", "C:/doble-infer-no-existe") == 0;
    }

    bool hidden = hideInferProcess();
    juce::ScopedJuceInitialiser_GUI juceInit;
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

    // Literales a propósito: si alguien cambia una constante de ParamID, este
    // test tiene que fallar, no seguirla.
    struct Expected
    {
        const char* id;
        float minimum, maximum, defaultValue;
    };
    const Expected contract[] {
        { "pitchShift", -12.0f, 12.0f, 0.0f },
        { "formantShift", -12.0f, 12.0f, 0.0f },
        { "breath", 0.0f, 100.0f, 0.0f },
        { "jitter", 0.0f, 100.0f, 0.0f },
        { "dryWet", 0.0f, 100.0f, 100.0f },
        { "outputGain", -24.0f, 12.0f, 0.0f },
        { "panic", 0.0f, 1.0f, 0.0f },
        // Layout v2: el Modo Identidad. mode y chunkMs son índices de opción.
        { "mode", 0.0f, 1.0f, 1.0f },
        { "identityPitch", -24.0f, 24.0f, 0.0f },
        { "chunkMs", 0.0f, 5.0f, 2.0f },
    };

    for (const auto& e : contract)
    {
        INFO ("parametro " << e.id);
        auto* parameter =
            dynamic_cast<juce::RangedAudioParameter*> (f.processor->apvts.getParameter (e.id));
        REQUIRE (parameter != nullptr);
        CHECK (parameter->getNormalisableRange().start == e.minimum);
        CHECK (parameter->getNormalisableRange().end == e.maximum);
        CHECK (f.get (e.id) == e.defaultValue);
    }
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
TEST_CASE ("El plugin sobrevive a tasas de 44.1 a 192 kHz y bloques de 1 a 4096 en estereo",
           "[plugin][smoke]")
{
    ProcessorFixture f;

    juce::AudioProcessor::BusesLayout stereo;
    stereo.inputBuses.add (juce::AudioChannelSet::stereo());
    stereo.outputBuses.add (juce::AudioChannelSet::stereo());
    REQUIRE (f.processor->setBusesLayout (stereo));

    for (const double rate : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        for (const int blockSize : { 1, 16, 127, 4096 })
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

TEST_CASE ("El editor se crea y se destruye", "[plugin][smoke]")
{
    ProcessorFixture f;
    std::unique_ptr<juce::AudioProcessorEditor> editor (f.processor->createEditor());
    REQUIRE (editor != nullptr);
    REQUIRE (editor->getWidth() > 0);
}

// El bypass del host también tiene que llegar con la latencia declarada; si
// no, la pista sale adelantada respecto a la compensación del host.
TEST_CASE ("El bypass respeta la latencia declarada", "[plugin][contract]")
{
    ProcessorFixture f;
    f.processor->prepareToPlay (kSampleRate, kBlockSize);
    const int latency = f.processor->getLatencySamples();
    REQUIRE (latency > 0);

    juce::AudioBuffer<float> buffer (1, kBlockSize);
    juce::MidiBuffer midi;
    constexpr int kImpulseBlock = 10;
    int found = -1;

    for (int block = 0; block < kImpulseBlock + latency / kBlockSize + 2 && found < 0; ++block)
    {
        buffer.clear();
        if (block == kImpulseBlock)
            buffer.setSample (0, 0, 0.5f);
        f.processor->processBlockBypassed (buffer, midi);

        for (int i = 0; i < kBlockSize; ++i)
            if (std::abs (buffer.getSample (0, i)) > 0.25f)
                found = block * kBlockSize + i;
    }

    REQUIRE (found == kImpulseBlock * kBlockSize + latency);
}

TEST_CASE ("reset del host rearma la rampa de entrada", "[plugin][safety]")
{
    ProcessorFixture f;
    f.processor->prepareToPlay (kSampleRate, kBlockSize);

    juce::AudioBuffer<float> buffer (1, kBlockSize);
    juce::MidiBuffer midi;
    int phase = 0;
    for (int block = 0; block < 20; ++block)
    {
        fillSine (buffer, 0.5f, phase);
        f.processor->processBlock (buffer, midi);
    }

    f.processor->reset();

    // Tras el reset, lo primero que sale (pasada la latencia) entra con rampa:
    // la rampa tiene que viajar con la señal, no gastarse en la latencia.
    const int latency = f.processor->getLatencySamples();
    std::vector<float> output;
    for (int block = 0; block < latency / kBlockSize + 4; ++block)
    {
        buffer.clear();
        for (int i = 0; i < kBlockSize; ++i)
            buffer.setSample (0, i, 0.5f);
        f.processor->processBlock (buffer, midi);
        output.insert (output.end(), buffer.getReadPointer (0),
                       buffer.getReadPointer (0) + kBlockSize);
    }

    REQUIRE (std::abs (output[static_cast<size_t> (latency) - 1]) < 1.0e-4f);
    REQUIRE (output[static_cast<size_t> (latency) + 1] < 0.05f);
}
