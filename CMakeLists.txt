cmake_minimum_required(VERSION 3.22)

# JUCE arrastra dependencias en C puro (zlib, flac, oboe...), asi que el
# proyecto tiene que declarar ambos lenguajes. Con solo CXX, JUCE aborta la
# configuracion con "A C compiler is required to build targets that depend
# on JUCE".
project(ModuladorVoz VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(MV_BUILD_TESTS  "Compilar la suite de tests"            ON)
# El nucleo DSP solo necesita juce_dsp. El plugin necesita ademas toda la
# pila grafica de JUCE, que en Windows exige MSVC (JUCE tiene un #error
# explicito para MinGW). Apagar esto permite compilar y testear el nucleo
# en toolchains donde el plugin no se puede construir.
option(MV_BUILD_PLUGIN "Compilar el plugin VST3 y la app standalone" ON)

# ─────────────────────────────────────────────────────────────
# JUCE (submodulo en libs/JUCE)
# ─────────────────────────────────────────────────────────────
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/libs/JUCE/CMakeLists.txt")
    message(FATAL_ERROR
        "Falta el submodulo JUCE. Ejecuta:\n"
        "  git submodule update --init --recursive")
endif()

add_subdirectory(libs/JUCE)

# ─────────────────────────────────────────────────────────────
# mv_core — el nucleo DSP.
#
# Regla de dependencia del blueprint (§3.2): este target enlaza juce_dsp y
# NADA MAS de JUCE. Sin AudioProcessor, sin Component, sin String. Es lo que
# permite testearlo sin abrir una tarjeta de sonido — y lo que lo haria
# portable a otro framework.
# ─────────────────────────────────────────────────────────────
add_library(mv_core STATIC
    src/dsp/StftEngine.cpp
    src/dsp/SafetyLimiter.cpp
    src/engine/VoiceEngine.cpp)

target_include_directories(mv_core PUBLIC src)

target_link_libraries(mv_core
    PUBLIC
        juce::juce_dsp
        juce::juce_recommended_config_flags)

target_compile_definitions(mv_core PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

# NOTA sobre warnings-as-errors (blueprint §4.4):
# los modulos de JUCE se compilan DENTRO de este target (juce_dsp es una
# libreria INTERFACE que anade sus fuentes al consumidor). Activar /WX aqui
# haria fallar la build por warnings del propio JUCE, no de nuestro codigo.
# Se usan los flags recomendados por JUCE, que ya son estrictos.
# TODO: para recuperar /WX habria que separar nuestras fuentes en un target
#       propio que no compile los modulos de JUCE.

# ─────────────────────────────────────────────────────────────
# El plugin — standalone + VST3 desde un unico AudioProcessor
# ─────────────────────────────────────────────────────────────
if(MV_BUILD_PLUGIN)
    juce_add_plugin(ModuladorVoz
        COMPANY_NAME            "DrewGGM"
        PLUGIN_MANUFACTURER_CODE Dggm
        PLUGIN_CODE              Mdvz
        PRODUCT_NAME            "Doble"
        BUNDLE_ID               "dev.drewggm.doble"
        FORMATS                  VST3 Standalone
        IS_SYNTH                 FALSE
        NEEDS_MIDI_INPUT         FALSE
        NEEDS_MIDI_OUTPUT        FALSE
        IS_MIDI_EFFECT           FALSE
        EDITOR_WANTS_KEYBOARD_FOCUS TRUE
        COPY_PLUGIN_AFTER_BUILD  FALSE
        # El standalone necesita microfono: sin esto no hay entrada de audio.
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
endif()

# ─────────────────────────────────────────────────────────────
# Tests
# ─────────────────────────────────────────────────────────────
if(MV_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
