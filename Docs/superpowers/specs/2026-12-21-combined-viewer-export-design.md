# Combined viewer scene export design

Date: 2026-12-21
Status: Approved
Repo: `C:\Users\Kem\Documents\Coding\UEViewer` (branch `feature/combined-viewer-export` from `master`)

## Intent and why

In the ImGui viewer the user can append additional models to the initially viewed
model (for example Silver Palace character parts: body + hair + face, with
companions/socket attachments). Today `File > Export Viewed Model` and the MCP
`viewer export` action export only the base model; the appended models are not
included there (the older `Ctrl+X` / `Viewer->Export()` route writes them as
separate files).

The user wants to export everything currently combined in the viewer as **one
usable model**: a single ActorX `.psk`/`.pskx` or UEFormat `.uemodel` file named
after the base model, containing all scene geometry, material slots, skeleton /
weights, morphs, sockets and data, with all referenced materials and textures
exported alongside it. The combined result must behave like a normal single
model in ActorX/UEFormat importers (Blender, Unreal, FModel).

## Goals

- When appended models are present, export the base model plus all appended
  skeletal and static models from the viewer as one combined mesh.
- Keep full rig data for parts sharing the base skeleton: bones matched by name,
  skin weights remapped, UV sets, vertex colors, morph targets, sockets.
  Morph targets are written to UEMODEL (the only one of these two formats that
  carries them); the existing ActorX PSK writer does not write morphs and keeps
  omitting them.
- Include static or differently-rigged parts in the same file. Attached parts
  are rigid geometry bound to their target socket/bone; un-attached static parts
  are merged at the origin/root.
- Preserve all model materials and textures: every material slot from every
  included part is exported through the existing material/texture exporters.
- Reuse the existing PSK and UEMODEL writers unchanged so output stays
  format-compatible.
- Cover both the viewer menu (`Export Viewed Model`) and MCP
  `viewer export` (`ExportViewedModelAuto`).
- Keep behavior byte-for-byte/unchanged when there are no appended models.

## Non-goals / anti-goals

- Do not extend PSK or UEMODEL with a new multi-mesh format; standard importers
  would not read it.
- Do not embed textures inside PSK/UEMODEL. Those formats store material
  names/paths; textures and `.mat` definitions remain sibling files written by
  the existing exporters. "One export file" means one mesh file plus its
  existing texture/material sidecar output.
- Do not bake the current animation frame or a posed mesh. Exports use bind/rest
  pose like the existing exporters.
- Do not apply the viewer's Side-by-Side preview spacing or camera/lighting
  state; combine in normal model/Multipart coordinates.
- Do not combine MD5 or glTF exports (they keep existing behavior).
- Do not change the legacy `Ctrl+X` / Export Options `Viewer->Export()` route
  (still exports base and appended objects individually).
- Do not modify the Rust GPUI frontend, native file picker dialogs, or the
  automation server architecture beyond the existing MCP export call path.

## Constraints

- Target is the classic C++/SDL2/OpenGL/ImGui `umodel_64.exe` built by
  `build.sh --64`.
- Pure merge logic must live in a non-rendering translation unit so the minimal
  `Tests/tests.exe` project can link and unit-test it: put it in new
  `Exporters/ExportCombined.h/.cpp` and add `ExportCombined.cpp` to
  `Tests/tests.project`. The main `umodel.project` already globs
  `Exporters/*.cpp`.
- Scene/viewer collection needs rendering-only types (`CObjectViewer`,
  `CSkelMeshViewer::TaggedMeshes`, `CMeshViewer::TaggedStaticMeshes`,
  `FRelevantModelDetector`, `FMeshAttachment`), so keep it in a rendering
  helper (for example `Viewers/CombinedSceneExport.h/.cpp` or in
  `UIMenuBar.cpp` plus reusable viewer helper) and pass plain part descriptors
  to the pure builder.
- Existing writers remain the only place that knows binary formats:
  `ExportPsk` / `ExportStaticMesh` (`Exporters/ExportPsk.cpp`) and
  `ExportSkeletalMeshUEModel` / `ExportStaticMeshUEModel`
  (`Exporters/ExportUEModel.cpp`). `BuildSkeletalMeshUEModelData` and
  `BuildStaticMeshUEModelData` are also unit-testable.
- Output object identity is the base object's `OriginalMesh`: existing
  `CreateExportArchive` naming, package path, `.props.txt`, `.uc`, and export
  dedup follow from that pointer.
- New C++ code must compile without `RENDERING` for the test target and with
  `RENDERING` for the app; use existing TArray/appMalloc conventions.
- Do not add dependencies, game files, keys, generated exports, or screenshots
  to the repo.

## Approaches considered

1. **Export-time virtual merge (chosen).** Collect the current viewer scene,
   build a temporary combined `CSkeletalMesh` or `CStaticMesh` with the same
   canonical structures as any single asset, then call the existing PSK/UEMODEL
   exporters on it. Pros: format compatibility and material/texture export for
   free; scene and original assets are untouched; pure builder is unit-testable.
   Cons: must correctly merge bone indices/weights, sections/materials, morphs,
   LODs and rigid attachment transforms.
2. **Extend PSK/UEMODEL to store multiple independent meshes/skeletons.** Pros:
   preserves separate armatures and independent animations. Cons: breaks
   standard importer compatibility and changes working format writers; rejected
   for this task.
3. **Bake the whole scene to a single static mesh.** Pros: simple, handles every
   mix of parts and transforms. Cons: loses the character skeleton, skin
   weights, morphs and animation compatibility; only acceptable for purely
   static scenes or for rigidly attaching a prop inside a skinned scene, not as
   the general solution.

## Design

### Part descriptor and merge builder (`Exporters/ExportCombined.h/.cpp`)

Define a rendering-independent descriptor for a part to add:

```cpp
struct FCombinedScenePart
{
    const CSkeletalMesh* Skel; // non-null for skeletal source
    const CStaticMesh*   Stat; // non-null for static source
    bool                 bRigidBind;      // bound to one bone, ignore source skeleton/weights
    int                  RigidBoneIndex;  // index in output skeleton (base skeleton indexes)
    CCoords              Transform;       // vertex-space transform (identity for shared parts)
};
```

The base mesh is passed separately and is always the first part. Public pure
functions build into caller-owned output objects (or allocate and return an
owned result) and return false with a readable error on invalid input:

- `BuildCombinedSkeletalMesh(const CSkeletalMesh& Base, const TArray<FCombinedScenePart>& Extras, bool bExportLods, CSkeletalMesh& Out, FString* OutError)`
- `BuildCombinedStaticMesh(const CStaticMesh& Base, const TArray<FCombinedScenePart>& Extras, bool bExportLods, CStaticMesh& Out, FString* OutError)`

The output `OriginalMesh` is always the base mesh's `OriginalMesh`.

#### Skeletal merge algorithm

- **Material slots:** scan every selected LOD of all non-empty parts and assign
  a global slot per distinct `UUnrealMaterial*` pointer (null material gets one
  shared slot). Output sections are rebuilt per LOD, one contiguous section per
  material slot that has faces in that LOD (faces grouped by that slot so
  `FirstIndex`/`NumFaces` remain contiguous as PSK assumes).
- **Skeleton:**
  - Copy base `RefSkeleton` in order; map bone names case-insensitively to
    output indices (base indices stay unchanged).
  - A skeletal part is **skeleton-compatible** with the output only when every
    source bone name exists in the output skeleton with the same parent bone
    (by name, or both roots) and the same rest position/orientation (within a
    small float epsilon). This preserves the base bind pose; a name match alone
    is not enough.
  - For each compatible non-rigid skeletal part, map its bones by name to the
    existing output bones (no new bones).
  - For each non-rigid skeletal part that is **not** compatible (for example an
    un-attached prop with its own skeleton, or a part whose matching bone names
    have a different rest pose), append all of its bones with deterministic
    unique names (e.g. `Part1_<BoneName>` using the extra's 1-based index) and
    remapped parent indices; roots of such an
    added skeleton attach under output root 0, base root remains root. Build
    per-part bone maps for both cases.
  - Copy base sockets; append sockets from merged (non-rigid) parts whose names
    are not already present.
- **Per selected LOD:**
  - Output `NumVerts` is the sum of all part LOD vertex counts (skip empty
    parts; error/skip if invalid). Set `NumTexCoords = max(1, max part
    NumTexCoords)` and allocate vertices/ExtraUV via the normal mesh
    allocator. Source UV sets beyond a part's count are zero-filled.
  - Allocate `VertexColors` only if any part has vertex colors; missing parts
    get opaque white `FColor(255,255,255,255)`.
  - Copy each vertex's position/normal/tangent/UVs. For shared-skeleton parts
    copy packed normals/tangents unchanged; for rigid parts transform
    positions/normals/tangents by `Transform` (normalize direction, preserve
    binormal sign, encode packed normals in the target engine's convention,
    matching `ExportUEModel.cpp`'s UE4/FModel vs canonical decode).
  - Remap canonical `Bone[]` indices through the part bone map and preserve
    `PackedWeights`. For rigid parts write `PackedWeights = 255`,
    `Bone[0] = RigidBoneIndex`, rest `-1`.
  - Always allocate `RawInfluences` for the combined LOD: copy/remap original
    8-slot raw influences when present, otherwise derive up to 4 raw slots from
    canonical weights; rigid parts get one slot `(RigidBoneIndex, 255)`. This
    preserves UE4 up to 8 influences for UEMODEL.
  - Build output `CIndexBuffer`: remap triangles by each part's vertex offset
    and group by material slot. Use 32-bit indices when total output vertices
    exceed 65535, otherwise 16-bit.
- **Morph targets:** copy each part's morph targets into output `Morphs`
  (owner is output mesh), adding that part's per-LOD vertex offset to
  `CMorphVertex::VertexIndex`. Keep LOD alignment; collision-free naming
  (prefix/suffix duplicate morph names with source part identity).
- **Metadata:** copy base `Anim`, `MeshOrigin`, `MeshScale`, `RotOrigin`;
  compute sensible bounds from combined LOD0 vertices. Anything not needed by
  exporters (viewer-only state) is not built.

#### Static merge algorithm

- Start from base `CStaticMesh`; for every extra part copy LOD vertices
  (skeletal extras are converted at rest by copying the common
  `CMeshVertex` fields) with the same UV/color fill rules. Shared static
  `ExtraUV` zero-fill; no transform unless a rigid binding is supplied
  (static base scenes have no parent skeleton, so parts are at origin).
- Deduplicate materials by pointer and rebuild grouped sections/indices per
  selected LOD using the same index remapping and material-slot logic.
- Output `CStaticMesh` contains only `Lods` and `OriginalMesh`.

#### LOD selection

If `bExportLods` is false build only LOD0; otherwise build up to the maximum
LOD count among parts, omitting a part from a higher LOD when that part has no
such LOD. This matches existing `GExportLods` behavior and keeps morph LOD
indexing aligned.

### Scene collection and attachment handling

Add a rendering-side helper used by the export functions to collect:

- Base mesh from `viewer->Object` via `CUmodelApp::GetSkelMeshFromObject` /
  `GetStatMeshFromObject`.
- `CSkelMeshViewer::TaggedMeshes` and `CMeshViewer::TaggedStaticMeshes`,
  skipping entries whose mesh pointer or `OriginalMesh` equals the base (and
  duplicate mesh pointers), preserving viewer order.
- If there are no appended parts, return "not combined" and let the caller use
  the existing single-model export path.

Scene type rule: if the base is skeletal, build a combined skeletal mesh (all
parts included; static/differently-rigged attached parts become rigid skinned
parts). If the base is static, build a combined static mesh (appended skeletal
parts are baked at rest as static geometry). The viewer has no skinned parent
for a static base, so only origin positions are meaningful.

For a skeletal base, inspect each part's `FMeshAttachment*` from
`FRelevantModelDetector::GetAttachment(inst)`. Inactive attachments ignore
`OffsetPos`/`OffsetRot` (matching the viewer, which only applies offsets while
`bAttached` is true).

- **Shared/identity placement:** attachment inactive, or active socket/bone name
  `"(Skeleton)"` with zero offsets. Skeletal parts are merged with their own
  skeleton/weights (compatible bones by name; otherwise unique prefixed bones);
  static parts are rigid-bound to root bone 0 with identity transform.
- **Socket/bone attached** (active name other than `"(Skeleton)"`, or any
  active attachment with non-zero offsets): resolve the parent target
  bone/socket against the base `CSkeletalMesh` and compute the rest/bind-pose
  attachment transform from the parent skeleton rest coordinates (same
  hierarchy math as `CSkelMeshInstance::SetMesh`/`ComputeMeshSpaceCoords` and
  `FRelevantModelDetector::ComputeAttachmentCoords`, but using rest coords
  instead of the currently animated instance). Apply the renderer's offset
  rotation/translation order for `OffsetRot`/`OffsetPos`. Pass the part as
  `bRigidBind = true`, `RigidBoneIndex = target parent bone`, `Transform =
  attachment rest matrix`. A skeletal or static part in this mode loses its own
  skeleton/weights/morphs and follows the target bone. An active socket/bone
  attachment whose resolved rest transform is identity can still use the shared
  rig path above. For a static part active-attached to `"(Skeleton)"`, its
  `OffsetPos`/`OffsetRot` form the rigid transform and it binds to root bone 0.
  - If the socket/bone cannot be resolved, match the viewer fallback: place at
    origin bound to root bone 0, log/emit a warning, rather than dropping it.
- **Shared-skeleton part with non-zero attachment offsets:** non-zero offsets
  are handled through the rigid path above (so the part follows its target bone
  rather than keeping its own weights); if the user wants to keep its rig,
  reset the offset and attach to `(Skeleton)`.
- Side-by-Side layout is ignored; no spacing offsets are applied.

### Export integration

- `UI/UIMenuBar.cpp`:
  - `ExportViewedModel(viewer, VEF_PSK | VEF_UEMODEL)`: when the scene helper
    reports appended parts, build the combined mesh once and call the matching
    existing exporter on it (`ExportPsk` / `ExportStaticMesh` or
    `ExportSkeletalMeshUEModel` / `ExportStaticMeshUEModel`), then delete the
    temporary mesh after export. If there are no appended parts, keep existing
    code path. Combined build errors push an error toast with the message and
    do not write a partial file.
  - `ExportViewedModelAuto(viewer, format, outDir, errorOut)`: same combined path
    for `psk` and `uemodel`, so MCP `viewer export` automatically exports the
    combined scene. Keep setting `GSettings.Export` format/outDir behavior as
    today. Errors go to `errorOut`. MD5/glTF remain existing base-only paths.
  - Toast can report combined part count but keep existing "Exported <name>"
    semantics.
- `CMeshViewer::Export()` / `CSkelMeshViewer::Export()` and `UmodelApp` Ctrl+X
  path stay unchanged.
- Existing exporters already export referenced materials/textures:
  `ExportPsk` calls `ExportObject` for each section material;
  `ExportUEModel` calls `ExportMeshMaterials` for each LOD section material,
  which recursively writes `.mat`, `.props.txt` and textures through
  `ExportMaterial`. Because the combined mesh's sections reference the original
  material pointers, all appended models' materials/textures are included. By
  default (`FlatExport` enabled) viewer exports create a folder named after the
  viewed model inside the selected export folder and write the model, materials,
  metadata and textures directly into it so the Blender addon can discover them
  immediately; disabling `FlatExport` restores the legacy package-relative
  directory tree. Duplicate flat file names keep the first
  exported object deterministically. `GExportMeshOnly` continues to
  suppress material/texture files. `GCompressUEModel` / `GExportLods` keep their
  current meaning.
- Update `Tools/UModelMcp/README.md` viewer export note to say PSK/UEMODEL
  exports combine appended scene models when present (one machine file plus
  material/texture sidecars).

### Edge cases and errors

- No appended parts: exact existing behavior, no combined builder call.
- Empty/invalid part LOD: skip with a log warning; base invalid means existing
  error/toast.
- Material slot identity uses pointer equality; shared material pointer merges
  into one slot, distinct objects with same name stay separate.
- Vertex count above 65,535 uses 32-bit indices and the existing `ExportPsk`
  automatically writes `.pskx` instead of `.psk`.
- LOD mismatch: part missing a higher LOD is omitted from that output LOD.
- Morph name collisions are renamed deterministically with source/part suffix;
  sockets with duplicate names keep the first.
- Attached part with unresolved socket/bone falls back to origin/root with a log
  warning. Active attachments with non-zero offsets are rigid-bound through the
  rigid path (shared rig is kept only for identity placement).
- Static base + skeletal appended: converted at rest, no rig preserved (matches
  the static viewer/export path).

## What is left to the builder

- Exact helper/function names and whether the scene collection helper lives in
  `Viewers/CombinedSceneExport.*` or is split into `RelevantModelFinder` plus
  `UIMenuBar`; keep the pure builder free of rendering headers.
- Internal data structures for material-slot mapping, per-part vertex offsets,
  and the packed-normal transform helpers (reuse/duplicate the existing
  `ExportUEModel.cpp` UE4/FModel decode semantics; test both branches).
- Exact rest-pose attachment-coordinate helper implementation (may add a
  `ComputeAttachmentRestCoords` sibling to
  `FRelevantModelDetector::ComputeAttachmentCoords`).
- Test decomposition and exact synthetic fixture construction in
  `Tests/CombinedExportTests.cpp` / `Tests/tests.project`.

## Verification plan

- Build app: `$env:PATH='C:\BuildTools\bin;'+$env:PATH; & 'C:\BuildTools\bin\bash.exe' build.sh --64`.
- C++ unit tests: add combined builder tests to `Tests/tests.project` and run
  `Tests/tests.exe`; cover skeletal shared-skeleton merge (bones, weights,
  raw influences, materials/sections, UV/colors, morphs/sockets, multi-LOD),
  rigid attached static part transform/weights, static-only combine, material
  dedupe, >65k index mode if practical, and UEMODEL byte parsing via existing
  UEModel tests helpers. Keep existing 821 checks passing.
- Node tests: `node --test Tools/UModelMcp/test`.
- Live smokes: `live-viewer.mjs` (fixture viewer) and if possible a combined
  scene live export check/menu path; no leftover processes/config/discovery
  files. Verify `viewer export` MCP still sets format/outDir.
- Manual/live optional check on the local Silver Palace install if packages can
  be loaded: body + hair + face appended -> export PSK/UEMODEL -> one model file
  with all parts/materials/textures.
- Cleanup: no leftover `umodel_64` processes, discovery files, generated
  exports or temp directories in the repo.

## Approved decisions from conversation

- Export-time merge into one synthetic mesh reusing existing PSK/UEMODEL
  writers (not a multi-mesh format extension, not a static-only bake).
- Existing menu `Export Viewed Model` and MCP `viewer export` PSK/UEMODEL
  paths combine appended scene models when present; no separate combined-menu
  entries.
- Shared-skeleton parts keep full rig; static/differently-rigged attached parts
  are rigid-bound to their socket/bone; un-attached static parts merge at
  root/origin.
- One model file named after base model, plus existing material/texture
  sidecars (no embedded textures).
- Bind/rest pose, Multipart/origin coordinates; Side-by-Side spacing ignored.
