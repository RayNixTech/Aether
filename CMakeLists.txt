cmake_minimum_required(VERSION 3.20)
project(Aether VERSION 1.0.0 LANGUAGES CXX)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

option(AETHER_BUILD_EXAMPLES "Build the native C++ examples" ON)

set(AETHER_SOURCES
    src/aethergl/assets.cpp
    src/aethergl/debug.cpp
    src/aethergl/draw2d.cpp
    src/aethergl/postprocess.cpp
    src/aethergl/rasterizer.cpp
    src/aethergl/render_device.cpp
    src/aethergl/render_pipeline.cpp
    src/aethergl/render_queue.cpp
    src/aethergl/resource_manager.cpp
    src/aethergl/resources.cpp
    src/aethergl/scene.cpp
    src/aethergl/shader.cpp
    src/aethergl/ui.cpp
    src/aethergl/window.cpp
    src/aetheral/audio_backend.cpp
    src/aetheral/effects.cpp
    src/aetheral/mixer.cpp
    src/aetheral/synthesis.cpp
    src/aetheral/wav.cpp
    src/aetherfl/physics2d.cpp
    src/aetherfl/physics3d.cpp
    src/aetherfl/sph.cpp
)

set(AETHER_HEADERS
    src/aether/aether.hpp
    src/aether/math.hpp
    src/aethergl/aethergl.hpp
    src/aethergl/assets.hpp
    src/aethergl/debug.hpp
    src/aethergl/renderer.hpp
    src/aethergl/renderer_detail.hpp
    src/aethergl/render_device.hpp
    src/aethergl/render_pipeline.hpp
    src/aethergl/render_queue.hpp
    src/aethergl/resource_manager.hpp
    src/aethergl/scene.hpp
    src/aethergl/shader.hpp
    src/aethergl/types.hpp
    src/aethergl/ui.hpp
    src/aethergl/window.hpp
    src/aetherfl/physics.hpp
    src/aetherfl/physics_detail.hpp
    src/aetheral/audio.hpp
    src/aetheral/audio_backend.hpp
    src/aetheral/dsp_detail.hpp
)

# BUILD_SHARED_LIBS controls whether this creates a static or shared library.
add_library(aether ${AETHER_SOURCES} ${AETHER_HEADERS})
add_library(Aether::Aether ALIAS aether)
add_library(aether_engine ALIAS aether) # Compatibility with the previous CMake target name.
set_target_properties(aether PROPERTIES
    EXPORT_NAME Aether
    WINDOWS_EXPORT_ALL_SYMBOLS ON
)
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}/src" PREFIX "Source Files"
    FILES ${AETHER_SOURCES} ${AETHER_HEADERS})

target_include_directories(aether PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_compile_features(aether PUBLIC cxx_std_20)

if(MSVC)
    target_compile_options(aether PRIVATE /W4 /permissive- /EHsc)
else()
    target_compile_options(aether PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(WIN32)
    target_link_libraries(aether PUBLIC user32 gdi32 winmm ole32 windowscodecs)
endif()

set(AETHER_CONFIG_NEEDS_ALSA FALSE)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(ALSA QUIET)
    if(ALSA_FOUND)
        target_include_directories(aether PRIVATE ${ALSA_INCLUDE_DIRS})
        if(TARGET ALSA::ALSA)
            target_link_libraries(aether PRIVATE ALSA::ALSA)
        else()
            target_link_libraries(aether PRIVATE ${ALSA_LIBRARIES})
        endif()
        target_compile_definitions(aether PRIVATE AETHERAL_HAS_ALSA=1)
        set(AETHER_CONFIG_NEEDS_ALSA TRUE)
    else()
        message(STATUS "ALSA development files were not found; offline audio remains available, native playback will be disabled")
    endif()
endif()

if(AETHER_BUILD_EXAMPLES)
    add_executable(aether_demo examples/aether_demo.cpp)
    target_link_libraries(aether_demo PRIVATE Aether::Aether)

    add_executable(aether_2d_demo examples/aether_2d_demo.cpp)
    target_link_libraries(aether_2d_demo PRIVATE Aether::Aether)

    add_executable(aether_3d_demo examples/aether_3d_demo.cpp)
    target_link_libraries(aether_3d_demo PRIVATE Aether::Aether)

    add_executable(aether_benchmark_demo examples/aether_benchmark_demo.cpp)
    target_link_libraries(aether_benchmark_demo PRIVATE Aether::Aether)

    add_executable(aether_window_demo examples/window_demo.cpp)
    target_link_libraries(aether_window_demo PRIVATE Aether::Aether)
endif()

install(TARGETS aether
    EXPORT AetherTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)

# Keep implementation-only headers out of the installed public include tree.
install(DIRECTORY src/
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    FILES_MATCHING PATTERN "*.hpp"
    PATTERN "*_detail.hpp" EXCLUDE
    PATTERN "audio_backend.hpp" EXCLUDE
    PATTERN "dsp_detail.hpp" EXCLUDE
)

install(EXPORT AetherTargets
    FILE AetherTargets.cmake
    NAMESPACE Aether::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/Aether
)

configure_package_config_file(
    cmake/AetherConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/AetherConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/Aether
)
write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/AetherConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion
)
install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/AetherConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/AetherConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/Aether
)
