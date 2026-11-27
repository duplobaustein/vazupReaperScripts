cmake_minimum_required(VERSION 3.24)
if(APPLE)   # one universal binary for Apple Silicon and Intel Macs (must be set before project())
  set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "")
  set(CMAKE_OSX_DEPLOYMENT_TARGET "10.15" CACHE STRING "")
endif()
project(PhaseRemodulator VERSION 0.1.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ------------------------------------------------------------------ dependencies
# For offline/local builds point these at local clones, e.g.
#   -DFETCHCONTENT_SOURCE_DIR_JUCE=/path/JUCE -DFETCHCONTENT_SOURCE_DIR_SIGNALSMITH_STRETCH=/path/stretch ...
include(FetchContent)
FetchContent_Declare(JUCE
  GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
  GIT_TAG 8.0.15
  GIT_SHALLOW ON)
# Signalsmith Stretch (MIT) + its FFT/STFT helper library. Header-only: we only need the include paths, so we
# populate without add_subdirectory (SOURCE_SUBDIR points at a folder that does not exist).
FetchContent_Declare(signalsmith_linear
  GIT_REPOSITORY https://github.com/Signalsmith-Audio/linear.git
  GIT_TAG 0.6.6
  GIT_SHALLOW ON
  SOURCE_SUBDIR _no_cmake_)
FetchContent_Declare(signalsmith_stretch
  GIT_REPOSITORY https://github.com/Signalsmith-Audio/signalsmith-stretch.git
  GIT_TAG 88061fd4eda56a2353c5d65c74aa3f4ccf76f9da
  SOURCE_SUBDIR _no_cmake_)
FetchContent_MakeAvailable(JUCE signalsmith_linear signalsmith_stretch)

# ------------------------------------------------------------------ shared code (plugin + tests)
set(CORE_SOURCES
  Source/PluginProcessor.cpp
  Source/PluginEditor.cpp
  Source/Params.cpp
  Source/FxSlot.cpp
  Source/Presets.cpp
  Source/UI/Visualizer.cpp
  Source/UI/EQView.cpp)

# embedded title font (Antonio, SIL Open Font License - see Resources/Antonio-OFL.txt)
juce_add_binary_data(PhaseRemodulatorAssets SOURCES Resources/Antonio-Bold.ttf)

# Airwindows effects (MIT, see Source/Airwindows/LICENSE-*): the selection used by the FX slots, built as plain C++ without warnings
# the generated effect sources are shipped as one archive (a repository with 230 loose files cannot be uploaded through the GitHub web page); unpack once
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/Source/Airwindows/autogen_airwin")
  file(ARCHIVE_EXTRACT INPUT "${CMAKE_CURRENT_SOURCE_DIR}/Source/Airwindows/autogen_airwin.zip" DESTINATION "${CMAKE_CURRENT_SOURCE_DIR}/Source/Airwindows")
endif()
file(GLOB AIRWINDOWS_SOURCES CONFIGURE_DEPENDS Source/Airwindows/*.cpp Source/Airwindows/autogen_airwin/*.cpp)
add_library(PhaseRemodulatorAirwindows STATIC ${AIRWINDOWS_SOURCES})
target_compile_definitions(PhaseRemodulatorAirwindows PRIVATE _USE_MATH_DEFINES)
target_include_directories(PhaseRemodulatorAirwindows PUBLIC Source/Airwindows)
if(MSVC)
  target_compile_options(PhaseRemodulatorAirwindows PRIVATE /w /bigobj)
else()
  target_compile_options(PhaseRemodulatorAirwindows PRIVATE -w)
endif()
set_target_properties(PhaseRemodulatorAirwindows PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(PhaseRemodulatorCore STATIC ${CORE_SOURCES})
target_include_directories(PhaseRemodulatorCore PUBLIC Source)
target_include_directories(PhaseRemodulatorCore SYSTEM PUBLIC
  ${signalsmith_stretch_SOURCE_DIR}
  ${signalsmith_linear_SOURCE_DIR}/include)
target_compile_definitions(PhaseRemodulatorCore PUBLIC
  JUCE_WEB_BROWSER=0
  JUCE_USE_CURL=0
  JUCE_VST3_CAN_REPLACE_VST2=0
  JUCE_DISPLAY_SPLASH_SCREEN=0
  JUCE_REPORT_APP_USAGE=0)
target_link_libraries(PhaseRemodulatorCore PUBLIC
  PhaseRemodulatorAssets
  PhaseRemodulatorAirwindows
  juce::juce_audio_utils
  juce::juce_audio_processors
  juce::juce_gui_basics
  juce::juce_graphics
  juce::juce_recommended_config_flags
  juce::juce_recommended_lto_flags
  PRIVATE
  juce::juce_recommended_warning_flags)

# ------------------------------------------------------------------ the plugin
if(APPLE)
  set(PLUGIN_FORMATS VST3 AU Standalone)
else()
  set(PLUGIN_FORMATS VST3 Standalone)
endif()
juce_add_plugin(PhaseRemodulator
  COMPANY_NAME "MrBlonde"
  PLUGIN_MANUFACTURER_CODE Mrbl
  PLUGIN_CODE Vdbl
  PRODUCT_NAME "PhaseRemodulator"
  FORMATS ${PLUGIN_FORMATS}
  AU_MAIN_TYPE kAudioUnitType_Effect
  IS_SYNTH FALSE
  NEEDS_MIDI_INPUT FALSE
  NEEDS_MIDI_OUTPUT FALSE
  VST3_CATEGORIES Fx Modulation
  COPY_PLUGIN_AFTER_BUILD FALSE)

target_sources(PhaseRemodulator PRIVATE Source/PluginEntry.cpp)
target_link_libraries(PhaseRemodulator PRIVATE PhaseRemodulatorCore)
juce_generate_juce_header(PhaseRemodulator)

# ------------------------------------------------------------------ headless tests / UI snapshot tool
option(VD_BUILD_TESTS "Build the headless test tool" ON)
if(VD_BUILD_TESTS)
  juce_add_console_app(PhaseRemodulatorTests PRODUCT_NAME "PhaseRemodulatorTests")
  target_sources(PhaseRemodulatorTests PRIVATE Tests/Tests.cpp)
  target_link_libraries(PhaseRemodulatorTests PRIVATE PhaseRemodulatorCore)
endif()
