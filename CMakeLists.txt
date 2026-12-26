cmake_minimum_required(VERSION 3.20)
project(Aether VERSION 1.2.0 LANGUAGES C CXX)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
find_package(Threads REQUIRED)

option(AETHER_BUILD_EXAMPLES "Build the native C++ examples" ON)
option(AETHER_BUILD_TESTS "Build the Aether test executable" OFF)
option(AETHER_PORTABLE_RELEASE "Deprecated compatibility option; Release builds now use runtime CPU dispatch" OFF)

set(AETHER_SOURCES
    src/aether/engine.cpp
    src/aethergl/assets/assets.cpp
    src/aethergl/assets/resource_manager.cpp
    src/aethergl/core/debug.cpp
    src/aethergl/cpu/cpu_backend.c
    src/aethergl/input/input.cpp
    src/aethergl/render/draw2d.cpp
    src/aethergl/render/command_buffer.cpp
    src/aethergl/render/compute_pipeline.cpp
    src/aethergl/render/postprocess.cpp
    src/aethergl/render/rasterizer.cpp
    src/aethergl/render/render_device.cpp
    src/aethergl/render/render_graph.cpp
    src/aethergl/render/render_pipeline.cpp
    src/aethergl/render/render_queue.cpp
    src/aethergl/render/resources.cpp
    src/aethergl/scene/scene.cpp
    src/aethergl/scene/scene_serialization.cpp
    src/aethergl/shader/shader.cpp
    src/aethergl/ui/ui.cpp
    src/aethergl/window/window.cpp
    src/aethergl/window/window_x11.cpp
    src/aetheral/audio_backend.cpp
    src/aetheral/audio_stream.cpp
    src/aetheral/c_api.cpp
    src/aetheral/effects.cpp
    src/aetheral/mixer.cpp
    src/aetheral/synthesis.cpp
    src/aetheral/wav.cpp
    src/aetherfl/c_api.cpp
    src/aetherfl/physics2d.cpp
    src/aetherfl/physics3d.cpp
    src/aetherfl/sph.cpp
)

set(AETHER_HEADERS
    src/aether/engine.hpp
    src/aether/aether.hpp
    src/aether/math.hpp
    src/aethergl/aethergl.hpp
    src/aethergl/assets.hpp
    src/aethergl/debug.hpp
    src/aethergl/input.hpp
    src/aethergl/renderer.hpp
    src/aethergl/renderer_detail.hpp
    src/aethergl/render_device.hpp
    src/aethergl/render_graph.hpp
    src/aethergl/render_pipeline.hpp
    src/aethergl/render_queue.hpp
    src/aethergl/resource_manager.hpp
    src/aethergl/scene.hpp
    src/aethergl/shader.hpp
    src/aethergl/types.hpp
    src/aethergl/ui.hpp
    src/aethergl/window.hpp
    src/aethergl/assets/assets.hpp
    src/aethergl/assets/resource_manager.hpp
    src/aethergl/core/debug.hpp
    src/aethergl/core/types.hpp
    src/aethergl/input/input.hpp
    src/aethergl/render/renderer.hpp
    src/aethergl/render/renderer_detail.hpp
    src/aethergl/render/render_device.hpp
    src/aethergl/render/render_graph.hpp
    src/aethergl/render/render_pipeline.hpp
    src/aethergl/render/render_queue.hpp
    src/aethergl/render/command_buffer.hpp
    src/aethergl/render/compute_pipeline.hpp
    src/aethergl/render/resource_bindings.hpp
    src/aethergl/cpu.h
    src/aethergl/scene/scene.hpp
    src/aethergl/shader/shader.hpp
    src/aethergl/ui/ui.hpp
    src/aethergl/window/window.hpp
    src/aetherfl/c_api.h
    src/aetherfl/physics.hpp
    src/aetherfl/physics_detail.hpp
    src/aetheral/audio.hpp
    src/aetheral/audio_backend.hpp
    src/aetheral/c_api.h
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
target_compile_features(aether PRIVATE c_std_17)
target_link_libraries(aether PRIVATE Threads::Threads)
if(BUILD_SHARED_LIBS)
    target_compile_definitions(aether PRIVATE AETHER_CPU_BUILD=1 PUBLIC AETHER_CPU_SHARED=1)
endif()

set(AETHER_CPU_AVX2_SOURCE src/aethergl/cpu/cpu_backend_avx2.c)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64|i.86)$" OR
   (MSVC AND CMAKE_GENERATOR_PLATFORM MATCHES "^(Win32|x64)$"))
  if(MSVC OR CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_sources(aether PRIVATE ${AETHER_CPU_AVX2_SOURCE})
    target_compile_definitions(aether PRIVATE AETHER_CPU_AVX2_OBJECT=1)
    if(MSVC)
        set_source_files_properties(${AETHER_CPU_AVX2_SOURCE} PROPERTIES COMPILE_OPTIONS "/arch:AVX2")
    else()
        set_source_files_properties(${AETHER_CPU_AVX2_SOURCE} PROPERTIES COMPILE_OPTIONS "-mavx2")
    endif()
  else()
    message(STATUS "Compiler does not support the AVX2 C backend; using the scalar backend")
  endif()
endif()

if(AETHER_PORTABLE_RELEASE)
    message(STATUS "AETHER_PORTABLE_RELEASE is deprecated; Release builds now always use runtime CPU dispatch")
endif()

if(CMAKE_DL_LIBS)
    target_link_libraries(aether PRIVATE ${CMAKE_DL_LIBS})
endif()

if(MSVC)
    target_compile_options(aether PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:/W4;/permissive-;/EHsc;/FS>")
    target_compile_options(aether PRIVATE "$<$<COMPILE_LANGUAGE:C>:/W4;/FS>")
    target_compile_options(aether PRIVATE $<$<CONFIG:Release>:/O2>)
    # CMake's automatic Windows symbol export scanner cannot inspect LTCG objects.
    if(NOT BUILD_SHARED_LIBS)
        set_property(TARGET aether PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
        target_link_options(aether INTERFACE $<$<CONFIG:Release>:/LTCG>)
    endif()
else()
    target_compile_options(aether PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(aether PRIVATE $<$<CONFIG:Release>:-O3>)
    include(CheckIPOSupported)
    check_ipo_supported(RESULT AETHER_IPO_SUPPORTED OUTPUT AETHER_IPO_ERROR LANGUAGES CXX)
    if(AETHER_IPO_SUPPORTED)
        set_property(TARGET aether PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
        target_link_options(aether INTERFACE $<$<CONFIG:Release>:-flto>)
    else()
        message(STATUS "Release LTO is unavailable: ${AETHER_IPO_ERROR}")
    endif()
endif()

if(WIN32)
    target_link_libraries(aether PUBLIC user32 gdi32 winmm ole32 windowscodecs)
endif()

function(aether_add_plugin target_name)
    add_library(${target_name} MODULE ${ARGN})
    target_link_libraries(${target_name} PRIVATE Aether::Aether)
    set_target_properties(${target_name} PROPERTIES PREFIX "")
    set_property(TARGET ${target_name} PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
endfunction()

set(AETHER_CONFIG_NEEDS_ALSA FALSE)
set(AETHER_CONFIG_NEEDS_X11 FALSE)
set(AETHER_CONFIG_NEEDS_PNG FALSE)
set(AETHER_CONFIG_NEEDS_JPEG FALSE)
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
        if(NOT BUILD_SHARED_LIBS)
            set(AETHER_CONFIG_NEEDS_ALSA TRUE)
        endif()
    else()
        message(STATUS "ALSA development files were not found; offline audio remains available, native playback will be disabled")
    endif()

    find_package(X11 QUIET)
    if(X11_FOUND)
        target_include_directories(aether PRIVATE ${X11_INCLUDE_DIR})
        target_link_libraries(aether PRIVATE X11::X11)
        target_compile_definitions(aether PRIVATE AETHERGL_HAS_X11=1)
        if(NOT BUILD_SHARED_LIBS)
            set(AETHER_CONFIG_NEEDS_X11 TRUE)
        endif()
    else()
        message(STATUS "X11 development files were not found; Linux native windows will be disabled")
    endif()

    find_package(PNG QUIET)
    if(PNG_FOUND)
        target_link_libraries(aether PRIVATE PNG::PNG)
        target_compile_definitions(aether PRIVATE AETHERGL_HAS_PNG=1)
        if(NOT BUILD_SHARED_LIBS)
            set(AETHER_CONFIG_NEEDS_PNG TRUE)
        endif()
    else()
        message(STATUS "libpng development files were not found; Linux PNG loading will be disabled")
    endif()

    find_package(JPEG QUIET)
    if(JPEG_FOUND)
        target_link_libraries(aether PRIVATE JPEG::JPEG)
        target_compile_definitions(aether PRIVATE AETHERGL_HAS_JPEG=1)
        if(NOT BUILD_SHARED_LIBS)
            set(AETHER_CONFIG_NEEDS_JPEG TRUE)
        endif()
    else()
        message(STATUS "libjpeg development files were not found; Linux JPEG loading will be disabled")
    endif()
endif()

if(AETHER_BUILD_EXAMPLES)
    add_executable(aether_demo examples/aether_demo.cpp)
    target_link_libraries(aether_demo PRIVATE Aether::Aether)

    add_executable(aether_engine_demo examples/aether_engine_demo.cpp)
    target_link_libraries(aether_engine_demo PRIVATE Aether::Aether)

    aether_add_plugin(aether_clock_plugin examples/aether_clock_plugin.cpp)

    add_executable(aether_2d_demo examples/aether_2d_demo.cpp)
    target_link_libraries(aether_2d_demo PRIVATE Aether::Aether)

    add_executable(aether_3d_demo examples/aether_3d_demo.cpp)
    target_link_libraries(aether_3d_demo PRIVATE Aether::Aether)
    set(AETHER_3D_DEMO_OUTPUT "${CMAKE_BINARY_DIR}/bin")
    set_target_properties(aether_3d_demo PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${AETHER_3D_DEMO_OUTPUT}"
        RUNTIME_OUTPUT_DIRECTORY_DEBUG "${AETHER_3D_DEMO_OUTPUT}"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${AETHER_3D_DEMO_OUTPUT}"
        RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${AETHER_3D_DEMO_OUTPUT}"
        RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${AETHER_3D_DEMO_OUTPUT}"
    )

    add_executable(aether_benchmark_demo examples/aether_benchmark_demo.cpp)
    target_link_libraries(aether_benchmark_demo PRIVATE Aether::Aether)

    add_executable(aether_window_demo examples/window_demo.cpp)
    target_link_libraries(aether_window_demo PRIVATE Aether::Aether)
endif()

if(AETHER_BUILD_TESTS)
    enable_testing()
    add_executable(aether_core_tests tests/core_tests.cpp)
    target_link_libraries(aether_core_tests PRIVATE Aether::Aether)
    add_test(NAME aether_core_tests COMMAND aether_core_tests)

    add_executable(aether_cpu_c_tests tests/cpu_backend_c_tests.c)
    target_link_libraries(aether_cpu_c_tests PRIVATE Aether::Aether)
    target_compile_features(aether_cpu_c_tests PRIVATE c_std_17)
    add_test(NAME aether_cpu_c_tests COMMAND aether_cpu_c_tests)

    add_executable(aetheral_c_tests tests/aetheral_c_tests.c)
    target_link_libraries(aetheral_c_tests PRIVATE Aether::Aether)
    target_compile_features(aetheral_c_tests PRIVATE c_std_17)
    add_test(NAME aetheral_c_tests COMMAND aetheral_c_tests)

    add_executable(aetherfl_c_tests tests/aetherfl_c_tests.c)
    target_link_libraries(aetherfl_c_tests PRIVATE Aether::Aether)
    target_compile_features(aetherfl_c_tests PRIVATE c_std_17)
    add_test(NAME aetherfl_c_tests COMMAND aetherfl_c_tests)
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
    PATTERN "__pycache__" EXCLUDE
)
install(FILES
    src/aethergl/cpu.h
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/aethergl
)
install(FILES
    src/aetheral/c_api.h
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/aetheral
)
install(FILES
    src/aetherfl/c_api.h
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/aetherfl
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
