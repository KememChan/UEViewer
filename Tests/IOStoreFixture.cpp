#include "Core.h"
#include "UnCore.h"
#include "FileSystem/GameFileSystem.h"
#include "FileSystem/IOStoreFileSystem.h"

#include "TestHarness.h"

// NOTE: compiled with the application's /EHs- exception settings, like
// PakFixture.cpp. Inline engine guards therefore work; an unexpected error
// propagates through SEH to the /EHa caller.

bool AttachIOStoreFixture(const char* tocPath)
{
	FFileReader* reader = new FFileReader(tocPath, EFileArchiveOptions::Default);
	reader->Game = GAME_UE4_BASE;

	// A global container does not need a directory index, so these fixtures can
	// exercise TOC and block validation without a full asset catalog.
	FIOStoreFileSystem fs(tocPath, true);
	FString error;
	bool ok = fs.AttachReader(reader, error);
	if (!ok)
	{
		delete reader;
		return false;
	}
	return true;
}

bool AttachIndexedIOStoreFixture(const char* tocPath)
{
	FFileReader* reader = new FFileReader(tocPath, EFileArchiveOptions::Default);
	reader->Game = GAME_UE4_BASE;

	// Registered CGameFileInfo entries keep a pointer to their VFS, so the
	// container must outlive the test executable's registry. One small object
	// per indexed fixture is intentionally left for process lifetime.
	FIOStoreFileSystem* fs = new FIOStoreFileSystem(tocPath, false);
	FString error;
	if (!fs->AttachReader(reader, error))
	{
		// AttachReader does not take ownership of the TOC reader on failure.
		delete fs;
		delete reader;
		return false;
	}
	return true;
}

bool ReadIOStoreFixtureFile(const char* tocPath, char* out, int outSize)
{
	FFileReader* reader = new FFileReader(tocPath, EFileArchiveOptions::Default);
	reader->Game = GAME_UE4_BASE;

	FIOStoreFileSystem fs(tocPath, true);
	FString error;
	if (!fs.AttachReader(reader, error))
	{
		delete reader;
		return false;
	}

	FArchive* file = fs.CreateReader(0);
	if (!file)
		return false;

	int size = file->GetFileSize();
	if (size <= 0)
	{
		delete file;
		return false;
	}
	if (size > outSize)
		size = outSize;
	file->Serialize(out, size);
	delete file;
	return true;
}

bool IOStoreOpenCloseStress(const char* tocPath, int iterations, char* out, int outSize)
{
	for (int i = 0; i < iterations; i++)
	{
		memset(out, 0, outSize);
		if (!ReadIOStoreFixtureFile(tocPath, out, outSize - 1))
			return false;
		if (strcmp(out, "hello iostore fixture\n") != 0)
			return false;
	}
	return true;
}
