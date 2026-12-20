include(FetchContent)

FetchContent_Declare(Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG        v3.7.1)

FetchContent_MakeAvailable(Catch2)

list(APPEND CMAKE_MODULE_PATH ${catch2_SOURCE_DIR}/extras)
include(Catch)

# ── Nucleo: sin dispositivo de audio, sin JUCE grafico ───────────────────
set(MV_CORE_TEST_SOURCES
    RtSafetyGlobals.cpp
    StftEngineTests.cpp
    SafetyLimiterTests.cpp
    SpectralEnvelopeTests.cpp
    PitchDetectorTests.cpp
    PhaseVocoderTests.cpp
    BreathNoiseTests.cpp
    PitchJitterTests.cpp
    LoadMeterTests.cpp
    VoiceEngineTests.cpp
    BodyModeTests.cpp
    IdentityStreamTests.cpp
    SharedMemoryChannelTests.cpp
    IdentityLiveTests.cpp)

add_executable(mv_tests ${MV_CORE_TEST_SOURCES})
mv_strict_warnings(${MV_CORE_TEST_SOURCES})

target_include_directories(mv_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(mv_tests PRIVATE
    mv_core
    Catch2::Catch2WithMain
    juce::juce_recommended_config_flags)

catch_discover_tests(mv_tests)

# Blueprint §4.1: locks, E/S, logging y excepciones en el hilo de audio.
add_test(NAME rt_rules
    COMMAND ${CMAKE_COMMAND} -DROOT=${PROJECT_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/RtRules.cmake)

# Y que la regla de verdad encuentra lo que prohíbe: un árbol falso con un
# bucle sin cota de cada forma.
add_test(NAME rt_rules_rechaza
    COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_CURRENT_SOURCE_DIR}/rt_rules_fixture
            -P ${CMAKE_CURRENT_SOURCE_DIR}/RtRules.cmake)
set_tests_properties(rt_rules_rechaza PROPERTIES PASS_REGULAR_EXPRESSION
    "while \\(true\\).*while \\(1\\).*goto.*for sin condicion.*do \\{")

# ── Plugin: el AudioProcessor entero, instanciado sin host ───────────────
# Blueprint §5.1: integracion, contrato y smoke de VoiceModProcessor. Compila
# las mismas fuentes que el plugin en vez de enlazar su libreria, para no
# depender de como juce_add_plugin reparte los modulos.
if(MV_BUILD_PLUGIN)
    set(MV_PLUGIN_TEST_SOURCES
        RtSafetyGlobals.cpp
        PluginTests.cpp
        PresetTests.cpp)

    add_executable(mv_plugin_tests ${MV_PLUGIN_TEST_SOURCES} ${MV_PLUGIN_SOURCES})
    mv_strict_warnings(${MV_PLUGIN_TEST_SOURCES} ${MV_PLUGIN_SOURCES})

    target_include_directories(mv_plugin_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

    target_compile_definitions(mv_plugin_tests PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_STANDALONE_APPLICATION=0)

    target_link_libraries(mv_plugin_tests PRIVATE
        mv_core
        juce::juce_audio_utils
        Catch2::Catch2WithMain
        juce::juce_recommended_config_flags)

    catch_discover_tests(mv_plugin_tests)
endif()
