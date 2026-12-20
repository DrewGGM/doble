#pragma once

#include "plugin/VoiceModProcessor.h"

#include <catch2/catch_test_macros.hpp>
#include <juce_events/juce_events.h>

#include <cstdlib>
#include <memory>

namespace mv::test
{
/** El AudioProcessor entero, sin host. APVTS arranca un temporizador: sin
    MessageManager no se puede ni construir el procesador. */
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

} // namespace mv::test
