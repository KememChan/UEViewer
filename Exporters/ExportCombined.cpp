#include "Core.h"
#include "UnCore.h"
#include "UnObject.h"

#include "Mesh/SkeletalMesh.h"
#include "Mesh/StaticMesh.h"
#include "UnrealMaterial/UnMaterial.h"

#include "ExportCombined.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

FCombinedScenePart::FCombinedScenePart()
:	Skel(NULL)
,	Stat(NULL)
,	bRigidBind(false)
,	RigidBoneIndex(0)
{
	Transform = identCoords;
}

namespace
{

static void SetError(FString* OutError, const char* Fmt, ...)
{
	if (!OutError) return;
	char Buf[512];
	va_list Args;
	va_start(Args, Fmt);
	vsnprintf(Buf, sizeof(Buf), Fmt, Args);
	va_end(Args);
	Buf[sizeof(Buf) - 1] = 0;
	*OutError = Buf;
}

static bool NearlyEqual(float A, float B, float Eps = 1e-3f)
{
	return fabsf(A - B) <= Eps;
}

static bool NearlyEqualVec(const CVec3& A, const CVec3& B)
{
	return NearlyEqual(A.X, B.X) && NearlyEqual(A.Y, B.Y) && NearlyEqual(A.Z, B.Z);
}

static bool NearlyEqualQuat(const CQuat& A, const CQuat& B)
{
	// q and -q describe the same rotation.
	float Dot = A.X * B.X + A.Y * B.Y + A.Z * B.Z + A.W * B.W;
	return fabsf(Dot) >= 0.9999f;
}

static int FindBoneByName(const TArray<CSkelMeshBone>& Bones, const char* Name)
{
	if (!Name) return -1;
	for (int i = 0; i < Bones.Num(); i++)
	{
		if (!stricmp(*Bones[i].Name, Name)) return i;
	}
	return -1;
}

static const char* GetMeshLabel(const CSkeletalMesh* Mesh)
{
	if (Mesh && Mesh->OriginalMesh && Mesh->OriginalMesh->Name)
		return Mesh->OriginalMesh->Name;
	return "(unnamed)";
}

// Check that every source bone can be mapped to an existing base bone with
// the same rest pose and parent chain. Bone table order may differ (siblings
// can be ordered differently) so parents are compared by name.
static bool BuildCompatibleBoneMap(const CSkeletalMesh& Base, const CSkeletalMesh& Src, TArray<int>& OutMap, FString* OutError)
{
	OutMap.Empty();
	OutMap.AddZeroed(Src.RefSkeleton.Num());
	int NumSrcBones = Src.RefSkeleton.Num();
	for (int i = 0; i < NumSrcBones; i++)
	{
		const CSkelMeshBone& SB = Src.RefSkeleton[i];
		int OutIndex = FindBoneByName(Base.RefSkeleton, *SB.Name);
		if (OutIndex < 0)
		{
			SetError(OutError, "combined skeletal export: bone '%s' of %s is missing from base skeleton", *SB.Name, GetMeshLabel(&Src));
			return false;
		}
		const CSkelMeshBone& OB = Base.RefSkeleton[OutIndex];
		if (i == 0)
		{
			if (OutIndex != 0)
			{
				SetError(OutError, "combined skeletal export: root bone '%s' of %s does not match base root", *SB.Name, GetMeshLabel(&Src));
				return false;
			}
		}
		else
		{
			int SrcParent = SB.ParentIndex;
			if (SrcParent < 0 || SrcParent >= i)
			{
				SetError(OutError, "combined skeletal export: invalid parent for bone '%s' of %s", *SB.Name, GetMeshLabel(&Src));
				return false;
			}
			int MappedParent = OutMap[SrcParent];
			if (OB.ParentIndex != MappedParent)
			{
				SetError(OutError, "combined skeletal export: parent of bone '%s' of %s does not match base skeleton", *SB.Name, GetMeshLabel(&Src));
				return false;
			}
		}
		if (!NearlyEqualVec(SB.Position, OB.Position) || !NearlyEqualQuat(SB.Orientation, OB.Orientation))
		{
			SetError(OutError, "combined skeletal export: rest transform of bone '%s' of %s does not match base skeleton", *SB.Name, GetMeshLabel(&Src));
			return false;
		}
		OutMap[i] = OutIndex;
	}
	return true;
}

static int FindMaterialSlot(const TArray<UUnrealMaterial*>& Materials, UUnrealMaterial* Mat)
{
	for (int i = 0; i < Materials.Num(); i++)
	{
		if (Materials[i] == Mat) return i;
	}
	return -1;
}

static int AddMaterialSlot(TArray<UUnrealMaterial*>& Materials, UUnrealMaterial* Mat)
{
	int Index = FindMaterialSlot(Materials, Mat);
	if (Index >= 0) return Index;
	Materials.Add(Mat);
	return Materials.Num() - 1;
}

static bool HasSocketName(const TArray<CSkelMeshSocket>& Sockets, const char* Name)
{
	for (int i = 0; i < Sockets.Num(); i++)
	{
		if (!stricmp(*Sockets[i].Name, Name)) return true;
	}
	return false;
}

static void CopySocket(TArray<CSkelMeshSocket>& Dest, const CSkelMeshSocket& Src)
{
	CSkelMeshSocket* S = new (Dest) CSkelMeshSocket;
	*S = Src;
}

static FString MakeUniqueMorphName(const TArray<CMorphTarget*>& Existing, const FString& OriginalName, int SourcePartIndex)
{
	FString Candidate = OriginalName;
	bool bCollision = false;
	for (int i = 0; i < Existing.Num(); i++)
	{
		if (!stricmp(*Existing[i]->Name, *Candidate)) { bCollision = true; break; }
	}
	if (!bCollision) return Candidate;

	if (SourcePartIndex > 0)
	{
		char Buf[512];
		appSprintf(ARRAY_ARG(Buf), "Part%d_%s", SourcePartIndex, *OriginalName);
		Candidate = Buf;
		bCollision = false;
		for (int i = 0; i < Existing.Num(); i++)
		{
			if (!stricmp(*Existing[i]->Name, *Candidate)) { bCollision = true; break; }
		}
		if (!bCollision) return Candidate;
	}
	for (int Suffix = 2; Suffix < 1000; Suffix++)
	{
		char Buf[512];
		appSprintf(ARRAY_ARG(Buf), "%s_%d", *OriginalName, Suffix);
		Candidate = Buf;
		bCollision = false;
		for (int i = 0; i < Existing.Num(); i++)
		{
			if (!stricmp(*Existing[i]->Name, *Candidate)) { bCollision = true; break; }
		}
		if (!bCollision) return Candidate;
	}
	return Candidate;
}

struct FSlotFaces
{
	TArray<uint32> Indices;
};

struct FCombinedPart
{
	const CSkeletalMesh* Mesh;
	TArray<int> BoneMap;
	int VertexOffset;
	const CSkelMeshLod* SourceLod;
	FCombinedPart()
	:	Mesh(NULL)
	,	VertexOffset(0)
	,	SourceLod(NULL)
	{}
};

} // namespace

bool BuildCombinedSkeletalMesh(const CSkeletalMesh& Base, const TArray<FCombinedScenePart>& Extras, bool bExportLods, CSkeletalMesh& Out, FString* OutError)
{
	if (OutError) *OutError = "";
	(void)bExportLods;
	if (Base.Lods.Num() == 0)
	{
		SetError(OutError, "combined skeletal export: base mesh has no LODs");
		return false;
	}

	TArray<FCombinedPart> Parts;
	Parts.AddDefaulted();
	Parts[0].Mesh = &Base;
	Parts[0].BoneMap.AddZeroed(Base.RefSkeleton.Num());
	for (int i = 0; i < Base.RefSkeleton.Num(); i++) Parts[0].BoneMap[i] = i;
	Parts[0].SourceLod = &Base.Lods[0];

	for (int i = 0; i < Extras.Num(); i++)
	{
		const FCombinedScenePart& Extra = Extras[i];
		if (!Extra.Skel && !Extra.Stat)
		{
			SetError(OutError, "combined skeletal export: invalid empty part");
			return false;
		}
		if (!Extra.Skel)
		{
			SetError(OutError, "combined skeletal export: static parts are not supported yet");
			return false;
		}
		const CSkeletalMesh& Src = *Extra.Skel;
		if (Src.Lods.Num() == 0 || Src.Lods[0].NumVerts == 0)
		{
			appPrintf("WARNING: combined skeletal export: skipping empty part %s\n", GetMeshLabel(&Src));
			continue;
		}
		if (Extra.bRigidBind)
		{
			SetError(OutError, "combined skeletal export: rigid binding is not supported yet");
			return false;
		}
		int PartIndex = Parts.AddDefaulted();
		FCombinedPart& Part = Parts[PartIndex];
		Part.Mesh = &Src;
		Part.SourceLod = &Src.Lods[0];
		if (!BuildCompatibleBoneMap(Base, Src, Part.BoneMap, OutError))
			return false;
	}

	// Material slot identity is pointer identity, including a shared null slot.
	TArray<UUnrealMaterial*> Materials;
	for (int p = 0; p < Parts.Num(); p++)
	{
		const CSkelMeshLod& SrcLod = *Parts[p].SourceLod;
		for (int s = 0; s < SrcLod.Sections.Num(); s++)
			AddMaterialSlot(Materials, SrcLod.Sections[s].Material);
	}

	int TotalVerts = 0;
	int MaxTexCoords = 1;
	bool bAnyColors = false;
	for (int p = 0; p < Parts.Num(); p++)
	{
		const CSkelMeshLod& SrcLod = *Parts[p].SourceLod;
		Parts[p].VertexOffset = TotalVerts;
		TotalVerts += SrcLod.NumVerts;
		if (SrcLod.NumTexCoords > MaxTexCoords) MaxTexCoords = SrcLod.NumTexCoords;
		if (SrcLod.VertexColors && SrcLod.NumVerts > 0) bAnyColors = true;
	}
	if (TotalVerts <= 0)
	{
		SetError(OutError, "combined skeletal export: combined mesh has no vertices");
		return false;
	}

	// Copy base metadata and skeleton/sockets.
	Out.OriginalMesh = Base.OriginalMesh;
	Out.Anim = Base.Anim;
	Out.MeshOrigin = Base.MeshOrigin;
	Out.MeshScale = Base.MeshScale;
	Out.RotOrigin = Base.RotOrigin;
	for (int i = 0; i < Base.RefSkeleton.Num(); i++)
	{
		CSkelMeshBone* B = new (Out.RefSkeleton) CSkelMeshBone;
		*B = Base.RefSkeleton[i];
	}
	for (int i = 0; i < Base.Sockets.Num(); i++)
		CopySocket(Out.Sockets, Base.Sockets[i]);
	for (int p = 1; p < Parts.Num(); p++)
	{
		const CSkeletalMesh& Src = *Parts[p].Mesh;
		for (int s = 0; s < Src.Sockets.Num(); s++)
		{
			if (!HasSocketName(Out.Sockets, *Src.Sockets[s].Name))
				CopySocket(Out.Sockets, Src.Sockets[s]);
		}
	}

	CSkelMeshLod* OutLod = new (Out.Lods) CSkelMeshLod;
	OutLod->NumTexCoords = MaxTexCoords;
	OutLod->HasNormals = Base.Lods[0].HasNormals;
	OutLod->HasTangents = Base.Lods[0].HasTangents;
	OutLod->AllocateVerts(TotalVerts);
	for (int uv = 0; uv < MaxTexCoords - 1; uv++)
	{
		if (OutLod->ExtraUV[uv])
			memset(OutLod->ExtraUV[uv], 0, sizeof(CMeshUVFloat) * TotalVerts);
	}
	if (bAnyColors)
	{
		OutLod->AllocateVertexColorBuffer();
		for (int i = 0; i < TotalVerts; i++)
			OutLod->VertexColors[i] = FColor(255, 255, 255, 255);
	}
	OutLod->RawInfluences = (CSkelMeshInfluence*)appMalloc(sizeof(CSkelMeshInfluence) * TotalVerts * MAX_MESH_INFLUENCES, 16);
	for (int i = 0; i < TotalVerts * MAX_MESH_INFLUENCES; i++)
	{
		OutLod->RawInfluences[i].Bone = -1;
		OutLod->RawInfluences[i].Weight = 0;
	}

	for (int p = 0; p < Parts.Num(); p++)
	{
		const CSkelMeshLod& SrcLod = *Parts[p].SourceLod;
		const TArray<int>& BoneMap = Parts[p].BoneMap;
		int Offset = Parts[p].VertexOffset;
		for (int i = 0; i < SrcLod.NumVerts; i++)
		{
			const CSkelMeshVertex& SV = SrcLod.Verts[i];
			CSkelMeshVertex& DV = OutLod->Verts[Offset + i];
			DV.Position = SV.Position;
			DV.Normal = SV.Normal;
			DV.Tangent = SV.Tangent;
			DV.UV = SV.UV;
			DV.PackedWeights = SV.PackedWeights;
			for (int j = 0; j < NUM_INFLUENCES; j++)
			{
				int Bone = SV.Bone[j];
				if (Bone >= 0)
				{
					if (Bone >= BoneMap.Num())
					{
						SetError(OutError, "combined skeletal export: vertex bone index %d out of range for %s", Bone, GetMeshLabel(Parts[p].Mesh));
						return false;
					}
					DV.Bone[j] = (int16)BoneMap[Bone];
				}
				else
				{
					DV.Bone[j] = -1;
				}
			}
			for (int uv = 1; uv < MaxTexCoords; uv++)
			{
				if (uv < SrcLod.NumTexCoords && SrcLod.ExtraUV[uv - 1])
					OutLod->ExtraUV[uv - 1][Offset + i] = SrcLod.ExtraUV[uv - 1][i];
			}
			if (OutLod->VertexColors && SrcLod.VertexColors)
				OutLod->VertexColors[Offset + i] = SrcLod.VertexColors[i];

			CSkelMeshInfluence* DRaw = OutLod->RawInfluences + (size_t)(Offset + i) * MAX_MESH_INFLUENCES;
			if (SrcLod.RawInfluences)
			{
				const CSkelMeshInfluence* SRaw = SrcLod.RawInfluences + (size_t)i * MAX_MESH_INFLUENCES;
				for (int j = 0; j < MAX_MESH_INFLUENCES; j++)
				{
					if (SRaw[j].Bone >= 0 && SRaw[j].Weight != 0)
					{
						if (SRaw[j].Bone >= BoneMap.Num())
						{
							SetError(OutError, "combined skeletal export: raw bone index %d out of range for %s", SRaw[j].Bone, GetMeshLabel(Parts[p].Mesh));
							return false;
						}
						DRaw[j].Bone = (int16)BoneMap[SRaw[j].Bone];
						DRaw[j].Weight = SRaw[j].Weight;
					}
				}
			}
			else
			{
				int DstSlot = 0;
				for (int j = 0; j < NUM_INFLUENCES && DstSlot < MAX_MESH_INFLUENCES; j++)
				{
					int Bone = SV.Bone[j];
					if (Bone < 0) break;
					uint8 Weight = (uint8)((SV.PackedWeights >> (j * 8)) & 0xFF);
					if (Weight == 0) continue;
					if (Bone >= BoneMap.Num())
					{
						SetError(OutError, "combined skeletal export: vertex bone index %d out of range for %s", Bone, GetMeshLabel(Parts[p].Mesh));
						return false;
					}
					DRaw[DstSlot].Bone = (int16)BoneMap[Bone];
					DRaw[DstSlot].Weight = Weight;
					DstSlot++;
				}
			}
		}
	}

	// Rebuild indices grouped by material slot, offset by each part's vertex base.
	TArray<FSlotFaces> SlotFaces;
	SlotFaces.AddDefaulted(Materials.Num());
	for (int p = 0; p < Parts.Num(); p++)
	{
		const CSkelMeshLod& SrcLod = *Parts[p].SourceLod;
		int Offset = Parts[p].VertexOffset;
		CIndexBuffer::IndexAccessor_t SrcAccessor = SrcLod.Indices.GetAccessor();
		for (int s = 0; s < SrcLod.Sections.Num(); s++)
		{
			const CMeshSection& Sec = SrcLod.Sections[s];
			int Slot = FindMaterialSlot(Materials, Sec.Material);
			if (Slot < 0) continue; // should not happen; slots were collected above
			if (Sec.NumFaces < 0 || Sec.FirstIndex < 0 || Sec.FirstIndex + Sec.NumFaces * 3 > SrcLod.Indices.Num())
			{
				SetError(OutError, "combined skeletal export: invalid section in %s", GetMeshLabel(Parts[p].Mesh));
				return false;
			}
			for (int f = 0; f < Sec.NumFaces * 3; f++)
			{
				int SrcIndex = SrcAccessor(Sec.FirstIndex + f);
				if (SrcIndex < 0 || SrcIndex >= SrcLod.NumVerts)
				{
					SetError(OutError, "combined skeletal export: vertex index out of range in %s", GetMeshLabel(Parts[p].Mesh));
					return false;
				}
				SlotFaces[Slot].Indices.Add((uint32)(SrcIndex + Offset));
			}
		}
	}
	bool bUse32 = TotalVerts > 65535;
	int OutputIndexCount = 0;
	for (int slot = 0; slot < Materials.Num(); slot++)
	{
		const TArray<uint32>& Faces = SlotFaces[slot].Indices;
		if (Faces.Num() == 0) continue;
		CMeshSection* Sec = new (OutLod->Sections) CMeshSection;
		Sec->Material = Materials[slot];
		Sec->FirstIndex = OutputIndexCount;
		Sec->NumFaces = Faces.Num() / 3;
		for (int i = 0; i < Faces.Num(); i++)
		{
			if (bUse32) OutLod->Indices.Indices32.Add(Faces[i]);
			else OutLod->Indices.Indices16.Add((uint16)Faces[i]);
		}
		OutputIndexCount += Faces.Num();
	}

	// Morph targets: remap vertex indices by part vertex offset and keep names unique.
	for (int p = 0; p < Parts.Num(); p++)
	{
		const CSkeletalMesh* Src = Parts[p].Mesh;
		for (int m = 0; m < Src->Morphs.Num(); m++)
		{
			const CMorphTarget* SMorph = Src->Morphs[m];
			if (!SMorph) continue;
			CMorphTarget* Dst = new CMorphTarget;
			Dst->Name = MakeUniqueMorphName(Out.Morphs, SMorph->Name, p);
			CMorphLod* DstLod = new (Dst->Lods) CMorphLod;
			if (SMorph->Lods.IsValidIndex(0))
			{
				const CMorphLod& SrcMorphLod = SMorph->Lods[0];
				for (int v = 0; v < SrcMorphLod.Vertices.Num(); v++)
				{
					const CMorphVertex& SV = SrcMorphLod.Vertices[v];
					CMorphVertex* DV = new (DstLod->Vertices) CMorphVertex;
					DV->VertexIndex = SV.VertexIndex + Parts[p].VertexOffset;
					DV->PositionDelta = SV.PositionDelta;
					DV->NormalDelta = SV.NormalDelta;
				}
			}
			Out.Morphs.Add(Dst);
		}
	}

	return true;
}
