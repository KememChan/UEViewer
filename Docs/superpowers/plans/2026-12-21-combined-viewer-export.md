# Combined Viewer Scene Export Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`[ ]`) syntax for tracking.

**Goal:** Export all models appended in the ImGui viewer together with the base model as one compatible ActorX `.psk`/`.pskx` or UEFormat `.uemodel` file, with their materials/textures and rig data.

**Architecture:** Collect the current viewer scene into a rendering-independent part list, build a temporary combined `CSkeletalMesh` or `CStaticMesh` in a pure builder, then pass it to the existing PSK/UEMODEL exporters. Shared-skeleton parts keep skinning/morphs/sockets; attached static or differently-rigged parts are rigid-bound to a target bone; materials and textures are exported by the existing material/texture exporters from the combined sections.

**Tech Stack:** C++ (classic C++/SDL2/OpenGL/ImGui UEViewer), MSVC x64 build via `build.sh --64` / `build.sh --tests --64`, first-party C++ test harness `Tests/tests.exe`, zero-dependency Node MCP tests/smokes under `Tools/UModelMcp/test`.

**Spec:** `Docs/superpowers/specs/2026-12-21-combined-viewer-export-design.md`

## Global Constraints

- Target is classic C++ `umodel_64.exe` (Windows x64, MSVC). Do not touch the Rust GPUI frontend.
- Pure merge logic must compile without `RENDERING` and be added to `Tests/tests.project`; rendering-only viewer collection must not be linked into the test target.
- Reuse existing writers: `ExportPsk` / `ExportStaticMesh` (`Exporters/ExportPsk.cpp`) and `ExportSkeletalMeshUEModel` / `ExportStaticMeshUEModel` (`Exporters/ExportUEModel.cpp`). Do not change their output formats.
- One model file is named after the base object; `OriginalMesh` on the combined mesh is the base's `OriginalMesh`.
- Materials/textures are not embedded in PSK/UEMODEL; they are written beside the model through existing `ExportObject`/`ExportMaterial` code. Honour `GExportMeshOnly`, `GExportLods`, `GCompressUEModel` as today.
- No embedded textures, no multi-mesh format changes, no posed/animation-frame baking, no Side-by-Side spacing.
- Shared-skeleton compatible means same bone names, same parent bone (by name/root), and same rest position/orientation within small float epsilon. Incompatible skeletal parts get all bones prefixed with `Part<N>_` (1-based extra index), parent indices remapped.
- Rigid-bound parts lose their own skeleton/weights/morphs and follow the target bone; weights are 1.0 on the target bone.
- Existing `Ctrl+X` / `Viewer->Export()` legacy route stays unchanged. MD5/glTF exports stay unchanged. Only menu `Export Viewed Model` and MCP `viewer export` PSK/UEMODEL use combined export when appended models exist.
- No dependencies, game files, keys, generated exports, screenshots, or leftover `umodel-automation.json` / `imgui.ini` / `umodel_64` processes.
- Build app with: `$env:PATH='C:\BuildTools\bin;'+$env:PATH; & 'C:\BuildTools\bin\bash.exe' build.sh --64`
- Build tests with: `$env:PATH='C:\BuildTools\bin;'+$env:PATH; & 'C:\BuildTools\bin\bash.exe' build.sh --tests --64` then run `.\Tests\tests.exe`.

## Review Focus

- **Reordered but equivalent sibling bones:** a part whose bone table order differs from the base but has matching names/parents/rest transforms must remap weights by name, not ordinal. Pinned in Task 1 test `TestCombinedSharedSkeleton`.
- **Bind-pose mismatch:** same bone names with different rest transforms must NOT reuse base bones; all part bones become `Part<N>_...`. Pinned in Task 2 test `TestCombinedRigidAndIncompatible`.
- **Rigid normal/tangent and weight conversion:** transforming packed normals/tangents, assigning weights 1.0 to the target bone, and ignoring source skeleton/morphs. Pinned in Task 2 test `TestCombinedRigidAndIncompatible`.
- **Attachment offsets/order and inactive offsets:** rotation+translation order must match the renderer, inactive attachments ignore offsets, unresolved sockets fall back to origin/root. Pinned in Task 4 test `TestRestAttachment`.
- **Large character scenes (>65,535 vertices) and missing streams/material dedupe:** 32-bit index buffers, missing UV/color fill, shared material pointer merging into one contiguous section. Pinned in Task 2 `TestCombinedLodsAndIndexSize` and Task 1/3 tests.

---

### Task 1: Combined skeletal builder core (shared skeleton, materials, vertices, morphs)

**Files:**
- Create: `Exporters/ExportCombined.h`
- Create: `Exporters/ExportCombined.cpp`
- Create: `Tests/CombinedExportTests.cpp`
- Modify: `Tests/tests.project` (add `CombinedExportTests.cpp` to `sources(TEST_MAIN)` and `$R/Exporters/ExportCombined.cpp` to `sources(MAIN)`)
- Modify: `Tests/TestHarness.h` (declare `void TestCombinedExport();`)
- Modify: `Tests/Main.cpp` (call `printf("[combined export]\n"); TestCombinedExport();` after `TestUEModelBuilder();`)

**Interfaces:**
- Consumes: `CSkeletalMesh`, `CSkelMeshLod`, `CSkelMeshBone`, `CMorphTarget`, `CSkelMeshSocket`, `CMeshSection`, `CIndexBuffer`, `UUnrealMaterial`; existing `Tests/TestHarness.h` `CHECK`/`CHECK_INT`/`CHECK_STR`.
- Produces in `Exporters/ExportCombined.h`:
  - `struct FCombinedScenePart { const CSkeletalMesh* Skel; const CStaticMesh* Stat; bool bRigidBind; int RigidBoneIndex; CCoords Transform; FCombinedScenePart(); };` (defaults: null/`false`/`0`/`identCoords`)
  - `bool BuildCombinedSkeletalMesh(const CSkeletalMesh& Base, const TArray<FCombinedScenePart>& Extras, bool bExportLods, CSkeletalMesh& Out, FString* OutError = NULL);`
  - (Declarations for Task 2/3/4 APIs may be added in their own tasks; do not define unused functions yet.)
  - Caller constructs `Out` fresh, e.g. `CSkeletalMesh Out(Base.OriginalMesh);`; builder sets `Out.OriginalMesh = Base.OriginalMesh` and fills the fresh object. On error return `false` and set `*OutError` when provided.

**Task 1 synthetic test data (build helpers in `Tests/CombinedExportTests.cpp`):**
- Base skeletal mesh (`Base.OriginalMesh = NULL`, `Base.Anim = (const CAnimSet*)0x1234` sentinel, `MeshOrigin=(1,2,3)`, `MeshScale=(1,1,1)`, `RotOrigin=(0,0,0)`):
  - Bones in order: `Root` (parent `-1`, pos origin, orientation identity), `Spine` (parent `0`, pos `(0,0,10)`, identity), `Arm` (parent `0`, pos `(0,5,10)`, identity).
  - LOD0 `NumTexCoords=1`, 3 verts at `(0,0,0),(1,0,0),(0,1,0)`, packed canonical normal `(0,0,1)`, tangent `(1,0,0)`, UV0 `(0,0),(1,0),(0,1)`; canonical bones: v0 `Bone[0]=0, PackedWeights=255`; v1 `Bone[0]=1, Bone[1]=0, PackedWeights=0x00007F80` (`128` in low byte for bone1, `127` in second byte for bone0); v2 `Bone[0]=2, PackedWeights=255`; raw 8-slot influences: v0 slot0 `(0,255)`; v1 slot0 `(1,128)`, slot1 `(0,127)`; v2 slot0 `(2,255)`; remaining slots `(-1,0)`.
  - One section `MaterialA (fake pointer `(UUnrealMaterial*)0x100`)` 1 face, indices `[0,1,2]`.
  - Socket `"Hand"` on bone `"Spine"`, identity transform.
  - No vertex colors, no morphs.
- Extra skeletal mesh (`Extras[0].Skel`):
  - Same rest-pose skeleton but sibling order `Root` (parent `-1`), `Arm` (parent `0`), `Spine` (parent `0`), with the same positions/orientations.
  - LOD0 `NumTexCoords=2`, 3 verts at `(10,0,0),(11,0,0),(10,1,0)`, same canonical normal/tangent, UV0 `(0.1,0.2),(0.3,0.4),(0.5,0.6)`, ExtraUV[0] `(0.7,0.8),(0.9,1.0),(1.1,1.2)`; vertex colors `(1,2,3,4),(5,6,7,8),(9,10,11,12)`.
  - Canonical bone indices: source idx `2 = Spine` -> v0 Bone[0]=2 weight 255; v1 Bone[0]=1 (Arm) weight 128, Bone[1]=0 weight 127; v2 Bone[0]=2 weight 255.
  - Raw influences: v0 slots 1..5 `(2,100),(0,50),(2,30),(0,20),(2,10)` then `(-1,0)` for remaining; v1 slot0 `(1,128)`, slot1 `(0,127)`; v2 slot0 `(2,255)`.
  - One section `MaterialB ((UUnrealMaterial*)0x200)` 1 face, indices `[0,1,2]`.
  - Morph target `"Blink"` with one LOD0 vertex: `VertexIndex=2`, `PositionDelta=(0,0,1)`, `NormalDelta=(0,0,1)`.
  - Socket `"Cape"` on bone `"Spine"`.

- [ ] **Step 1: Write the failing test**

In `Tests/CombinedExportTests.cpp` implement `TestCombinedSharedSkeleton()` using the synthetic data above, and expose `void TestCombinedExport()` that calls it. Assertions:

```cpp
CSkeletalMesh Out(NULL);
FString Err;
CHECK(BuildCombinedSkeletalMesh(Base, Extras, false, Out, &Err));
CHECK(Err.IsEmpty());
CHECK_INT(Out.RefSkeleton.Num(), 3);
CHECK_INT(Out.Lods.Num(), 1);
const CSkelMeshLod& L = Out.Lods[0];
CHECK_INT(L.NumVerts, 6);
CHECK_INT(L.NumTexCoords, 2);
CHECK_INT(L.Indices.Num(), 6);
int Idx[6];
CIndexBuffer::IndexAccessor_t Accessor = L.Indices.GetAccessor();
for (int i = 0; i < 6; i++) Idx[i] = Accessor(i);
CHECK_INT(Idx[0], 0); CHECK_INT(Idx[1], 1); CHECK_INT(Idx[2], 2);
CHECK_INT(Idx[3], 3); CHECK_INT(Idx[4], 4); CHECK_INT(Idx[5], 5);
CHECK_INT(L.Sections.Num(), 2);
CHECK(L.Sections[0].Material == (UUnrealMaterial*)0x100);
CHECK(L.Sections[1].Material == (UUnrealMaterial*)0x200);
CHECK_INT(L.Sections[0].FirstIndex, 0); CHECK_INT(L.Sections[0].NumFaces, 1);
CHECK_INT(L.Sections[1].FirstIndex, 3); CHECK_INT(L.Sections[1].NumFaces, 1);
// Sibling reorder -> source index 2 (Spine) maps to output index 1.
CHECK_INT(L.Verts[3].Bone[0], 1);
CHECK_INT(L.Verts[3].PackedWeights, 255);
CHECK(L.RawInfluences != NULL);
CHECK_INT(L.RawInfluences[3 * MAX_MESH_INFLUENCES + 0].Bone, 1);
CHECK_INT(L.RawInfluences[3 * MAX_MESH_INFLUENCES + 0].Weight, 100);
CHECK_INT(L.RawInfluences[3 * MAX_MESH_INFLUENCES + 1].Bone, 0);
CHECK_INT(L.RawInfluences[3 * MAX_MESH_INFLUENCES + 4].Bone, 1);
CHECK_INT(L.RawInfluences[3 * MAX_MESH_INFLUENCES + 5].Bone, -1);
// UV / color fill.
CHECK(L.ExtraUV[0] != NULL);
CHECK(L.ExtraUV[0][0].U == 0.0f && L.ExtraUV[0][0].V == 0.0f);
CHECK(L.ExtraUV[0][3].U == 0.7f && L.ExtraUV[0][3].V == 0.8f);
CHECK(L.VertexColors != NULL);
CHECK_INT(L.VertexColors[0].R, 255); CHECK_INT(L.VertexColors[0].G, 255);
CHECK_INT(L.VertexColors[0].B, 255); CHECK_INT(L.VertexColors[0].A, 255);
CHECK_INT(L.VertexColors[3].R, 1); CHECK_INT(L.VertexColors[3].G, 2);
CHECK_INT(L.VertexColors[3].B, 3); CHECK_INT(L.VertexColors[3].A, 4);
// Morphs and sockets.
CHECK_INT(Out.Morphs.Num(), 1);
CHECK_STR(*Out.Morphs[0]->Name, "Blink");
CHECK_INT(Out.Morphs[0]->Lods[0].Vertices.Num(), 1);
CHECK_INT(Out.Morphs[0]->Lods[0].Vertices[0].VertexIndex, 5);
CHECK_INT(Out.Sockets.Num(), 2);
CHECK_STR(*Out.Sockets[0].Name, "Hand");
CHECK_STR(*Out.Sockets[1].Name, "Cape");
CHECK(Out.Anim == (const CAnimSet*)0x1234);
CHECK(Out.MeshOrigin.X == 1.0f && Out.MeshOrigin.Y == 2.0f && Out.MeshOrigin.Z == 3.0f);
// Existing UEMODEL writer accepts the combined mesh.
TArray<byte> UEModel;
CHECK(BuildSkeletalMeshUEModelData("Combined", "/Game/Test/Combined", &Out, false, UEModel));
CHECK(UEModel.Num() > 8);
CHECK(memcmp(UEModel.GetData(), "UEFORMAT", 8) == 0);
```

Also add `TestCombinedMaterialDedupe()` with an extra skeletal part referencing `MaterialA`: expect `L.Sections.Num()==1`, `L.Sections[0].NumFaces==2`, and all 6 indices contiguous `[0,1,2,3,4,5]`.

- [ ] **Step 2: Run test to verify it fails**

Run: `$env:PATH='C:\BuildTools\bin;'+$env:PATH; & 'C:\BuildTools\bin\bash.exe' build.sh --tests --64`
Expected: build fails because `ExportCombined.h` / `BuildCombinedSkeletalMesh` do not exist (or the new test fails to link).

- [ ] **Step 3: Implement `ExportCombined.h` and shared-skeleton merge in `ExportCombined.cpp`**

Implement:
- Header declarations above, include `Core.h` + `Math3D.h`, forward-declare mesh/material/anim classes. `ExportCombined.cpp` includes `Core.h`, `UnCore.h`, `UnObject.h`, `Mesh/SkeletalMesh.h`, `Mesh/StaticMesh.h`, `UnrealMaterial/UnMaterial.h`, `ExportCombined.h`.
- `SetError(FString* OutError, const char* fmt, ...)` using `appSprintf`/`FString::Printf` style.
- Skeleton compatibility check: for each source bone, find output bone by case-insensitive name; compare parent bone by name if source index > 0 (otherwise both must be root), compare `Position` with `fabsf` <= `1e-3f` on all axes and `Orientation` absolute dot >= `0.9999f` (or component tolerance `1e-3f`). For compatible parts build `BoneMap[src] -> output index`; append no bones. (Incompatible skeleton support is Task 2, but structure the helper so Task 2 only adds the append branch.)
- Material slots: scan selected LODs of Base + Extras in order; assign one global slot per distinct `UUnrealMaterial*` pointer (including one slot for null if encountered); output sections are grouped per material slot per LOD with contiguous faces.
- For selected LOD list (Task 1 can build LOD0; if `bExportLods` is false and Base has 0 LODs return error; structure the LOD loop so Task 2 adds multi-LOD selection):
  - Output `NumVerts = sum` of part placeable vertex counts; `NumTexCoords = max(1, max part NumTexCoords)`; set `Lod->NumTexCoords` before `AllocateVerts`; copy `Verts` common fields and remap canonical `Bone[]` via part bone map; preserve `PackedWeights`.
  - Allocate `RawInfluences` for every output LOD (8 slots × NumVerts, init `-1/0`): copy and remap source raw slots when source `RawInfluences` exists; otherwise derive slots from canonical 4 weights (byte j of `PackedWeights` paired with `Bone[j]` while `Bone[j]>=0` and weight != 0).
  - UV copies: UV0 from source; `ExtraUV[uv-1]` for source uv < source NumTexCoords; zero-fill beyond source NumTexCoords.
  - Vertex colors: if any part in the LOD has `VertexColors`, allocate output colors; copy per-part colors or fill `FColor(255,255,255,255)`.
  - Indices: remap each source section's triangles by part vertex offset, group by material slot, set section `FirstIndex`/`NumFaces` and fill 16-bit `CIndexBuffer` (32-bit if NumVerts > 65535, Task 2 tests it).
- Copy Base `RefSkeleton`, `Sockets` (append sockets from extras if name not present case-insensitively), `Anim`, `MeshOrigin`, `MeshScale`, `RotOrigin`.
- Copy morph targets from Base and Extras into `Out.Morphs` as newly allocated `CMorphTarget` objects; for each LOD source morph copy, offset `VertexIndex` by that part's LOD vertex offset; deterministic collision naming (if a name is already used, set it to `Part<N>_<OriginalName>`, adding numeric suffix if still taken); ensure every combined morph has a `Lods` entry per emitted LOD (empty if source lacks it).
- Set `Out.OriginalMesh = Base.OriginalMesh`. Return `false` with error for null/empty base LODs or invalid part descriptor; never dereference user material pointers.
- Ensure `ExportCombined.cpp` uses only non-rendering APIs (no `RENDERING`-guarded headers).

- [ ] **Step 4: Run tests to verify pass**

Run: `$env:PATH='C:\BuildTools\bin;'+$env:PATH; & 'C:\BuildTools\bin\bash.exe' build.sh --tests --64` then `.\Tests\tests.exe`.
Expected: all checks pass, including existing `[uemodel builder]` checks, `0 failure(s)`.

- [ ] **Step 5: Commit**

```bash
git add Exporters/ExportCombined.h Exporters/ExportCombined.cpp Tests/CombinedExportTests.cpp Tests/tests.project Tests/TestHarness.h Tests/Main.cpp
git commit -m "Add combined skeletal mesh builder for shared-skeleton scenes"
```

---

### Task 2: Rigid-bound parts, incompatible skeletons, multi-LOD and 32-bit indices

**Files:**
- Modify: `Exporters/ExportCombined.cpp` (add incompatible bone append, rigid transform/bind, LOD selection, 32-bit indices, validation errors)
- Modify: `Tests/CombinedExportTests.cpp` (add `TestCombinedRigidAndIncompatible`, `TestCombinedLodsAndIndexSize`, `TestCombinedErrors`; call from `TestCombinedExport`)

**Interfaces:**
- Consumes: Task 1 `BuildCombinedSkeletalMesh` / `FCombinedScenePart`; existing `Pack`/`Unpack`, `CCoords`/`CAxis` from `Math3D.h`.
- Produces: `FCombinedScenePart::bRigidBind`, `RigidBoneIndex`, `Transform` honored; `BuildCombinedSkeletalMesh` supports incompatible non-rigid skeletons and multi-LOD (`bExportLods`).

- [ ] **Step 1: Write failing tests**

`TestCombinedRigidAndIncompatible`:
- Base skeleton `Root`(parent `-1`) + `Spine`(parent `0`, pos `(0,0,10)`), one LOD with 3 verts / 1 triangle / `MaterialA`.
- `Extras[0]` skeletal incompatible: bones `OwnRoot` (parent `-1`) and `OwnBone` (parent `0`, pos `(1,0,0)`); 3 verts weighted source idx `1,0,0`; `MaterialB`; not rigid.
- `Extras[1]` static rigid: 3 verts at `(1,0,0),(2,0,0),(1,1,0)`, normal `(1,0,0)` packed canonical, tangent `(0,1,0)`, `MaterialC`; `bRigidBind=true`, `RigidBoneIndex=1`, `Transform`: axis0 `(0,1,0)`, axis1 `(-1,0,0)`, axis2 `(0,0,1)`, origin `(10,20,30)`.
- `Extras[2]` skeletal rigid: own skeleton `StrayRoot` + `StrayBone`, 3 verts triangle `MaterialD`, morph `"IgnoredMorph"`; `bRigidBind=true`, `RigidBoneIndex=0`, identity `Transform`.
Assertions:

```cpp
CHECK(BuildCombinedSkeletalMesh(Base, Extras, false, Out, &Err));
CHECK_STR(*Out.RefSkeleton[2].Name, "Part1_OwnRoot");
CHECK_STR(*Out.RefSkeleton[3].Name, "Part1_OwnBone");
CHECK_INT(Out.RefSkeleton[2].ParentIndex, 0); // or the output root index
CHECK_INT(Out.RefSkeleton[3].ParentIndex, 2);
CHECK_INT(Out.RefSkeleton.Num(), 4); // Extras[2] bones ignored
const CSkelMeshLod& L = Out.Lods[0];
CHECK_INT(L.NumVerts, 12); // base 3 + Extra0 3 + rigid static 3 + rigid skeletal 3
CHECK_INT(L.Sections.Num(), 4); // MaterialA, MaterialB, MaterialC, MaterialD
CHECK_INT(L.Verts[3].Bone[0], 3); // Extra0 source idx1 (OwnBone) -> output 3
CHECK_INT(L.Verts[4].Bone[0], 2); // Extra0 source idx0 (OwnRoot) -> output 2
CHECK_INT(L.Verts[6].Bone[0], 1); // rigid static bound to Spine
CHECK_INT(L.Verts[6].PackedWeights, 255);
CHECK_INT(L.Verts[6].Bone[1], -1);
CHECK_INT(L.Verts[9].Bone[0], 0); // rigid skeletal bound to Root
CHECK_INT(L.Verts[9].PackedWeights, 255);
CVec3 P; OutTransformCheck: transform.UnTransformPoint(CVec3(1,0,0), P) -> P == (10,21,30)
CHECK(fabsf(L.Verts[6].Position.X - 10.0f) < 1e-4f);
CHECK(fabsf(L.Verts[6].Position.Y - 21.0f) < 1e-4f);
CHECK(fabsf(L.Verts[6].Position.Z - 30.0f) < 1e-4f);
CVec3 N; Unpack(N, L.Verts[6].Normal);
CHECK(fabsf(N.X) < 1e-3f && fabsf(N.Y - 1.0f) < 1e-3f && fabsf(N.Z) < 1e-3f);
CHECK_INT(L.RawInfluences[6 * MAX_MESH_INFLUENCES + 0].Bone, 1);
CHECK_INT(L.RawInfluences[6 * MAX_MESH_INFLUENCES + 0].Weight, 255);
CHECK_INT(L.RawInfluences[6 * MAX_MESH_INFLUENCES + 1].Bone, -1);
CHECK_INT(Out.Morphs.Num(), 0); // rigid part morph ignored
```

`TestCombinedLodsAndIndexSize`:
- Build base with LOD0 and LOD1 (3 verts each, different positions); extra has only LOD0; verify `bExportLods=true` -> `Out.Lods.Num()==2` and LOD1 has only base verts (3), `bExportLods=false` -> 1 LOD. Use extra static rigid or shared skeletal.
- Build base with 65,536 vertices (one triangle `[0,1,2]`, `PackedWeights=255`, canonical bone 0) + one extra shared part with 3 vertices (one triangle): total 65,539 vertices; expect `Out.Lods[0].Indices.Is32Bit()==true` and accessor values remapped correctly. (Allocate only canonical verts on the large source so the builder derives raw influences.)

`TestCombinedErrors`:
- Null `FCombinedScenePart` (both `Skel` and `Stat` null) -> `BuildCombinedSkeletalMesh` returns `false`, `Err.IsEmpty()==false`.
- `bRigidBind=true` with `RigidBoneIndex` out of range (e.g. `999`) -> returns `false` with error.
- Base `Lods.Num()==0` -> returns `false` with error.

- [ ] **Step 2: Run tests to verify they fail**

Run: `$env:PATH='C:\BuildTools\bin;'+$env:PATH; & 'C:\BuildTools\bin\bash.exe' build.sh --tests --64` then `.\Tests\tests.exe`.
Expected: failures on missing `Part1_...` bones, wrong rigid transforms/weights, LOD/index checks, or missing errors.

- [ ] **Step 3: Implement in `ExportCombined.cpp`**

- Incompatible skeleton branch: when `!CanMapSkeleton`, append all part bones to `Out.RefSkeleton` with `Name = "Part<N>_" + sourceName` (N = 1-based extra index), copy `Position/Orientation`, map `ParentIndex` to `0` for source root or to newly appended parent index; map vertex/raw bone indices to these new output indices. Ensure names unique (if prefix collision, add numeric suffix).
- Rigid part path: require valid `RigidBoneIndex` in `[0, Out.RefSkeleton.Num())` when `bRigidBind`; for each vertex copy common fields, transform position with `Transform.UnTransformPoint(src, dst)`, decode normal/tangent, transform direction with `Transform.axis.UnTransformVector`, normalize, encode packed normal/tangent preserving sign/binormal byte; set canonical `PackedWeights=255`, `Bone[0]=RigidBoneIndex`, `Bone[1..3]=-1`; write raw slot 0 `(RigidBoneIndex,255)` and rest `(-1,0)`; ignore source skeleton/morphs/sockets for rigid parts. Material still comes from source sections.
- Packed normal decode/encode: add helpers that handle both UE4/FModel encoding (when the relevant `OriginalMesh` is `SkeletalMesh4`/`StaticMesh4` under `UNREAL4`) and canonical `Pack`/`Unpack` encoding, using the same formulas as `ExportUEModel.cpp` `UnpackNormalFModel`/`UnpackTangentFModel` and inverse encoding; preserve the 4th byte/sign. In `BuildCombinedSkeletalMesh` choose the base mesh's encoding for output; decode source per source mesh type.
- LOD selection: `MaxLod = bExportLods ? max(Base.Lods.Num(), all extra Lods.Num()) : 1`; for each LOD `i` include Base if `i < Base.Lods.Num()` and each extra if its LOD exists; skip empty parts; if all parts missing for an LOD, stop/skip that LOD; build sections/materials across selected LODs. For `bExportLods=false` only LOD0.
- 32-bit indices: after computing total output vertices, if `> 65535` fill `Indices32` and accessor values as `uint32`; else `Indices16`.
- Validation: reject null part with both sources null; reject `Skel` with `Lods.Num()==0`? (A part with 0 LODs may be skipped with warning; base 0 LODs is error; rigid index out of range error). Set `OutError` via helper for every false return.

- [ ] **Step 4: Run tests and verify pass**

Run tests command; expected existing + new checks pass, `0 failure(s)`.

- [ ] **Step 5: Commit**

```bash
git add Exporters/ExportCombined.cpp Tests/CombinedExportTests.cpp
git commit -m "Support rigid parts, incompatible skeletons and multi-LOD in combined builder"
```

---

### Task 3: Combined static builder

**Files:**
- Modify: `Exporters/ExportCombined.h` (declare `BuildCombinedStaticMesh`)
- Modify: `Exporters/ExportCombined.cpp` (implement static merge; reuse material-slot/index helpers where practical)
- Modify: `Tests/CombinedExportTests.cpp` (add `TestCombinedStatic`)

**Interfaces:**
- Consumes: `FCombinedScenePart`, material-slot grouping logic from Tasks 1–2.
- Produces: `bool BuildCombinedStaticMesh(const CStaticMesh& Base, const TArray<FCombinedScenePart>& Extras, bool bExportLods, CStaticMesh& Out, FString* OutError = NULL);`. Caller constructs `CStaticMesh Out(Base.OriginalMesh);`.

- [ ] **Step 1: Write failing test `TestCombinedStatic`**

Build:
- Base static mesh: `OriginalMesh=NULL`; LOD0 3 verts at `(0,0,0),(1,0,0),(0,1,0)`, normal `(0,0,1)`, UV0 values, no colors, `MaterialA`, triangle `[0,1,2]`.
- `Extras[0]` static: 3 verts at `(2,0,0),(3,0,0),(2,1,0)`, `MaterialB`, UV0 + UV1 values, vertex colors `(1,2,3,4),(5,6,7,8),(9,10,11,12)`, triangle `[0,1,2]`.
- `Extras[1]` skeletal: 3 verts at `(4,0,0),(5,0,0),(4,1,0)`, `MaterialA`, canonical normal/tangent and UV0, triangle `[0,1,2]`.
Assertions:

```cpp
CStaticMesh Out(NULL);
CHECK(BuildCombinedStaticMesh(Base, Extras, false, Out, &Err));
CHECK(Err.IsEmpty());
CHECK_INT(Out.Lods.Num(), 1);
const CStaticMeshLod& L = Out.Lods[0];
CHECK_INT(L.NumVerts, 9);
CHECK_INT(L.NumTexCoords, 2);
CHECK_INT(L.Sections.Num(), 2);
CHECK(L.Sections[0].Material == (UUnrealMaterial*)0x100);
CHECK(L.Sections[1].Material == (UUnrealMaterial*)0x200);
CHECK_INT(L.Sections[0].FirstIndex, 0); CHECK_INT(L.Sections[0].NumFaces, 2);
CHECK_INT(L.Sections[1].FirstIndex, 6); CHECK_INT(L.Sections[1].NumFaces, 1);
// Material A groups base (0,1,2) then skeletal extra (6,7,8); B groups static extra (3,4,5).
CIndexBuffer::IndexAccessor_t Accessor = L.Indices.GetAccessor();
const int Expect[9] = {0,1,2,6,7,8,3,4,5};
for (int i = 0; i < 9; i++) CHECK_INT(Accessor(i), Expect[i]);
CHECK(L.ExtraUV[0] != NULL);
CHECK(L.ExtraUV[0][0].U == 0.0f && L.ExtraUV[0][0].V == 0.0f);
CHECK(L.VertexColors != NULL);
CHECK_INT(L.VertexColors[0].R, 255); CHECK_INT(L.VertexColors[0].A, 255);
CHECK_INT(L.VertexColors[3].R, 1); CHECK_INT(L.VertexColors[3].A, 4);
CHECK_INT(L.VertexColors[6].R, 255);
TArray<byte> UEModel;
CHECK(BuildStaticMeshUEModelData("CombinedStatic", "/Game/Test/CombinedStatic", &Out, false, UEModel));
CHECK(UEModel.Num() > 8 && memcmp(UEModel.GetData(), "UEFORMAT", 8) == 0);
```

- [ ] **Step 2: Run tests to verify fail**

Build/run tests; expected undefined `BuildCombinedStaticMesh`.

- [ ] **Step 3: Implement `BuildCombinedStaticMesh`**

- Reuse the material-slot map and grouped-section/index logic; scan selected LODs of Base + all extras (static and skeletal; rigid flag/transform ignored for static output, vertices are copied at rest). `Out.OriginalMesh = Base.OriginalMesh`.
- For each LOD, allocate `CStaticMeshLod` via placement new in `Out.Lods`; set `NumTexCoords = max(1, max part NumTexCoords)`; `AllocateVerts(total)`; copy common `CMeshVertex` fields from `CStaticMeshVertex` or `CSkelMeshVertex` via `static_cast<const CMeshVertex&>`; UV1+ fill/zero; colors allocate/fill white as in Task 1; indices grouped by material with uint16/uint32 threshold.
- Validate `Base.Lods.Num()>0` and nextra descriptors have a source; return false + error otherwise. If `bExportLods` true support multiple LODs with missing part LODs omitted.

- [ ] **Step 4: Run tests and verify pass**

Run tests; expected all pass, `0 failure(s)`.

- [ ] **Step 5: Commit**

```bash
git add Exporters/ExportCombined.h Exporters/ExportCombined.cpp Tests/CombinedExportTests.cpp
git commit -m "Add combined static mesh builder"
```

---

### Task 4: Rest-pose attachment coordinate helper

**Files:**
- Modify: `Exporters/ExportCombined.h` (add `FCombinedAttachment`, `FRestAttachmentResult`, `ComputeRestBoneCoords`, `ComputeRestAttachment`)
- Modify: `Exporters/ExportCombined.cpp` (implement rest coordinates and attachment/offset transform)
- Modify: `Tests/CombinedExportTests.cpp` (add `TestRestAttachment`)

**Interfaces:**
- Produces:
```cpp
struct FCombinedAttachment
{
    bool bAttached;
    const char* SocketOrBoneName;
    int SocketIndex;
    int BoneIndex;
    CVec3 OffsetPos;
    CVec3 OffsetRot;
    FCombinedAttachment(); // false, "", -1, -1, zero, zero
};
struct FRestAttachmentResult
{
    bool bResolved;
    bool bIdentity;
    int TargetBone;
    CCoords Transform;
    FRestAttachmentResult();
};
void ComputeRestBoneCoords(const CSkeletalMesh& Mesh, TArray<CCoords>& OutCoords);
FRestAttachmentResult ComputeRestAttachment(const CSkeletalMesh& ParentMesh, const FCombinedAttachment& Att);
```
- Semantics: `ComputeRestBoneCoords` fills model-space rest coordinates per bone, matching `CSkelMeshInstance::SetMesh` + `ComputeMeshSpaceCoords` rest pose: build base transform from `RotOrigin` via `RotatorToAxis`, scale axes by `MeshScale`, origin from `-MeshOrigin`; root bone has conjugated `Orientation` and `BaseTransformScaled.UnTransformCoords(rootLocal, out[0])`; children use `out[parent].UnTransformCoords(local, out[i])`. `ComputeRestAttachment` returns: inactive attachment -> `{bResolved=true, bIdentity=true, TargetBone=0, identity}` ignoring offsets; active `"(Skeleton)"` -> target bone 0 + offset transform; active socket/bone -> resolve socket by `SocketIndex` (fallback name) then its bone, or direct `BoneIndex` (fallback name), compute `BoneCoords.UnTransformCoords(socket.Transform, result)` and apply renderer offset composition `socket * Rz(OffsetRot[2]) * Rx(OffsetRot[0]) * Ry(OffsetRot[1]) * T(OffsetPos)`; unresolved -> `{bResolved=false, bIdentity=true, TargetBone=0, identity}`. `bIdentity` is true when the final transform is within `1e-6` of identity. Use `identCoords`; include `UnrealMesh/UnMathTools.h` for `RotatorToAxis`.

- [ ] **Step 1: Write failing test `TestRestAttachment`**

Synthetic skeleton: `Root` origin identity parent `-1`, `Child` pos `(10,0,0)` identity parent `0`; `MeshOrigin/MeshScale` identity defaults (set scale `(1,1,1)` explicitly); socket 0 `"Hand"` on bone `"Child"` with `Transform.origin=(5,0,0)` identity axis.
Assertions:

```cpp
TArray<CCoords> Coords;
ComputeRestBoneCoords(Mesh, Coords);
CHECK_INT(Coords.Num(), 2);
CHECK(Coords[0].origin.X == 0.0f);
CHECK(fabsf(Coords[1].origin.X - 10.0f) < 1e-4f);

FCombinedAttachment A;
FRestAttachmentResult R = ComputeRestAttachment(Mesh, A);
CHECK(R.bResolved && R.bIdentity);
CHECK_INT(R.TargetBone, 0);

A.bAttached = true; A.SocketOrBoneName = "Hand"; A.SocketIndex = 0; A.BoneIndex = -1;
R = ComputeRestAttachment(Mesh, A);
CHECK(R.bResolved && !R.bIdentity);
CHECK_INT(R.TargetBone, 1);
CVec3 P; R.Transform.UnTransformPoint(CVec3(0,0,0), P);
CHECK(fabsf(P.X - 15.0f) < 1e-4f && fabsf(P.Y) < 1e-4f);

A.OffsetPos.Set(1,0,0); A.OffsetRot.Set(0,0,90);
R = ComputeRestAttachment(Mesh, A);
R.Transform.UnTransformPoint(CVec3(0,0,0), P);
CHECK(fabsf(P.X - 15.0f) < 1e-4f && fabsf(P.Y - 1.0f) < 1e-4f && fabsf(P.Z) < 1e-4f);

A = FCombinedAttachment(); A.bAttached = true; A.SocketOrBoneName = "(Skeleton)";
A.OffsetPos.Set(1,2,3);
R = ComputeRestAttachment(Mesh, A);
CHECK(R.bResolved && !R.bIdentity); CHECK_INT(R.TargetBone, 0);
R.Transform.UnTransformPoint(CVec3(0,0,0), P);
CHECK(fabsf(P.X-1) < 1e-4f && fabsf(P.Y-2) < 1e-4f && fabsf(P.Z-3) < 1e-4f);

A = FCombinedAttachment(); A.bAttached = true; A.SocketOrBoneName = "Missing";
R = ComputeRestAttachment(Mesh, A);
CHECK(!R.bResolved && R.bIdentity); CHECK_INT(R.TargetBone, 0);

A = FCombinedAttachment(); A.SocketOrBoneName = "Hand"; A.SocketIndex = 0; A.OffsetPos.Set(9,9,9);
R = ComputeRestAttachment(Mesh, A); // inactive ignores offsets
CHECK(R.bResolved && R.bIdentity); CHECK_INT(R.TargetBone, 0);
```

- [ ] **Step 2: Run tests to verify fail**

Build/run tests; expected undefined `ComputeRest...` / missing structs.

- [ ] **Step 3: Implement rest helper in `ExportCombined.cpp`**

Implement base transform as described (mirror `CSkelMeshInstance::SetMesh`/`ComputeMeshSpaceCoords`), including root conjugation and `OutCoords` sizing. Implement attachment resolution and offset matrix composition:
- identity CCoords helper; rotation matrices from Euler angles in CCoords basis form: Rz(angle) axis0 `(cos,sin,0)`, axis1 `(-sin,cos,0)`, axis2 `(0,0,1)`; Rx(angle): axis0 `(1,0,0)`, axis1 `(0,cos,sin)`, axis2 `(0,-sin,cos)`; Ry(angle): axis0 `(cos,0,-sin)`, axis1 `(0,1,0)`, axis2 `(sin,0,cos)` (OpenGL glRotatef conventions). T translation coords origin=OffsetPos, identity axis. Combine in order via `dst = current.UnTransformCoords(next, dst)` starting from socket/bone coords: socket * Rz * Rx * Ry * T.
- Identity check compare origin length and axis differences <= `1e-5f`.
- Resolve socket by `SocketIndex` if valid else by name match in `ParentMesh.Sockets`; find bone by name in `RefSkeleton` (case-insensitive). Direct `BoneIndex` if valid; else fallback name match in skeleton. Return unresolved on missing/invalid.
- For inactive attachments return resolved identity and ignore offsets even if nonzero.

- [ ] **Step 4: Run tests and verify pass**

Build tests/run; expected all pass, `0 failure(s)`.

- [ ] **Step 5: Commit**

```bash
git add Exporters/ExportCombined.h Exporters/ExportCombined.cpp Tests/CombinedExportTests.cpp
git commit -m "Add rest-pose attachment transform helper for combined export"
```

---

### Task 5: Viewer scene collection, menu/MCP integration, docs and verification

**Files:**
- Create: `Viewers/CombinedSceneExport.h`
- Create: `Viewers/CombinedSceneExport.cpp`
- Modify: `UI/UIMenuBar.cpp` (`ExportViewedModel` and `ExportViewedModelAuto`)
- Modify: `Tools/UModelMcp/README.md` (viewer export note)

**Interfaces:**
- Consumes: `BuildCombinedSkeletalMesh`, `BuildCombinedStaticMesh`, `ComputeRestAttachment`, `FCombinedScenePart`, `FCombinedAttachment`, `GExportLods`; viewer state `GApplication.Viewer`, `CSkelMeshViewer::TaggedMeshes`, `CMeshViewer::TaggedStaticMeshes`, `FRelevantModelDetector::GetAttachment`, `CUmodelApp::GetSkelMeshFromObject`/`GetStatMeshFromObject`.
- Produces in `Viewers/CombinedSceneExport.h` (guarded `#if RENDERING`):
```cpp
struct FCombinedExportScene
{
    enum EKind { NONE, SKELETAL, STATIC };
    EKind Kind;
    CSkeletalMesh* SkelMesh;
    CStaticMesh* StatMesh;
    int PartCount;
    FString Error;
    FCombinedExportScene();
    ~FCombinedExportScene(); // deletes SkelMesh/StatMesh
    FCombinedExportScene(const FCombinedExportScene&) = delete;
    FCombinedExportScene& operator=(const FCombinedExportScene&) = delete;
};
bool BuildCombinedExportScene(CObjectViewer* Viewer, bool bExportLods, FCombinedExportScene& Out);
```
- Return contract: `true` when appended models exist and the combined mesh was built (`Out.Kind != NONE`, `Out.PartCount > 0`); `false` with empty `Out.Error` when there are no appended models or the viewer is not a mesh viewer; `false` with non-empty `Out.Error` when building failed. On false, `Out` has no allocated meshes.

- [ ] **Step 1: Implement `Viewers/CombinedSceneExport.cpp`**

- Resolve base: `CObjectViewer* viewer -> UObject* Obj`; `CUmodelApp::GetSkelMeshFromObject(Obj)` / `GetStatMeshFromObject(Obj)`. If neither, return false/empty Error.
- Collect extras in order: `CSkelMeshViewer::TaggedMeshes` (skip if `inst->pMesh == baseSkel` or `inst->pMesh->OriginalMesh == obj` or already-seen `CSkeletalMesh*`), then `CMeshViewer::TaggedStaticMeshes` (skip if `inst->GetMesh() == baseStat` or `OriginalMesh == obj` or already seen). If none -> return false/empty Error.
- Base skeletal:
  - Construct `Out.SkelMesh = new CSkeletalMesh(BaseSkel->OriginalMesh)`; `Out.Kind = SKELETAL`.
  - For each extra: build `FCombinedAttachment` from `FRelevantModelDetector::GetAttachment(inst)` (inactive fields if null; copy SocketOrBoneName, SocketIndex, BoneIndex, OffsetPos, OffsetRot; if `!att->bAttached` set `FCombinedAttachment.bAttached=false`). Call `ComputeRestAttachment(*BaseSkel, CA)`.
  - If extra is static: descriptor `Skel=NULL, Stat=inst->GetMesh(), bRigidBind=true, RigidBoneIndex = R.bResolved ? R.TargetBone : 0, Transform = R.bResolved ? R.Transform : identCoords`. (If unresolved, `appPrintf("WARNING: combined export: unresolved attachment '%s'; placing at origin\n", ...)`.)
  - If extra is skeletal: if `R.bResolved && R.bIdentity` -> `bRigidBind=false, Skel=inst->pMesh, Transform=identCoords`; else -> `bRigidBind=true, RigidBoneIndex = R.bResolved ? R.TargetBone : 0, Transform = R.bResolved ? R.Transform : identCoords, Skel=inst->pMesh`. If unresolved log warning.
  - Call `BuildCombinedSkeletalMesh(*BaseSkel, Parts, bExportLods, *Out.SkelMesh, &Out.Error)`; on failure reset/delete and return false. On success `Out.PartCount = Parts.Num()`; return true.
- Base static:
  - `Out.StatMesh = new CStaticMesh(BaseStat->OriginalMesh); Out.Kind = STATIC`; for extras create descriptors with both sources and `bRigidBind=false, Transform=identCoords`; call `BuildCombinedStaticMesh(*BaseStat, Parts, bExportLods, *Out.StatMesh, &Out.Error)`; same ownership/return contract.
- Note: `BaseSkel->OriginalMesh` may be null in tests, but in app base is loaded UObject; use `BaseStat->OriginalMesh` for static.

- [ ] **Step 2: Integrate into `UI/UIMenuBar.cpp`**

Add helper in `UIMenuBar.cpp`:
```cpp
enum ECombinedExportResult { CER_None, CER_Ok, CER_Error };
static ECombinedExportResult TryExportCombinedModel(CObjectViewer* viewer, EViewedExportFormat Format, FString& errorOut);
```
- For `Format != VEF_PSK && Format != VEF_UEMODEL` return `CER_None`.
- `FCombinedExportScene scene; if (!BuildCombinedExportScene(viewer, GExportLods, scene)) { if (!scene.Error.IsEmpty()) { errorOut = scene.Error; return CER_Error; } return CER_None; }`.
- `TRY { BeginExport(); if (scene.Kind == SKELETAL) { if (Format == VEF_PSK) ExportPsk(scene.SkelMesh); else ExportSkeletalMeshUEModel(scene.SkelMesh); } else { if (Format == VEF_PSK) ExportStaticMesh(scene.StatMesh); else ExportStaticMeshUEModel(scene.StatMesh); } EndExport(true); } CATCH { EndExport(false); GError.Reset(); errorOut = "Model export failed; see the log"; return CER_Error; }`. Return `CER_Ok` (scene destructor deletes temporary mesh after export).
- In `ExportViewedModel`: after base mesh validation (and MD5 check), call `TryExportCombinedModel(viewer, Format, Err)`; if `CER_Ok` push success toast (`UITheme::PushToastFormatted(UITheme::TOAST_SUCCESS, 3.5f, "Exported %s (combined %d models)", Obj->Name, ...)` or existing message) and return; if `CER_Error` push error toast with `*Err` and return; if `CER_None` fall through to existing switch unchanged. Note: ensure no `BeginExport` has been called before combined check.
- In `ExportViewedModelAuto`: after format parsing/MD5 check and after setting `GSettings.Export` outDir/format (keep existing side effects), call `TryExportCombinedModel(viewer, Fmt, Err)`; if `CER_Ok` push success toast and return true; if `CER_Error` set `errorOut = *Err` and return false; if `CER_None` fall through to existing export switch. Important: combined mesh is built after `GSettings.Export.Apply()` because the existing writers read global settings.
- Leave `CMeshViewer::Export()`/`CSkelMeshViewer::Export()` and MD5/glTF paths untouched.
- Update `Tools/UModelMcp/README.md` viewer Export section: mention PSK/UEMODEL exported via menu/MCP include all appended scene models in one combined file (base name; shared skeleton kept, attached props rigid; materials/textures sidecar; no appended = unchanged).

- [ ] **Step 3: Build and verify**

Run:
```powershell
$env:PATH='C:\BuildTools\bin;'+$env:PATH
& 'C:\BuildTools\bin\bash.exe' build.sh --64
if ($LASTEXITCODE -ne 0) { exit 1 }
& 'C:\BuildTools\bin\bash.exe' build.sh --tests --64
if ($LASTEXITCODE -ne 0) { exit 1 }
.\Tests\tests.exe
if ($LASTEXITCODE -ne 0) { exit 1 }
node --test Tools/UModelMcp/test
if ($LASTEXITCODE -ne 0) { exit 1 }
foreach ($s in 'live-state','live-input','live-screenshot','live-browser','live-viewer','live-settings') {
  node "Tools/UModelMcp/test/$s.mjs"
  if ($LASTEXITCODE -ne 0) { exit 1 }
}
```
Expected: `Distribution ready`, `0 failure(s)` in `Tests/tests.exe` (with combined checks added), Node tests all pass, all six live smokes pass (`live-viewer` optional Silver section skipped unless env set). Verify cleanup:
```powershell
Start-Sleep -Milliseconds 500
@(Get-Process umodel_64 -ErrorAction SilentlyContinue).Count
Test-Path umodel-automation.json
Test-Path imgui.ini
```
Expected `0`, `False`, `False`. Run live scripts sequentially, not concurrently (single automation instance per exe dir). Check `git status --short` shows only intended tracked files (docs/config untouched).

- [ ] **Step 4: Commit**

```bash
git add Viewers/CombinedSceneExport.h Viewers/CombinedSceneExport.cpp UI/UIMenuBar.cpp Tools/UModelMcp/README.md
git commit -m "Export combined viewer scene models via PSK and UEMODEL"
```

- [ ] **Step 5: Optional local Silver Palace verification (if packages load)**

If the local Silver Palace install can be opened in the app, use MCP to launch with `-game=sp -aes=keys.json`, append hair/face companions, configure export path to a temp directory, export `psk` and `uemodel` via `viewer export`; confirm exactly one base-named model file is written containing >1 model's vertices/materials and referenced material/texture files are produced; delete temp output afterward and confirm cleanup. If the install cannot load packages, report this optional check as skipped (do not block the task).

---

## Self-review notes

- Spec coverage: all approved design sections map to tasks (skeletal merge Task 1, rigid/incompatible/LOD/index Task 2, static Task 3, attachment math Task 4, scene collection/menu/MCP/docs Task 5). Morphs are UEMODEL-only; PSK keeps existing no-morph behavior.
- Tests do not require a real game install; the pure builder and rest helper run in `Tests/tests.exe`. Rendering/UI integration is verified by app build + existing live smoke scripts; optional Silver Palace check is explicitly optional.
- No build outputs/game files/keys/screenshots are committed.
