# Silver Palace support for classic UEViewer (master)

Date: 2026-12-18
Status: Draft for approval
Repo/branch: `master` (classic C++, no Rust/GPUI frontend)

## Intent and why

Make the native C++ UEViewer open, browse, view and export assets from the game
**Silver Palace** (Epic/global client, local install at
`C:\\Users\\Kem\\Epic Games\\SilverPalaceLauncherEpic\\epic\\Game\\Silver Palace Epic\\SilverPalace`).

The user explicitly chose the **staged** outcome "open → view → export" and the
**asset-driven native port** approach: extend UEViewer's own core with the UE5.4 /
Silver Palace pieces actually needed, instead of porting a generic UE5 stack or
shelling out to another tool.

## What Silver Palace is (verified during recon)

- Custom **Unreal Engine 5.4** fork. CUE4Parse maps it as
  `GAME_SilverPalace = GAME_UE5_4 + 3` and carries several UE5.5/5.6-style format
  branches for it.
- Content containers: `.utoc` IoStore **version 7**
  (`RemovedOnDemandMetaData`), Oodle-compressed, encrypted
  (container flags `Compressed|Encrypted|Indexed`), plus UE pak v11 files
  (`pakchunk0-Project`, `pakchunk0_ScriptRelease`, `pakchunk0-BaseTableData`).
  `global.utoc` provides the global name/meta chunks.
- Install layout (42 GB): the small `Content/Paks` set (~0.49 GB, 3 `.utoc` +
  3 `.pak`) is boot content; the real game data is under
  `Saved/PersistentDownloadDir/Paks` (~42 GB, 760 `.utoc` + 772 `.pak` in
  versioned folders such as `Base-1.0.1.x-*`, `Audio-*`, `DLC`, `Text`,
  `BaseSpecial`, with `_P` patch containers), plus `Saved/Paks/BaseResource`.
  Later versions / patch containers override earlier ones.
- Keys: public FModel endpoint `https://formagGinoo.github.io/silverpalace-keys/global/keys.json`
  (repo `formagGinoo/silverpalace-keys`) with:
  - `mainKey`: one 256-bit AES key,
  - `dynamicKeys`: array of `{ guid, key }` pairs (~648 entries, rotates with game
    updates).
  Local Silver Palace containers that were inspected carry an all-zero key GUID
  (main key); other containers in the full game reference specific GUIDs.
- Current `master` UEViewer supports UE1–UE4.27 only: no UE5 package summary,
  IoStore header stops at version 3, single AES key, no UE5 asset formats.
- Existing pieces that help: Oodle decompressor (`libs/oodle`), BC7Prep decoder,
  UE4.26 IoStore package-store reader (`UnPackage4.cpp`), key loading from
  `keys.json` (`UmodelTool/Main.cpp`), AES-256 ECB helper
  (`appDecryptAES`).

## Goals

Staged milestones, each independently verifiable:

- **M1 — Open**: load Silver Palace keys, open its IoStore v7 + pak containers,
  parse UE5.4 package summaries and IoStore package store so individual packages
  can be listed, opened and their name/import/export/class tables walked.
- **M2 — View**: parse and display the Silver Palace asset types that matter for
  the viewer: static meshes, skeletal meshes, textures, materials and animation
  sequences, inside the existing UEViewer UI/CLI viewer.
- **M3 — Export**: export Silver Palace assets with existing routes (glTF, PSK,
  animation, textures/materials) with correct geometry, skinning, UVs, materials
  and animation timing.
- Primary build target is the 64-bit binary (`umodel_64.exe`, built via
  `build.sh --64` / `build_win64.bat`, as used for large games); the 32-bit
  build is not required for Silver Palace (builder call).

## Non-goals / anti-goals

- Generic full UE5 support, or UE5.5/5.6 games. Only versions/formats Silver
  Palace needs are implemented; unused branches are skipped.
- The Rust/GPUI frontend or the `stabilize/audit-2026` work; this lives on
  `master`.
- Server emulation, gameplay patches, anti-cheat, key extraction.
- Committing the 648 rotating AES keys into the repository (see Keys policy).
- Perfect-matching every Silver Palace feature (Niagara, FastGeo, Landscape,
  Nanite, audio) during these three milestones.
- **Nanite, FastGeo and Landscape are excluded** (builder call): conventional
  static/skeletal meshes, textures, materials and animations are the targets;
  Nanite/FastGeo/Landscape data is not decoded. Conventional fallback LODs are
  used where present; an asset that exists only as Nanite/FastGeo is an
  accepted gap for M1–M3.
- **Full UE5 material graphs/shaders are excluded** (builder call): "materials"
  means UEViewer's existing simplified material model — resolve texture,
  scalar and vector parameters onto meshes and into exports, as classic
  UEViewer does for UE4.

## Constraints and obligations

- CUE4Parse (Apache-2.0) is the format reference/oracle; do not copy large code
  blocks blindly, and keep attribution where semantics come from it.
- Silver Palace assets may be inspected locally for verification; do not add
  game files to the repo.
- Existing UEViewer architecture and coding style are kept: version gates via
  `Ar.Game` / version enums, `FArchive` serializers, `FObjectExport` /
  `FObjectImport`, asset classes in `Unreal/`, exporters in `Exporters/`.
- Build must keep working for existing UE1–UE4 targets (no regression in
  existing version checks).

## Approaches considered

1. **Asset-driven native port (chosen)** — extend UEViewer's C++ core with only
   the UE5.4/Silver Palace pieces needed, using CUE4Parse as reference. Fastest
   route to the staged result inside the native codebase; some UE5 paths will be
   game-tailored rather than generic.
2. Generic UE5.4 backbone first — port complete UE5 versioning/package/property
   support, then assets. Cleaner long-term, significantly larger and slower to
   first working result. Rejected for scope.
3. Sidecar bridge to CUE4Parse/FModel — external extraction backend. Fastest to
   viewable assets but not UEViewer reading the game itself, adds .NET runtime
   dependency and awkward UI/export integration. Rejected.

## Design

### 1. Game/version model

- Introduce a UE5 game space alongside `GAME_UE4_BASE`:
  `GAME_UE5(x) = GAME_UE5_BASE + ((x) << 4)` with
  `GAME_UE5_BASE = 0x2000000` (keeps `GAME_ENGINE` masking intact), and
  `GAME_SilverPalace = GAME_UE5(4) + 3`.
- Register "Silver Palace" in `GListOfGames` with switch tag `sp`
  (also accept `silverpalace` alias if cheap), update `GetEngineName`,
  `FindGameTag`/`GetGameTag` so `-game=sp` works and `-help` lists it.
- Add `ArVerUE5` (new `int` on `FArchive`) and helpers
  `IsUE5Game()` / `GameUE5Version()`. Keep `Ar.ArVer` = UE4 file version
  (522-class) so existing UE4 gates behave, and gate UE5-only logic on the new
  fields. Because Silver Palace is fixed at UE5.4+/custom, per-game checks use
  `Ar.Game == GAME_SilverPalace` where CUE4Parse does.
- Auto-detection: set `GForceGame` for Silver Palace when the container/package
  signature identifies it (e.g. UE5 package summary + IoStore v7 + game folder /
  pak naming); keep explicit `-game=sp` and UI game selection as the reliable
  fallback. Do not guess another game's UE5 files as Silver Palace.

### 2. AES keys (GUID-aware)

- New key store in `Unreal/UnCore.cpp/.h`: keep `GAesKeys` for backwards
  compatibility and add a GUID→key table plus a designated main key.
- Parse the FModel `keys.json` schema properly in `UmodelTool/Main.cpp`:
  `mainKey` (64 hex, optional `0x`) and `dynamicKeys` array of
  `{ "guid": 32 hex, "key": "0x…" }`. Existing scanner already picks up all
  64-hex strings but loses GUID pairing; the parser must associate them.
  Keep old plain-list/hex parsing for other games.
- Resolution order for a container:
  1. container's encryption key GUID (from `FPakInfo` or `FIoStoreTocHeader`)
     matches a dynamic key → use it;
  2. all-zero GUID → main key / first loaded key;
  3. fallback: current behavior (first key in list).
  If decryption of a container/index fails with the selected key, optionally try
  the remaining keys and report cleanly.
- Auto-load paths stay: `keys.json` in cwd, exe dir, configured game path; add
  game `Content/Paks/keys.json` as an extra candidate if cheap. `-aes=<file.json>`
  works with the FModel schema.
- Keys policy: nothing from the 648-key endpoint is committed. Developers/testers
  download `global/keys.json` (or `cn/keys.json`) and place it as `keys.json`
  (cwd/exe dir/game path). A tiny documented fetch helper script in `Tools/`
  may be added, but runtime must work offline from a local file.

### 2b. Container discovery and patch precedence (M1)

- Mount **all** Silver Palace containers recursively under the game root:
  `Content/Paks`, `Saved/Paks`, `Saved/PersistentDownloadDir/Paks`, and
  `Plugins/**/Paks`. Discover `.utoc/.ucas` pairs and `.pak` files.
- Mount order is game-style patch precedence: boot/base containers first
  (`Content/Paks`), then downloaded/versioned containers in ascending version
  and patch order (base version folders ordered by parsed version string,
  `_P` patch containers after their base); later mounts override earlier ones
  for the same package path / package id. Browsing shows the effective mounted
  view (current package set = highest-precedence version of each package).
  `global.utoc` is taken from the highest-precedence mounted set that provides
  one, and global names/meta stay consistent with the mounted package set.
- Because ~760 containers exist, startup cost matters: avoid eagerly decrypting
  or deep-parsing everything if that proves slow (e.g. parse container headers
  and directory indexes lazily/on demand or cache package path lists) while
  preserving the mounted-view semantics. Resolve each container's encryption key
  from its own GUID via the key map.

### 3. IoStore v7 + pak support (M1)

- Extend `FIoStoreTocHeader` / `FIoStoreTocResource::Read` in
  `Unreal/FileSystem/IOStoreFileSystem.cpp`:
  - parse v4–v7 fields that occupy the former pad area
    (`EncryptionMethod`, `TocChunkPerfectHashSeedsCount`,
    `TocChunksWithoutPerfectHashCount`);
  - read perfect-hash seed/index arrays before compression blocks when present;
  - compute directory-index offset after all v7 sections (per CUE4Parse
    `FIoStoreTocResource`), decrypt with the GUID-selected key;
  - keep v1–v3 behavior unchanged.
- Use GUID-selected key for encrypted directory index and compressed data blocks
  (AES-256 ECB for these versions; no CTR/IV path required for v7).
- Update pak handling for the UE5.4 footer/index details as needed to read the
  game's `.pak` files (verify footer size/version 11 against the local files;
  master already declares v11 but confirm IndexHash/flags/method layout).
- Oodle decompression path already exists; confirm Silver Palace chunk
  compression method names resolve (e.g. `Oodle`, `Zlib`).

### 4. UE5.4 package summary and package store (M1)

- Extend `FPackageFileSummary::Serialize4` (`UnrealPackage/UnPackage4.cpp`) for
  legacy version -8/-9:
  - read `FileVersionUE4`, `FileVersionUE5`, licensee version; populate
    `ArVer`/`ArVerUE5`; handle `CustomVersionContainer` as today (already
    generic);
  - add UE5 summary fields in exact version order (e.g. soft object path list,
    verse/cell fields if present in 5.4, metadata offset, import type
    hierarchies, saved hash replacing guid for packages at/after
    `PACKAGE_SAVED_HASH`, names-referenced-from-export count, payload toc
    offset, data resource offset) and store the ones later code needs on
    `FPackageFileSummary`.
- IoStore package store in `UnPackage::LoadPackageIoStore` and helpers:
  - `FExportMapEntry`: UE5 drops global-import index semantics and carries
    `PublicExportHash` (same 72-byte slot layout); `ObjectFlags`,
    `FilterFlags` follow.
  - Import table resolution in UE5 resolves imports by public export hash of
    exports in dependency packages (instead of UE4 global import index); update
    `FExportMapEntry`/`ExportIndices_IOS`/`LoadImportTableIoStore`
    accordingly and verify against CUE4Parse `FExportBundleEntry`/`FIoPackage`.
  - Verify `FPackageSummary`, name batch and script-object/global-name chunks
    (`global.utoc`) are byte-compatible for UE5.4; adjust if UE5 adds fields.
- M1 result: `umodel -game=sp -aes=keys.json <game path> -list` enumerates
  packages from IoStore/pak; opening a package succeeds and prints valid
  summary, names, import/export counts and class names.

### 5. Object/property layer for UE5.4 (M2 enabler)

- Keep UE4 tagged-property machinery; add UE5.4 property/type deltas discovered
  while probing Silver Palace assets (e.g. changed object path/property tag
  serialization, new property types in 5.4), referencing CUE4Parse
  `FPropertyTag`, `FObjectPath` and version helpers.
- Add UE5 object-version lookup helpers where asset readers need
  `FUE5MainStreamObjectVersion` / `FFortniteMainBranchObjectVersion` values
  (custom version container already keyed by GUID).
- Silver Palace quirks seen in CUE4Parse to implement only where the asset
  classes need them: `SPBattleGenericID` struct as raw fallback.

### 6. Asset readers for Silver Palace (M2)

Implement/adapt in the existing asset classes, gated for UE5.4/Silver Palace,
with CUE4Parse as format reference:

- **StaticMesh** (`UnrealMesh/UnMesh4.cpp` etc.): UE5.4 render data/LOD
  serialization; Silver Palace follows UE5.5-style branches in places
  (extra 4-byte fields, 6×uint32 raw data header, ray-tracing proxies). Adapt
  vertex/index buffers, sections, LOD materials, bulk data.
- **SkeletalMesh**: UE5.4 skeletal mesh render data, sections, skin weights,
  morph targets; Silver Palace uses the >=5.5 branch at `USkeletalMesh`.
- **Textures** (`Unreal/UnrealMaterial/UnTexture4.cpp` etc.): UE5.4 texture
  platform data, mip/bulk storage; reuse existing BC7/BC7Prep/Oodle paths; add
  only missing pixel formats encountered.
- **Materials** (`Unreal/UnrealMaterial`): UE5.4 material resource layout and
  texture-parameter resolution needed by the viewer/exporter; include the
  Silver Palace 8-byte skip and UserSceneTextureInputs branch if needed.
- **Animations** (`Unreal/UnrealMesh/UnAnim4.cpp`): UE5.4 `UAnimSequence`
  compressed data decoding for the sample set; add game-specific deltas found.
- UI: ensure the package browser opens Silver Palace content and the existing
  viewers render static/skeletal meshes, textures, materials and animations.

### 7. Exporters (M3)

- Use existing exporters (glTF first, PSK/animation/texture paths as needed);
  adapt for UE5.4 data structures (e.g. 32-bit index buffers, LOD selection,
  material slots) and verify Silver Palace assets export cleanly.
- Keep exports byte/visually consistent with the viewer and with FModel/CUE4Parse
  glTF output for the same assets as an oracle.

## Verification (no pre-existing test harness on master)

- **M1**: list/open real Silver Palace packages from all three containers;
  compare package count, sample names, exports/imports/class counts against
  CUE4Parse/FModel output; verify key resolution uses main key for zero-GUID
  containers and GUID lookup for any dynamic-key container (synthetic or real
  if present). Confirm existing UE4 smoke flow (e.g. WuWa test data if available)
  still opens.
- **M2**: open representative Silver Palace packages in UI; visually check
  static mesh, skeletal mesh pose/animation, textures, material assignment;
  cross-check dimensions/bone counts/animation length against CUE4Parse output.
- **M3**: export sample static mesh, skeletal mesh, animation and textures through
  existing exporters; validate glTF in a viewer/Blender (or UEViewer's Blender
  plugin) and compare geometry/bounds/skin/timing with the in-app viewer and
  FModel reference output.
- Each milestone ends with a build of `umodel.exe` (existing build flow) and a
  short written verification log in the design/plan progress notes.

## Risks and open points for planning

- The full set of UE5.4 property/asset format deltas will only be known by
  probing real packages; M2 planning should include an early probe pass and
  allow splitting asset types into sub-tasks.
- The full install spans ~760 containers / 42 GB. Startup/mount time and memory
  for encrypted directory indexes must be measured; lazy container metadata
  loading may be needed to keep the UI responsive while preserving latest-wins
  mounted-view behavior.
- Keys rotate; always load from local `keys.json` at runtime.
- Master has no automated tests; verification is manual/oracle-based. Adding a
  tiny CLI diagnostic path (e.g. verbose package dump) is acceptable if it helps
  compare with CUE4Parse.
- Keep changes to shared UE4 code paths isolated behind UE5/Silver Palace gates.
