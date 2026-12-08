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
    $env:UMODEL_SEARCH = 'Lili'       # optional initial package filter (empty = all)
    rust\target\debug\umodel-gpui.exe

## Current status

### App shell

- A file-manager-style shell inspired by rustyfiles: a left navigation rail
  (Workspace / Assets / Security), a command bar, a status bar, and a maximized
  window titled "UEViewer · Unreal Asset Studio".
- Five first-class views reachable from the rail: **Home**, **Browser**,
  **Model viewer**, **AES keys**, and **Exports**. A Workspace settings modal
  covers the game root, startup package, initial package filter and export
  format.
- The complete Lucide icon catalog is bundled through
  `gpui_kit::assets::AllAssets`, so every rail, tab, action and toolbar icon
  renders (the default component bundle only ships a small subset).

### Home / workspace

- Game card with the detected game, content path, AES-key/package/object
  counts, a Wuthering Waves profile chip, a native folder picker, and quick
  actions (open viewer, browse assets, change folder).
- Session card with live counts (packages, objects, bones, animations,
  materials, keys, export format) and a status line.
- Recent packages list (click to load) and quick links to keys, export, and
  settings.
- The full asset tree is mounted: Wuthering Waves exposes 534,211 packages.
  The selected root, startup package, initial filter and export format persist in
  `ueviewer.ini` next to the executable; environment variables still
  override.

### Browser

- The package browser enumerates the whole mounted game (534,211 packages),
  not a single character. Search matches names and paths in memory as you
  type, and All / Characters / Weapons / Env / FX / UI / Audio categories
  narrow the list. The package list and object table are both virtualized.
- Breadcrumb (`Workspace › package › Objects`), package filter, live object
  filter, and All / Meshes / Morphs filters.
- A full-width object table with right-aligned type pills and a Details pane
  with mesh stats and "Open in viewer" / "Export mesh" actions.
- Any model package can be loaded; the Lili startup package is just the
  default. Verified with Changli (193 objects, 254 bones, 44 animations).
- A single click selects and loads an object; the current mesh stays
  highlighted.

### Model viewer

- Full-bleed GPU viewport with the zero-readback overlay swapchain, floating
  mesh/LOD badges, Wire/Grid toggles, orbit/pan/zoom, bone picking, and
  Spin/Bone/Pose/Morph tools.
- Right inspector with Objects, Skeleton, Animation, and Materials tabs. Lists
  are virtualized; Animation includes Load/Play, ±1 s seek, Reset, speed and a
  live progress bar.
- Inspector tab selection is mirrored in the left rail; the viewport stays
  independent of UI rebuilds, so playback and camera drags stay smooth.

### AES keys

- Dedicated key-ring view with the main key and the dynamic keys (525 total
  for the Lili workspace). Values are masked by default and can be
  revealed/copied per row.
- The key ring is virtualized with `uniform_list`, so the 525-row list
  stays fast.
- Add key (name + `0x…` value, validated), delete, import another
  `keys.json`, and **Save & reload**. Saving writes `keys.json` next to the
  app, reloads the process-wide core key ring through the new
  `umodel_reload_aes_keys` C ABI, and rescans the mounted game.
- Unsaved-change indicator; the key count is shown in the command bar and the
  rail badge.

### Export

- Format cards for `uemodel`, glTF, PSK and MD5, a destination field with
  native Browse/Open actions, and a selected-mesh summary.
- Export runs on a background thread, so the UI stays responsive. The panel
  shows an "Exporting…" state, then a success/failure banner; the status bar
  reports the destination and the button is disabled while busy.

### Rendering / input

- The wgpu overlay presents into a click-through popup; hardware skinning
  (8 influences), textured sections, GPU wireframe, ground grid and bone
  picking are unchanged.
- Full-body animations play in place with root motion stripped; selecting a
  clip frames the camera to the pose.
- Accessibility: labels created inside shared helpers now receive scoped
  element ids, eliminating the duplicate-a11y-node panic that could fire when
  Windows accessibility was active.
- The window starts maximized and is titled; the app starts on Home. Set
  `UMODEL_START_VIEW` to `browser`, `viewer`, `keys` or `exports` to open a
  view directly.

### Next

- More export options (textures, animations, batch export) and additional
  game profiles.

## Package discovery

The core now enumerates the entire mounted asset tree. `umodel_find_packages`
no longer caps the result (it used to stop at 500): the Lili workspace exposes
534,211 packages. The Rust binding copies the list and calls
`umodel_clear_packages`, so the session does not keep a duplicate of hundreds
of thousands of name/path strings. The Browser filters the list in memory and
virtualizes it.

A diagnostic example prints the totals and a sample of character mesh
candidates:

    cargo run -q -p umodel-core-sys --example listpackages

Set `UMODEL_GAME_PATH` to scan a different install, `UMODEL_PACKAGE` to
choose the startup package, and `UMODEL_SEARCH` to pre-fill the package
filter.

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
- Full-body `AnimSequence4` clips (idle, attacks, skills) play correctly.
  The additive ribbon/hair layers under `RibbonAnim` are loaded but are not
  composed over the full-body pose yet; they are hidden from the standalone
  clip list.

## Export

Select a mesh in the object list, then press Export. A native folder picker
chooses the destination (set `UMODEL_EXPORT_DIR` to skip the picker). Files use
the package path from the game:

    exported/Game/Aki/Character/.../R2T1LiliMd10011.uemodel

Set a fixed directory and format with:

    $env:UMODEL_EXPORT_DIR = 'D:\UEViewerExports'
    $env:UMODEL_EXPORT_FORMAT = 'gltf'   # or uemodel / psk / md5
