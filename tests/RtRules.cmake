# Blueprint §4.1, lo que la trampa de asignaciones no ve: locks, E/S,
# logging, excepciones, cadenas de JUCE, llamadas a la UI o al sistema y
# bucles sin cota a la vista (sin condición, do ... while o goto) en el código
# que corre en el hilo de audio. Es una comprobación léxica: busca los
# nombres prohibidos en el código (sin comentarios) de los archivos que sólo
# corren en tiempo real, y en el tramo de VoiceModProcessor.cpp que va de
# readParameters a createEditor (readParameters, processBlock y process).
#
# Uso: cmake -DROOT=<raíz del repo> -P tests/RtRules.cmake

if(NOT ROOT)
    message(FATAL_ERROR "Falta -DROOT=<raíz del repo>")
endif()

set(forbidden
    "std::mutex" "lock_guard" "unique_lock" "scoped_lock" "condition_variable"
    "CriticalSection" "ScopedLock" "SpinLock" "WaitableEvent"
    "DBG" "Logger" "std::cout" "std::cerr" "printf" "fopen" "fstream"
    "throw" "juce::String" "juce::File" "juce::ValueTree" "MessageManager"
    "Thread::sleep" "sleep_for" "Sleep (" "malloc" "calloc" "realloc"
    "#include <windows.h>" "#include <Windows.h>" "juce_gui" "juce_events"
    "juce_audio_processors" "getActiveEditor" "repaint" "triggerAsyncUpdate"
    "sendChangeMessage" "getRawParameterValue" "getParameter"
    # Bucles sin cota a la vista: la espera activa es el bucle infinito
    # típico del hilo de audio. Los while con condición siguen siendo cosa de
    # la revisión (§4.1).
    "while (true)" "while (1)")

file(GLOB realtime_files
    "${ROOT}/src/dsp/*.h" "${ROOT}/src/dsp/*.cpp"
    "${ROOT}/src/engine/*.h" "${ROOT}/src/engine/*.cpp")
list(APPEND realtime_files
    "${ROOT}/src/neural/IdentityStream.h" "${ROOT}/src/neural/IdentityStream.cpp")

function(strip_comments text out)
    # Una sola pasada: gana el comentario que empieza antes, así un "/*"
    # dentro de un "//" no se come el código que sigue.
    string(REGEX REPLACE "/\\*([^*]|\\*+[^*/])*\\*+/|//[^\n]*" "" text "${text}")
    set(${out} "${text}" PARENT_SCOPE)
endfunction()

set(failures "")
function(check name text)
    strip_comments("${text}" code)
    set(found "${failures}")
    foreach(token IN LISTS forbidden)
        string(FIND "${code}" "${token}" at)
        if(NOT at EQUAL -1)
            string(APPEND found "\n  ${name}: ${token}")
        endif()
    endforeach()
    if(code MATCHES "(^|[^A-Za-z0-9_])goto([^A-Za-z0-9_]|$)")
        string(APPEND found "\n  ${name}: goto")
    endif()
    # Fuera de la lista: su punto y coma partiría la lista de CMake.
    if(code MATCHES "for[ ]*\\([ ]*;[ ]*;[ ]*\\)")
        string(APPEND found "\n  ${name}: for sin condicion")
    endif()
    if(code MATCHES "[^A-Za-z0-9_]do[ \n\r\t]*{")
        string(APPEND found "\n  ${name}: do { ... } while")
    endif()
    set(failures "${found}" PARENT_SCOPE)
endfunction()

foreach(file IN LISTS realtime_files)
    file(READ "${file}" text)
    file(RELATIVE_PATH name "${ROOT}" "${file}")
    check("${name}" "${text}")
endforeach()

file(READ "${ROOT}/src/plugin/VoiceModProcessor.cpp" processor)
string(FIND "${processor}" "EngineParameters VoiceModProcessor::readParameters" first)
string(FIND "${processor}" "VoiceModProcessor::createEditor" last)
if(first EQUAL -1 OR last EQUAL -1 OR last LESS first)
    message(FATAL_ERROR "VoiceModProcessor.cpp cambió de forma: actualiza RtRules.cmake")
endif()
math(EXPR length "${last} - ${first}")
string(SUBSTRING "${processor}" ${first} ${length} audio_path)
check("VoiceModProcessor.cpp (processBlock)" "${audio_path}")

if(failures)
    message(FATAL_ERROR "Prohibido en el hilo de audio (§4.1):${failures}")
endif()
list(LENGTH realtime_files count)
message(STATUS "Reglas de tiempo real: ${count} archivos y processBlock limpios")
