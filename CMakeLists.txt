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
# Blueprint §4.4: AddressSanitizer en la build de Debug. MSVC no tiene
# UBSan; ver ADR-008.
option(MV_ASAN "Compilar con AddressSanitizer" OFF)

if(MV_ASAN)
    if(NOT MSVC)
        message(FATAL_ERROR "MV_ASAN solo esta preparado para MSVC")
    endif()
    # /RTC1 (comprobaciones de Debug en tiempo de ejecucion) es incompatible
    # con /fsanitize=address.
    string(REPLACE "/RTC1" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
    string(REPLACE "/RTC1" "" CMAKE_C_FLAGS_DEBUG "${CMAKE_C_FLAGS_DEBUG}")
    add_compile_options(/fsanitize=address)
    # El enlazado incremental no es compatible con ASan (aviso LNK4300).
    add_link_options(/INCREMENTAL:NO)
endif()

# Blueprint §5.1: cobertura de ramas del nucleo con clang-cl y llvm-cov (el
# job "coverage" de la CI). Solo el nucleo: el plugin no tiene objetivo.
option(MV_COVERAGE "Instrumentar el nucleo para medir cobertura (clang-cl)" OFF)

if(MV_COVERAGE AND NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    message(FATAL_ERROR "MV_COVERAGE necesita clang-cl")
endif()

# Warnings como errores solo en NUESTRAS fuentes (blueprint §4.4). Los
# modulos de JUCE se compilan dentro de los mismos targets, porque juce_dsp
# y compania son librerias INTERFACE que anaden sus .cpp al consumidor; con
# /WX a nivel de target, un warning del propio JUCE romperia la build. Las
# cabeceras incluidas con <> se tratan como externas y no avisan.
function(mv_strict_warnings)
    # clang-cl avisa de cosas que MSVC no ve: la build de cobertura mide, y
    # las de MSVC son las que vigilan los warnings.
    if(MV_COVERAGE)
        return()
    endif()
    if(MSVC)
        set(flags /W4 /WX /external:anglebrackets /external:W0)
    else()
        set(flags -Wall -Wextra -Werror)
    endif()
    set_source_files_properties(${ARGN} PROPERTIES COMPILE_OPTIONS "${flags}")
endfunction()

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
# mv_core — el nucleo: DSP del Modo Cuerpo y puente del Modo Identidad.
#
# Regla de dependencia del blueprint (§3.2): este target enlaza juce_dsp y
# NADA MAS de JUCE. Sin AudioProcessor, sin Component, sin String. Es lo que
# permite testearlo sin abrir una tarjeta de sonido. src/dsp/ ni siquiera usa
# juce_core; src/neural/ usa de juce_core lo justo (hilo y proceso hijo).
# ─────────────────────────────────────────────────────────────
set(MV_CORE_SOURCES
    src/dsp/StftEngine.cpp
    src/dsp/SafetyLimiter.cpp
    src/dsp/SpectralEnvelope.cpp
    src/dsp/PitchDetector.cpp
    src/dsp/PhaseVocoder.cpp
    src/dsp/BreathNoise.cpp
    src/dsp/PitchJitter.cpp
    src/engine/BodyMode.cpp
    src/engine/VoiceEngine.cpp
    src/neural/IdentityStream.cpp
    src/neural/ChunkWorker.cpp
    src/neural/SharedMemoryChannel.cpp
    src/neural/InferenceBridge.cpp)

add_library(mv_core STATIC ${MV_CORE_SOURCES})
mv_strict_warnings(${MV_CORE_SOURCES})

target_include_directories(mv_core PUBLIC src)

if(MV_COVERAGE)
    target_compile_options(mv_core PRIVATE -fprofile-instr-generate -fcoverage-mapping)
endif()

target_link_libraries(mv_core
    PUBLIC
        juce::juce_dsp
        juce::juce_recommended_config_flags)

target_compile_definitions(mv_core
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
    PRIVATE
        # Donde vive doble-infer si no se dice otra cosa con DOBLE_INFER_DIR.
        DOBLE_INFER_DEFAULT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/doble-infer")

# ─────────────────────────────────────────────────────────────
# El plugin — standalone + VST3 desde un unico AudioProcessor
# ─────────────────────────────────────────────────────────────
# Fuentes del AudioProcessor y su editor. Las compila el plugin y tambien la
# suite de tests del plugin (tests/CMakeLists.txt), que lo instancia sin
# host para auditar processBlock y el guardado de estado.
set(MV_PLUGIN_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/src/plugin/VoiceModProcessor.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/plugin/ParameterLayout.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/plugin/IdentityController.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/plugin/PresetLibrary.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ui/VoiceModEditor.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ui/IdentityPanel.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ui/SpectrumView.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ui/PresetBar.cpp)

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

    target_sources(ModuladorVoz PRIVATE ${MV_PLUGIN_SOURCES})
    mv_strict_warnings(${MV_PLUGIN_SOURCES})

    target_compile_definitions(ModuladorVoz PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0)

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
