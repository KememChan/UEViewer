# UEViewer GPUI (Rust) frontend

This directory contains the Rust/GPUI migration of the UEViewer UI.

## Toolchain

- Windows 10/11 x64
- Visual Studio 2022 Build Tools with the Desktop C++ workload and Windows SDK
- CMake on PATH (the Build Tools copy is under
  ...\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin)
- Perl and jom (the core build script looks in C:\BuildTools\bin first)
- Rust nightly pinned by rust-toolchain.toml (nightly-2026-12-06).
  GPUI Kit 0.13 currently needs a nightly compiler for one of its macro
  dependencies.

## Layout

- crates/umodel-gpui - GPUI Kit desktop application.
- crates/umodel-viewport - wgpu offscreen viewport renderer.
- crates/umodel-core-sys - Rust bindings for the C ABI in Core/UModelCApi.h.

## Fast build loop

Use the PowerShell helper. It imports the MSVC environment into the
PowerShell process (so the script works from any shell), builds the Rust
frontend, and copies oo2core_9_win64.dll next to the executable.

    .\rust\build.ps1              # Rust only (incremental is ~4 s)
    .\rust\build.ps1 -Core        # also regenerate/build Core/umodel_core.lib
    .\rust\build.ps1 -Run         # build then start the app
    .\rust\run.ps1                # build + run
    .\rust\run.ps1 -Core          # rebuild the C++ core too, then run

The Rust build uses:

- rust-lld (ships with the toolchain) instead of link.exe, which links the
  67 MB debug binary much faster.
- debug = 1 for workspace crates and no debug info for dependencies, which
  keeps the PDB small and cuts compile/link time.
- the static MSVC CRT (target-feature=+crt-static) to match the C++ core.

## Build the C++ core manually

    cd Core
    perl ..\Tools\genmake umodel_core.project TARGET=vc-win64 VC_VER=2022 > ..\obj\umodel_core-vc-win64.mak
    jom -nologo -f ..\obj\umodel_core-vc-win64.mak

umodel_core.lib is headless: it has no SDL, ImGui, or OpenGL dependencies.

## Run

The frontend needs oo2core_9_win64.dll next to the executable (or in the
current directory). build.ps1 copies it automatically from the repository root.

    rust\target\debug\umodel-gpui.exe

The app opens its window immediately and scans/loads in the background, so the
UI stays responsive instead of freezing for 30-60 seconds before appearing.

Default asset:

- game directory: C:\Program Files\Wuthering Waves\Wuthering Waves Game\Client\Content
- package: R2T1LiliMd10011

Point the scanner at `Client\Content` (not `Client\Content\Paks`) so the
base `Paks` set and the sibling `SD`/`UHD` texture sets are mounted together.
Wuthering Waves keeps character textures in `Client\Content\SD`; scanning
only `Paks` misses them. Passing a `...\Paks` path is widened to its
`Content` parent automatically.

Override them with:

    $env:UMODEL_GAME_PATH = 'C:\...\Client\Content'
    $env:UMODEL_PACKAGE = 'R2T1LiliMd10011'
    $env:UMODEL_SEARCH = 'R2T1Lili'   # initial package search
    rust\target\debug\umodel-gpui.exe

## Current status

- Dark Fluent-style GPUI shell (inspired by rustyfiles): ember accent, rounded
  cards, translucent surfaces, accent selection pills, and a framed viewport.
- GPUI Kit shell with a package search/list, object list, and a wgpu-rendered
  mesh viewport presented through a native zero-readback overlay swapchain
  (CPU readback is only a fallback).
- Startup loading and package loads run on a background thread; the window
  stays interactive while the game is scanned or a package is loaded.
- Performance: the Objects, Skeleton and Animation lists are virtualized with
  GPUI's `uniform_list`, so only visible rows are laid out. The 3D overlay
  presents independently of GPUI's UI rebuild, camera drags render without
  rebuilding the panel, and the animation timeline refreshes the panel at
  ~11 Hz while the 3D runs at display rate. The overlay swapchain uses
  Mailbox/Immediate presentation so presenting never blocks the UI thread.
- Settings lets you edit the game root, default package, and package search
  without environment variables. Apply re-scans and reloads in the background.
- C ABI exposes game scan, package search/load, object enumeration, mesh
  position/normal/UV/index extraction, bone influences, skeletons, mesh
  sections, material info, and diffuse texture decoding (RGBA8).
- The viewport draws one textured sub-draw per mesh section. Diffuse textures
  are decoded from the mounted pak sets (RGBA8) and sampled per section; the
  Lili test mesh resolves all 8 material textures (512x512 body/hair/cloth,
  256x256 face/eye). Sections whose texture cannot be resolved stay on a
  neutral fallback material.
- The Materials panel lists each mesh section's material class and detected
  diffuse texture, which makes unresolved texture references easy to spot.
  Color/Grey switches untextured sections to stable per-material colors.
- Camera controls: left-drag to orbit, right-drag to pan, scroll to zoom.
  Reset Cam re-frames the mesh; Rotate does a fixed turntable step.
- Viewport overlays: a subtle ground grid (accent axis lines) and a GPU
  wireframe pass (`POLYGON_MODE_LINE`, skinned, so it follows the pose).
  `Wire` and `Grid` toggles float at the top-right of the viewport.
- Click a joint in the viewport to select that bone (nearest projected joint);
  the Skeleton list stays available for precise selection.
- GPU linear-blend skinning is active. The Skeleton panel lists the mesh's
  bones; select one and use Rotate Bone (20 degrees per press) or Reset Pose.
  Show/Hide toggles a skeleton line overlay, and LOD cycles the mesh LODs
  (the Lili test mesh has 367 bones and 5 LODs).
- Animation: after a skeletal mesh loads, the app loads the character's
  full-body `AnimSequence4` clips from `CommonAnim`/`Body` (Lili: 43
  non-additive sequences including idle, attacks, skills) plus the additive
  ribbon/hair layers under `RibbonAnim`. Tracks are matched to mesh bones by
  name, non-additive clips are used as absolute local poses, and locational
  root motion is stripped so the character animates in place. The Animation
  panel lists the full-body clips with durations, supports selection,
  Play/Pause, ±1s seek, a 0.5x/1x/1.5x/2x speed cycle, a progress bar, and
  Reset. Playback is frame-synced via `Window::on_next_frame`. Selecting a
  clip frames the camera to that pose so attacks stay visible, and Reset Cam
  re-frames the current pose. Additive-only ribbon clips are not listed on
  their own because they need a base pose.
- Morph targets are wired up. Click a `MorphTarget` entry in the object
  list to toggle it; active entries are highlighted and their vertex deltas are
  summed. Clear Morph restores the base mesh.
- Export writes the selected mesh through the existing C++ exporters.
  The format is configured in Settings (or `UMODEL_EXPORT_FORMAT`):
  `uemodel`, `gltf`, `psk`, or `md5`.
- Next: a directory picker for export and full parity with the ImGui
  frontend.

## Package discovery

A small diagnostic example prints package names matching a pattern:

    cargo build -p umodel-core-sys --example find
    Copy-Item keys.json rust\target\debug\examples\
    .\rust\target\debug\examples\find.exe "R2T1Lili"

Set `UMODEL_GAME_PATH` and `UMODEL_GAME` (the numeric game id) to scan a
different game.

## Known limitations

- Texture packages in Wuthering Waves live in the separate `SD` (and optional
  `UHD`) pak sets next to `Paks`. Scan `Client\Content` to mount them; if only
  `Paks` is scanned, materials fall back to the neutral grey section colors.
- Zero-copy presentation is implemented with a native GPU overlay
  swapchain: the viewport's wgpu device renders and presents directly into a
  click-through popup window owned by the GPUI window, so there is no CPU
  readback and no `RenderImage` re-upload. The overlay is inset inside the
  viewport card so GPUI-drawn badges/toggles/hint stay visible, hides while
  the Settings sheet is open, and falls back to the CPU readback path if the
  surface cannot be created.
  True shared-texture compositing inside GPUI's own swapchain is still not
  exposed: `gpui-pre`/the Windows backend is D3D11 while the viewport is
  wgpu/DX12, and there is no public cross-device texture import. The overlay
  removes the readback/upload cost without sharing GPUI's device.
- The standard `AnimSequence4` assets WuWa ships are additive
  ribbon/secondary-motion overlays. They load, sample and play, and drive the
  rig, but standalone playback is approximate because the additive base pose
  (the primary body animation) is provided by the game's custom animation
  system, not by these packages.

## Export

Select a mesh in the object list, then press Export. A native folder picker
chooses the destination (set `UMODEL_EXPORT_DIR` to skip the picker). Files use
the package path from the game:

    exported/Game/Aki/Character/.../R2T1LiliMd10011.uemodel

Set a fixed directory and format with:

    $env:UMODEL_EXPORT_DIR = 'D:\UEViewerExports'
    $env:UMODEL_EXPORT_FORMAT = 'gltf'   # or uemodel / psk / md5
