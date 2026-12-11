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
    $env:UMODEL_SKIP_STARTUP = '1'      # open the Package Explorer directly
    $env:UMODEL_START_SHEET = 'packages' # packages | keys | export
    $env:UMODEL_AUTO_VIEW = '/Game/.../ABP_Lili.uasset' # open a viewer
    $env:UMODEL_START_TAB = 'animation'  # details | skeleton | animation | materials
    rust\target\debug\umodel-gpui.exe

## Current status

### App shell

- A **custom titlebar** replaces the native Windows chrome on every window:
  drag the bar to move, double-click to maximize, and use the integrated
  minimize, maximize/restore and close buttons. Duplicate logo and brand
  blocks were removed from all screens.
- **Startup Options** is the first screen. It is Wuthering Waves-only, shows
  the auto-detected game folder, lets you choose asset types, and has one
  action: **Open Game**.
- **Open Game** mounts the asset tree and opens the **Package Explorer** in the
  main window. The browser is the whole window, not a dialog over a 3D scene.
- Opening a package/model launches a **dedicated viewer window** with its own
  GPU viewport, inspector, animation timeline and Export drawer. The main
  window stays on the explorer, so you can open another model after closing
  the viewer.
- Pinned packages and folders persist in `ueviewer.ini`; window bounds,
  pane state and timeline state are restored.
- Keyboard-free flow: click/double-click a package, or select it and press
  **Open model**.

### Startup Options

- WuWa-only message with the detected Content folder, asset-type checkboxes,
  Exit and **Open Game**. There is no game/engine selection, platform setting
  or startup-package form.
- Asset types filter packages in the explorer using the scanned skeletal /
  static / animation / texture counts.

### Package Explorer

- File-Explorer layout: back/forward/up + breadcrumb, search, details toggle
  and settings in the header; **Pinned** and **Folders** in the sidebar;
  a virtualized package table; and a right-side details pane.
- **Pinned** holds favourite folders and packages. Star a package row, a folder
  row or the details pane to pin it; the star removes it again. Pinned folders
  jump straight to that folder, pinned packages select the package (double-click
  opens its viewer).
- Three view modes, with **Explorer** as the default:
  - **Flat**: every package in one list, sidebar hidden.
  - **All in folder**: packages in the selected folder plus its subfolders.
  - **Explorer**: file-manager behavior. The middle pane lists child folders
    and direct packages; double-click a folder to enter it, use back/forward/up
    and the breadcrumb, and the left tree mirrors the current folder.
- Every breadcrumb segment is clickable: from `Game/Aki/Character/Role` you
  can click `Aki` to jump back to `Game/Aki`.
- The layout toggles between **Details** and **Grid**. Ctrl+scroll zooms the
  grid tiles or the detail row density, and the grid adapts its column count
  to the available width.
- The sidebar, package area and details pane are all draggable splitters;
  the viewer viewport/inspector splitter is draggable too.
- Table: Package Name, **Skel / Stat / Anim / Tex**, Size in Flat and folder
  modes; Name / Type / Size in Explorer. Click a heading to sort, again to
  reverse. Category chips (All / Characters / Weapons / Environment / Effects /
  UI / Audio) combine with folder + text filters. Layout and mode changes fade
  briefly for feedback.
- Details pane: package path, type, size, mesh/animation/texture counts and
  pin/open actions. The header breadcrumb follows the selected folder.
- **Scan all / Rescan** runs the core package scan on a background thread with
  live progress and Cancel, then fills the count columns. Results are cached
  to `UmodelCache/pkgcache_*.dat` and restored on later launches.

### Viewer windows

- Each model opens in a new window titled `<model> · UEViewer Viewer` with a
  single compact toolbar: LOD, Wire, Grid, skeleton, frame, reset, Export and
  inspector toggle. There are no duplicate tab rows or viewport headers.
- The viewport fills the card, with bone picking, orbit/pan/zoom and morphs.
- Inspector tabs: **Details** (stats, Frame/Reset/Clear, collapsed morph
  targets), **Skeleton**, **Animation** (clip list with Load/Pause/Reset) and
  **Materials**.
- The animation timeline appears under the viewport with play/pause, time,
  speed, loop/once and **drag-to-scrub** (the pose and 3D render follow the
  pointer, with UI notification throttled to 16 ms).
- **Export** opens the same right-side drawer: glTF, uemodel, PSK or MD5,
  destination picker and background export with progress/result banner.
  Every format writes the character's PNG textures and a complete
  `.character.json` manifest beside the mesh.
- Meshes are selected from the package that was opened, so opening Katixiya
  never falls back to a previously loaded Lili mesh.
- The core currently keeps one global Unreal object array, so only one model
  viewer can be open at a time. Close it to open another model.

### Search performance

The old filter lowercased and scanned every path on each keystroke. The
explorer keeps a **single lowercase copy of every package path** built on the
loading thread, searches it with `memchr` (SIMD substring search), maps hits
back to package indices without re-scanning, and precomputes category bits.
Typing is debounced by 170 ms, and one/two-letter queries skip the name sort
while results stay in path order. Folder selections use a binary-searched
contiguous slice instead of touching all 534,211 packages.

Large folder results use the precomputed name order instead of sorting the
result set; entering the 533k-package `Game` folder takes ≈27 ms, while
toggling Flat view takes ≈0.3 ms.

Measured on the full WuWa tree in this debug build: `lili` ≈ 12 ms,
`li` ≈ 9 ms, `lili model` ≈ 6 ms.

### AES keys

- **AES keys** is a sheet with the 525-key ring (virtualized), reveal/copy/
  delete, add/import, and Save & reload (writes `keys.json`, reloads the core
  key list, rescans).

### Rendering / input

- The wgpu overlay presents into a click-through popup; hardware skinning
  (8 influences), textured sections, GPU wireframe, ground grid and bone
  picking are unchanged.
- Full-body animations play in place with root motion stripped; the timeline
  supports loop/once and drag-to-seek.
- Accessibility: labels in shared helpers, list rows and sheets use scoped
  element ids; the duplicate-a11y-node panic is gone.
- Dev hooks: `UMODEL_SKIP_STARTUP=1` opens the Package Explorer
  directly; `UMODEL_AUTO_VIEW=<package path>` opens that package in a viewer
  window after loading; `UMODEL_START_TAB` (`skeleton`, `animation`,
  `materials`), `UMODEL_START_SHEET` (`packages`, `keys`, `export`),
  `UMODEL_SEARCH_DEBUG` (filter timings on stderr) and `UMODEL_SCAN_DEBUG`
  (scan start/finish); `UMODEL_FOLDER=<path>` opens the explorer in a
  specific folder, `UMODEL_BROWSER_MODE=flat|folder|explorer` starts in a
  specific view mode, `UMODEL_BROWSER_LAYOUT=grid` starts in grid layout,
  `UMODEL_BROWSER_ZOOM=1.25` sets the initial tile/row zoom, and
  `UMODEL_VIEW_DEBUG=1` logs viewer object counts.

### Next

- Keyboard shortcuts (search, back/forward, play/pause, frame, wire/grid) and
  auto-scrolling the selected package into view.

## Package discovery

The core now enumerates the entire mounted asset tree. `umodel_find_packages`
no longer caps the result (it used to stop at 500): the Lili workspace exposes
534,211 packages. The Rust binding copies the list and calls
`umodel_clear_packages`, so the session does not keep a duplicate of hundreds
of thousands of name/path strings. `umodel_find_packages` also returns each
file's size and scanned export counts; the browser filters the list in memory,
searches it with the lowercase index, and virtualizes the rows.

A diagnostic example prints the totals and a sample of character mesh
candidates:

    cargo run -q -p umodel-core-sys --example listpackages

Set `UMODEL_GAME_PATH` to scan a different install and
`UMODEL_SEARCH` to pre-fill the package filter. The startup package field no
longer exists: packages are opened from the explorer.

## Known limitations

- Texture packages in Wuthering Waves live in the separate `SD` (and optional
  `UHD`) pak sets next to `Paks`. Scan `Client\Content` to mount them; if only
  `Paks` is scanned, materials fall back to the neutral grey section colors.
- Zero-copy presentation is implemented with a native GPU overlay
  swapchain: the viewport's wgpu device renders and presents directly into a
  click-through popup window owned by the GPUI window, so there is no CPU
  readback and no `RenderImage` re-upload. The overlay is inset inside the
  viewport card so GPUI-drawn badges/toggles/hint stay visible, hides while
  any sheet/drawer or the welcome overlay is open, and falls back to the CPU
  readback path if the surface cannot be created.
  True shared-texture compositing inside GPUI's own swapchain is still not
  exposed: `gpui-pre`/the Windows backend is D3D11 while the viewport is
  wgpu/DX12, and there is no public cross-device texture import. The overlay
  removes the readback/upload cost without sharing GPUI's device.
- Full-body `AnimSequence4` clips (idle, attacks, skills) play correctly.
  The additive ribbon/hair layers under `RibbonAnim` are loaded but are not
  composed over the full-body pose yet; they are hidden from the standalone
  clip list.
- The Unreal core keeps a process-global object array, so only one model
  viewer can be open at a time. Close the viewer before opening another model;
  the main Package Explorer is unaffected and restores instantly.

## Export

Open the Export drawer from the viewport header or the Details tab. It
pre-fills the selected mesh, format and destination, shows what will be
written, and exports on a background thread. **Browse** opens the native
folder picker asynchronously and parents it to the viewer window (set
`UMODEL_EXPORT_DIR` to pre-fill it).

glTF is the default because it carries the whole character: the scene, skin,
skeleton, animation clips, textured PBR materials and a JSON manifest. Every
format also writes the character's textures and manifest:

    exported/Game/Aki/Character/.../S_NH_FemaleMS_009/Model/
        S_NH_FemaleMS_009.gltf
        S_NH_FemaleMS_009.bin
        S_NH_FemaleMS_009.character.json
        textures/T_S_NH_FemaleMS_009_Up_D.png
        textures/T_S_NH_FemaleMS_009_Up_N.png
        ...

The `.character.json` manifest records the source package/object/class, LOD
and section layout, bone hierarchy, materials with their diffuse texture
paths, animation clips, all texture files, and every morph target delta.
The C API is used directly by `cargo run -p umodel-core-sys --example
export_character -- <package> <format> <directory>` for headless checks.

Set a fixed directory and format with:

    $env:UMODEL_EXPORT_DIR = 'D:\UEViewerExports'
    $env:UMODEL_EXPORT_FORMAT = 'gltf'   # or uemodel / psk / md5
