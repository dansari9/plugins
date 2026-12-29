cmake_minimum_required(VERSION 3.22)

if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "Minimum macOS version")
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Universal macOS binary")
endif()

# Bump on every build that is handed out: Logic caches Audio Units by version.
project(Arsonist VERSION 0.4.2 LANGUAGES C CXX)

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

set(ARSONIST_FORMATS VST3 Standalone)
if(APPLE)
    list(APPEND ARSONIST_FORMATS AU)
endif()

# FROZEN IDENTIFIERS - never change them, or hosts lose the plug-in and saved sessions:
# AU aufx / PLUGIN_CODE Arsn / PLUGIN_MANUFACTURER_CODE Dwks / BUNDLE_ID com.dripworks.arsonist.
# PLUGIN_NAME / PRODUCT_NAME ("arsonist", also the bundle file names) and COMPANY_NAME (Logic menu group, VST3 vendor) are
# display-only and may change before release; the codes above may not.
juce_add_plugin(Arsonist
    COMPANY_NAME "daveydidit"
    COMPANY_COPYRIGHT "daveydidit"
    BUNDLE_ID com.dripworks.arsonist
    PLUGIN_MANUFACTURER_CODE Dwks
    PLUGIN_CODE Arsn
    PLUGIN_NAME "arsonist"
    PRODUCT_NAME "arsonist"
    DESCRIPTION "Distortion"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    FORMATS ${ARSONIST_FORMATS}
    AU_MAIN_TYPE kAudioUnitType_Effect
    VST3_CATEGORIES Fx Distortion
)

target_sources(Arsonist PRIVATE Source/Arsonist.cpp Source/ArsonistEditor.cpp)

# Geist Mono and Inter Medium (SIL OFL 1.1, Assets/Fonts/OFL.txt & Inter-OFL.txt).
juce_add_binary_data(ArsonistFonts SOURCES
    Assets/Fonts/GeistMono-Regular.ttf Assets/Fonts/GeistMono-Medium.ttf Assets/Fonts/GeistMono-SemiBold.ttf
    Assets/Fonts/Inter-Medium.ttf)
set_target_properties(ArsonistFonts PROPERTIES POSITION_INDEPENDENT_CODE TRUE)

target_compile_definitions(Arsonist
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_FORCE_USE_LEGACY_PARAM_IDS=0
        JUCE_REPORT_APP_USAGE=0
)

target_link_libraries(Arsonist
    PRIVATE
        ArsonistFonts
        juce::juce_audio_utils
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)

# One test executable that drives the real processor and editor without a host.
add_executable(ArsonistTests Tests/ArsonistTests.cpp)
target_include_directories(ArsonistTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Source)
target_link_libraries(ArsonistTests
    PRIVATE
        ArsonistFonts
        Arsonist
        juce::juce_audio_utils
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)
# The tests compare floats bit-exactly on purpose.
if(NOT MSVC)
    set_source_files_properties(Tests/ArsonistTests.cpp PROPERTIES COMPILE_OPTIONS "-Wno-float-equal")
endif()
set_target_properties(ArsonistTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
target_compile_definitions(ArsonistTests PRIVATE JUCE_MODAL_LOOPS_PERMITTED=1 # public message pump for the editor tests
    ARSONIST_TESTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Tests") # the reference vectors the site's engine is held to as well

# The picture's grid against the design's reference frames (Tests/golden): plain C++, no JUCE.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/Tests/CabinTests.cpp")
    add_executable(CabinTests Tests/CabinTests.cpp)
    set_target_properties(CabinTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
endif()
