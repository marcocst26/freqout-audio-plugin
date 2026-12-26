cmake_minimum_required(VERSION 3.22)

if(APPLE AND NOT DEFINED CMAKE_OSX_ARCHITECTURES)
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Build Universal Binary on macOS")
endif()
if(APPLE AND NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS deployment target")
endif()

project(FreqOut VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(FREQOUT_COPY_AFTER_BUILD "Install built AU/VST3 plugins into system user plugin folders" OFF)
option(FREQOUT_BUILD_TESTS "Build standalone DSP verification and benchmark suite" ON)

include(FetchContent)
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        8.0.9
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(JUCE)

if(APPLE)
    set(FREQOUT_FORMATS AU VST3 Standalone)
else()
    set(FREQOUT_FORMATS VST3 Standalone)
endif()

juce_add_plugin(FreqOut
    COMPANY_NAME                "FreqOut DSP"
    BUNDLE_ID                   "com.freqoutdsp.freqout"
    IS_SYNTH                    FALSE
    NEEDS_MIDI_INPUT            TRUE
    NEEDS_MIDI_OUTPUT           FALSE
    IS_MIDI_EFFECT              FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD     ${FREQOUT_COPY_AFTER_BUILD}
    PLUGIN_MANUFACTURER_CODE    FrqO
    PLUGIN_CODE                 Fq01
    FORMATS                     ${FREQOUT_FORMATS}
    PRODUCT_NAME                "FreqOut"
    VST3_CATEGORIES             "Fx" "Pitch Shift" "Guitar"
    AU_MAIN_TYPE                kAudioUnitType_MusicEffect
)

target_sources(FreqOut
    PRIVATE
        Source/PluginProcessor.cpp
        Source/PluginProcessor.h
        Source/PluginEditor.cpp
        Source/PluginEditor.h
        Source/DSP/FeedbackTypes.h
        Source/DSP/PitchTracker.h
        Source/DSP/FeedbackVoice.h
        Source/DSP/FreqOutEngine.h
        Source/UI/PedalLookAndFeel.h
        Source/UI/OnsetLedMeter.h
)

target_compile_definitions(FreqOut
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
)

target_link_libraries(FreqOut
    PRIVATE
        juce::juce_audio_utils
        juce::juce_audio_processors
        juce::juce_gui_extra
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)

if(FREQOUT_BUILD_TESTS)
    add_executable(FreqOutDspTests Tests/DspTests.cpp)
    target_include_directories(FreqOutDspTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Source)
    target_compile_features(FreqOutDspTests PRIVATE cxx_std_17)
    if(MSVC)
        target_compile_options(FreqOutDspTests PRIVATE /O2 /W4)
    else()
        target_compile_options(FreqOutDspTests PRIVATE -O3 -Wall -Wextra -Wpedantic)
    endif()
endif()
