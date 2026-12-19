#ifndef __IOSTORE_FILE_SYSTEM_H__
#define __IOSTORE_FILE_SYSTEM_H__

#if UNREAL4

#include "Parallel.h"

class FIOStoreFileSystem;
enum class EIoChunkType : uint8;
struct FIoChunkId;
struct FIoOffsetAndLength;
struct FIoStoreTocCompressedBlockEntry;

typedef uint64 FPackageId;

class FIOStoreFile : public FArchive
{
	DECLARE_ARCHIVE(FIOStoreFile, FArchive);
public:
	FIOStoreFile(int InFileIndex, FIOStoreFileSystem* InParent);

	virtual ~FIOStoreFile();

	virtual void Serialize(void *data, int size);

	virtual void Seek(int Pos)
	{
		guard(FIOStoreFile::Seek);
		assert(Pos >= 0 && Pos <= UncompressedSize);
		ArPos = Pos;
//		unguardf("file=%s", *Info->FileInfo->GetRelativeName());
		unguardf("file=%d", FileIndex);
	}

	virtual int GetFileSize() const
	{
		return UncompressedSize;
	}

	virtual bool IsOpen() const
	{
		return IsFileOpen;
	}

	virtual void Close();

	enum { EncryptionAlign = 16 }; // AES-specific constant
	enum { EncryptedBufferSize = 256 }; //?? TODO: check - may be value 16 will be better for performance

protected:
	// File (chunk) info
	FIOStoreFileSystem* Parent;
	int32		FileIndex;

	// Cached file data
	uint64		UncompressedOffset;		// offset of the chunk inside whole container
	uint32		UncompressedSize;		// uncompressed size of the chunk

	// Data for decompression
	byte*		UncompressedBuffer;
	int			UncompressedBufferPos;	// buffer's position inside the chunk
	int			UncompressedBufferSize;	// valid bytes in UncompressedBuffer

	bool		IsFileOpen;
};

class FIOStoreFileSystem : public FVirtualFileSystem
{
	friend FIOStoreFile;
public:
	static const int MAX_COMPRESSION_METHODS = 8;

	FIOStoreFileSystem(const char* InFilename, bool InIsGlobalContainer = false);

	~FIOStoreFileSystem();

	virtual bool AttachReader(FArchive* reader, FString& error);

	virtual FArchive* CreateReader(int index);

	int FindChunkByType(EIoChunkType ChunkType);
	FArchive* CreateReaderForChunk(EIoChunkType ChunkType);

	// Parse container header (lazily) and return imported package ids for PackageId
	bool GetPackageImports(FPackageId PackageId, TArray<FPackageId>& OutImports);
	int NumChunks() const
	{
		return ChunkLocations.Num();
	}

	static bool LoadGlobalContainer(const char* Filename);

	FString PakEncryptionKey;

protected:
	const FString& GetPakEncryptionKey() const;

	void DecryptDataBlock(byte* Data, int DataSize);

	void WalkDirectoryTreeRecursive(struct FIoDirectoryIndexResource& IndexResource, int DirectoryIndex, const FString& ParentDirectory);

	FString Filename;
	FArchive* Reader;
	CMutex Mutex;

	// utoc/ucas information
	bool bIsGlobalContainer;
	int32 ContainerFlags;
	int32 CompressionBlockSize;
	TArray<FIoChunkId> ChunkIds;
	TArray<FIoOffsetAndLength> ChunkLocations;
	TArray<FIoStoreTocCompressedBlockEntry> CompressionBlocks;
	int NumCompressionMethods;
	int CompressionMethods[MAX_COMPRESSION_METHODS];
	uint64 PartitionSize;
	uint32 PartitionCount;

	// Container header (parsed lazily on first import lookup)
	int ContainerHeaderChunkIndex;
	bool bHeaderImportsParsed;
	TArray<FPackageId> HeaderPackageIds;
	TArray<TArray<FPackageId>> HeaderPackageImports;
};

const CGameFileInfo* FindPackageById(FPackageId PackageId);
FPackageId FindPackageIdForFile(const CGameFileInfo* File);

#endif // UNREAL4

#endif // __IOSTORE_FILE_SYSTEM_H__
