# Building and installing the renderer

## Windows (Visual Studio 2022)

Needs Visual Studio 2022 with "Desktop development with C++", CMake 3.24 or newer, and `dxc.exe`
(Windows SDK 10.0.22621 or newer has it in `C:\Program Files (x86)\Windows Kits\10\bin\<version>\x64`).

```
cmake -S renderer/src -B build -G "Visual Studio 17 2022" -A x64 -DRTG_DXC_DIR="C:/Program Files (x86)/Windows Kits/10/bin/10.0.22621.0/x64"
cmake --build build --config Release
```

The build downloads MinHook, D3D12 Memory Allocator, meshoptimizer and the Agility SDK at pinned
versions and checks their hashes. `build/Release/` then holds everything the mod needs:

```
rtg_renderer_x64.dll
shaders/*.cso
D3D12/D3D12Core.dll
supported_versions.txt
THIRD_PARTY_NOTICES.md
```

## Linux compile check

Only checks that the code compiles and links; the result is not for members.

```
xwin --accept-license --arch x86_64 splat --output /opt/xwin
cmake -S renderer/src -B build-xwin -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/clang-cl-xwin.cmake -DCMAKE_BUILD_TYPE=Release -DRTG_DXC_DIR=/opt/dxc/bin
ninja -C build-xwin
```

## Installing on a tester's PC

1. Pack `renderer/addon/rtg_renderer` with Addon Builder into `@rtgRenderer\addons` (see `addon/README.md`).
2. Copy the contents of `build/Release/` into `@rtgRenderer\` (the DLL sits in the mod's root folder).
3. Add the game version to `supported_versions.txt` as `probe` (package 2) or `full` (after Gate 2).
   An empty list keeps the mod off.
4. Start Arma **without BattlEye**. The mod refuses to run if BattlEye is loaded or the game was started
   through BattlEye's launcher. Unload the mod before joining any BattlEye server.

Logs, settings and caches go to `<Arma profile folder>\rtg_renderer\`.
