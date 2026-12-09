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
    $env:UMODEL_START_SHEET = 'packages' # packages | keys | export | settings
    $env:UMODEL_START_TAB = 'animation'  # details | skeleton | animation | materials
    rust\target\debug\umodel-gpui.exe

## Current status

### App shell

- **One unified workspace** instead of five screens: a top command bar, a
  resizable **Library** on the left, the **Viewport** in the centre, a
  resizable **Inspector** on the right, an animation **Timeline**, and a
  status bar.
- The top bar carries the game/package breadcrumb, **Search packages**, panel
  toggles, the AES-key badge and Settings.
- Panels use GPUI's `h_resizable` splitters. Their widths, collapsed states,
  timeline state, and the window position/size persist in `ueviewer.ini`.
  The window starts **windowed** (1400×880 centred, minimum 1100×720) rather
  than maximised, and restores the last bounds.
- Panels collapse from the top bar or their own header; the viewport takes the
  freed space and the GPU overlay follows each resize.
- Contextual **sheets** rather than screens: the package browser, AES keys,
  Startup Options, and an Export drawer. They fade/slide in, dim the
  workspace, and pause the 3D overlay while open.
- **Startup Options** opens on first run (or when the game folder is invalid)
  and from the top-bar gear. It mirrors the classic UE Viewer startup dialog:
  game directory + Browse, engine override + generation, asset-type checkboxes
  (which filter the Library), target platform/compression, startup package,
  filter and export format, plus About / Exit / Open Game.

### Library

- Shows the current package and its **meshes** first; **All objects** adds
  materials, sockets and other objects. A live object filter narrows the list.
- **Morph targets live in Details**, not as hundreds of fake objects.
- **Change** (or the top-bar Search packages) opens the Package Browser.

### Package browser

- Classic two-pane layout, rebuilt for the full WuWa tree: a searchable
  **Folder Navigation** tree (Client / Engine / Game with recursive counts,
  Expand/Collapse, Root, Include Subfolders, Flat view) and a virtualized
  package table.
- Columns: Package Name, **Skel / Stat / Anim / Tex**, and Size. Click a
  heading to sort (and click again to reverse). Double-click a row, or select
  it and press **Open package**.
- Category chips (All / Characters / Weapons / Environment / Effects / UI /
  Audio) combine with the folder selection and free-text search.
- **Scan all / Rescan** runs the core's package-export scan on a background
  thread with live progress and Cancel, then fills the asset-count columns.
  Results are cached to `UmodelCache/pkgcache_*.dat` next to the executable
  and restored on later launches, so scanning is a one-time cost.

### Search performance

The old filter lowercased and scanned every path on each keystroke. The
browser now keeps a **single lowercase copy of every package path** built on
the loading thread, searches it with `memchr` (SIMD substring search), maps
hits back to package indices without re-scanning, and precomputes category
bits. Typing is debounced by 170 ms, and one/two-letter queries skip the name
sort while the results stay in path order. Folder selections use a
binary-searched contiguous slice instead of touching all 534,211 packages.

Measured on the full WuWa tree in this debug build: `lili` ≈ 12 ms,
`li` ≈ 9 ms, `lili model` ≈ 6 ms, folder selection ≈ 0.3 ms.

### Viewport

- Full-bleed GPU viewport with the zero-readback overlay swapchain, compact
  mesh/LOD header (Skeleton, LOD, Frame, Reset, Export), floating Wire/Grid,
  bone picking, and Spin/Bone/Pose/Morph tools.
- The viewport is always present once a package is open — no mode switching
  between "browse" and "view".

### Inspector

- **Details**: mesh/class/package, LOD, bone/animation/material/section counts,
  Frame/Reset/Clear/Export actions, and the mesh's **morph targets** with
  toggles (virtualized when a character has hundreds).
- **Skeleton**: bone list, Show/Hide, LOD, click-to-select linked to viewport
  picking.
- **Animation**: clip list, Load, Play/Pause, Reset. Selecting a clip reveals
  the timeline.
- **Materials**: material/texture list and Color/Grey.

### Timeline

- Appears under the viewport when a clip is selected: play/pause, clip name,
  current/total time, speed, loop/once, collapse, and a **click-to-seek**
  progress bar. The 3D plays at display rate while the panel refreshes at
  ~30 Hz.

### Export

- A right-side **drawer** opened from Details or the viewport: selected-mesh
  summary, format cards (uemodel, glTF, PSK, MD5), destination with Browse/Open,
  and Export now. Export runs on a background thread with an "Exporting…"
  state, then a success/failure banner.

### AES keys and settings

- **AES keys** is a sheet with the 525-key ring (virtualized), reveal/copy/
  delete, add/import, and Save & reload (writes `keys.json`, reloads the core
  key list, rescans).
- **Startup Options** (the top-bar gear) is the sheet described above; it
  also carries the startup package, initial filter, export format, asset-type
  filters, engine override and **Reset layout**.

### Rendering / input

- The wgpu overlay presents into a click-through popup; hardware skinning
  (8 influences), textured sections, GPU wireframe, ground grid and bone
  picking are unchanged.
- Full-body animations play in place with root motion stripped; the timeline
  supports loop/once and click-to-seek.
- Accessibility: labels in shared helpers, list rows and sheets use scoped
  element ids; the duplicate-a11y-node panic is gone.
- Dev hooks: `UMODEL_START_SHEET` (`packages`, `keys`, `export`,
  `settings`), `UMODEL_START_TAB` (`skeleton`, `animation`,
  `materials`), `UMODEL_START_SETTINGS`, `UMODEL_SEARCH_DEBUG`
  (filter timings on stderr), `UMODEL_SCAN_DEBUG` (scan start/finish).

### Next

- Keyboard shortcuts (package palette, play/pause, frame, wire/grid) and
  auto-scrolling the selected clip/package into view.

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

## Export

Open the Export drawer from the viewport header or the Details tab. It
pre-fills the selected mesh, format and destination; **Browse** picks a folder
(set `UMODEL_EXPORT_DIR` to pre-fill it) and **Export now** writes on a
background thread. Files use the package path from the game:

    exported/Game/Aki/Character/.../R2T1LiliMd10011.uemodel

Set a fixed directory and format with:

    $env:UMODEL_EXPORT_DIR = 'D:\UEViewerExports'
    $env:UMODEL_EXPORT_FORMAT = 'gltf'   # or uemodel / psk / md5
