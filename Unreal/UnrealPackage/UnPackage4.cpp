#include "Core.h"

#if UNREAL4

#include "UnCore.h"
#include "UnPackage.h"
#include "UE4Version.h"
#include "UE5Version.h"

#include "FileSystem/GameFileSystem.h"		// just required for next header
#include "FileSystem/IOStoreFileSystem.h"	// for FindPackageById()

struct FEnumCustomVersion
{
	int32			Tag;
	int32			Version;

	friend FArchive& operator<<(FArchive& Ar, FEnumCustomVersion& V)
	{
		return Ar << V.Tag << V.Version;
	}
};

struct FGuidCustomVersion
{
	FGuid			Key;
	int32			Version;
	FString			FriendlyName;

	friend FArchive& operator<<(FArchive& Ar, FGuidCustomVersion& V)
	{
		return Ar << V.Key << V.Version << V.FriendlyName;
	}
};

void FCustomVersionContainer::Serialize(FArchive& Ar, int LegacyVersion)
{
	if (LegacyVersion == -2)
	{
		// Before 4.0 release: ECustomVersionSerializationFormat::Enums in Core/Private/Serialization/CustomVersion.cpp
		TArray<FEnumCustomVersion> VersionsEnum;
		Ar << VersionsEnum;
	}
	else if (LegacyVersion < -2 && LegacyVersion >= -5)
	{
		// 4.0 .. 4.10: ECustomVersionSerializationFormat::Guids
		TArray<FGuidCustomVersion> VersionsGuid;
		Ar << VersionsGuid;
	}
	else
	{
		// Starting with 4.11: ECustomVersionSerializationFormat::Optimized
		Ar << Versions;
	}
}

int GetUE4CustomVersion(const FArchive& Ar, const FGuid& Guid)
{
	guard(GetUE4CustomVersion);

	const UnPackage* Package = Ar.CastTo<UnPackage>();
	if (!Package)
		return -1;

	const FPackageFileSummary &S = Package->Summary;
	for (int i = 0; i < S.CustomVersionContainer.Versions.Num(); i++)
	{
		const FCustomVersion& V = S.CustomVersionContainer.Versions[i];
		if (V.Key == Guid)
		{
			return V.Version;
		}
	}
	return -1;

	unguard;
}

void FPackageFileSummary::Serialize4(FArchive &Ar)
{
	guard(FPackageFileSummary::Serialize4);

	// LegacyVersion: contains negative value.
	// LegacyVersion to engine version map:
	static const int legacyVerToEngineVer[] =
	{
		-1,		// -1
		-1,		// -2 -> older than UE4.0, no mapping
		0,		// -3 -> UE4.0
		7,		// -4 -> UE4.7
		7,		// -5 ...
		11,		// -6
		14,		// -7
		// add new versions above this line
		LATEST_SUPPORTED_UE4_VERSION+1				// this line here is just to make code below simpler
	};

	static const int LatestSupportedLegacyVer = (int) -ARRAY_COUNT(legacyVerToEngineVer)+1;
//	appPrintf("%d -> %d %d < %d\n", LegacyVersion, -LegacyVersion - 1, legacyVerToEngineVer[-LegacyVersion - 1], LatestSupportedLegacyVer);
	if (LegacyVersion < LatestSupportedLegacyVer || LegacyVersion >= -1)	// -2 is supported
		appError("UE4 LegacyVersion: unsupported value %d", LegacyVersion);

	IsUnversioned = false;

	// read versions
	int32 VersionUE3, Version, LicenseeVersion;		// note: using int32 instead of uint16 as in UE1-UE3
	if (LegacyVersion != -4)						// UE4 had some changes for version -4, but these changes were reverted in -5 due to some problems
		Ar << VersionUE3;
	Ar << Version << LicenseeVersion;
	// VersionUE3 is ignored
	assert((Version & ~0xFFFF) == 0);
	assert((LicenseeVersion & ~0xFFFF) == 0);
	FileVersion     = Version & 0xFFFF;
	LicenseeVersion = LicenseeVersion & 0xFFFF;

	// store file version to archive
	Ar.ArVer         = FileVersion;
	Ar.ArLicenseeVer = LicenseeVersion;

	if (FileVersion == 0 && LicenseeVersion == 0)
		IsUnversioned = true;

	if (IsUnversioned && GForceGame == GAME_UNKNOWN)
	{
		int ver = -LegacyVersion - 1;
		int verMin = legacyVerToEngineVer[ver];
		int verMax = legacyVerToEngineVer[ver+1] - 1;
		int selectedVersion;
		if (verMax < verMin)
		{
			// if LegacyVersion exactly matches single engine version, don't show any UI
			selectedVersion = verMin;
		}
		else
		{
			// display UI if it is supported
			selectedVersion = UE4UnversionedPackage(verMin, verMax);
			assert(selectedVersion >= 0 && selectedVersion <= LATEST_SUPPORTED_UE4_VERSION);
		}
		GForceGame = GAME_UE4(selectedVersion);
	}

	// detect game
	Ar.DetectGame();
	Ar.OverrideVersion();

	if (LegacyVersion <= -2)
	{
		// CustomVersions array - not serialized to unversioned packages, and UE4 always consider
		// all custom versions to use highest available value. However this is used for versioned
		// packages: engine starts to use custom versions heavily starting with 4.12.
		CustomVersionContainer.Serialize(Ar, LegacyVersion);
	}

	// Conan Exiles: has TArray<int32[5]> inserted here. Also it has int32=0 before Tag

	Ar << HeadersSize;
	Ar << PackageGroup;
	Ar << PackageFlags;

	Ar << NameCount << NameOffset;

	if (Ar.ArVer >= VER_UE4_ADDED_PACKAGE_SUMMARY_LOCALIZATION_ID && Ar.ContainsEditorData())
	{
		FString LocalizationId;
		Ar << LocalizationId;
	}

	if (Ar.ArVer >= VER_UE4_SERIALIZE_TEXT_IN_PACKAGES)
	{
		int32 GatherableTextDataCount, GatherableTextDataOffset;
		Ar << GatherableTextDataCount << GatherableTextDataOffset;
	}

	Ar << ExportCount << ExportOffset << ImportCount << ImportOffset;
	Ar << DependsOffset;

	if (Ar.ArVer >= VER_UE4_ADD_STRING_ASSET_REFERENCES_MAP)
	{
		int32 StringAssetReferencesCount, StringAssetReferencesOffset;
		Ar << StringAssetReferencesCount << StringAssetReferencesOffset;
	}

	if (Ar.ArVer >= VER_UE4_ADDED_SEARCHABLE_NAMES)
	{
		int32 SearchableNamesOffset;
		Ar << SearchableNamesOffset;
	}

	// there's a thumbnail table in source packages with following layout
	// * package headers
	// * thumbnail data - sequence of FObjectThumbnail
	// * thumbnail metadata - array of small headers pointed to 'thumbnail data' objects
	//   (this metadata is what FPackageFileSummary::ThumbnailTableOffset points to)
	int32 ThumbnailTableOffset;
	Ar << ThumbnailTableOffset;

	// guid
	Ar << Guid;

	if (Ar.ContainsEditorData())
	{
		if (Ar.ArVer >= VER_UE4_ADDED_PACKAGE_OWNER)
		{
			FGuid PersistentGuid;
			Ar << PersistentGuid;
		}

		if (Ar.ArVer >= VER_UE4_ADDED_PACKAGE_OWNER && Ar.ArVer < VER_UE4_NON_OUTER_PACKAGE_IMPORT)
		{
			FGuid OwnerPersistentGuid;
			Ar << OwnerPersistentGuid;
		}
	}

	// generations
	int32 Count;
	Ar << Count;
	Generations.Empty(Count);
	Generations.AddZeroed(Count);
	for (int i = 0; i < Count; i++)
		Ar << Generations[i];

	// engine version
	if (Ar.ArVer >= VER_UE4_ENGINE_VERSION_OBJECT)
	{
		FEngineVersion engineVersion; // empty for cooked packages, so don't store it anywhere ...
		Ar << engineVersion;
#if DEBUG_PACKAGE
		appPrintf("version: %d.%d.%d changelist %d (branch %s)\n", engineVersion.Major, engineVersion.Minor, engineVersion.Patch,
			engineVersion.Changelist, *engineVersion.Branch);
#endif
	}
	else
	{
		int32 changelist;
		Ar << changelist;
	}

	if (Ar.ArVer >= VER_UE4_PACKAGE_SUMMARY_HAS_COMPATIBLE_ENGINE_VERSION)
	{
		FEngineVersion CompatibleVersion;
		Ar << CompatibleVersion;
	}

	// compression structures
	Ar << CompressionFlags;
	Ar << CompressedChunks;

	int32 PackageSource;
	Ar << PackageSource;

#if ARK
	// Ark: Survival Evolved - starting with some version (March 2018?), serializaiton requires this:
	if (Ar.Game == GAME_Ark && Ar.ArLicenseeVer >= 10)
	{
		int64 unk;		// it seems this value is always 0x1234
		Ar << unk;
	}
#endif // ARK

	TArray<FString> AdditionalPackagesToCook;
	Ar << AdditionalPackagesToCook;

	if (LegacyVersion > -7)
	{
		int32 NumTextureAllocations;
		Ar << NumTextureAllocations;
		assert(NumTextureAllocations == 0); // actually this was an array before
	}

	if (Ar.ArVer >= VER_UE4_ASSET_REGISTRY_TAGS)
	{
		int32 AssetRegistryDataOffset;
		Ar << AssetRegistryDataOffset;
	}

#if GEARS4 || SEAOFTHIEVES
	if (Ar.Game == GAME_Gears4 || Ar.Game == GAME_SeaOfThieves) Ar.Seek(Ar.Tell()+6); // no idea what happens inside
#endif // GEARS4 || SEAOFTHIEVES

	if (Ar.ArVer >= VER_UE4_SUMMARY_HAS_BULKDATA_OFFSET)
	{
		Ar << BulkDataStartOffset;
//		appPrintf("Bulk offset: %llX\n", BulkDataStartOffset);
	}

	//!! other fields - useless for now

	unguard;
}

void FObjectExport::Serialize4(FArchive &Ar)
{
	guard(FObjectExport::Serialize4);

#if USE_COMPACT_PACKAGE_STRUCTS
	// locally declare FObjectImport data which are stripped
	int32		SuperIndex;
	uint32		ObjectFlags;
	int32		Archetype;
	TArray<int32> NetObjectCount;
	FGuid		Guid;
	int32		PackageFlags;
	int32		TemplateIndex;
#endif // USE_COMPACT_PACKAGE_STRUCTS

	Ar << ClassIndex << SuperIndex;
	if (Ar.ArVer >= VER_UE4_TemplateIndex_IN_COOKED_EXPORTS) Ar << TemplateIndex;
	Ar << PackageIndex << ObjectName;
	if (Ar.ArVer < VER_UE4_REMOVE_ARCHETYPE_INDEX_FROM_LINKER_TABLES) Ar << Archetype;

	Ar << ObjectFlags;

	if (Ar.ArVer < VER_UE4_64BIT_EXPORTMAP_SERIALSIZES)
	{
		Ar << SerialSize << SerialOffset;
	}
	else
	{
		// 64-bit offsets
		int64 SerialSize64, SerialOffset64;
		Ar << SerialSize64 << SerialOffset64;
		//!! perhaps use uint32 for size/offset, but should review all relative code to not send negative values due to casting of uint32 to int32
		//!! currently limited by 0x80000000
		assert(SerialSize64 < 0x80000000);
		assert(SerialOffset64 < 0x80000000);
		SerialSize = (int32)SerialSize64;
		SerialOffset = (int32)SerialOffset64;
	}

	bool bForcedExport, bNotForClient, bNotForServer;
	Ar << bForcedExport << bNotForClient << bNotForServer;
	if (Ar.IsLoading)
	{
		ExportFlags = bForcedExport ? EF_ForcedExport : 0;	//?? change this
	}

	if (Ar.ArVer < VER_UE4_REMOVE_NET_INDEX) Ar << NetObjectCount;

	Ar << Guid << PackageFlags;

	bool bNotForEditorGame;
	if (Ar.ArVer >= VER_UE4_LOAD_FOR_EDITOR_GAME)
		Ar << bNotForEditorGame;

	bool bIsAsset;
	if (Ar.ArVer >= VER_UE4_COOKED_ASSETS_IN_EDITOR_SUPPORT)
		Ar << bIsAsset;

	if (Ar.ArVer >= VER_UE4_PRELOAD_DEPENDENCIES_IN_COOKED_EXPORTS)
	{
		int32 FirstExportDependency, SerializationBeforeSerializationDependencies, CreateBeforeSerializationDependencies;
		int32 SerializationBeforeCreateDependencies, CreateBeforeCreateDependencies;
		Ar << FirstExportDependency << SerializationBeforeSerializationDependencies << CreateBeforeSerializationDependencies;
		Ar << SerializationBeforeCreateDependencies << CreateBeforeCreateDependencies;
	}

	unguard;
}

void UnPackage::LoadNameTable4()
{
	guard(UnPackage::LoadNameTable4);

	FStaticString<MAX_FNAME_LEN> nameStr;

	// Process version outside of the loop
	bool bHasNameHashes = (ArVer >= VER_UE4_NAME_HASHES_SERIALIZED);
#if GEARS4 || DAYSGONE
	if (Game == GAME_Gears4 || Game == GAME_DaysGone) bHasNameHashes = true;
#endif

	for (int i = 0; i < Summary.NameCount; i++)
	{
		guard(Name);

#if 1
		*this << nameStr;

		// Paragon has many names ended with '\n', so it's good idea to trim spaces
		nameStr.TrimStartAndEndInline();

		// Remember the name
		NameTable[i] = appStrdupPool(*nameStr);
#else
		char buf[MAX_FNAME_LEN];
		int32 Len;
		*this << Len;
		if (Len > 0)
		{
			this->Serialize(buf, Len);
		}
		else
		{
			// Unicode name: just make a dummy one and seek
			appSprintf(ARRAY_ARG(buf), "unicode_%d", i);
			this->Seek(this->Tell() - Len * 2);
		}
		NameTable[i] = appStrdupPool(buf);
#endif

		if (bHasNameHashes)
		{
#if 1
			this->Seek(this->Tell() + 4); // works faster
#else
			int16 NonCasePreservingHash, CasePreservingHash;
			*this << NonCasePreservingHash << CasePreservingHash;
#endif
		}

#if DEBUG_PACKAGE
		PKG_LOG("Name[%d]: \"%s\"\n", i, NameTable[i]);
#endif
		unguardf("%d", i);
	}

	unguard;
}

/*-----------------------------------------------------------------------------
	IO Store AsyncPackage
-----------------------------------------------------------------------------*/

struct FMappedName
{
	uint32 NameIndex;
	uint32 ExtraIndex;

	const char* ToString(const char** NameTable) const
	{
		if (ExtraIndex == 0)
			return NameTable[NameIndex];
		return appStrdupPool(va("%s_%d", NameTable[NameIndex], ExtraIndex - 1));
	}
};

struct FPackageObjectIndex
{
	uint64 Value;

	FORCEINLINE bool IsNull() const
	{
		return (Value >> 62) == 3; // FPackageObjectIndex::Null, original code check whole value to be -1
	}

	FORCEINLINE bool IsExport() const
	{
		return (Value >> 62) == 0; // FPackageObjectIndex::Export
	}

	FORCEINLINE bool IsScriptImport() const
	{
		return (Value >> 62) == 1;
	}

	FORCEINLINE bool IsImport() const
	{
		return (Value >> 62) == 2; // original function does '|| IsScriptImport()'
	}
};

struct FPackageSummary
{
	FMappedName Name;
	FMappedName SourceName;
	uint32 PackageFlags;
	uint32 CookedHeaderSize;
	int32 NameMapNamesOffset;
	int32 NameMapNamesSize;
	int32 NameMapHashesOffset;
	int32 NameMapHashesSize;
	int32 ImportMapOffset;
	int32 ExportMapOffset;
	int32 ExportBundlesOffset;
	int32 GraphDataOffset;
	int32 GraphDataSize;
	int32 Pad;
};

struct FExportMapEntry
{
	uint64 CookedSerialOffset;
	uint64 CookedSerialSize;
	FMappedName ObjectName;
	FPackageObjectIndex OuterIndex;
	FPackageObjectIndex ClassIndex;
	FPackageObjectIndex SuperIndex;
	FPackageObjectIndex TemplateIndex;
	FPackageObjectIndex GlobalImportIndex;
	uint32 ObjectFlags;	// EObjectFlags
	uint8 FilterFlags;	// EExportFilterFlags: client/server flags
	uint8 Pad[3];
};

struct FExportBundleHeader
{
	uint32 FirstEntryIndex;
	uint32 EntryCount;
};

struct FExportBundleEntry
{
	enum EExportCommandType
	{
		ExportCommandType_Create,
		ExportCommandType_Serialize,
	};
	uint32 LocalExportIndex;
	uint32 CommandType;
};

struct FScriptObjectEntry
{
	FMappedName ObjectName; // FMinimalName
	FPackageObjectIndex GlobalIndex;
	FPackageObjectIndex OuterIndex;
	FPackageObjectIndex CDOClassIndex;
};


struct FZenPackageSummary
{
	uint32 bHasVersioningInfo;
	uint32 HeaderSize;
	FMappedName Name;
	uint32 PackageFlags;
	uint32 CookedHeaderSize;
	int32 ImportedPublicExportHashesOffset;
	int32 ImportMapOffset;
	int32 ExportMapOffset;
	int32 ExportBundleEntriesOffset;
	int32 DependencyBundleHeadersOffset;
	int32 DependencyBundleEntriesOffset;
	int32 ImportedPackageNamesOffset;
};

struct FZenPackageCellOffsets
{
	int32 CellImportMapOffset;
	int32 CellExportMapOffset;
};

struct CImportTableErrorStats
{
	uint32 TotalPackages;
	uint32 MissedPackages;
	uint32 MissedImports;

	CImportTableErrorStats()
	: TotalPackages(0)
	, MissedPackages(0)
	, MissedImports(0)
	{}
};

static void LoadGraphData(const byte* Data, int DataSize, TArray<const CGameFileInfo*>& OutPackages, CImportTableErrorStats& Stats)
{
	guard(LoadGraphData);

	const byte* DataEnd = Data + DataSize;
	int32 PackageCount = *(int32*)Data;
	if (PackageCount == 0) return;
	Stats.TotalPackages += PackageCount;

	Data += sizeof(int32);
	OutPackages.Reserve(OutPackages.Num() + PackageCount);

	for (int PackageIndex = 0; PackageIndex < PackageCount; PackageIndex++)
	{
		FPackageId PackageId = *(FPackageId*)Data;
		Data += sizeof(FPackageId);
		int32 BundleCount = *(int32*)Data;
		Data += sizeof(int32);
		// Skip bundle information
		Data += BundleCount * (sizeof(int32) + sizeof(int32));

		// Find the package
		const CGameFileInfo* File = FindPackageById(PackageId);
		if (File)
		{
			OutPackages.Add(File);
		#if DEBUG_PACKAGE
			appPrintf("Depends: %s\n", *File->GetRelativeName());
		#endif
		}
		else
		{
		#if DEBUG_PACKAGE
			appPrintf("Can't locate package with Id %llX\n", PackageId);
		#endif
			Stats.MissedPackages++;
		}
	}

	assert(Data == DataEnd);

	unguard;
}

// Reference: AsyncLoading2.cpp, FAsyncPackage2::Event_ProcessPackageSummary()
void UnPackage::LoadPackageIoStore()
{
	guard(UnPackage::LoadPackageIoStore);

#if DEBUG_PACKAGE
	appPrintf("Loading AsyncPackage %s\n", *GetFilename());
#endif

	if ((Game & GAME_ENGINE) == GAME_UE5_BASE)
	{
		LoadPackageIoStore5();
		return;
	}

	FPackageSummary Sum;
	Loader->Serialize(&Sum, sizeof(Sum));

	Summary.PackageFlags = Sum.PackageFlags;

	// Validate the summary ranges before using them as sizes or offsets. A
	// malformed .uasset could otherwise ask for an arbitrary allocation or
	// make the code below read outside HeaderData.
	int64 fileSize = Loader->GetFileSize();
	int64 headerSize64;
	if (!CheckedAdd((int64)Sum.GraphDataOffset, (int64)Sum.GraphDataSize, headerSize64) ||
	    headerSize64 < (int64)sizeof(Sum) || headerSize64 > fileSize ||
	    headerSize64 > 0x7FFFFFFF)
	{
		appError("IOStore: invalid header size %d + %d (file %lld bytes)", Sum.GraphDataOffset, Sum.GraphDataSize, (long long)fileSize);
	}
	const int HeaderSize = (int)headerSize64;

	// Every sub-range must lie inside the header buffer.
	auto CheckRange = [HeaderSize](int offset, int size, const char* what)
	{
		if (offset < 0 || size < 0 || offset > HeaderSize || size > HeaderSize - offset)
			appError("IOStore: invalid %s offset/size %d/%d (header %d bytes)", what, offset, size, HeaderSize);
	};
	CheckRange(Sum.NameMapNamesOffset, Sum.NameMapNamesSize, "name map names");
	CheckRange(Sum.NameMapHashesOffset, Sum.NameMapHashesSize, "name map hashes");
	CheckRange(Sum.ImportMapOffset, 0, "import map");
	CheckRange(Sum.ExportMapOffset, 0, "export map");
	CheckRange(Sum.ExportBundlesOffset, 0, "export bundles");
	CheckRange(Sum.GraphDataOffset, Sum.GraphDataSize, "graph data");
	if (Sum.NameMapHashesSize < (int)sizeof(uint64))
		appError("IOStore: name map hash data is too small (%d bytes)", Sum.NameMapHashesSize);
	// Rewind Loader to zero and load whole header (including summary)
	byte* HeaderData = new byte[HeaderSize];
	Loader->Seek(0);
	Loader->Serialize(HeaderData, HeaderSize);

	FMemReader Reader(HeaderData, HeaderSize);
	Reader.SetupFrom(*Loader);

	// Load name table
	// Sum.NameMapHashesOffset points to 'uint64 HashVersion' followed by hashes.
	// Current HashVersion = 0xC1640000.
	int NameCount = Sum.NameMapHashesSize / sizeof(uint64) - 1;
	if (NameCount < 0)
		appError("IOStore: invalid name count %d", NameCount);
	LoadNameTableIoStore(HeaderData + Sum.NameMapNamesOffset, NameCount, Sum.NameMapNamesSize);

	// Process export bundles

	// Compute number of export bundle headers, so we could locate entries. In UE4, this information
	// is stored in global package store, we're not loading it. The idea: compute number of bundle entries
	// which could fit the buffer. The start iterating data from the start, with processing bundle headers.
	// When we'll get the number of bundle entries accumulated from headers matching the size of remaining
	// buffer, stop.
	const FExportBundleHeader* BundleHeaders = (FExportBundleHeader*)(HeaderData + Sum.ExportBundlesOffset);
	int RemainingBundleEntryCount = (Sum.GraphDataOffset - Sum.ExportBundlesOffset) / sizeof(FExportBundleEntry);
	int FoundBundlesCount = 0;
	const FExportBundleHeader* CurrentBundleHeader = BundleHeaders;
	while (FoundBundlesCount < RemainingBundleEntryCount)
	{
		// This location is occupied by header, so it is not a bundle entry
		RemainingBundleEntryCount--;
		FoundBundlesCount += CurrentBundleHeader->EntryCount;
		CurrentBundleHeader++;
	}
	assert(FoundBundlesCount == RemainingBundleEntryCount);
	// Load export bundles into arrays
	TArray<FExportBundleHeader> BundleHeadersArray;
	TArray<FExportBundleEntry> BundleEntriesArray;
	CopyArrayView(BundleHeadersArray, BundleHeaders, CurrentBundleHeader - BundleHeaders);
	CopyArrayView(BundleEntriesArray, (FExportBundleEntry*)CurrentBundleHeader, FoundBundlesCount);

	// Load export table
	// UE4 doesn't compute export count, it uses it from global package store
	int ExportTableSize = Sum.ExportBundlesOffset - Sum.ExportMapOffset;
	if (ExportTableSize < 0 || (ExportTableSize % (int)sizeof(FExportMapEntry)) != 0)
		appError("IOStore: invalid export table size %d", ExportTableSize);
	int ExportCount = ExportTableSize / sizeof(FExportMapEntry);
	LoadExportTableIoStore(HeaderData + Sum.ExportMapOffset, ExportCount, ExportTableSize, HeaderSize, BundleHeadersArray, BundleEntriesArray);

	// Load import table
	// Should scan graph first to get list of packages we depends on
	TStaticArray<const CGameFileInfo*, 32> ImportPackages;
	CImportTableErrorStats ErrorStats;
	LoadGraphData(HeaderData + Sum.GraphDataOffset, Sum.GraphDataSize, ImportPackages, ErrorStats);
	int ImportMapSize = Sum.ExportMapOffset - Sum.ImportMapOffset;
	if (ImportMapSize < 0 || (ImportMapSize % (int)sizeof(FPackageObjectIndex)) != 0)
		appError("IOStore: invalid import table size %d", ImportMapSize);
	int ImportCount = ImportMapSize / sizeof(FPackageObjectIndex);
	LoadImportTableIoStore(HeaderData + Sum.ImportMapOffset, ImportCount, ImportPackages, ErrorStats);

	// All headers were processed, delete the buffer
	delete[] HeaderData;

	if (ErrorStats.MissedPackages && ErrorStats.MissedImports)
	{
		appPrintf("%s: missed %d imports from %d/%d unknown packages\n",
			*GetFilename(),
			ErrorStats.MissedImports, ErrorStats.MissedPackages, ErrorStats.TotalPackages);
	}

	// Replace loader, so we'll be able to adjust offset in UnPackage::SetupReader()
	FArchive* NewLoader = new FReaderWrapper(Loader, 0);
	NewLoader->SetupFrom(*this);
	Loader = NewLoader;

	unguard;
}

// Forward
const char* FindScriptEntryName(const FPackageObjectIndex& ObjectIndex);

void UnPackage::LoadImportTableIoStore5(const byte* Data, int ImportCount, const TArray<uint64>& ImportedIds, CImportTableErrorStats& ErrorStats)
{
	guard(UnPackage::LoadImportTableIoStore5);

	ImportTable = new FObjectImport[ImportCount];
	memset(ImportTable, 0, sizeof(FObjectImport) * ImportCount);
	Summary.ImportCount = ImportCount;
	const FPackageObjectIndex* ImportMap = (const FPackageObjectIndex*)Data;

	// Load dependency packages (indexed like ImportedIds)
	TArray<UnPackage*> ImportedPackages;
	ImportedPackages.Empty(ImportedIds.Num());
	for (int i = 0; i < ImportedIds.Num(); i++)
	{
		const CGameFileInfo* f = FindPackageById(ImportedIds[i]);
		if (f && f != FileInfo)
		{
			ImportedPackages.Add(UnPackage::LoadPackage(f, true));
		}
		else
		{
			ImportedPackages.Add(NULL);
			ErrorStats.MissedPackages++;
		}
	}
	ErrorStats.TotalPackages = ImportedIds.Num();

	TArray<int32> AllocatedPackageImports;
	AllocatedPackageImports.Empty(ImportedIds.Num());
	for (int i = 0; i < ImportedIds.Num(); i++) AllocatedPackageImports.Add(-1);

	auto GetPackageImportIndex = [&](int pkgIndex) -> int
	{
		if (pkgIndex < 0 || pkgIndex >= AllocatedPackageImports.Num()) return -1;
		int existing = AllocatedPackageImports[pkgIndex];
		if (existing >= 0) return existing;
		int slot = -1;
		for (int j = 0; j < ImportCount; j++)
		{
			if (ImportMap[j].IsNull() && ImportTable[j].ObjectName.Str == NULL && ImportTable[j].ClassName.Str == NULL)
			{
				slot = j;
				break;
			}
		}
		if (slot < 0) return -1;
		const CGameFileInfo* f = FindPackageById(ImportedIds[pkgIndex]);
		FString relName;
		if (f) f->GetRelativeName(relName);
		else relName = va("package_%llX", ImportedIds[pkgIndex]);
		char* ext = strrchr(&relName[0], '.');
		if (ext) *ext = 0;
		FObjectImport& PkgImp = ImportTable[slot];
		PkgImp.ObjectName.Str = appStrdupPool(*relName);
		PkgImp.ClassName.Str = "Package";
		PkgImp.PackageIndex = 0;
		AllocatedPackageImports[pkgIndex] = slot;
		return slot;
	};

	for (int ImportIndex = 0; ImportIndex < ImportCount; ImportIndex++)
	{
		const FPackageObjectIndex& ObjectIndex = ImportMap[ImportIndex];
		FObjectImport& Imp = ImportTable[ImportIndex];
		if (ObjectIndex.IsNull()) continue;

		if (ObjectIndex.IsScriptImport())
		{
			const char* Name = FindScriptEntryName(ObjectIndex);
			Imp.ObjectName.Str = Name;
			Imp.ClassName.Str = Name[0] == '/' ? "Package" : "Class";
			Imp.PackageIndex = 0;
		}
		else if (ObjectIndex.IsImport())
		{
			uint64 Value = ObjectIndex.Value & ((1ULL << 62) - 1);
			uint32 PackageIndex = (uint32)(Value >> 32);
			uint32 HashIndex = (uint32)ObjectIndex.Value;
			if (HashIndex >= (uint32)ImportedPublicExportHashes.Num() || PackageIndex >= (uint32)ImportedPackages.Num() || !ImportedPackages[PackageIndex])
			{
				ErrorStats.MissedImports++;
				continue;
			}
			uint64 ExportHash = ImportedPublicExportHashes[HashIndex];
			UnPackage* TargetPkg = ImportedPackages[PackageIndex];
			int FoundExport = -1;
			for (int j = 0; j < TargetPkg->ExportPublicHashes.Num(); j++)
			{
				if (TargetPkg->ExportPublicHashes[j] == ExportHash)
				{
					FoundExport = j;
					break;
				}
			}
			if (FoundExport >= 0)
			{
				const FObjectExport& E = TargetPkg->ExportTable[FoundExport];
				Imp.ObjectName.Str = *E.ObjectName;
				Imp.ClassName.Str = TargetPkg->GetClassNameFor(E);
				int Slot = GetPackageImportIndex((int)PackageIndex);
				Imp.PackageIndex = (Slot >= 0) ? (-Slot - 1) : 0;
			}
			else
			{
				ErrorStats.MissedImports++;
			}
		}
	}

	unguard;
}

// Reference: IoPackage.cs (CUE4Parse) - UE5 Zen IoStore package reader
void UnPackage::LoadPackageIoStore5()
{
	guard(UnPackage::LoadPackageIoStore5);

	FZenPackageSummary Sum;
	uint32 ZenVersion = 0;
	Loader->SetupFrom(*this);
	Loader->ArVer = 522;
	Loader->Serialize(&Sum, sizeof(Sum));
	Summary.PackageFlags = Sum.PackageFlags;

	// Versioning info
	if (Sum.bHasVersioningInfo != 0)
	{
		ZenVersion = 0;
		int32 FileVersionUE4 = 0, FileVersionUE5 = 0, Licensee = 0;
		Loader->Serialize(&ZenVersion, sizeof(ZenVersion));
		Loader->Serialize(&FileVersionUE4, sizeof(FileVersionUE4));
		Loader->Serialize(&FileVersionUE5, sizeof(FileVersionUE5));
		Loader->Serialize(&Licensee, sizeof(Licensee));
		ArVer = Loader->ArVer = FileVersionUE4;
		ArVerUE5 = Loader->ArVerUE5 = FileVersionUE5;
		ArLicenseeVer = Loader->ArLicenseeVer = Licensee;
		Summary.CustomVersionContainer.Serialize(*Loader, -6);
	}
	else
	{
		Summary.IsUnversioned = true;
		if (Game == GAME_SilverPalace)
		{
			ArVer = Loader->ArVer = 522;
			ArVerUE5 = Loader->ArVerUE5 = (int)EUnrealEngineObjectUE5Version::IMPORT_TYPE_HIERARCHIES;
		}
	}

	// Cell offsets
	FZenPackageCellOffsets CellOffsets;
	if (ArVerUE5 >= (int)EUnrealEngineObjectUE5Version::VERSE_CELLS)
	{
		Loader->Serialize(&CellOffsets, sizeof(CellOffsets));
	}
	else
	{
		CellOffsets.CellImportMapOffset = Sum.ExportBundleEntriesOffset;
		CellOffsets.CellExportMapOffset = Sum.ExportBundleEntriesOffset;
	}

	// Name map follows immediately
	int NameBatchOffset = Loader->Tell();

	int HeaderSize = (int)Sum.HeaderSize;
	if (HeaderSize <= 0 || HeaderSize > Loader->GetFileSize())
		appError("Package %s: invalid Zen header size %d", *GetFilename(), HeaderSize);
	byte* HeaderData = new byte[HeaderSize];
	Loader->Seek(0);
	Loader->Serialize(HeaderData, HeaderSize);

	int Consumed = 0;
	LoadNameTableZen(HeaderData + NameBatchOffset, HeaderSize - NameBatchOffset, Consumed);

	// UE5.4 package header bulk data lookup table (Zen < InlineBulkDataSection)
	bool bHasInlineBulkDataSection = (!Summary.IsUnversioned && ZenVersion >= (uint32)EZenPackageVersion::ZEN_InlineBulkDataSection);
	if (!bHasInlineBulkDataSection && ArVerUE5 >= (int)EUnrealEngineObjectUE5Version::DATA_RESOURCES && Game >= GAME_UE5(4))
	{
		int MapPos = NameBatchOffset + Consumed;
		Loader->Seek(MapPos);
		uint64 Pad = 0;
		Loader->Serialize(&Pad, 8);
		MapPos += 8;
		if (Pad <= 1024)
		{
			MapPos += (int)Pad;
			Loader->Seek(MapPos);
			int64 BulkMapSize = 0;
			Loader->Serialize(&BulkMapSize, 8);
			if (BulkMapSize > 0 && BulkMapSize < 64 * 1024 * 1024)
			{
				int Count = (int)(BulkMapSize / sizeof(FZenBulkDataLookupEntry));
				BulkDataLookupTable = new FZenBulkDataLookupEntry[Count];
				BulkDataLookupCount = Count;
				Loader->Serialize(BulkDataLookupTable, Count * sizeof(FZenBulkDataLookupEntry));
			}
		}
	}

	// Imported public export hashes
	int HashCount = (Sum.ImportMapOffset - Sum.ImportedPublicExportHashesOffset) / (int)sizeof(uint64);
	if (HashCount > 0 && Sum.ImportedPublicExportHashesOffset >= 0 && (Sum.ImportedPublicExportHashesOffset + HashCount * 8) <= HeaderSize)
	{
		ImportedPublicExportHashes.SetNum(HashCount);
		memcpy(ImportedPublicExportHashes.GetData(), HeaderData + Sum.ImportedPublicExportHashesOffset, HashCount * sizeof(uint64));
	}

	// Import / export tables
	int ImportCount = (Sum.ExportMapOffset - Sum.ImportMapOffset) / (int)sizeof(FPackageObjectIndex);
	if (ImportCount < 0) ImportCount = 0;
	Summary.ImportCount = ImportCount;

	int ExportCount = (CellOffsets.CellImportMapOffset - Sum.ExportMapOffset) / (int)sizeof(FExportMapEntry);
	if (ExportCount < 0) ExportCount = 0;
	LoadExportTableIoStore5(HeaderData + Sum.ExportMapOffset, ExportCount, HeaderSize);

	// Resolve imports via container header store entries (UE5 public export hashes)
	if (ImportCount > 0)
	{
		CImportTableErrorStats ErrorStats;
		TArray<FPackageId> ImportedIds;
		FIOStoreFileSystem* vfs = (FileInfo && FileInfo->IsIOStoreFile() && FileInfo->FileSystem) ? (FIOStoreFileSystem*)FileInfo->FileSystem : NULL;
		FPackageId SelfId = FindPackageIdForFile(FileInfo);
		if (vfs && SelfId && vfs->GetPackageImports(SelfId, ImportedIds))
		{
			LoadImportTableIoStore5(HeaderData + Sum.ImportMapOffset, ImportCount, ImportedIds, ErrorStats);
		}
		else
		{
			ImportTable = new FObjectImport[ImportCount];
			memset(ImportTable, 0, sizeof(FObjectImport) * ImportCount);
			appPrintf("Warning: %s: unable to locate imported packages\n", *GetFilename());
		}
		if (ErrorStats.MissedPackages || ErrorStats.MissedImports)
		{
			appPrintf("%s: missed %d imports from %d/%d unknown packages\n", *GetFilename(),
				ErrorStats.MissedImports, ErrorStats.MissedPackages, ErrorStats.TotalPackages);
		}
	}
	else
	{
		ImportTable = new FObjectImport[0];
	}

	delete[] HeaderData;

	// Same loader wrapper as UE4 path
	FArchive* NewLoader = new FReaderWrapper(Loader, 0);
	NewLoader->SetupFrom(*this);
	Loader = NewLoader;

	unguard;
}

// Reference: UnrealNames.cpp, LoadNameBatch() and FNameEntrySerialized.cs
void UnPackage::LoadNameTableZen(const byte* Data, int DataSize, int& OutConsumed)
{
	guard(UnPackage::LoadNameTableZen);

	OutConsumed = 0;
	const byte* Start = Data;
	const byte* End = Data + DataSize;
	if (DataSize < 4) appError("Package %s: truncated name table", *GetFilename());
	int NumNames = *(const int*)Data;
	Data += 4;
	if (NumNames < 0 || NumNames > 10000000) appError("Package %s: bad name count %d", *GetFilename(), NumNames);
	Summary.NameCount = NumNames;
	NameTable = new const char* [NumNames];
	if (NumNames == 0)
	{
		OutConsumed = (int)(Data - Start);
		return;
	}
	if (Data + 12 + NumNames * 2 > End) appError("Package %s: truncated name batch header", *GetFilename());
	// uint32 NumStringBytes; uint64 HashVersion; uint64 Hashes[NumNames]
	Data += 4;
	Data += 8;
	Data += (size_t)NumNames * 8;
	const byte* Headers = Data;
	Data += (size_t)NumNames * 2;

	for (int i = 0; i < NumNames; i++)
	{
		uint8 b0 = Headers[i * 2];
		uint8 b1 = Headers[i * 2 + 1];
		int Len = ((b0 & 0x7F) << 8) | b1;
		bool bUtf16 = (b0 & 0x80) != 0;
		FStaticString<MAX_FNAME_LEN> NameStr;
		if (bUtf16)
		{
			// Zen name batches pack UTF-16 strings without alignment padding.
			if (Data + Len * 2 > End) appError("Package %s: truncated UTF-16 name", *GetFilename());
			char temp[MAX_FNAME_LEN + 1];
			int n = 0;
			for (int j = 0; j < Len && n < MAX_FNAME_LEN; j++)
			{
				uint16 c = *(const uint16*)(Data + j * 2);
				temp[n++] = (c < 128) ? (char)c : '?';
			}
			temp[n] = 0;
			Data += Len * 2;
			NameStr = temp;
		}
		else
		{
			if (Data + Len > End) appError("Package %s: truncated name", *GetFilename());
			NameStr.GetDataArray().SetNumUninitialized(Len + 1);
			memcpy(&NameStr[0], Data, Len);
			NameStr[Len] = 0;
			Data += Len;
		}
		NameTable[i] = appStrdupPool(*NameStr);
	}
	OutConsumed = (int)(Data - Start);

	unguard;
}

void UnPackage::LoadExportTableIoStore5(const byte* Data, int ExportCount, int PackageHeaderSize)
{
	guard(UnPackage::LoadExportTableIoStore5);

	Summary.ExportCount = ExportCount;
	ExportTable = new FObjectExport[ExportCount];
	memset(ExportTable, 0, sizeof(FObjectExport) * ExportCount);
	ExportIndices_IOS = new FPackageObjectIndex[ExportCount];
	ExportPublicHashes.SetNumUninitialized(ExportCount);
	memset(ExportPublicHashes.GetData(), 0, ExportCount * sizeof(uint64));

	const FExportMapEntry* ExportEntries = (const FExportMapEntry*)Data;
	for (int i = 0; i < ExportCount; i++)
	{
		const FExportMapEntry& E = ExportEntries[i];
		FObjectExport& Exp = ExportTable[i];
		Exp.SerialOffset = (int32)E.CookedSerialOffset;
		Exp.SerialSize = (int32)E.CookedSerialSize;
		Exp.ObjectName.Str = E.ObjectName.ToString(NameTable);
		Exp.ClassName_IO = FindScriptEntryName(E.ClassIndex);
		Exp.RealSerialOffset = PackageHeaderSize + (uint32)E.CookedSerialOffset;
		int64 OuterIndex = int64(E.OuterIndex.Value + 1);
		if (OuterIndex < 0 || OuterIndex > ExportCount)
		{
			appPrintf("Warning: package %s export %d has bad outer index %lld\n", *GetFilename(), i, OuterIndex);
			OuterIndex = 0;
		}
		Exp.PackageIndex = int(OuterIndex);
		// For UE5 the field at GlobalImportIndex slot is PublicExportHash
		ExportIndices_IOS[i] = E.GlobalImportIndex;
		ExportPublicHashes[i] = E.GlobalImportIndex.Value;
	}

	unguard;
}

static void SerializeFNameSerializedView(const byte*& Data, FString& Str, const byte* End = NULL)
{
	if (End && End - Data < 2)
		appError("IOStore: truncated name header");
	// FSerializedNameHeader
	int Len = ((Data[0] & 0x7F) << 8) | Data[1];
	bool isUnicode = (Data[0] & 0x80) != 0;
	assert(!isUnicode);
	Data += 2;

	if (End && (Len > End - Data))
		appError("IOStore: name of %d bytes exceeds the %d remaining table bytes", Len, (int)(End - Data));

	Str.GetDataArray().SetNumUninitialized(Len + 1);
	memcpy(&Str[0], Data, Len);
	Str[Len] = 0;
	Data += Len;
}

// Reference: UnrealNames.cpp, LoadNameBatch()
void UnPackage::LoadNameTableIoStore(const byte* Data, int NameCount, int TableSize)
{
	guard(UnPackage::LoadNameTableIoStore);

	if (NameCount < 0)
		appError("IOStore: negative name count %d", NameCount);
	if (TableSize < 0 || (NameCount > 0 && (TableSize < 2 || NameCount > TableSize / 2)))
		appError("IOStore: name table of %d entries cannot fit in %d bytes", NameCount, TableSize);

	Summary.NameCount = NameCount;
	NameTable = new const char* [NameCount];

	const byte* EndPosition = Data + TableSize;
	for (int i = 0; i < NameCount; i++)
	{
		FStaticString<MAX_FNAME_LEN> NameStr;
		SerializeFNameSerializedView(Data, NameStr, EndPosition);
		NameTable[i] = appStrdupPool(*NameStr);
	}
	assert(Data == EndPosition);

	unguard;
}

// Forward
const char* FindScriptEntryName(const FPackageObjectIndex& ObjectIndex);

void UnPackage::LoadExportTableIoStore(const byte* Data, int ExportCount, int TableSize, int PackageHeaderSize,
	const TArray<FExportBundleHeader>& BundleHeaders, const TArray<FExportBundleEntry>& BundleEntries)
{
	guard(UnPackage::LoadExportTableIoStore);

	if (ExportCount < 0)
		appError("IOStore: negative export count %d", ExportCount);
	int64 exportBytes;
	if (!CheckedArrayBytes(ExportCount, (int64)(sizeof(FObjectExport) + sizeof(FPackageObjectIndex)), (int64)MAX_ALLOCATION_SIZE - 1, exportBytes))
		appError("IOStore: export count %d exceeds the allocation limit", ExportCount);

	Summary.ExportCount = ExportCount;
	ExportTable = new FObjectExport[ExportCount];
	memset(ExportTable, 0, sizeof(FObjectExport) * ExportCount);

	ExportIndices_IOS = new FPackageObjectIndex[ExportCount];

	const FExportMapEntry* ExportEntries = (FExportMapEntry*)Data;

	// Export data is ordered according to export bundles, so we should do the processing in bundle order
	int32 CurrentExportOffset = PackageHeaderSize;
	for (const FExportBundleHeader& BundleHeader : BundleHeaders)
	{
		for (int EntryIndex = 0; EntryIndex < BundleHeader.EntryCount; EntryIndex++)
		{
			const FExportBundleEntry& Entry = BundleEntries[BundleHeader.FirstEntryIndex + EntryIndex];
			if (Entry.CommandType == FExportBundleEntry::ExportCommandType_Serialize)
			{
				unsigned ObjectIndex = Entry.LocalExportIndex;
				assert(ObjectIndex < ExportCount);

				const FExportMapEntry& E = ExportEntries[ObjectIndex];
				FObjectExport& Exp = ExportTable[ObjectIndex];

				// TODO: FExportMapEntry has FilterFlags which could affect inclusion of exports
				assert(E.CookedSerialOffset < 0x7FFFFFFF);
				assert(E.CookedSerialSize < 0x7FFFFFFF);
				Exp.SerialOffset = (int32)E.CookedSerialOffset;
				Exp.SerialSize = (int32)E.CookedSerialSize;
				Exp.ObjectName.Str = E.ObjectName.ToString(NameTable);
				Exp.ClassName_IO = FindScriptEntryName(E.ClassIndex);
				// Store "real" offset
				Exp.RealSerialOffset = CurrentExportOffset;
				CurrentExportOffset += Exp.SerialSize;
				// OuterIndex is just a position in current export table, pointing at outer object
				int64 OuterIndex = int64(E.OuterIndex.Value + 1);
				assert(OuterIndex >= 0 && OuterIndex <= ExportCount);
				Exp.PackageIndex = int(OuterIndex);

				// Save GlobalImportIndex in separate array
				ExportIndices_IOS[ObjectIndex] = E.GlobalImportIndex;
			#if DEBUG_PACKAGE
				appPrintf("Exp[%d]: %s'%s' Flags=%X SerialOff=%X RealOff=%X Id=%I64X Parent=%I64d\n", ObjectIndex, Exp.ClassName_IO, *Exp.ObjectName,
					E.ObjectFlags, Exp.SerialOffset, Exp.RealSerialOffset,
					E.GlobalImportIndex.Value, E.OuterIndex.Value);
			#endif
			}
		}
	}

	unguard;
}

struct ImportHelper
{
	const TArray<const CGameFileInfo*>& PackageFiles;
	TStaticArray<UnPackage*, 32> Packages;
	TStaticArray<int, 32> AllocatedPackageImports;
	FObjectImport* ImportTable;
	const FPackageObjectIndex* ImportMap;
	int ImportCount;
	int NextImportToCheck;

	ImportHelper(const TArray<const CGameFileInfo*>& InPackageFiles, FObjectImport* InImportTable, const FPackageObjectIndex* InImportMap, int InImportCount)
	: PackageFiles(InPackageFiles)
	, ImportTable(InImportTable)
	, ImportMap(InImportMap)
	, ImportCount(InImportCount)
	, NextImportToCheck(0)
	{
		int NumPackages = PackageFiles.Num();
		Packages.Reserve(NumPackages);
		AllocatedPackageImports.Init(-1, NumPackages);
		// Preload dependencies
		for (const CGameFileInfo* File : PackageFiles)
		{
			Packages.Add(UnPackage::LoadPackage(File, true));
		}
	}

	// Find or create FObjectImport for package specified by its index
	int GetPackageImportIndex(int PackageIndex)
	{
		int Index = AllocatedPackageImports[PackageIndex];
		if (Index >= 0)
		{
			// Already allocated
			return Index;
		}
		Index = FindNullImportEntry();
		AllocatedPackageImports[PackageIndex] = Index;

		const CGameFileInfo* PackageFile = PackageFiles[PackageIndex];
		FObjectImport& Imp = ImportTable[Index];
		// Get the package file name and cut extension
		FStaticString<MAX_PACKAGE_PATH> PackageName;
		PackageFile->GetRelativeName(PackageName);
		char* Ext = strrchr(&PackageName[0], '.');
		if (Ext) *Ext = 0;
		Imp.ObjectName.Str = appStrdupPool(*PackageName); // it should be already in pool
		Imp.ClassName.Str = "Package";

		return Index;
	}

	bool FindObjectInPackages(FPackageObjectIndex ObjectIndex, int& OutPackageIndex, const FObjectExport*& OutExportEntry) const
	{
		for (int PackageIndex = 0; PackageIndex < Packages.Num(); PackageIndex++)
		{
			const UnPackage* ImportPackage = Packages[PackageIndex];
			assert(ImportPackage);
			for (int i = 0; i < ImportPackage->Summary.ExportCount; i++)
			{
				if (ImportPackage->ExportIndices_IOS[i].Value == ObjectIndex.Value)
				{
					// Found
					OutPackageIndex = PackageIndex;
					OutExportEntry = &ImportPackage->ExportTable[i];
					return true;
				}
			}
		}
		return false;
	}

protected:
	// Find unused import map entry - there are always exists because IsStore generator
	// is making import map with same entries as in original cooked files, just replacing
	// non-object entries with Null.
	int FindNullImportEntry()
	{
		guard(ImportHelper::FindNullImportEntry);
		for (int Index = NextImportToCheck; Index < ImportCount; Index++)
		{
			if (ImportMap[Index].IsNull())
			{
				NextImportToCheck = Index + 1;
				return Index;
			}
		}
		appError("Unable to find Null import entry");
		unguard;
	}
};

void UnPackage::LoadImportTableIoStore(const byte* Data, int ImportCount, const TArray<const CGameFileInfo*>& ImportPackages, CImportTableErrorStats& ErrorStats)
{
	guard(UnPackage::LoadImportTableIoStore);

	if (ImportCount < 0)
		appError("IOStore: negative import count %d", ImportCount);
	int64 importBytes;
	if (!CheckedArrayBytes(ImportCount, (int64)sizeof(FObjectImport), (int64)MAX_ALLOCATION_SIZE - 1, importBytes))
		appError("IOStore: import count %d exceeds the allocation limit", ImportCount);

	// Import table is filled with object Ids, we should scan all dependencies to resolve them
	ImportTable = new FObjectImport[ImportCount];
	Summary.ImportCount = ImportCount;
	const FPackageObjectIndex* DataPtr = (FPackageObjectIndex*)Data;

	ImportHelper Helper(ImportPackages, ImportTable, DataPtr, ImportCount);

	for (int ImportIndex = 0; ImportIndex < ImportCount; ImportIndex++)
	{
		const FPackageObjectIndex& ObjectIndex = DataPtr[ImportIndex];

		FObjectImport& Imp = ImportTable[ImportIndex];
		if (ObjectIndex.IsNull())
			continue;

		if (ObjectIndex.IsScriptImport())
		{
			const char* Name = FindScriptEntryName(ObjectIndex);
			Imp.ObjectName.Str = Name;
			Imp.ClassName.Str = Name[0] == '/' ? "Package" : "Class";
			Imp.PackageIndex = 0;
		}
		else
		{
			assert(ObjectIndex.IsImport());
			const FObjectExport* Exp = NULL;
			int PackageIndex = 0;
			if (Helper.FindObjectInPackages(ObjectIndex, PackageIndex, Exp))
			{
#if DEBUG_PACKAGE
				appPrintf("Imp[%d]: %s %s\n", ImportIndex, *Exp->ObjectName, Exp->ClassName_IO);
#endif
				Imp.ObjectName.Str = *Exp->ObjectName;
				Imp.ClassName.Str = Exp->ClassName_IO;
				Imp.PackageIndex = - Helper.GetPackageImportIndex(PackageIndex) - 1;
			}
			else
			{
#if DEBUG_PACKAGE
				appPrintf("Unable to resolve import %llX\n", ObjectIndex);
#endif
				ErrorStats.MissedImports++;
			}
		}
	}

	unguard;
}

struct ObjectIndexHashEntry
{
	ObjectIndexHashEntry* Next;
	const char* Name;
	FPackageObjectIndex ObjectIndex;
};

#define OBJECT_HASH_BITS	12
#define OBJECT_HASH_MASK	((1 << OBJECT_HASH_BITS)-1)

static ObjectIndexHashEntry* ObjectHashHeads[1 << OBJECT_HASH_BITS];
static ObjectIndexHashEntry* ObjectHashStore = NULL;

FORCEINLINE int ObjectIndexToHash(const FPackageObjectIndex& ObjectIndex)
{
	return uint32(ObjectIndex.Value) >> (32 - OBJECT_HASH_BITS);
}

const char* FindScriptEntryName(const FPackageObjectIndex& ObjectIndex)
{
	int Hash = ObjectIndexToHash(ObjectIndex);
	for (const ObjectIndexHashEntry* Entry = ObjectHashHeads[Hash]; Entry; Entry = Entry->Next)
	{
		if (Entry->ObjectIndex.Value == ObjectIndex.Value)
		{
			return Entry->Name;
		}
	}
	return "None";
}

/*static*/ void UnPackage::LoadGlobalData4(FArchive* NameAr, FArchive* MetaAr, int NameCount)
{
	guard(UnPackage::LoadGlobalData4);

	// Load EIoChunkType::LoaderGlobalNames chunk
	// Similar to UnPackage::LoadNameTableIoStore
	int NameTableSize = NameAr->GetFileSize();
	if (NameTableSize < 0 || (NameCount > 0 && (NameTableSize < 2 || NameCount > NameTableSize / 2)))
		appError("IOStore: global name table of %d entries does not fit in %d bytes", NameCount, NameTableSize);
	byte* NameBuffer = new byte[NameTableSize];
	NameAr->Serialize(NameBuffer, NameTableSize);
	const char** GlobalNameTable = new const char* [NameCount];

	const byte* Data = NameBuffer;
	const byte* EndPosition = Data + NameTableSize;
	for (int i = 0; i < NameCount; i++)
	{
		FStaticString<MAX_FNAME_LEN> NameStr;
		SerializeFNameSerializedView(Data, NameStr, EndPosition);
		GlobalNameTable[i] = appStrdupPool(*NameStr);
	}
	assert(Data == EndPosition);
	delete NameBuffer;

	// Load EIoChunkType::LoaderInitialLoadMeta chunk, it contains "script" objects,
	// what means to us - names of built-in engine classes.
	int MetaBufferSize = MetaAr->GetFileSize();
	if (MetaBufferSize < (int)sizeof(uint32))
		appError("IOStore: global meta buffer is too small (%d bytes)", MetaBufferSize);
	byte* MetaBuffer = new byte[MetaBufferSize];
	MetaAr->Serialize(MetaBuffer, MetaBufferSize);

	TArray<FScriptObjectEntry> ScriptObjects;
	// First 4 bytes are object count
	uint32 NumObjects = *(uint32*)MetaBuffer;
	const uint32 MaxObjects = (uint32)((MetaBufferSize - 4) / sizeof(FScriptObjectEntry));
	if (NumObjects > MaxObjects)
		appError("IOStore: global meta buffer declares %u objects, only %u fit", NumObjects, MaxObjects);
	CopyArrayView(ScriptObjects, MetaBuffer + 4, (MetaBufferSize - 4) / sizeof(FScriptObjectEntry));
	assert(NumObjects == ScriptObjects.Num());
	delete MetaBuffer;

	// Build GlobalIndex lookup hash and index to name mapping
	ObjectHashStore = new ObjectIndexHashEntry[NumObjects];
	memset(ObjectHashHeads, 0, sizeof(ObjectHashHeads));

	for (int i = 0; i < NumObjects; i++)
	{
		const FScriptObjectEntry& E = ScriptObjects[i];

		// Didn't find the code which maps FMinimalName to name table index, but the following
		// trick works fine:
		int NameIndex = (E.ObjectName.NameIndex) & 0x7fffffff;
		if (NameIndex >= NameCount)
			appError("IOStore: script object %d references name %d (name count %d)", i, NameIndex, NameCount);
		const char* ScriptName = GlobalNameTable[NameIndex];
	#if DEBUG_PACKAGE && 0
		appPrintf("Script: %s - [%X %X] [%X %X]\n", ScriptName,
			uint32(E.GlobalIndex.Value >> 62), uint32(E.GlobalIndex.Value & 0xFFFFFFFF),
			uint32(E.OuterIndex.Value >> 62), uint32(E.OuterIndex.Value & 0xFFFFFFFF));
		// Example output:
		// /Script/Engine - [1 DC7C0922] [3 FFFFFFFF] <- first [] used as FScriptObjectEntry::OuterIndex
		// SkeletalMesh - [1 CFCE1861] [1 DC7C0922] <- first [] referenced by FExportMapEntry::ClassIndex
	#endif

		ObjectIndexHashEntry& Entry = ObjectHashStore[i];
		Entry.Name = ScriptName;
		Entry.ObjectIndex = E.GlobalIndex;

		int Hash = ObjectIndexToHash(E.GlobalIndex);
		Entry.Next = ObjectHashHeads[Hash];
		ObjectHashHeads[Hash] = &Entry;
	}

	delete GlobalNameTable;

	unguard;
}



/*static*/ void UnPackage::LoadGlobalData5(FArchive* ScriptObjectsReader)
{
	guard(UnPackage::LoadGlobalData5);

	// UE5 global container stores a single ScriptObjects chunk:
	// name batch (with batch header) followed by script object entries.
	int BufSize = ScriptObjectsReader->GetFileSize();
	byte* Buf = new byte[BufSize];
	ScriptObjectsReader->Serialize(Buf, BufSize);

	const byte* p = Buf;
	const byte* end = Buf + BufSize;
	const char** GlobalNameTable = NULL;
	int NameCount = 0;

	if (p + 4 <= end)
	{
		NameCount = *(const int*)p; p += 4;
		if (NameCount > 0 && p + 12 <= end)
		{
			// uint32 NumStringBytes; uint64 HashVersion
			p += 4;
			p += 8;
			p += NameCount * sizeof(uint64);
			const byte* headers = p;
			p += NameCount * 2;
			GlobalNameTable = new const char* [NameCount];
			char temp[MAX_FNAME_LEN + 1];
			for (int i = 0; i < NameCount; i++)
			{
				uint8 b0 = headers[i * 2];
				uint8 b1 = headers[i * 2 + 1];
				int len = ((b0 & 0x7F) << 8) | b1;
				bool isUtf16 = (b0 & 0x80) != 0;
				if (len > MAX_FNAME_LEN) len = MAX_FNAME_LEN;
				if (isUtf16)
				{
					if ((p - Buf) & 1) p++;
					int n = 0;
					for (int j = 0; j < len && p + 2 <= end && n < MAX_FNAME_LEN; j++)
					{
						uint16 c = *(const uint16*)p; p += 2;
						temp[n++] = (c < 128) ? (char)c : '?';
					}
					temp[n] = 0;
				}
				else
				{
					int n = (p + len <= end) ? len : (int)(end - p);
					memcpy(temp, p, n);
					temp[n] = 0;
					p += len;
				}
				GlobalNameTable[i] = appStrdupPool(temp);
			}
		}
	}

	int NumObjects = 0;
	if (p + 4 <= end)
	{
		NumObjects = *(const int*)p; p += 4;
	}
	const int MaxObjects = (int)((end - p) / sizeof(FScriptObjectEntry));
	if (NumObjects > MaxObjects) NumObjects = MaxObjects;
	const FScriptObjectEntry* ScriptObjects = (const FScriptObjectEntry*)p;

	if (GlobalNameTable && NumObjects > 0)
	{
		ObjectHashStore = new ObjectIndexHashEntry[NumObjects];
		memset(ObjectHashHeads, 0, sizeof(ObjectHashHeads));
		for (int i = 0; i < NumObjects; i++)
		{
			const FScriptObjectEntry& E = ScriptObjects[i];
			int NameIndex = (E.ObjectName.NameIndex) & 0x3fffffff;
			if (NameIndex >= NameCount) continue;
			ObjectIndexHashEntry& Entry = ObjectHashStore[i];
			Entry.Name = GlobalNameTable[NameIndex];
			Entry.ObjectIndex = E.GlobalIndex;
			int Hash = ObjectIndexToHash(E.GlobalIndex);
			Entry.Next = ObjectHashHeads[Hash];
			ObjectHashHeads[Hash] = &Entry;
		}
	}

	delete[] GlobalNameTable;
	delete[] Buf;

	unguard;
}
#endif // UNREAL4
