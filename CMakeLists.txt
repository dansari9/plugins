cmake_minimum_required(VERSION 3.22)

if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "Minimum macOS version")
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Universal macOS binary")
endif()

# Bump on every build that is handed out: Logic caches Audio Units by version.
project(Rust VERSION 0.1.0 LANGUAGES C CXX)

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

set(RUST_FORMATS VST3 Standalone)
if(APPLE)
    list(APPEND RUST_FORMATS AU)
endif()

# FROZEN IDENTIFIERS - never change them, or hosts lose the plug-in and saved sessions:
# AU aufx / PLUGIN_CODE Rust / PLUGIN_MANUFACTURER_CODE Dwks / BUNDLE_ID com.dripworks.rust.
# PLUGIN_NAME / PRODUCT_NAME ("rust", also the bundle file names, following Crumb's convention) and
# COMPANY_NAME (Logic menu group, VST3 vendor) are display-only; the codes above may not change.
juce_add_plugin(Rust
    COMPANY_NAME "daveydidit"
    COMPANY_COPYRIGHT "daveydidit"
    BUNDLE_ID com.dripworks.rust
    PLUGIN_MANUFACTURER_CODE Dwks
    PLUGIN_CODE Rust
    PLUGIN_NAME "rust"
    PRODUCT_NAME "rust"
    DESCRIPTION "Bitcrusher with packet loss and filters."
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    FORMATS ${RUST_FORMATS}
    AU_MAIN_TYPE kAudioUnitType_Effect
    VST3_CATEGORIES Fx Distortion
)

target_sources(Rust PRIVATE Source/Rust.cpp Source/RustEditor.cpp)

# Geist Mono (SIL OFL 1.1, Assets/Fonts/OFL.txt) and Inter Medium (SIL OFL 1.1, Assets/Fonts/Inter-OFL.txt).
juce_add_binary_data(RustFonts SOURCES
    Assets/Fonts/GeistMono-Regular.ttf Assets/Fonts/GeistMono-Medium.ttf Assets/Fonts/GeistMono-SemiBold.ttf
    Assets/Fonts/Inter-Medium.ttf)
set_target_properties(RustFonts PROPERTIES POSITION_INDEPENDENT_CODE TRUE)

target_compile_definitions(Rust
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_FORCE_USE_LEGACY_PARAM_IDS=0
        JUCE_REPORT_APP_USAGE=0
)

target_link_libraries(Rust
    PRIVATE
        RustFonts
        juce::juce_audio_utils
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)

# One test executable that drives the real processor, visualizer parity, and editor without a host.
add_executable(RustTests Tests/RustTests.cpp)
target_include_directories(RustTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Source)
target_link_libraries(RustTests
    PRIVATE
        RustFonts
        juce::juce_cryptography
        Rust
        juce::juce_audio_utils
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)
# The tests compare floats bit-exactly on purpose and replace the global operator new.
if(NOT MSVC)
    set_source_files_properties(Tests/RustTests.cpp PROPERTIES COMPILE_OPTIONS "-Wno-float-equal;-Wno-mismatched-new-delete")
endif()
set_target_properties(RustTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
target_compile_definitions(RustTests PRIVATE
    JUCE_MODAL_LOOPS_PERMITTED=1
    RUST_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Tests/golden")
