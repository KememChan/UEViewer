#include "Core.h"
#include "UnCore.h"
#include "UnObject.h"
#include "Mesh/StaticMesh.h"
#include "Mesh/SkeletalMesh.h"
#if UNREAL4
#include "UnrealMesh/UnMesh4.h"
#endif
#include "../Exporters/Exporters.h"
#include "UEFormatWriter.h"

#include <string.h>

#include "TestHarness.h"

// The test executable does not link Exporters.cpp. Provide the two symbols the
// exporter translation unit references from its file-writing wrappers.
bool GExportLods = false;
bool GExportMeshOnly = false;
bool GCompressUEModel = false;

void appSetBaseExportDirectory(const char* Dir)
{
}
bool GNoTgaCompress = false;
bool GExportPNG = false;
bool GExportDDS = false;
bool GUncook = false;
bool GUseGroups = false;
bool GDontOverwriteFiles = false;
bool GExportMaterials = true;
bool GExportFlat = false;

FArchive* CreateExportArchive(const UObject* Obj, EFileArchiveOptions FileOptions, const char* fmt, ...)
{
	return NULL;
}

bool ExportObject(const UObject* Obj)
{
	return false;
}

static FString ReadUString(FArchive& Ar)
{
	int32 Len = 0;
	Ar << Len;
	if (Len < 0 || Len > 4096)
		appError("UEModel test: invalid string length %d", Len);
	char Buf[4097];
	Ar.Serialize(Buf, Len);
	Buf[Len] = 0;
	return FString(Buf);
}

struct FTestAttr
{
	FString Name;
	TArray<byte> Data;
};

static void ReadAttrs(FArchive& Ar, TArray<FTestAttr>& Out)
{
	int32 Count = 0;
	Ar << Count;
	if (Count < 0 || Count > 1024)
		appError("UEModel test: invalid attribute count %d", Count);
	for (int i = 0; i < Count; i++)
	{
		FTestAttr* Attr = new (Out) FTestAttr;
		Attr->Name = ReadUString(Ar);
		int32 Size = 0;
		Ar << Size;
		if (Size < 0 || Size > 64 * 1024 * 1024)
			appError("UEModel test: invalid attribute size %d", Size);
		Attr->Data.AddUninitialized(Size);
		Ar.Serialize(Attr->Data.GetData(), Size);
	}
}

static const FTestAttr* FindAttr(const TArray<FTestAttr>& Attrs, const char* Name)
{
	for (const FTestAttr& Attr : Attrs)
		if (!stricmp(*Attr.Name, Name))
			return &Attr;
	return NULL;
}

static void ParseUEModel(const TArray<byte>& Data, const char* ExpectedName, bool bExpectSkeleton, int ExpectedWeightCount = -1)
{
	TArray<byte> Body;
	FMemReader Header(Data.GetData(), Data.Num());

	char Magic[8];
	Header.Serialize(Magic, 8);
	CHECK(memcmp(Magic, "UEFORMAT", 8) == 0);

	FString Identifier = ReadUString(Header);
	CHECK_STR(*Identifier, "UEMODEL");

	byte Version = 0;
	Header.Serialize(&Version, 1);
	CHECK_INT(Version, UEFormat::UEMODEL_VERSION);

	FString Name = ReadUString(Header);
	CHECK_STR(*Name, ExpectedName);

	FString ObjectPath = ReadUString(Header);
	CHECK(ObjectPath.Len() > 0);

	byte Compressed = 0;
	Header.Serialize(&Compressed, 1);
	if (Compressed)
	{
		FString Compression = ReadUString(Header);
		CHECK_STR(*Compression, "GZIP");
		int32 UncompressedSize = 0, CompressedSize = 0;
		Header << UncompressedSize << CompressedSize;
		CHECK(UncompressedSize > 0);
		CHECK(CompressedSize > 0);
		const byte* CompressedData = Data.GetData() + Header.Tell();
		CHECK(UEFormat::DecompressGzip(CompressedData, CompressedSize, Body));
		CHECK_INT(Body.Num(), UncompressedSize);
	}
	else
	{
		int Remaining = Data.Num() - Header.Tell();
		Body.AddUninitialized(Remaining);
		Header.Serialize(Body.GetData(), Remaining);
	}

	FMemReader BodyReader(Body.GetData(), Body.Num());
	TArray<FTestAttr> Attrs;
	ReadAttrs(BodyReader, Attrs);
	CHECK(FindAttr(Attrs, UEFORMAT_ATTR_LODS) != NULL);

	const FTestAttr* Lods = FindAttr(Attrs, UEFORMAT_ATTR_LODS);
	if (Lods)
	{
		FMemReader LodReader(Lods->Data.GetData(), Lods->Data.Num());
		int32 LodCount = 0;
		LodReader << LodCount;
		CHECK_INT(LodCount, 1);
		FString LodName = ReadUString(LodReader);
		CHECK_STR(*LodName, "LOD0");
		TArray<FTestAttr> LodAttrs;
		ReadAttrs(LodReader, LodAttrs);
		CHECK(FindAttr(LodAttrs, UEFORMAT_ATTR_VERTICES) != NULL);
		CHECK(FindAttr(LodAttrs, UEFORMAT_ATTR_NORMALS) != NULL);
		CHECK(FindAttr(LodAttrs, UEFORMAT_ATTR_TEXCOORDS) != NULL);
		CHECK(FindAttr(LodAttrs, UEFORMAT_ATTR_INDICES) != NULL);
		CHECK(FindAttr(LodAttrs, UEFORMAT_ATTR_MATERIALS) != NULL);
		if (bExpectSkeleton)
		{
			const FTestAttr* Weights = FindAttr(LodAttrs, UEFORMAT_ATTR_WEIGHTS);
			CHECK(Weights != NULL);
			if (Weights && ExpectedWeightCount >= 0)
			{
				FMemReader WeightReader(Weights->Data.GetData(), Weights->Data.Num());
				int32 WeightCount = 0;
				WeightReader << WeightCount;
				CHECK_INT(WeightCount, ExpectedWeightCount);
			}
		}
	}

	if (bExpectSkeleton)
		CHECK(FindAttr(Attrs, UEFORMAT_ATTR_SKELETON) != NULL);
	else
		CHECK(FindAttr(Attrs, UEFORMAT_ATTR_SKELETON) == NULL);
}

static void BuildStaticMesh(CStaticMesh& Mesh)
{
	CStaticMeshLod* Lod = new (Mesh.Lods) CStaticMeshLod;
	Lod->NumVerts = 3;
	Lod->NumTexCoords = 1;
	Lod->Verts = (CStaticMeshVertex*)appMalloc(sizeof(CStaticMeshVertex) * 3, 16);
	memset(Lod->Verts, 0, sizeof(CStaticMeshVertex) * 3);
	CVec3 Normal;
	Normal.Set(0.0f, 0.0f, 1.0f);
	CVec3 Tangent;
	Tangent.Set(1.0f, 0.0f, 0.0f);
	for (int i = 0; i < 3; i++)
	{
		Lod->Verts[i].Position.Set((float)i, 0.0f, 0.0f, 0.0f);
		Pack(Lod->Verts[i].Normal, Normal);
		Pack(Lod->Verts[i].Tangent, Tangent);
		Lod->Verts[i].UV.U = (float)i;
		Lod->Verts[i].UV.V = 0.0f;
	}
	Lod->Indices.Indices16.Add(0);
	Lod->Indices.Indices16.Add(1);
	Lod->Indices.Indices16.Add(2);
	CMeshSection* Section = new (Lod->Sections) CMeshSection;
	Section->Material = NULL;
	Section->FirstIndex = 0;
	Section->NumFaces = 1;
}

static void BuildSkeletalMesh(CSkeletalMesh& Mesh)
{
	CSkelMeshLod* Lod = new (Mesh.Lods) CSkelMeshLod;
	Lod->NumVerts = 3;
	Lod->NumTexCoords = 1;
	Lod->Verts = (CSkelMeshVertex*)appMalloc(sizeof(CSkelMeshVertex) * 3, 16);
	memset(Lod->Verts, 0, sizeof(CSkelMeshVertex) * 3);
	CVec3 Normal;
	Normal.Set(0.0f, 0.0f, 1.0f);
	CVec3 Tangent;
	Tangent.Set(1.0f, 0.0f, 0.0f);
	for (int i = 0; i < 3; i++)
	{
		Lod->Verts[i].Position.Set((float)i, 0.0f, 0.0f, 0.0f);
		Pack(Lod->Verts[i].Normal, Normal);
		Pack(Lod->Verts[i].Tangent, Tangent);
		Lod->Verts[i].UV.U = (float)i;
		Lod->Verts[i].UV.V = 0.0f;
		Lod->Verts[i].PackedWeights = 255;
		Lod->Verts[i].Bone[0] = 0;
		Lod->Verts[i].Bone[1] = -1;
		Lod->Verts[i].Bone[2] = -1;
		Lod->Verts[i].Bone[3] = -1;
	}
	// Original 8-slot influence data (5 influences for the first vertex) must be
	// preserved instead of the renormalized 4-influence canonical data.
	Lod->RawInfluences = (CSkelMeshInfluence*)appMalloc(sizeof(CSkelMeshInfluence) * 3 * MAX_MESH_INFLUENCES, 16);
	for (int i = 0; i < 3 * MAX_MESH_INFLUENCES; i++)
	{
		Lod->RawInfluences[i].Bone = -1;
		Lod->RawInfluences[i].Weight = 0;
	}
	const byte Weights[5] = { 100, 50, 30, 20, 10 };
	for (int i = 0; i < 5; i++)
	{
		Lod->RawInfluences[i].Bone = 0;
		Lod->RawInfluences[i].Weight = Weights[i];
	}
	Lod->RawInfluences[MAX_MESH_INFLUENCES].Bone = 0;
	Lod->RawInfluences[MAX_MESH_INFLUENCES].Weight = 255;
	Lod->RawInfluences[2 * MAX_MESH_INFLUENCES].Bone = 0;
	Lod->RawInfluences[2 * MAX_MESH_INFLUENCES].Weight = 255;

	Lod->Indices.Indices16.Add(0);
	Lod->Indices.Indices16.Add(1);
	Lod->Indices.Indices16.Add(2);
	CMeshSection* Section = new (Lod->Sections) CMeshSection;
	Section->Material = NULL;
	Section->FirstIndex = 0;
	Section->NumFaces = 1;

	CSkelMeshBone* Bone = new (Mesh.RefSkeleton) CSkelMeshBone;
	Bone->Name = "Root";
	Bone->ParentIndex = -1;
	Bone->Position.Set(0.0f, 0.0f, 0.0f);
	Bone->Orientation.Set(0.0f, 0.0f, 0.0f, 1.0f);
}

#if UNREAL4
struct FExpectedRawBone
{
	const char* Name;
	int Parent;
	float Pos[3];
	float Rot[4];
	float Scale[3];
};

static void AddRawBone(FReferenceSkeleton& Skeleton, const FExpectedRawBone& Bone)
{
	FMeshBoneInfo* Info = new (Skeleton.RefBoneInfo) FMeshBoneInfo;
	Info->Name = Bone.Name;
	Info->ParentIndex = Bone.Parent;
	FTransform* Pose = new (Skeleton.RefBonePose) FTransform;
	Pose->Translation.Set(Bone.Pos[0], Bone.Pos[1], Bone.Pos[2]);
	Pose->Rotation.Set(Bone.Rot[0], Bone.Rot[1], Bone.Rot[2], Bone.Rot[3]);
	Pose->Scale3D.Set(Bone.Scale[0], Bone.Scale[1], Bone.Scale[2]);
}

static void TestUEModelBoneScales()
{
	// FModel multiplies each bone translation by the componentwise product of
	// all ancestor Scale3D values (parents only; own scale is kept raw).
	const FExpectedRawBone RawBones[] = {
		// Name, parent, raw position, raw rotation, own scale
		{ "Root",   -1, { 10.0f, 20.0f, 30.0f }, { 0.0f, 0.0f, 0.0f, 1.0f }, { 2.0f, 3.0f, 4.0f } },
		{ "Arm",     0, {  1.0f,  2.0f,  3.0f }, { 0.1f, 0.2f, 0.3f, 0.9f }, { 0.5f, 0.25f, 2.0f } },
		{ "Hand",    1, {  4.0f,  5.0f,  6.0f }, { 0.0f, 0.6f, 0.8f, 0.0f }, { 2.0f, 2.0f, 2.0f } },
		{ "Leg",     0, { -1.0f, -2.0f, -3.0f }, { -0.5f, 0.5f, -0.5f, 0.5f }, { 1.0f, 1.0f, 1.0f } },
		{ "Orphan", 99, {  7.0f,  8.0f,  9.0f }, { 0.0f, 0.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 1.0f } },
	};
	FReferenceSkeleton Skeleton;
	for (int i = 0; i < ARRAY_COUNT(RawBones); i++)
		AddRawBone(Skeleton, RawBones[i]);

	UEFormat::FWriter Writer;
	WriteUEModelRawBones(Writer, Skeleton);

	FMemReader Reader(Writer.GetData().GetData(), Writer.Num());
	int32 Count = 0;
	Reader << Count;
	CHECK_INT(Count, ARRAY_COUNT(RawBones));

	const FExpectedRawBone Expected[] = {
		// root: own scale does not scale its own translation
		{ "Root",   -1, { 10.0f, 20.0f, 30.0f }, { 0.0f, 0.0f, 0.0f, 1.0f }, { 2.0f, 3.0f, 4.0f } },
		// arm: multiplied by Root scale (2,3,4)
		{ "Arm",     0, {  2.0f,  6.0f, 12.0f }, { 0.1f, 0.2f, 0.3f, 0.9f }, { 0.5f, 0.25f, 2.0f } },
		// hand: multiplied by Root * Arm scale (1,0.75,8)
		{ "Hand",    1, {  4.0f, 3.75f, 48.0f }, { 0.0f, 0.6f, 0.8f, 0.0f }, { 2.0f, 2.0f, 2.0f } },
		// sibling: multiplied by Root scale only
		{ "Leg",     0, { -2.0f, -6.0f, -12.0f }, { -0.5f, 0.5f, -0.5f, 0.5f }, { 1.0f, 1.0f, 1.0f } },
		// invalid parent index: no valid ancestor scales, treat as unscaled
		{ "Orphan", 99, {  7.0f,  8.0f,  9.0f }, { 0.0f, 0.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 1.0f } },
	};
	for (int i = 0; i < ARRAY_COUNT(Expected); i++)
	{
		const FExpectedRawBone& E = Expected[i];
		FString Name = ReadUString(Reader);
		CHECK_STR(*Name, E.Name);
		int Parent = 0;
		Reader << Parent;
		CHECK_INT(Parent, E.Parent);
		float Pos[3] = { 0, 0, 0 };
		float Rot[4] = { 0, 0, 0, 0 };
		float Scale[3] = { 0, 0, 0 };
		for (int j = 0; j < 3; j++) Reader << Pos[j];
		for (int j = 0; j < 4; j++) Reader << Rot[j];
		for (int j = 0; j < 3; j++) Reader << Scale[j];
		for (int j = 0; j < 3; j++) CHECK(fabsf(Pos[j] - E.Pos[j]) < 1e-4f);
		for (int j = 0; j < 4; j++) CHECK(fabsf(Rot[j] - E.Rot[j]) < 1e-4f);
		for (int j = 0; j < 3; j++) CHECK(fabsf(Scale[j] - E.Scale[j]) < 1e-4f);
	}
	CHECK_INT(Reader.Tell(), Writer.Num());
}
#endif // UNREAL4

void TestUEModelBuilder()
{
	CStaticMesh Mesh(NULL);
	BuildStaticMesh(Mesh);

	TArray<byte> Data;
	CHECK(BuildStaticMeshUEModelData("TestStaticMesh", "/Game/Test/TestStaticMesh", &Mesh, false, Data));
	CHECK(Data.Num() > 0);
	ParseUEModel(Data, "TestStaticMesh", false);

	CStaticMesh EmptyMesh(NULL);
	TArray<byte> EmptyData;
	CHECK(!BuildStaticMeshUEModelData("Empty", "", &EmptyMesh, false, EmptyData));

	CSkeletalMesh SkelMesh(NULL);
	BuildSkeletalMesh(SkelMesh);
	TArray<byte> SkelData;
	CHECK(BuildSkeletalMeshUEModelData("TestSkeletalMesh", "/Game/Test/TestSkeletalMesh", &SkelMesh, false, SkelData));
	CHECK(SkelData.Num() > 0);
	ParseUEModel(SkelData, "TestSkeletalMesh", true, 7);

	// GZIP is opt-in (FModel defaults to uncompressed); verify it still round-trips.
	GCompressUEModel = true;
	TArray<byte> CompressedData;
	CHECK(BuildStaticMeshUEModelData("TestStaticMesh", "/Game/Test/TestStaticMesh", &Mesh, false, CompressedData));
	ParseUEModel(CompressedData, "TestStaticMesh", false);
	GCompressUEModel = false;

#if UNREAL4
	TestUEModelBoneScales();
#endif
}
