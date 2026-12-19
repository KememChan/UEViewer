#include "Core.h"
#include "UnCore.h"
#include "FileSystem/GameFileSystem.h"
#include "FileSystem/UnArchivePak.h"

#include "TestHarness.h"

// NOTE: this file is compiled with the application's C++ exception settings
// (/EHs-). Inline functions in UnArchivePak.h use __try guards, which MSVC
// rejects (C2712) in a translation unit compiled with /EHa. Do not enable
// exceptions here; a broken fixture will terminate the test process with a
// non-zero exit code, which is still a test failure.

// Reads the first file of a pak through FPakVFS. Returns false when the pak or
// the file cannot be opened. Errors raised while reading (corrupt stream,
// unknown compression method) propagate to the /EHa caller, so tests can assert
// them with Throws().
bool ReadPakFixtureFile(const char* pakPath, char* out, int outSize)
{
	FFileReader* reader = new FFileReader(pakPath, EFileArchiveOptions::Default);
	reader->Game = GAME_UE4_BASE;

	FPakVFS vfs(pakPath);
	FString error;
	if (!vfs.AttachReader(reader, error))
		return false;

	FArchive* file = vfs.CreateReader(0);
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

bool GetPakMountPoint(const char* pakPath, char* out, int outSize)
{
	FFileReader* reader = new FFileReader(pakPath, EFileArchiveOptions::Default);
	reader->Game = GAME_UE4_BASE;

	FPakVFS vfs(pakPath);
	FString error;
	if (!vfs.AttachReader(reader, error))
	{
		delete reader;
		return false;
	}
	appStrncpyz(out, *vfs.GetMountPoint(), outSize);
	return true;
}

void TestPakFixture()
{
	char path[MAX_PACKAGE_PATH];
	CHECK(GetFixturePath("test.pak", path, ARRAY_COUNT(path)));
	if (!path[0]) return;

	const char* payload = "hello pak fixture\n";

	FPakVFS vfs(path);
	FFileReader* reader = new FFileReader(path, EFileArchiveOptions::Default);
	CHECK(reader->IsOpen());
	reader->Game = GAME_UE4_BASE;

	FString error;
	CHECK(vfs.AttachReader(reader, error));
	if (!error.IsEmpty())
		printf("  pak error: %s\n", *error);

	FArchive* file = vfs.CreateReader(0);
	CHECK(file != NULL);
	if (file)
	{
		int size = file->GetFileSize();
		CHECK_INT(size, (int)strlen(payload));
		if (size == (int)strlen(payload))
		{
			char buf[64];
			file->Serialize(buf, size);
			buf[size] = 0;
			CHECK_STR(buf, payload);
		}
		delete file;
	}
}
