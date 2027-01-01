# UEFormat (.uemodel) Export

UEViewer can export static and skeletal meshes to the UEFormat .uemodel format used by FModel and the official UEFormat Blender importer.

## Enabling

In the ImGui settings, select **UEFormat (uemodel)** for either **Skeletal Mesh** or **Static Mesh**. The selection is stored in the existing mesh-format setting.

To export the model currently shown in the viewer, use **File -> Export Viewed Model** and choose:

- ActorX (psk / pskx)
- MD5 Mesh
- glTF 2.0
- UEFormat (.uemodel)

This works independently of the selected default mesh format.

By default the export also writes the mesh's material definitions (.mat/.props.txt) and texture images (PNG by default) next to the .uemodel file. Enable **Mesh only (skip materials and textures)** in the export settings to suppress them. The package-export **Export** button follows the same setting.

Batch export and the viewer use the same setting.

## File contents

One .uemodel file is written per mesh object. The file contains:

- all selected LODs (LOD0 only unless "Export all available mesh LOD levels" is enabled)
- vertices, normals, tangents and UV sets
- indices and material sections
- vertex colors when present
- skin weights for skeletal meshes
- morph targets when present
- skeleton bones and sockets for skeletal meshes

Materials are written as a best-effort name and package path. The Blender importer creates material slots from those entries; it does not embed material graphs. Paths use the standard `/Game/...` Unreal package root so they resolve against UEViewer's export tree; FModel may show a different game mount root (for example `Client/Content/...`), which is mount configuration rather than mesh data.

## Format details

- Target UEFormat version: 10
- Magic: UEFORMAT
- Identifier: UEMODEL
- Strings: UTF-8 with an int32 byte length and no terminator
- Integers and floats: little-endian
- Body: one FDataAttributeSet
- Compression: uncompressed by default (same as FModel); optional GZIP

Uncompressed output is the default so files are byte-for-byte compatible with FModel's default UEFormat export. Enable **Compress UEFormat (.uemodel) with GZIP** in the export settings, or pass `-uemodelgzip` on the command line, to store the body as GZIP. ZSTD is supported by the UEFormat reader but is not written by this implementation; the header declares the compression method, so the format remains compatible.

## FModel compatibility

The skeletal export is built to match FModel/CUE4Parse output:

- Original UE4 reference-skeleton order and transforms are written, including non-unit bone scales. UEViewer's internal conjugated bone rotations are converted back to the original UE transforms.
- Each bone's translation is multiplied by the componentwise product of all ancestor `Scale3D` values (excluding the bone's own scale), matching FModel/CUE4Parse `BoneScaleExtensions.GetParentScales` because the UEFormat Blender importer has no rest scale. Rotations and each bone's own scale stay raw.
- The root bone has parent index -1.
- All original bone influences are preserved (up to 8 per vertex). UEViewer's canonical 4-influence data is renormalized, so the exporter keeps the unmodified influence buffer separately.
- Packed normals and tangents are unpacked with the same `/127.5 - 1` formula and the same tangent fast-inverse-square-root normalization used by CUE4Parse.
- Vertex colors are written as R,G,B,A with the `COL0` channel name.

## Coordinate system

UEViewer writes Unreal-space coordinates. The UEFormat Blender importer applies the version-10 mirror transformation internally. Do not apply the glTF axis swap or the 0.01 scale used by the glTF exporter.

## Blender import

The add-on's native `.uemodel` importer builds armatures with the same rest-bone layout as the official UEFormat importer, in UEFormat's `(x, -y, z)` Blender space. The mesh, morph targets, normals, sockets, and Rigify workflow all use that same space (`+X` character left, `-Y` forward, `+Z` up), matching the io_scene_ueformat / WuWa importer. It preserves reference-skeleton bone order and parenting, applies `reorient_bones=True` by default (bone length `4.0 * scale`), imports sockets into a case-insensitive-parent `Sockets` collection, stores UEFormat's `orig_loc`/`orig_quat`/`post_quat`/`reorient_direction`/`is_socket` bone properties, and colors pose bones by weighting/leaf/socket state. `import_uemodel_file(..., reorient_bones=False, bone_length=..., import_sockets=False)` exposes the corresponding UEFormat options.

## Current limitations

- No convex collision export (COLLISION). UEViewer's canonical mesh data does not retain BodySetup convex geometry.
- Virtual bones are exported for UE4 skeletal meshes when the linked USkeleton is available. Other engine versions may omit them.
- No .ueanim or .uepose export.
- Socket scale is derived from the socket transform axis lengths; orthonormal sockets write 1,1,1.
- ZSTD compression is not implemented; files are uncompressed by default or use GZIP, both of which the official UEFormat importer supports.

## Verification

Tests/tests.exe contains writer, GZIP, static-mesh and skeletal-mesh builder checks:

- Tests/UEFormatWriterTests.cpp
- Tests/UEModelTests.cpp

The builder tests parse the generated file back into header, attribute sets, LOD attributes, skeleton attributes and raw 8-slot influences. The raw bone writer test covers parent-scale translation baking, ancestor accumulation, and invalid parent indices. Current suite: 1552 checks, 0 failures (also under MSVC AddressSanitizer).

The Wuthering Waves `R2T1LiliMd10011` asset was verified against an FModel export of the same mesh: vertices, indices, weights, vertex colors and morph targets are byte-identical, and the skeleton bone order/transforms/scales match exactly. Blender imports both files with the same mesh, armature, 374 bones, 335 vertex groups and no invalid vertices.
