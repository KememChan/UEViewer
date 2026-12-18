# Silver Palace M3 (Export) Implementation Plan and Verification Log

> **Status:** implemented and verified on `master` (2026-12-18).

**Goal:** Export representative Silver Palace UE5.4 assets through the existing UEViewer routes with geometry, bounds, skinning, materials, textures and animation timing consistent with the viewer and CUE4Parse.

**Architecture:** Reuse the existing glTF, PSK/PSKX, PSA, MD5 and texture exporters. Keep UE5.4/Silver Palace fixes behind existing version/game gates and CLI option handling; do not add new asset containers or commit keys/game payloads.

**Spec:** `Docs/superpowers/specs/2026-12-18-silver-palace-support-design.md`

## Scope notes

- M3 uses the existing exporters only: glTF for static/skeletal meshes (+ glTF animation when an animation package is loaded), PSK/PSKX for the legacy mesh route, PSA and MD5 for animation, and PNG/DDS/material sidecars for texture/material export.
- Full UE5 material graphs/shaders and Nanite/FastGeo/Landscape remain out of scope; material slots, material names, and the simplified material/texture sidecar export are preserved.
- Keys and game exports stay outside the repository under the local temporary directory; nothing keyed or cooked is committed.

---

### Task 1: Export runtime limit and CLI options

**Files:** `Core/CoreWin32.cpp`, `UmodelTool/Main.cpp`

- [x] Increase the Windows CRT file-handle limit in `appInitPlatform()` via `_setmaxstdio(2048)`.  Silver Palace mounts 782 IoStore/container readers; the default 512 stdio limit caused `errno=24 Too many open files` during batch export.
- [x] Fix the operator-precedence bug in the CLI parser: the `-psk` branch now executes `continue;`, so `-psk` is accepted and selects the PSK/PSKX exporter.
- [x] Bind `-lods` to `GSettings.Export.ExportMeshLods` before `GSettings.Export.Apply()`, so all LODs actually export. `GExportLods` is a derived runtime value and is overwritten during `Apply()`.
- [x] Allow command-line glTF skeletal-mesh export to attach compatible animations loaded alongside the mesh: when the mesh has no explicitly selected animation and `USkeletalMesh4::Skeleton->ConvertedAnim` has sequences, temporarily attach it during glTF export.
- [x] Avoid reporting selected UE4 `AnimSequence4` objects as unsupported when they are only loaded to supply an animation for a glTF mesh.  Example invocation:
  ```
  umodel_64.exe -game=sp -aes=<keys> -path=<game> -export -gltf -lods     -pkg=*SK_WaxMaskMan01.uasset*     -pkg=*AN_WaxMaskMale_HandKnife_C_M_StrafeLoop_L.uasset*     -obj=SK_WaxMaskMan01 -anim=AN_WaxMaskMale_HandKnife_C_M_StrafeLoop_L -out=<dir>
  ```
- [x] Avoid emitting the standalone glTF-animation error for an empty skeleton-converted anim set (for example, a skeleton dependency reached while exporting a mesh package).

### Task 2: UE5.4 data-structure export compatibility

**Files:** `Unreal/UnrealMesh/UnMesh4.cpp`, `Unreal/UnrealPackage/UnPackage4.cpp`, `Exporters/ExportGLTF.cpp`

- [x] Fix `FStaticMeshLODModel4::Serialize` availability-info skipping for Silver Palace static meshes:
  - 5 standard index-buffer metadata entries plus a version-gated adjacency entry;
  - skip the Silver Palace/UE5.6 `FStaticMeshRayTracingData` raw-data header (6 x `uint32`);
  - read `FStaticMeshBuffersSize` inside the non-cooked-out block.
  This fixes game static meshes such as `SM_Dungeon_Airship_In_BanquetHall_A_Column_Stone_03`.
- [x] Fix Zen name-batch parsing: UTF-16 names in the batch are tightly packed without alignment padding.  Removing the erroneous per-string alignment fixes packages with mixed ANSI/UTF-16 names, including `M_NewHair` and WaxMask materials.
- [x] Remove the duplicate nested LOD loop in `ExportStaticMeshGLTF`.
- [x] Print accessor `min`/`max` bounds with full float precision (`%.17g`) for POSITION and animation time buffers, satisfying the Khronos glTF validator bounds checks.
- [x] Existing glTF/PSK/PSA code already uses `CIndexBuffer::GetAccessor()`, supports 32-bit indices (glTF emits `UNSIGNED_INT` when a primitive has >65536 vertices; PSK uses `FACE3200`/PSKX for >65536 vertices), and preserves section/material-slot order.

### Task 3: Verification run

**Build:**
```bash
$env:PATH="C:\BuildTools\bin;$env:PATH"
bash build.sh --64
# -> Copied umodel_64.exe -> dist/ ; Distribution ready in dist/
```

**Sample CLI export matrix** (fresh process/config for each run; game root and keys passed on the CLI):

| Case | Command focus | Result |
| --- | --- | --- |
| `sm_gltf` | `-export -gltf *SM_Template_Map_Floor*` | rc 0, 6 files, `SM_Template_Map_Floor.gltf/.bin` |
| `gamesm_gltf` | `-export -gltf -lods *SM_Dungeon_Airship_In_BanquetHall_A_Column_Stone_03.uasset*` | rc 0, 36 files, 5 glTF LODs |
| `sk_gltf` | `-export -gltf -lods *SK_AshleyDefault_C_Body01.uasset*` | rc 0, 107 files, 5 glTF LODs + materials/textures |
| `sk_wax_anim_gltf` | two `-pkg=` values + `-obj=SK_WaxMaskMan01 -anim=AN_WaxMaskMale_HandKnife_C_M_StrafeLoop_L` | rc 0, 10 files, 5 glTF LODs, each with the 81-frame animation |
| `anim_psa` | `-export -psk *AN_WaxMaskMale_HandKnife_C_M_StrafeLoop_L.uasset*` | rc 0, `.psa`, `.config`, `.props.txt` |
| `anim_md5` | `-export -md5 *AN_WaxMaskMale_HandKnife_C_M_StrafeLoop_L.uasset*` | rc 0, `.md5anim` |
| `tex_png_ui` / `tex_dds_ui` | `-export` / `-export -dds *T_UIFX_ComTab_02*` | rc 0, 2 PNGs / 2 DDS |
| `tex_png_ashley` / `tex_dds_ashley` | `-export` / `-export -dds *T_AshleyBoss01_Pupil_A01_D*` | rc 0, 512x512 + 256x256 LOD PNG/DDS |
| `mat_newhair` | `-export *M_NewHair.uasset*` | rc 0, `.mat` + `.props.txt` + 24 valid PNGs |
| `psk_static` | `-export -psk *SM_Template_Map_Floor*` | rc 0, `.pskx` + sidecars |
| `psk_sk` | `-export -psk *SK_AshleyDefault_C_Body01.uasset*` | rc 0, `.psk` + sidecars |

No `*** ERROR`, `invalid option`, assertion, name-index, or unsupported-type errors were emitted in the final matrix.

### Validation evidence

- **Structural validator (11/11 checks passed):**
  - All glTF LOD files exist with the expected names; primitive counts, index counts, vertex counts and material-slot names match the `-dump` oracle.
  - POSITION/NORMAL/TANGENT/UV streams are finite and valid; glTF index accessors stay in range.
  - Skinned glTF: `JOINTS_0`/`WEIGHTS_0` valid, joint count matches the dump (511 for `SK_AshleyDefault_C_Body01`, 141 for `SK_WaxMaskMan01`), normalized weights sum to 1, inverse-bind matrices are finite/invertible, and `world * inverseBind ≈ identity` for every joint in bind pose.
  - `-dump` counts compared exactly:
    - `SM_Template_Map_Floor`: LOD0 90 verts / 96 faces / 288 indices, material `DefaultMaterial`.
    - `SM_Dungeon_Airship_In_BanquetHall_A_Column_Stone_03`: 5 LODs, vertex counts 948, 614, 310, 192, 106; index counts 3804, 2052, 990, 486, 216; material `MI_Dungeon_Airship_In_BanquetHall_02_TexArray_LOD2`.
    - `SK_AshleyDefault_C_Body01`: 5 LODs, vertex counts 50005, 21172, 13566, 5938, 1795; 511 bones; 5 sections/material slots.
    - `SK_WaxMaskMan01`: 5 LODs, vertex counts 22689, 15113, 9486, 3991, 1497; 141 bones; 4 sections/material slots; 32241 triangles at LOD0.
  - PSK/PSKX chunks validated sequentially to EOF: `SK_Ashley` LOD0 has 50005 wedges, 73472 faces and 5 materials; static `SM_Template_Map_Floor` has 90 wedges, 96 faces and 1 material.
- **Khronos glTF Validator 2.0:** all 16 generated `.gltf` files pass with **0 errors and 0 warnings**.
- **Browser viewer check:** Three.js `GLTFLoader` (served locally from the temporary export output) loaded and rendered `SK_AshleyDefault_C_Body01.gltf` (5 skinned meshes, 511 bones, 73472 triangles), `SK_WaxMaskMan01.gltf` (4 skinned meshes, 141 bones, 32241 triangles, 282 animation tracks, duration `1.316872...` s), and `SM_Dungeon_Airship_In_BanquetHall_A_Column_Stone_03.gltf` (1268 triangles).  Both exported PNG textures displayed correctly alongside the models.
- **Animation oracle/timing:**
  - Viewer dump `AN_WaxMaskMale_HandKnife_C_M_StrafeLoop_L`: `NumFrames=81`, `SequenceLength=1.33333`, `RateScale=1`.  Existing/CUE4Parse FPS convention `NumFrames / SequenceLength * max(1, RateScale) = 60.75`.
  - PSA: 81 frames, 141 bones, 11421 keys, `AnimRate=60.75`.
  - MD5: 81 frames, 141 joints, 846 components, `frameRate=60.75`.
  - glTF: 1 animation, 282 channels/samplers, 81 keys per sampler, input times `i / 60.75`, last time `1.316872...` (`80 / 60.75`), matching the viewer key-time convention.
- **Textures:** `T_UIFX_ComTab_02` (512x512 DXT5) and `T_AshleyBoss01_Pupil_A01_D` (512x512 DXT5) + `_LOD` (256x256 DXT1) exported to PNG and DDS with matching dimensions/formats/file sizes, and decoded PNG pixels matched decoded DDS pixels byte-for-byte.
- **Material:** `M_NewHair` (whose Zen name batch mixes ANSI and UTF-16 names) now parses and exports its `.mat` sidecar and 24 referenced textures; WaxMask material/texture export completes cleanly after the name-batch fix.

**Oracle note:** the environment has no .NET SDK/FModel binary, so reference comparison used the CUE4Parse source layout/formulas (including its `FramesPerSecond = NumFrames / SequenceLength * max(1, RateScale)` rule), the UEViewer `-dump` data, Khronos glTF validation, and a Three.js glTF viewer render.  Export outputs and keys remain outside version control.
