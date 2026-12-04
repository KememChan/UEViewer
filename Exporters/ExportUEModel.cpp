#include "Core.h"
#include "UnCore.h"

#include "UnObject.h"
#include "UnrealMaterial/UnMaterial.h"
#include "UnrealPackage/UnPackage.h"

#include "Mesh/SkeletalMesh.h"
#include "Mesh/StaticMesh.h"
#include "UnrealMesh/UnMesh4.h"

#include "UEFormatWriter.h"
#include "Exporters.h"

using namespace UEFormat;

//-----------------------------------------------------------------------------
// Helpers
//-----------------------------------------------------------------------------

static void WriteVector(FWriter& Ar, const CVec3& V)
{
	Ar.WriteVector(V);
}

static void WriteQuat(FWriter& Ar, const CQuat& Q)
{
	Ar.WriteQuat(Q);
}

static void MakeObjectPath(const UObject* Obj, FString& Path)
{
	Path.Empty();
	if (!Obj) return;
	if (Obj->Package)
	{
		// Prefer the package path (e.g. /Game/.../Asset.uasset) over the short
		// package name so the UEFormat ObjectPath is useful to importers.
		char Buffer[MAX_PACKAGE_PATH];
		appStrncpyz(Buffer, *Obj->Package->GetFilename(), ARRAY_COUNT(Buffer));
		char* Dot = strrchr(Buffer, '.');
		if (Dot) *Dot = 0;
		Path = Buffer;
	}
	else
	{
		Path = Obj->GetPackageName();
	}
	if (!Path.IsEmpty()) Path += ".";
	Path += Obj->Name;
}

static void MakeMaterialName(const UUnrealMaterial* Mat, int Index, FString& Name, FString& Path)
{
	if (Mat)
	{
		Name = Mat->Name;
		MakeObjectPath(Mat, Path);
	}
	else
	{
		char buf[64];
		appSprintf(ARRAY_ARG(buf), "MaterialSlot_%d", Index);
		Name = buf;
		Path.Empty();
	}
}

//-----------------------------------------------------------------------------
// Common LOD data
//-----------------------------------------------------------------------------

static void WriteCommonLod(FAttributeSet& Attrs, const CBaseMeshLod& Lod, const CMeshVertex* Verts)
{
	if (Lod.NumVerts < 0 || (Lod.NumVerts > 0 && !Verts))
		appError("UEModel: invalid vertex data (count=%d)", Lod.NumVerts);

	// VERTICES
	{
		FWriter Ar;
		Ar.WriteI32(Lod.NumVerts);
		for (int i = 0; i < Lod.NumVerts; i++)
			WriteVector(Ar, Verts[i].Position);
		Attrs.Add(UEFORMAT_ATTR_VERTICES, Ar);
	}

	// NORMALS: float binormal sign, then normalized XYZ.
	{
		FWriter Ar;
		Ar.WriteI32(Lod.NumVerts);
		for (int i = 0; i < Lod.NumVerts; i++)
		{
			CVec4 Packed;
			Unpack(Packed, Verts[i].Normal);
			CVec3 Normal;
			Normal.Set(Packed.v[0], Packed.v[1], Packed.v[2]);
			Normal.Normalize();
			Ar.WriteF32(Packed.v[3]);
			WriteVector(Ar, Normal);
		}
		Attrs.Add(UEFORMAT_ATTR_NORMALS, Ar);
	}

	// TANGENTS
	{
		FWriter Ar;
		Ar.WriteI32(Lod.NumVerts);
		for (int i = 0; i < Lod.NumVerts; i++)
		{
			CVec4 Packed;
			Unpack(Packed, Verts[i].Tangent);
			CVec3 Tangent;
			Tangent.Set(Packed.v[0], Packed.v[1], Packed.v[2]);
			Tangent.Normalize();
			WriteVector(Ar, Tangent);
		}
		Attrs.Add(UEFORMAT_ATTR_TANGENTS, Ar);
	}

	// TEXCOORDS
	{
		FWriter Ar;
		int NumUvSets = Lod.NumTexCoords;
		if (NumUvSets <= 0) NumUvSets = 1;
		if (NumUvSets > MAX_MESH_UV_SETS) NumUvSets = MAX_MESH_UV_SETS;
		Ar.WriteI32(NumUvSets);
		for (int uv = 0; uv < NumUvSets; uv++)
		{
			char UvName[32];
			appSprintf(ARRAY_ARG(UvName), "UV%d", uv);
			Ar.WriteString(UvName);
			Ar.WriteI32(Lod.NumVerts);
			for (int i = 0; i < Lod.NumVerts; i++)
			{
				CMeshUVFloat UV;
				if (uv == 0)
				{
					UV = Verts[i].UV;
				}
				else if (uv - 1 < MAX_MESH_UV_SETS - 1 && Lod.ExtraUV[uv - 1])
				{
					UV = Lod.ExtraUV[uv - 1][i];
				}
				else
				{
					UV.U = 0;
					UV.V = 0;
				}
				Ar.WriteF32(UV.U);
				Ar.WriteF32(UV.V);
			}
		}
		Attrs.Add(UEFORMAT_ATTR_TEXCOORDS, Ar);
	}

	// INDICES
	{
		FWriter Ar;
		int TotalIndices = 0;
		for (const CMeshSection& Section : Lod.Sections)
		{
			if (Section.NumFaces < 0 || Section.FirstIndex < 0)
				appError("UEModel: invalid mesh section");
			int Count = Section.NumFaces * 3;
			if (Section.FirstIndex + Count > Lod.Indices.Num())
				appError("UEModel: mesh section is outside the index buffer");
			TotalIndices += Count;
		}
		Ar.WriteI32(TotalIndices);
		CIndexBuffer::IndexAccessor_t Accessor = Lod.Indices.GetAccessor();
		for (const CMeshSection& Section : Lod.Sections)
		{
			int Count = Section.NumFaces * 3;
			for (int i = 0; i < Count; i++)
				Ar.WriteU32((uint32)Accessor(Section.FirstIndex + i));
		}
		Attrs.Add(UEFORMAT_ATTR_INDICES, Ar);
	}

	// VERTEXCOLORS
	if (Lod.VertexColors)
	{
		FWriter Ar;
		Ar.WriteI32(1);
		Ar.WriteString("Color0");
		Ar.WriteI32(Lod.NumVerts);
		for (int i = 0; i < Lod.NumVerts; i++)
		{
			const FColor& C = Lod.VertexColors[i];
			Ar.WriteU8(C.R);
			Ar.WriteU8(C.G);
			Ar.WriteU8(C.B);
			Ar.WriteU8(C.A);
		}
		Attrs.Add(UEFORMAT_ATTR_VERTEXCOLORS, Ar);
	}

	// MATERIALS
	{
		FWriter Ar;
		Ar.WriteI32(Lod.Sections.Num());
		int FirstIndex = 0;
		for (int i = 0; i < Lod.Sections.Num(); i++)
		{
			const CMeshSection& Section = Lod.Sections[i];
			FString Name, Path;
			MakeMaterialName(Section.Material, i, Name, Path);
			Ar.WriteString(*Name);
			Ar.WriteString(*Path);
			Ar.WriteI32(FirstIndex);
			Ar.WriteI32(Section.NumFaces);
			FirstIndex += Section.NumFaces * 3;
		}
		Attrs.Add(UEFORMAT_ATTR_MATERIALS, Ar);
	}
}

//-----------------------------------------------------------------------------
// Skeletal data
//-----------------------------------------------------------------------------

static void WriteWeights(FAttributeSet& Attrs, const CSkelMeshLod& Lod)
{
	FWriter Ar;
	int WeightCount = 0;
	for (int i = 0; i < Lod.NumVerts; i++)
	{
		CVec4 Weights;
		Lod.Verts[i].UnpackWeights(Weights);
		for (int j = 0; j < NUM_INFLUENCES; j++)
		{
			if (Lod.Verts[i].Bone[j] < 0) break;
			if (Weights.v[j] > 0.0f) WeightCount++;
		}
	}

	Ar.WriteI32(WeightCount);
	for (int i = 0; i < Lod.NumVerts; i++)
	{
		CVec4 Weights;
		Lod.Verts[i].UnpackWeights(Weights);
		for (int j = 0; j < NUM_INFLUENCES; j++)
		{
			if (Lod.Verts[i].Bone[j] < 0) break;
			if (Weights.v[j] <= 0.0f) continue;
			Ar.WriteU16((uint16)Lod.Verts[i].Bone[j]);
			Ar.WriteI32(i);
			Ar.WriteF32(Weights.v[j]);
		}
	}
	Attrs.Add(UEFORMAT_ATTR_WEIGHTS, Ar);
}

static void WriteMorphTargets(FAttributeSet& Attrs, const CSkeletalMesh* Mesh, int LodIndex)
{
	TArray<const CMorphTarget*> Targets;
	for (CMorphTarget* Morph : Mesh->Morphs)
	{
		if (!Morph || LodIndex < 0 || LodIndex >= Morph->Lods.Num()) continue;
		if (Morph->Lods[LodIndex].Vertices.Num() == 0) continue;
		Targets.Add(Morph);
	}
	if (Targets.Num() == 0) return;

	FWriter Ar;
	Ar.WriteI32(Targets.Num());
	for (const CMorphTarget* Morph : Targets)
	{
		const CMorphLod& MorphLod = Morph->Lods[LodIndex];
		Ar.WriteString(*Morph->Name);
		Ar.WriteI32(MorphLod.Vertices.Num());
		for (const CMorphVertex& V : MorphLod.Vertices)
		{
			WriteVector(Ar, V.PositionDelta);
			WriteVector(Ar, V.NormalDelta);
			Ar.WriteU32((uint32)V.VertexIndex);
		}
	}
	Attrs.Add(UEFORMAT_ATTR_MORPHTARGETS, Ar);
}

static void WriteSkeleton(FAttributeSet& Root, const CSkeletalMesh* Mesh)
{
	FAttributeSet Skeleton;

	{
		FWriter Meta;
		const char* SkeletonPath = "Skeleton";
		if (Mesh->OriginalMesh && Mesh->OriginalMesh->Package)
			SkeletonPath = Mesh->OriginalMesh->GetPackageName();
		Meta.WriteString(SkeletonPath);
		Skeleton.Add(UEFORMAT_ATTR_METADATA, Meta);
	}

	{
		FWriter Bones;
		Bones.WriteI32(Mesh->RefSkeleton.Num());
		for (const CSkelMeshBone& Bone : Mesh->RefSkeleton)
		{
			Bones.WriteString(*Bone.Name);
			Bones.WriteI32(Bone.ParentIndex);
			WriteVector(Bones, Bone.Position);
			WriteQuat(Bones, Bone.Orientation);
			CVec3 Scale;
			Scale.Set(1.0f, 1.0f, 1.0f);
			WriteVector(Bones, Scale);
		}
		Skeleton.Add(UEFORMAT_ATTR_BONES, Bones);
	}

	if (Mesh->Sockets.Num() > 0)
	{
		FWriter Sockets;
		Sockets.WriteI32(Mesh->Sockets.Num());
		for (const CSkelMeshSocket& Socket : Mesh->Sockets)
		{
			Sockets.WriteString(*Socket.Name);
			Sockets.WriteString(*Socket.Bone);
			WriteVector(Sockets, Socket.Transform.origin);
			CQuat Rotation;
			Rotation.FromAxis(Socket.Transform.axis);
			WriteQuat(Sockets, Rotation);
			CVec3 Scale;
			Scale.Set(
				Socket.Transform.axis.v[0].GetLength(),
				Socket.Transform.axis.v[1].GetLength(),
				Socket.Transform.axis.v[2].GetLength()
			);
			if (Scale.X == 0.0f && Scale.Y == 0.0f && Scale.Z == 0.0f)
				Scale.Set(1, 1, 1);
			WriteVector(Sockets, Scale);
		}
		Skeleton.Add(UEFORMAT_ATTR_SOCKETS, Sockets);
	}

#if UNREAL4
	// Virtual bones live on the USkeleton of a UE4 skeletal mesh, not on the
	// canonical CSkeletalMesh. Add them when that information is available.
	if (Mesh->OriginalMesh && Mesh->OriginalMesh->IsA("SkeletalMesh4"))
	{
		const USkeletalMesh4* SkeletalMesh = static_cast<const USkeletalMesh4*>(Mesh->OriginalMesh);
		if (SkeletalMesh->Skeleton && SkeletalMesh->Skeleton->VirtualBones.Num() > 0)
		{
			FWriter VirtualBones;
			VirtualBones.WriteI32(SkeletalMesh->Skeleton->VirtualBones.Num());
			for (const FVirtualBone& Bone : SkeletalMesh->Skeleton->VirtualBones)
			{
				VirtualBones.WriteString(*Bone.SourceBoneName);
				VirtualBones.WriteString(*Bone.TargetBoneName);
				VirtualBones.WriteString(*Bone.VirtualBoneName);
			}
			Skeleton.Add(UEFORMAT_ATTR_VIRTUALBONES, VirtualBones);
		}
	}
#endif // UNREAL4

	FWriter SkeletonWriter;
	Skeleton.Write(SkeletonWriter);
	Root.Add(UEFORMAT_ATTR_SKELETON, SkeletonWriter);
}

//-----------------------------------------------------------------------------
// File assembly
//-----------------------------------------------------------------------------

static bool BuildUEModel(const char* ObjectName, const char* ObjectPath, const FAttributeSet& Root, TArray<byte>& Result)
{
	FWriter BodyWriter;
	Root.Write(BodyWriter);

	TArray<byte> Compressed;
	bool bCompressed = CompressGzip(BodyWriter.GetData(), Compressed);
	if (!bCompressed)
		Compressed.Empty();

	FWriter File;
	File.WriteBytes("UEFORMAT", 8);
	File.WriteString("UEMODEL");
	File.WriteU8(UEMODEL_VERSION);
	File.WriteString(ObjectName ? ObjectName : "");
	File.WriteString(ObjectPath ? ObjectPath : "");
	File.WriteBool(bCompressed);
	if (bCompressed)
	{
		File.WriteString("GZIP");
		File.WriteI32(BodyWriter.Num());
		File.WriteI32(Compressed.Num());
		File.WriteBytes(Compressed.GetData(), Compressed.Num());
	}
	else
	{
		File.WriteBytes(BodyWriter.GetData().GetData(), BodyWriter.Num());
	}

	CopyArray(Result, File.GetData());
	return true;
}

//-----------------------------------------------------------------------------
// Pure builders (also used by tests)
//-----------------------------------------------------------------------------

bool BuildStaticMeshUEModelData(const char* ObjectName, const char* ObjectPath, const CStaticMesh* Mesh, bool bExportLods, TArray<byte>& Result)
{
	if (!ObjectName || !Mesh || Mesh->Lods.Num() == 0)
		return false;

	FAttributeSet Root;
	FWriter Lods;
	int MaxLod = bExportLods ? Mesh->Lods.Num() : 1;
	if (MaxLod > Mesh->Lods.Num()) MaxLod = Mesh->Lods.Num();
	Lods.WriteI32(MaxLod);
	for (int i = 0; i < MaxLod; i++)
	{
		const CStaticMeshLod& Lod = Mesh->Lods[i];
		FWriter LodWriter;
		char LodName[32];
		appSprintf(ARRAY_ARG(LodName), "LOD%d", i);
		LodWriter.WriteString(LodName);

		FAttributeSet Attrs;
		WriteCommonLod(Attrs, Lod, Lod.Verts);
		Attrs.Write(LodWriter);
		Lods.WriteBytes(LodWriter.GetData().GetData(), LodWriter.Num());
	}
	Root.Add(UEFORMAT_ATTR_LODS, Lods);

	return BuildUEModel(ObjectName, ObjectPath, Root, Result);
}

bool BuildSkeletalMeshUEModelData(const char* ObjectName, const char* ObjectPath, const CSkeletalMesh* Mesh, bool bExportLods, TArray<byte>& Result)
{
	if (!ObjectName || !Mesh || Mesh->Lods.Num() == 0)
		return false;

	FAttributeSet Root;
	FWriter Lods;
	int MaxLod = bExportLods ? Mesh->Lods.Num() : 1;
	if (MaxLod > Mesh->Lods.Num()) MaxLod = Mesh->Lods.Num();
	Lods.WriteI32(MaxLod);
	for (int i = 0; i < MaxLod; i++)
	{
		const CSkelMeshLod& Lod = Mesh->Lods[i];
		FWriter LodWriter;
		char LodName[32];
		appSprintf(ARRAY_ARG(LodName), "LOD%d", i);
		LodWriter.WriteString(LodName);

		FAttributeSet Attrs;
		WriteCommonLod(Attrs, Lod, Lod.Verts);
		WriteWeights(Attrs, Lod);
		WriteMorphTargets(Attrs, Mesh, i);
		Attrs.Write(LodWriter);
		Lods.WriteBytes(LodWriter.GetData().GetData(), LodWriter.Num());
	}
	Root.Add(UEFORMAT_ATTR_LODS, Lods);
	WriteSkeleton(Root, Mesh);

	return BuildUEModel(ObjectName, ObjectPath, Root, Result);
}

static void ExportMeshMaterials(const TArray<CMeshSection>& Sections)
{
	if (GExportMeshOnly) return;
	for (const CMeshSection& Section : Sections)
	{
		if (Section.Material)
			ExportObject(Section.Material);
	}
}

//-----------------------------------------------------------------------------
// Public exporters
//-----------------------------------------------------------------------------

void ExportStaticMeshUEModel(const CStaticMesh* Mesh)
{
	guard(ExportStaticMeshUEModel);
	if (!Mesh || !Mesh->OriginalMesh)
	{
		appNotify("UEModel: invalid static mesh");
		return;
	}
	if (Mesh->Lods.Num() == 0)
	{
		appNotify("Mesh %s has 0 lods", Mesh->OriginalMesh->Name);
		return;
	}

	FString ObjectPath;
	MakeObjectPath(Mesh->OriginalMesh, ObjectPath);
	TArray<byte> Result;
	if (!BuildStaticMeshUEModelData(Mesh->OriginalMesh->Name, *ObjectPath, Mesh, GExportLods, Result))
		return;

	FArchive* Ar = CreateExportArchive(Mesh->OriginalMesh, EFileArchiveOptions::Default, "%s.uemodel", Mesh->OriginalMesh->Name);
	if (!Ar) return;
	Ar->Serialize(Result.GetData(), Result.Num());
	delete Ar;

	// A .uemodel references materials by name/path. FModel/Blender workflows
	// also need the material definitions and texture images next to the mesh.
	int MaxLod = GExportLods ? Mesh->Lods.Num() : 1;
	if (MaxLod > Mesh->Lods.Num()) MaxLod = Mesh->Lods.Num();
	for (int i = 0; i < MaxLod; i++)
		ExportMeshMaterials(Mesh->Lods[i].Sections);
	unguard;
}

void ExportSkeletalMeshUEModel(const CSkeletalMesh* Mesh)
{
	guard(ExportSkeletalMeshUEModel);
	if (!Mesh || !Mesh->OriginalMesh)
	{
		appNotify("UEModel: invalid skeletal mesh");
		return;
	}
	if (Mesh->Lods.Num() == 0)
	{
		appNotify("Mesh %s has 0 lods", Mesh->OriginalMesh->Name);
		return;
	}

	FString ObjectPath;
	MakeObjectPath(Mesh->OriginalMesh, ObjectPath);
	TArray<byte> Result;
	if (!BuildSkeletalMeshUEModelData(Mesh->OriginalMesh->Name, *ObjectPath, Mesh, GExportLods, Result))
		return;

	FArchive* Ar = CreateExportArchive(Mesh->OriginalMesh, EFileArchiveOptions::Default, "%s.uemodel", Mesh->OriginalMesh->Name);
	if (!Ar) return;
	Ar->Serialize(Result.GetData(), Result.Num());
	delete Ar;

	int MaxLod = GExportLods ? Mesh->Lods.Num() : 1;
	if (MaxLod > Mesh->Lods.Num()) MaxLod = Mesh->Lods.Num();
	for (int i = 0; i < MaxLod; i++)
		ExportMeshMaterials(Mesh->Lods[i].Sections);
	unguard;
}
