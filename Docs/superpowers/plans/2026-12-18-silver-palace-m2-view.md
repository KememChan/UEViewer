# Silver Palace M2 (View) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax.

**Goal:** Parse and view Silver Palace UE5.4 assets in classic UEViewer: static meshes, skeletal meshes, textures, materials and animations load and feed the existing viewer.

**Architecture:** Extend UE5/Silver Palace parsing in place, using existing UE4 asset classes and CUE4Parse as oracle. Gate all new UE5 branches on `Ar.Game >= GAME_UE5_0` / `Ar.Game == GAME_SilverPalace` and `Ar.ArVerUE5`; leave UE1–UE4 paths unchanged. Probe real packages first where format details are uncertain.

**Tech Stack:** C++14 UEViewer classic, IoStore/Zen packages from M1, CUE4Parse reference at `C:\\Users\\Kem\\AppData\\Local\\Temp\\opencode\\cue4\\CUE4Parse-master`.

**Spec:** `docs/superpowers/specs/2026-12-18-silver-palace-support-design.md`

## Global Constraints

- Build: `$env:PATH="C:\\BuildTools\\bin;$env:PATH"; bash build.sh --64`; exe `umodel_64.exe` (copy any needed DLL when running from temp dirs).
- Game: `$GAME = "C:\\Users\\Kem\\Epic Games\\SilverPalaceLauncherEpic\\epic\\Game\\Silver Palace Epic\\SilverPalace"`; keys `$KEYS = "C:\\Users\\Kem\\AppData\\Local\\Temp\\opencode\\silverpalace-keys.json"`; run `-game=sp -aes=$KEYS -path=$GAME`.
- Silver Palace package `Ar.Ver` (UE4) = 522, `Ar.ArVerUE5` = 1012 (`PROPERTY_TAG_COMPLETE_TYPE_NAME`) with custom versions in package versioning info (loaded by M1 Zen parser).
- Excluded: Nanite/FastGeo/Landscape, full UE5 material graphs/shaders; simplified UEViewer material model. Non-SilverPalace UE5 versions out of scope unless trivially shared.
- No keys/game files committed.

## Review Focus

- UE5.4 property tag format: type-name tree instead of single type FName; flags byte (HasArrayIndex, HasPropertyGuid, HasPropertyExtensions, BoolTrue, SkippedSerialize, HasBinaryOrNativeSerialize); extensions; ArrayIndex only when flag set; BoolProperty value from BoolTrue flag; property size mismatch tolerance.
- Soft object paths (UE5 TopLevelAssetPath/soft path list) and object/class properties inside material texture parameter arrays.
- Bulk data / mip storage for UE5 textures when payload lives outside inline export (IoStore Zen bulk lookup / ubulk chunks).
- Static/skeletal mesh UE5.4 structure flags (SilverPalace follows some >=5.5 branches: extra 4 bytes, raw data header, LOD serialization changes); LOD fallback when Nanite-only.
- Preserve existing UE4 parsing/regression while adapting status/size checks.

---

### Task 1: UE5.4 property tag and value serialization

**Files:** `Unreal/UnObject.cpp` (`FPropertyTag`, `CTypeInfo::ReadUnrealProperty`, type helpers)

**Interfaces:**
- Consumes `FArchive::ArVerUE5`, `EUnrealEngineObjectUE5Version` (included via UE5Version.h), `FName`, `MapTypeName`.
- Produces UE5 tag parsing in `operator<<(FArchive&, FPropertyTag&)` for `Ar.ArVerUE5 >= PROPERTY_TAG_COMPLETE_TYPE_NAME`: read Name; if None return; read type-name tree (`FPropertyTypeNameNode` = FName + int32 InnerCount; loop with remaining counter); map primary name to Tag.Type; populate Tag.StrucName/EnumName/InnerType/ValueType from tree parameters; read DataSize int32; read flags byte; set BoolValue from BoolTrue flag; read ArrayIndex only if HasArrayIndex; read property Guid if HasPropertyGuid; read extensions if HasPropertyExtensions (byte; if OverridableInformation bit 0x02 clear then skip OverrideOperation byte + bool byte); store flags `PropertyTagFlags`, `PropertyTagExtension` on FPropertyTag. New FPropertyTag members: `uint8 TagFlags; uint8 TagExtension; bool bBoolTrue;`.
- Value fixes: BoolProperty in new tag uses Tag.BoolValue (already) and consumes no stream bytes if DataSize==0; allow mismatch seek to StopPos where UE5 skips zero-size values; SoftObjectProperty -> skip/consume `Tag.DataSize` bytes for unknown handling (no crash); add case for `NAME_SoftObjectProperty` in ReadUnrealProperty when property in table or ensure dropped properties skip; support StructProperty params lookup.

- [ ] **Step 1: Verification check (fails now)**

Run: `.\\umodel_64.exe -game=sp "-aes=$KEYS" "-path=$GAME" -dump '*MI_FX_MainDissolveADNoiseSubTex_Trans*' 2>&1 | Select-Object -Last 6`
Expected before: `wrong name index ...` inside `FPropertyTag<<` (pos 8/208E).

- [ ] **Step 2: Implement UE5 property tag parser and value handling**

Follow CUE4Parse `FPropertyTag.cs` new branch and `FPropertyTagData.cs` type tree parameter extraction. Keep old UE4 code untouched under else.

- [ ] **Step 3: Verification check (passes)**

Run same MI dump, plus Texture/Material/StaticMesh dumps below; expected no `wrong name index` from `FPropertyTag<<` and parse advances into object/mesh/texture serialization (subsequent errors are handled by later tasks).

- [ ] **Step 4: Commit** `Implement UE5.4 property tag parsing`

---

### Task 2: Materials (MaterialInstanceConstant / Material) with UE5.4 property tags

**Files:** `Unreal/UnrealMaterial/UnMaterial3.h`, `Unreal/UnrealMaterial/UnTexture*.cpp`, drop/read property adaptation.

- [ ] **Step 1: Probe RED** — `-dump '*MI_FX_MainDissolveADNoiseSubTex_Trans*'` (MI) and `-dump '*M_ScreenFoggy*'` (Material) after Task 1; record remaining mismatches/unknown properties.
- [ ] **Step 2: Implement** property-list/type fixes and needed UE5 material fields so MI parent/parameter arrays parse (TextureParameterValues, ScalarParameterValues, VectorParameterValues, parent chain); keep simplified material model.
- [ ] **Step 3: Verify GREEN** — both dumps exit 0 and show parent/texture/scalar/vector params parsed with no property mismatch errors.
- [ ] **Step 4: Commit**

---

### Task 3: Textures UE5.4 + bulk data

**Files:** `Unreal/UnrealMaterial/UnTexture4.cpp`, `UnPackage4.cpp` if bulk lookup needed.

- [ ] **Step 1: Probe RED** — `-dump '*T_UIFX_ComTab_02*'` (and `*T_AshleyBoss01_Pupil_A01_D*`); record format/mip/bulk errors.
- [ ] **Step 2: Implement** UE5.4 texture platform data/mip serialization and any bulk payload lookup needed for IoStore Zen packages; reuse existing BC7/BC7Prep/Oodle decode.
- [ ] **Step 3: Verify GREEN** — dump succeeds for UI and character textures; texture size/mip count known from `-dump`/viewer data.
- [ ] **Step 4: Commit**

---

### Task 4: StaticMesh4 UE5.4 / Silver Palace

**Files:** `Unreal/UnrealMesh/UnMesh4.cpp`, `Unreal/Mesh/StaticMesh.h` if needed.

- [ ] **Step 1: Probe RED** — `-dump '*SM_Template_Map_Floor*'` and a Silver Palace game static mesh; record first mismatch.
- [ ] **Step 2: Implement** UE5.4 UStaticMesh serialization, FStaticMeshRenderData/LOD/section/vertex buffers deltas per CUE4Parse `UStaticMesh.cs`, `FStaticMeshRenderData.cs`, `FStaticMeshLODResources.cs` (including SilverPalace +4 bytes, raw data header 6*uint32, >=5.5-style bHasRayTracingGeometry skip), map into existing `CStaticMesh` LOD/sections so existing viewer renders.
- [ ] **Step 3: Verify GREEN** — static mesh dumps succeed with vertices/indices/sections/materials; print summary (verts/tris/LODs) matches expected non-zero.
- [ ] **Step 4: Commit**

---

### Task 5: SkeletalMesh4 UE5.4 / Silver Palace

**Files:** `Unreal/UnrealMesh/UnMesh4.cpp`, `Unreal/Mesh/SkeletalMesh.h` if needed.

- [ ] **Step 1: Probe RED** — find a Silver Palace character skeletal mesh via full mount wildcard/strings and run `-dump`; record first mismatch.
- [ ] **Step 2: Implement** USkeletalMesh UE5.4 serialization deltas (CUE4Parse `USkeletalMesh.cs`, LOD render data/sections/skin weights/bones; SilverPalace >=5.5 branches) into existing skeletal mesh structures.
- [ ] **Step 3: Verify GREEN** — dump succeeds; bone/LOD/vertex counts reasonable.
- [ ] **Step 4: Commit**

---

### Task 6: Animations UE5.4 / Silver Palace

**Files:** `Unreal/UnrealMesh/UnAnim4.cpp`, `Unreal/Mesh/SkeletalMesh.h`/Animation structs.

- [ ] **Step 1: Probe RED** — find and `-dump` a Silver Palace UAnimSequence; record mismatch.
- [ ] **Step 2: Implement** UE5.4 anim sequence header/compressed data decoding compatible with existing animation loader; SilverPalace quirks from CUE4Parse.
- [ ] **Step 3: Verify GREEN** — dump succeeds; sequence length/tracks non-empty.
- [ ] **Step 4: Commit**

---

### Task 7: Viewer integration verification and regression

**Files:** `Unreal/UnrealMesh/*`, `Unreal/UnrealMaterial/*`, docs/README if usage changes.

- [ ] **Step 1: Run CLI regression** — all sampled dumps (`MI`, `M`, `T_UIFX`, `T_Ashley`, `SM_Template`, skeletal mesh, anim) exit 0 with no property mismatch/unknown errors; full mount still works.
- [ ] **Step 2: Existing viewer smoke test** — ensure UI opens sample meshes/textures/materials without crash; note manual screenshot check if possible.
- [ ] **Step 3: Commit** any fixes; update ledger; final review pack.
