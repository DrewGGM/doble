#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "ProcessorFixture.h"

#include <cmath>
#include <vector>

using namespace mv;
using mv::test::ProcessorFixture;

/**
    Lo que ya se guardó tiene que seguir cargando (blueprint §3.6): los
    estados que escribieron versiones anteriores, literales, tal como los
    escribe APVTS.
*/
namespace
{
constexpr double kSampleRate = 48000.0;
constexpr int kBlockSize = 512;

/** El estado de un usuario con aliento y micro-variación, guardado antes de
    M6, cuando esos dos diales aún no hacían nada. El layout no ha cambiado
    desde entonces: es lo que escribe getStateInformation. */
constexpr const char* kStateBeforeM6 = R"(<?xml version="1.0" encoding="UTF-8"?>

<PARAMETERS voice="personaje.onnx">
  <PARAM id="breath" value="35.0"/>
  <PARAM id="cepstralOrder" value="60.00000381469727"/>
  <PARAM id="chunkMs" value="2.0"/>
  <PARAM id="dryWet" value="100.0"/>
  <PARAM id="fftSize" value="0.0"/>
  <PARAM id="formantShift" value="0.0"/>
  <PARAM id="identityPitch" value="0.0"/>
  <PARAM id="jitter" value="20.0"/>
  <PARAM id="mode" value="0.0"/>
  <PARAM id="outputGain" value="0.0"/>
  <PARAM id="panic" value="0.0"/>
  <PARAM id="phaseLocking" value="1.0"/>
  <PARAM id="pitchShift" value="-3.0"/>
</PARAMETERS>
)";

/** Un estado del layout 1, de antes del Modo Identidad. */
constexpr const char* kStateLayout1 = R"(<?xml version="1.0" encoding="UTF-8"?>

<PARAMETERS>
  <PARAM id="breath" value="0.0"/>
  <PARAM id="dryWet" value="80.0"/>
  <PARAM id="formantShift" value="4.0"/>
  <PARAM id="jitter" value="0.0"/>
  <PARAM id="outputGain" value="-6.0"/>
  <PARAM id="panic" value="0.0"/>
  <PARAM id="pitchShift" value="-5.0"/>
</PARAMETERS>
)";

void load (ProcessorFixture& f, const char* xmlText)
{
    const auto xml = juce::parseXML (juce::String (xmlText));
    REQUIRE (xml != nullptr);
    juce::MemoryBlock state;
    juce::AudioProcessor::copyXmlToBinary (*xml, state);
    f.processor->setStateInformation (state.getData(), static_cast<int> (state.getSize()));
}

/** Medio segundo de un seno de 220 Hz por processBlock. */
std::vector<float> render (ProcessorFixture& f)
{
    f.processor->prepareToPlay (kSampleRate, kBlockSize);
    juce::AudioBuffer<float> buffer (1, kBlockSize);
    juce::MidiBuffer midi;
    std::vector<float> out;
    for (int block = 0; block < 47; ++block)
    {
        for (int i = 0; i < kBlockSize; ++i)
            buffer.setSample (0, i,
                              0.3f
                                  * std::sin (juce::MathConstants<float>::twoPi * 220.0f
                                              * static_cast<float> (block * kBlockSize + i)
                                              / static_cast<float> (kSampleRate)));
        f.processor->processBlock (buffer, midi);
        out.insert (out.end(), buffer.getReadPointer (0), buffer.getReadPointer (0) + kBlockSize);
    }
    return out;
}
} // namespace

TEST_CASE ("Un estado guardado antes de M6 carga y su aliento suena", "[plugin][contract][m6]")
{
    ProcessorFixture f;
    load (f, kStateBeforeM6);

    CHECK_THAT (f.get (ParamID::breath), Catch::Matchers::WithinAbs (35.0f, 1.0e-4f));
    CHECK_THAT (f.get (ParamID::jitter), Catch::Matchers::WithinAbs (20.0f, 1.0e-4f));
    CHECK_THAT (f.get (ParamID::pitchShift), Catch::Matchers::WithinAbs (-3.0f, 1.0e-4f));
    CHECK (f.get (ParamID::mode) == 0.0f);
    CHECK (f.processor->apvts.state.getProperty ("voice").toString() == "personaje.onnx");

    // Los diales recuperados actúan: la salida ya no es la del mismo tono
    // sin aliento ni micro-variación.
    ProcessorFixture plain;
    plain.set (ParamID::mode, 0.0f);
    plain.set (ParamID::pitchShift, -3.0f);
    const auto withCharacter = render (f);
    const auto without = render (plain);
    double difference = 0.0;
    double energy = 0.0;
    for (size_t i = withCharacter.size() / 2; i < withCharacter.size(); ++i)
    {
        difference += std::pow (withCharacter[i] - without[i], 2.0);
        energy += std::pow (without[i], 2.0);
    }
    CHECK (difference > 0.01 * energy);
}

TEST_CASE ("Un estado del layout 1 carga con lo nuevo por defecto", "[plugin][contract]")
{
    ProcessorFixture f;
    load (f, kStateLayout1);

    CHECK_THAT (f.get (ParamID::pitchShift), Catch::Matchers::WithinAbs (-5.0f, 1.0e-4f));
    CHECK_THAT (f.get (ParamID::formantShift), Catch::Matchers::WithinAbs (4.0f, 1.0e-4f));
    CHECK_THAT (f.get (ParamID::dryWet), Catch::Matchers::WithinAbs (80.0f, 1.0e-4f));
    CHECK_THAT (f.get (ParamID::outputGain), Catch::Matchers::WithinAbs (-6.0f, 1.0e-4f));
    CHECK (f.get (ParamID::mode) == 1.0f);
    CHECK_THAT (f.get (ParamID::cepstralOrder), Catch::Matchers::WithinAbs (60.0f, 1.0e-4f));
    CHECK (f.get (ParamID::phaseLocking) == 1.0f);
    CHECK (f.get (ParamID::fftSize) == 0.0f);
}
