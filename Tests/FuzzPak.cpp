#include "Core.h"
#include "UnCore.h"
#include "FileSystem/GameFileSystem.h"
#include "FileSystem/UnArchivePak.h"
#include "FileSystem/IOStoreFileSystem.h"
#include "UnrealMaterial/BC7PrepDecoder.h"

#include <stdio.h>
#include <string.h>

// This file is compiled with the application's /EHs- C++ exception settings:
// UnArchivePak.h contains inline __try guards which MSVC rejects (C2712) in a
// translation unit compiled with /EHa. The driver in Fuzz.cpp (compiled with
// /EHa) wraps every call in try/catch, so errors raised here still unwind
// cleanly on Windows.

extern bool WriteFuzzTempFile(const char* prefix, const byte* data, int size, char* outPath, int outSize);
extern void AddFuzzTempFile(const char* path);

/*-----------------------------------------------------------------------------
	Pak index and file reads
-----------------------------------------------------------------------------*/

void FuzzPak(const byte* data, int size)
{
	char path[MAX_PACKAGE_PATH];
	if (!WriteFuzzTempFile("pak", data, size, path, ARRAY_COUNT(path)))
		return;

	FFileReader* reader = new FFileReader(path, EFileArchiveOptions::Default);
	reader->Game = GAME_UE4_BASE;

	FPakVFS vfs(path);
	FString error;
	if (!vfs.AttachReader(reader, error))
		return;

	// Read a few entries: this covers the compression-block path and the
	// uncompressed and encrypted readers.
	int count = vfs.NumFiles();
	for (int i = 0; i < count && i < 4; i++)
	{
		FArchive* file = vfs.CreateReader(i);
		if (!file)
			continue;

		int fileSize = file->GetFileSize();
		if (fileSize > 0)
		{
			int toRead = min(fileSize, 65536);
			byte* buffer = (byte*)appMallocNoInit(toRead);
			file->Serialize(buffer, toRead);
			appFree(buffer);
		}
		delete file;
	}
}

/*-----------------------------------------------------------------------------
	Block decompression
-----------------------------------------------------------------------------*/

void FuzzDecompress(const byte* data, int size)
{
	if (size < 2)
		return;

	static const int methods[] = {
		COMPRESS_ZLIB,
		COMPRESS_LZO,
		COMPRESS_LZX,
#if USE_LZ4
		COMPRESS_LZ4,
#endif
	};
	int method = methods[data[0] % ARRAY_COUNT(methods)];

	// Bound the output buffer: appDecompress must reject corrupt input instead
	// of trusting a size taken from the stream.
	int outSize = 1 + ((data[1] | (size > 2 ? data[2] << 8 : 0)) % 65536);
	byte* out = (byte*)appMallocNoInit(outSize);
	appDecompress((byte*)data + 1, size - 1, out, outSize, method);
	appFree(out);
}

/*-----------------------------------------------------------------------------
	BC7Prep decoder (Wuthering Waves textures)
-----------------------------------------------------------------------------*/

void FuzzBC7Prep(const byte* data, int size)
{
	// 40 bytes of mode counts + 4 bytes of flags, then the payload.
	if (size < 44)
		return;

	int32 modes[10];
	for (int i = 0; i < 10; i++)
	{
		modes[i] = (int32)(data[i * 4] | (data[i * 4 + 1] << 8) | (data[i * 4 + 2] << 16) | (data[i * 4 + 3] << 24));
	}
	uint32 flags = (uint32)(data[40] | (data[41] << 8) | (data[42] << 16) | (data[43] << 24));

	enum { MaxOutput = 64 * 1024 };
	byte* out = (byte*)appMallocNoInit(MaxOutput);
	DecodeBC7Prep(data + 44, size - 44, modes, flags, out, MaxOutput);
	appFree(out);
}

/*-----------------------------------------------------------------------------
	IOStore TOC and block reads
-----------------------------------------------------------------------------*/

void FuzzIOStore(const byte* data, int size)
{
	char path[MAX_PACKAGE_PATH];
	if (!WriteFuzzTempFile("iostore", data, size, path, ARRAY_COUNT(path)))
		return;

	// AttachReader derives the container name from the .utoc name. Write a
	// matching .ucas with enough data for mutated chunk/block offsets.
	char containerPath[MAX_PACKAGE_PATH];
	appStrncpyz(containerPath, path, ARRAY_COUNT(containerPath));
	char* ext = strrchr(containerPath, '.');
	if (!ext)
		return;
	appStrncpyz(ext, ".ucas", ARRAY_COUNT(containerPath) - (ext - containerPath));

	static byte containerData[4096];
	for (int i = 0; i < ARRAY_COUNT(containerData); i++)
		containerData[i] = (byte)(i * 17 + 3);

	FILE* f = fopen(containerPath, "wb");
	if (!f)
		return;
	bool wrote = fwrite(containerData, 1, sizeof(containerData), f) == sizeof(containerData);
	fclose(f);
	if (!wrote)
	{
		remove(containerPath);
		return;
	}
	AddFuzzTempFile(containerPath);

	FFileReader* reader = new FFileReader(path, EFileArchiveOptions::Default);
	reader->Game = GAME_UE4_BASE;

	FIOStoreFileSystem fs(path, true);
	FString error;
	if (!fs.AttachReader(reader, error))
	{
		delete reader;
		return;
	}

	// Read a few chunks: this covers the block index, block size, offset and
	// compression-method paths added in T25.
	int count = fs.NumChunks();
	for (int i = 0; i < count && i < 4; i++)
	{
		FArchive* file = fs.CreateReader(i);
		if (!file)
			continue;
		int fileSize = file->GetFileSize();
		if (fileSize > 0)
		{
			int toRead = min(fileSize, 65536);
			byte* buffer = (byte*)appMallocNoInit(toRead);
			file->Serialize(buffer, toRead);
			appFree(buffer);
		}
		delete file;
	}
}
