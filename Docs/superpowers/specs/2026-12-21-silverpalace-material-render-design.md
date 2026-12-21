# Silver Palace game-material rendering and Blender auto-import design

Date: 2026-12-21
Status: Pending approval after builder check (True UE5 shader replication direction approved)
Repo: `C:\Users\Kem\Documents\Coding\UEViewer` (branch `feature/silverpalace-material-render` from `master`)

## Intent and why

The user wants Silver Palace models to look like the game when viewed/exported:
- In the classic C++/ImGui UEViewer 3D view, materials should use the real
  Silver Palace material data instead of the current heuristic `.mat`/shader
  approximation.
- The Blender add-on under `Tools/Blender/io_import_scene_ueviewer` should
  auto-import Silver Palace models (including combined exports) with the same
  material setup, textures, rig and animation support.

The user selected **True UE5 shader replication**: investigate the actual game
files, implement the real material feature set rather than generic PBR guesses,
and update both UEViewer and Blender. This design scopes that effort to the
Silver Palace character material families visible in the game and used by the
character models (Body/Cloth, Skin, Hair, Face, Eye/Lens, CrystalShoes,
HairFire) plus a safe generic fallback. World/foliage/effects/post-processing
material families and a full Unreal renderer replacement remain out of scope.

## What was verified in the game files (recon)

Existing game export samples (for example the previously extracted Ashley
body/skin materials under `scratch/m3probe2/sk` and the character/maser
material dump under `dist/silverpalaceExport`) show the real material data:

- `MI_AshleyDefault_C_Body01_A/B01/B02/C` and
  `MI_AshleyDefault_C_Skin01_A` are MaterialInstanceConstant chains ending at
  `MIT_CharacterPBR...` / `MIT_Skin` -> `M_CharacterPBR` / `M_Skin`.
- Their `.props.txt` files contain the actual effective parameters, e.g.
  texture parameters `BaseMap`, `MRA Map` / `Skin Mask`, `NormalMap`,
  `Lighting Blend Mask`, `Anisotropy Mask`, `Wet Mask`, `Glitter Mask`,
  `Emissive Fire Mask`, `Drips Tex`, `Distortion Map`; scalar parameters
  (roughness, specular, Fresnel strengths, dividing-line settings, fire/glitter/
  rain strengths and tilings); and vector parameters (color offsets, Fresnel
  colors, fire colors, glitter colors, outline color).
- The actual textures exist and carry distinct channels, e.g.
  `T_AshleyDefault_Body01_A_MRA` (M/R/A-like channels), `LBMaskSP`,
  `AnisoMaskSP`, `WetMaskSP`, `EFMask`, `GlitterMask`; skin equivalents
  `T_AshleyDefault_Skin01_A_MRA`, `LBMaskPS`, `WetMaskSP`, `E`.
- Hair/Face/Eye master material trees (`M_NewHair`, `M_Face`, `M_Eye`,
  `M_EyeMatcap`, `M_IrisRing`, `M_CrystalShoes`, `M_HairFire2*`) are
  present in the same export tree with parameter names such as `M_Gradient`,
  `T_HairMask`, `T_CrownLight`, `T_Jitter_Combined_N`,
  `T_HairShadowNoise`, `T_NPC_C_FaceLine_002`, matcap textures and eye
  transparency/fake-shadow settings.
- UEViewer's current `UMaterialInstanceConstant::GetParams` only applies
  loose heuristic matching to `TextureParameterValues` and drops MRA/masks and
  scalars/vectors; its `.mat` exporter writes only Diffuse/Normal/Specular/
  Opacity/Emissive/Other; its GLSL `Normal.ush` has only a single diffuse,
  normal, spec/specpower, opacity, emissive, cubemap and mask path.
- The Blender add-on reads only `.mat` (not `.props.txt` or the mask roles),
  ignores MRA/masks/parameters, builds a generic Principled tree, and only
  imports PSK/PSKX; it does not import `.uemodel`.

**Source limitation found:** cooked Silver Palace material packages do not
expose a readable UE5 material graph or HLSL in UEViewer's loader
(`Expressions`/`CachedExpressionData` parse empty for the exported master
materials). The implementation therefore reconstructs the game material
formulas from the real parameter/texture channel semantics and the Silver
Palace master-material parameter set, implements them as matching GLSL/Blender
shader programs, and validates the result visually against game-derived
reference renders. It does **not** execute Unreal's compiled shader bytecode;
pixel-identical engine output including post-processing/outlines is not
claimed.

## Goals

- Resolve complete Silver Palace material parameter sets through the
  `UMaterialInstance` parent chain (textures, scalars, vectors, blend mode,
  two-sided, masked, opacity clip) and expose them to both UEViewer and export.
- Write a versioned `.spmat.json` sidecar next to `<material>.mat` with all
  resolved textures/parameters/roles while keeping existing `.mat` and
  `.props.txt` output and texture export unchanged.
- Implement a Silver Palace material shader in UEViewer (`SilverPalace.ush`)
  covering the character material feature set: PBR base/normal/MRA, Fresnel
  and dividing-line/toon lighting blend, emissive fire mask with animated
  distortion, wet/rain/drips overlay, anisotropy, glitter sparkle, hair
  anisotropy/gradient/mask, face line/opacity, eye/matcap/lens/fake-shadow,
  two-sided and alpha-mask/translucent handling; fall back to the existing
  `Normal.ush` path for unsupported materials.
- Upgrade the Blender material builder to read `.spmat.json` (and fall back to
  `.props.txt` + `.mat` for older exports) and build a matching node network
  (Principled BSDF + mask/mix/additive node groups + animated drivers where
  supported) so Silver Palace materials look like the UEViewer/game model.
- Add automatic Silver Palace model import in Blender: native `.uemodel`
  (UEFormat v10) parser/importer plus the existing PSK/PSKX importer path,
  auto-discovering sibling `.spmat.json`/`.props.txt`/`.mat`/textures, rig,
  morphs and animations; combined models and multi-part character exports
  should import in one action.
- Keep existing non-Silver Palace material behavior and existing Blender
  add-on features intact.

## Non-goals / anti-goals

- No full Unreal Engine 5 renderer/HLSL/bytecode execution inside UEViewer.
- No world/landscape/foliage/effects/post-processing/outline-pass parity; no
  scene/weather simulation; only material-parameter-driven effects.
- No changes to geometry exporters (glTF/PSK/UEMODEL bytes) except material
  sidecar generation.
- No game files, keys, extracted textures or screenshots committed to the repo;
  tests use synthetic data or temporary/files outside git.
- No new npm/pip/Blender dependencies; add-on remains zero-new-dependency
  Python, Node MCP tests unaffected.

## Approaches considered

1. **True UE5 shader replication (selected by user).** Resolve real game
   parameters and implement the Silver Palace character material feature set
   in both UEViewer GLSL and Blender nodes, with game-derived textures/masks and
   animation. Highest fidelity; largest implementation and validation effort.
   Bounded to character materials because cooked shader graph/HLSL is not
   available and a full UE5 renderer rewrite is out of scope.
2. **Extend existing heuristic `Normal.ush` only.** Small change, keeps
   current shader but cannot represent MRA/masks/Fresnel/fire/wet/glitter/hair/
   eye behavior; rejected as insufficient for the request.
3. **Import glTF/UEFormat into Blender with generic PBR.** Quickest path for
   geometry/texture import but does not reproduce the game material response
   or fix UEViewer's 3D view; rejected.

## Design

### 1. Shared Silver Palace material model (C++)

Add a material resolver independent of OpenGL/ImGui (under
`Unreal/UnrealMaterial/`), with pure mapping/serialization helpers unit-tested
without `RENDERING`:

- `FSPMaterialSpec` (or equivalent):
  - master kind: `CharacterPBR`, `Skin`, `NewHair`, `Face`, `Eye`,
    `EyeMatcap`, `EyeLens`, `IrisRing`, `CrystalShoes`, `HairFire`,
    `Generic`;
  - effective `BlendMode`, `TwoSided`, `bIsMasked`, `OpacityMaskClipValue`;
  - resolved named texture bindings (parameter name -> texture object/name and
    semantic role: BaseMap, NormalMap, MraMap, LightingBlendMask, WetMask,
    AnisotropyMask, EmissiveFireMask, GlitterMask, GlitterTexture,
    DistortionMap, DripsTex, SkinMask, HairGradient, HairMask, CrownLight,
    JitterNormal, HairShadowNoise, FaceLine, Matcap, FlowMap, LavaNoise,
    RainDropTexture, others);
  - effective scalar map (name -> float) and vector map (name ->
    FLinearColor) resolved through the parent chain.
- Resolution rules:
  - Walk `Parent` chain from root to leaf; collect
    `TextureParameterValues`, `ScalarParameterValues`,
    `VectorParameterValues` overriding by parameter name (`GetName()`,
    case-insensitive normalized names; prefer non-`Mobile` variants when both
    exist).
  - Resolve `BasePropertyOverrides` across the chain (root
    `UMaterial3::BlendMode/TwoSided/bIsMasked/OpacityMaskClipValue` and
    overrides) so the effective blend/two-sided/clip values are used.
  - Classify master kind by ancestor object/parameter signatures (not only
    name), map role aliases: e.g. `BaseMap`/`Base Color` -> BaseMap,
    `NormalMap` -> NormalMap, `MRA Map`/`Skin Mask`/`MRA` -> MraMap,
    `Lighting Blend Mask`/`LBMaskPS` -> LightingBlendMask,
    `Anisotropy Mask` -> AnisotropyMask, `Wet Mask` -> WetMask,
    `Emissive Fire Mask` -> EmissiveFireMask, `Glitter Mask` -> GlitterMask,
    `M_Gradient`/`HairGradient` -> HairGradient, etc. Unrecognized
    materials keep existing `CMaterialParams` behavior.
  - **Activation (resolved):** activation is signature-based, not game-path
    gated, so the same rule works in UEViewer, exported folders and Blender
    without game identity. A material is a Silver Palace material when its
    ancestor/master chain matches a known SP master signature
    (`CharacterPBR`, `Skin`, `NewHair`, `Face`, `Eye`/`EyeMatcap`/
    `IrisRing`, `CrystalShoes`, `HairFire`) **or** it carries at least two
    distinctive SP parameter roles (for example `BaseMap` + `MRA Map`/
    `Skin Mask`, or `Lighting Blend Mask` + `Anisotropy Mask`/`Wet Mask`/
    `Emissive Fire Mask`). It applies to any asset (character, prop, weapon)
    using those materials. Materials that match no strict signature keep the
    legacy `Normal.ush`/`.mat` path.
  - **`Generic` meaning (resolved):** `Generic` is a recognized SP-like
    material that has a partial standard role set (at least BaseMap/Normal or
    equivalent) but no known SP master ancestor. It still gets a
    `.spmat.json` sidecar, runs through the SP shader's generic PBR feature
    subset in UEViewer, and builds the SP generic node graph in Blender.
    Materials with no SP signature at all produce no SP spec/sidecar and use
    the legacy path.
  - Cache the runtime spec per material pointer (static map/TArray in
    `UnRenderer.cpp`) and expose a pointer through `CMaterialParams` (NULL for
    non-SP materials; no non-trivial fields added to `CMaterialParams`).
- Export: `ExportMaterial` writes `<Name>.spmat.json` when a Silver Palace
  spec is recognized, with `formatVersion: 1`, name, class/parent path,
  master kind, blend/two-sided/clip, `textures` map (parameter -> texture name),
  `roles` map (role -> texture name), `scalars` map, `vectors` map. Existing
  `.mat`, `.props.txt`, and referenced-texture export remain; all role
  textures are already collected by `AppendReferencedTextures`.

### 2. UEViewer 3D renderer

- Add `Unreal/Shaders/SilverPalace.ush` (generated into `Unreal/Shaders.h` via
  `make.pl`), compiled only for materials with `SP` spec; keep `Normal.ush`
  for all other materials.
- Extend shader parameter binding:
  - `CMaterialParams` gains `const FSPMaterialRuntime* SP` (NULL default).
  - `GL_NormalmapShader` selects the SP shader when `Params.SP != NULL` and
    sets feature defines (e.g. `SP_MASTER_SKIN`, `SP_MASTER_HAIR`,
    `SP_FACE`, `SP_EYE`, `SP_CRYSTAL`, `SP_FIRE`) plus uniforms for scalar/
    vector parameters and `spTime` (elapsed seconds from `appMilliseconds()`).
  - Bind SP role textures on additional fragment texture units after the
    existing units, querying `GL_MAX_TEXTURE_IMAGE_UNITS` (via CoreGL) and
    dropping optional maps gracefully if the limit is lower; always keep
    BaseMap/Normal/MRA.
  - Ensure effective two-sided/blend/mask state from the resolved spec is
    applied in `SetupGL` (including inherited overrides).
- Feature formulas in `SilverPalace.ush` (GLSL 1.20 compatible; shared with
  Blender semantics below):
  - **Base PBR:** `BaseMap` RGB, normal decode + BC5-Z reconstruction /
    DirectX green flip consistent with existing texture handling; MRA channels
    `R=metallic`, `G=roughness`, `B=occlusion` (verified from exported
    texture channel ranges; fallback to scalar roughness/specular when absent);
    GGX-style specular + diffuse using the viewer's key/fill/rim lights and
    AO; Fresnel dielectric term; two-sided normal flip via `gl_FrontFacing`.
  - **Lighting blend / toon:** use `LightingBlendMask` + view-dependent
    N·L/N·V ramp to mix `Color Offset in Light` and `Color Offset in Shade`,
    apply `DividingLine Color/Offset/Width` band and `Fresnel In Light/Shade
    Strength/Width/Smooth/Color` rim terms; skin/master-specific weights.
  - **Emissive fire:** sample `EmissiveFireMask` (R for `EFMask`, RGB for
    `E`-style masks) and `DistortionMap`/`Lava` noise scrolled by
    `Fire_TillingRG_SpeedBA`/`DistortionMap_TillingRG_SpeedBA` and
    `spTime`; ramp through `Fire Color 1/2/3`, scale by
    `Fire Strength in Light/Shade` / `Fire_Emissive`; additive emission.
  - **Wet/rain:** sample `WetMask` + `Drips Tex` / rain-drop/normal textures
    with `Drop Tilling&Offset`, `Drips Tilling&Offset`, `Drop Scale`,
    `Trail Size`, `Drop Distortion`, etc.; scroll with `spTime`; modulate
    roughness/base color and add subtle wet highlights/drip streaks.
  - **Anisotropy / hair:** use `AnisotropyMask` / `HairMask` + tangent and
    `HairGradient` + `CrownLight` + `JitterNormal`/aniso params to stretch
    the specular highlight along the hair/tangent direction and add hair
    shadow/gradient modulation; `HairShadowNoise` darkens roots/shadow.
  - **Glitter:** `GlitterMask` * animated `GlitterTexture`/noise driven by
    `Glitter1 Tilling&Offset`/speed/seed and view-light dependence; add
    highlight sparkles scaled by `Glitter Strength`/`Glitter Highlight
    Strength`.
  - **Face/Eye/Crystal/Shoes:** face line/opacity + emissive; eye matcap via
    reflection-vector matcap lookup plus iris/eye alpha and fake shadow darkening;
    crystal/shoes emissive/alpha and standard PBR fallback; HairFire overlays
    the fire model.
  - All textures/params optional with safe defaults; unlit viewer mode still
    shows BaseMap; shader compile failure falls back to existing
    `Normal.ush`.
- Lighting: reuse the viewer's existing 3-light setup and unlit/lighting mode
  controls; material response uses those lights; game-global environment and
  post effects are not simulated.

### 3. Blender add-on auto-import and materials

Files under `Tools/Blender/io_import_scene_ueviewer`:

- New pure-Python (no `bpy`) `sp_material_spec.py`:
  - `load_sp_material_spec(material_name, search_dirs)` reads
    `<name>.spmat.json`, falls back to parsing `<name>.props.txt` and
    `.mat` (including parent-chain lookup when the JSON is absent), returning
    the same conceptual spec (master kind, blend/two-sided/clip, roles,
    textures, scalars, vectors). Texture lookup reuses the existing
    `find_texture_file`/global index logic.
- New pure-Python `ueformat_reader.py`: parse UEFormat v10 `.uemodel`
  header/attributes: LODs (vertices, normals, tangents, UV sets, indices,
  vertex colors, materials, weights, morph targets), skeleton bones/sockets/
  virtual bones, GZIP compression, little-endian strings (int32 byte length,
  no terminator), and object name/path; return an in-memory structure.
- `material_builder.py`:
  - Keep existing legacy path for non-SP materials.
  - Add `build_silverpalace_material(mat, spec, search_dirs, options)` using
    Principled BSDF + reusable node groups for the same feature formulas as
    `SilverPalace.ush` (base PBR/MRA, normal conversion, lighting blend
    Fresnel/toon ramp, emissive fire, wet/rain, anisotropy/hair, glitter,
    face/eye/matcap; two-sided/alpha blend/clip settings). Use texture
    coordinate/mapping nodes for tilings and a `SP_Time` value node with a
    simple `frame / 24` driver for animated effects when Blender allows it
    (static-safe if drivers are disabled). Parameters map by normalized game
    name; missing textures default safely.
  - Expose material setup for existing PSK/PSKX imports and imported
    `.uemodel` meshes. Keep existing live tuning sliders working for legacy
    materials, and make them affect SP materials too: wire `specular_scale`,
    `roughness_offset`, `emissive_multiplier`, normal invert/reconstruct and
    blend-method override into explicit SP node-group inputs (or driver-free
    node values) that `update_material_shader_params` updates live; raw game
    scalar/vector parameters remain preserved in the sidecar/spec. No new
    per-parameter UI is required in this pass.
- New Blender operators/menus in `operators.py`, `ui.py`, `__init__.py`:
  - `Import Silver Palace Model (.uemodel / .psk / .pskx)`: selects a model
    file (or multi-file), imports geometry/skeleton via native `.uemodel`
    parser or existing PSK/PSKX importer, auto-detects sibling
    `.spmat.json`/`.props.txt`/`.mat`/textures, applies SP materials, auto
    imports sibling parts (body/hair/face/weapon) when enabled, and optionally
    imports PSA animations/frames viewport.
  - Extend folder import to discover `.uemodel` alongside PSK/PSKX; expose a
    dedicated "Silver Palace Auto Import" section/operator; keep existing
    operators working.
  - Bump add-on/manifest version (e.g. 1.4.0), update `Tools/Blender/README.md`
    and rebuild tracked plugin zip via `package.sh`/script if appropriate.
- Coordinate/scale conventions for `.uemodel`: apply UEFormat v10 importer
  mirror/axis conventions consistently with the official UEFormat Blender
  importer (document exact transform in code); expose existing mesh scale
  control; verify imported body shape/materials against UEViewer view.

### 4. Testing and verification

- C++ unit tests (non-rendering helper functions): parameter role
  normalization/mapping, parent-chain override precedence, JSON serialization/
  escaping, master classification, fallback behavior.
- Python unit tests (system Python 3.13, no bpy): `.spmat.json` parse,
  `.props.txt`/`.mat` fallback + parent merge, role mapping, UEFormat v10
  parser on synthetic binary data (uncompressed + GZIP, static/skeletal, morph/
  socket), and SP material classification/decision tables.
- Build app/tests (`build.sh --64`, `build.sh --tests --64`), run
  `Tests/tests.exe`, Node tests and existing live smokes; ensure no leftover
  processes/config/discovery files.
- Optional local verification with previously exported Silver Palace sample
  materials under `scratch/m3probe2/sk` (outside git) or the local game if
  available: compare UEViewer screenshots/Blender setup against game-derived
  reference appearance. Blender isn't installed in this environment, so the
  Blender UI/operator code must be import-safe and pure logic unit-tested;
  manual Blender verification is an optional confirmation step.

## What is left to the builder

- Exact C++ file split between pure resolver/JSON helpers and rendering
  `UnRenderer.cpp` hooks; exact texture unit allocation/limit query.
- Exact GLSL 1.20 formulas/constants for each mask/effect, tuned against game
  samples; keep them in one documented block shared conceptually with Blender.
- Exact native `.uemodel` -> Blender mesh/armature creation details (bone
  rest transforms, coordinate conversion, shape keys/weights) and node-group
  construction helpers; ensure Blender 4.2+ API compatibility.
- Test fixture details for synthetic `.spmat.json`/`.props.txt`/`.uemodel`
  data and packaging version updates.

## Approved direction

- User chose **True UE5 shader replication** over approximate material parity
  or Blender-focused-only work: inspect game material files, implement accurate
  Silver Palace material rendering in both the UEViewer 3D view and Blender
  auto-import, accepting that cooked assets limit exact bytecode replication.

## Builder-check rulings (calls made by the author)

- Activation is strict signature-based (known SP master or >=2 distinctive SP
  roles), not game-path gated; any asset using those materials is covered.
- `Generic` is a recognized SP-like partial spec with generic PBR SP path;
  no-signature materials stay legacy.
- Existing tuning sliders remain live for legacy materials and also adjust SP
  materials through explicit SP node-group inputs; no new per-parameter UI in
  this pass.
