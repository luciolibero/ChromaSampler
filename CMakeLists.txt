cmake_minimum_required(VERSION 3.22)

project(ChromaSampler VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# Export compile_commands.json for IDE tooling
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Options
option(CHROMA_COPY_PLUGIN_AFTER_BUILD "Copy built plugins to standard system plugin folders" OFF)
option(CHROMA_BUILD_TESTS "Build headless DSP unit tests" ON)
option(CHROMA_ENABLE_LTO "Enable Link-Time Optimization for Release builds" OFF)
set(JUCE_PATH "" CACHE PATH "Optional path to a local JUCE checkout (if empty, JUCE 8.0.9 is fetched automatically)")

if(JUCE_PATH AND EXISTS "${JUCE_PATH}/CMakeLists.txt")
    message(STATUS "Using local JUCE from: ${JUCE_PATH}")
    add_subdirectory("${JUCE_PATH}" "${CMAKE_BINARY_DIR}/JUCE")
else()
    include(FetchContent)
    FetchContent_Declare(
        JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG        8.0.9
        GIT_SHALLOW    TRUE
    )
    FetchContent_MakeAvailable(JUCE)
endif()

# Target formats: AU is macOS-only; VST3 and Standalone are built on all platforms
if(APPLE)
    set(CHROMA_PLUGIN_FORMATS AU VST3 Standalone)
else()
    set(CHROMA_PLUGIN_FORMATS VST3 Standalone)
endif()

# Shared DSP static library so both the plugin and headless unit tests link cleanly
add_library(ChromaSamplerDSP STATIC
    Source/DSP/SampleBufferData.h
    Source/DSP/SampleZone.h
    Source/DSP/SamplerParameters.h
    Source/DSP/SamplerEngine.h
    Source/DSP/SamplerEngine.cpp
)

target_include_directories(ChromaSamplerDSP PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/Source"
)

target_compile_definitions(ChromaSamplerDSP PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_USE_MP3AUDIOFORMAT=1
)

target_link_libraries(ChromaSamplerDSP PUBLIC
    juce::juce_audio_basics
    juce::juce_audio_formats
    juce::juce_audio_processors
    juce::juce_core
    juce::juce_data_structures
    juce::juce_dsp
)

# Plugin target
juce_add_plugin(ChromaSampler
    PRODUCT_NAME "ChromaSampler"
    COMPANY_NAME "Lucio Ardito - Marco Bertoni"
    BUNDLE_ID "com.arditobertoni.chromasampler"
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD ${CHROMA_COPY_PLUGIN_AFTER_BUILD}
    PLUGIN_MANUFACTURER_CODE Chrm
    PLUGIN_CODE Chsm
    FORMATS ${CHROMA_PLUGIN_FORMATS}
    AU_MAIN_TYPE kAudioUnitType_MusicDevice
    VST3_CATEGORIES "Instrument" "Sampler"
)

target_sources(ChromaSampler PRIVATE
    Source/PluginProcessor.h
    Source/PluginProcessor.cpp
    Source/PluginEditor.h
    Source/PluginEditor.cpp
    Source/UI/SamplerLookAndFeel.h
    Source/UI/WaveformDisplay.h
    Source/UI/WaveformDisplay.cpp
    Source/UI/KeyzoneBar.h
    Source/UI/EnvelopePreview.h
    Source/UI/FilterPreview.h
    Source/UI/VelocityCurveDisplay.h
)

target_compile_definitions(ChromaSampler PUBLIC
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:ChromaSampler,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:ChromaSampler,JUCE_VERSION>"
)

target_link_libraries(ChromaSampler
    PRIVATE
        ChromaSamplerDSP
        juce::juce_audio_utils
        juce::juce_gui_basics
        juce::juce_gui_extra
    PUBLIC
        juce::juce_recommended_config_flags
        $<$<BOOL:${CHROMA_ENABLE_LTO}>:juce::juce_recommended_lto_flags>
        juce::juce_recommended_warning_flags
)

# Headless unit tests (DSP + Processor state/MIDI verification)
if(CHROMA_BUILD_TESTS)
    enable_testing()

    juce_add_console_app(ChromaSamplerTests
        PRODUCT_NAME "ChromaSamplerTests"
    )

    target_sources(ChromaSamplerTests PRIVATE
        Tests/SamplerEngineTests.cpp
        Source/PluginProcessor.h
        Source/PluginProcessor.cpp
        Source/PluginEditor.h
        Source/PluginEditor.cpp
        Source/UI/SamplerLookAndFeel.h
        Source/UI/WaveformDisplay.h
        Source/UI/WaveformDisplay.cpp
        Source/UI/KeyzoneBar.h
        Source/UI/EnvelopePreview.h
        Source/UI/FilterPreview.h
        Source/UI/VelocityCurveDisplay.h
    )

    target_compile_definitions(ChromaSamplerTests PRIVATE
        JUCE_VST3_CAN_REPLACE_VST2=0
    )

    target_link_libraries(ChromaSamplerTests
        PRIVATE
            ChromaSamplerDSP
            juce::juce_audio_utils
            juce::juce_gui_basics
            juce::juce_gui_extra
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_warning_flags
    )

    add_test(NAME ChromaSamplerDSPTests COMMAND ChromaSamplerTests)
endif()
