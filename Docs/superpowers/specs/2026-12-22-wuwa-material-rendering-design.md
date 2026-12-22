# Wuthering Waves material rendering and Blender support design

Date: 2026-12-22
Status: Pending approval
Repo: `C:\Users\Kem\Documents\Coding\UEViewer` (branch `master`)

## Intent and why

The user wants Wuthering Waves (WuWa) models to render like the game in both UEViewer and Blender.
The current WuWa paths are only a stopgap:

- `SPResolveMaterial` in `Unreal/UnrealMaterial/SilverPalaceMaterial.cpp` explicitly returns `NULL` for
  `GAME_WutheringWaves`. No `.spmat.json` is emitted for WuWa materials, and the C++ viewer falls
  back to the legacy `Normal.ush` path (diffuse + normal + a few heuristic slots).
- The Blender add-on recognizes WuWa and wires `MainTex`, `Normal_Roughness_Metallic` and
  `MatCapTex`, but mostly builds the simple Silver Palace graph. It ignores static switches, most
  root-material defaults, auxiliary texture slots and most WuWa scalar/vector parameters.
- The real WuWa assets carry a large amount of usable material data: parent chains, texture
  parameters, scalar parameters, vector parameters and `StaticSwitchParameters`. A single
  `M_CharV2_Com` master covers body/cloth/skin, hair/bangs and face through switches and texture
  families; `M_Char_Eye`, `M_CharacterOutline`, `M_WriteStencil`, weapon and effect materials add
  other families.

The user selected **all WuWa assets** (not only one character). The goal is a single, data-driven
WuWa material model used by both the viewer shader and the Blender node builder, with known
character families implemented in detail and every other WuWa material covered by a generic
parameter/role-driven path. Unknown parameters and unknown texture slots are preserved in the
sidecar even when a renderer has no visual rule for them yet.

**Source limitation:** cooked WuWa packages contain material instances and master parameter
definitions, but not a readable UE material graph or HLSL. UEViewer cannot execute the compiled
shader bytecode. The implementation therefore reconstructs the material response from the real
parameters, static switches, texture channel conventions and publicly documented WuWa shader
analysis. Exact pixel parity with the in-game renderer (including post-processing, screen-space
shadows, TAA/upscaling, outlines/stencil passes and weather/particle systems) is not claimed.
Viewer and Blender should agree with each other for the same resolved material data and lighting
setup, and should be visually close to the game's material look.

## What was verified in the game files (recon)

The existing Anna export under `scratch/munin_probe/wuwa_anna_export` (ignored scratch data) shows:

- Material instance props include full `ScalarParameterValues`, `VectorParameterValues`,
  `TextureParameterValues`, `StaticParameters/StaticSwitchParameters` and
  `BasePropertyOverrides`. Parent chains are exported recursively and are resolvable from
  `.props.txt` files.
- Root material props such as `M_CharV2_Com.props.txt` store defaults in
  `CollectedScalarParameters` (`{ Value=..., Name=... }`),
  `CollectedVectorParameters` (`{ Value={R,G,B,A}, Name=... }`) and
  `CollectedTextureParameters` (`{ Texture=Texture2D'...', Name=... }`), not in the
  instance-style `ParameterInfo/ParameterValue` blocks. The current parser misses these,
  so merged values for a material can be incomplete even when the parent props exist.
- Static switches are real behavior controls, including `UsePBR`, `UseTypeMask`,
  `UseRegionID`, `UseRampColor`, `UseRampIDMask`, `UseMainTexA`, `UseTranslucent`,
  `UseSparkle`, `UseFlowEffectEdge`, `UseSDFShadow`, `UseFaceRamp`, `UseHairHighlight`,
  `UseHairColorGradient`, `UseUVGradient`, `UseSphereGradient`, `UseEyeSDF`,
  `UseHeightLightShape` and `UseAlphaBlendMode`.
- Known Anna material families and slots:
  - Body/cloth/alpha: `MainTex`, `Normal_Roughness_Metallic`, `TypeMask` (`_FTM`),
    `RegionIDTex` (`_RGID`), `Ramp` (`T_R2T1AnnaMd10011_Skin` in the sample),
    `MatCapTex`, `R_Noise_A_Mask`, `Second_RGB`.
  - Hair/bangs: `MainTex`, `MaskTex` (`_HM`), `TypeMask` (`_FTM`), `HairUVMap` (`_HN`).
  - Face: `MainTex`, `MaskTex` (SDF atlas), `TypeMask`, `Ramp`, optional `D`.
  - Eye: `MainTex`, `EM`, `HeightLightMap` (`_EG`), `MaskTex` (SDF).
  - Outline/stencil masters: `M_CharacterOutline` and `M_WriteStencil` are exported from the
    same package tree; outline uses base textures and vertex-color outline masks in the game.
- Texture channels observed in the Anna sample:
  - `Normal_Roughness_Metallic`: R/G are tangent-space normal XY, B is metallic (mostly 0 in
    the sample cloth), A is roughness. B must not be treated as normal Z.
  - `TypeMask` (`_FTM`): R is often binary mask data, G varies (cloth/skin shading mask),
    B is nearly constant in the sample and A carries an additional mask. Exact semantic use is
    family/parameter dependent.
  - `RegionIDTex` (`_RGID`): grayscale region ID values encoded in R=G=B (for example
    0, 16, 32, 48, 64 out of 255 in the sample). These select ramp rows/regions.
  - `_HM`: hair highlight/AO mask data; `_HN`: hair direction/highlight flow data.
  - `MainTex` alpha is used for opacity only on masked/translucent materials; on opaque
    materials it is shading/mask data and must not make the material transparent.
  - The sample `_D` textures use BC7; decoded values were checked against an independent BC7
    decoder. The alpha floor around 0.4 for masked cloth is real data, not a decoder bug; masked
    alpha must be clipped using the material's clip threshold.
- Other families (weapons, effects, environment) are not all exported yet. The design therefore
  includes a discovery/verification step using the local game at implementation time, with a
  generic WUWA path so unexported/unknown masters still receive resolved data and sensible
  rendering instead of reverting to legacy behavior.

## Goals

- Resolve every WuWa material through its full parent chain, including root defaults, overrides,
  scalars, vectors, booleans/static switches, texture parameters, blend mode, masked state,
  opacity clip value and two-sided state.
- Emit a complete, additive, versioned `.spmat.json` sidecar for every recognized WuWa material
  (master name `wuwa`) while preserving existing `.mat`, `.props.txt` and texture export.
- Implement a shared WuWa material feature model in the C++ viewer (`WuWa.ush`) and the Blender
  add-on (`wuwa_material_nodes.py`), with matching roles, feature conditions, channel handling and
  readable node names.
- Cover all WuWa material families:
  - character body / cloth / skin / masked cloth (including alpha clothing and accessories),
  - hair / bangs,
  - face,
  - eye,
  - weapons / props with the WuWa PBR/matcap model,
  - effects (emissive/translucent/additive, masks, UV animation, dissolve/fresnel where present),
  - outline and stencil materials (resolution/export; visible outline rendering where applicable),
  - generic WUWA fallback for unknown masters and partially populated materials.
- Keep Silver Palace material rendering and non-WuWa legacy rendering unchanged.
- Keep zero new runtime dependencies; do not commit game files, keys, caches, extracted textures,
  screenshots or generated configs.

## Non-goals / anti-goals

- No Unreal Engine shader bytecode/HLSL execution or full UE renderer replacement.
- No scene/weather simulation, Niagara/particle systems, post-processing, TAA, screen-space
  shadows or global illumination replication.
- No automatic exact reconstruction of game outline hulls or stencil-buffer tricks beyond the
  explicit outline/stencil behavior described below.
- No new external Python packages or Blender add-ons required by the importer.
- No regression of the Silver Palace spec, shader, or optional SP material toggles.

## Approaches considered

1. **Extend the existing shared SP resolver/spec/sidecar pipeline with a WuWa branch (selected).**
   Reuse parent-chain resolution, caching, JSON writing, Blender spec loading and material setup
   plumbing; add WuWa-family fields, WuWa texture roles, switches, a dedicated `WuWa.ush` and a
   dedicated `wuwa_material_nodes.py`, with dispatch by `master == "wuwa"`. Lowest duplication,
   keeps export sidecar behavior consistent, and lets the viewer/Blender share one resolved spec.
2. **Separate WuWa pipeline with a new `.wuwa.json` and separate resolver/loader.** Cleaner naming
   isolation, but duplicates parent-chain/override/JSON/export logic and increases drift between
   viewer and Blender. Rejected.
3. **Generic PBR + simple toon approximation only.** Quick to build, but cannot represent hair
   highlight maps/anisotropy, face SDF shading, eye emission/highlight maps, region-ID ramps,
   matcap or effects properly. Rejected for the user's "all WuWa assets" goal.
4. **Execute original shaders from game files.** Not possible from cooked packages through
   UEViewer's loader; rejected.

## Design

### 1. Resolved WuWa material spec and sidecar

Extend the existing `FSPMaterialSpec`/resolver path in `Unreal/UnrealMaterial/` rather than
creating a second material system.

- Add `ESPMasterKind::Wuwa` and an `EWuWaFamily` field on `FSPMaterialSpec` with values:
  `Generic`, `Body`, `Hair`, `Face`, `Eye`, `Outline`, `Stencil`, `Weapon`, `Effect`.
- Add WuWa texture roles (without changing SP role classification):
  `TypeMask`, `RegionId`, `Ramp`, `SignalMask` (HM/SDF/other mask), `HairUv`, `EyeEm`,
  `EyeHighlight`, `SecondMap`, `NoiseMask`, `FxMap`, `DetailMap`, `DissolveMap`.
  Reuse existing `BaseMap`, `NormalMap`, `Matcap` where semantically identical.
- Add switch storage (name -> bool) to the spec; parse `StaticSwitchParameters` including
  `bOverride`/inherited values, and parse root `CollectedScalarParameters`,
  `CollectedVectorParameters`, `CollectedTextureParameters` defaults.
- Detection/activation:
  - If the material's game is `GAME_WutheringWaves`, or its ancestor/texture names match the
    WuWa signature (`MainTex` plus `Normal_Roughness_Metallic`/`TypeMask`/`RegionIDTex`/
    `MaskTex`/`HairUVMap` etc., or known WuWa ancestors such as `M_CharV2_Com`,
    `M_Char_Eye`, `M_CharacterOutline`, `M_WriteStencil`, `M_Weapon*`), resolve it as
    `MasterKind::Wuwa` even when the game tag is unknown (e.g. reopened exports).
  - Never let the SP signature/classifier claim a WuWa material.
- Family classification priority:
  1. Ancestor/master names: `M_WriteStencil` -> Stencil; `M_CharacterOutline` -> Outline;
     `M_Char_Eye` -> Eye; `M_Weapon` -> Weapon; effect-specific ancestors or effect-only
     signatures -> Effect; `M_CharV2_Com` -> decide Body/Hair/Face from texture/switch roles.
  2. Role/switch signatures for `M_CharV2_Com` family members: SDF mask + face switches/ramp ->
     Face; `HairUVMap`/`_HM` + hair switches -> Hair; otherwise Body.
  3. Known PBR weapon signature -> Weapon.
  4. Blend mode / emissive / UV-anim / dissolve/fresnel effect signature -> Effect.
  5. Otherwise Generic.
- Texture roles are assigned by a WuWa-specific parameter-name mapper (case-insensitive,
  normalized whitespace):
  `MainTex` -> BaseMap; `Normal_Roughness_Metallic`/`NormalMap` -> NormalMap;
  `TypeMask` -> TypeMask; `RegionIDTex` -> RegionId; `Ramp` -> Ramp;
  `MatCapTex` -> Matcap; `MaskTex` -> SignalMask; `HairUVMap` -> HairUv;
  `EM` -> EyeEm; `HeightLightMap` -> EyeHighlight; `Second_RGB` -> SecondMap;
  `R_Noise_A_Mask` -> NoiseMask; `*_FX` -> FxMap; other known names by suffix/semantic aliases.
  Every raw texture parameter is still written in the full `textures` map, including
  unrecognized slots.
- JSON sidecar: continue writing `<material>.spmat.json` in `ExportMaterial` for resolved WuWa
  specs. WuWa sidecars use `formatVersion: 2` and add:
  `"wuwaFamily": "<family>"` and `"switches": { ... }`.
  `master` remains `"wuwa"`. Existing fields (`blendMode`, `twoSided`, `isMasked`,
  `opacityMaskClipValue`, `ancestors`, `textures`, `roles`, `scalars`, `vectors`) remain.
  The JSON writer is additive so SP sidecars stay version 1 and unchanged.
- The Python spec parser (`sp_material_spec.py`) must:
  - parse `formatVersion: 2`, `wuwaFamily`, `switches` from JSON;
  - fall back to `.props.txt` parsing of `StaticSwitchParameters`, `Collected*` root defaults and
    parent chains for older exports/missing sidecars;
  - re-derive WuWa roles/family from `textures` + `switches` so stale pre-change sidecars cannot
    keep wrong SP or partial WuWa roles;
  - expose `spec.wuwa_family`, `spec.switches`, `spec.is_wuwa`, and a feature recipe
    describing which WuWa features are active (ramp, PBR, matcap, hair, face, eye, effect,
    outline, alpha/masked/translucent, etc.).
- Parent-chain edge cases: missing parent files fall back to the leaf's own data; mobile-prefixed
  parameters prefer non-mobile variants (same policy as SP); leaf overrides win over parents;
  unnamed/none textures are ignored; root defaults are merged only when the leaf does not
  override them.

### 2. Shared WuWa feature model

Both renderers implement the same feature set from the same spec. Feature activation is driven by
data, not hardcoded material names alone. Where a switch is absent, infer from roles and defaults.

- **Base and alpha**
  - Base color from `BaseMap` RGB, optional color tints/vectors from the material data, optional
    second map blend where `SecondMap` is non-placeholder.
  - Alpha from `BaseMap` alpha only when blend is masked/translucent/additive or
    `UseTranslucent`/`UseMainTexA`/opacity parameters apply. Opaque materials ignore alpha for
    opacity. Masked: discard/alpha clip at `OpacityMaskClipValue` (with explicit greater-than
    node in Blender as in the existing fix). Translucent/additive/alpha-composite/dithered:
    blend according to blend mode; two-sided controls backface culling.
- **Toon ramp and region shading (Body/Hair/Face/Weapon as applicable)**
  - Use `Ramp` texture as a 2D look-up: X driven by lighting (N·L mapped through
    width/process/shadow settings), Y/row selected by region ID from `RegionIDTex`/`TypeMask`
    and per-region parameters (`0_RampID`,`1_RampID`, `i_RampInt`, `RampIndex`,
    `RampInt`, `ShadowWidth`, `ShadowProcess`, `SolidShadow*`, `CurveRamp`,
    `RampClipping`, `UseRampColor`, `UseRampIDMask`, `UseTypeMask`, `UseRegionID`).
  - When no ramp/region map is available, fall back to a neutral two-tone factor from the same
    parameters and base color.
  - Keep ramp shading as an explicit base/tint modulation plus PBR specular where enabled, so
    the look is consistent with the existing viewer lighting conventions.
- **Normal / PBR**
  - `Normal_Roughness_Metallic` is decoded as: R/G normal XY, reconstruct Z
    (`sqrt(max(1 - x² - y², eps))`), B metallic, A roughness. DirectX green inversion follows the
    existing normal option. B is never used as normal Z.
  - If `UseNormalMap`/`UseTexNormal`/`UseNormalTex` enable it, feed reconstructed normal into
    tangent-space normal mapping; otherwise use geometric normal.
  - `PBRRateIntensity`, per-ID `i_Metallic`/`i_Roughness`/`i_Spec_Int`/`i_Spec_Smooth`/
    `i_Spec_Width`, `SpecularPower`, `MetalSpecularPower`, `PBRSpecularColor`, and
    `UsePBR` combine map values with scalar overrides. Blender feeds Metallic/Roughness/Specular
    inputs of Principled BSDF; viewer uses the equivalent GGX/Blinn hybrid lighting.
- **Matcap / highlight accent**
  - `MatCapTex` is sampled with view-space normal (XY screen matcap coordinates), modulated by
    `MatcapColor`, `NonMetallicMatCapInt`, `MetalMatCapInt`, `MetalMatCapBack`,
    `MatcapMaxMip`, `ExtraMatcap*`, `*_MatcapRoughness`, and `UseMatCap`. In Blender this is
    mixed into base/emission by view-facing/normal factors; in viewer it uses the same factors.
- **Hair / bangs**
  - Use `MaskTex` (`_HM`): R highlight intensity, G highlight shift, B self-shadow/AO (use
    components per present data rather than assuming all channels exist).
  - Use `HairUVMap` (`_HN`) as directional/flow map for anisotropic highlight streaks.
  - Use `TypeMask`/FTM masks to gate highlights/shadow and hair gradients.
  - Parameters: `UseHairHighlight`, `UseHairColorGradient`, `UseUVGradient`,
    `UseSphereGradient`, `UseHairVCGradient`, `CurveRamp`, `UseHairColorGradient`,
    `HairStart`/`HairEnd`-style color/gradient vectors, `BaseColorTint`,
    `ExtraShadowColor`, `Gradient*`, `R:OffsetPosition`, `UVGradient*`, `ShadowWidth`.
  - Blender graph contains readable nodes: hair base, HM channels, HN flow, anisotropic highlight
    band, hue/gradient tint, shadow/AO multiplier.
- **Face**
  - `MaskTex` is the face SDF atlas. Project light direction into face space/UV or use its
    encoded directional shadow mask (per public WuWa SDF convention); combine with
    `UseSDFShadow`, `SDFStart`, `SDFSmoothness`, `SDFColor`, `SDFColor02`, `ShadowWidth`,
    `UseFaceRamp`, `UseOnlySkinRampColor`, `UseRampIDMask`, `Skin*` tint vectors and `Ramp`.
  - Without a usable SDF map, fall back to the body ramp shading with skin tints.
  - Face diffuse + FTM mask are mandatory; `D` (sparkle/star) is optional if present.
- **Eye**
  - Base color from `MainTex`; `EM` map supplies emission/iris pattern modulation;
    `HeightLightMap` (`_EG`) supplies additional eye highlight shapes; `MaskTex` SDF masks
    shadows/regions.
  - Parameters: `UseEyeSDF`, `UseHeightLightShape`, `UseAlphaBlendMode`, `LightEmissiveInt`,
    `HeightLightColor`, `HeightLight_Color`, `EdgeColor`, `ShadowColor`, `SubsurfaceColor`,
    `EmissionColor`, `HeightLight_*`, `SecondLight_*`, `Shape*`, `Radius`, `Hardness`,
    `Width`, `EdgeWidth`, `LightDisable`, `UseProLight`, parallax/rotation offsets when present.
  - Static approximation: apply highlight maps at the material's UV data/parameters; no
    eye-tracking or animated look-at system is required, but static highlight/emission is.
- **Weapons / props**
  - Use the same BaseMap/NormalMap(PBR channels)/Matcap/Ramp path with color/roughness/metallic/
    specular factors from params. No separate texture format is required; if there is no FTM/ramp,
    skip toon-specific masks and keep the PBR/matcap response.
- **Effects**
  - Support unlit/emissive base color, alpha and blend modes (translucent/additive/alpha-composite/
    dithered), dissolve/mask textures, fresnel/rim, flow/distortion, UV pan/scroll/rotation/tiling
    and time-driven parameters when the corresponding texture/param exists.
  - Use existing time uniform in viewer and frame-driven Mapping nodes in Blender
    (same pattern as the SP add-on's drivers). Fall back to a plain masked/translucent textured
    surface with emissive color when no advanced effect maps exist.
- **Outline / stencil**
  - Resolve and export `M_CharacterOutline` and `M_WriteStencil` as families, with texture roles,
    parameters and blend/two-sided state.
  - Outline material graph in Blender and viewer renders outline color/base texture as a flat
    toon-like surface when assigned to a mesh section. In addition, add an optional WuWa
    character outline shell pass (default on for WuWa character imports, toggleable in add-on
    options and viewer material options): viewer draws a backface-culled expanded-normal shell
    using `M_CharacterOutline` defaults/vertex-color outline mask; Blender adds an outline
    modifier/node group using the same width/mask conventions. Stencil materials are treated as
    auxiliary: resolved/exported but not rendered as visible opaque surfaces; visible geometry
    remains visible through the regular material slots.
- **Generic WUWA fallback**
  - Every detected WuWa material gets a `wuwa` spec, sidecar and graph, including parameter-only,
    untextured, emissive/effect and auxiliary/stencil materials without BaseMap or NormalMap.
  - If BaseMap or NormalMap is present, the graph uses them with alpha/PBR/matcap params and any
    recognized optional roles. Without a base map, base color/emission come from vector/scalar
    parameters (or a neutral constant), with blend mode/alpha driven by the resolved properties.
  - No unsupported WuWa material falls back to legacy solely because its family or texture set is
    unknown.

### 3. Viewer implementation

- `Unreal/Shaders/WuWa.ush`: new GLSL 1.20 shader analogous to `SilverPalace.ush`, compiled per
  material with feature defines (`WUWA_HAS_RAMP`, `WUWA_HAS_PBR`, `WUWA_HAS_MATCAP`,
  `WUWA_HAIR`, `WUWA_FACE`, `WUWA_EYE`, `WUWA_EFFECT`, `WUWA_MASKED`,
  `WUWA_TRANSLUCENT`, `WUWA_TWO_SIDED`, `WUWA_HAS_*_TEX`, etc.).
- Add `GL_WuWaShader(CShader&, CMaterialParams&)` in `UnRenderer.cpp` (or a dedicated helper
  translation unit) that:
  - plans texture units for WuWa roles with fixed BaseMap/NormalMap first and optional roles in
    priority order, respecting `GL_MAX_TEXTURE_IMAGE_UNITS`;
  - binds role textures with fallback 1x1 textures (white/black/flat normal/neutral MRA/gray);
  - uploads resolved scalar/vector uniforms and switch-driven parameters; reuses the existing
    lighting mode, light intensity, HDRI key direction and time uniforms so viewer look stays
    consistent with other materials;
  - selects `WuWa.ush` for `MasterKind::Wuwa` before the legacy path, and falls back to legacy
    `Normal.ush` if shader compilation fails (marking failure to avoid retry loops, same as SP).
- Wire blend mode/two-sided/depth state for WuWa materials in the draw/material setup: opaque
  writes depth, masked uses fragment discard with clip threshold, translucent/additive use the
  appropriate blending and depth-write behavior, two-sided disables backface culling.
- Optional outline pass: add a lightweight WuWa character outline draw path using the exported
  `M_CharacterOutline` spec/defaults and vertex color mask, controlled by the viewer's material
  option; do not build hulls for non-character/effect meshes.
- Preserve existing Silver Palace shader path (`Spec->MasterKind != Wuwa`); do not regress SP
  features or its tests.

### 4. Blender add-on implementation

- New `Tools/Blender/io_import_scene_ueviewer/wuwa_material_nodes.py` (importable without bpy
  for stub tests): builds WuWa node graphs from the resolved spec, using the same role mapping,
  feature conditions, parameter names and constants as the viewer.
- `sp_material_spec.py`: parse WuWa JSON/props additions, switches, root defaults and
  `wuwa_family`; keep existing SP parsing intact. Expose feature flags in `build_sp_feature_recipe`
  or a dedicated `build_wuwa_feature_recipe`.
- `material_builder.py`: route `spec.is_wuwa`/`spec.master == "wuwa"` to
  `wuwa_material_nodes.build_wuwa_material`; keep generic/SP builders unchanged. Set WuWa
  materials to their feature-driven graph by default (not gated behind SP package toggles which
  default off). Preserve existing live-update behavior when options change.
- Node graph requirements:
  - Use readable names prefixed `WUWA_` (for example `WUWA_Tex_main`, `WUWA_Ramp`,
    `WUWA_RegionId`, `WUWA_NormalReconstruct`, `WUWA_AlphaClip`, `WUWA_PbrSeparate`,
    `WUWA_Matcap`, `WUWA_Hair_HM`, `WUWA_FaceSDF`, `WUWA_EyeEm`).
  - Color spaces: `_D`, `_Skin`/ramp, matcap and base/emissive color textures sRGB; normal,
    FTM, RGID, HM, HN, HET, SDF, EM, masks and data maps Non-Color. Always set image alpha mode
    channel-packed to avoid premultiply/blackout issues.
  - WuWa normal path always reconstructs Z from R/G and uses the material green-invert option;
    never reads B as Z. B/A feed metallic/roughness.
  - Use explicit alpha clip node for masked materials at `opacity_mask_clip` (retain the fixed
    behavior from commit `0d3de46`); set blend mode/two-sided/backface culling appropriately.
  - Build PBR inputs, matcap mix, ramp/region shading, hair HM/HN highlights, face SDF shadow,
    eye emission/highlight, effects and outline as modular node groups to keep graphs manageable.
  - **Lighting reference for illumination-dependent nodes:** ramp/toon shading, face SDF
    shadowing, hair/eye highlights and toon rim terms use a shared, nodes-exposed light-direction
    value/group (`WUWA_LightDirection`, editable in the material/node group) evaluated in world
    space. Its default matches the viewer's default key-light direction. Do not rely on EEVEE-only
    Shader-to-RGB or scene-light extraction, so graphs work in both Cycles and EEVEE and produce
    the same material response as the viewer at the shared default lighting. PBR metallic/
    roughness/specular inputs still feed Principled BSDF and respond to scene lighting normally.
    Validation uses Blender 4.2 EEVEE with this shared default direction.
  - Effects/UV animation use frame-driven Mapping nodes consistent with existing SP drivers.
- Expose a new add-on option toggle for WuWa outline generation if implemented (default enabled
  for WuWa character imports); keep existing SP option checkboxes unchanged.
- Update `Tools/Blender/README.md` with WuWa features, sidecar format and known limits; regenerate
  `Tools/Blender/ueviewer_blender_plugin.zip` after changes.

### 5. Tests and validation

- C++ tests (`Tests/SilverPalaceMaterialTests.cpp` or a new WuWa test source included in the
  test build):
  - WuWa parent-chain resolution, root defaults, override precedence, switches, roles, family
    classification, blend/two-sided/clip values, JSON v2 fields and SP non-regression.
  - Texture channel/role mapper cases for all known parameter names and generic fallbacks.
  - Viewer shader compile check if the existing test/tool harness can compile `WuWa.ush`
    (otherwise assert the shader compile path via existing viewer smoke/UI tests).
- Python tests under `Tools/Blender/tests/`:
  - `test_sp_material_spec.py`: root `Collected*` parsing, switches, WuWa family/role derivation,
    JSON v2 roundtrip, stale sidecar re-derivation, legacy props fallback, SP regression.
  - `sp_material_nodes_stub.py`: WuWa graph creation smoke tests (nodes/links for each family,
    normal channel handling, alpha clip, color space, switches toggling features, fallback).
- Headless Blender check using `C:\Software\blender-4.2.23-windows-x64\blender.exe` on the
  local Anna export: verify body/alpha/hair/face/eye material graphs and run a render/save smoke
  test (outputs kept in scratch, not committed). Add synthetic/exported weapon/effect/outline
  cases to scratch during implementation for classification and graph checks.
- Visual verification: export/view Anna and representative WuWa asset families locally, compare
  viewer and Blender renders under equivalent default lighting/direction; keep screenshots in
  ignored scratch only. Document known differences (engine, lighting, post-processing).
- Acceptance bar: viewer and Blender produce consistent results from the same resolved data and
  feature formulas at the shared default lighting; channel conventions and feature mapping are
  documented and covered by tests; representative scratch renders are inspected for each family.
  In-game reference frames can be used when the user supplies them for optional tuning, but the
  plan does not require an automated in-game capture/comparison workflow.
- Full existing test suites: Python unittest discovery and C++ tests must pass; regenerate and
  verify the addon zip.

### 6. Rollout and compatibility

- Existing exports without WuWa sidecars continue to work through props/mat parsing; stale WuWa
  sidecars are re-derived from textures/switches.
- Silver Palace materials remain master `silver_palace`-family specs, shader, toggles and tests;
  non-WuWa/non-SP assets stay on legacy `.mat`/props/legacy shader behavior.
- Keep local game files/keys/config changes out of commits; preserve pre-existing zip deletions.

## Open decisions / builder notes

- The exact list of WuWa effect/weapon/environment master ancestors will be confirmed during the
  discovery/export step from the local game; unknown masters must still resolve through the
  generic WUWA path. This is a builder task, not a blocker for the user.
- If automatic outline shell rendering proves too invasive for the first pass, outline material
  resolution/export and flat outline material rendering are still required; the optional shell
  pass is specified but can be sequenced last without changing the material data model.
- Public WuWa shader conventions and the exported material data are the reference for formulas;
  no community shader asset or copyrighted game content is embedded in the repo.
