cmake_minimum_required(VERSION 3.24)

project(PATCHED VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ------------------------------------------------------------------------------
# JUCE: use a local checkout if PATCHED_JUCE_PATH is set, otherwise fetch it.
# ------------------------------------------------------------------------------
set(PATCHED_JUCE_PATH "" CACHE PATH "Path to a local JUCE checkout (optional)")

if(PATCHED_JUCE_PATH)
    add_subdirectory(${PATCHED_JUCE_PATH} ${CMAKE_BINARY_DIR}/JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG        9.0.7
        GIT_SHALLOW    TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

option(PATCHED_BUILD_TESTS "Build the PATCHED unit tests" ON)

# ------------------------------------------------------------------------------
# Shared engine code, used by the plugin and by the tests.
# ------------------------------------------------------------------------------
set(PATCHED_ENGINE_SOURCES
    Source/Engine/Ahdsr.cpp
    Source/Engine/LayerRouter.cpp
    Source/Engine/Slot.cpp
    Source/Engine/EffectChain.cpp
    Source/Engine/Modulation.cpp
    Source/Engine/RackEngine.cpp
    Source/Hosting/PluginHost.cpp
    Source/Hosting/PluginStateFiles.cpp
    Source/State/RackState.cpp
    Source/State/PresetLibrary.cpp
    Source/Sampler/SampleAnalysis.cpp
    Source/Sampler/SamplerInstrument.cpp)

# ------------------------------------------------------------------------------
# The plugin: VST3 instrument + standalone app for quick testing.
# ------------------------------------------------------------------------------
juce_add_plugin(Patched
    PRODUCT_NAME "PATCHED"
    COMPANY_NAME "PATCHED Audio"
    BUNDLE_ID "com.patchedaudio.patched"
    PLUGIN_MANUFACTURER_CODE Ptch
    PLUGIN_CODE Prk1
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Instrument Synth
    FORMATS VST3 Standalone)

target_sources(Patched PRIVATE
    ${PATCHED_ENGINE_SOURCES}
    Source/PluginProcessor.cpp
    Source/UI/PluginEditor.cpp
    Source/UI/RackLookAndFeel.cpp
    Source/UI/SlotFaceplate.cpp
    Source/UI/ModulationView.cpp
    Source/UI/PresetsView.cpp
    Source/UI/SamplerEditor.cpp
    Source/UI/PluginWindows.cpp
    Source/UI/RackView.cpp
    Source/UI/EffectsView.cpp
    Source/UI/BrowserView.cpp
    Source/UI/KeyRangeStrip.cpp)

target_include_directories(Patched PRIVATE Source)

target_compile_definitions(Patched PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_AU=$<IF:$<BOOL:${APPLE}>,1,0>   # Audio Units exist only on macOS
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(Patched
    PRIVATE
        juce::juce_audio_utils
        juce::juce_audio_processors
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# ------------------------------------------------------------------------------
# Unit tests (JUCE UnitTest runner, no extra dependency).
# ------------------------------------------------------------------------------
if(PATCHED_BUILD_TESTS)
    juce_add_console_app(PatchedTests PRODUCT_NAME "PatchedTests")

    target_sources(PatchedTests PRIVATE
        ${PATCHED_ENGINE_SOURCES}
        Tests/TestMain.cpp
        Tests/EngineTests.cpp)

    target_include_directories(PatchedTests PRIVATE Source)

    target_compile_definitions(PatchedTests PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_PLUGINHOST_VST3=1
        JUCE_PLUGINHOST_AU=0
        JUCE_UNIT_TESTS=1)

    target_link_libraries(PatchedTests
        PRIVATE
            juce::juce_audio_utils
            juce::juce_audio_processors
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_warning_flags)
endif()
