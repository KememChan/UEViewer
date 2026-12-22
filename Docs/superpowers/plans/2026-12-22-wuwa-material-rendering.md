# Wuthering Waves Material Rendering Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox ("- [ ]") syntax for tracking.

**Goal:** Resolve and render all Wuthering Waves material families from real exported material data in both the C++ UEViewer and the Blender add-on, with viewer and Blender sharing the same roles, channels, parameters and feature formulas.

**Architecture:** Extend the existing FSPMaterialSpec resolver/sidecar pipeline with a "wuwa" master, WuWa families/roles/switches and JSON format 2; parse the same data in Python; implement matching feature graphs in a new Blender module and a new WuWa.ush viewer shader dispatched before the legacy path. Preserve Silver Palace and legacy material behavior.

**Tech Stack:** C++/OpenGL GLSL 1.20 (UnRenderer.cpp, Unreal/Shaders), Python 3 Blender add-on zero-dependency (bpy nodes), Python unittest with a bpy stub, C++ test harness.

**Spec:** "Docs/superpowers/specs/2026-12-22-wuwa-material-rendering-design.md"

## Global Constraints

- No new runtime dependencies; Blender add-on remains pure Python + bpy.
- Do not commit game files, keys, extracted textures, screenshots or local generated configs. Keep validation exports/renders under ignored "scratch/".
- Preserve pre-existing unstaged deletions of "Tools/Blender/io_import_scene_ueviewer-1.{1,2,3}.0.zip"; do not restore or commit them.
- Silver Palace materials, their optional toggles, and non-WuWa/non-SP legacy materials must remain unchanged in behavior.
- WuWa sidecars use "formatVersion: 2", "master: wuwa", add "wuwaFamily" and "switches"; SP sidecars stay format 1 without those fields.
- WuWa Normal_Roughness_Metallic: R/G normal XY, reconstructed Z, B metallic, A roughness. B must never be treated as normal Z.
- WuWa masked alpha is clipped at opacity_mask_clip with an explicit greater-than node in Blender; fractional alpha must not turn masked cloth ghostly.
- All detected WuWa materials get a wuwa spec, sidecar and Blender graph even with no BaseMap/NormalMap (including effects, outline/stencil, parameter-only).
- Shared default light direction for material formulas: DEFAULT_LIGHT_DIRECTION = (0.57922797, 0.57922797, 0.57357644) (viewer default yaw 45 degrees, pitch 35 degrees). Blender exposes it via node group input; validation target is Blender 4.2 EEVEE.

## Review Focus

- **Missing parent/root props or missing textures:** materials must still resolve from leaf data and build/texture-optional graphs without crashing or reverting to legacy; test missing texture files and absent parent files.
- **Stale sidecars and parameter-only WuWa materials:** old format-1/generic sidecars must migrate/drop stale roles, and untextured/effect/stencil materials must still emit a spec and a valid graph.
- **Wrong channel use:** metallic/roughness must come from normal B/A, normal Z reconstructed from XY, and alpha ignored on opaque materials (test opaque hair/face and masked cloth).
- **Blender color spaces / node compatibility:** data maps must be Non-Color, color maps sRGB, image alpha channel-packed; new node types must exist in the stub and work in Blender 4.2/5.x.
- **Viewer fallback and GL limits:** if WuWa.ush fails to compile or optional texture units exceed GL_MAX_TEXTURE_IMAGE_UNITS, the viewer must fall back safely (legacy shader or skipping optional roles) without breaking SP/legacy rendering.

---

## Shared WuWa constants and formulas

Both wuwa_material_nodes.py (Task 5/6) and Unreal/Shaders/WuWa.ush (Task 8/9) implement these formulas from the resolved spec. If a texture or switch is missing, use the stated fallback.

- L = normalize(DEFAULT_LIGHT_DIRECTION) in world space; N = world-space normal after normal map, green inversion and two-sided flip. ndotl = dot(N, L), uLit = clamp(ndotl * 0.5 + 0.5, 0.0, 1.0).
- **Ramp/toon (WUWA_HAS_RAMP and UseRampColor not false):**
  - Region ID from RegionId if present: region = clamp(floor(RGID.r * 255.0 / 16.0 + 0.5), 0, 4), else 0.
  - Row = scalar "{region}_RampID" if present; else RampIndex; clamp to 0..4; v = 1.0 - (row + 0.5) / 5.0; u = uLit.
  - Sample Ramp at (u, v); missing texture fallback is vec3(0.25 + 0.75 * u).
  - rampAmount = clamp(RampInt * 0.75, 0.0, 1.0) (RampInt default 0.3); base *= mix(vec3(1.0), rampRGB * 2.0, rampAmount).
  - UseTypeMask/FTM gating multiplies rampAmount by FTM.r only when UseTypeMask switch is present and true; otherwise no FTM multiply.
- **PBR:**
  - metal = clamp(NR.image.b * PBRRateIntensity, 0.0, 1.0) (default PBRRateIntensity=1).
  - rough = clamp(NR.image.a, 0.05, 1.0).
  - If UsePBR switch is absent or false, still expose metallic/roughness inputs in Blender but viewer only applies PBR spec when WUWA_HAS_PBR.
  - PBR highlight color = PBRSpecularColor.rgb if vector exists else white; Blender sets Principled Metallic/Roughness and leaves Specular IOR Level at Principled default unless specular_scale/PBR params exist. Viewer clamps specular scale.
- **Matcap (when UseMatCap not false and Matcap exists):**
  - matcapUV = clamp(viewNormal.xy * 0.5 + 0.5, 0.0, 1.0).
  - matcapInt = (NonMetallicMatCapInt if non-zero else MetalMatCapInt) / 5.0; matcapAmount = clamp(matcapInt, 0, 1) * 0.35.
  - base = mix(base, mix(base, matcapColor * (Matcap.rgb * MatcapColor.rgb), matcapAmount), matcapAmount), where MatcapColor defaults to (1,1,1,1).
- **Hair (family == hair or HairUv/SignalMask + HM roles):**
  - hm = SignalMask.rgb, hmR/hmG/hmB; hn = HairUv.rgb.
  - flow = hn.rg * 2.0 - 1.0.
  - streak = clamp(0.5 + 0.5 * dot(normalize(N.xy + flow * 0.35), normalize(L.xy + vec2(0.0001))), 0.0, 1.0).
  - highlight = clamp(hmR * (0.35 + 0.65 * smoothstep(0.45, 0.75, streak)), 0.0, 1.0).
  - base *= mix(1.0, 0.65 + 0.35 * hmB, 0.5).
  - highlightColor = mix(base, base * 1.35 + hmR * 0.20, highlight * 0.60).
  - If UseHairColorGradient scalar > 0: tint = mix(ExtraShadowColor.rgb (default 0.4), BaseColorTint.rgb (default white), uLit); base = mix(base, base * tint, clamp(UseHairColorGradient, 0, 1)).
- **Face (family == face or SDF mask + UseSDFShadow):**
  - sdf = SignalMask.r if present else 0.5.
  - threshold = mix(0.35, 0.65, sdf); width = clamp(0.08 + SDFSmoothness * 4.0, 0.03, 0.25) (default SDFSmoothness=0.001).
  - faceShadow = smoothstep(threshold - width, threshold + width, uLit).
  - base *= mix(0.75, 1.0, faceShadow); if SDFColor vector is non-zero, add SDFColor.rgb * (1.0 - faceShadow) * 0.25 before PBR.
- **Eye (family == eye):**
  - em = EyeEm.rgb if present else black; hi = EyeHighlight.rgb if present else black.
  - eyeEmission = (em + hi) * max(LightEmissiveInt, 1.0) * 0.35; add to emission output. Base color remains MainTex (or fallback).
  - If EmissionColor vector exists and is non-zero, add it to emission color.
- **Effect (family == effect):**
  - Base color from BaseMap if present, else EmissiveColor/BaseColor vector if present, else (0.8,0.8,0.8,1).
  - emission = (FxMap.rgb if present else EmissiveColor.rgb if present else black) * max(EmissiveStrength, 0.0) (default 1.0).
  - Scroll UV for FxMap/DetailMap/NoiseMask by vec2(timeScaleR, timeScaleG) * time when those scalars are non-zero; Blender uses Mapping nodes + frame driver, viewer uses wuwaTime.
- **Outline (family == outline):** flat output: base = BaseMap.rgb if present else vec3(0.02,0.02,0.02); emission = black; ignore PBR/ramp. Stencil (family == stencil): visible output alpha 0 / fully transparent, not an opaque surface.
- **Generic fallback:** base color from BaseMap/vector BaseColorTint/BaseColor/neutral 0.8, emission from EmissiveColor (Emissive alias if EmissiveColor absent)/vector if present; no node crash when no textures/params exist. Opaque materials ignore MainTex alpha; masked uses OpacityIntensity (default OpacityStrength, default 1) then clip; translucent/additive use blend state.
- **Hair feature gating:** Hair family always gets hair shading. Body/Generic/Unknown may use the role-pair fallback only when HairUv is a real non-placeholder binding AND SignalMask is a genuine hair mask (_HM/HairMask, never _SDF/placeholder). Face/Eye/Outline/Stencil/Effect/Weapon never get hair features from inherited root-default roles.
- **Matcap normal:** matcap UV uses the post-normal-map world normal when a normal map exists, matching the viewer.
- **Deferred scope (documented in Tools/Blender/README.md for user acceptance):** SecondMap base blending, DissolveMap cutoff/alpha, DetailMap/NoiseMask visual sampling, Fresnel/rim terms, flow/distortion/rotation/tiling beyond FxMap scroll (timeScaleR/G), vertex-color outline mask/width, and the viewer auto outline shell pass. Roles for these maps are still exported/parsed, but they have no visual effect unless listed as supported above.

---

### Task 1: C++ WuWa spec types, roles, family classification, JSON v2

**Files:**
- Modify: Unreal/UnrealMaterial/SilverPalaceMaterialSpec.h, Unreal/UnrealMaterial/SilverPalaceMaterialSpec.cpp
- Create: Tests/WuWaMaterialTests.cpp
- Modify: Tests/TestHarness.h, Tests/Main.cpp, Tests/tests.project

**Interfaces:**
- Consumes: existing FSPMaterialSpec, SPNormalizeParameterName, SPIsMobileParameterName, SPWriteMaterialJson.
- Produces:
  - "enum class EWuWaFamily { Unknown = 0, Generic, Body, Hair, Face, Eye, Outline, Stencil, Weapon, Effect };"
  - "ESPMasterKind::Wuwa" (append after HairFire), "SPMasterKindName(Wuwa) == \"wuwa\"".
  - "struct FSPBoolValue { FString Name; bool Value; };"
  - FSPMaterialSpec::WuWaFamily, FSPMaterialSpec::Switches, "bool GetSwitch(const char* Name, bool& OutValue) const".
  - New ESPTextureRole values appended before Count: TypeMask, RegionId, Ramp, SignalMask, HairUv, EyeEm, EyeHighlight, SecondMap, NoiseMask, FxMap, DetailMap, DissolveMap; SPTextureRoleName returns "type_mask", "region_id", "ramp", "signal_mask", "hair_uv", "eye_em", "eye_highlight", "second_map", "noise_mask", "fx_map", "detail_map", "dissolve_map".
  - "bool WuWaIsMaterialSignature(const TArray<FString>& AncestorNames, const TArray<FString>& TextureParamNames);"
  - "ESPTextureRole WuWaClassifyTextureRole(const char* ParameterName, const char* TextureName);"
  - "void WuWaAssignRoles(FSPMaterialSpec& Spec);"
  - "EWuWaFamily WuWaClassifyFamily(const FSPMaterialSpec& Spec);"
  - "const char* WuWaFamilyName(EWuWaFamily Family);"
  - "void TestWuWaMaterial();" exported test entry point.

- [ ] **Step 1: Add wiring and failing helper tests**

Create "Tests/WuWaMaterialTests.cpp" with pure-helper tests:

~~~cpp
#include "Core.h"
#include "UnCore.h"
#include "UnObject.h"
#include "UnrealMaterial/UnMaterial.h"
#include "UnrealMaterial/UnMaterial3.h"
#include "UnrealMaterial/SilverPalaceMaterialSpec.h"
#include "UnrealMaterial/SilverPalaceMaterial.h"
#include "TestHarness.h"

static void TestWuWaSpecHelpers()
{
    CHECK_STR(WuWaFamilyName(EWuWaFamily::Body), "body");
    CHECK_STR(WuWaFamilyName(EWuWaFamily::Effect), "effect");
    CHECK(WuWaClassifyTextureRole("MainTex", "T_X_D") == ESPTextureRole::BaseMap);
    CHECK(WuWaClassifyTextureRole("Normal_Roughness_Metallic", "T_X_N") == ESPTextureRole::NormalMap);
    CHECK(WuWaClassifyTextureRole("TypeMask", "T_X_FTM") == ESPTextureRole::TypeMask);
    CHECK(WuWaClassifyTextureRole("RegionIDTex", "T_X_RGID") == ESPTextureRole::RegionId);
    CHECK(WuWaClassifyTextureRole("Ramp", "T_Skin") == ESPTextureRole::Ramp);
    CHECK(WuWaClassifyTextureRole("MatCapTex", "T_MC") == ESPTextureRole::Matcap);
    CHECK(WuWaClassifyTextureRole("MaskTex", "T_Face_SDF") == ESPTextureRole::SignalMask);
    CHECK(WuWaClassifyTextureRole("HairUVMap", "T_Hair_HN") == ESPTextureRole::HairUv);
    CHECK(WuWaClassifyTextureRole("EM", "T_Eye_EM") == ESPTextureRole::EyeEm);
    CHECK(WuWaClassifyTextureRole("HeightLightMap", "T_Eye_EG") == ESPTextureRole::EyeHighlight);
    CHECK(WuWaClassifyTextureRole("Second_RGB", "T_Second_D") == ESPTextureRole::SecondMap);
    CHECK(WuWaClassifyTextureRole("R_Noise_A_Mask", "T_Mask") == ESPTextureRole::NoiseMask);
    CHECK(WuWaClassifyTextureRole("Down01_FX", "T_Down01_FX") == ESPTextureRole::FxMap);
    CHECK(WuWaClassifyTextureRole("DetailTex", "T_Detail") == ESPTextureRole::DetailMap);
    CHECK(WuWaClassifyTextureRole("DissolveTex", "T_Dissolve") == ESPTextureRole::DissolveMap);

    FSPMaterialSpec Spec;
    Spec.MasterKind = ESPMasterKind::Wuwa;
    Spec.AncestorNames.Add("M_CharV2_Com");
    Spec.Textures.AddDefaulted();
    Spec.Textures[0].ParameterName = "maintex";
    Spec.Textures[0].TextureName = "T_Body_D";
    Spec.Textures.AddDefaulted();
    Spec.Textures[1].ParameterName = "typemask";
    Spec.Textures[1].TextureName = "T_Body_FTM";
    Spec.Textures.AddDefaulted();
    Spec.Textures[2].ParameterName = "normal_roughness_metallic";
    Spec.Textures[2].TextureName = "T_Body_N";
    Spec.Textures.AddDefaulted();
    Spec.Textures[3].ParameterName = "regionidtex";
    Spec.Textures[3].TextureName = "T_Body_RGID";
    WuWaAssignRoles(Spec);
    CHECK(Spec.FindBinding(ESPTextureRole::BaseMap) != NULL);
    CHECK(Spec.FindBinding(ESPTextureRole::TypeMask) != NULL);
    CHECK(Spec.FindBinding(ESPTextureRole::RegionId) != NULL);
    CHECK(WuWaClassifyFamily(Spec) == EWuWaFamily::Body);
    Spec.Switches.AddDefaulted();
    Spec.Switches[0].Name = "UsePBR";
    Spec.Switches[0].Value = true;
    bool Out = false;
    CHECK(Spec.GetSwitch("usepbr", Out) && Out);

    FString Json;
    SPWriteMaterialJson(Spec, "MaterialInstanceConstant", "/Game/Parent", Json);
    CHECK(strstr(*Json, "\"formatVersion\":2") != NULL);
    CHECK(strstr(*Json, "\"master\":\"wuwa\"") != NULL);
    CHECK(strstr(*Json, "\"wuwaFamily\":\"body\"") != NULL);
    CHECK(strstr(*Json, "\"switches\":{") != NULL);
    CHECK(strstr(*Json, "\"usepbr\":true") != NULL);
    CHECK(strstr(*Json, "\"type_mask\":\"T_Body_FTM\"") != NULL);
    CHECK(strstr(*Json, "\"region_id\":\"T_Body_RGID\"") != NULL);

    FSPMaterialSpec SPSpec;
    SPSpec.MasterKind = ESPMasterKind::CharacterPBR;
    FString SPJson;
    SPWriteMaterialJson(SPSpec, "MaterialInstanceConstant", "", SPJson);
    CHECK(strstr(*SPJson, "\"formatVersion\":1") != NULL);
    CHECK(strstr(*SPJson, "wuwaFamily") == NULL);
}

void TestWuWaMaterial()
{
    TestWuWaSpecHelpers();
}
~~~

Wire the file into Tests/tests.project TEST_MAIN sources, declare "void TestWuWaMaterial();" in TestHarness.h, and call "TestWuWaMaterial();" from Main.cpp after "TestSilverPalaceMaterial();" printing "[wuwa material]\n".

- [ ] **Step 2: Run build/tests to confirm failure**

Run (PATH needs C:/BuildTools/bin on this machine):

~~~powershell
$env:PATH='C:\BuildTools\bin;'+$env:PATH; & 'C:\BuildTools\bin\bash.exe' build.sh --tests --64
~~~

Expected: compile failure for missing WuWaFamilyName, WuWaClassifyTextureRole, WuWaAssignRoles, etc.

- [ ] **Step 3: Implement spec additions**

Implement in SilverPalaceMaterialSpec.h/.cpp:
- Append Wuwa to ESPMasterKind; return "wuwa" in SPMasterKindName.
- Append the 12 WuWa roles to ESPTextureRole/role name switch; keep SP classifier untouched so existing SP role tests still return None for WuWa auxiliary params.
- Add EWuWaFamily, FSPBoolValue, fields and GetSwitch (case-insensitive normalized name, mobile variants same policy as scalars).
- Implement WuWaIsMaterialSignature matching is_wuwa_material_textures (normalized keys: markers maintex, typemask, regionidtex, normal_roughness_metallic, second_rgb, r_noise_a_mask; >=2 markers, or maintex plus any of typemask/regionidtex/normal_roughness_metallic/second_rgb/r_noise_a_mask/ramp/em/heightlightmap/masktex/hairuvmap/detail/dissolve; or WuWa ancestors containing charv2, m_char_eye, m_characteroutline, m_writestencil).
- Implement WuWaClassifyTextureRole with the exact mappings in the test plus case-insensitive aliases: masktex/mask tex -> SignalMask, heightlightmap/height light map -> EyeHighlight, em -> EyeEm, hairuvmap/hair uv map -> HairUv, r_noise_a_mask/r noise a mask -> NoiseMask, names containing dissolve -> DissolveMap, containing detail -> DetailMap, containing _fx or fx param token -> FxMap; generic parameter names may fall back to _d -> BaseMap, _n -> NormalMap, _rgid -> RegionId, _ftm -> TypeMask, _sdf/_hm/_hn/_em/_eg by suffix.
- WuWaAssignRoles assigns one best binding per role (prefer non-mobile, later leaf override; iterate bindings and set B.Role, clearing previous role), assigns BaseMap, NormalMap, Matcap, etc.; called from resolver in Task 2.
- WuWaClassifyFamily: explicit ancestor tokens first (writestencil -> Stencil, characteroutline/hairol_default -> Outline, char_eye -> Eye), then M_CharV2_Com/WuWa character:
  - Hair if HairUv role or any texture/ancestor/param contains hair/bangs or texture name contains _hm/_hn.
  - Face if UseSDFShadow/UseFaceRamp/UseOnlySkinRampColor switch true/any ancestor/name has face or (SignalMask + texture name contains _sdf and not eye).
  - else Body.
  - Non-character: ancestor/name contains weapon -> Weapon; effect tokens (effect, m_fx, _fx, distort, dissolve) or roles FxMap/DissolveMap or non-opaque blend on non-character -> Effect; else Generic.
- SPWriteMaterialJson: if MasterKind == Wuwa emit "formatVersion":2, append "wuwaFamily":"..." after master, and "switches":{...} after vectors or before closing; keep SP JSON byte-for-byte fields unchanged (format 1, no new fields).

- [ ] **Step 4: Build and run tests**

Run the same build command, then:

~~~powershell
.\Tests\tests.exe
~~~

Expected: all checks pass, 0 failures, new "[wuwa material]" output present.

- [ ] **Step 5: Commit**

~~~powershell
git add Unreal/UnrealMaterial/SilverPalaceMaterialSpec.h Unreal/UnrealMaterial/SilverPalaceMaterialSpec.cpp Tests/WuWaMaterialTests.cpp Tests/TestHarness.h Tests/Main.cpp Tests/tests.project
git commit -m "Add WuWa material spec model, roles and JSON v2"
~~~

---

### Task 2: C++ WuWa resolver chain, root defaults, switches

**Files:**
- Modify: Unreal/UnrealMaterial/SilverPalaceMaterial.cpp
- Modify: Tests/WuWaMaterialTests.cpp

**Interfaces:**
- Consumes: Task 1 types/helpers; UMaterial3::CachedExpressionData, UMaterialInstance::StaticParameters.StaticSwitchParameters, UMaterialInstance::BasePropertyOverrides.
- Produces: SPResolveMaterial(Mat) returns a cached FSPMaterialSpec with MasterKind::Wuwa for WuWa materials (including parameter-only and all families), or existing SP/legacy result otherwise.

- [ ] **Step 1: Add failing resolver tests**

Add #if UNREAL4 tests in Tests/WuWaMaterialTests.cpp (do not redefine UMaterial3::Serialize/PostLoad; they are linked from SilverPalaceMaterialTests.cpp). Use local helpers WuWaTestRoot, WuWaTestMI, WuWaAddTexture, WuWaAddScalar, WuWaAddVector, WuWaAddSwitch. Test:
1. Chain M_CharV2_Com -> MI_CharV2_Body -> MI_TestCloth: root cached defaults (scalar RampInt=0.3, vector BaseColorTint=(1,1,1,1)), parent override UsePBR=true, leaf MainTex/Normal_Roughness_Metallic/TypeMask/RegionIDTex/Ramp/MatCapTex, leaf blend BLEND_Masked, TwoSided=true, override clip 0.3; expect MasterKind == Wuwa, family Body, roles assigned, GetScalar("RampInt", ...)=0.3 overridden by leaf 0.7, GetSwitch("UsePBR") true, blend/two-sided/clip values.
2. MI_HairTest with HairUVMap/HM and UseHairHighlight=true -> Hair; MI_FaceTest with MaskTex SDF + UseSDFShadow=true -> Face; MI_EyeTest under M_Char_Eye with EM/HeightLightMap -> Eye.
3. Ancestor/name-only families: M_CharacterOutline -> Outline; M_WriteStencil -> Stencil; M_Weapon_Test + MainTex/Normal_Roughness_Metallic/MatCapTex -> Weapon; effect ancestor M_Effect_Test + MainTex/FxMap + blend translucent -> Effect; parameter-only M_CharV2_Com leaf with no textures -> still Wuwa + Body, non-null spec.
4. SP non-regression: existing M_CharacterPBR chain still resolves CharacterPBR not Wuwa.
Each test cleans up SPResetMaterialCache() and deletes objects.

- [ ] **Step 2: Run tests to confirm failure**

Run build + Tests/tests.exe. Expected: SPResolveMaterial returns NULL for WuWa tests (current explicit GAME_WutheringWaves early return/signature failure).

- [ ] **Step 3: Implement resolver changes**

In SilverPalaceMaterial.cpp:
- Remove the early WuWa NULL return. Walk the chain and build FSPMaterialSpec as today.
- Detect WuWa early from: Mat->GetGame() == GAME_WutheringWaves, ancestor names via WuWaIsMaterialSignature, or texture parameter names collected from instances + root cached parameters. For WuWa only, merge root defaults from RootMaterial->CachedExpressionData.Parameters before applying instance overrides: for parameter types Scalar, Vector, Texture, pair Entries[(int)type].ParameterInfos[i].Name with ScalarValues/VectorValues/TextureValues[i]; add scalar/vector entries and texture bindings (if TextureValues[i] non-null use its Name and pointer) only if not already present. Also fall back to CollectedScalarParameters/CollectedVectorParameters/CollectedTextureParameters if cached arrays are empty (inspect struct fields in UnMaterial3.h).
- For WuWa only, merge Inst->StaticParameters.StaticSwitchParameters root-to-leaf: when P.bOverride is true, upsert normalized name in Spec->Switches. Leaf wins. For SP materials do not change root default/switch behavior.
- After instance parameters: if WuWa, call WuWaAssignRoles(*Spec), set Spec->WuWaFamily = WuWaClassifyFamily(*Spec), set Spec->MasterKind = ESPMasterKind::Wuwa, set bIsMasked = true for masked blend, cache and return Spec. Do not run SP signature/classification on WuWa.
- Ensure score/role loops skip/mark roles for WuWa as assigned by WuWaAssignRoles (don't let SP role assignment overwrite).
- ExportMaterial.cpp already writes .spmat.json from SPResolveMaterial; verify no change needed beyond JSON v2 writer.

- [ ] **Step 4: Build and run tests**

Run build + Tests/tests.exe; expected all checks 0 failures including existing Silver Palace resolver tests.

- [ ] **Step 5: Commit**

~~~powershell
git add Unreal/UnrealMaterial/SilverPalaceMaterial.cpp Tests/WuWaMaterialTests.cpp
git commit -m "Resolve WuWa material chains, defaults and switches"
~~~

---

### Task 3: Python WuWa spec parser, roles, family and feature recipe

**Files:**
- Modify: Tools/Blender/io_import_scene_ueviewer/sp_material_spec.py
- Modify: Tools/Blender/tests/test_sp_material_spec.py

**Interfaces:**
- Produces constants: WUWA_FAMILY_UNKNOWN/GENERIC/BODY/HAIR/FACE/EYE/OUTLINE/STENCIL/WEAPON/EFFECT (values "unknown","generic","body","hair","face","eye","outline","stencil","weapon","effect"); role constants ROLE_TYPE_MASK="type_mask", ROLE_REGION_ID="region_id", ROLE_RAMP="ramp", ROLE_SIGNAL_MASK="signal_mask", ROLE_HAIR_UV="hair_uv", ROLE_EYE_EM="eye_em", ROLE_EYE_HIGHLIGHT="eye_highlight", ROLE_SECOND_MAP="second_map", ROLE_NOISE_MASK="noise_mask", ROLE_FX_MAP="fx_map", ROLE_DETAIL_MAP="detail_map", ROLE_DISSOLVE_MAP="dissolve_map".
- SPMaterialSpec gains optional constructor kwargs wuwa_family="unknown", switches=None; defaults preserve existing callers. Properties/methods: spec.is_wuwa (bool), spec.get_switch(name, default=False), spec.wuwa_family, spec.switches.
- Functions: classify_wuwa_texture_role(param_name, texture_name=None); derive_wuwa_roles(textures) returns all mapped WuWa roles; classify_wuwa_family(spec); finalize_wuwa_spec(spec) sets master/family/roles; build_wuwa_feature_recipe(spec) returns dict with bools base_map, normal_map, ramp, region_id, type_mask, signal_mask, hair_uv, eye_em, eye_highlight, matcap, second_map, noise_mask, fx_map, detail_map, dissolve_map, pbr, masked, translucent, two_sided, hair, face, eye, effect, outline, stencil.
- parse_spmat_json reads wuwaFamily, switches, supports format 1 or 2, re-derives WuWa roles/family from textures/ancestors/switches when master/signature is WuWa.
- _parse_props_own parses root CollectedScalarParameters, CollectedVectorParameters, CollectedTextureParameters defaults and StaticSwitchParameters entries; _build_props_spec merges switches parent -> leaf.
- _load_material_spec ignores stale format <2 WuWa JSON sidecars when a .props.txt exists (re-parses props) so root defaults/switches are populated; if no props, still loads JSON and re-derives roles/family.

- [ ] **Step 1: Add failing parser tests**

Add tests to Tools/Blender/tests/test_sp_material_spec.py:
- test_wuwa_roles_and_family: asserts classify_wuwa_texture_role for all parameter names in C++ test; derive_wuwa_roles includes type_mask/region_id/ramp/matcap/signal_mask/hair_uv/eye_em/eye_highlight/second_map/noise_mask; default SP classify_texture_role still returns none for WuWa aux params (existing test unchanged).
- test_wuwa_root_defaults_switches_and_props_chain: temp dir with root M_CharV2_Com.props.txt containing CollectedScalarParameters[0]={Value=0.3 Name=RampInt}, CollectedVectorParameters[0]={{R=1,G=1,B=1,A=1} Name=BaseColorTint}, CollectedTextureParameters[0]={Texture=Texture2D'/Game/T/T_Root_D.T_Root_D' Name=MainTex}, StaticSwitchParameters[0]={Value=true ParameterInfo={Name=UseRampColor} bOverride=true}; parent MI_CharV2_Body.props.txt with Parent=Material3'/Game/M_CharV2_Com.M_CharV2_Com' and UsePBR=true; leaf MI_TestCloth.props.txt with root parent, leaf MainTex/TypeMask/RegionIDTex/Normal_Roughness_Metallic/Ramp/MatCapTex, leaf RampInt=0.7, BlendMode=BLEND_Masked (1), TwoSided=true, OpacityMaskClipValue=0.3. Assert master wuwa, family body, switches UseRampColor/UsePBR true, scalar RampInt 0.7, roles include all mapped, blend/masked/two-sided/clip. Then add hair/face/eye/outline/stencil/weapon/effect/param-only props/JSON cases and assert respective families.
- test_wuwa_json_v2_stale_and_recipe: write format 2 JSON with wuwaFamily, switches, roles; assert parsed fields/recipe booleans (e.g. recipe["ramp"], recipe["eye"], recipe["masked"]). Write format 1 stale sidecar + props and assert loading uses props/rederives roles. Also test parameter-only JSON with no textures yields recipe false flags but spec recognized.
- Run "python -m unittest discover -s Tools/Blender/tests -p \"test_*.py\" -v"; expected failures for missing functions/fields.

- [ ] **Step 2: Implement parser changes**

In sp_material_spec.py implement constants, helper functions mirroring C++ role/family rules, root Collected* and switch regex parsing, merge switches in _build_props_spec, JSON v2 parse support, stale JSON fallback, feature recipe. Keep normalize_param_name/existing SP functions unchanged. Update old WuWa expectation to include new roles if it asserts only old three.

- [ ] **Step 3: Run tests**

Run "python -m unittest discover -s Tools/Blender/tests -p \"test_*.py\" -v"; expected all pass.

- [ ] **Step 4: Commit**

~~~powershell
git add Tools/Blender/io_import_scene_ueviewer/sp_material_spec.py Tools/Blender/tests/test_sp_material_spec.py
git commit -m "Parse WuWa material defaults, switches, roles and families"
~~~

---

### Task 4: Blender WuWa base material graph and dispatch

**Files:**
- Create: Tools/Blender/io_import_scene_ueviewer/wuwa_material_nodes.py
- Modify: Tools/Blender/io_import_scene_ueviewer/material_builder.py
- Modify: Tools/Blender/tests/sp_material_nodes_stub.py

**Interfaces:**
- "wuwa_material_nodes.build_wuwa_material(material, spec, search_dirs, options) -> bool"
- "wuwa_material_nodes.update_wuwa_material_tuning(material, options) -> bool"
- material_builder.MaterialOptions.enable_wuwa_outline = True added in this task (consumed in Task 7).
- Reuse node helper functions from sp_material_nodes (_new_node, _set_or_link, _math, _mix_color, _separate_color, _combine_xyz, _value_node, _add_time_driver, _add_scroll_mapping); do not duplicate them. Define own texture loader _wuwa_texture(nt, role, spec, search_dirs, is_color, loc).

- [ ] **Step 1: Extend bpy stub and add failing base-graph tests**

In sp_material_nodes_stub.py:
- Add "Alpha" to ShaderNodeSeparateColor outputs; add ShaderNodeVectorTransform sockets (inputs Vector, Vector; outputs Vector), ShaderNodeNewGeometry if used (inputs [], outputs Normal), and ensure FakeNode supports data_type, blend_type, extension, interpolation as existing dynamic attributes.
- After existing SP assertions append a "with tempfile.TemporaryDirectory() as wd:" block creating fake PNGs T_Body_D.png/T_Body_N.png/T_Ramp.png/T_RGID.png/T_FTM.png/T_MC.png and format-2 WuWa JSON for MI_WuWaBody (masked, two-sided, clip 0.333, family body, roles base_map/normal_map/type_mask/region_id/ramp/matcap). Call mb.setup_material_for_object and assert:
  - returned count 1 and mat["ueviewer_wuwa_material"] == 1, mat["ueviewer_wuwa_family"] == "body", mat["ueviewer_wuwa_has_alpha"] is True.
  - nodes WUWA_Output, WUWA_Principled, WUWA_Tex_base, WUWA_Tex_normal, WUWA_NormalReconstruct, WUWA_PbrSeparate, WUWA_AlphaClip.
  - Principled Metallic/Roughness linked, Base Color linked, Normal linked, Alpha linked from Math GREATER_THAN with threshold 0.333; material blend state CLIP/DITHERED, backface culling false (two-sided).
  - WUWA_Tex_normal image colorspace is Non-Color, base is sRGB; normal reconstruction node does not take B as Z (B output of Separate Color is not linked to normal Z; it feeds metallic).
  - mb.update_material_shader_params(mat, options) returns True without adding nodes / without wiping graph.
- Add a parameter-only WuWa JSON (no textures, family generic) and assert mb.setup_material_for_object builds a graph (returns 1) with WUWA_Principled Base Color set to default/param vector and no crash.
- Run python unittest discovery; expected failure/import error for wuwa_material_nodes.

- [ ] **Step 2: Implement base builder and dispatch**

Implement wuwa_material_nodes.py:
- _WUWA_COLOR_ROLES = {ROLE_BASE_MAP, ROLE_RAMP, ROLE_MATCAP, ROLE_EYE_HIGHLIGHT, ROLE_SECOND_MAP, ROLE_DETAIL_MAP, ROLE_FX_MAP}; all other WuWa roles load Non-Color. Always set image colorspace and alpha_mode = "CHANNEL_PACKED" via material_builder.load_image.
- build_wuwa_material: create WUWA_Output and WUWA_Principled, disable Principled emission by default (re-enable in later feature builders), load BaseMap texture or parameter vector BaseColorTint/BaseColor (fallback (0.8,0.8,0.8,1)), load NormalMap and build reconstruct:
  - Separate color node named WUWA_PbrSeparate -> R/G -> invert G if options.invert_normal_y -> sqrt(max(1 - R^2 - G^2, 0.0001)) via math -> combine XYZ -> Normal Map -> BSDF Normal. Name final combine node WUWA_NormalReconstruct.
  - B feeds Metallic from WUWA_PbrSeparate; normal image Alpha feeds Roughness; clamp roughness to 0.05..1; if PBRRateIntensity exists multiply metallic and clamp with Math node; connect BSDF inputs.
- Alpha: masked or translucent from spec.is_masked/spec.blend_mode; alpha source base node Alpha (or 1.0); multiply by OpacityIntensity fallback OpacityStrength default 1; for masked add WUWA_AlphaClip Math GREATER_THAN with clip threshold; link BSDF Alpha. For opaque leave BSDF Alpha unlinked/default 1.
- State helper _apply_wuwa_material_state(material, spec, options, has_alpha): backface culling = not spec.two_sided; masked -> blend options.blend_method (default CLIP), surface_render_method="DITHERED", set alpha_threshold=clip; translucent/additive/alpha_composite/dithered -> BLEND, BLENDED; opaque -> OPAQUE/DITHERED; set marker props ueviewer_wuwa_material=1, ueviewer_wuwa_family, ueviewer_wuwa_has_alpha.
- update_wuwa_material_tuning: update only blend state/alpha threshold and normal converter green-invert if present; return True; do not clear graph.
- material_builder.py:
  - Add enable_wuwa_outline = True to MaterialOptions and copy from props in options_from_props (getattr(props, "enable_wuwa_outline", ...)).
  - In setup_material: if loaded spec recognized and getattr(spec, "is_wuwa", False), call wuwa_material_nodes.build_wuwa_material; on success set mat["ueviewer_search_dirs"] and return True; otherwise SP builder for non-WuWa.
  - In update_material_shader_params: before SP detection, if material.get("ueviewer_wuwa_material", 0) call wuwa_material_nodes.update_wuwa_material_tuning and return its result.
- Run stub test and full Python test command; expected pass.

- [ ] **Step 3: Commit**

~~~powershell
git add Tools/Blender/io_import_scene_ueviewer/wuwa_material_nodes.py Tools/Blender/io_import_scene_ueviewer/material_builder.py Tools/Blender/tests/sp_material_nodes_stub.py
git commit -m "Add WuWa material graph builder base and dispatch"
~~~

---

### Task 5: Blender WuWa ramp, matcap, hair, face and eye graphs

**Files:**
- Modify: Tools/Blender/io_import_scene_ueviewer/wuwa_material_nodes.py
- Modify: Tools/Blender/tests/sp_material_nodes_stub.py

**Interfaces:**
- Builders called from build_wuwa_material after base/normal/PBR setup:
  - _build_wuwa_ramp(nt, spec, base_socket, state) -> socket
  - _build_wuwa_matcap(nt, spec, base_socket, state) -> socket
  - _build_wuwa_hair(nt, spec, base_socket, state) -> socket
  - _build_wuwa_face(nt, spec, base_socket, state) -> socket
  - _build_wuwa_eye(nt, spec, base_socket, state) -> socket (also appends emission sockets)
  - _get_wuwa_light_group() -> node_tree creates/returns group UEViewer_WuWa_LightDirection with vector input Direction default DEFAULT_LIGHT_DIRECTION and vector output Direction.
  - State keys include "light_group", "light_dir", "world_normal", "ndotl", "ndotl01", "emission_sockets", "textures".

- [ ] **Step 1: Add failing family graph tests**

Extend stub script with temp textures for ramp/region/hair HM/HN/face SDF/eye EM/EG/matcap, and format-2 JSON specs for:
- Hair MI_WuWaHair: MainTex, MaskTex (HM), TypeMask, HairUVMap (HN), family hair, switches UseHairHighlight/UseHairColorGradient, scalars UseHairColorGradient=0.54, vectors BaseColorTint/ExtraShadowColor. Assert nodes WUWA_Tex_signal_mask, WUWA_Tex_hair_uv, WUWA_HairHM, WUWA_HairHN, WUWA_HairHighlight, WUWA_LightDirection; HM/HN textures Non-Color; emission/BSDF connected.
- Face MI_WuWaFace: MainTex, MaskTex, TypeMask, Ramp, family face, switches UseSDFShadow/UseFaceRamp, scalars SDFSmoothness/SDFStart. Assert WUWA_FaceSDF, WUWA_FaceShadow, ramp nodes.
- Eye MI_WuWaEye: MainTex, EM, HeightLightMap, MaskTex, family eye, scalar LightEmissiveInt=1.5. Assert WUWA_EyeEM, WUWA_EyeHighlight, WUWA_EyeEmission, BSDF Emission Color/Strength linked.
- Body matcap test already has T_Ramp/T_RGID/T_FTM/T_MC.png; assert WUWA_RampSample, WUWA_RampMix, WUWA_MatcapSample, WUWA_MatcapMix.
- Assert WUWA_LightDirection group has input Direction.
Run stub test; expected failure for missing nodes.

- [ ] **Step 2: Implement shared formula builders**

Implement the formulas under "Shared WuWa formulas" using sp_material_spec.build_wuwa_feature_recipe(spec) gating:
- Light group + world normal (ShaderNodeTexCoord.Normal or ShaderNodeNewGeometry.Normal) and Vector Math DOT_PRODUCT with WUWA_LightDirection output; WUWA_LightDot, WUWA_NdotL01.
- Ramp: use ShaderNodeTexImage with Ramp texture; vector input from CombineXYZ(u, v, 0); if RegionId exists, sample it, calculate region id using math nodes; row selection from "{i}_RampID" scalars with RampIndex fallback; use RampInt default 0.3; mix into base. If no ramp texture, add fallback Value/math chain or skip gracefully; tests include texture.
- Matcap: sample matcap with view normal (VectorTransform Normal world->camera) XY mapped; multiply by MatcapColor; mix into base per formula. Only if UseMatCap not false and matcap role exists.
- Hair: load HM (SignalMask) and HN (HairUv), compute formula nodes; add WUWA_HairHM separate color node, WUWA_HairHN separate color node, WUWA_HairHighlight mix/math node, gradient tint if switch/scalar >0. Use Blue/Red/Green outputs appropriately.
- Face: sample SignalMask, compute threshold/width/faceShadow smoothstep via Map Range or math nodes; darken base, add SDFColor if vector non-zero.
- Eye: sample EyeEm/EyeHighlight; compute eyeEmission per formula; feed Principled Emission Color and set Emission Strength to 1.0; keep base color.
- Ensure all nodes use WUWA_ prefix names matching tests; add ShaderNodeMapRange stub sockets if used.

- [ ] **Step 3: Run stub + Python tests**

Run "python Tools/Blender/tests/sp_material_nodes_stub.py" expecting "STUB BPY SMOKE OK", and full unittest command expecting all pass.

- [ ] **Step 4: Commit**

~~~powershell
git add Tools/Blender/io_import_scene_ueviewer/wuwa_material_nodes.py Tools/Blender/tests/sp_material_nodes_stub.py
git commit -m "Build WuWa toon, matcap, hair, face and eye graphs in Blender"
~~~

---

### Task 6: Blender WuWa effect, outline, stencil, generic graphs and animation

**Files:**
- Modify: Tools/Blender/io_import_scene_ueviewer/wuwa_material_nodes.py
- Modify: Tools/Blender/tests/sp_material_nodes_stub.py

**Interfaces:**
- _build_wuwa_effect(nt, spec, base_socket, state) -> socket adds emission and optional WUWA_ScrollMapping with frame driver for non-zero timeScaleR/timeScaleG.
- _build_wuwa_outline(nt, spec, base_socket, state) -> socket and stencil branch.
- Generic fallback in build_wuwa_material for any family with missing maps/params.

- [ ] **Step 1: Add failing tests for effects/outline/stencil/generic**

In stub script:
- Effect spec family effect, translucent blend, MainTex/FxMap/DissolveMap, scalar timeScaleR=0.25, scalar EmissiveStrength=2.0, vector EmissiveColor=(0.2,0.4,0.8,1). Assert WUWA_Tex_fx_map, WUWA_EffectEmission, Mapping node with frame driver (check FakeSocket driver expression set), material surface_render_method="BLENDED", blend_method="BLEND".
- Outline spec family outline with black base, assert WUWA_Outline marker/node, flat output, no PBR metallic/roughness links required.
- Stencil spec family stencil, assert material transparent (alpha 0 via value/alpha link or blend state) and marker ueviewer_wuwa_family == "stencil".
- Parameter-only generic WuWa with no textures and no family-specific switches: assert graph builds with base color set from BaseColorTint/default, no exceptions, no image nodes.
- Run stub test; expected failure for missing features.

- [ ] **Step 2: Implement**

Implement effect/outline/stencil/generic per shared formulas. For scroll, reuse sp_material_nodes._add_scroll_mapping with state["uv_socket"] from a ShaderNodeTexCoord and state["time_socket"] from _value_node + _add_time_driver; apply to FxMap/NoiseMask/DetailMap vectors. For outline, flat base color plus Principled with roughness 1.0/metallic 0/no PBR maps; for stencil, connect Value 0 to Alpha (and set blend BLEND) so it does not occlude. Disable emission via disable_principled_emission when no effect emission sockets exist. Ensure parameter-only materials set Base Color default tuple.

- [ ] **Step 3: Run Python tests**

Run "python Tools/Blender/tests/sp_material_nodes_stub.py" and full unittest discovery; expected all pass.

- [ ] **Step 4: Commit**

~~~powershell
git add Tools/Blender/io_import_scene_ueviewer/wuwa_material_nodes.py Tools/Blender/tests/sp_material_nodes_stub.py
git commit -m "Add WuWa effect, outline, stencil and generic Blender graphs"
~~~

---

### Task 7: Blender option, outline shell, docs and packaged zip

**Files:**
- Modify: Tools/Blender/io_import_scene_ueviewer/__init__.py, ui.py, material_builder.py, wuwa_material_nodes.py, Tools/Blender/README.md
- Regenerate: Tools/Blender/ueviewer_blender_plugin.zip

**Interfaces:**
- UEViewerSceneProperties.enable_wuwa_outline: BoolProperty(default=True, update=update_material_features_live).
- MaterialOptions.enable_wuwa_outline already added Task 4; options_from_props reads props.enable_wuwa_outline.
- "wuwa_material_nodes.ensure_wuwa_outline_shell(obj, options) -> object | None" creates/updates a duplicate mesh object obj.name + "_WUWA_Outline" linked to the same collections, sharing/copying mesh data, single outline material, copied armature/parent transforms, and a SOLIDIFY modifier (thickness=0.0015, offset=1.0, use_rim=False, use_flip_normals=True, material_offset=0); outline material uses backface culling and flat dark emission so only the inverted hull backfaces show. Idempotent: reuse existing *_WUWA_Outline or skip if obj.get("ueviewer_wuwa_outline_skip").
- Call ensure_wuwa_outline_shell from material_builder.setup_material_for_object after materials are set when options.enable_wuwa_outline and at least one material has family in body/hair/face; catch exceptions so import never fails if modifier setup is unsupported.

- [ ] **Step 1: Add option and shell helper**

Add property in __init__.py, UI checkbox col.prop(props, "enable_wuwa_outline") under Optional Material Features, copy in options_from_props, implement shell helper and call site. Update Tools/Blender/README.md WuWa section with roles/families, default game-style graph, outline option, sidecar v2, known limits (no HLSL/engine post-process parity).

- [ ] **Step 2: Verify with headless Blender**

Use existing scratch script scratch/munin_probe/blender_wuwa_material_check.py (extend it in scratch if needed) or create a small scratch script that loads an exported Anna folder, runs material_builder.setup_material_for_object with MaterialOptions(), and asserts:

~~~powershell
& 'C:\Software\blender-4.2.23-windows-x64\blender.exe' -b --python scratch/munin_probe/blender_wuwa_material_check.py
~~~

Expected: prints material families/nodes and "BLENDER WUWA MATERIAL SUPPORT PASS"; no Python exceptions; outline object created for character mesh when option enabled. Also run Python unittest discovery.

- [ ] **Step 3: Regenerate addon zip**

~~~powershell
@'
import os, zipfile
archive = "Tools/Blender/ueviewer_blender_plugin.zip"
base = "Tools/Blender/io_import_scene_ueviewer"
with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as zf:
    for root, dirs, files in os.walk(base):
        dirs[:] = sorted(d for d in dirs if d != "__pycache__")
        for name in sorted(files):
            if name.endswith((".pyc", ".pyo")):
                continue
            full = os.path.join(root, name)
            zf.write(full, os.path.relpath(full, base))
print("wrote", archive, os.path.getsize(archive))
'@ | python -
~~~

- [ ] **Step 4: Run Python tests and commit**

Run "python -m unittest discover -s Tools/Blender/tests -p \"test_*.py\" -v"; expected all pass. Commit:

~~~powershell
git add Tools/Blender/io_import_scene_ueviewer/__init__.py Tools/Blender/io_import_scene_ueviewer/ui.py Tools/Blender/io_import_scene_ueviewer/material_builder.py Tools/Blender/io_import_scene_ueviewer/wuwa_material_nodes.py Tools/Blender/README.md Tools/Blender/ueviewer_blender_plugin.zip
git commit -m "Add WuWa outline option and update Blender addon package"
~~~

---

### Task 8: Viewer WuWa shader core, texture planning, uniforms, dispatch and state

**Files:**
- Create: Unreal/Shaders/WuWa.ush
- Modify: Unreal/UnRenderer.cpp
- Regenerate: Unreal/Shaders.h (via build.sh)

**Interfaces:**
- Consumes: Task 1/2 FSPMaterialSpec with MasterKind::Wuwa, roles, scalars/vectors/switches, blend/two-sided/clip.
- Produces:
  - "static bool GL_WuWaShader(CShader& shader, CMaterialParams& Params)" in UnRenderer.cpp.
  - Shader source WuWa_ush generated into Shaders.h by Unreal/Shaders/make.pl.
  - Samplers: wuwaBaseTex, wuwaNormalTex, wuwaRampTex, wuwaRegionIdTex, wuwaTypeMaskTex, wuwaSignalTex, wuwaHairUvTex, wuwaEyeEmTex, wuwaEyeHiTex, wuwaMatcapTex, wuwaSecondTex, wuwaNoiseTex, wuwaFxTex, wuwaDetailTex, wuwaDissolveTex.
  - Feature defines: WUWA_HAS_BASE, WUWA_HAS_NORMAL, WUWA_HAS_RAMP, WUWA_HAS_REGION, WUWA_HAS_TYPEMASK, WUWA_HAS_MATCAP, WUWA_HAS_SIGNAL, WUWA_HAS_HAIRUV, WUWA_HAS_EYEEM, WUWA_HAS_EYEHI, WUWA_HAS_FX, WUWA_HAS_SECOND, WUWA_IS_BODY, WUWA_IS_HAIR, WUWA_IS_FACE, WUWA_IS_EYE, WUWA_IS_EFFECT, WUWA_IS_OUTLINE, WUWA_IS_STENCIL, WUWA_MASKED, WUWA_TWO_SIDED.
  - Dispatch in GL_NormalmapShader: if Params.SP and MasterKind == Wuwa try GL_WuWaShader, else GL_SilverPalaceShader; fallback to legacy on failure.
  - ApplySPMaterialState handles WuWa specs too (culling/two-sided, alpha test/threshold, blend mode via SetupUE3BlendMode).

- [ ] **Step 1: Create compile smoke shader and dispatch scaffold**

Create minimal Unreal/Shaders/WuWa.ush with GLSL 1.20 vertex/attribute declarations and a placeholder PixelShaderMain outputting magenta; add GL_WuWaShader call branch and fallback in UnRenderer.cpp. Build to verify Shaders.h regeneration and compile (expected build success, Shaders.h contains WuWa_ush).

- [ ] **Step 2: Implement texture planning, uniform binding and core shader**

In UnRenderer.cpp:
- Add GL_WuWaShader near GL_SilverPalaceShader, reusing SPGetScalar/SPGetVector/SPVec4/SPAddDefine/SPGetMaxTextureImageUnits/FSPFallbackTex/FSPTexturePlan:
  - Fixed plan BaseMap unit 0, NormalMap unit 1; optional roles in priority order: Ramp(2), RegionId(3), TypeMask(4), SignalMask(5), Matcap(6), HairUv(7), EyeEm(8), EyeHighlight(9), FxMap(10), SecondMap(11), NoiseMask(12), DetailMap(13), DissolveMap(14). If NextUnit >= MaxUnits skip remaining optional roles.
  - Bind each role via SPBindRoleTexture fallback: Base white, Normal flat normal, Ramp gray, RegionId white, TypeMask white, SignalMask white, Matcap black, etc.
  - Compile defines from roles/family/switches: include WUWA_HAS_* and WUWA_TWO_SIDED, WUWA_MASKED, family defines. Use Spec->GetSwitch("UsePBR", ...) and related switches where appropriate.
  - Set uniform samplers and core vectors/scalars: wuwaTime, wuwaClip, wuwaRampInt (default 0.3), wuwaMatcapColor, wuwaBaseColorTint, wuwaShadowWidth, wuwaShadowProcess, wuwaPbrRate (default 1), wuwaLightDir (GetHDRIKeyDirection()), plus existing lightingMode/lightIntensity/hdriKeyDir/key/fill/rim as needed.
- WuWa.ush core:
  - Vertex shader like SP: compute uv, normal, tangent basis, world/tangent light/eye vectors, worldNormal; include attribute vec4 normal; attribute vec3 tangent;.
  - Pixel shader: base sample or vec3(0.8)/parameter fallback; if WUWA_MASKED, if (baseAlpha * opacity < wuwaClip) discard; if WUWA_IS_STENCIL discard/alpha 0; if WUWA_IS_OUTLINE output flat base; normal sample RG reconstruct Z (B never Z), green inversion for DirectX->OpenGL: normal = vec3(r*2-1, 1-2g, sqrt(max(1-x*x-y*y, 0.0001))); two-sided flip; metallic = clamp(nr.b * PBRRate, 0.0, 1.0), roughness = clamp(nr.a, 0.05, 1.0); lighting/diffuse/PBR spec like SilverPalace/Generic; ramp multiply per formula; matcap mix per formula; if lightingMode == 0 output base color unlit; alpha opaque 1, masked 1 (discarded below clip), translucent baseAlpha*opacity.
- Integrate dispatch and state:
  - GL_NormalmapShader: if Params.SP and MasterKind == Wuwa call GL_WuWaShader; on false mark Spec->ShaderFailed = true and fall through to legacy. GL_SilverPalaceShader must not run for WuWa.
  - ApplySPMaterialState: works for WuWa; keep masked alpha test/blend/culling state.

- [ ] **Step 3: Build app and verify shader source/regression**

Run:

~~~powershell
$env:PATH='C:\BuildTools\bin;'+$env:PATH; & 'C:\BuildTools\bin\bash.exe' build.sh --64
~~~

Expected: build success; Unreal/Shaders.h contains WuWa_ush; run:

~~~powershell
node Tools/UModelMcp/test/live-viewer.mjs
~~~

Expected: exit 0, fixture viewer unaffected. Open a local WuWa Anna export with viewer/MCP and confirm logs contain no "WuWa shader compile error"; keep screenshot/log checks in scratch.

- [ ] **Step 4: Commit**

~~~powershell
git add Unreal/Shaders/WuWa.ush Unreal/Shaders.h Unreal/UnRenderer.cpp
git commit -m "Add viewer WuWa shader core and dispatch"
~~~

---

### Task 9: Viewer WuWa secondary features, effects, outline/stencil and full validation

**Files:**
- Modify: Unreal/Shaders/WuWa.ush, Unreal/UnRenderer.cpp (and optionally Unreal/Shaders/WuWaOutline.ush for auto shell)
- Modify: Tests/WuWaMaterialTests.cpp for any spec/role regressions found
- Modify: Tools/Blender/README.md only if validation finds doc inaccuracies
- Commit Unreal/Shaders.h if regenerated

**Interfaces:**
- GL_WuWaShader binds additional uniforms and feature defines for hair/face/eye/effect/outline/stencil using the shared formulas; viewer stores/uses time wuwaTime.
- Optional outline shell: if implemented as GL_DrawWuWaOutlineShell (or equivalent), it draws backface-culled expanded-normal shell for WuWa body/hair/face sections with outline color default (0.02,0.02,0.02,1); if this requires invasive render-loop changes, keep flat outline material rendering (required) and document the shell as a follow-up in the final report (per spec builder note).

- [ ] **Step 1: Extend WuWa.ush with secondary formulas**

Implement per shared formulas:
- Ramp/region/type-mask toon modulation (if not fully done in Task 8).
- Matcap sampling.
- Hair: HM/HN reading, streak/highlight, AO, gradient tint.
- Face: SDF threshold shadow and SDFColor tint.
- Eye: EM + HeightLight emission, LightEmissiveInt, EmissionColor.
- Effect: FxMap/EmissiveColor emission, scroll UV using wuwaTime + timeScaleR/timeScaleG, translucent/additive output (blend state from ApplySPMaterialState), emission strength.
- Outline: flat base/black output; Stencil: discard. Add sampler/uniform names consistent with Task 8 and bind in GL_WuWaShader (use fallback textures when absent; skip defines/textures when role missing).
- Add WUWA_HAS_* defines and uniform binding for new roles/vectors/scalars; ensure shader compiles for body, masked alpha, hair, face, eye, effect, outline variants by loading each local sample in viewer and checking logs for "WuWa shader compile error".

- [ ] **Step 2: Optional viewer outline shell pass**

If implementing: add WuWaOutline.ush (or vertex mode in WuWa.ush) with vertex extrusion along normal by uOutlineWidth * clamp(cameraDistanceFactor, 0.5, 2.0) and flat outline fragment color; add second draw pass in mesh draw loop for sections whose material family is body/hair/face when enabled; cull front faces, depth test on, blend off, draw after base geometry. If current render loop cannot support this without broad refactor, skip and note it; do not break material rendering.

- [ ] **Step 3: End-to-end validation**

Run full verification:

~~~powershell
$env:PATH='C:\BuildTools\bin;'+$env:PATH
& 'C:\BuildTools\bin\bash.exe' build.sh --tests --64
.\Tests\tests.exe
& 'C:\BuildTools\bin\bash.exe' build.sh --64
python -m unittest discover -s Tools/Blender/tests -p "test_*.py" -v
& 'C:\Software\blender-4.2.23-windows-x64\blender.exe' -b --python scratch/munin_probe/blender_wuwa_material_check.py
node Tools/UModelMcp/test/live-viewer.mjs
~~~

Expected: C++ tests 0 failures; Python tests all pass; headless Blender prints "BLENDER WUWA MATERIAL SUPPORT PASS"; live-viewer exits 0. Visually inspect local Anna viewer + Blender renders and representative local WuWa weapon/effect/outline exports in scratch (not committed); confirm viewer/Blender material appearance agree under shared default light and document known engine/lighting differences in final report.

- [ ] **Step 4: Check repository and commit**

~~~powershell
git status --short
~~~

Expected only intended modified/created tracked files plus pre-existing three deleted zip files; no scratch/game/keys/config artifacts staged. Commit (adjust add list to actually modified files; do not add scratch or deleted zips):

~~~powershell
git add Unreal/Shaders/WuWa.ush Unreal/UnRenderer.cpp Unreal/Shaders.h Tests/WuWaMaterialTests.cpp
git commit -m "Complete WuWa viewer material features and validation"
~~~
