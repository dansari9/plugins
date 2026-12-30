cmake_minimum_required(VERSION 3.22)

if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "Minimum macOS version")
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Universal macOS binary")
endif()

# Bump on every build that is handed out: Logic caches Audio Units by version.
project(Mince VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)
FetchContent_Declare(
    JUCE
    URL https://github.com/juce-framework/JUCE/archive/refs/tags/8.0.15.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(JUCE)

set(MINCE_FORMATS VST3 Standalone)
if(APPLE)
    list(APPEND MINCE_FORMATS AU)
endif()

# FROZEN IDENTIFIERS - never change them, or hosts lose the plug-in and saved sessions:
# AU aufx / PLUGIN_CODE Minc / PLUGIN_MANUFACTURER_CODE Dwks / BUNDLE_ID com.dripworks.mince.
# PLUGIN_NAME ("Mince", what hosts show), PRODUCT_NAME ("mince", the bundle file names) and COMPANY_NAME (Logic menu group, VST3 vendor) are display-only.
juce_add_plugin(Mince
    COMPANY_NAME "daveydidit"
    COMPANY_COPYRIGHT "daveydidit"
    BUNDLE_ID com.dripworks.mince
    PLUGIN_MANUFACTURER_CODE Dwks
    PLUGIN_CODE Minc
    PLUGIN_NAME "Mince"
    PRODUCT_NAME "mince"
    DESCRIPTION "Effect sequencer."
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    FORMATS ${MINCE_FORMATS}
    AU_MAIN_TYPE kAudioUnitType_Effect
    VST3_CATEGORIES Fx
)

target_sources(Mince PRIVATE Source/Mince.cpp Source/MinceEditor.cpp Source/State.cpp)

# Geist Mono (SIL OFL 1.1, Assets/Fonts/OFL.txt), the family's. Inter Medium (SIL OFL 1.1,
# Assets/Fonts/Inter-OFL.txt) sets the title: a static instance (wght 500, opsz 14.4, ASCII) of Inter-Variable.ttf,
# the site's file, as JUCE does not set a variable font's axes.
juce_add_binary_data(MinceFonts SOURCES
    Assets/Fonts/Inter-Medium.ttf Assets/Fonts/Inter-OFL.txt
    Assets/Fonts/GeistMono-Regular.ttf Assets/Fonts/GeistMono-Medium.ttf Assets/Fonts/GeistMono-SemiBold.ttf)
set_target_properties(MinceFonts PROPERTIES POSITION_INDEPENDENT_CODE TRUE)

target_compile_definitions(Mince
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_FORCE_USE_LEGACY_PARAM_IDS=0
        JUCE_REPORT_APP_USAGE=0
)

target_link_libraries(Mince
    PRIVATE
        MinceFonts
        juce::juce_audio_utils
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)

# One test executable that drives the real processor and editor without a host.
add_executable(MinceTests Tests/MinceTests.cpp)
target_include_directories(MinceTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Source)
target_link_libraries(MinceTests
    PRIVATE
        MinceFonts
        juce::juce_cryptography
        Mince
        juce::juce_audio_utils
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)
# The tests compare floats bit-exactly on purpose and replace the global operator new.
if(NOT MSVC)
    set_source_files_properties(Tests/MinceTests.cpp PROPERTIES COMPILE_OPTIONS "-Wno-float-equal;-Wno-mismatched-new-delete")
endif()
set_target_properties(MinceTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
target_compile_definitions(MinceTests PRIVATE JUCE_MODAL_LOOPS_PERMITTED=1) # public message pump for the editor tests

if(MSVC)
    target_compile_options(Mince PRIVATE /fp:strict)
    target_compile_options(MinceTests PRIVATE /fp:strict)
else()
    target_compile_options(Mince PRIVATE -ffp-contract=off)
    target_compile_options(MinceTests PRIVATE -ffp-contract=off)
endif()
