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
# VST2 hosting needs Steinberg's VST 2.4 headers, which are no longer licensed
# for new products. PATCHED is a personal, non-commercial build, so they are
# fetched at configure time (pinned and checked). Turn this off for any build
# that will be sold or shared publicly.
# ------------------------------------------------------------------------------
option(PATCHED_VST2_HOSTING "Host VST2 plugins (personal builds only, see above)" ON)
set(PATCHED_VST2_INCLUDE "")
if(PATCHED_VST2_HOSTING)
    set(vst2_dir "${CMAKE_BINARY_DIR}/vst2sdk/pluginterfaces/vst2.x")
    set(vst2_commit 4610873fa433d263a5c4a68b5b8b59ffcf6ca6db)
    foreach(header aeffect.h aeffectx.h)
        if(header STREQUAL "aeffect.h")
            set(vst2_hash d269790f9b053f71bbe06bd674cf540078d477a12301ee935677ea2dd70594c8)
        else()
            set(vst2_hash 0c61aafcb9f2d7634ac43c9d698b835920ea0323267dafaa814c1c0860481619)
        endif()
        if(NOT EXISTS "${vst2_dir}/${header}")
            file(DOWNLOAD "https://raw.githubusercontent.com/R-Tur/VST_SDK_2.4/${vst2_commit}/pluginterfaces/vst2.x/${header}"
                 "${vst2_dir}/${header}" EXPECTED_HASH SHA256=${vst2_hash} STATUS vst2_status)
            list(GET vst2_status 0 vst2_code)
            if(NOT vst2_code EQUAL 0)
                message(WARNING "Couldn't fetch the VST2 headers (${vst2_status}); building without VST2 hosting.")
                file(REMOVE "${vst2_dir}/${header}")
                set(PATCHED_VST2_HOSTING OFF)
            endif()
        endif()
    endforeach()
    if(PATCHED_VST2_HOSTING)
        set(PATCHED_VST2_INCLUDE "${CMAKE_BINARY_DIR}/vst2sdk")
    endif()
endif()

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
    Source/UI/PluginPicker.cpp
    Source/UI/KeyRangeStrip.cpp)

target_include_directories(Patched PRIVATE Source ${PATCHED_VST2_INCLUDE})

target_compile_definitions(Patched PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_AU=$<IF:$<BOOL:${APPLE}>,1,0>   # Audio Units exist only on macOS
    JUCE_PLUGINHOST_VST=$<IF:$<BOOL:${PATCHED_VST2_HOSTING}>,1,0>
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
# The scanner helper: scans one plugin per run in its own process, so a plugin
# that crashes while being scanned can't take the DAW down. It is copied next to
# the plugin binary (inside the .vst3 bundle) and the standalone app.
# ------------------------------------------------------------------------------
juce_add_console_app(PatchedScanner PRODUCT_NAME "PATCHED Scanner")
target_sources(PatchedScanner PRIVATE Source/Scanner/ScannerMain.cpp)
target_include_directories(PatchedScanner PRIVATE ${PATCHED_VST2_INCLUDE})
target_compile_definitions(PatchedScanner PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_AU=0   # Audio Units are always scanned inside PATCHED, never by the helper
    JUCE_PLUGINHOST_VST=$<IF:$<BOOL:${PATCHED_VST2_HOSTING}>,1,0>)
target_link_libraries(PatchedScanner PRIVATE juce::juce_audio_processors juce::juce_recommended_config_flags)

foreach(format_target Patched_VST3 Patched_Standalone)
    if(TARGET ${format_target})
        add_dependencies(${format_target} PatchedScanner)
        add_custom_command(TARGET ${format_target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:PatchedScanner>" "$<TARGET_FILE_DIR:${format_target}>/"
            VERBATIM)
    endif()
endforeach()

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
