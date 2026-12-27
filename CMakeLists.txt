cmake_minimum_required(VERSION 3.16)
project(brutality VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(BTY_BUILD_TESTS "Build the core test suite" ON)

find_package(PkgConfig REQUIRED)
find_package(Threads REQUIRED)
pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
pkg_check_modules(ALSA REQUIRED IMPORTED_TARGET alsa)
pkg_check_modules(PIPEWIRE IMPORTED_TARGET libpipewire-0.3)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

# ---------------------------------------------------------------------------
# Dear ImGui (vendored, v1.91.9b) with SDL2 + SDL_Renderer2 backends
# ---------------------------------------------------------------------------
add_library(imgui STATIC
    third_party/imgui/imgui.cpp
    third_party/imgui/imgui_draw.cpp
    third_party/imgui/imgui_tables.cpp
    third_party/imgui/imgui_widgets.cpp
    third_party/imgui/backends/imgui_impl_sdl2.cpp
    third_party/imgui/backends/imgui_impl_sdlrenderer2.cpp
)
target_include_directories(imgui PUBLIC
    third_party/imgui
    third_party/imgui/backends
)
target_compile_definitions(imgui PUBLIC IMGUI_DEFINE_MATH_OPERATORS)
target_link_libraries(imgui PUBLIC PkgConfig::SDL2)
target_compile_options(imgui PRIVATE -w)

# ---------------------------------------------------------------------------
# Core library: data model, .mbseq parser, SysEx protocol, MIDI engine, synth
# ---------------------------------------------------------------------------
add_library(bty_core STATIC
    src/sequence.cpp
    src/protocol.cpp
    src/alsa_midi.cpp
    src/pipewire_midi.cpp
    src/mock_midi.cpp
    src/midi_engine.cpp
    src/audio_preview.cpp
)
target_include_directories(bty_core PUBLIC src)
target_link_libraries(bty_core PUBLIC PkgConfig::ALSA PkgConfig::SDL2 Threads::Threads)
if(PIPEWIRE_FOUND)
    target_compile_definitions(bty_core PRIVATE BTY_HAVE_PIPEWIRE=1)
    target_link_libraries(bty_core PUBLIC PkgConfig::PIPEWIRE)
endif()
target_compile_options(bty_core PRIVATE -Wall -Wextra -Wpedantic)

# ---------------------------------------------------------------------------
# Application
# ---------------------------------------------------------------------------
add_executable(brutality
    src/main.cpp
    src/app.cpp
    src/app_ui.cpp
    src/app_ui_center.cpp
    src/app_ui_inspector.cpp
    src/app_ui_modals.cpp
    src/ui_kit.cpp
    src/paths.cpp
)
target_include_directories(brutality PRIVATE src)
target_link_libraries(brutality PRIVATE bty_core imgui PkgConfig::SDL2 Threads::Threads)
target_compile_definitions(brutality PRIVATE
    BTY_VERSION="${PROJECT_VERSION}"
    BTY_SOURCE_ASSETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets"
)
target_compile_options(brutality PRIVATE -Wall -Wextra -Wpedantic)

# Keep assets (fonts) next to the build-tree executable and install them.
add_custom_command(TARGET brutality POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_CURRENT_SOURCE_DIR}/assets ${CMAKE_BINARY_DIR}/assets
    COMMENT "Copying fonts and assets"
)

install(TARGETS brutality RUNTIME DESTINATION bin)
install(DIRECTORY assets/ DESTINATION share/brutality/assets)
install(FILES packaging/brutality.desktop DESTINATION share/applications)
install(FILES packaging/brutality.svg DESTINATION share/icons/hicolor/scalable/apps)

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(BTY_BUILD_TESTS)
    enable_testing()
    add_executable(bty_tests tests/test_core.cpp)
    target_link_libraries(bty_tests PRIVATE bty_core)
    target_compile_options(bty_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME core COMMAND bty_tests)
endif()
