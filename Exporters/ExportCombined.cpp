#include "Core.h"
#include "UnCore.h"
#include "UnObject.h"

#include "Mesh/SkeletalMesh.h"
#include "Mesh/StaticMesh.h"
#include "UnrealMaterial/UnMaterial.h"
#include "UnrealMesh/UnMathTools.h"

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

static const char* GetMeshLabel(const CStaticMesh* Mesh)
{
	if (Mesh && Mesh->OriginalMesh && Mesh->OriginalMesh->Name)
		return Mesh->OriginalMesh->Name;
	return "(unnamed)";
}

static bool IsFModelSkeletal(const UObject* Obj)
{
#if UNREAL4
	return Obj && Obj->IsA("SkeletalMesh4");
#else
	(void)Obj;
	return false;
#endif
}

static bool IsFModelStatic(const UObject* Obj)
{
#if UNREAL4
	return Obj && Obj->IsA("StaticMesh4");
#else
	(void)Obj;
	return false;
#endif
}

static float ClampUnit(float V)
{
	if (V < -1.0f) return -1.0f;
	if (V > 1.0f) return 1.0f;
	return V;
}

static uint8 EncodeFModelComponent(float V)
{
	float T = (ClampUnit(V) + 1.0f) * 127.5f;
	int I = (int)floorf(T + 0.5f);
	if (I < 0) I = 0;
	if (I > 255) I = 255;
	return (uint8)I;
}

static void DecodePackedNormal(const CPackedNormal& P, bool bFModel, CVec3& OutV, float& OutW)
{
	if (bFModel)
	{
		uint32 Data = P.Data ^ 0x80808080;
		OutV.Set((float)(Data & 0xFF) / 127.5f - 1.0f,
			(float)((Data >> 8) & 0xFF) / 127.5f - 1.0f,
			(float)((Data >> 16) & 0xFF) / 127.5f - 1.0f);
		OutW = (float)((Data >> 24) & 0xFF) / 127.5f - 1.0f;
	}
	else
	{
		Unpack(OutV, P);
		OutW = P.GetW();
	}
}

static void EncodePackedNormal(CPackedNormal& P, bool bFModel, const CVec3& V, float W)
{
	if (bFModel)
	{
		uint32 Data = (uint32)EncodeFModelComponent(V.X)
			| ((uint32)EncodeFModelComponent(V.Y) << 8)
			| ((uint32)EncodeFModelComponent(V.Z) << 16)
			| ((uint32)EncodeFModelComponent(W) << 24);
		P.Data = Data ^ 0x80808080;
	}
	else
	{
		CVec3 C;
		C.Set(ClampUnit(V.X), ClampUnit(V.Y), ClampUnit(V.Z));
		Pack(P, C);
		P.SetW(ClampUnit(W));
	}
}

// Check that every source bone can be mapped to an existing base bone with
// the same rest pose and parent chain. Bone table order may differ (siblings
// can be ordered differently) so parents are compared by name.
static bool TryBuildCompatibleBoneMap(const TArray<CSkelMeshBone>& OutSkeleton, const CSkeletalMesh& Src, TArray<int>& OutMap)
{
	OutMap.Empty();
	int NumSrcBones = Src.RefSkeleton.Num();
	OutMap.AddZeroed(NumSrcBones);
	for (int i = 0; i < NumSrcBones; i++)
	{
		const CSkelMeshBone& SB = Src.RefSkeleton[i];
		int OutIndex = FindBoneByName(OutSkeleton, *SB.Name);
		if (OutIndex < 0) return false;
		const CSkelMeshBone& OB = OutSkeleton[OutIndex];
		if (i == 0)
		{
			if (OutIndex != 0) return false;
		}
		else
		{
			int SrcParent = SB.ParentIndex;
			if (SrcParent < 0 || SrcParent >= i) return false;
			int MappedParent = OutMap[SrcParent];
			if (OB.ParentIndex != MappedParent) return false;
		}
		if (!NearlyEqualVec(SB.Position, OB.Position) || !NearlyEqualQuat(SB.Orientation, OB.Orientation))
			return false;
		OutMap[i] = OutIndex;
	}
	return true;
}

static FString MakeUniqueBoneName(const TArray<CSkelMeshBone>& Skeleton, int PrefixIndex, const char* SourceName)
{
	char Base[300];
	appSprintf(ARRAY_ARG(Base), "Part%d_%s", PrefixIndex, SourceName ? SourceName : "Bone");
	FString Candidate = Base;
	bool bUsed = false;
	for (int i = 0; i < Skeleton.Num(); i++)
	{
		if (!stricmp(*Skeleton[i].Name, *Candidate)) { bUsed = true; break; }
	}
	if (!bUsed) return Candidate;
	for (int Suffix = 2; Suffix < 1000; Suffix++)
	{
		char Buf[320];
		appSprintf(ARRAY_ARG(Buf), "%s_%d", Base, Suffix);
		Candidate = Buf;
		bUsed = false;
		for (int i = 0; i < Skeleton.Num(); i++)
		{
			if (!stricmp(*Skeleton[i].Name, *Candidate)) { bUsed = true; break; }
		}
		if (!bUsed) return Candidate;
	}
	return Candidate;
}

static bool AppendPrefixedSkeleton(TArray<CSkelMeshBone>& OutSkeleton, const CSkeletalMesh& Src, int PrefixIndex, TArray<int>& OutMap, FString* OutError)
{
	int NumSrcBones = Src.RefSkeleton.Num();
	OutMap.Empty();
	OutMap.AddZeroed(NumSrcBones);
	for (int i = 0; i < NumSrcBones; i++)
	{
		const CSkelMeshBone& SB = Src.RefSkeleton[i];
		FString Name = MakeUniqueBoneName(OutSkeleton, PrefixIndex, *SB.Name);
		int NewIndex = OutSkeleton.Num();
		CSkelMeshBone* NB = new (OutSkeleton) CSkelMeshBone;
		*NB = SB;
		NB->Name = *Name;
		int SrcParent = SB.ParentIndex;
		NB->ParentIndex = (i == 0 || SrcParent < 0 || SrcParent >= i) ? 0 : OutMap[SrcParent];
		if (i > 0 && (SrcParent < 0 || SrcParent >= i))
		{
			SetError(OutError, "combined skeletal export: invalid parent for bone '%s' of %s", *SB.Name, GetMeshLabel(&Src));
			return false;
		}
		OutMap[i] = NewIndex;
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
	const CSkeletalMesh* Skel;
	const CStaticMesh* Stat;
	bool bRigid;
	int RigidBoneIndex;
	int ExtraIndex;
	CCoords Transform;
	TArray<int> BoneMap;

	FCombinedPart()
	:	Skel(NULL)
	,	Stat(NULL)
	,	bRigid(false)
	,	RigidBoneIndex(0)
	,	ExtraIndex(0)
	{
		Transform = identCoords;
	}
};

static const CBaseMeshLod* GetPartLod(const FCombinedPart& Part, int Lod)
{
	if (Part.Skel)
		return Part.Skel->Lods.IsValidIndex(Lod) ? &Part.Skel->Lods[Lod] : NULL;
	if (Part.Stat)
		return Part.Stat->Lods.IsValidIndex(Lod) ? &Part.Stat->Lods[Lod] : NULL;
	return NULL;
}

static void CopyCommonVertex(CMeshVertex& Dst, const CMeshVertex& Src)
{
	Dst.Position = Src.Position;
	Dst.Normal = Src.Normal;
	Dst.Tangent = Src.Tangent;
	Dst.UV = Src.UV;
}

} // namespace

bool BuildCombinedSkeletalMesh(const CSkeletalMesh& Base, const TArray<FCombinedScenePart>& Extras, bool bExportLods, CSkeletalMesh& Out, FString* OutError)
{
	if (OutError) *OutError = "";
	if (Base.Lods.Num() == 0)
	{
		SetError(OutError, "combined skeletal export: base mesh has no LODs");
		return false;
	}

	// Start with base metadata/skeleton/sockets; extras may append prefixed bones.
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

	TArray<FCombinedPart> Parts;
	Parts.AddDefaulted();
	Parts[0].Skel = &Base;
	Parts[0].BoneMap.AddZeroed(Base.RefSkeleton.Num());
	for (int i = 0; i < Base.RefSkeleton.Num(); i++) Parts[0].BoneMap[i] = i;

	int MaxLod = bExportLods ? Base.Lods.Num() : 1;
	for (int i = 0; i < Extras.Num(); i++)
	{
		const FCombinedScenePart& Extra = Extras[i];
		if (!Extra.Skel && !Extra.Stat)
		{
			SetError(OutError, "combined skeletal export: invalid empty part");
			return false;
		}
		if (Extra.Skel && Extra.Skel->Lods.Num() == 0)
		{
			appPrintf("WARNING: combined skeletal export: skipping empty part %s\n", GetMeshLabel(Extra.Skel));
			continue;
		}
		if (Extra.Stat && Extra.Stat->Lods.Num() == 0)
		{
			appPrintf("WARNING: combined skeletal export: skipping empty part %s\n", GetMeshLabel(Extra.Stat));
			continue;
		}
		int PartIndex = Parts.AddDefaulted();
		FCombinedPart& Part = Parts[PartIndex];
		Part.ExtraIndex = i + 1;
		if (Extra.Stat)
		{
			Part.Stat = Extra.Stat;
			Part.bRigid = true;
			Part.RigidBoneIndex = Extra.bRigidBind ? Extra.RigidBoneIndex : 0;
			if (Extra.bRigidBind) Part.Transform = Extra.Transform;
			int NumLods = Extra.Stat->Lods.Num();
			if (bExportLods && NumLods > MaxLod) MaxLod = NumLods;
		}
		else
		{
			Part.Skel = Extra.Skel;
			if (Extra.bRigidBind)
			{
				Part.bRigid = true;
				Part.RigidBoneIndex = Extra.RigidBoneIndex;
				Part.Transform = Extra.Transform;
			}
			else
			{
				bool bPrefixed = false;
				if (!TryBuildCompatibleBoneMap(Out.RefSkeleton, *Extra.Skel, Part.BoneMap))
				{
					if (!AppendPrefixedSkeleton(Out.RefSkeleton, *Extra.Skel, i + 1, Part.BoneMap, OutError))
						return false;
					bPrefixed = true;
				}
				const CSkeletalMesh& Src = *Extra.Skel;
				for (int s = 0; s < Src.Sockets.Num(); s++)
				{
					if (HasSocketName(Out.Sockets, *Src.Sockets[s].Name)) continue;
					CSkelMeshSocket* NewSocket = new (Out.Sockets) CSkelMeshSocket;
					*NewSocket = Src.Sockets[s];
					if (bPrefixed)
					{
						int SrcBone = FindBoneByName(Src.RefSkeleton, *NewSocket->Bone);
						if (SrcBone >= 0 && SrcBone < Part.BoneMap.Num())
						{
							int Mapped = Part.BoneMap[SrcBone];
							if (Mapped >= 0 && Mapped < Out.RefSkeleton.Num())
								NewSocket->Bone = Out.RefSkeleton[Mapped].Name;
						}
					}
				}
			}
			int NumLods = Extra.Skel->Lods.Num();
			if (bExportLods && NumLods > MaxLod) MaxLod = NumLods;
		}
	}

	for (int p = 0; p < Parts.Num(); p++)
	{
		if (!Parts[p].bRigid) continue;
		if (Parts[p].RigidBoneIndex < 0 || Parts[p].RigidBoneIndex >= Out.RefSkeleton.Num())
		{
			SetError(OutError, "combined skeletal export: rigid bone index %d out of range", Parts[p].RigidBoneIndex);
			return false;
		}
	}

	// Collect material slots from all selected LODs of all parts.
	TArray<UUnrealMaterial*> Materials;
	for (int lod = 0; lod < MaxLod; lod++)
	{
		for (int p = 0; p < Parts.Num(); p++)
		{
			const CBaseMeshLod* Lod = GetPartLod(Parts[p], lod);
			if (!Lod) continue;
			for (int s = 0; s < Lod->Sections.Num(); s++)
				AddMaterialSlot(Materials, Lod->Sections[s].Material);
		}
	}

	const bool bBaseFModel = IsFModelSkeletal(Base.OriginalMesh);
	TArray<int> EmittedLods;
	TArray<int> PartLodOffsets; // flattened [emittedLod * Parts.Num() + part]

	for (int lod = 0; lod < MaxLod; lod++)
	{
		int TotalVerts = 0;
		int MaxTexCoords = 1;
		bool bAnyColors = false;
		bool bAnyPart = false;
		for (int p = 0; p < Parts.Num(); p++)
		{
			const CBaseMeshLod* Lod = GetPartLod(Parts[p], lod);
			if (!Lod || Lod->NumVerts <= 0) continue;
			bAnyPart = true;
			TotalVerts += Lod->NumVerts;
			if (Lod->NumTexCoords > MaxTexCoords) MaxTexCoords = Lod->NumTexCoords;
			if (Lod->VertexColors) bAnyColors = true;
		}
		if (!bAnyPart || TotalVerts <= 0) continue;

		CSkelMeshLod* OutLod = new (Out.Lods) CSkelMeshLod;
		OutLod->NumTexCoords = MaxTexCoords;
		const CBaseMeshLod* BaseLod = Base.Lods.IsValidIndex(lod) ? &Base.Lods[lod] : &Base.Lods[0];
		OutLod->HasNormals = BaseLod->HasNormals;
		OutLod->HasTangents = BaseLod->HasTangents;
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

		int VertexOffset = 0;
		for (int p = 0; p < Parts.Num(); p++)
		{
			const FCombinedPart& Part = Parts[p];
			const CBaseMeshLod* PartLod = GetPartLod(Part, lod);
			PartLodOffsets.Add(VertexOffset);
			if (!PartLod || PartLod->NumVerts <= 0) continue;
			const CSkelMeshLod* SrcSkelLod = Part.Skel ? (Part.Skel->Lods.IsValidIndex(lod) ? &Part.Skel->Lods[lod] : NULL) : NULL;
			const CStaticMeshLod* SrcStatLod = Part.Stat ? (Part.Stat->Lods.IsValidIndex(lod) ? &Part.Stat->Lods[lod] : NULL) : NULL;
			const bool bSrcFModel = Part.Skel ? IsFModelSkeletal(Part.Skel->OriginalMesh) : IsFModelStatic(Part.Stat->OriginalMesh);

			for (int i = 0; i < PartLod->NumVerts; i++)
			{
				const CMeshVertex* SV = NULL;
				const CSkelMeshVertex* SKS = NULL;
				if (SrcSkelLod)
				{
					SKS = &SrcSkelLod->Verts[i];
					SV = static_cast<const CMeshVertex*>(SKS);
				}
				else
				{
					SV = static_cast<const CMeshVertex*>(&SrcStatLod->Verts[i]);
				}
				CSkelMeshVertex& DV = OutLod->Verts[VertexOffset + i];
				DV.Position = SV->Position;
				DV.Normal = SV->Normal;
				DV.Tangent = SV->Tangent;
				DV.UV = SV->UV;
				if (Part.bRigid)
				{
					CVec3 SrcPos;
					SrcPos.Set(SV->Position[0], SV->Position[1], SV->Position[2]);
					CVec3 DstPos;
					Part.Transform.UnTransformPoint(SrcPos, DstPos);
					DV.Position.Set(DstPos.X, DstPos.Y, DstPos.Z, 0.0f);
					CVec3 N, T;
					float NW = 0.0f, TW = 0.0f;
					DecodePackedNormal(SV->Normal, bSrcFModel, N, NW);
					DecodePackedNormal(SV->Tangent, bSrcFModel, T, TW);
					CVec3 NOut, TOut;
					Part.Transform.axis.UnTransformVector(N, NOut);
					Part.Transform.axis.UnTransformVector(T, TOut);
					if (NOut.GetLengthSq() > 1e-12f) NOut.Normalize();
					if (TOut.GetLengthSq() > 1e-12f) TOut.Normalize();
					EncodePackedNormal(DV.Normal, bBaseFModel, NOut, NW);
					EncodePackedNormal(DV.Tangent, bBaseFModel, TOut, TW);
					DV.PackedWeights = 255;
					for (int j = 0; j < NUM_INFLUENCES; j++) DV.Bone[j] = -1;
					DV.Bone[0] = (int16)Part.RigidBoneIndex;
				}
				else if (SKS)
				{
					DV.PackedWeights = SKS->PackedWeights;
					for (int j = 0; j < NUM_INFLUENCES; j++)
					{
						int Bone = SKS->Bone[j];
						if (Bone >= 0)
						{
							if (Bone >= Part.BoneMap.Num())
							{
								SetError(OutError, "combined skeletal export: vertex bone index %d out of range for %s", Bone, GetMeshLabel(Part.Skel));
								return false;
							}
							DV.Bone[j] = (int16)Part.BoneMap[Bone];
						}
						else
						{
							DV.Bone[j] = -1;
						}
					}
				}

				for (int uv = 1; uv < MaxTexCoords; uv++)
				{
					if (uv < PartLod->NumTexCoords && PartLod->ExtraUV[uv - 1])
						OutLod->ExtraUV[uv - 1][VertexOffset + i] = PartLod->ExtraUV[uv - 1][i];
				}
				if (OutLod->VertexColors && PartLod->VertexColors)
					OutLod->VertexColors[VertexOffset + i] = PartLod->VertexColors[i];

				CSkelMeshInfluence* DRaw = OutLod->RawInfluences + (size_t)(VertexOffset + i) * MAX_MESH_INFLUENCES;
				if (Part.bRigid)
				{
					DRaw[0].Bone = (int16)Part.RigidBoneIndex;
					DRaw[0].Weight = 255;
				}
				else if (SKS)
				{
					if (SrcSkelLod->RawInfluences)
					{
						const CSkelMeshInfluence* SRaw = SrcSkelLod->RawInfluences + (size_t)i * MAX_MESH_INFLUENCES;
						for (int j = 0; j < MAX_MESH_INFLUENCES; j++)
						{
							if (SRaw[j].Bone >= 0 && SRaw[j].Weight != 0)
							{
								if (SRaw[j].Bone >= Part.BoneMap.Num())
								{
									SetError(OutError, "combined skeletal export: raw bone index %d out of range for %s", SRaw[j].Bone, GetMeshLabel(Part.Skel));
									return false;
								}
								DRaw[j].Bone = (int16)Part.BoneMap[SRaw[j].Bone];
								DRaw[j].Weight = SRaw[j].Weight;
							}
						}
					}
					else
					{
						int DstSlot = 0;
						for (int j = 0; j < NUM_INFLUENCES && DstSlot < MAX_MESH_INFLUENCES; j++)
						{
							int Bone = SKS->Bone[j];
							if (Bone < 0) break;
							uint8 Weight = (uint8)((SKS->PackedWeights >> (j * 8)) & 0xFF);
							if (Weight == 0) continue;
							if (Bone >= Part.BoneMap.Num())
							{
								SetError(OutError, "combined skeletal export: vertex bone index %d out of range for %s", Bone, GetMeshLabel(Part.Skel));
								return false;
							}
							DRaw[DstSlot].Bone = (int16)Part.BoneMap[Bone];
							DRaw[DstSlot].Weight = Weight;
							DstSlot++;
						}
					}
				}
			}
			VertexOffset += PartLod->NumVerts;
		}

		int OutputLodIndex = EmittedLods.Num();
		EmittedLods.Add(lod);

		TArray<FSlotFaces> SlotFaces;
		SlotFaces.AddDefaulted(Materials.Num());
		for (int p = 0; p < Parts.Num(); p++)
		{
			const FCombinedPart& Part = Parts[p];
			const CBaseMeshLod* PartLod = GetPartLod(Part, lod);
			if (!PartLod || PartLod->NumVerts <= 0) continue;
			int Offset = PartLodOffsets[OutputLodIndex * Parts.Num() + p];
			CIndexBuffer::IndexAccessor_t SrcAccessor = PartLod->Indices.GetAccessor();
			for (int s = 0; s < PartLod->Sections.Num(); s++)
			{
				const CMeshSection& Sec = PartLod->Sections[s];
				int Slot = FindMaterialSlot(Materials, Sec.Material);
				if (Slot < 0) continue;
				if (Sec.NumFaces < 0 || Sec.FirstIndex < 0 || Sec.FirstIndex + Sec.NumFaces * 3 > PartLod->Indices.Num())
				{
					SetError(OutError, "combined skeletal export: invalid section in %s", Part.Skel ? GetMeshLabel(Part.Skel) : GetMeshLabel(Part.Stat));
					return false;
				}
				for (int f = 0; f < Sec.NumFaces * 3; f++)
				{
					int SrcIndex = SrcAccessor(Sec.FirstIndex + f);
					if (SrcIndex < 0 || SrcIndex >= PartLod->NumVerts)
					{
						SetError(OutError, "combined skeletal export: vertex index out of range in %s", Part.Skel ? GetMeshLabel(Part.Skel) : GetMeshLabel(Part.Stat));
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
	}

	if (Out.Lods.Num() == 0)
	{
		SetError(OutError, "combined skeletal export: combined mesh has no vertices");
		return false;
	}

	// Morph targets: remap vertex indices per emitted LOD and keep names unique.
	for (int p = 0; p < Parts.Num(); p++)
	{
		const FCombinedPart& Part = Parts[p];
		if (Part.bRigid || !Part.Skel) continue;
		const CSkeletalMesh* Src = Part.Skel;
		for (int m = 0; m < Src->Morphs.Num(); m++)
		{
			const CMorphTarget* SMorph = Src->Morphs[m];
			if (!SMorph) continue;
			CMorphTarget* Dst = new CMorphTarget;
			Dst->Name = MakeUniqueMorphName(Out.Morphs, SMorph->Name, Part.ExtraIndex);
			for (int oi = 0; oi < EmittedLods.Num(); oi++)
			{
				CMorphLod* DstLod = new (Dst->Lods) CMorphLod;
				int SrcLod = EmittedLods[oi];
				if (SMorph->Lods.IsValidIndex(SrcLod))
				{
					const CMorphLod& SrcMorphLod = SMorph->Lods[SrcLod];
					int Offset = (oi * Parts.Num() + p < PartLodOffsets.Num()) ? PartLodOffsets[oi * Parts.Num() + p] : 0;
					for (int v = 0; v < SrcMorphLod.Vertices.Num(); v++)
					{
						const CMorphVertex& SV = SrcMorphLod.Vertices[v];
						CMorphVertex* DV = new (DstLod->Vertices) CMorphVertex;
						DV->VertexIndex = SV.VertexIndex + Offset;
						DV->PositionDelta = SV.PositionDelta;
						DV->NormalDelta = SV.NormalDelta;
					}
				}
			}
			Out.Morphs.Add(Dst);
		}
	}

	return true;
}

bool BuildCombinedStaticMesh(const CStaticMesh& Base, const TArray<FCombinedScenePart>& Extras, bool bExportLods, CStaticMesh& Out, FString* OutError)
{
	if (OutError) *OutError = "";
	if (Base.Lods.Num() == 0)
	{
		SetError(OutError, "combined static export: base mesh has no LODs");
		return false;
	}

	struct FStaticPart
	{
		const CStaticMesh* Stat;
		const CSkeletalMesh* Skel;
	};

	TArray<FStaticPart> Parts;
	FStaticPart BasePart;
	BasePart.Stat = &Base;
	BasePart.Skel = NULL;
	Parts.Add(BasePart);
	int MaxLod = bExportLods ? Base.Lods.Num() : 1;
	for (int i = 0; i < Extras.Num(); i++)
	{
		const FCombinedScenePart& Extra = Extras[i];
		if (!Extra.Skel && !Extra.Stat)
		{
			SetError(OutError, "combined static export: invalid empty part");
			return false;
		}
		int NumLods = 0;
		if (Extra.Stat)
		{
			NumLods = Extra.Stat->Lods.Num();
		}
		else if (Extra.Skel)
		{
			NumLods = Extra.Skel->Lods.Num();
		}
		if (NumLods == 0)
		{
			appPrintf("WARNING: combined static export: skipping empty part %s\n", Extra.Stat ? GetMeshLabel(Extra.Stat) : GetMeshLabel(Extra.Skel));
			continue;
		}
		FStaticPart Part;
		Part.Stat = Extra.Stat;
		Part.Skel = Extra.Skel;
		Parts.Add(Part);
		if (bExportLods && NumLods > MaxLod) MaxLod = NumLods;
	}

	auto GetStaticLod = [&Parts](int PartIndex, int Lod) -> const CBaseMeshLod*
	{
		if (PartIndex < 0 || PartIndex >= Parts.Num()) return NULL;
		const FStaticPart& Part = Parts[PartIndex];
		if (Part.Stat) return Part.Stat->Lods.IsValidIndex(Lod) ? &Part.Stat->Lods[Lod] : NULL;
		if (Part.Skel) return Part.Skel->Lods.IsValidIndex(Lod) ? &Part.Skel->Lods[Lod] : NULL;
		return NULL;
	};

	TArray<UUnrealMaterial*> Materials;
	for (int lod = 0; lod < MaxLod; lod++)
	{
		for (int p = 0; p < Parts.Num(); p++)
		{
			const CBaseMeshLod* Lod = GetStaticLod(p, lod);
			if (!Lod) continue;
			for (int s = 0; s < Lod->Sections.Num(); s++)
				AddMaterialSlot(Materials, Lod->Sections[s].Material);
		}
	}

	Out.OriginalMesh = Base.OriginalMesh;
	for (int lod = 0; lod < MaxLod; lod++)
	{
		int TotalVerts = 0;
		int MaxTexCoords = 1;
		bool bAnyColors = false;
		bool bAnyPart = false;
		for (int p = 0; p < Parts.Num(); p++)
		{
			const CBaseMeshLod* Lod = GetStaticLod(p, lod);
			if (!Lod || Lod->NumVerts <= 0) continue;
			bAnyPart = true;
			TotalVerts += Lod->NumVerts;
			if (Lod->NumTexCoords > MaxTexCoords) MaxTexCoords = Lod->NumTexCoords;
			if (Lod->VertexColors) bAnyColors = true;
		}
		if (!bAnyPart || TotalVerts <= 0) continue;

		CStaticMeshLod* OutLod = new (Out.Lods) CStaticMeshLod;
		OutLod->NumTexCoords = MaxTexCoords;
		const CBaseMeshLod* BaseLod = Base.Lods.IsValidIndex(lod) ? &Base.Lods[lod] : &Base.Lods[0];
		OutLod->HasNormals = BaseLod->HasNormals;
		OutLod->HasTangents = BaseLod->HasTangents;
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

		int VertexOffset = 0;
		TArray<int> PartOffsets;
		for (int p = 0; p < Parts.Num(); p++)
		{
			const FStaticPart& Part = Parts[p];
			const CBaseMeshLod* PartLod = GetStaticLod(p, lod);
			PartOffsets.Add(VertexOffset);
			if (!PartLod || PartLod->NumVerts <= 0) continue;
			const CStaticMeshLod* StatLod = Part.Stat ? (Part.Stat->Lods.IsValidIndex(lod) ? &Part.Stat->Lods[lod] : NULL) : NULL;
			const CSkelMeshLod* SkelLod = Part.Skel ? (Part.Skel->Lods.IsValidIndex(lod) ? &Part.Skel->Lods[lod] : NULL) : NULL;
			for (int i = 0; i < PartLod->NumVerts; i++)
			{
				const CMeshVertex* SV = NULL;
				if (StatLod) SV = static_cast<const CMeshVertex*>(&StatLod->Verts[i]);
				else SV = static_cast<const CMeshVertex*>(&SkelLod->Verts[i]);
				CStaticMeshVertex& DV = OutLod->Verts[VertexOffset + i];
				CopyCommonVertex(DV, *SV);
				for (int uv = 1; uv < MaxTexCoords; uv++)
				{
					if (uv < PartLod->NumTexCoords && PartLod->ExtraUV[uv - 1])
						OutLod->ExtraUV[uv - 1][VertexOffset + i] = PartLod->ExtraUV[uv - 1][i];
				}
				if (OutLod->VertexColors && PartLod->VertexColors)
					OutLod->VertexColors[VertexOffset + i] = PartLod->VertexColors[i];
			}
			VertexOffset += PartLod->NumVerts;
		}

		TArray<FSlotFaces> SlotFaces;
		SlotFaces.AddDefaulted(Materials.Num());
		for (int p = 0; p < Parts.Num(); p++)
		{
			const CBaseMeshLod* PartLod = GetStaticLod(p, lod);
			if (!PartLod || PartLod->NumVerts <= 0) continue;
			int Offset = PartOffsets[p];
			CIndexBuffer::IndexAccessor_t SrcAccessor = PartLod->Indices.GetAccessor();
			for (int s = 0; s < PartLod->Sections.Num(); s++)
			{
				const CMeshSection& Sec = PartLod->Sections[s];
				int Slot = FindMaterialSlot(Materials, Sec.Material);
				if (Slot < 0) continue;
				if (Sec.NumFaces < 0 || Sec.FirstIndex < 0 || Sec.FirstIndex + Sec.NumFaces * 3 > PartLod->Indices.Num())
				{
					SetError(OutError, "combined static export: invalid section in %s", Parts[p].Stat ? GetMeshLabel(Parts[p].Stat) : GetMeshLabel(Parts[p].Skel));
					return false;
				}
				for (int f = 0; f < Sec.NumFaces * 3; f++)
				{
					int SrcIndex = SrcAccessor(Sec.FirstIndex + f);
					if (SrcIndex < 0 || SrcIndex >= PartLod->NumVerts)
					{
						SetError(OutError, "combined static export: vertex index out of range in %s", Parts[p].Stat ? GetMeshLabel(Parts[p].Stat) : GetMeshLabel(Parts[p].Skel));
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
	}

	if (Out.Lods.Num() == 0)
	{
		SetError(OutError, "combined static export: combined mesh has no vertices");
		return false;
	}
	return true;
}

FCombinedAttachment::FCombinedAttachment()
:	bAttached(false)
,	SocketOrBoneName("")
,	SocketIndex(-1)
,	BoneIndex(-1)
{
	OffsetPos.Zero();
	OffsetRot.Zero();
}

FRestAttachmentResult::FRestAttachmentResult()
:	bResolved(false)
,	bIdentity(true)
,	TargetBone(0)
{
	Transform = identCoords;
}

namespace
{

static CCoords MakeRotationZ(float Degrees)
{
	float Angle = Degrees * 3.14159265358979323846f / 180.0f;
	float C = cosf(Angle);
	float S = sinf(Angle);
	CCoords R = identCoords;
	R.axis[0].Set(C, S, 0.0f);
	R.axis[1].Set(-S, C, 0.0f);
	R.axis[2].Set(0.0f, 0.0f, 1.0f);
	return R;
}

static CCoords MakeRotationX(float Degrees)
{
	float Angle = Degrees * 3.14159265358979323846f / 180.0f;
	float C = cosf(Angle);
	float S = sinf(Angle);
	CCoords R = identCoords;
	R.axis[0].Set(1.0f, 0.0f, 0.0f);
	R.axis[1].Set(0.0f, C, S);
	R.axis[2].Set(0.0f, -S, C);
	return R;
}

static CCoords MakeRotationY(float Degrees)
{
	float Angle = Degrees * 3.14159265358979323846f / 180.0f;
	float C = cosf(Angle);
	float S = sinf(Angle);
	CCoords R = identCoords;
	R.axis[0].Set(C, 0.0f, -S);
	R.axis[1].Set(0.0f, 1.0f, 0.0f);
	R.axis[2].Set(S, 0.0f, C);
	return R;
}

static void ComposeCoords(CCoords& Current, const CCoords& Next)
{
	CCoords Result;
	Current.UnTransformCoords(Next, Result);
	Current = Result;
}

static bool IsIdentityCoords(const CCoords& C)
{
	if (fabsf(C.origin.X) > 1e-6f || fabsf(C.origin.Y) > 1e-6f || fabsf(C.origin.Z) > 1e-6f)
		return false;
	for (int i = 0; i < 3; i++)
	{
		for (int j = 0; j < 3; j++)
		{
			float Expected = (i == j) ? 1.0f : 0.0f;
			if (fabsf(C.axis[i].v[j] - Expected) > 1e-5f) return false;
		}
	}
	return true;
}

} // namespace

void ComputeRestBoneCoords(const CSkeletalMesh& Mesh, TArray<CCoords>& OutCoords)
{
	OutCoords.Empty();
	int NumBones = Mesh.RefSkeleton.Num();
	if (NumBones <= 0) return;
	OutCoords.AddDefaulted(NumBones);

	// Match CSkelMeshInstance::SetMesh's BaseTransformScaled.
	CCoords BaseTransform = identCoords;
	RotatorToAxis(Mesh.RotOrigin, BaseTransform.axis);
	BaseTransform.axis[0].Scale(Mesh.MeshScale[0]);
	BaseTransform.axis[1].Scale(Mesh.MeshScale[1]);
	BaseTransform.axis[2].Scale(Mesh.MeshScale[2]);
	CVec3 Tmp;
	VectorNegate(Mesh.MeshOrigin, Tmp);
	BaseTransform.axis.UnTransformVector(Tmp, BaseTransform.origin);

	for (int i = 0; i < NumBones; i++)
	{
		const CSkelMeshBone& B = Mesh.RefSkeleton[i];
		CCoords Local = identCoords;
		Local.origin = B.Position;
		CQuat Q = B.Orientation;
		if (i == 0) Q.Conjugate();
		Q.ToAxis(Local.axis);
		if (i == 0)
		{
			BaseTransform.UnTransformCoords(Local, OutCoords[i]);
		}
		else
		{
			int Parent = B.ParentIndex;
			if (Parent < 0 || Parent >= i) Parent = 0;
			OutCoords[Parent].UnTransformCoords(Local, OutCoords[i]);
		}
	}
}

FRestAttachmentResult ComputeRestAttachment(const CSkeletalMesh& ParentMesh, const FCombinedAttachment& Att)
{
	FRestAttachmentResult Result;
	Result.Transform = identCoords;
	Result.TargetBone = 0;
	Result.bIdentity = true;
	if (!Att.bAttached)
	{
		Result.bResolved = true;
		return Result;
	}

	const char* AttachmentName = Att.SocketOrBoneName ? Att.SocketOrBoneName : "";
	CCoords AttachmentCoords = identCoords;
	int TargetBone = 0;
	if (!stricmp(AttachmentName, "(Skeleton)"))
	{
		TargetBone = 0;
		AttachmentCoords = identCoords;
	}
	else
	{
		TArray<CCoords> BoneCoords;
		ComputeRestBoneCoords(ParentMesh, BoneCoords);
		const CSkelMeshSocket* Socket = NULL;
		if (Att.SocketIndex >= 0 && Att.SocketIndex < ParentMesh.Sockets.Num())
		{
			Socket = &ParentMesh.Sockets[Att.SocketIndex];
		}
		else if (AttachmentName[0])
		{
			for (int i = 0; i < ParentMesh.Sockets.Num(); i++)
			{
				if (!stricmp(*ParentMesh.Sockets[i].Name, AttachmentName))
				{
					Socket = &ParentMesh.Sockets[i];
					break;
				}
			}
		}
		if (Socket)
		{
			int Bone = FindBoneByName(ParentMesh.RefSkeleton, *Socket->Bone);
			if (Bone < 0 || Bone >= BoneCoords.Num())
			{
				Result.bResolved = false;
				Result.bIdentity = true;
				Result.TargetBone = 0;
				Result.Transform = identCoords;
				return Result;
			}
			TargetBone = Bone;
			BoneCoords[Bone].UnTransformCoords(Socket->Transform, AttachmentCoords);
		}
		else
		{
			int Bone = -1;
			if (Att.BoneIndex >= 0 && Att.BoneIndex < ParentMesh.RefSkeleton.Num())
			{
				Bone = Att.BoneIndex;
			}
			else if (AttachmentName[0])
			{
				Bone = FindBoneByName(ParentMesh.RefSkeleton, AttachmentName);
			}
			if (Bone < 0 || Bone >= BoneCoords.Num())
			{
				Result.bResolved = false;
				Result.bIdentity = true;
				Result.TargetBone = 0;
				Result.Transform = identCoords;
				return Result;
			}
			TargetBone = Bone;
			AttachmentCoords = BoneCoords[Bone];
		}
	}

	// Renderer order: socket * Rz(OffsetRot[2]) * Rx(OffsetRot[0]) * Ry(OffsetRot[1]) * T(OffsetPos).
	if (Att.OffsetRot[2] != 0.0f) ComposeCoords(AttachmentCoords, MakeRotationZ(Att.OffsetRot[2]));
	if (Att.OffsetRot[0] != 0.0f) ComposeCoords(AttachmentCoords, MakeRotationX(Att.OffsetRot[0]));
	if (Att.OffsetRot[1] != 0.0f) ComposeCoords(AttachmentCoords, MakeRotationY(Att.OffsetRot[1]));
	if (Att.OffsetPos[0] != 0.0f || Att.OffsetPos[1] != 0.0f || Att.OffsetPos[2] != 0.0f)
	{
		CCoords Translation = identCoords;
		Translation.origin = Att.OffsetPos;
		ComposeCoords(AttachmentCoords, Translation);
	}

	Result.bResolved = true;
	Result.TargetBone = TargetBone;
	Result.Transform = AttachmentCoords;
	Result.bIdentity = IsIdentityCoords(AttachmentCoords);
	return Result;
}
