# Unreal 68k

Unreal (Unreal Engine 1) for AmigaOS 3.x on 68k, with two hardware renderers:

| Executable | Renderer | Hardware |
|---|---|---|
| `Unreal-OGLES2` | OpenGL ES 2 through `ogles2.library` | PiStorm with V3D GPU (fastest) |
| `Unreal-MiniGL` | MiniGL (fixed function) | PiStorm3D, Classic; WinUAE with QuarkTex |

Current version: **1.6**. Releases are `.lha` packages (full and update); see
`README.Amiga` inside the package for installation, configuration and the
full change log.

## Requirements

- AmigaOS 3.x, a 68060-compatible CPU with FPU (e.g. a PiStorm with Emu68), RTG, AHI.
- `Unreal-OGLES2`: `ogles2.library` 1.3.x on a PiStorm with V3D GPU, on a 32-bit RTG screen.
- `Unreal-MiniGL`: MiniGL.library v29.1 (PiStorm3D/Classic) or WinUAE with QuarkTex.
- Game data from the Unreal S3 OEM v219 disc or the retail v200 release.
  The package includes `Download-and-Install`, which fetches and mounts the
  v219 ISO and installs the data. Unreal Gold, Unreal Tournament and the
  224/226/227 patches are not supported.

## Performance

`Unreal-OGLES2`, 2000-frame timedemo at 1280x720 on an A1200 with
PiStorm32-lite and CM4 (measured by tinic): 1.5.3 39.1 fps, 1.6 56.9 fps.

## What the port changes

- Native Amiga window, input, and sound/music through AHI; no SDL.
- `NMiniGLDrv`: MiniGL renderer with brightness scaling, texture and filter caches.
- `NOpenGLESDrv`: the GLES2 renderer adapted to `ogles2.library`, with
  precompiled shaders (`System/shaders`), its own `Unreal-OGLES2.ini`,
  anisotropic filtering, 4x MSAA, and (1.6) no CPU/GPU synchronisation
  per frame.
- Widescreen field of view (AutoFOV), an Advanced Graphics menu
  (FOV, anisotropy, antialiasing), a startup splash screen.
- 68k fixes: big-endian structure layouts (e.g. ice/glass textures), C++
  exception handling, missing editor packages, key mapping, crash handling
  that exits cleanly instead of taking the system down.

## Building

The Amiga build is a cross build from Linux/WSL with CMake and Ninja:

- Toolchain: amiga-gcc (bebbo) 6.5 for the release executables; GCC 16
  builds also work.
- CMake toolchain file: `Source/cmake/AmigaOS68k.cmake`.
- Main options: `-DAMIGA_TOOLCHAIN_ROOT=<toolchain> -DAMIGA_CPU=68060
  -DAMIGA_HARD_FLOAT=ON -DAMIGA_GL_BACKEND=MiniGL -DUE_AMIGA_NO_SDL=ON
  -DBUILD_IPDRV=OFF -DAMIGA_USE_OPENAL=OFF -DCMAKE_BUILD_TYPE=Release`.
- MiniGL: `-DAMIGA_SHARED_MINIGL_ROOT=<MiniGL v29.1 SDK>`.
- OGLES2: additionally `-DUE_AMIGA_OGLES2=ON -DAMIGA_OGLES2_SDK=<ogles2 SDK 1.3>`.
- Release flags: `-m68060 -mhard-float -O3 -ffast-math -fomit-frame-pointer
  -DUE_RELEASE_PACKAGE -DUE_DISABLE_RENDER_TIMING`.

The MiniGL and ogles2 SDKs are not part of this repository.

## Credits

- Amiga 68k port, MiniGL and OGLES2 renderers: arczi84.
- CPU/GPU overlap on ogles2 (1.6): tinic.
- Based on the UE1 source port by fgsfds and BSzili (SDL2, GLES2 and
  OpenGL drivers, GCC support) and earlier UE1 port work by Northfear and
  BeWorld.

## Note

Unreal Engine, Unreal and any related trademarks or copyrights are owned by
Epic Games. This repository is not affiliated with or endorsed by Epic Games.
It is based on the v200 source available elsewhere on the Internet, with
assets and third-party proprietary libraries removed. Do not use for
commercial purposes.
