#include "Core.h"
#include "UnCore.h"

#include "UnObject.h"
#include "UnrealMaterial/UnMaterial.h"
#include "UnrealMaterial/UnMaterial3.h"

#include "Mesh/SkeletalMesh.h"
#include "Mesh/StaticMesh.h"

#include "UnrealMesh/UnMathTools.h"
#include "Wrappers/TexturePNG.h"

#if UNREAL4
#include "UnrealMesh/UnMesh4.h"
#endif

#include "Exporters.h"
#include "../UmodelTool/Version.h"

#define FIRST_BONE_NODE		1

//?? TODO: remove this function
static CVec3 GetMaterialDebugColor(int Index)
{
	// most of this code is targeted to make maximal color combinations
	// which are maximally different for adjacent BoneIndex values
	static const float table[]  = { 0.9f, 0.3f, 0.6f, 1.0f };
	static const int  table2[] = { 0, 1, 2, 4, 7, 3, 5, 6 };
	Index = (Index & 0xFFF8) | table2[Index & 7] ^ 7;
	#define C(x)	( (x) & 1 ) | ( ((x) >> 2) & 2 )
	CVec3 r;
	r[0] = table[C(Index)];
	r[1] = table[C(Index >> 1)];
	r[2] = table[C(Index >> 2)];
	#undef C
	return r;
}

// Fix vector orientation: glTF has right-handed coordinate system with Y up,
// Unreal uses left-handed system with Z up. Also, Unreal uses 'cm' scale,
// while glTF 'm'.

inline void TransformPosition(CVec3& pos)
{
	Exchange(pos[1], pos[2]);
	pos.Scale(0.01f);
}

inline void TransformDirection(CVec3& vec)
{
	Exchange(vec[1], vec[2]);
}

inline void TransformRotation(CQuat& q)
{
	Exchange(q.Y, q.Z);		// same logic as for vector
//??	q.W *= -1;				// changing left-handed to right-handed, so inverse rotation - works correctly without this line
}

struct BufferData
{
	enum
	{
		BYTE = 5120,
		UNSIGNED_BYTE = 5121,
		SHORT = 5122,
		UNSIGNED_SHORT = 5123,
		UNSIGNED_INT = 5125,
		FLOAT = 5126
	};

	byte* Data;
	int DataSize;
	int ComponentType;
	int Count;
	const char* Type;
	bool bNormalized;

	// Data for filling buffer
	byte* FillPtr;
#if MAX_DEBUG
	int FillCount;
	int ItemSize;
#endif

	FString BoundsMin;
	FString BoundsMax;

	BufferData()
	: Data(NULL)
	, DataSize(0)
	{}

	~BufferData()
	{
		if (Data) appFree(Data);
	}

	void Setup(int InCount, const char* InType, int InComponentType, int InItemSize, bool InNormalized = false)
	{
		Count = InCount;
		Type = InType;
		bNormalized = InNormalized;
		ComponentType = InComponentType;
		DataSize = InCount * InItemSize;
		// Align all buffers by 4, as requested by glTF format
		DataSize = Align(DataSize, 4);
		// Use aligned alloc for CVec4
		Data = (byte*) appMalloc(DataSize, 16);

		FillPtr = Data;
#if MAX_DEBUG
		FillCount = 0;
		ItemSize = InItemSize;
#endif
	}

	template<typename T>
	inline void Put(const T& p)
	{
#if MAX_DEBUG
		assert(sizeof(T) == ItemSize);
		assert(FillCount++ < Count);
#endif
		*(T*)FillPtr = p;
		FillPtr += sizeof(T);
	}

	bool IsSameAs(const BufferData& Other) const
	{
		// Compare metadata
		if (Count != Other.Count || strcmp(Type, Other.Type) != 0 || ComponentType != Other.ComponentType ||
			bNormalized != Other.bNormalized || DataSize != Other.DataSize)
		{
			return false;
		}
		// Compare data
		return (memcmp(Data, Other.Data, DataSize) == 0);
	}
};

struct GLTFTextureInfo
{
	const UUnrealMaterial* Tex;
	char FileName[160];
};

struct GLTFExportContext
{
	const char* MeshName;
	const CSkeletalMesh* SkelMesh;
	const CStaticMesh* StatMesh;
	const UObject* MeshObject;
	const CAnimSet* Anim;
	char TextureFolder[1024];

	TArray<BufferData> Data;
	TArray<GLTFTextureInfo> Textures;

	GLTFExportContext()
	{
		memset(this, 0, sizeof(*this));
	}

	inline bool IsSkeletal() const
	{
		return SkelMesh != NULL;
	}

	// Compare last item of Data with other itest starting with FirstDataIndex, drop the data
	// if same data block found and return its index. If no matching data were found, return
	// index of that last data.
	int GetFinalIndexForLastBlock(int FirstDataIndex)
	{
		int LastIndex = Data.Num()-1;
		const BufferData& LastData = Data[LastIndex];
		for (int index = FirstDataIndex; index < LastIndex; index++)
		{
			if (LastData.IsSameAs(Data[index]))
			{
				// Found matching data
				Data.RemoveAt(LastIndex);
				return index;
			}
		}
		// Not found
		return LastIndex;
	}
};

static int FindGLTFTexture(const GLTFExportContext& Context, const UUnrealMaterial* Tex)
{
	for (int i = 0; i < Context.Textures.Num(); i++)
	{
		if (Context.Textures[i].Tex == Tex)
			return i;
	}
	return -1;
}

static bool IsGLTFTexture(const UUnrealMaterial* Tex)
{
	return Tex && Tex->GetTexturePixelFormat() != TPF_UNKNOWN;
}

// Decode a texture and write it as PNG next to the exported mesh. Returns the
// glTF texture index, or -1 when the texture cannot be exported.
static int ExportGLTFTexture(GLTFExportContext& Context, const UUnrealMaterial* Tex)
{
	if (!IsGLTFTexture(Tex))
		return -1;

	int Existing = FindGLTFTexture(Context, Tex);
	if (Existing >= 0)
		return Existing;

	if (!Context.TextureFolder[0])
		return -1;

	CTextureData TexData;
	if (!Tex->GetTextureData(TexData) || TexData.Mips.Num() == 0)
	{
		appPrintf("WARNING: texture %s has no mip data\n", Tex->Name);
		return -1;
	}
	const int Width = TexData.Mips[0].USize;
	const int Height = TexData.Mips[0].VSize;
	if (Width <= 0 || Height <= 0)
		return -1;

	byte* Pixels = TexData.Decompress(0);
	if (!Pixels)
	{
		appPrintf("WARNING: texture %s could not be decoded\n", Tex->Name);
		return -1;
	}

	TArray<byte> Converted;
	const byte* PngPixels = Pixels;
	if (TexData.Format == TPF_FLOAT_RGBA)
	{
		Converted.AddUninitialized(Width * Height * 4);
		const float* Src = (const float*)Pixels;
		byte* Dst = Converted.GetData();
		for (int i = 0; i < Width * Height * 4; i++)
		{
			float V = Src[i];
			if (V < 0) V = 0;
			if (V > 1) V = 1;
			Dst[i] = (byte)(V * 255.0f + 0.5f);
		}
		PngPixels = Dst;
	}

	TArray<byte> Png;
	CompressPNG(PngPixels, Width, Height, Png);
	appFree(Pixels);

	// Build a unique file name, keeping the original texture name when possible.
	char FileName[160];
	appSprintf(ARRAY_ARG(FileName), "%s.png", Tex->Name);
	for (int Suffix = 2; Suffix < 100; Suffix++)
	{
		bool bTaken = false;
		for (int i = 0; i < Context.Textures.Num(); i++)
		{
			if (!stricmp(Context.Textures[i].FileName, FileName))
			{
				bTaken = true;
				break;
			}
		}
		if (!bTaken)
			break;
		appSprintf(ARRAY_ARG(FileName), "%s_%d.png", Tex->Name, Suffix);
	}

	char Path[1200];
	appSprintf(ARRAY_ARG(Path), "%s/%s", Context.TextureFolder, FileName);
	FILE* File = fopen(Path, "wb");
	if (!File)
	{
		appPrintf("WARNING: cannot write texture %s\n", Path);
		return -1;
	}
	fwrite(Png.GetData(), 1, Png.Num(), File);
	fclose(File);

	GLTFTextureInfo Info;
	Info.Tex = Tex;
	appStrncpyz(Info.FileName, FileName, ARRAY_COUNT(Info.FileName));
	Context.Textures.Add(Info);
	return Context.Textures.Num() - 1;
}

static bool GLTFHasSuffix(const char* Str, const char* Suffix)
{
	if (!Str || !Suffix) return false;
	int StrLen = strlen(Str);
	int SuffixLen = strlen(Suffix);
	if (SuffixLen > StrLen) return false;
	return !stricmp(Str + StrLen - SuffixLen, Suffix);
}

static int GLTFDiffuseScore(const char* Param, const char* Tex)
{
	if (!Param) Param = "";
	if (!Tex) Tex = "";
	if (strstr(Param, "basemap") || strstr(Param, "base_map") || strstr(Param, "albedo"))
		return 100;
	if (strstr(Param, "diffuse") || strstr(Param, "basecolor") || strstr(Param, "base_color"))
		return 95;
	if (strstr(Param, "color") && !strstr(Param, "mask") && !strstr(Param, "blend") &&
		!strstr(Param, "tint") && !strstr(Param, "shadow"))
		return 80;
	if (!strstr(Param, "mask") && !strstr(Param, "blend"))
	{
		if (GLTFHasSuffix(Tex, "_d") || GLTFHasSuffix(Tex, "_diff") || GLTFHasSuffix(Tex, "_albedo"))
			return 75;
		if (strstr(Tex, "_d_"))
			return 65;
	}
	return 0;
}

struct GLTFMaterialTextures
{
	const UUnrealMaterial* Diffuse;
	const UUnrealMaterial* Normal;
	const UUnrealMaterial* Emissive;
	bool bTranslucent;
	TArray<const UUnrealMaterial*> All;

	GLTFMaterialTextures()
	: Diffuse(NULL), Normal(NULL), Emissive(NULL), bTranslucent(false)
	{}
};

// The C ABI core is built without RENDERING, so UUnrealMaterial::GetParams()
// is not available. Walk MaterialInstance texture parameters directly; this is
// the same information the viewer uses for its material inspector.
static void CollectMaterialTextures(const UUnrealMaterial* Mat, GLTFMaterialTextures& Out, int Depth = 0)
{
	if (!Mat || Depth > 8)
		return;
	if (IsGLTFTexture(Mat))
	{
		Out.All.AddUnique(Mat);
		if (!Out.Diffuse) Out.Diffuse = Mat;
		return;
	}

#if UNREAL4
	if (strstr(Mat->GetClassName(), "MaterialInstance"))
	{
		const UMaterialInstance* MI = static_cast<const UMaterialInstance*>(Mat);
		int BestScore = 0;
		const UUnrealMaterial* BestDiffuse = NULL;
		for (int i = 0; i < MI->TextureParameterValues.Num(); i++)
		{
			const FTextureParameterValue& Param = MI->TextureParameterValues[i];
			const UUnrealMaterial* Tex = Param.ParameterValue;
			if (!IsGLTFTexture(Tex))
				continue;
			Out.All.AddUnique(Tex);

			const char* ParamName = Param.GetName();
			int Score = GLTFDiffuseScore(ParamName, Tex->Name);
			if (Score > BestScore)
			{
				BestScore = Score;
				BestDiffuse = Tex;
			}

			const bool bNormalTex = GLTFHasSuffix(Tex->Name, "_n") ||
				GLTFHasSuffix(Tex->Name, "_normal") || GLTFHasSuffix(Tex->Name, "_nm");
			if (!Out.Normal && (appStristr(ParamName, "normal") || bNormalTex))
			{
				Out.Normal = Tex;
			}

			const bool bEmissiveTex = GLTFHasSuffix(Tex->Name, "_emit") ||
				GLTFHasSuffix(Tex->Name, "_emissive") || GLTFHasSuffix(Tex->Name, "_em") ||
				GLTFHasSuffix(Tex->Name, "_e");
			if (!Out.Emissive && (appStristr(ParamName, "emissive") || appStristr(ParamName, "glow") || bEmissiveTex))
			{
				Out.Emissive = Tex;
			}

			if (appStristr(ParamName, "opacity") || appStristr(ParamName, "alpha") ||
				appStristr(ParamName, "translucen"))
			{
				Out.bTranslucent = true;
			}
		}
		// The most derived material wins; a parent only fills empty slots.
		if (BestDiffuse && !Out.Diffuse)
			Out.Diffuse = BestDiffuse;
		if (MI->Parent && MI->Parent != Mat)
			CollectMaterialTextures(MI->Parent, Out, Depth + 1);
		return;
	}
#endif

	// Fallback: a plain material with no introspectable texture list.
	Out.All.AddUnique(Mat);
}

static void ExportMaterial(UUnrealMaterial* Mat, GLTFExportContext& Context, FArchive& Ar, int index, bool bLast)
{
	const char* MaterialName = Mat ? Mat->Name : NULL;
	char DummyName[64];
	if (!MaterialName)
	{
		appSprintf(ARRAY_ARG(DummyName), "dummy_material_%d", index);
		MaterialName = DummyName;
	}

	GLTFMaterialTextures Textures;
	if (Mat)
		CollectMaterialTextures(Mat, Textures);

	const int Diffuse = ExportGLTFTexture(Context, Textures.Diffuse);
	const int Normal = ExportGLTFTexture(Context, Textures.Normal);
	const int Emissive = ExportGLTFTexture(Context, Textures.Emissive);
	bool bTranslucent = Textures.bTranslucent;
	if (Mat && (appStristr(Mat->Name, "transparent") || appStristr(Mat->Name, "hair") ||
		appStristr(Mat->Name, "bangs") || appStristr(Mat->Name, "eye")))
	{
		bTranslucent = true;
	}
	const CVec3 Color = GetMaterialDebugColor(index);

	// glTF only references the core slots directly. Still export every other
	// texture used by the material so nothing is lost from the character.
	for (int i = 0; i < Textures.All.Num(); i++)
		ExportGLTFTexture(Context, Textures.All[i]);

	Ar.Printf("    {\n      \"name\" : \"%s\",\n", MaterialName);
	Ar.Printf("      \"doubleSided\" : true,\n");
	Ar.Printf("      \"pbrMetallicRoughness\" : {\n");
	if (Diffuse >= 0)
	{
		Ar.Printf("        \"baseColorTexture\" : { \"index\" : %d },\n", Diffuse);
		Ar.Printf("        \"baseColorFactor\" : [ 1.0, 1.0, 1.0, 1.0 ],\n");
	}
	else
	{
		Ar.Printf("        \"baseColorFactor\" : [ %g, %g, %g, 1.0 ],\n", Color[0], Color[1], Color[2]);
	}
	Ar.Printf("        \"metallicFactor\" : 0.0,\n");
	Ar.Printf("        \"roughnessFactor\" : 0.75\n");
	Ar.Printf("      }");
	if (Normal >= 0)
		Ar.Printf(",\n      \"normalTexture\" : { \"index\" : %d }", Normal);
	if (Emissive >= 0)
	{
		Ar.Printf(",\n      \"emissiveTexture\" : { \"index\" : %d },\n", Emissive);
		Ar.Printf("      \"emissiveFactor\" : [ 1.0, 1.0, 1.0 ]");
	}
	if (bTranslucent)
		Ar.Printf(",\n      \"alphaMode\" : \"BLEND\"");
	Ar.Printf("\n    }%s\n", bLast ? "" : ",");
}

#define VERT(n)		*OffsetPointer(Verts, (n) * VertexSize)

static void ExportSection(GLTFExportContext& Context, const CBaseMeshLod& Lod, const CMeshVertex* Verts, int SectonIndex, FArchive& Ar)
{
	guard(ExportSection);

	int VertexSize = Context.IsSkeletal() ? sizeof(CSkelMeshVertex) : sizeof(CStaticMeshVertex);

	const CMeshSection& S = Lod.Sections[SectonIndex];
	bool bLast = (SectonIndex == Lod.Sections.Num()-1);

	// Remap section indices to local indices
	CIndexBuffer::IndexAccessor_t GetIndex = Lod.Indices.GetAccessor();
	TArray<int> indexRemap; // old vertex index -> new vertex index
	indexRemap.Init(-1, Lod.NumVerts);
	int numLocalVerts = 0;
	int numLocalIndices = S.NumFaces * 3;
	for (int idx = 0; idx < numLocalIndices; idx++)
	{
		int vertIndex = GetIndex(S.FirstIndex + idx);
		if (indexRemap[vertIndex] == -1)
		{
			indexRemap[vertIndex] = numLocalVerts++;
		}
	}

	// Prepare buffers
	int IndexBufIndex = Context.Data.AddZeroed();
	int PositionBufIndex = Context.Data.AddZeroed();
	int NormalBufIndex = Context.Data.AddZeroed();
	int TangentBufIndex = Context.Data.AddZeroed();

	int ColorBufIndex = -1;
	if (Lod.VertexColors)
	{
		ColorBufIndex = Context.Data.AddZeroed();
	}

	int BonesBufIndex = -1;
	int WeightsBufIndex = -1;
	if (Context.IsSkeletal())
	{
		BonesBufIndex = Context.Data.AddZeroed();
		WeightsBufIndex = Context.Data.AddZeroed();
	}

	int UVBufIndex[MAX_MESH_UV_SETS];
	for (int i = 0; i < Lod.NumTexCoords; i++)
	{
		UVBufIndex[i] = Context.Data.AddZeroed();
	}

	BufferData& IndexBuf = Context.Data[IndexBufIndex];
	BufferData& PositionBuf = Context.Data[PositionBufIndex];
	BufferData& NormalBuf = Context.Data[NormalBufIndex];
	BufferData& TangentBuf = Context.Data[TangentBufIndex];
	BufferData* UVBuf[MAX_MESH_UV_SETS];
	BufferData* ColorBuf = NULL;
	BufferData* BonesBuf = NULL;
	BufferData* WeightsBuf = NULL;

	PositionBuf.Setup(numLocalVerts, "VEC3", BufferData::FLOAT, sizeof(CVec3));
	NormalBuf.Setup(numLocalVerts, "VEC3", BufferData::FLOAT, sizeof(CVec3));
	TangentBuf.Setup(numLocalVerts, "VEC4", BufferData::FLOAT, sizeof(CVec4));
	for (int i = 0; i < Lod.NumTexCoords; i++)
	{
		UVBuf[i] = &Context.Data[UVBufIndex[i]];
		UVBuf[i]->Setup(numLocalVerts, "VEC2", BufferData::FLOAT, sizeof(CMeshUVFloat));
	}

	if (Lod.VertexColors)
	{
		ColorBuf = &Context.Data[ColorBufIndex];
		ColorBuf->Setup(numLocalVerts, "VEC4", BufferData::UNSIGNED_BYTE, 4, /*InNormalized=*/ true);
	}

	if (Context.IsSkeletal())
	{
		BonesBuf = &Context.Data[BonesBufIndex];
		WeightsBuf = &Context.Data[WeightsBufIndex];
		BonesBuf->Setup(numLocalVerts, "VEC4", BufferData::UNSIGNED_SHORT, sizeof(uint16)*4);
		WeightsBuf->Setup(numLocalVerts, "VEC4", BufferData::UNSIGNED_BYTE, sizeof(uint32), /*InNormalized=*/ true);
	}

	// Prepare and build indices
	TArray<int> localIndices;
	localIndices.AddUninitialized(numLocalIndices);
	int* pIndex = localIndices.GetData();
	for (int i = 0; i < numLocalIndices; i++)
	{
		*pIndex++ = GetIndex(S.FirstIndex + i);
	}

	if (numLocalVerts <= 65536)
	{
		IndexBuf.Setup(numLocalIndices, "SCALAR", BufferData::UNSIGNED_SHORT, sizeof(uint16));
		for (int idx = 0; idx < numLocalIndices; idx++)
		{
			IndexBuf.Put<uint16>(indexRemap[localIndices[idx]]);
		}
	}
	else
	{
		IndexBuf.Setup(numLocalIndices, "SCALAR", BufferData::UNSIGNED_INT, sizeof(uint32));
		for (int idx = 0; idx < numLocalIndices; idx++)
		{
			IndexBuf.Put<uint32>(indexRemap[localIndices[idx]]);
		}
	}

	// Build reverse index map for fast lookup of vertex by its new index.
	// It maps new vertex index to old vertex index.
	TArray<int> revIndexMap;
	revIndexMap.AddUninitialized(numLocalVerts);
	for (int i = 0; i < indexRemap.Num(); i++)
	{
		int newIndex = indexRemap[i];
		if (newIndex != -1)
		{
			revIndexMap[newIndex] = i;
		}
	}

	// Build vertices
	for (int i = 0; i < numLocalVerts; i++)
	{
		int vertIndex = revIndexMap[i];
		const CMeshVertex& V = VERT(vertIndex);

		CVec3 Position = V.Position;

		CVec4 Normal, Tangent;
		Unpack(Normal, V.Normal);
		Unpack(Tangent, V.Tangent);
		// Unreal (and we are) using normal.w for computing binormal. glTF
		// uses tangent.w for that. Make this value exactly 1.0 of -1.0 to make glTF
		// validator happy.
	#if 0
		// There's some problem: V.Normal.W == 0x80 -> -1.008 instead of -1.0
		if (Normal.w > 1.001 || Normal.w < -1.001)
		{
			appError("%X -> %g\n", V.Normal.Data, Normal.w);
		}
	#endif
		Tangent.W = (Normal.W < 0) ? -1 : 1;

		TransformPosition(Position);
		TransformDirection(Normal);
		TransformDirection(Tangent);

		Normal.Normalize();
		Tangent.Normalize();

		// Fill buffers
		PositionBuf.Put(Position);
		NormalBuf.Put(Normal.XYZ);
		TangentBuf.Put(Tangent);
		UVBuf[0]->Put(V.UV);
	}

	// Compute bounds for PositionBuf
	CVec3 Mins, Maxs;
	ComputeBounds((CVec3*)PositionBuf.Data, numLocalVerts, sizeof(CVec3), Mins, Maxs);
	char buf[256];
	appSprintf(ARRAY_ARG(buf), "[ %.17g, %.17g, %.17g ]", VECTOR_ARG(Mins));
	PositionBuf.BoundsMin = buf;
	appSprintf(ARRAY_ARG(buf), "[ %.17g, %.17g, %.17g ]", VECTOR_ARG(Maxs));
	PositionBuf.BoundsMax = buf;

	if (Lod.VertexColors)
	{
		for (int i = 0; i < numLocalVerts; i++)
		{
			int vertIndex = revIndexMap[i];
			ColorBuf->Put(Lod.VertexColors[vertIndex]);
		}
	}

	if (Context.IsSkeletal())
	{
		for (int i = 0; i < numLocalVerts; i++)
		{
			int vertIndex = revIndexMap[i];
			const CMeshVertex& V0 = VERT(vertIndex);
			const CSkelMeshVertex& V = static_cast<const CSkelMeshVertex&>(V0);

			int16 Bones[NUM_INFLUENCES];
			static_assert(NUM_INFLUENCES == 4, "Code designed for 4 influences");
			static_assert(sizeof(Bones) == sizeof(V.Bone), "Unexpected V.Bones size");
			memcpy(Bones, V.Bone, sizeof(Bones));
			for (int j = 0; j < NUM_INFLUENCES; j++)
			{
				// We have INDEX_NONE as list terminator, should replace with something else for glTF
				if (Bones[j] == INDEX_NONE)
				{
					Bones[j] = 0;
				}
			}

			BonesBuf->Put(*(uint64*)&Bones);
			WeightsBuf->Put(V.PackedWeights);
		}
	}

	// Secondary UVs
	for (int uvIndex = 1; uvIndex < Lod.NumTexCoords; uvIndex++)
	{
		BufferData* pBuf = UVBuf[uvIndex];
		const CMeshUVFloat* srcUV = Lod.ExtraUV[uvIndex-1];
		for (int i = 0; i < numLocalVerts; i++)
		{
			int vertIndex = revIndexMap[i];
			pBuf->Put(srcUV[vertIndex]);
		}
	}

	// Write primitive information to json
	Ar.Printf(
		"        {\n"
		"          \"attributes\" : {\n"
		"            \"POSITION\" : %d,\n"
		"            \"NORMAL\" : %d,\n"
		"            \"TANGENT\" : %d,\n",
		PositionBufIndex, NormalBufIndex, TangentBufIndex
	);
	if (Lod.VertexColors)
	{
		Ar.Printf(
			"            \"COLOR_0\" : %d,\n",
			ColorBufIndex
		);
	}
	if (Context.IsSkeletal())
	{
		Ar.Printf(
			"            \"JOINTS_0\" : %d,\n"
			"            \"WEIGHTS_0\" : %d,\n",
			BonesBufIndex, WeightsBufIndex
		);
	}
	for (int i = 0; i < Lod.NumTexCoords; i++)
	{
		Ar.Printf(
			"            \"TEXCOORD_%d\" : %d%s\n",
			i, UVBufIndex[i], i < (Lod.NumTexCoords-1) ? "," : ""
		);
	}

	Ar.Printf(
		"          },\n"
		"          \"indices\" : %d,\n"
		"          \"material\" : %d\n"
		"        }%s\n",
		IndexBufIndex, SectonIndex,
		SectonIndex < (Lod.Sections.Num()-1) ? "," : ""
	);

	unguard;
}

struct CMat4
{
	float v[16];

	CMat4(const CCoords& C)
	{
		v[0] = C.axis[0][0];
		v[1] = C.axis[0][1];
		v[2] = C.axis[0][2];
		v[3] = 0;
		v[4] = C.axis[1][0];
		v[5] = C.axis[1][1];
		v[6] = C.axis[1][2];
		v[7] = 0;
		v[8] = C.axis[2][0];
		v[9] = C.axis[2][1];
		v[10] = C.axis[2][2];
		v[11] = 0;
		v[12] = C.origin[0];
		v[13] = C.origin[1];
		v[14] = C.origin[2];
		v[15] = 1;
	}
};

static void ExportSkinData(GLTFExportContext& Context, const CSkelMeshLod& Lod, FArchive& Ar)
{
	guard(ExportSkinData);

	int numBones = Context.SkelMesh->RefSkeleton.Num();

	int MatrixBufIndex = Context.Data.AddZeroed();
	BufferData& MatrixBuf = Context.Data[MatrixBufIndex];
	MatrixBuf.Setup(numBones, "MAT4", BufferData::FLOAT, sizeof(CMat4));

	Ar.Printf(
		"  \"nodes\" : [\n"
		"    {\n"
		"      \"name\" : \"%s\",\n"
		"      \"mesh\" : 0,\n"
		"      \"skin\" : 0,\n"
		"      \"children\" : [ 1 ]\n"
		"    },\n",
		Context.MeshName);

	TArray<CCoords> BoneCoords;
	BoneCoords.AddZeroed(numBones);

	for (int boneIndex = 0; boneIndex < numBones; boneIndex++)
	{
		const CSkelMeshBone& B = Context.SkelMesh->RefSkeleton[boneIndex];

		// Find all children
		TStaticArray<int, 32> children;
		for (int j = 0; j < numBones; j++)
		{
			if (boneIndex == j) continue;
			const CSkelMeshBone& B2 = Context.SkelMesh->RefSkeleton[j];
			if (B2.ParentIndex == boneIndex)
			{
				children.Add(j);
			}
		}

		Ar.Printf(
			"    {\n"
			"      \"name\" : \"%s\",\n",
			*B.Name
		);

		// Write children
		if (children.Num())
		{
			Ar.Printf("      \"children\" : [ %d", children[0]+FIRST_BONE_NODE);
			for (int j = 1; j < children.Num(); j++)
			{
				Ar.Printf(", %d", children[j]+FIRST_BONE_NODE);
			}
			Ar.Printf(" ],\n");
		}

		// Bone transform
		CVec3 bonePos = B.Position;
		CQuat boneRot = B.Orientation;
		if (boneIndex == 0)
		{
			boneRot.Conjugate();
		}

		TransformPosition(bonePos);
		TransformRotation(boneRot);

		Ar.Printf(
			"      \"translation\" : [ %g, %g, %g ],\n"
			"      \"rotation\" : [ %g, %g, %g, %g ]\n",
			bonePos[0], bonePos[1], bonePos[2],
			boneRot.X, boneRot.Y, boneRot.Z, boneRot.W
		);

		boneRot.W *= -1;

		CCoords& BC = BoneCoords[boneIndex];
		BC.origin = bonePos;
		boneRot.ToAxis(BC.axis);
		if (boneIndex)
		{
			// World coordinate
			BoneCoords[B.ParentIndex].UnTransformCoords(BC, BC);
		}
		CCoords InvCoords;
		InvertCoords(BC, InvCoords);

		CMat4 BC4x4(InvCoords);
		MatrixBuf.Put(BC4x4);

		// Closing brace
		Ar.Printf(
			"    }%s\n",
			boneIndex == (numBones-1) ? "" : ","
		);
	}

	// Close "nodes" array
	Ar.Printf("  ],\n");

	// Make "skins"
	Ar.Printf(
		"  \"skins\" : [\n"
		"    {\n"
		"      \"inverseBindMatrices\" : %d,\n"
		"      \"skeleton\" : 1,\n"
		"      \"joints\" : [",
		MatrixBufIndex
	);
	for (int i = 0; i < numBones; i++)
	{
		if ((i & 31) == 0) Ar.Printf("\n        ");
		Ar.Printf("%d%s", i+FIRST_BONE_NODE, (i == numBones-1) ? "" : ",");
	}
	Ar.Printf(
		"\n"
		"      ]\n"
		"    }\n"
		"  ],\n"
	);

	unguard;
}

static void ExportAnimations(GLTFExportContext& Context, const CAnimSet* Anim, FArchive& Ar)
{
	guard(ExportAnimations);

	if (!Anim || Anim->Sequences.Num() == 0) return;

	for (int i = 0; i < Anim->Sequences.Num(); i++)
		EnsureCAnimSequenceConverted(Anim->Sequences[i]);

	int NumBones = Context.SkelMesh->RefSkeleton.Num();

	// Build mesh to anim bone map

	TArray<int> BoneMap;
	BoneMap.Init(-1, NumBones);
	TArray<int> AnimBones;
	AnimBones.Empty(NumBones);

	for (int i = 0; i < NumBones; i++)
	{
		const CSkelMeshBone &B = Context.SkelMesh->RefSkeleton[i];
		for (int j = 0; j < Anim->TrackBoneNames.Num(); j++)
		{
			if (!stricmp(B.Name, Anim->TrackBoneNames[j]))
			{
				BoneMap[i] = j;			// lookup CAnimSet bone by mesh bone index
				AnimBones.Add(i);		// indicate that the bone has animation
				break;
			}
		}
	}

	Ar.Printf(
		"  \"animations\" : [\n"
	);

	int FirstDataIndex = Context.Data.Num();

	// Iterate over all animations
	for (int SeqIndex = 0; SeqIndex < Anim->Sequences.Num(); SeqIndex++)
	{
		const CAnimSequence &Seq = *Anim->Sequences[SeqIndex];

		Ar.Printf(
			"    {\n"
			"      \"name\" : \"%s\",\n",
			*Seq.Name
		);

		struct AnimSampler
		{
			enum ChannelType
			{
				TRANSLATION,
				ROTATION
			};

			int BoneNodeIndex;
			ChannelType Type;
			const CAnimTrack* Track;
		};

		TArray<AnimSampler> Samplers;
		Samplers.Empty(AnimBones.Num() * 2);

		//!! Optimization:
		//!! 1. there will be missing tracks (AnimRotationOnly etc) - drop such samplers
		//!! 2. store all time tracks in a single BufferView, all rotation tracks in another, and all position track in 3rd one - this
		//!!    will reduce amount of BufferViews in json text (combine them by data type)

		// Prepare channels array
		Ar.Printf("      \"channels\" : [\n");
		bool bHasOutput = false;
		for (int BoneIndex = 0; BoneIndex < AnimBones.Num(); BoneIndex++)
		{
			int MeshBoneIndex = AnimBones[BoneIndex];
			int AnimBoneIndex = BoneMap[MeshBoneIndex];

			const CAnimTrack* Track = Seq.Tracks[AnimBoneIndex];
			if (!Track->HasKeys())
			{
				//todo: may be store a reference pose position then?
				continue;
			}

			int TranslationSamplerIndex = Samplers.Num();
			AnimSampler* Sampler = new (Samplers) AnimSampler;
			Sampler->Type = AnimSampler::TRANSLATION;
			Sampler->BoneNodeIndex = MeshBoneIndex + FIRST_BONE_NODE;
			Sampler->Track = Track;

			int RotationSamplerIndex = Samplers.Num();
			Sampler = new (Samplers) AnimSampler;
			Sampler->Type = AnimSampler::ROTATION;
			Sampler->BoneNodeIndex = MeshBoneIndex + FIRST_BONE_NODE;
			Sampler->Track = Track;

			if (bHasOutput)
			{
				Ar.Printf(",\n");
			}

			// Print glTF information. Not using usual formatting here to make output a little bit more compact.
			Ar.Printf(
				"        { \"sampler\" : %d, \"target\" : { \"node\" : %d, \"path\" : \"%s\" } },\n",
				TranslationSamplerIndex, MeshBoneIndex + FIRST_BONE_NODE, "translation"
			);
			Ar.Printf(
				"        { \"sampler\" : %d, \"target\" : { \"node\" : %d, \"path\" : \"%s\" } }",
				RotationSamplerIndex, MeshBoneIndex + FIRST_BONE_NODE, "rotation"
			);
			bHasOutput = true;
		}

		if (bHasOutput)
		{
			Ar.Printf("\n");
		}
		Ar.Printf("      ],\n");

		// Prepare samplers
		Ar.Printf("      \"samplers\" : [\n");
		for (int SamplerIndex = 0; SamplerIndex < Samplers.Num(); SamplerIndex++)
		{
			const AnimSampler& Sampler = Samplers[SamplerIndex];

			// Prepare time array
			const TArray<float>* TimeArray = (Sampler.Type == AnimSampler::TRANSLATION) ? &Sampler.Track->KeyPosTime : &Sampler.Track->KeyQuatTime;
			if (TimeArray->Num() == 0)
			{
				// For this situation, use track's time array
				TimeArray = &Sampler.Track->KeyTime;
			}
			int NumKeys = Sampler.Type == (AnimSampler::TRANSLATION) ? Sampler.Track->KeyPos.Num() : Sampler.Track->KeyQuat.Num();

			int TimeBufIndex = Context.Data.AddZeroed();
			BufferData& TimeBuf = Context.Data[TimeBufIndex];
			TimeBuf.Setup(NumKeys, "SCALAR", BufferData::FLOAT, sizeof(float));

			// Compute RateScale. Take care of null Rate - this might be valid if animation has just 1 frame (pose)
			float RateScale = (Seq.Rate > 0.001f) ? 1.0f / Seq.Rate : 1.0f;
			float LastFrameTime = 0;
			if (TimeArray->Num() == 0 || NumKeys == 1)
			{
				// Fill with equally spaced values
				for (int i = 0; i < NumKeys; i++)
				{
					TimeBuf.Put(i * RateScale);
				}
				LastFrameTime = NumKeys-1;
			}
			else
			{
				for (int i = 0; i < TimeArray->Num(); i++)
				{
					TimeBuf.Put((*TimeArray)[i] * RateScale);
				}
				LastFrameTime = (*TimeArray)[TimeArray->Num()-1];
			}
			// Prepare min/max values for time track, it's required by glTF standard
			TimeBuf.BoundsMin = "[ 0 ]";
			char buf[64];
			appSprintf(ARRAY_ARG(buf), "[ %.17g ]", LastFrameTime * RateScale);
			TimeBuf.BoundsMax = buf;

			// Try to reuse TimeBuf from previous tracks
			TimeBufIndex = Context.GetFinalIndexForLastBlock(FirstDataIndex);

			// Prepare data
			int DataBufIndex = Context.Data.AddZeroed();
			BufferData& DataBuf = Context.Data[DataBufIndex];
			if (Sampler.Type == AnimSampler::TRANSLATION)
			{
				// Translation track
				DataBuf.Setup(NumKeys, "VEC3", BufferData::FLOAT, sizeof(CVec3));
				for (int i = 0; i < NumKeys; i++)
				{
					CVec3 Pos = Sampler.Track->KeyPos[i];
					TransformPosition(Pos);
					DataBuf.Put(Pos);
				}
			}
			else
			{
				// Rotation track
				DataBuf.Setup(NumKeys, "VEC4", BufferData::FLOAT, sizeof(CQuat));
				for (int i = 0; i < NumKeys; i++)
				{
					CQuat Rot = Sampler.Track->KeyQuat[i];
					TransformRotation(Rot);
					if (Sampler.BoneNodeIndex - FIRST_BONE_NODE == 0)
					{
						Rot.Conjugate();
					}
					DataBuf.Put(Rot);
				}
			}

			// Try to reuse data block as well
			DataBufIndex = Context.GetFinalIndexForLastBlock(FirstDataIndex);

			// Write glTF info
			Ar.Printf(
				"        { \"input\" : %d, \"output\" : %d }%s\n",
				TimeBufIndex, DataBufIndex, SamplerIndex == Samplers.Num()-1 ? "" : ","
			);
		}
		Ar.Printf("      ]\n");

		Ar.Printf("    }%s\n", SeqIndex == Anim->Sequences.Num()-1 ? "" : ",");
	}

	Ar.Printf("  ],\n");

	unguard;
}

static void ExportMeshLod(GLTFExportContext& Context, const CBaseMeshLod& Lod, const CMeshVertex* Verts, FArchive& Ar, FArchive& Ar2)
{
	guard(ExportMeshLod);

	// Opening brace
	Ar.Printf("{\n");

	// Asset
	Ar.Printf(
		"  \"asset\" : {\n"
		"    \"generator\" : \"UE Viewer (umodel) build %s\",\n"
		"    \"version\" : \"2.0\"\n"
		"  },\n",
		STR(GIT_REVISION));

	// Scene
	Ar.Printf(
		"  \"scene\" : 0,\n"
		"  \"scenes\" : [\n"
		"    {\n"
		"      \"nodes\" : [ 0 ]\n"
		"    }\n"
		"  ],\n"
	);

	// Nodes
	if (!Context.IsSkeletal())
	{
		Ar.Printf(
			"  \"nodes\" : [\n"
			"    {\n"
			"      \"name\" : \"%s\",\n"
			"      \"mesh\" : 0\n"
			"    }\n"
			"  ],\n",
			Context.MeshName
		);
	}
	else
	{
		ExportSkinData(Context, static_cast<const CSkelMeshLod&>(Lod), Ar);
	}

	// Materials
	Ar.Printf("  \"materials\" : [\n");
	for (int i = 0; i < Lod.Sections.Num(); i++)
	{
		ExportMaterial(Lod.Sections[i].Material, Context, Ar, i, i == Lod.Sections.Num() - 1);
	}
	Ar.Printf("  ],\n");

	// Textures and samplers referenced by the materials above. Empty arrays are
	// not valid glTF (array properties require at least one item), so omit them
	// when no material has an exportable texture.
	if (Context.Textures.Num())
	{
		Ar.Printf("  \"images\" : [\n");
		for (int i = 0; i < Context.Textures.Num(); i++)
		{
			Ar.Printf("    { \"uri\" : \"textures/%s\" }%s\n",
				Context.Textures[i].FileName,
				i == Context.Textures.Num() - 1 ? "" : ",");
		}
		Ar.Printf("  ],\n");

		Ar.Printf("  \"textures\" : [\n");
		for (int i = 0; i < Context.Textures.Num(); i++)
		{
			Ar.Printf("    { \"sampler\" : 0, \"source\" : %d }%s\n",
				i, i == Context.Textures.Num() - 1 ? "" : ",");
		}
		Ar.Printf("  ],\n");

		Ar.Printf(
			"  \"samplers\" : [\n"
			"    { \"magFilter\" : 9729, \"minFilter\" : 9987, \"wrapS\" : 10497, \"wrapT\" : 10497 }\n"
			"  ],\n"
		);
	}

	// Meshes
	Ar.Printf(
		"  \"meshes\" : [\n"
		"    {\n"
		"      \"primitives\" : [\n"
	);
	for (int i = 0; i < Lod.Sections.Num(); i++)
	{
		ExportSection(Context, Lod, Verts, i, Ar);
	}
	Ar.Printf(
		"      ],\n"
		"      \"name\" : \"%s\"\n"
		"    }\n"
		"  ],\n",
		Context.MeshName
	);

	// Write animations (may live on the mesh's skeleton rather than the mesh)
	if (Context.IsSkeletal() && Context.Anim && Context.Anim->Sequences.Num() > 0)
	{
		ExportAnimations(Context, Context.Anim, Ar);
	}

	// Write buffers
	int bufferLength = 0;
	for (int i = 0; i < Context.Data.Num(); i++)
	{
		bufferLength += Context.Data[i].DataSize;
	}

	Ar.Printf(
		"  \"buffers\" : [\n"
		"    {\n"
		"      \"uri\" : \"%s.bin\",\n"
		"      \"byteLength\" : %d\n"
		"    }\n"
		"  ],\n",
		Context.MeshName, bufferLength
	);

	// Write bufferViews
	Ar.Printf(
		"  \"bufferViews\" : [\n"
	);
	int bufferOffset = 0;
	for (int i = 0; i < Context.Data.Num(); i++)
	{
		const BufferData& B = Context.Data[i];
		Ar.Printf(
			"    {\n"
			"      \"buffer\" : 0,\n"
			"      \"byteOffset\" : %d,\n"
			"      \"byteLength\" : %d\n"
			"    }%s\n",
			bufferOffset,
			B.DataSize,
			i == (Context.Data.Num()-1) ? "" : ","
		);
		bufferOffset += B.DataSize;
	}
	Ar.Printf(
		"  ],\n"
	);

	// Write accessors
	Ar.Printf(
		"  \"accessors\" : [\n"
	);
	for (int i = 0; i < Context.Data.Num(); i++)
	{
		const BufferData& B = Context.Data[i];
		Ar.Printf(
			"    {\n"
			"      \"bufferView\" : %d,\n",
			i
		);
		if (B.bNormalized)
		{
			Ar.Printf("      \"normalized\" : true,\n");
		}
		if (B.BoundsMin.Len())
		{
			Ar.Printf(
				"      \"min\" : %s,\n"
				"      \"max\" : %s,\n",
				*B.BoundsMin, *B.BoundsMax
			);
		}
		Ar.Printf(
			"      \"componentType\" : %d,\n"
			"      \"count\" : %d,\n"
			"      \"type\" : \"%s\"\n"
			"    }%s\n",
			B.ComponentType,
			B.Count,
			B.Type,
			i == (Context.Data.Num()-1) ? "" : ","
		);
	}
	Ar.Printf(
		"  ]\n"
	);

	// Write binary data
	guard(WriteBIN);
	for (int i = 0; i < Context.Data.Num(); i++)
	{
		const BufferData& B = Context.Data[i];
#if MAX_DEBUG
		assert(B.FillCount == B.Count);
#endif
		Ar2.Serialize(B.Data, B.DataSize);
	}
	unguard;

	// Closing brace
	Ar.Printf("}\n");

	unguard;
}

template<typename LodType>
static void ExportGLTFTexturesForLods(const UObject* MeshObject, const TArray<LodType>& Lods)
{
	if (!MeshObject || !Lods.Num())
		return;

	GLTFExportContext Context;
	Context.MeshObject = MeshObject;
	if (GExportFlat)
		appStrncpyz(Context.TextureFolder, GetExportPath(MeshObject), ARRAY_COUNT(Context.TextureFolder));
	else
		appSprintf(ARRAY_ARG(Context.TextureFolder), "%s/textures", GetExportPath(MeshObject));
	appMakeDirectory(Context.TextureFolder);

	TArray<const UUnrealMaterial*> Materials;
	for (int LodIndex = 0; LodIndex < Lods.Num(); LodIndex++)
	{
		const CBaseMeshLod& Lod = Lods[LodIndex];
		for (int SectionIndex = 0; SectionIndex < Lod.Sections.Num(); SectionIndex++)
		{
			const UUnrealMaterial* Mat = Lod.Sections[SectionIndex].Material;
			if (Mat)
				Materials.AddUnique(Mat);
		}
	}

	for (int i = 0; i < Materials.Num(); i++)
	{
		GLTFMaterialTextures Textures;
		CollectMaterialTextures(Materials[i], Textures);
		for (int j = 0; j < Textures.All.Num(); j++)
			ExportGLTFTexture(Context, Textures.All[j]);
	}
}

void ExportSkeletalMeshTextures(const CSkeletalMesh* Mesh)
{
	if (Mesh)
		ExportGLTFTexturesForLods(Mesh->OriginalMesh, Mesh->Lods);
}

void ExportStaticMeshTextures(const CStaticMesh* Mesh)
{
	if (Mesh)
		ExportGLTFTexturesForLods(Mesh->OriginalMesh, Mesh->Lods);
}

static const CAnimSet* ResolveGLTFAnimSet(const CSkeletalMesh* Mesh)
{
	if (!Mesh) return NULL;
	if (Mesh->Anim) return Mesh->Anim;
#if UNREAL4
	// The viewer loads full-body clips through the mesh's USkeleton; the
	// converted mesh itself only carries them for some game families.
	if (Mesh->OriginalMesh && Mesh->OriginalMesh->IsA("SkeletalMesh4"))
	{
		const USkeletalMesh4* RawMesh = static_cast<const USkeletalMesh4*>(Mesh->OriginalMesh);
		if (RawMesh->Skeleton && RawMesh->Skeleton->ConvertedAnim)
			return RawMesh->Skeleton->ConvertedAnim;
	}
#endif
	return NULL;
}

void ExportSkeletalMeshGLTF(const CSkeletalMesh* Mesh)
{
	guard(ExportSkeletalMeshGLTF);

	const UObject *OriginalMesh = Mesh->OriginalMesh;
	if (!Mesh->Lods.Num())
	{
		appNotify("Mesh %s has 0 lods", OriginalMesh->Name);
		return;
	}

	int MaxLod = (GExportLods) ? Mesh->Lods.Num() : 1;
	for (int Lod = 0; Lod < MaxLod; Lod++)
	{
		char suffix[32];
		suffix[0] = 0;
		if (Lod > 0)
		{
			appSprintf(ARRAY_ARG(suffix), "_Lod%d", Lod);
		}
		char meshName[256];
		appSprintf(ARRAY_ARG(meshName), "%s%s", OriginalMesh->Name, suffix);

		FArchive* Ar = CreateExportArchive(OriginalMesh, EFileArchiveOptions::TextFile, "%s.gltf", meshName);
		if (Ar)
		{
			GLTFExportContext Context;
			Context.MeshName = meshName;
			Context.MeshObject = OriginalMesh;
			Context.SkelMesh = Mesh;
			Context.Anim = ResolveGLTFAnimSet(Mesh);
			if (GExportFlat)
				appStrncpyz(Context.TextureFolder, GetExportPath(OriginalMesh), ARRAY_COUNT(Context.TextureFolder));
			else
				appSprintf(ARRAY_ARG(Context.TextureFolder), "%s/textures", GetExportPath(OriginalMesh));
			appMakeDirectory(Context.TextureFolder);

			FArchive* Ar2 = CreateExportArchive(OriginalMesh, EFileArchiveOptions::Default, "%s.bin", meshName);
			assert(Ar2);
			ExportMeshLod(Context, Mesh->Lods[Lod], Mesh->Lods[Lod].Verts, *Ar, *Ar2);
			delete Ar;
			delete Ar2;
		}
	}

	unguard;
}

void ExportStaticMeshGLTF(const CStaticMesh* Mesh)
{
	guard(ExportStaticMeshGLTF);

	UObject *OriginalMesh = Mesh->OriginalMesh;
	if (!Mesh->Lods.Num())
	{
		appNotify("Mesh %s has 0 lods", OriginalMesh->Name);
		return;
	}

	int MaxLod = (GExportLods) ? Mesh->Lods.Num() : 1;
	for (int Lod = 0; Lod < MaxLod; Lod++)
	{
		char suffix[32];
		suffix[0] = 0;
		if (Lod > 0)
		{
			appSprintf(ARRAY_ARG(suffix), "_Lod%d", Lod);
		}
		char meshName[256];
		appSprintf(ARRAY_ARG(meshName), "%s%s", OriginalMesh->Name, suffix);

		FArchive* Ar = CreateExportArchive(OriginalMesh, EFileArchiveOptions::TextFile, "%s.gltf", meshName);
		if (Ar)
		{
			GLTFExportContext Context;
			Context.MeshName = meshName;
			Context.MeshObject = OriginalMesh;
			Context.StatMesh = Mesh;
			if (GExportFlat)
				appStrncpyz(Context.TextureFolder, GetExportPath(OriginalMesh), ARRAY_COUNT(Context.TextureFolder));
			else
				appSprintf(ARRAY_ARG(Context.TextureFolder), "%s/textures", GetExportPath(OriginalMesh));
			appMakeDirectory(Context.TextureFolder);

			FArchive* Ar2 = CreateExportArchive(OriginalMesh, EFileArchiveOptions::Default, "%s.bin", meshName);
			assert(Ar2);
			ExportMeshLod(Context, Mesh->Lods[Lod], Mesh->Lods[Lod].Verts, *Ar, *Ar2);
			delete Ar;
			delete Ar2;
		}
	}

	unguard;
}
