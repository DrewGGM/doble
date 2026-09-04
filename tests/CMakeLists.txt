include(FetchContent)

FetchContent_Declare(Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG        v3.7.1)

FetchContent_MakeAvailable(Catch2)

add_executable(mv_tests
    RtSafetyGlobals.cpp
    StftEngineTests.cpp
    SafetyLimiterTests.cpp
    VoiceEngineTests.cpp)

target_include_directories(mv_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(mv_tests PRIVATE
    mv_core
    Catch2::Catch2WithMain
    juce::juce_recommended_config_flags)

if(MSVC)
    target_compile_options(mv_tests PRIVATE /W4)
endif()

list(APPEND CMAKE_MODULE_PATH ${catch2_SOURCE_DIR}/extras)
include(Catch)
catch_discover_tests(mv_tests)
