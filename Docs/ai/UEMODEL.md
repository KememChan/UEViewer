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

Materials are written as a best-effort name and package path. The Blender importer creates material slots from those entries; it does not embed material graphs.

## Format details

- Target UEFormat version: 10
- Magic: UEFORMAT
- Identifier: UEMODEL
- Strings: UTF-8 with an int32 byte length and no terminator
- Integers and floats: little-endian
- Body: one FDataAttributeSet
- Compression: GZIP by default

GZIP is used because zlib is already part of the build. ZSTD is supported by the UEFormat reader but is not written by this implementation yet; the file format itself is compatible because the header declares the compression method.

## Coordinate system

UEViewer writes Unreal-space coordinates. The UEFormat Blender importer applies the version-10 mirror transformation internally. Do not apply the glTF axis swap or the 0.01 scale used by the glTF exporter.

## Current limitations

- No convex collision export (COLLISION). UEViewer's canonical mesh data does not retain BodySetup convex geometry.
- Virtual bones are exported for UE4 skeletal meshes when the linked USkeleton is available. Other engine versions may omit them.
- No .ueanim or .uepose export.
- Socket scale is derived from the socket transform axis lengths; orthonormal sockets write 1,1,1.
- ZSTD compression is not implemented; files use GZIP, which the official UEFormat importer supports.

## Verification

Tests/tests.exe contains writer, GZIP, static-mesh and skeletal-mesh builder checks:

- Tests/UEFormatWriterTests.cpp
- Tests/UEModelTests.cpp

The builder tests parse the generated file back into header, attribute sets, LOD attributes and skeleton attributes.
