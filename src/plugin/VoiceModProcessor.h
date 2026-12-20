#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>

#include "IdentityController.h"
#include "ParameterLayout.h"
#include "engine/LoadMeter.h"
#include "engine/VoiceEngine.h"

namespace mv
{
/**
    El AudioProcessor. Un único objeto produce el standalone y el VST3.

    Su trabajo es SÓLO cablear: leer parámetros, llamar al motor, no
    bloquear. Toda la lógica de voz vive en mv_core, que no sabe que JUCE
    existe. Sin TDD en el cableado de JUCE (blueprint §5), pero sí tests de
    integración, contrato y smoke en tests/PluginTests.cpp.
*/
class VoiceModProcessor : public juce::AudioProcessor
{
public:
    VoiceModProcessor();
    ~VoiceModProcessor() override = default;

    void prepareToPlay (double sampleRate, int maxBlockSize) override;
    void releaseResources() override;
    void reset() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Doble"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    juce::AudioProcessorValueTreeState apvts;

    /** Sólo para la UI, que únicamente lee y borra sus indicadores
        atómicos (fallo, clip). Nunca llama a process(). */
    VoiceEngine& getEngine() noexcept { return engine; }

    /** Voces, puente y estado del Modo Identidad, para la UI. */
    IdentityController& getIdentity() noexcept { return identity; }

    /** Carga de processBlock y xruns (FR-28), para la UI. */
    LoadMeter& getLoadMeter() noexcept { return loadMeter; }

private:
    /** Lee los atómicos y devuelve el snapshot del bloque (ADR-004).
        Seguro para el hilo de audio: sólo lecturas atómicas y aritmética. */
    EngineParameters readParameters() const noexcept;

    /** Suma a mono, procesa y duplica a todos los canales de salida. */
    void process (juce::AudioBuffer<float>& buffer, const EngineParameters& params) noexcept;

    VoiceEngine engine;
    LoadMeter loadMeter;

    // Punteros cacheados EN EL CONSTRUCTOR. Buscar un parámetro por cadena
    // dentro de processBlock sería una violación de tiempo real: recorre un
    // árbol y compara strings.
    std::atomic<float>* pitchParam = nullptr;
    std::atomic<float>* formantParam = nullptr;
    std::atomic<float>* breathParam = nullptr;
    std::atomic<float>* jitterParam = nullptr;
    std::atomic<float>* dryWetParam = nullptr;
    std::atomic<float>* gainParam = nullptr;
    std::atomic<float>* panicParam = nullptr;
    std::atomic<float>* modeParam = nullptr;
    std::atomic<float>* cepstralOrderParam = nullptr;
    std::atomic<float>* phaseLockingParam = nullptr;

    // Después de engine y apvts: los usa en su constructor.
    IdentityController identity;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VoiceModProcessor)
};

} // namespace mv
