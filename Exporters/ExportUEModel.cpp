#include "Core.h"
#include "UnCore.h"

#include "UnObject.h"
#include "UnrealMaterial/UnMaterial.h"
#include "UnrealPackage/UnPackage.h"

#include "Mesh/SkeletalMesh.h"
#include "Mesh/StaticMesh.h"
#include "UnrealMesh/UnMesh4.h"
#include "TypeConvert.h"

#include "UEFormatWriter.h"
#include "Exporters.h"

using namespace UEFormat;

#if UNREAL4
// Raw UE4 skeletal mesh data (original bone order/transforms).
typedef USkeletalMesh4 UEModelSkeletalMesh4;
#else
typedef UObject UEModelSkeletalMesh4;
#endif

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

// UE4/FModel unpacking of FPackedNormal: the on-disk byte is in [0..255]
// and maps to [-1..1] with /127.5 - 1 (see CUE4Parse FPackedNormal).
static void UnpackNormalFModel(const CPackedNormal& Packed, CVec3& Normal, float& Sign)
{
	uint32 Data = Packed.Data ^ 0x80808080;
	Normal.X = (float)( Data        & 0xFF) / 127.5f - 1.0f;
	Normal.Y = (float)((Data >> 8 ) & 0xFF) / 127.5f - 1.0f;
	Normal.Z = (float)((Data >> 16) & 0xFF) / 127.5f - 1.0f;
	Sign     = (float)((Data >> 24) & 0xFF) / 127.5f - 1.0f;
}

static void UnpackTangentFModel(const CPackedNormal& Packed, CVec3& Tangent)
{
	uint32 Data = Packed.Data ^ 0x80808080;
	Tangent.X = (float)( Data        & 0xFF) / 127.5f - 1.0f;
	Tangent.Y = (float)((Data >> 8 ) & 0xFF) / 127.5f - 1.0f;
	Tangent.Z = (float)((Data >> 16) & 0xFF) / 127.5f - 1.0f;
}

// CUE4Parse uses the fast inverse square root approximation when normalizing
// tangents. Reproduce it bit-for-bit so .uemodel files match FModel exactly.
static float InvSqrtFast(float x)
{
	float xhalf = 0.5f * x;
	union { float f; int32 i; } u;
	u.f = x;
	u.i = 0x5f3759df - (u.i >> 1);
	x = u.f;
	x = x * (1.5f - xhalf * x * x);
	return x;
}

static void NormalizeTangentFModel(CVec3& Tangent)
{
	float SquareSum = Tangent.X * Tangent.X + Tangent.Y * Tangent.Y + Tangent.Z * Tangent.Z;
	if (SquareSum > 1.0e-8f)
	{
		float Scale = InvSqrtFast(SquareSum);
		Tangent.X *= Scale;
		Tangent.Y *= Scale;
		Tangent.Z *= Scale;
	}
}

// NOTE: this must be a template: skeletal mesh vertices are CSkelMeshVertex,
// which is larger than CMeshVertex. Indexing through a CMeshVertex pointer would
// use the wrong stride and read garbage after the first vertex.
template<typename TVertex>
static void WriteCommonLod(FAttributeSet& Attrs, const CBaseMeshLod& Lod, const TVertex* Verts, bool bFModelNormals)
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
			CVec3 Normal;
			float Sign;
			if (bFModelNormals)
			{
				UnpackNormalFModel(Verts[i].Normal, Normal, Sign);
				float Len = sqrtf(Normal.X * Normal.X + Normal.Y * Normal.Y + Normal.Z * Normal.Z);
				if (Len > 0.0f)
				{
					float Scale = 1.0f / Len;
					Normal.X *= Scale;
					Normal.Y *= Scale;
					Normal.Z *= Scale;
				}
			}
			else
			{
				CVec4 Packed;
				Unpack(Packed, Verts[i].Normal);
				Normal.Set(Packed.v[0], Packed.v[1], Packed.v[2]);
				Normal.Normalize();
				Sign = Packed.v[3];
			}
			Ar.WriteF32(Sign);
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
			CVec3 Tangent;
			if (bFModelNormals)
			{
				UnpackTangentFModel(Verts[i].Tangent, Tangent);
				NormalizeTangentFModel(Tangent);
			}
			else
			{
				CVec4 Packed;
				Unpack(Packed, Verts[i].Tangent);
				Tangent.Set(Packed.v[0], Packed.v[1], Packed.v[2]);
				Tangent.Normalize();
			}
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
		Ar.WriteString("COL0");
		Ar.WriteI32(Lod.NumVerts);
		for (int i = 0; i < Lod.NumVerts; i++)
		{
			const FColor& C = Lod.VertexColors[i];
			// CUE4Parse/FModel FColor.Serialize writes R,G,B,A.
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

static int MapBoneIndex(int Bone, const TArray<int>* BoneMap)
{
	if (!BoneMap || Bone < 0) return Bone;
	if (Bone >= BoneMap->Num())
		appError("UEModel: bone index %d is outside the skeleton", Bone);
	return (*BoneMap)[Bone];
}

static void WriteWeights(FAttributeSet& Attrs, const CSkelMeshLod& Lod, const TArray<int>* BoneMap)
{
	FWriter Ar;

	if (Lod.RawInfluences)
	{
		// Write the original (unrenormalized) influences, exactly like FModel.
		int WeightCount = 0;
		for (int i = 0; i < Lod.NumVerts; i++)
		{
			const CSkelMeshInfluence* Raw = Lod.RawInfluences + (size_t)i * MAX_MESH_INFLUENCES;
			for (int j = 0; j < MAX_MESH_INFLUENCES; j++)
			{
				if (Raw[j].Bone >= 0 && Raw[j].Weight != 0)
					WeightCount++;
			}
		}

		Ar.WriteI32(WeightCount);
		for (int i = 0; i < Lod.NumVerts; i++)
		{
			const CSkelMeshInfluence* Raw = Lod.RawInfluences + (size_t)i * MAX_MESH_INFLUENCES;
			for (int j = 0; j < MAX_MESH_INFLUENCES; j++)
			{
				if (Raw[j].Bone < 0 || Raw[j].Weight == 0)
					continue;
				Ar.WriteU16((uint16)MapBoneIndex(Raw[j].Bone, BoneMap));
				Ar.WriteI32(i);
				Ar.WriteF32((float)Raw[j].Weight * (1.0f / 255.0f));
			}
		}
		Attrs.Add(UEFORMAT_ATTR_WEIGHTS, Ar);
		return;
	}

	// Fallback for meshes without original influence data (UE3 etc).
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
			int Bone = Lod.Verts[i].Bone[j];
			if (Bone < 0) break;
			if (Weights.v[j] <= 0.0f) continue;
			Ar.WriteU16((uint16)MapBoneIndex(Bone, BoneMap));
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

// Build a mapping from the canonical (sorted) skeleton order used by
// CSkeletalMesh to the original UE4 reference skeleton order. FModel/UEFormat
// writes the original order and the original bone transforms (not UEViewer's
// internal conjugated rotations), so matching it exactly also keeps Blender's
// bone indices and rest pose correct.
static bool BuildSortedToRawBoneMap(const CSkeletalMesh* Mesh, const UEModelSkeletalMesh4*& OutRawMesh, TArray<int>& OutMap)
{
	OutRawMesh = NULL;
	OutMap.Empty();
#if UNREAL4
	if (!Mesh || !Mesh->OriginalMesh || !Mesh->OriginalMesh->IsA("SkeletalMesh4"))
		return false;
	const USkeletalMesh4* RawMesh = static_cast<const USkeletalMesh4*>(Mesh->OriginalMesh);
	const int NumBones = RawMesh->RefSkeleton.RefBoneInfo.Num();
	if (NumBones <= 0 || NumBones != Mesh->RefSkeleton.Num())
		return false;

	TArray<byte> Used;
	Used.AddZeroed(NumBones);
	OutMap.AddZeroed(NumBones);
	for (int i = 0; i < NumBones; i++)
	{
		const char* Name = *Mesh->RefSkeleton[i].Name;
		int Found = -1;
		for (int j = 0; j < NumBones; j++)
		{
			if (!Used[j] && !stricmp(Name, *RawMesh->RefSkeleton.RefBoneInfo[j].Name))
			{
				Found = j;
				break;
			}
		}
		if (Found < 0)
		{
			OutMap.Empty();
			return false;
		}
		Used[Found] = 1;
		OutMap[i] = Found;
	}
	OutRawMesh = RawMesh;
	return true;
#else
	return false;
#endif
}

// FModel/CUE4Parse bakes the componentwise product of all ancestor bone
// scales into each bone's local translation (BoneScaleExtensions.GetParentScales)
// because the UEFormat Blender importer has no rest scale. Rotation and each
// bone's own Scale3D stay unchanged. Mirror that for non-unit scaled skeletons.
static void ComputeUEModelParentScales(const FReferenceSkeleton& Skeleton, TArray<FVector>& OutScales)
{
	const int NumBones = Skeleton.RefBoneInfo.Num();
	const int NumPoses = Skeleton.RefBonePose.Num();
	OutScales.Empty();
	OutScales.AddZeroed(NumBones);
	for (int i = 0; i < NumBones; i++)
	{
		FVector Scale;
		Scale.Set(1.0f, 1.0f, 1.0f);
		int Parent = Skeleton.RefBoneInfo[i].ParentIndex;
		int Depth = 0;
		// Bound the walk so malformed cyclic parent indices cannot hang.
		while (Parent >= 0 && Parent < NumBones && Depth < NumBones)
		{
			if (Parent < NumPoses)
				Scale.Scale(Skeleton.RefBonePose[Parent].Scale3D);
			Parent = Skeleton.RefBoneInfo[Parent].ParentIndex;
			Depth++;
		}
		OutScales[i] = Scale;
	}
}

void WriteUEModelRawBones(UEFormat::FWriter& Ar, const FReferenceSkeleton& Skeleton)
{
	const int NumBones = Skeleton.RefBoneInfo.Num();
	const int NumPoses = Skeleton.RefBonePose.Num();
	TArray<FVector> ParentScales;
	ComputeUEModelParentScales(Skeleton, ParentScales);
	Ar.WriteI32(NumBones);
	for (int i = 0; i < NumBones; i++)
	{
		const FMeshBoneInfo& Info = Skeleton.RefBoneInfo[i];
		FTransform T;
		if (i < NumPoses)
		{
			T = Skeleton.RefBonePose[i];
		}
		else
		{
			T.Rotation.Set(0.0f, 0.0f, 0.0f, 1.0f);
			T.Translation.Set(0.0f, 0.0f, 0.0f);
			T.Scale3D.Set(1.0f, 1.0f, 1.0f);
		}
		FVector Translation = T.Translation;
		Translation.Scale(ParentScales[i]);
		Ar.WriteString(*Info.Name);
		Ar.WriteI32(Info.ParentIndex);
		WriteVector(Ar, CVT(Translation));
		WriteQuat(Ar, CVT(T.Rotation));
		WriteVector(Ar, CVT(T.Scale3D));
	}
}

static void WriteSkeleton(FAttributeSet& Root, const CSkeletalMesh* Mesh, const UEModelSkeletalMesh4* RawMesh)
{
	FAttributeSet Skeleton;

	{
		FWriter Meta;
		FString MetaPath;
#if UNREAL4
		if (RawMesh && RawMesh->Skeleton)
		{
			MakeObjectPath(RawMesh->Skeleton, MetaPath);
		}
		else
#endif
		if (Mesh->OriginalMesh)
		{
			MakeObjectPath(Mesh->OriginalMesh, MetaPath);
		}
		if (MetaPath.IsEmpty())
			MetaPath = "Skeleton";
		Meta.WriteString(*MetaPath);
		Skeleton.Add(UEFORMAT_ATTR_METADATA, Meta);
	}

	{
		FWriter Bones;
#if UNREAL4
		if (RawMesh)
		{
			WriteUEModelRawBones(Bones, RawMesh->RefSkeleton);
		}
		else
#endif
		{
			const int NumBones = Mesh->RefSkeleton.Num();
			const bool bUnconjugate = Mesh->OriginalMesh && Mesh->OriginalMesh->IsA("SkeletalMesh4");
			Bones.WriteI32(NumBones);
			for (int i = 0; i < NumBones; i++)
			{
				const CSkelMeshBone& Bone = Mesh->RefSkeleton[i];
				Bones.WriteString(*Bone.Name);
				Bones.WriteI32(i == 0 ? -1 : Bone.ParentIndex);
				WriteVector(Bones, Bone.Position);
				CQuat Orientation = Bone.Orientation;
				if (bUnconjugate && i >= 1)
					Orientation.Conjugate();
				WriteQuat(Bones, Orientation);
				CVec3 Scale;
				Scale.Set(1.0f, 1.0f, 1.0f);
				WriteVector(Bones, Scale);
			}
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
	bool bCompressed = GCompressUEModel && CompressGzip(BodyWriter.GetData(), Compressed);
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

	bool bFModelNormals = false;
#if UNREAL4
	bFModelNormals = Mesh->OriginalMesh && Mesh->OriginalMesh->IsA("StaticMesh4");
#endif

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
		WriteCommonLod(Attrs, Lod, Lod.Verts, bFModelNormals);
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

	const UEModelSkeletalMesh4* RawMesh = NULL;
	TArray<int> BoneMap; // canonical (sorted) bone index -> original UE4 bone index
	const bool bRawBones = BuildSortedToRawBoneMap(Mesh, RawMesh, BoneMap);
	bool bFModelNormals = false;
#if UNREAL4
	bFModelNormals = Mesh->OriginalMesh && Mesh->OriginalMesh->IsA("SkeletalMesh4");
#endif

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
		WriteCommonLod(Attrs, Lod, Lod.Verts, bFModelNormals);
		WriteWeights(Attrs, Lod, bRawBones ? &BoneMap : NULL);
		WriteMorphTargets(Attrs, Mesh, i);
		Attrs.Write(LodWriter);
		Lods.WriteBytes(LodWriter.GetData().GetData(), LodWriter.Num());
	}
	Root.Add(UEFORMAT_ATTR_LODS, Lods);
	WriteSkeleton(Root, Mesh, bRawBones ? RawMesh : NULL);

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
