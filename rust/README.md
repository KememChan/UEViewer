# UEViewer GPUI (Rust) frontend

This directory contains the Rust/GPUI migration of the UEViewer UI.

## Toolchain

- Windows 10/11 x64
- Visual Studio 2022 Build Tools with the Desktop C++ workload and Windows SDK
- CMake on PATH (the Build Tools copy is under
  ...\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin)
- Rust nightly pinned by rust-toolchain.toml (nightly-2026-12-06).
  GPUI Kit 0.13 currently needs a nightly compiler for one of its macro
  dependencies.

Run cargo from a shell where vcvars64.bat has been applied, or build through
the command in "Build" below.

## Layout

- crates/umodel-gpui — GPUI Kit desktop application.
- crates/umodel-viewport — wgpu offscreen viewport renderer.
- crates/umodel-core-sys — Rust bindings for the C ABI in Core/UModelCApi.h.

## Build the C++ core

The Rust frontend links Core/umodel_core.lib. Regenerate and build it from the
repository root:

    # From a Developer PowerShell/command prompt with MSVC in PATH:
    cd Core
    ../Tools/genmake umodel_core.project TARGET=vc-win64 VC_VER=2022 > ../obj/umodel_core-vc-win64.mak
    jom -nologo -f ../obj/umodel_core-vc-win64.mak

umodel_core.lib is headless: it has no SDL, ImGui, or OpenGL dependencies.

## Build the Rust frontend

    cmd /c "call ""C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"" >nul && set PATH=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%PATH% && cd rust && cargo build -p umodel-gpui"

The Rust build uses the static MSVC CRT (target-feature=+crt-static) to match
the C++ core library.

## Run

The frontend needs oo2core_9_win64.dll next to the executable (or in the
current directory). Copy it from the repository root after building:

    Copy-Item oo2core_9_win64.dll rust\target\debug\

Then run:

    rust\target\debug\umodel-gpui.exe

The first prototype loads this default asset:

- game directory: C:\Program Files\Wuthering Waves\Wuthering Waves Game\Client\Content\Paks
- package: R2T1LiliMd10011

Override them with:

    $env:UMODEL_GAME_PATH = 'C:\...\Client\Content\Paks'
    $env:UMODEL_PACKAGE = 'R2T1LiliMd10011'
    rust\target\debug\umodel-gpui.exe

## Current status

- GPUI Kit shell with a package search/list, object list, and a wgpu-rendered
  mesh viewport (CPU readback path).
- C ABI exposes game scan, package search/load, object enumeration, and mesh
  position/normal/UV/index extraction.
- Next: true zero-copy GPUI interop, settings, materials, animations, export
  dialogs, and full parity with the ImGui frontend.