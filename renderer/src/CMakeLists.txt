# RTG renderer: Arma 3 extension DLL (level 1). Windows x64 only.
# Visual Studio 2022:  cmake -S . -B build -G "Visual Studio 17 2022" -A x64 && cmake --build build --config Release
# Linux compile check:  see docs/BUILD.md (clang-cl + xwin).
cmake_minimum_required(VERSION 3.24)
project(rtg_renderer LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")  # static CRT: no VC++ redistributable needed

include(FetchContent)
set(FETCHCONTENT_QUIET ON)

# Third-party code. Licences: MinHook BSD-2-Clause, D3D12MA MIT, meshoptimizer MIT, Agility SDK Microsoft (redistributable runtime).
FetchContent_Declare(minhook
    URL https://github.com/TsudaKageyu/minhook/archive/refs/tags/v1.3.4.tar.gz)
FetchContent_Declare(d3d12ma
    URL https://github.com/GPUOpen-LibrariesAndSDKs/D3D12MemoryAllocator/archive/refs/tags/v3.0.1.tar.gz)
FetchContent_Declare(meshoptimizer
    URL https://github.com/zeux/meshoptimizer/archive/refs/tags/v0.22.tar.gz)
FetchContent_Declare(agility
    URL https://www.nuget.org/api/v2/package/Microsoft.Direct3D.D3D12/1.615.1
    DOWNLOAD_NAME agility.zip)
FetchContent_MakeAvailable(minhook meshoptimizer agility)
FetchContent_GetProperties(d3d12ma)
if(NOT d3d12ma_POPULATED)
    FetchContent_Populate(d3d12ma)
endif()

add_library(d3d12ma STATIC ${d3d12ma_SOURCE_DIR}/src/D3D12MemAlloc.cpp)
target_include_directories(d3d12ma PUBLIC ${d3d12ma_SOURCE_DIR}/include ${agility_SOURCE_DIR}/build/native/include)

file(GLOB_RECURSE RTG_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/core/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/ext/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/hook/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/probe/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/capture/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/d3d12/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/world/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/assets/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/render/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/viewmodes/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/cutover/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/safety/*.cpp)

# Arma loads <name>_x64.dll for callExtension "<name>".
add_library(rtg_renderer SHARED ${RTG_SOURCES})
set_target_properties(rtg_renderer PROPERTIES OUTPUT_NAME rtg_renderer_x64)
target_include_directories(rtg_renderer PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${agility_SOURCE_DIR}/build/native/include)
target_compile_definitions(rtg_renderer PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
target_link_libraries(rtg_renderer PRIVATE minhook d3d12ma meshoptimizer d3d11 d3d12 dxgi dxguid d3dcompiler user32)
if(MSVC)
    target_compile_options(rtg_renderer PRIVATE /W4 /permissive- /utf-8)
endif()

# Shaders: HLSL in shaders/, compiled to DXIL (SM 6.6) with dxc into the output folder.
find_program(DXC dxc HINTS ${RTG_DXC_DIR})
file(GLOB RTG_HLSL CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.hlsl)
set(RTG_SHADER_OUTPUTS)
foreach(src ${RTG_HLSL})
    get_filename_component(name ${src} NAME_WE)
    # File name suffix sets the stage: *_cs, *_vs, *_ps, *_ms, *_as.
    string(REGEX MATCH "_(cs|vs|ps|ms|as)$" stage_suffix ${name})
    if(NOT stage_suffix OR NOT DXC)
        continue()
    endif()
    string(SUBSTRING ${stage_suffix} 1 2 stage)
    set(out ${CMAKE_BINARY_DIR}/shaders/${name}.cso)
    add_custom_command(OUTPUT ${out}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_BINARY_DIR}/shaders
        COMMAND ${DXC} -T ${stage}_6_6 -E main -HV 2021 -O3 -Fo ${out} ${src}
        DEPENDS ${src} ${CMAKE_CURRENT_SOURCE_DIR}/shaders/common.hlsli
        COMMENT "dxc ${name}")
    list(APPEND RTG_SHADER_OUTPUTS ${out})
endforeach()
add_custom_target(rtg_shaders ALL DEPENDS ${RTG_SHADER_OUTPUTS})
add_dependencies(rtg_renderer rtg_shaders)
