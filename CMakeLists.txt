cmake_minimum_required(VERSION 3.22)
project(Voice2Midi VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(V2M_BUILD_PLUGIN "Build the JUCE plugin (VST3 + Standalone)" ON)
option(V2M_BUILD_TESTS "Build the DSP unit tests" ON)

if(MSVC)
    # Static runtime: the plugin does not need the Visual C++ redistributable.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# DSP core: plain C++17, no JUCE. Used by the plugin and the tests.
add_library(v2m_dsp STATIC
    src/dsp/PitchDetector.cpp
    src/dsp/VoiceEngine.cpp)
target_include_directories(v2m_dsp PUBLIC src/dsp)
set_target_properties(v2m_dsp PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Offline runner: replays WAV files (debug takes, benchmark audio) through the engine.
add_executable(v2m_offline tools/v2m_offline.cpp)
target_link_libraries(v2m_offline PRIVATE v2m_dsp)

if(V2M_BUILD_TESTS)
    enable_testing()
    add_executable(v2m_tests tests/test_main.cpp)
    target_link_libraries(v2m_tests PRIVATE v2m_dsp)
    add_test(NAME dsp_tests COMMAND v2m_tests)
    add_executable(v2m_voice_tests tests/test_voice.cpp)
    target_link_libraries(v2m_voice_tests PRIVATE v2m_dsp)
    add_test(NAME voice_tests COMMAND v2m_voice_tests)
endif()

if(V2M_BUILD_PLUGIN)
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.9
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)

    juce_add_plugin(Voice2Midi
        PRODUCT_NAME "Voice2Midi"
        COMPANY_NAME "Voice2Midi"
        BUNDLE_ID "com.voice2midi.plugin"
        PLUGIN_MANUFACTURER_CODE V2mi
        PLUGIN_CODE V2md
        FORMATS VST3 Standalone
        IS_SYNTH FALSE
        NEEDS_MIDI_INPUT FALSE
        NEEDS_MIDI_OUTPUT TRUE
        IS_MIDI_EFFECT FALSE
        EDITOR_WANTS_KEYBOARD_FOCUS FALSE
        COPY_PLUGIN_AFTER_BUILD FALSE
        VST3_CATEGORIES Fx Analyzer
        MICROPHONE_PERMISSION_ENABLED TRUE
        MICROPHONE_PERMISSION_TEXT "Voice2Midi listens to your voice and turns it into MIDI notes.")

    if(V2M_BUILD_TESTS)
        # Debug take recorder test (needs JUCE for WAV writing).
        juce_add_console_app(v2m_recorder_tests PRODUCT_NAME "v2m_recorder_tests")
        target_sources(v2m_recorder_tests PRIVATE tests/test_recorder.cpp)
        target_include_directories(v2m_recorder_tests PRIVATE src)
        target_compile_definitions(v2m_recorder_tests PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
        target_link_libraries(v2m_recorder_tests PRIVATE v2m_dsp juce::juce_audio_formats
            PUBLIC juce::juce_recommended_config_flags)
        add_test(NAME recorder_tests COMMAND v2m_recorder_tests)
    endif()

    target_sources(Voice2Midi PRIVATE
        src/PluginProcessor.cpp
        src/PluginEditor.cpp)

    target_compile_definitions(Voice2Midi PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_DISPLAY_SPLASH_SCREEN=0)

    target_link_libraries(Voice2Midi
        PRIVATE
            v2m_dsp
            juce::juce_audio_utils
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_lto_flags
            juce::juce_recommended_warning_flags)
endif()
