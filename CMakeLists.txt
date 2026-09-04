cmake_minimum_required(VERSION 3.22)

# JUCE arrastra dependencias en C puro (oboe, zlib, flac...), asi que el
# proyecto tiene que declarar ambos lenguajes. Con solo CXX, JUCE aborta la
# configuracion con "A C compiler is required to build targets that depend
# on JUCE".
project(ModuladorVoz VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(MV_BUILD_TESTS "Compilar la suite de tests" ON)

# ─────────────────────────────────────────────────────────────
# JUCE (submódulo en libs/JUCE)
# ─────────────────────────────────────────────────────────────
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/libs/JUCE/CMakeLists.txt")
    message(FATAL_ERROR
        "Falta el submódulo JUCE. Ejecuta:\n"
        "  git submodule update --init --recursive")
endif()

add_subdirectory(libs/JUCE)

# ─────────────────────────────────────────────────────────────
# mv_core — el núcleo DSP.
#
# Regla de dependencia del blueprint (§3.2): este target enlaza
# juce_dsp y NADA MÁS de JUCE. Sin AudioProcessor, sin Component,
# sin String. Es lo que permite testearlo sin abrir una tarjeta
# de sonido — y lo que lo haría portable a otro framework.
# ─────────────────────────────────────────────────────────────
add_library(mv_core STATIC
    src/dsp/StftEngine.cpp
    src/dsp/SafetyLimiter.cpp
    src/engine/VoiceEngine.cpp)

target_include_directories(mv_core PUBLIC src)

target_link_libraries(mv_core
    PUBLIC
        juce::juce_dsp
    PRIVATE
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

target_compile_definitions(mv_core PUBLIC
    JUCE_MODULE_AVAILABLE_juce_dsp=1
    JUCE_STANDALONE_APPLICATION=0
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

# ─────────────────────────────────────────────────────────────
# El plugin — standalone + VST3 desde un único AudioProcessor
# ─────────────────────────────────────────────────────────────
juce_add_plugin(ModuladorVoz
    COMPANY_NAME            "DrewGGM"
    PLUGIN_MANUFACTURER_CODE Dggm
    PLUGIN_CODE              Mdvz
    PRODUCT_NAME            "Modulador de Voz"
    BUNDLE_ID               "dev.drewggm.moduladorvoz"
    FORMATS                  VST3 Standalone
    IS_SYNTH                 FALSE
    NEEDS_MIDI_INPUT         FALSE
    NEEDS_MIDI_OUTPUT        FALSE
    IS_MIDI_EFFECT           FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD  FALSE
    # El standalone necesita micrófono: sin esto no hay entrada de audio.
    MICROPHONE_PERMISSION_ENABLED TRUE)

target_sources(ModuladorVoz PRIVATE
    src/plugin/VoiceModProcessor.cpp
    src/plugin/ParameterLayout.cpp
    src/ui/VoiceModEditor.cpp)

target_compile_definitions(ModuladorVoz PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(ModuladorVoz
    PRIVATE
        mv_core
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

if(MSVC)
    # Warnings como errores: el blueprint §4.4 lo exige en CI.
    target_compile_options(mv_core        PRIVATE /W4 /WX)
    target_compile_options(ModuladorVoz   PRIVATE /W4)
endif()

# ─────────────────────────────────────────────────────────────
# Tests
# ─────────────────────────────────────────────────────────────
if(MV_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
