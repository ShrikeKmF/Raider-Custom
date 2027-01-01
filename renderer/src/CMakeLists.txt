# RTG renderer: Arma 3 extension DLL (level 1). Windows x64 only.
# Visual Studio 2022:  cmake -S . -B build -G "Visual Studio 17 2022" -A x64 && cmake --build build --config Release
# Linux compile check:  see docs/BUILD.md (clang-cl + xwin).
cmake_minimum_required(VERSION 3.24)
project(rtg_renderer LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")  # static CRT: no VC++ redistributable needed

# Third-party CMake files are older than ours: build them with our runtime-library choice (static CRT).
set(CMAKE_POLICY_DEFAULT_CMP0091 NEW)

include(FetchContent)
set(FETCHCONTENT_QUIET ON)

# Third-party code. Licences: MinHook BSD-2-Clause, D3D12MA MIT, meshoptimizer MIT, Agility SDK Microsoft (redistributable runtime).
# Versions and archive hashes are pinned: this code runs inside other people's game.
FetchContent_Declare(minhook
    URL https://github.com/TsudaKageyu/minhook/archive/refs/tags/v1.3.4.tar.gz
    URL_HASH SHA256=1aebeae4ca898330c507860acc2fca2eb335fe446a3a2b8444c3bf8b2660a14e)
FetchContent_Declare(d3d12ma
    URL https://github.com/GPUOpen-LibrariesAndSDKs/D3D12MemoryAllocator/archive/refs/tags/v3.0.1.tar.gz
    URL_HASH SHA256=5182c59068e31183490f5c28b7257e6d46bdeb91c215eb54eb88b2ed4683f4a2
    SOURCE_SUBDIR no_cmake_build)   # sources only; built below
FetchContent_Declare(meshoptimizer
    URL https://github.com/zeux/meshoptimizer/archive/refs/tags/v0.22.tar.gz
    URL_HASH SHA256=e296cf0685b6421f84bd8a44d0a3cca82a219500f11c793dfbb6087ec86bb1a3)
FetchContent_Declare(agility
    URL https://www.nuget.org/api/v2/package/Microsoft.Direct3D.D3D12/1.615.1
    URL_HASH SHA256=20b67ae94eda93b9e1712362647d4c7b7d3b2d9150fded15950294d81611f17d
    DOWNLOAD_NAME agility.zip)
FetchContent_MakeAvailable(minhook d3d12ma meshoptimizer agility)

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
find_program(DXC dxc HINTS ${RTG_DXC_DIR} REQUIRED)   # without shaders the renderer cannot start
file(GLOB RTG_HLSL CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.hlsl)
set(RTG_SHADER_OUTPUTS)
foreach(src ${RTG_HLSL})
    get_filename_component(name ${src} NAME_WE)
    # File name suffix sets the stage: *_cs, *_vs, *_ps, *_ms, *_as.
    string(REGEX MATCH "_(cs|vs|ps|ms|as)$" stage_suffix ${name})
    if(NOT stage_suffix)
        continue()
    endif()
    string(SUBSTRING ${stage_suffix} 1 2 stage)
    set(out ${CMAKE_BINARY_DIR}/shaders/${name}.cso)
    add_custom_command(OUTPUT ${out}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_BINARY_DIR}/shaders
        COMMAND ${DXC} -T ${stage}_6_6 -E main -HV 2021 -O3 -Fo ${out} ${src}
        DEPENDS ${src} ${CMAKE_CURRENT_SOURCE_DIR}/shaders/common.hlsli
            ${CMAKE_CURRENT_SOURCE_DIR}/shaders/smaa.hlsli
            ${CMAKE_CURRENT_SOURCE_DIR}/shaders/third_party/smaa/SMAA.hlsl
        COMMENT "dxc ${name}")
    list(APPEND RTG_SHADER_OUTPUTS ${out})
endforeach()
add_custom_target(rtg_shaders ALL DEPENDS ${RTG_SHADER_OUTPUTS})
add_dependencies(rtg_renderer rtg_shaders)

# Everything the DLL looks for next to itself: shaders\, D3D12\D3D12Core.dll, supported_versions.txt, notices.
add_custom_command(TARGET rtg_renderer POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_BINARY_DIR}/shaders $<TARGET_FILE_DIR:rtg_renderer>/shaders
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:rtg_renderer>/D3D12
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${agility_SOURCE_DIR}/build/native/bin/x64/D3D12Core.dll $<TARGET_FILE_DIR:rtg_renderer>/D3D12/
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_CURRENT_SOURCE_DIR}/safety/supported_versions.txt $<TARGET_FILE_DIR:rtg_renderer>/
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_CURRENT_SOURCE_DIR}/../THIRD_PARTY_NOTICES.md $<TARGET_FILE_DIR:rtg_renderer>/
    COMMENT "Copying runtime files next to rtg_renderer_x64.dll")
