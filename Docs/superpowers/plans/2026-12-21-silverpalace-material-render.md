# Silver Palace Game-Material Rendering & Blender Auto-Import Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`[ ]`) syntax for tracking.

**Goal:** Make Silver Palace character materials render with the real game textures/masks/parameters in both the UEViewer 3D view and the Blender add-on, and let the Blender add-on auto-import Silver Palace models (including combined exports) with matching materials.

**Architecture:** Resolve real Silver Palace `UMaterialInstance` parameter chains into a shared `FSPMaterialSpec` + `.spmat.json` sidecar; drive a dedicated GLSL 1.20 `SilverPalace.ush` shader in UEViewer; parse the sidecar/props in a pure-Python spec module and build equivalent Blender node graphs; add a pure-Python UEFormat v10 `.uemodel` reader + Blender importer/operators.

**Tech Stack:** C++/SDL2/OpenGL/GLSL 1.20/ImGui UEViewer (`build.sh --64`, `Tests/tests.exe`), Python 3.13 + unittest for pure add-on logic (no bpy), Blender 4.2+ add-on API for bpy code, PSK/PSKX via existing external `io_scene_psk_psa` add-on.

**Spec:** `Docs/superpowers/specs/2026-12-21-silverpalace-material-render-design.md`

## Global Constraints

- Work on branch `feature/silverpalace-material-render` from `master`; do not touch Rust/GPUI, game files, keys, extracted textures, or screenshots in git.
- Silver Palace activation is strict signature-based (known SP master ancestor OR at least two distinctive SP role parameters); any asset using those materials is covered; non-SP materials keep existing `Normal.ush`/`.mat`/legacy Blender behavior.
- `Generic` is a recognized SP-like partial spec (base/normal or equivalent roles, unknown master) that gets the sidecar, SP generic PBR shader path and SP generic Blender graph; no-signature materials get no SP spec.
- Existing `.mat`, `.props.txt`, and referenced texture export stay unchanged; `.spmat.json` is additive and only written for recognized SP materials.
- UEViewer shader must compile as GLSL 1.20 with existing `GL_MakeShader`/generated `Unreal/Shaders.h`; query `GL_MAX_TEXTURE_IMAGE_UNITS`/existing limits and degrade optional maps gracefully; `Normal.ush` remains fallback.
- Blender pure modules (`sp_material_spec.py`, `ueformat_reader.py`) must not import `bpy` and must run under system Python 3.13; bpy modules stay import-safe. No new pip/npm dependencies.
- Existing Blender add-on features/PSK/PSA import, rigging, animation, and live tuning sliders must keep working; SP live tuning controls adjust SP materials too, raw game params preserved in JSON.
- Build app: `$env:PATH='C:\BuildTools\bin;'+$env:PATH; & 'C:\BuildTools\bin\bash.exe' build.sh --64`.
- Build/run tests: same with `build.sh --tests --64` then `.\Tests\tests.exe`.
- Python tests: `python -m unittest discover -s Tools/Blender/tests -p "test_*.py" -v`.
- Node/live tests: `node --test Tools/UModelMcp/test`; live scripts `live-state/live-input/live-screenshot/live-browser/live-viewer/live-settings`; run sequentially; no leftover `umodel_64`, `umodel-automation.json`, `imgui.ini`.
- Verified game data examples (read-only reference, never commit): `scratch/m3probe2/sk/Game/ArtRes/CharRes/Hero/Ashley/Default/Role/Materials/Combat/*.props.txt` and `dist/silverpalaceExport/Game/MasterMaterial/...`. Cooked assets lack readable UE5 material graphs/HLSL; formulas reconstruct game behavior from actual params/textures/masks.

## Review Focus

- **Parameter resolution order/precedence:** leaf MIC overrides parent MIC overrides; `?Mobile?` params prefer non-mobile; duplicate names override last; inherited `BasePropertyOverrides` (blend/two-sided/clip). Tested Task 1 C++ and Task 3 Python.
- **Activation strictness / Generic separation:** non-SP material signatures (single generic `BaseMap` or unrelated UE materials) must NOT activate SP; known SP masters and multi-role SP parameter sets must; `Generic` produces sidecar + SP generic path. Tested Task 1 and Task 3.
- **Shader feature fallback and texture-unit limits:** missing optional masks/textures must not break compilation or divide by zero; too few texture units skips optional effects while preserving base/normal/MRA; unlit mode still shows BaseMap. Implemented Task 2; build + manual/live check.
- **UEFormat v10 parser edge cases:** big-endian/length bounds, strings without nulls, >4 UV sets/weights maybe, GZIP body, multiple LODs, morphs/sockets, malformed/truncated data raises clean error. Tested Task 3.
- **Blender auto-import keeps rig/geometry/material links:** `.uemodel` and `.psk/.pskx` import paths apply SP materials from sidecar/props fallback, sibling discovery, no bpy import at module load for pure modules, and sliders update SP node inputs. Pure logic tested Task 3/4; bpy path reviewed/live optional.
- **No regressions to existing games/tests:** existing C++/Node/live smoke suites and legacy material path remain green; no game artifacts committed.

---

### Task 1: Shared Silver Palace material spec, resolver, JSON sidecar

**Files:**
- Create: `Unreal/UnrealMaterial/SilverPalaceMaterialSpec.h`
- Create: `Unreal/UnrealMaterial/SilverPalaceMaterialSpec.cpp`
- Create: `Unreal/UnrealMaterial/SilverPalaceMaterial.h` (resolver API)
- Create: `Unreal/UnrealMaterial/SilverPalaceMaterial.cpp` (UObject resolver/cache; app build)
- Modify: `Unreal/UnrealMaterial/UnMaterial.h` (`CMaterialParams` add `const FSPMaterialSpec* SP` forward-declared, null-initialized)
- Modify: `Unreal/UnRenderer.cpp` (`UMaterialInterface/UMaterial3/UMaterialInstanceConstant::GetParams` set `Params.SP = SPResolveMaterial(this)`)
- Modify: `Exporters/ExportMaterial.cpp` (write `<Name>.spmat.json` when `SPResolveMaterial(Mat)` non-null)
- Create: `Tests/SilverPalaceMaterialTests.cpp`
- Modify: `Tests/tests.project`, `Tests/TestHarness.h`, `Tests/Main.cpp`

**Interfaces:**
- `SilverPalaceMaterialSpec.h`:
  - `enum class ESPMasterKind { Unknown, Generic, CharacterPBR, Skin, NewHair, Face, Eye, EyeMatcap, EyeLens, IrisRing, CrystalShoes, HairFire };`
  - `enum class ESPTextureRole { None, BaseMap, NormalMap, MraMap, LightingBlendMask, AnisotropyMask, WetMask, EmissiveFireMask, GlitterMask, GlitterTexture, DistortionMap, DripsTex, SkinMask, HairGradient, HairMask, CrownLight, JitterNormal, HairShadowNoise, FaceLine, Matcap, FlowMap, LavaNoise, RainDrop, Count };`
  - `struct FSPTextureBinding { FString ParameterName; FString TextureName; const UUnrealMaterial* Texture; ESPTextureRole Role; };`
  - `struct FSPMaterialSpec` with `ESPMasterKind MasterKind; EBlendMode BlendMode; bool bTwoSided; bool bIsMasked; float OpacityMaskClipValue; TArray<FString> AncestorNames; TArray<FSPTextureBinding> Textures; TArray<FSPParameterValue> Scalars; TArray<FSPVectorValue> Vectors;` (FSPParameterValue: FString Name; float Value; FSPVectorValue: FString Name; FLinearColor Value) + constructor defaults (`Unknown`, `BLEND_Opaque`, false, false, `0.333f`) + `FindBinding(ESPTextureRole) const` + `GetScalar(const char*, float&) const` + `GetVector(const char*, FLinearColor&) const`.
  - Pure functions (in Spec.cpp, no UObject/GL dependencies):
    - `FString SPNormalizeParameterName(const char* Name)` — trim, lowercase, collapse whitespace; keep mobile marker recognizable via `SPIsMobileParameterName`.
    - `bool SPIsMobileParameterName(const char* Name)` — contains `?mobile?`/leading mobile token.
    - `bool SPClassifyMasterName(const char* AncestorName, ESPMasterKind& Out)` — matches `CharacterPBR`, `Skin`, `NewHair`, `Face`, `EyeMatcap`, `EyeLens`, `IrisRing`, `Eye`, `CrystalShoes`, `HairFire`.
    - `ESPTextureRole SPClassifyTextureRole(const char* ParameterName, const char* TextureName)` — aliases: basemap/base color/maintex/diffuse-ish -> BaseMap; normalmap -> NormalMap; mra map/skin mask/mra -> MraMap; lighting blend mask/lbmask -> LightingBlendMask; anisotropy mask/anisomask -> AnisotropyMask; wet mask -> WetMask; emissive fire mask/emissive mask/e* -> EmissiveFireMask; glitter mask -> GlitterMask; glitter texture/glitter1 -> GlitterTexture; distortion map/noise/lava -> DistortionMap; drips tex/drip -> DripsTex; hair gradient/m_gradient -> HairGradient; hair mask -> HairMask; crown light -> CrownLight; jitter normal -> JitterNormal; hair shadow noise -> HairShadowNoise; face line -> FaceLine; matcap -> Matcap; flowmap -> FlowMap; rain drop/dropmc -> RainDrop.
    - `bool SPIsSilverPalaceSignature(const TArray<FString>& AncestorNames, const TArray<FString>& TextureParamNames, ESPMasterKind& OutKind)` — known master wins; else count distinct non-None roles among param/texture names; >=2 distinct roles => `Generic` and true; else false. (Single generic BaseMap alone is not enough.)
    - `bool SPIsMaskedBlend(EBlendMode Mode)` — returns true for `BLEND_Masked`.
    - `void SPWriteMaterialJson(const FSPMaterialSpec& Spec, const char* ClassName, const char* ParentPath, FString& OutJson)` — writes compact JSON with keys `formatVersion` (1), `name`, `className`, `parentPath`, `master`, `blendMode`, `twoSided`, `isMasked`, `opacityMaskClipValue`, `ancestors`, `textures` (param -> texture name), `roles` (role name -> texture name), `scalars` (name -> number), `vectors` (name -> [r,g,b,a]); JSON escaping for quotes/backslashes/control chars.
- `SilverPalaceMaterial.h`:
  - `const FSPMaterialSpec* SPResolveMaterial(const UUnrealMaterial* Mat);` (returns NULL for non-SP; caches allocated specs in a static list keyed by material pointer; `void SPResetMaterialCache();` clears cache).
  - `const char* SPMasterKindName(ESPMasterKind Kind);` `const char* SPTextureRoleName(ESPTextureRole Role);` (declared in Spec.h).
- Resolver behavior:
  - Traverse `UMaterialInstance` parent chain (via `IsA("MaterialInstanceConstant")`/parent cast; handle `UMaterial3` root) root->leaf; collect `TextureParameterValues`, `ScalarParameterValues`, `VectorParameterValues`; override by normalized param name; skip `?Mobile?` variants when a non-mobile same-role/named value exists (prefer non-mobile; if only mobile exists, use it).
  - Collect ancestor names (root->leaf); classify master; if root `UMaterial3` available read `BlendMode`, `TwoSided`, `bIsMasked`, `OpacityMaskClipValue`; then apply each MIC's `BasePropertyOverrides` flags in chain order (effective blend/two-sided/clip).
  - Resolve texture bindings after collecting all names/objects; assign role via `SPClassifyTextureRole`; deduplicate role winner deterministically (non-mobile preferred, later leaf override wins for same normalized parameter; distinct roles kept).
  - Only return/store a spec if `SPIsSilverPalaceSignature` succeeds; otherwise NULL.
- Export: in `ExportMaterial` after writing `.mat`/`.props.txt`, if `spec = SPResolveMaterial(Mat)` and `GExportMaterials` write `<Name>.spmat.json` via `CreateExportArchive(Mat, EFileArchiveOptions::TextFile, "%s.spmat.json", Mat->Name)`; parent path from `UMaterialInstance::Parent` `GetFullName`/`GetPathName` if available or empty string; do not alter existing files.

**Tests in `Tests/SilverPalaceMaterialTests.cpp`:**
- `TestSPSpecNormalizationAndRoles()`: normalize trim/lower/whitespace; mobile detection; role mapping for every role alias above (e.g. `SPClassifyTextureRole("BaseMap","T_X_D") == ESPTextureRole::BaseMap`, `("MRA Map","T_X_MRA")==MraMap`, `("Lighting Blend Mask",...)==LightingBlendMask`, `("?Mobile?DropMatcap",...)` still matcap role? use role table decision); master names (`MIT_CharacterPBR`->CharacterPBR, `MIT_EyeMatcap`->EyeMatcap, `MI_Unknown` false).
- `TestSPSignatureAndGeneric()`: single `BaseMap` alone false; `BaseMap`+`MRA Map` true Generic; known master ancestor true; no role/unknown false; ensure parent `M_CharacterPBR` gives CharacterPBR even with no params.
- `TestSPMaterialSpecJsonAndLookup()`: build a fresh `FSPMaterialSpec` (no copy), add bindings/scalars/vectors, verify lookup helpers and `SPWriteMaterialJson` contains expected escaped name, role texture names, numeric formatting, and valid JSON shape (simple substring checks; no JSON parser in tests).
- Add `TestSilverPalaceMaterial()` call in `Tests/Main.cpp` after `TestCombinedExport`; add `SilverPalaceMaterialSpec.cpp` to `sources(MAIN)` in `Tests/tests.project` and `SilverPalaceMaterialTests.cpp` to `TEST_MAIN`.
- [ ] **Step 1: Write failing tests** (above; add file/project wiring).
- [ ] **Step 2: Run tests to verify fail** — `build.sh --tests --64` + `.\Tests\tests.exe`; expected missing header/symbols.
- [ ] **Step 3: Implement Spec + resolver + JSON export + `CMaterialParams::SP` wiring** as above.
- [ ] **Step 4: Run tests/build** — tests pass; then `build.sh --64` compiles app (resolver/export integration).
- [ ] **Step 5: Commit** — `git add ...; git commit -m "Add Silver Palace material spec, resolver and sidecar export"`.

---

### Task 2: UEViewer `SilverPalace.ush` shader and material binding

**Files:**
- Create: `Unreal/Shaders/SilverPalace.ush`
- Modify: `Unreal/UnRenderer.cpp` (`GL_NormalmapShader` SP branch, bind textures/units, feature defines, uniforms, split/selection; `UUnrealMaterial::SetMaterial` or `GL_NormalmapShader` dispatch; `SetupGL` effective spec state)
- Modify: `Unreal/Shaders.h` (regenerated by build via `Unreal/Shaders/make.pl` when `SilverPalace.ush` is added; do not hand-edit if build regenerates)
- Modify: `Core/CoreGL.h`/`Core/CoreGL.cpp` only if a max texture image unit accessor is needed (expose queried `GL_MAX_TEXTURE_IMAGE_UNITS` or clamp in `UnRenderer.cpp`).

**Interfaces / behavior:**
- In `UUnrealMaterial::SetMaterial`/`GL_NormalmapShader`: when `Params.SP != NULL`, compile/use `SilverPalace_ush` (per-material `GLShader` member already exists); else existing `Normal_ush`. On SP shader compile failure fall back to `GL_NormalmapShader` legacy path (or `BindDefaultMaterial`) without crashing.
- Texture binding: existing units 0..7; add extra SP units after them for `LBMask`, `WetMask`, `AnisoMask`, `EmissiveFireMask`, `GlitterMask`, `DistortionMap`, `HairGradient`, `HairMask`, `CrownLight`, `JitterNormal`, `Matcap`, `FaceLine`, `GlitterTexture`, `DripsTex`; query `GL_MAX_TEXTURE_IMAGE_UNITS` (cache value; fallback 8 if unavailable) and bind only role textures that fit; always bind BaseMap/Normal/MRA first; missing/unbound maps use white/black defaults/flags.
- Defines/uniforms: feature defines per master/roles (`SP_MASTER_*`, `SP_HAS_MRA`, `SP_HAS_LB`, `SP_HAS_FIRE`, `SP_HAS_WET`, `SP_HAS_ANISO`, `SP_HAS_GLITTER`, `SP_HAS_MATCAP`, `SP_HAS_FACE`, `SP_TWO_SIDED`), uniforms for scalar/vector params used by formulas + `spTime` (`appMilliseconds()/1000.0f` modulo/high precision) and existing lighting uniforms. Read parameters via helper `SPGetScalar(spec, "Name", Default)` / `SPGetVector`.
- Shader formulas (`SilverPalace.ush`, GLSL 1.20 compatible, use `gl_FrontFacing` for two-sided normal flip):
  - Base PBR: `BaseMap` RGB; normal map decode + BC5 Z reconstruction + DX green flip matching existing option; MRA `R=metallic, G=roughness, B=occlusion` (fallback scalar `Roughness`/`Specular` or defaults 0.0/0.55/1.0); GGX/Blinn specular + diffuse using key/fill/rim lights, AO, Fresnel 0.04; base color texture alpha used for opacity only when masked/opacity role exists.
  - Toon/fresnel: `LBMask` red/channels blend light/shade color offsets (`Color Offset in Light`/`Shade`), dividing line band from `DividingLine Offset/Width Hard/Light Offset/Shade Offset/Color`, fresnel rim from `Fresnel In Light/Shade Strength/Width/Smooth/Color`; apply mainly for Skin/CharacterPBR masters when masks/params exist.
  - Fire: `EmissiveFireMask` (R for EFMask, RGB for E/emissive maps) * fire color ramp `Fire Color 1/2/3` with scrolling `DistortionMap`/`Lava` noise and `Fire_TillingRG_SpeedBA`/`DistortionMap_TillingRG_SpeedBA`; scales `Fire Strength in Light/Shade`/`Fire_Emissive`; added emission; `Emissive` legacy fallback for non-SP.
  - Wet/rain: `WetMask` + `DripsTex` + `RainDrop` texture sample with tiling params (`Drop Tilling&Offset`, `Drips Tilling&Offset`, `Drop Scale`, `Trail Size`, `Drop Distortion`, `Drop Random Mask`); scroll by `spTime`; modulate roughness/base and add wet/drip sheen.
  - Hair/anisotropy: use `AnisotropyMask`/`HairMask`, `HairGradient`, `CrownLight`, `JitterNormal`, `HairShadowNoise`, tangent and `Aniso Roughness/Dirction` params; anisotropic highlight + hair shadow/gradient modulation.
  - Glitter: `GlitterMask` * animated `GlitterTexture`/noise with `Glitter1 Tilling&Offset/Speed/Seed/Smooth`; add view-dependent sparkle scaled `Glitter Strength`/`Glitter Highlight Strength`.
  - Eye/Face/Crystal: `Matcap` reflection-vector lookup + eye alpha/emissive/fake-shadow darkening; face line/opacity/emissive; crystal emissive/alpha; fallback generic PBR when roles missing.
- Blend/two-sided: in `UMaterialInstanceConstant::SetupGL` (or `SetMaterial` before shader) apply effective `Spec.BlendMode`, `Spec.TwoSided`, `Spec.bIsMasked`, `Spec.OpacityMaskClipValue` for SP materials (use existing `SetupUE3BlendMode`/`glAlphaFunc`); do not break non-SP override behavior. Unlit viewer mode (`lightingMode == 0`) still displays BaseMap * lightIntensity.
- Shader must compile with `glslang` / `GL_MakeShader` substitutions used by `Normal_ush`; if `GL_MakeShader` fails, log and fallback to legacy `Normal_ush` path without crashing.

**Steps:**
- [ ] Step 1: Add `SilverPalace.ush` + binding/setup logic; update shader generation; build app `build.sh --64`.
- [ ] Step 2: Verify existing test suite `Tests/tests.exe` and live smokes still pass; verify shader source included in `Unreal/Shaders.h` after build.
- [ ] Step 3: Optional live smoke with a Silver Palace material/model export under `scratch/m3probe2/sk` or local install if accessible (do not commit outputs); check no shader compile errors in `get_logs`, screenshot shows textured/base PBR material.
- [ ] Step 4: Commit — `git commit -m "Render Silver Palace materials with dedicated game shader"`.

---

### Task 3: Pure-Python Silver Palace material spec parser and UEFormat reader (with tests)

**Files:**
- Create: `Tools/Blender/io_import_scene_ueviewer/sp_material_spec.py`
- Create: `Tools/Blender/io_import_scene_ueviewer/ueformat_reader.py`
- Create: `Tools/Blender/tests/__init__.py` (if needed), `Tools/Blender/tests/test_sp_material_spec.py`, `Tools/Blender/tests/test_ueformat_reader.py`

**Interfaces:**
- `sp_material_spec.py` (must not import bpy/material_builder):
  - Constants/enums mirroring C++: role names (`base_map`, `normal_map`, `mra_map`, etc), master names (`character_pbr`, `skin`, `new_hair`, `face`, `eye`, `eye_matcap`, `eye_lens`, `iris_ring`, `crystal_shoes`, `hair_fire`, `generic`), aliases/classification functions.
  - `normalize_param_name(name)`, `is_mobile_param_name(name)`, `classify_master_name(name)`, `classify_texture_role(param_name, texture_name=None)`.
  - `class SPMaterialSpec` with fields `name, master, blend_mode, two_sided, is_masked, opacity_mask_clip, textures: dict[str,str], roles: dict[str,str], scalars: dict[str,float], vectors: dict[str,tuple], ancestors: list[str]`; `is_recognized()`, `find_texture(role)`, `get_scalar(name, default=None)`, `get_vector(name, default=None)`, `has_role(role)`.
  - `load_sp_material_spec(material_name, search_dirs)`: locate `<name>.spmat.json` (case-insensitive) in search dirs -> parse JSON via `parse_spmat_json(path)`; else parse `<name>.props.txt` + `<name>.mat` via `parse_props_text(text, parent_loader)` (merge parent chain recursively using parent object path basename in search dirs) and `parse_mat_text(text)` fallback; classify and return spec or `None` when no strict signature.
  - `parse_spmat_json(path)`, `parse_props_text(text, parent_loader=None)`, `parse_mat_text(text)`; props parser handles `Parent = Class'/Path/ParentName.ParentName'`, `ScalarParameterValues[N] = { ... ParameterInfo = { Name=... } ParameterValue = ... }`, `TextureParameterValues[N] = { ... ParameterValue = Texture2D'...' }`, `VectorParameterValues[N] = { ... ParameterValue = { R=..., G=..., B=..., A=... } }`, `BasePropertyOverrides { bOverride_BlendMode, BlendMode, bOverride_TwoSided, TwoSided, bOverride_OpacityMaskClipValue, OpacityMaskClipValue }`; use values actual game sample format; parse `Other[...] = Tex` from mat as texture fallback.
  - `build_sp_feature_recipe(spec)` pure helper returning dict of feature flags / role presence (`pbr`, `mra`, `fresnel`, `fire`, `wet`, `aniso`, `glitter`, `hair`, `eye`, `face`, `crystal`) and tuning defaults for material builder/tests.
- `ueformat_reader.py` (must not import bpy):
  - `class UEModelFormatError(ValueError)`.
  - `parse_uemodel_bytes(data: bytes) -> dict` and `read_uemodel(path) -> dict`: parse magic `UEFORMAT`, identifier `UEMODEL`, version (accept 10), object name/path strings (int32 byte length + UTF-8 bytes), compressed flag (u8), if compressed read string method (`GZIP`), int32 uncompressedSize, int32 compressedSize, compressed bytes; decompress via `gzip.decompress` and verify uncompressed size; parse root attribute set (int32 count; each string name, int32 byte size, bytes); return structured dict/`UEModel` containing `name, path, version, lods, skeleton, compressed`.
  - Parse attrs: `LODS` -> list of `{name, vertices: [(x,y,z)], normals: [(sign,nx,ny,nz)], tangents: [(x,y,z)], uv_sets: [(name, [(u,v)])], indices: [u32], colors: [(channelName, [(r,g,b,a)])], materials: [(name,path,first_index,num_faces)], weights: [(bone_index,vertex_index,weight)], morph_targets: [{name, vertices: [(pos_delta, normal_delta, vertex_index)]}]}`; `SKELETON` -> `{metadata, bones: [{name,parent_index,position,rotation,scale}], sockets: [{name,bone,position,rotation,scale}], virtual_bones: [(source,target,name)]}`; decode ints/floats little-endian; bounds-check all lengths/counts (reject negative/overlarge > sane limits; truncated raises `UEModelFormatError`).
- Tests:
  - `test_sp_material_spec.py`: normalization/mobile; role alias table; signature strictness (single BaseMap not recognized; BaseMap+MRA recognized Generic; known master CharacterPBR recognized); parse synthetic `.spmat.json`; parse synthetic `.props.txt` matching actual format with parent chain + overrides + blend/two-sided; `.mat` fallback; feature recipe flags per master; malformed JSON handling.
  - `test_ueformat_reader.py`: construct synthetic UEMODEL bytes in test using helper writer (strings/ints/floats/attrset) for static mesh + skeletal mesh with 2 UV sets/colors/weights/morphs/sockets; parse and assert counts/values; GZIP-compressed variant; truncated/bad magic/invalid version/oversized count raise `UEModelFormatError`; optional parse real local `scratch` `.uemodel` only if exists (skip otherwise).
  - Add pure tests runnable via `python -m unittest discover -s Tools/Blender/tests -p "test_*.py" -v` (tests add add-on dir to `sys.path` and import pure modules; never import `__init__.py`/bpy).
- [ ] Step 1: Write failing Python unittest files for both modules; run command expected ImportError/failures.
- [ ] Step 2: Implement pure modules; run tests expected all pass.
- [ ] Step 3: Optional sanity run parser on `scratch/m3probe2/sk/.../MI_AshleyDefault_C_Body01_A.props.txt` and `dist/silverpalaceExport/.../MIT_CharacterPBR.props.txt` (read-only; assert BaseMap/NormalMap/MRA/params/roles resolved; do not commit game data).
- [ ] Step 4: Commit — `git add Tools/Blender/io_import_scene_ueviewer/sp_material_spec.py Tools/Blender/io_import_scene_ueviewer/ueformat_reader.py Tools/Blender/tests; git commit -m "Add Silver Palace material spec and UEFormat parsers for Blender"`.

---

### Task 4: Blender Silver Palace material node builder and tuning integration

**Files:**
- Create: `Tools/Blender/io_import_scene_ueviewer/sp_material_nodes.py` (bpy module)
- Modify: `Tools/Blender/io_import_scene_ueviewer/material_builder.py` (`setup_material_for_object` dispatch to SP builder; `update_material_shader_params` update SP tuning; keep legacy path)
- Modify: tests if pure `sp_material_spec.build_sp_feature_recipe` used; no bpy unit tests unless a stub is added.

**Interfaces / behavior:**
- `sp_material_nodes.build_silverpalace_material(material, spec, search_dirs, options)`:
  - Resolve texture files using `material_builder.find_texture_file`; load images via `material_builder.load_image` with correct colorspace (BaseMap/Emissive/Glitter/FaceLine sRGB; MRA/Normal/Masks Non-Color).
  - Build Principled BSDF + explicit node groups/inputs (convert to Blender 4.2+ socket names with existing `get_principled_socket` helper):
    * Base PBR: BaseMap -> Base Color; NormalMap -> existing normal converter group -> Normal Map -> Normal; MRA -> Separate Color: R -> Metallic, G -> Roughness, B -> Ambient Occlusion (mix into Base Color/Principled), fallback scalar params/defaults.
    * Lighting blend/Fresnel: node math using `LBMask` + NdotL/Fresnel (Blender `ShaderNodeLayerWeight`/`Geometry` Normal/Incoming, `ShaderNodeVectorMath` dot) blending `Color Offset in Light/Shade`, dividing-line band, Fresnel rim colors; exposed group inputs for Specular Scale/Roughness Offset/Emissive Multiplier/blend override.
    * Fire: EmissiveFireMask (R/RGB) * noise/distortion UV mapping scrolled with `SP_Time` (Value node driver `frame / 24.0`; static-safe fallback if driver fails) * Fire Color 1/2/3 ramp/constants -> Emission Color/Strength.
    * Wet/rain: WetMask + Drips/RainDrop texture mapping, tiled/offset/scrolled; mix darkening/wet roughness and additive highlights.
    * Hair/anisotropy: HairGradient/HairMask/CrownLight/JitterNormal/HairShadowNoise + anisotropy params; modulate base color/normal/specular; Anisotropy mask for Body.
    * Glitter: GlitterMask * animated GlitterTexture/noise -> additive emission/specular sparkle with camera/view-dependent factor.
    * Face/Eye/Crystal: FaceLine/alpha/emissive; Matcap reflection-vector mapping via Geometry Normal/Incoming `VectorMath` + Mapping -> Image -> mix into color; eye fake shadow darkening/lens alpha; crystal emissive/alpha.
  - Set material blend/two-sided/alpha clip from `spec`: `use_backface_culling = not spec.two_sided`; `blend_method`/surface_render_method` for masked/translucent; connect Alpha from mask/BaseMap/opacity as appropriate; expose node names prefixed `SP_` and store `material["ueviewer_sp_material"] = 1` / master kind custom props; preserve Principled outputs so legacy tuning works.
- `material_builder.setup_material_for_object`: for each slot material, call `sp_material_spec.load_sp_material_spec(mat.name, search_dirs)`; if returns recognized spec -> `sp_material_nodes.build_silverpalace_material(...)`; else existing `.mat` heuristic path unchanged. Avoid circular imports (import sp module inside function or safe top-level since pure).
- `material_builder.update_material_shader_params`: if material has `ueviewer_sp_material` or SP nodes, call `sp_material_nodes.update_sp_material_tuning(material, options)` which updates exposed SP group/node inputs for specular scale, roughness offset, emissive multiplier, normal invert/reconstruct toggles, blend method; keep legacy behavior for other materials.
- [ ] Step 1: Write a small pure-Python test for `sp_material_spec.build_sp_feature_recipe` (if not in Task 3) and verify no bpy import at module load for pure modules (`python -c "import ..."` with sys.path only, ensure `bpy` not required). Optionally add a bpy-stub smoke script? Not required; write code carefully.
- [ ] Step 2: Implement `sp_material_nodes.py` + material_builder dispatch/tuning; syntax-check all Python files with `python -m py_compile Tools/Blender/io_import_scene_ueviewer/*.py` (py_compile doesn't import bpy).
- [ ] Step 3: Run Python unittest suite; expected pass.
- [ ] Step 4: Commit — `git commit -m "Build Silver Palace material node graphs in Blender"`.

---

### Task 5: Native `.uemodel` Blender importer and Silver Palace auto-import UI

**Files:**
- Create: `Tools/Blender/io_import_scene_ueviewer/ueformat_import.py` (bpy importer using `ueformat_reader`)
- Modify: `Tools/Blender/io_import_scene_ueviewer/operators.py` (new Silver Palace import operator; extend folder import to `.uemodel`; shared auto-import helper)
- Modify: `Tools/Blender/io_import_scene_ueviewer/ui.py` (Silver Palace import button/options)
- Modify: `Tools/Blender/io_import_scene_ueviewer/__init__.py` (properties/operator/menu/registration; version 1.4.0)
- Modify: `Tools/Blender/io_import_scene_ueviewer/blender_manifest.toml` (version/tagline/description)
- Modify: `Tools/Blender/README.md` (Silver Palace auto-import, .uemodel, material features, limitations, install/package version)
- Modify: `Tools/Blender/package.bat` if versioned zip filename check; regenerate `Tools/Blender/ueviewer_blender_plugin.zip` via `package.sh` (or zip helper) and commit updated zip if tracked.

**Interfaces / behavior:**
- `ueformat_import.import_uemodel_file(context, filepath, scale=0.01, auto_setup_materials=True, options=None, search_dirs=None, custom_dir=None)`:
  - Parse via `ueformat_reader.read_uemodel`; build Blender mesh from LOD0 (vert/normal/tangent if custom normals? use `mesh.from_pydata` + UV layers + color attributes + material slots; apply coordinate transform consistent with UEFormat v10 Blender importer—document chosen mirror/axis and keep configurable; apply `scale` option to geometry/armature).
  - Create armature if skeleton bones exist: one edit bone per bone using parent hierarchy and UEMODEL local transforms, roll/orientation consistent; bind mesh via vertex groups from weights (bone names) + Armature modifier; parent mesh to armature; preserve objects in returned `new_objs/mesh_objs/armature_obj`.
  - Create shape keys from morph targets (relative to Basis) if present; set active UV layer; vertex colors as color attributes; face material indices from material sections.
  - Create materials named from sections; call `material_builder.setup_material_for_object`/`sp_material_nodes` with search dirs (sidecar/props/textures in model dir/parent export tree). Keep static meshes without armature.
  - Raise/report clean error on malformed uemodel; no partial orphan cleanup failures.
- `operators.py`:
  - New `UEVIEWER_OT_import_silverpalace(bpy.types.Operator, ImportHelper)` id `import_scene.ueviewer_silverpalace`, filter `*.uemodel;*.psk;*.pskx`; options: mesh_scale, auto_setup_materials, import_sibling_meshes, auto_frame_view, animation_mode; dispatch `.uemodel` -> native importer, PSK/PSKX -> existing `import_psk_with_external_addon`; locate sidecars/textures via `material_builder.collect_search_directories`; set `props.last_imported_folder`; store `ueviewer_folder`; import sibling models in folder when enabled; optional PSA animations using existing helpers; frame viewport.
  - Extend `UEVIEWER_OT_import_folder` scan to include `.uemodel` files alongside `.psk/.pskx`, import via shared helper, associate animations; keep existing PSK/PSA behavior; add `silverpalace_auto`? Existing `import_folder` imports all models; ensure it finds `.uemodel`.
  - Keep `UEVIEWER_OT_import_psk` behavior; optionally allow filter `.uemodel`? Add separate operator instead; register in `__init__.py` classes and `menu_func_import` (e.g. "Silver Palace Model (UEViewer) (.uemodel, .psk, .pskx)"); add UI N-panel button "Import Silver Palace Model..." and folder import mention `.uemodel`.
- Validation/verification:
  - `python -m py_compile Tools/Blender/io_import_scene_ueviewer/*.py`; Python unittests pass.
  - `python` smoke load pure modules/operators? Cannot import bpy; optionally create a minimal bpy stub? Not required; review code for Blender APIs.
  - C++ build/tests; Node tests; all 6 live smokes; cleanup status; no leftover artifacts.
  - Optional manual in Blender not installed; document in final message.
- [ ] Step 1: Implement `ueformat_import.py` + operators/init/manifest/README; update zip version/package script; commit.
- [ ] Step 2: Run Python compile/unit tests, C++ build/tests, Node/live smokes, cleanup checks; commit if further fixes.
- [ ] Step 3: Final whole-branch review per workflow.

---

## Self-review notes

- Spec coverage: C++ spec/resolver/sidecar (Task 1), UEViewer shader/feature rendering (Task 2), pure Python parsers/tests (Task 3), Blender material node graph/tuning (Task 4), Blender .uemodel/auto-import/UI/docs/package/verification (Task 5).
- Known limitation documented in spec: cooked assets do not expose readable UE5 graphs/HLSL; shader/model behavior reconstructed from real game parameters/textures; post-processing/outlines/world effects out of scope.
- Tests avoid game files in git and do not require Blender installation for pure logic; bpy integration relies on syntax checks + existing live UEViewer smokes + manual verification.
- Tasks use deterministic functions/names; no new dependencies.
