#include "Core.h"
#include "UnCore.h"
#include "UnObject.h"
#include "Mesh/StaticMesh.h"
#include "Mesh/SkeletalMesh.h"
#include "../Exporters/Exporters.h"
#include "../Exporters/ExportCombined.h"

#include <string.h>

#include "TestHarness.h"

static CVec3 V3(float x, float y, float z)
{
	CVec3 v;
	v.Set(x, y, z);
	return v;
}

static void SetBone(CSkelMeshBone& Bone, const char* Name, int ParentIndex, const CVec3& Pos, const CQuat& Orient)
{
	Bone.Name = Name;
	Bone.ParentIndex = ParentIndex;
	Bone.Position = Pos;
	Bone.Orientation = Orient;
}

static void AddBone(CSkeletalMesh& Mesh, const char* Name, int ParentIndex, const CVec3& Pos, const CQuat& Orient)
{
	CSkelMeshBone* Bone = new (Mesh.RefSkeleton) CSkelMeshBone;
	SetBone(*Bone, Name, ParentIndex, Pos, Orient);
}

static void InitRawInfluences(CSkelMeshLod& Lod)
{
	Lod.RawInfluences = (CSkelMeshInfluence*)appMalloc(sizeof(CSkelMeshInfluence) * Lod.NumVerts * MAX_MESH_INFLUENCES, 16);
	for (int i = 0; i < Lod.NumVerts * MAX_MESH_INFLUENCES; i++)
	{
		Lod.RawInfluences[i].Bone = -1;
		Lod.RawInfluences[i].Weight = 0;
	}
}

static void SetRaw(CSkelMeshLod& Lod, int Vert, int Slot, int Bone, int Weight)
{
	CSkelMeshInfluence& Inf = Lod.RawInfluences[Vert * MAX_MESH_INFLUENCES + Slot];
	Inf.Bone = (int16)Bone;
	Inf.Weight = (uint8)Weight;
}

static void PackCommonVertex(CMeshVertex& V, const CVec3& Pos, const CVec3& Normal, const CVec3& Tangent)
{
	memset(&V, 0, sizeof(V));
	V.Position.Set(Pos.X, Pos.Y, Pos.Z, 0.0f);
	Pack(V.Normal, Normal);
	Pack(V.Tangent, Tangent);
}

static void PackVertex(CSkelMeshVertex& V, const CVec3& Pos, const CVec3& Normal, const CVec3& Tangent)
{
	PackCommonVertex(V, Pos, Normal, Tangent);
	V.Bone[0] = -1;
	V.Bone[1] = -1;
	V.Bone[2] = -1;
	V.Bone[3] = -1;
}

static void SetupBaseSkeleton(CSkeletalMesh& Mesh)
{
	CQuat Id; Id.Set(0, 0, 0, 1);
	AddBone(Mesh, "Root", -1, V3(0, 0, 0), Id);
	AddBone(Mesh, "Spine", 0, V3(0, 0, 10), Id);
	AddBone(Mesh, "Arm", 0, V3(0, 5, 10), Id);
}

static void BuildBaseSharedMesh(CSkeletalMesh& Mesh, UUnrealMaterial* Material = (UUnrealMaterial*)0x100)
{
	Mesh.MeshOrigin.Set(1, 2, 3);
	Mesh.MeshScale.Set(1, 1, 1);
	Mesh.RotOrigin.Set(0, 0, 0);
	Mesh.Anim = (const CAnimSet*)0x1234;
	SetupBaseSkeleton(Mesh);

	CSkelMeshLod* Lod = new (Mesh.Lods) CSkelMeshLod;
	Lod->NumTexCoords = 1;
	Lod->AllocateVerts(3);
	PackVertex(Lod->Verts[0], V3(0, 0, 0), V3(0, 0, 1), V3(1, 0, 0));
	PackVertex(Lod->Verts[1], V3(1, 0, 0), V3(0, 0, 1), V3(1, 0, 0));
	PackVertex(Lod->Verts[2], V3(0, 1, 0), V3(0, 0, 1), V3(1, 0, 0));
	Lod->Verts[0].UV.U = 0; Lod->Verts[0].UV.V = 0;
	Lod->Verts[1].UV.U = 1; Lod->Verts[1].UV.V = 0;
	Lod->Verts[2].UV.U = 0; Lod->Verts[2].UV.V = 1;
	Lod->Verts[0].Bone[0] = 0; Lod->Verts[0].PackedWeights = 255;
	Lod->Verts[1].Bone[0] = 1; Lod->Verts[1].Bone[1] = 0; Lod->Verts[1].PackedWeights = 0x00007F80u;
	Lod->Verts[2].Bone[0] = 2; Lod->Verts[2].PackedWeights = 255;
	InitRawInfluences(*Lod);
	SetRaw(*Lod, 0, 0, 0, 255);
	SetRaw(*Lod, 1, 0, 1, 128); SetRaw(*Lod, 1, 1, 0, 127);
	SetRaw(*Lod, 2, 0, 2, 255);
	Lod->Indices.Indices16.Add(0); Lod->Indices.Indices16.Add(1); Lod->Indices.Indices16.Add(2);
	CMeshSection* Sec = new (Lod->Sections) CMeshSection;
	Sec->Material = Material;
	Sec->FirstIndex = 0;
	Sec->NumFaces = 1;

	CSkelMeshSocket* Socket = new (Mesh.Sockets) CSkelMeshSocket;
	Socket->Name = "Hand";
	Socket->Bone = "Spine";
	Socket->Transform = identCoords;
}

static void BuildExtraSharedMesh(CSkeletalMesh& Mesh, UUnrealMaterial* Material)
{
	Mesh.MeshOrigin.Set(0, 0, 0);
	Mesh.MeshScale.Set(1, 1, 1);
	CQuat Id; Id.Set(0, 0, 0, 1);
	AddBone(Mesh, "Root", -1, V3(0, 0, 0), Id);
	AddBone(Mesh, "Arm", 0, V3(0, 5, 10), Id);
	AddBone(Mesh, "Spine", 0, V3(0, 0, 10), Id);

	CSkelMeshLod* Lod = new (Mesh.Lods) CSkelMeshLod;
	Lod->NumTexCoords = 2;
	Lod->AllocateVerts(3);
	PackVertex(Lod->Verts[0], V3(10, 0, 0), V3(0, 0, 1), V3(1, 0, 0));
	PackVertex(Lod->Verts[1], V3(11, 0, 0), V3(0, 0, 1), V3(1, 0, 0));
	PackVertex(Lod->Verts[2], V3(10, 1, 0), V3(0, 0, 1), V3(1, 0, 0));
	Lod->Verts[0].UV.U = 0.1f; Lod->Verts[0].UV.V = 0.2f;
	Lod->Verts[1].UV.U = 0.3f; Lod->Verts[1].UV.V = 0.4f;
	Lod->Verts[2].UV.U = 0.5f; Lod->Verts[2].UV.V = 0.6f;
	Lod->ExtraUV[0][0].U = 0.7f; Lod->ExtraUV[0][0].V = 0.8f;
	Lod->ExtraUV[0][1].U = 0.9f; Lod->ExtraUV[0][1].V = 1.0f;
	Lod->ExtraUV[0][2].U = 1.1f; Lod->ExtraUV[0][2].V = 1.2f;
	Lod->AllocateVertexColorBuffer();
	Lod->VertexColors[0] = FColor(1, 2, 3, 4);
	Lod->VertexColors[1] = FColor(5, 6, 7, 8);
	Lod->VertexColors[2] = FColor(9, 10, 11, 12);
	// Source sibling order: Root=0, Arm=1, Spine=2. Weight Spine/Arm/Root.
	Lod->Verts[0].Bone[0] = 2; Lod->Verts[0].PackedWeights = 255;
	Lod->Verts[1].Bone[0] = 1; Lod->Verts[1].Bone[1] = 0; Lod->Verts[1].PackedWeights = 0x00007F80u;
	Lod->Verts[2].Bone[0] = 2; Lod->Verts[2].PackedWeights = 255;
	InitRawInfluences(*Lod);
	// Vertex 0 has five raw influences, mapped by bone name later.
	SetRaw(*Lod, 0, 0, 2, 100);
	SetRaw(*Lod, 0, 1, 0, 50);
	SetRaw(*Lod, 0, 2, 2, 30);
	SetRaw(*Lod, 0, 3, 0, 20);
	SetRaw(*Lod, 0, 4, 2, 10);
	SetRaw(*Lod, 1, 0, 1, 128); SetRaw(*Lod, 1, 1, 0, 127);
	SetRaw(*Lod, 2, 0, 2, 255);
	Lod->Indices.Indices16.Add(0); Lod->Indices.Indices16.Add(1); Lod->Indices.Indices16.Add(2);
	CMeshSection* Sec = new (Lod->Sections) CMeshSection;
	Sec->Material = Material;
	Sec->FirstIndex = 0;
	Sec->NumFaces = 1;

	CMorphTarget* Morph = new CMorphTarget;
	Morph->Name = "Blink";
	CMorphLod* MorphLod = new (Morph->Lods) CMorphLod;
	CMorphVertex* MV = new (MorphLod->Vertices) CMorphVertex;
	MV->VertexIndex = 2;
	MV->PositionDelta.Set(0, 0, 1);
	MV->NormalDelta.Set(0, 0, 1);
	Mesh.Morphs.Add(Morph);

	CSkelMeshSocket* Socket = new (Mesh.Sockets) CSkelMeshSocket;
	Socket->Name = "Cape";
	Socket->Bone = "Spine";
	Socket->Transform = identCoords;
}

static void TestCombinedSharedSkeleton()
{
	CSkeletalMesh Base(NULL);
	BuildBaseSharedMesh(Base);
	CSkeletalMesh Extra(NULL);
	BuildExtraSharedMesh(Extra, (UUnrealMaterial*)0x200);

	TArray<FCombinedScenePart> Extras;
	FCombinedScenePart Part;
	Part.Skel = &Extra;
	Extras.Add(Part);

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
	CHECK(L.ExtraUV[0] != NULL);
	CHECK(L.ExtraUV[0][0].U == 0.0f && L.ExtraUV[0][0].V == 0.0f);
	CHECK(L.ExtraUV[0][3].U == 0.7f && L.ExtraUV[0][3].V == 0.8f);
	CHECK(L.VertexColors != NULL);
	CHECK_INT(L.VertexColors[0].R, 255); CHECK_INT(L.VertexColors[0].G, 255);
	CHECK_INT(L.VertexColors[0].B, 255); CHECK_INT(L.VertexColors[0].A, 255);
	CHECK_INT(L.VertexColors[3].R, 1); CHECK_INT(L.VertexColors[3].G, 2);
	CHECK_INT(L.VertexColors[3].B, 3); CHECK_INT(L.VertexColors[3].A, 4);
	CHECK_INT(Out.Morphs.Num(), 1);
	CHECK_STR(*Out.Morphs[0]->Name, "Blink");
	CHECK_INT(Out.Morphs[0]->Lods[0].Vertices.Num(), 1);
	CHECK_INT(Out.Morphs[0]->Lods[0].Vertices[0].VertexIndex, 5);
	CHECK_INT(Out.Sockets.Num(), 2);
	CHECK_STR(*Out.Sockets[0].Name, "Hand");
	CHECK_STR(*Out.Sockets[1].Name, "Cape");
	CHECK(Out.Anim == (const CAnimSet*)0x1234);
	CHECK(Out.MeshOrigin.X == 1.0f && Out.MeshOrigin.Y == 2.0f && Out.MeshOrigin.Z == 3.0f);
}

static void TestCombinedMaterialDedupe()
{
	CSkeletalMesh Base(NULL);
	BuildBaseSharedMesh(Base);
	CSkeletalMesh Extra(NULL);
	BuildExtraSharedMesh(Extra, (UUnrealMaterial*)0x100);

	TArray<FCombinedScenePart> Extras;
	FCombinedScenePart Part;
	Part.Skel = &Extra;
	Extras.Add(Part);

	CSkeletalMesh Out(NULL);
	FString Err;
	CHECK(BuildCombinedSkeletalMesh(Base, Extras, false, Out, &Err));
	CHECK(Err.IsEmpty());
	const CSkelMeshLod& L = Out.Lods[0];
	CHECK_INT(L.Sections.Num(), 1);
	CHECK_INT(L.Sections[0].NumFaces, 2);
	CHECK_INT(L.Indices.Num(), 6);
	CIndexBuffer::IndexAccessor_t Accessor = L.Indices.GetAccessor();
	for (int i = 0; i < 6; i++) CHECK_INT(Accessor(i), i);
}

static void TestCombinedUEModel()
{
	CSkeletalMesh Base(NULL);
	BuildBaseSharedMesh(Base, NULL);
	CSkeletalMesh Extra(NULL);
	BuildExtraSharedMesh(Extra, NULL);

	TArray<FCombinedScenePart> Extras;
	FCombinedScenePart Part;
	Part.Skel = &Extra;
	Extras.Add(Part);

	CSkeletalMesh Out(NULL);
	FString Err;
	CHECK(BuildCombinedSkeletalMesh(Base, Extras, false, Out, &Err));
	CHECK(Err.IsEmpty());
	TArray<byte> UEModel;
	CHECK(BuildSkeletalMeshUEModelData("Combined", "/Game/Test/Combined", &Out, false, UEModel));
	CHECK(UEModel.Num() > 8);
	CHECK(memcmp(UEModel.GetData(), "UEFORMAT", 8) == 0);
}


static void BuildTask2Base(CSkeletalMesh& Mesh)
{
	Mesh.Anim = NULL;
	CQuat Id; Id.Set(0, 0, 0, 1);
	AddBone(Mesh, "Root", -1, V3(0, 0, 0), Id);
	AddBone(Mesh, "Spine", 0, V3(0, 0, 10), Id);
	CSkelMeshLod* Lod = new (Mesh.Lods) CSkelMeshLod;
	Lod->NumTexCoords = 1;
	Lod->AllocateVerts(3);
	PackVertex(Lod->Verts[0], V3(0, 0, 0), V3(0, 0, 1), V3(1, 0, 0));
	PackVertex(Lod->Verts[1], V3(1, 0, 0), V3(0, 0, 1), V3(1, 0, 0));
	PackVertex(Lod->Verts[2], V3(0, 1, 0), V3(0, 0, 1), V3(1, 0, 0));
	Lod->Verts[0].Bone[0] = 0; Lod->Verts[0].PackedWeights = 255;
	Lod->Verts[1].Bone[0] = 1; Lod->Verts[1].PackedWeights = 255;
	Lod->Verts[2].Bone[0] = 0; Lod->Verts[2].PackedWeights = 255;
	Lod->Indices.Indices16.Add(0); Lod->Indices.Indices16.Add(1); Lod->Indices.Indices16.Add(2);
	CMeshSection* Sec = new (Lod->Sections) CMeshSection;
	Sec->Material = (UUnrealMaterial*)0x100;
	Sec->FirstIndex = 0;
	Sec->NumFaces = 1;
}

static void BuildSimpleSkeletal(CSkeletalMesh& Mesh, const char* RootName, const char* BoneName, float BoneX, UUnrealMaterial* Material)
{
	Mesh.Anim = NULL;
	CQuat Id; Id.Set(0, 0, 0, 1);
	AddBone(Mesh, RootName, -1, V3(0, 0, 0), Id);
	AddBone(Mesh, BoneName, 0, V3(BoneX, 0, 0), Id);
	CSkelMeshLod* Lod = new (Mesh.Lods) CSkelMeshLod;
	Lod->NumTexCoords = 1;
	Lod->AllocateVerts(3);
	PackVertex(Lod->Verts[0], V3(0, 0, 0), V3(0, 0, 1), V3(1, 0, 0));
	PackVertex(Lod->Verts[1], V3(1, 0, 0), V3(0, 0, 1), V3(1, 0, 0));
	PackVertex(Lod->Verts[2], V3(0, 1, 0), V3(0, 0, 1), V3(1, 0, 0));
	Lod->Verts[0].Bone[0] = 1; Lod->Verts[0].PackedWeights = 255;
	Lod->Verts[1].Bone[0] = 0; Lod->Verts[1].PackedWeights = 255;
	Lod->Verts[2].Bone[0] = 0; Lod->Verts[2].PackedWeights = 255;
	InitRawInfluences(*Lod);
	SetRaw(*Lod, 0, 0, 1, 255);
	SetRaw(*Lod, 1, 0, 0, 255);
	SetRaw(*Lod, 2, 0, 0, 255);
	Lod->Indices.Indices16.Add(0); Lod->Indices.Indices16.Add(1); Lod->Indices.Indices16.Add(2);
	CMeshSection* Sec = new (Lod->Sections) CMeshSection;
	Sec->Material = Material;
	Sec->FirstIndex = 0;
	Sec->NumFaces = 1;
	CSkelMeshSocket* Socket = new (Mesh.Sockets) CSkelMeshSocket;
	Socket->Name = "Tip";
	Socket->Bone = "OwnBone";
	Socket->Transform = identCoords;
}

static void BuildRigidStatic(CStaticMesh& Mesh)
{
	CStaticMeshLod* Lod = new (Mesh.Lods) CStaticMeshLod;
	Lod->NumTexCoords = 1;
	Lod->AllocateVerts(3);
	PackCommonVertex(Lod->Verts[0], V3(1, 0, 0), V3(1, 0, 0), V3(0, 1, 0));
	PackCommonVertex(Lod->Verts[1], V3(2, 0, 0), V3(1, 0, 0), V3(0, 1, 0));
	PackCommonVertex(Lod->Verts[2], V3(1, 1, 0), V3(1, 0, 0), V3(0, 1, 0));
	Lod->Indices.Indices16.Add(0); Lod->Indices.Indices16.Add(1); Lod->Indices.Indices16.Add(2);
	CMeshSection* Sec = new (Lod->Sections) CMeshSection;
	Sec->Material = (UUnrealMaterial*)0x300;
	Sec->FirstIndex = 0;
	Sec->NumFaces = 1;
}

static void BuildRigidSkeletalWithMorph(CSkeletalMesh& Mesh)
{
	Mesh.Anim = NULL;
	CQuat Id; Id.Set(0, 0, 0, 1);
	AddBone(Mesh, "StrayRoot", -1, V3(0, 0, 0), Id);
	AddBone(Mesh, "StrayBone", 0, V3(1, 0, 0), Id);
	CSkelMeshLod* Lod = new (Mesh.Lods) CSkelMeshLod;
	Lod->NumTexCoords = 1;
	Lod->AllocateVerts(3);
	PackVertex(Lod->Verts[0], V3(0, 0, 0), V3(0, 0, 1), V3(1, 0, 0));
	PackVertex(Lod->Verts[1], V3(1, 0, 0), V3(0, 0, 1), V3(1, 0, 0));
	PackVertex(Lod->Verts[2], V3(0, 1, 0), V3(0, 0, 1), V3(1, 0, 0));
	Lod->Verts[0].Bone[0] = 1; Lod->Verts[0].PackedWeights = 255;
	Lod->Verts[1].Bone[0] = 0; Lod->Verts[1].PackedWeights = 255;
	Lod->Verts[2].Bone[0] = 0; Lod->Verts[2].PackedWeights = 255;
	Lod->Indices.Indices16.Add(0); Lod->Indices.Indices16.Add(1); Lod->Indices.Indices16.Add(2);
	CMeshSection* Sec = new (Lod->Sections) CMeshSection;
	Sec->Material = (UUnrealMaterial*)0x400;
	Sec->FirstIndex = 0;
	Sec->NumFaces = 1;
	CMorphTarget* Morph = new CMorphTarget;
	Morph->Name = "IgnoredMorph";
	CMorphLod* ML = new (Morph->Lods) CMorphLod;
	CMorphVertex* MV = new (ML->Vertices) CMorphVertex;
	MV->VertexIndex = 1;
	MV->PositionDelta.Set(0, 0, 1);
	MV->NormalDelta.Set(0, 0, 1);
	Mesh.Morphs.Add(Morph);
}

static void TestCombinedRigidAndIncompatible()
{
	CSkeletalMesh Base(NULL);
	BuildTask2Base(Base);
	CSkeletalMesh Extra0(NULL);
	BuildSimpleSkeletal(Extra0, "OwnRoot", "OwnBone", 1.0f, (UUnrealMaterial*)0x200);
	CStaticMesh Extra1(NULL);
	BuildRigidStatic(Extra1);
	CSkeletalMesh Extra2(NULL);
	BuildRigidSkeletalWithMorph(Extra2);

	TArray<FCombinedScenePart> Extras;
	{
		FCombinedScenePart P;
		P.Skel = &Extra0;
		Extras.Add(P);
	}
	{
		FCombinedScenePart P;
		P.Stat = &Extra1;
		P.bRigidBind = true;
		P.RigidBoneIndex = 1;
		P.Transform = identCoords;
		P.Transform.axis[0].Set(0, 1, 0);
		P.Transform.axis[1].Set(-1, 0, 0);
		P.Transform.axis[2].Set(0, 0, 1);
		P.Transform.origin.Set(10, 20, 30);
		Extras.Add(P);
	}
	{
		FCombinedScenePart P;
		P.Skel = &Extra2;
		P.bRigidBind = true;
		P.RigidBoneIndex = 0;
		Extras.Add(P);
	}

	CSkeletalMesh Out(NULL);
	FString Err;
	CHECK(BuildCombinedSkeletalMesh(Base, Extras, false, Out, &Err));
	CHECK(Err.IsEmpty());
	CHECK_INT(Out.RefSkeleton.Num(), 4);
	CHECK_STR(*Out.RefSkeleton[2].Name, "Part1_OwnRoot");
	CHECK_STR(*Out.RefSkeleton[3].Name, "Part1_OwnBone");
	CHECK_INT(Out.RefSkeleton[2].ParentIndex, 0);
	CHECK_INT(Out.RefSkeleton[3].ParentIndex, 2);
	CHECK_INT(Out.Lods.Num(), 1);
	const CSkelMeshLod& L = Out.Lods[0];
	CHECK_INT(L.NumVerts, 12);
	CHECK_INT(L.Sections.Num(), 4);
	CHECK_INT(L.Verts[3].Bone[0], 3);
	CHECK_INT(L.Verts[4].Bone[0], 2);
	CHECK_INT(L.Verts[6].Bone[0], 1);
	CHECK_INT(L.Verts[6].PackedWeights, 255);
	CHECK_INT(L.Verts[6].Bone[1], -1);
	CHECK_INT(L.Verts[9].Bone[0], 0);
	CHECK_INT(L.Verts[9].PackedWeights, 255);
	CHECK(fabsf(L.Verts[6].Position[0] - 10.0f) < 1e-4f);
	CHECK(fabsf(L.Verts[6].Position[1] - 21.0f) < 1e-4f);
	CHECK(fabsf(L.Verts[6].Position[2] - 30.0f) < 1e-4f);
	CVec3 N;
	Unpack(N, L.Verts[6].Normal);
	CHECK(fabsf(N.X) < 1e-3f && fabsf(N.Y - 1.0f) < 1e-3f && fabsf(N.Z) < 1e-3f);
	CHECK_INT(L.RawInfluences[6 * MAX_MESH_INFLUENCES + 0].Bone, 1);
	CHECK_INT(L.RawInfluences[6 * MAX_MESH_INFLUENCES + 0].Weight, 255);
	CHECK_INT(L.RawInfluences[6 * MAX_MESH_INFLUENCES + 1].Bone, -1);
	CHECK_INT(Out.Morphs.Num(), 0);
	CHECK_INT(Out.Sockets.Num(), 1);
	CHECK_STR(*Out.Sockets[0].Name, "Tip");
	CHECK_STR(*Out.Sockets[0].Bone, "Part1_OwnBone");
}

static void AddSecondLod(CSkeletalMesh& Mesh)
{
	CSkelMeshLod* Lod = new (Mesh.Lods) CSkelMeshLod;
	Lod->NumTexCoords = 1;
	Lod->AllocateVerts(3);
	PackVertex(Lod->Verts[0], V3(5, 0, 0), V3(0, 0, 1), V3(1, 0, 0));
	PackVertex(Lod->Verts[1], V3(6, 0, 0), V3(0, 0, 1), V3(1, 0, 0));
	PackVertex(Lod->Verts[2], V3(5, 1, 0), V3(0, 0, 1), V3(1, 0, 0));
	Lod->Verts[0].Bone[0] = 0; Lod->Verts[0].PackedWeights = 255;
	Lod->Verts[1].Bone[0] = 1; Lod->Verts[1].PackedWeights = 255;
	Lod->Verts[2].Bone[0] = 0; Lod->Verts[2].PackedWeights = 255;
	Lod->Indices.Indices16.Add(0); Lod->Indices.Indices16.Add(1); Lod->Indices.Indices16.Add(2);
	CMeshSection* Sec = new (Lod->Sections) CMeshSection;
	Sec->Material = (UUnrealMaterial*)0x100;
	Sec->FirstIndex = 0;
	Sec->NumFaces = 1;
}

static void TestCombinedLodsAndIndexSize()
{
	CSkeletalMesh Base(NULL);
	BuildBaseSharedMesh(Base);
	AddSecondLod(Base);
	CSkeletalMesh Extra(NULL);
	BuildExtraSharedMesh(Extra, (UUnrealMaterial*)0x200);
	TArray<FCombinedScenePart> Extras;
	FCombinedScenePart P;
	P.Skel = &Extra;
	Extras.Add(P);

	CSkeletalMesh Out(NULL);
	FString Err;
	CHECK(BuildCombinedSkeletalMesh(Base, Extras, true, Out, &Err));
	CHECK(Err.IsEmpty());
	CHECK_INT(Out.Lods.Num(), 2);
	CHECK_INT(Out.Lods[0].NumVerts, 6);
	CHECK_INT(Out.Lods[1].NumVerts, 3);
	CSkeletalMesh OutSingle(NULL);
	FString Err2;
	CHECK(BuildCombinedSkeletalMesh(Base, Extras, false, OutSingle, &Err2));
	CHECK(Err2.IsEmpty());
	CHECK_INT(OutSingle.Lods.Num(), 1);

	// A part with more LODs than the base must not exceed LOD0 when bExportLods is false.
	CSkeletalMesh BaseOne(NULL);
	BuildBaseSharedMesh(BaseOne);
	CSkeletalMesh ExtraTwo(NULL);
	BuildExtraSharedMesh(ExtraTwo, (UUnrealMaterial*)0x200);
	AddSecondLod(ExtraTwo);
	TArray<FCombinedScenePart> OneExtras;
	FCombinedScenePart OnePart;
	OnePart.Skel = &ExtraTwo;
	OneExtras.Add(OnePart);
	CSkeletalMesh OutNoLods(NULL);
	FString ErrNoLods;
	CHECK(BuildCombinedSkeletalMesh(BaseOne, OneExtras, false, OutNoLods, &ErrNoLods));
	CHECK(ErrNoLods.IsEmpty());
	CHECK_INT(OutNoLods.Lods.Num(), 1);

	// > 65535 combined vertices must use 32-bit indices.
	CSkeletalMesh BigBase(NULL);
	SetupBaseSkeleton(BigBase);
	CSkelMeshLod* BigLod = new (BigBase.Lods) CSkelMeshLod;
	BigLod->NumTexCoords = 1;
	BigLod->AllocateVerts(65536);
	for (int i = 0; i < 65536; i++)
	{
		PackVertex(BigLod->Verts[i], V3((float)i, 0, 0), V3(0, 0, 1), V3(1, 0, 0));
		BigLod->Verts[i].Bone[0] = 0;
		BigLod->Verts[i].PackedWeights = 255;
		BigLod->Verts[i].UV.U = (float)i;
	}
	BigLod->Indices.Indices32.Add(0); BigLod->Indices.Indices32.Add(1); BigLod->Indices.Indices32.Add(2);
	CMeshSection* BigSec = new (BigLod->Sections) CMeshSection;
	BigSec->Material = NULL;
	BigSec->FirstIndex = 0;
	BigSec->NumFaces = 1;
	CSkeletalMesh BigExtra(NULL);
	BuildExtraSharedMesh(BigExtra, NULL);
	TArray<FCombinedScenePart> BigExtras;
	FCombinedScenePart BP;
	BP.Skel = &BigExtra;
	BigExtras.Add(BP);
	CSkeletalMesh BigOut(NULL);
	FString BigErr;
	CHECK(BuildCombinedSkeletalMesh(BigBase, BigExtras, false, BigOut, &BigErr));
	CHECK(BigErr.IsEmpty());
	CHECK_INT(BigOut.Lods[0].NumVerts, 65539);
	CHECK(BigOut.Lods[0].Indices.Is32Bit());
	CIndexBuffer::IndexAccessor_t BA = BigOut.Lods[0].Indices.GetAccessor();
	CHECK_INT(BA(0), 0); CHECK_INT(BA(1), 1); CHECK_INT(BA(2), 2);
	CHECK_INT(BA(3), 65536); CHECK_INT(BA(4), 65537); CHECK_INT(BA(5), 65538);
}

static void TestCombinedErrors()
{
	CSkeletalMesh Base(NULL);
	BuildBaseSharedMesh(Base);
	CSkeletalMesh Out(NULL);
	FString Err;
	TArray<FCombinedScenePart> BadExtras;
	FCombinedScenePart Bad;
	BadExtras.Add(Bad);
	CHECK(!BuildCombinedSkeletalMesh(Base, BadExtras, false, Out, &Err));
	CHECK(!Err.IsEmpty());

	CSkeletalMesh Extra(NULL);
	BuildExtraSharedMesh(Extra, (UUnrealMaterial*)0x200);
	TArray<FCombinedScenePart> RigidBad;
	FCombinedScenePart P;
	P.Skel = &Extra;
	P.bRigidBind = true;
	P.RigidBoneIndex = 999;
	RigidBad.Add(P);
	CSkeletalMesh Out2(NULL);
	FString Err2;
	CHECK(!BuildCombinedSkeletalMesh(Base, RigidBad, false, Out2, &Err2));
	CHECK(!Err2.IsEmpty());

	CSkeletalMesh EmptyBase(NULL);
	TArray<FCombinedScenePart> NoExtras;
	CSkeletalMesh Out3(NULL);
	FString Err3;
	CHECK(!BuildCombinedSkeletalMesh(EmptyBase, NoExtras, false, Out3, &Err3));
	CHECK(!Err3.IsEmpty());
}


static void BuildStaticBase(CStaticMesh& Mesh, UUnrealMaterial* Material)
{
	CStaticMeshLod* Lod = new (Mesh.Lods) CStaticMeshLod;
	Lod->NumTexCoords = 1;
	Lod->AllocateVerts(3);
	PackCommonVertex(Lod->Verts[0], V3(0, 0, 0), V3(0, 0, 1), V3(1, 0, 0));
	PackCommonVertex(Lod->Verts[1], V3(1, 0, 0), V3(0, 0, 1), V3(1, 0, 0));
	PackCommonVertex(Lod->Verts[2], V3(0, 1, 0), V3(0, 0, 1), V3(1, 0, 0));
	Lod->Verts[0].UV.U = 0; Lod->Verts[0].UV.V = 0;
	Lod->Verts[1].UV.U = 1; Lod->Verts[1].UV.V = 0;
	Lod->Verts[2].UV.U = 0; Lod->Verts[2].UV.V = 1;
	Lod->Indices.Indices16.Add(0); Lod->Indices.Indices16.Add(1); Lod->Indices.Indices16.Add(2);
	CMeshSection* Sec = new (Lod->Sections) CMeshSection;
	Sec->Material = Material;
	Sec->FirstIndex = 0;
	Sec->NumFaces = 1;
}

static void BuildStaticExtra(CStaticMesh& Mesh, UUnrealMaterial* Material)
{
	CStaticMeshLod* Lod = new (Mesh.Lods) CStaticMeshLod;
	Lod->NumTexCoords = 2;
	Lod->AllocateVerts(3);
	PackCommonVertex(Lod->Verts[0], V3(2, 0, 0), V3(0, 0, 1), V3(1, 0, 0));
	PackCommonVertex(Lod->Verts[1], V3(3, 0, 0), V3(0, 0, 1), V3(1, 0, 0));
	PackCommonVertex(Lod->Verts[2], V3(2, 1, 0), V3(0, 0, 1), V3(1, 0, 0));
	Lod->Verts[0].UV.U = 0.1f; Lod->Verts[0].UV.V = 0.2f;
	Lod->Verts[1].UV.U = 0.3f; Lod->Verts[1].UV.V = 0.4f;
	Lod->Verts[2].UV.U = 0.5f; Lod->Verts[2].UV.V = 0.6f;
	Lod->ExtraUV[0][0].U = 0.7f; Lod->ExtraUV[0][0].V = 0.8f;
	Lod->ExtraUV[0][1].U = 0.9f; Lod->ExtraUV[0][1].V = 1.0f;
	Lod->ExtraUV[0][2].U = 1.1f; Lod->ExtraUV[0][2].V = 1.2f;
	Lod->AllocateVertexColorBuffer();
	Lod->VertexColors[0] = FColor(1, 2, 3, 4);
	Lod->VertexColors[1] = FColor(5, 6, 7, 8);
	Lod->VertexColors[2] = FColor(9, 10, 11, 12);
	Lod->Indices.Indices16.Add(0); Lod->Indices.Indices16.Add(1); Lod->Indices.Indices16.Add(2);
	CMeshSection* Sec = new (Lod->Sections) CMeshSection;
	Sec->Material = Material;
	Sec->FirstIndex = 0;
	Sec->NumFaces = 1;
}

static void BuildSkeletalExtraForStatic(CStaticMesh& Unused, CSkeletalMesh& Mesh, UUnrealMaterial* Material)
{
	Mesh.Anim = NULL;
	CSkelMeshLod* Lod = new (Mesh.Lods) CSkelMeshLod;
	Lod->NumTexCoords = 1;
	Lod->AllocateVerts(3);
	PackVertex(Lod->Verts[0], V3(4, 0, 0), V3(0, 0, 1), V3(1, 0, 0));
	PackVertex(Lod->Verts[1], V3(5, 0, 0), V3(0, 0, 1), V3(1, 0, 0));
	PackVertex(Lod->Verts[2], V3(4, 1, 0), V3(0, 0, 1), V3(1, 0, 0));
	Lod->Verts[0].UV.U = 0.2f; Lod->Verts[0].UV.V = 0.3f;
	Lod->Verts[1].UV.U = 0.4f; Lod->Verts[1].UV.V = 0.5f;
	Lod->Verts[2].UV.U = 0.6f; Lod->Verts[2].UV.V = 0.7f;
	Lod->Verts[0].Bone[0] = 0; Lod->Verts[0].PackedWeights = 255;
	Lod->Verts[1].Bone[0] = 0; Lod->Verts[1].PackedWeights = 255;
	Lod->Verts[2].Bone[0] = 0; Lod->Verts[2].PackedWeights = 255;
	Lod->Indices.Indices16.Add(0); Lod->Indices.Indices16.Add(1); Lod->Indices.Indices16.Add(2);
	CMeshSection* Sec = new (Lod->Sections) CMeshSection;
	Sec->Material = Material;
	Sec->FirstIndex = 0;
	Sec->NumFaces = 1;
}

static void TestCombinedStatic()
{
	CStaticMesh Base(NULL);
	BuildStaticBase(Base, (UUnrealMaterial*)0x100);
	CStaticMesh ExtraStatic(NULL);
	BuildStaticExtra(ExtraStatic, (UUnrealMaterial*)0x200);
	CSkeletalMesh ExtraSkel(NULL);
	BuildSkeletalExtraForStatic(ExtraStatic, ExtraSkel, (UUnrealMaterial*)0x100);

	TArray<FCombinedScenePart> Extras;
	{
		FCombinedScenePart P;
		P.Stat = &ExtraStatic;
		Extras.Add(P);
	}
	{
		FCombinedScenePart P;
		P.Skel = &ExtraSkel;
		Extras.Add(P);
	}
	CStaticMesh Out(NULL);
	FString Err;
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
	CIndexBuffer::IndexAccessor_t Accessor = L.Indices.GetAccessor();
	CHECK_INT(L.Indices.Num(), 9);
	const int Expect[9] = {0, 1, 2, 6, 7, 8, 3, 4, 5};
	for (int i = 0; i < 9; i++) CHECK_INT(Accessor(i), Expect[i]);
	CHECK(L.ExtraUV[0] != NULL);
	CHECK(L.ExtraUV[0][0].U == 0.0f && L.ExtraUV[0][0].V == 0.0f);
	CHECK(L.VertexColors != NULL);
	CHECK_INT(L.VertexColors[0].R, 255); CHECK_INT(L.VertexColors[0].A, 255);
	CHECK_INT(L.VertexColors[3].R, 1); CHECK_INT(L.VertexColors[3].A, 4);
	CHECK_INT(L.VertexColors[6].R, 255);

	// UEModel writer dereferences non-null material names; verify bytes with
	// a NULL-material combined mesh (the builder behavior above already used
	// distinct material pointers).
	CStaticMesh BaseNull(NULL);
	BuildStaticBase(BaseNull, NULL);
	CStaticMesh ExtraStaticNull(NULL);
	BuildStaticExtra(ExtraStaticNull, NULL);
	CSkeletalMesh ExtraSkelNull(NULL);
	BuildSkeletalExtraForStatic(ExtraStaticNull, ExtraSkelNull, NULL);
	TArray<FCombinedScenePart> ExtrasNull;
	{
		FCombinedScenePart P;
		P.Stat = &ExtraStaticNull;
		ExtrasNull.Add(P);
	}
	{
		FCombinedScenePart P;
		P.Skel = &ExtraSkelNull;
		ExtrasNull.Add(P);
	}
	CStaticMesh OutNull(NULL);
	FString ErrNull;
	CHECK(BuildCombinedStaticMesh(BaseNull, ExtrasNull, false, OutNull, &ErrNull));
	CHECK(ErrNull.IsEmpty());
	TArray<byte> UEModel;
	CHECK(BuildStaticMeshUEModelData("CombinedStatic", "/Game/Test/CombinedStatic", &OutNull, false, UEModel));
	CHECK(UEModel.Num() > 8 && memcmp(UEModel.GetData(), "UEFORMAT", 8) == 0);
}


static void BuildRestMesh(CSkeletalMesh& Mesh)
{
	Mesh.MeshOrigin.Set(0, 0, 0);
	Mesh.MeshScale.Set(1, 1, 1);
	Mesh.RotOrigin.Set(0, 0, 0);
	CQuat Id; Id.Set(0, 0, 0, 1);
	AddBone(Mesh, "Root", -1, V3(0, 0, 0), Id);
	AddBone(Mesh, "Child", 0, V3(10, 0, 0), Id);
	CSkelMeshSocket* Socket = new (Mesh.Sockets) CSkelMeshSocket;
	Socket->Name = "Hand";
	Socket->Bone = "Child";
	Socket->Transform = identCoords;
	Socket->Transform.origin.Set(5, 0, 0);
}

static void TestRestAttachment()
{
	CSkeletalMesh Mesh(NULL);
	BuildRestMesh(Mesh);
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
	CVec3 P; R.Transform.UnTransformPoint(V3(0, 0, 0), P);
	CHECK(fabsf(P.X - 15.0f) < 1e-4f && fabsf(P.Y) < 1e-4f);

	A.OffsetPos.Set(1, 0, 0); A.OffsetRot.Set(0, 0, 90);
	R = ComputeRestAttachment(Mesh, A);
	R.Transform.UnTransformPoint(V3(0, 0, 0), P);
	CHECK(fabsf(P.X - 15.0f) < 1e-4f && fabsf(P.Y - 1.0f) < 1e-4f && fabsf(P.Z) < 1e-4f);

	A = FCombinedAttachment(); A.bAttached = true; A.SocketOrBoneName = "(Skeleton)";
	A.OffsetPos.Set(1, 2, 3);
	R = ComputeRestAttachment(Mesh, A);
	CHECK(R.bResolved && !R.bIdentity); CHECK_INT(R.TargetBone, 0);
	R.Transform.UnTransformPoint(V3(0, 0, 0), P);
	CHECK(fabsf(P.X - 1) < 1e-4f && fabsf(P.Y - 2) < 1e-4f && fabsf(P.Z - 3) < 1e-4f);

	A = FCombinedAttachment(); A.bAttached = true; A.SocketOrBoneName = "Missing";
	R = ComputeRestAttachment(Mesh, A);
	CHECK(!R.bResolved && R.bIdentity); CHECK_INT(R.TargetBone, 0);

	A = FCombinedAttachment(); A.SocketOrBoneName = "Hand"; A.SocketIndex = 0; A.OffsetPos.Set(9, 9, 9);
	R = ComputeRestAttachment(Mesh, A);
	CHECK(R.bResolved && R.bIdentity); CHECK_INT(R.TargetBone, 0);

	A = FCombinedAttachment(); A.bAttached = true; A.SocketOrBoneName = "Child"; A.BoneIndex = 1;
	R = ComputeRestAttachment(Mesh, A);
	CHECK(R.bResolved && !R.bIdentity); CHECK_INT(R.TargetBone, 1);
}


static void BuildNamedTwoBoneExtra(CSkeletalMesh& Mesh, const CVec3& SpinePos, const CQuat& SpineOrient, UUnrealMaterial* Material)
{
	Mesh.Anim = NULL;
	CQuat Id; Id.Set(0, 0, 0, 1);
	AddBone(Mesh, "Root", -1, V3(0, 0, 0), Id);
	AddBone(Mesh, "Spine", 0, SpinePos, SpineOrient);
	CSkelMeshLod* Lod = new (Mesh.Lods) CSkelMeshLod;
	Lod->NumTexCoords = 1;
	Lod->AllocateVerts(3);
	PackVertex(Lod->Verts[0], V3(0, 0, 0), V3(0, 0, 1), V3(1, 0, 0));
	PackVertex(Lod->Verts[1], V3(1, 0, 0), V3(0, 0, 1), V3(1, 0, 0));
	PackVertex(Lod->Verts[2], V3(0, 1, 0), V3(0, 0, 1), V3(1, 0, 0));
	Lod->Verts[0].Bone[0] = 1; Lod->Verts[0].PackedWeights = 255;
	Lod->Verts[1].Bone[0] = 0; Lod->Verts[1].PackedWeights = 255;
	Lod->Verts[2].Bone[0] = 0; Lod->Verts[2].PackedWeights = 255;
	Lod->Indices.Indices16.Add(0); Lod->Indices.Indices16.Add(1); Lod->Indices.Indices16.Add(2);
	CMeshSection* Sec = new (Lod->Sections) CMeshSection;
	Sec->Material = Material;
	Sec->FirstIndex = 0;
	Sec->NumFaces = 1;
}

static void BuildParentMismatchExtra(CSkeletalMesh& Mesh, UUnrealMaterial* Material)
{
	Mesh.Anim = NULL;
	CQuat Id; Id.Set(0, 0, 0, 1);
	AddBone(Mesh, "Root", -1, V3(0, 0, 0), Id);
	AddBone(Mesh, "Spine", 0, V3(0, 0, 10), Id);
	AddBone(Mesh, "Arm", 1, V3(0, 5, 10), Id);
	CSkelMeshLod* Lod = new (Mesh.Lods) CSkelMeshLod;
	Lod->NumTexCoords = 1;
	Lod->AllocateVerts(3);
	PackVertex(Lod->Verts[0], V3(0, 0, 0), V3(0, 0, 1), V3(1, 0, 0));
	PackVertex(Lod->Verts[1], V3(1, 0, 0), V3(0, 0, 1), V3(1, 0, 0));
	PackVertex(Lod->Verts[2], V3(0, 1, 0), V3(0, 0, 1), V3(1, 0, 0));
	Lod->Verts[0].Bone[0] = 2; Lod->Verts[0].PackedWeights = 255;
	Lod->Verts[1].Bone[0] = 1; Lod->Verts[1].PackedWeights = 255;
	Lod->Verts[2].Bone[0] = 0; Lod->Verts[2].PackedWeights = 255;
	Lod->Indices.Indices16.Add(0); Lod->Indices.Indices16.Add(1); Lod->Indices.Indices16.Add(2);
	CMeshSection* Sec = new (Lod->Sections) CMeshSection;
	Sec->Material = Material;
	Sec->FirstIndex = 0;
	Sec->NumFaces = 1;
}

static void TestCombinedBindPoseMismatch()
{
	// Same bone names as base, different rest position.
	{
		CSkeletalMesh Base(NULL);
		BuildTask2Base(Base);
		CQuat Id; Id.Set(0, 0, 0, 1);
		CSkeletalMesh Extra(NULL);
		BuildNamedTwoBoneExtra(Extra, V3(0, 0, 11), Id, (UUnrealMaterial*)0x600);
		TArray<FCombinedScenePart> Extras;
		FCombinedScenePart Part;
		Part.Skel = &Extra;
		Extras.Add(Part);
		CSkeletalMesh Out(NULL);
		FString Err;
		CHECK(BuildCombinedSkeletalMesh(Base, Extras, false, Out, &Err));
		CHECK(Err.IsEmpty());
		CHECK_INT(Out.RefSkeleton.Num(), 4);
		CHECK_STR(*Out.RefSkeleton[2].Name, "Part1_Root");
		CHECK_STR(*Out.RefSkeleton[3].Name, "Part1_Spine");
		CHECK_INT(Out.RefSkeleton[2].ParentIndex, 0);
		CHECK_INT(Out.RefSkeleton[3].ParentIndex, 2);
		CHECK_INT(Out.Lods[0].Verts[3].Bone[0], 3);
		CHECK_INT(Out.Lods[0].Verts[4].Bone[0], 2);
	}

	// Same bone names/positions, different rest orientation.
	{
		CSkeletalMesh Base(NULL);
		BuildTask2Base(Base);
		CQuat Rot; Rot.Set(0, 0, 0.70710678f, 0.70710678f);
		CSkeletalMesh Extra(NULL);
		BuildNamedTwoBoneExtra(Extra, V3(0, 0, 10), Rot, (UUnrealMaterial*)0x600);
		TArray<FCombinedScenePart> Extras;
		FCombinedScenePart Part;
		Part.Skel = &Extra;
		Extras.Add(Part);
		CSkeletalMesh Out(NULL);
		FString Err;
		CHECK(BuildCombinedSkeletalMesh(Base, Extras, false, Out, &Err));
		CHECK(Err.IsEmpty());
		CHECK_INT(Out.RefSkeleton.Num(), 4);
		CHECK_STR(*Out.RefSkeleton[2].Name, "Part1_Root");
		CHECK_STR(*Out.RefSkeleton[3].Name, "Part1_Spine");
		CHECK_INT(Out.Lods[0].Verts[3].Bone[0], 3);
	}

	// Same bone names/transforms, different parent relationship.
	{
		CSkeletalMesh Base(NULL);
		BuildBaseSharedMesh(Base);
		CSkeletalMesh Extra(NULL);
		BuildParentMismatchExtra(Extra, (UUnrealMaterial*)0x600);
		TArray<FCombinedScenePart> Extras;
		FCombinedScenePart Part;
		Part.Skel = &Extra;
		Extras.Add(Part);
		CSkeletalMesh Out(NULL);
		FString Err;
		CHECK(BuildCombinedSkeletalMesh(Base, Extras, false, Out, &Err));
		CHECK(Err.IsEmpty());
		CHECK_INT(Out.RefSkeleton.Num(), 6);
		CHECK_STR(*Out.RefSkeleton[3].Name, "Part1_Root");
		CHECK_STR(*Out.RefSkeleton[4].Name, "Part1_Spine");
		CHECK_STR(*Out.RefSkeleton[5].Name, "Part1_Arm");
		CHECK_INT(Out.RefSkeleton[3].ParentIndex, 0);
		CHECK_INT(Out.RefSkeleton[4].ParentIndex, 3);
		CHECK_INT(Out.RefSkeleton[5].ParentIndex, 4);
		CHECK_INT(Out.Lods[0].Verts[3].Bone[0], 5);
		CHECK_INT(Out.Lods[0].Verts[4].Bone[0], 4);
		CHECK_INT(Out.Lods[0].Verts[5].Bone[0], 3);
	}
}

void TestCombinedExport()
{
	TestCombinedSharedSkeleton();
	TestCombinedMaterialDedupe();
	TestCombinedUEModel();
	TestCombinedRigidAndIncompatible();
	TestCombinedLodsAndIndexSize();
	TestCombinedErrors();
	TestCombinedStatic();
	TestRestAttachment();
	TestCombinedBindPoseMismatch();
}



