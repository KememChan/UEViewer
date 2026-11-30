#include "Core.h"
#include "UnCore.h"

// Pure filename predicate extracted from Viewers/RelevantModelFinder.cpp so the
// T11 out-of-bounds fix can be exercised without a renderer or game assets.
#include "../Viewers/ModelFilenameFilter.h"

// T31: mount-point validation used by the pak and IOStore readers.
#include "../Unreal/FileSystem/FileSystemUtils.h"

#include <string.h>

#include "TestHarness.h"

/*-----------------------------------------------------------------------------
	T11: companion-model filename suffix checks

	The original code compared the last 7/10 characters of the base name
	unconditionally, which read before the start of short names. These checks
	walk every length from 0 to 12 and include the exact suffix lengths.
-----------------------------------------------------------------------------*/

static void TestModelFilenameFilter()
{
	// Empty and very short names must be handled without reading backwards.
	CHECK(!appIsValidModelFilename(NULL));
	CHECK(!appIsValidModelFilename(""));
	static const char* shortNames[] = {
		"a", "ab", "abc", "abcd", "abcde", "abcdef", "abcdefg",
		"abcdefgh", "abcdefghi", "abcdefghij", "abcdefghijk", "abcdefghijkl"
	};
	for (const char* name : shortNames)
	{
		(void)appIsValidModelFilename(name); // must not crash / read OOB
	}

	// Names which are pure suffixes: the base length is exactly the suffix
	// length and end - suffixLen points at the first character.
	CHECK(!appIsValidModelFilename("_Normal"));
	CHECK(!appIsValidModelFilename("_Roughness"));
	CHECK(!appIsValidModelFilename("_BaseColor"));
	// Names of at most two characters are below the suffix scan threshold.
	CHECK(appIsValidModelFilename("_N"));
	CHECK(!appIsValidModelFilename("_AO"));
	CHECK(!appIsValidModelFilename("_PBR"));
	CHECK(!appIsValidModelFilename("_Mask"));

	// One character shorter than the suffix must be accepted (it cannot end
	// with the full suffix).
	CHECK(appIsValidModelFilename("Normal"));
	CHECK(appIsValidModelFilename("Roughnes"));
	CHECK(appIsValidModelFilename("BaseColo"));

	// Proper names ending with a texture suffix are rejected.
	CHECK(!appIsValidModelFilename("Hero_Normal.uasset"));
	CHECK(!appIsValidModelFilename("Hero_Roughness.uasset"));
	CHECK(!appIsValidModelFilename("Hero_BaseColor.uasset"));
	CHECK(!appIsValidModelFilename("Hero_BaseColor"));
	CHECK(!appIsValidModelFilename("Rock_AO.tga"));
	CHECK(!appIsValidModelFilename("Rock_Mask.png"));

	// The same names without the suffix are models.
	CHECK(appIsValidModelFilename("Hero.uasset"));
	CHECK(appIsValidModelFilename("HeroNormal.uasset"));
	CHECK(appIsValidModelFilename("SM_Hero.uasset"));
	CHECK(appIsValidModelFilename("SK_Hero.uasset"));
	CHECK(appIsValidModelFilename("Folder/Sub/SM_Hero.uasset"));
	CHECK(appIsValidModelFilename("Folder\\Sub\\SM_Hero.uasset"));

	// Prefix-based asset classes are rejected on the file name only, not on
	// directory names.
	CHECK(!appIsValidModelFilename("Folder/T_Rock.uasset"));
	CHECK(!appIsValidModelFilename("Folder/M_Rock.uasset"));
	CHECK(!appIsValidModelFilename("Folder/A_Walk.uasset"));
	CHECK(!appIsValidModelFilename("Folder/BP_Actor.uasset"));
	CHECK(appIsValidModelFilename("T_Folder/SM_Hero.uasset"));
}

/*-----------------------------------------------------------------------------
	T15: bounded copies for long asset-controlled names

	Every T15 site uses appStrncpyz/appSprintf with a fixed destination. This
	checks the destination sizes used by those sites with a name longer than the
	buffer, plus canaries on both sides to catch a one-byte overflow.
-----------------------------------------------------------------------------*/

template<int N>
static void CheckBoundedCopy(const char* longName)
{
	struct
	{
		char pre[16];
		char buf[N];
		char post[16];
	} s;

	memset(&s, 0x7F, sizeof(s));
	appStrncpyz(s.buf, longName, N);

	CHECK_INT((int)strlen(s.buf), N - 1);
	CHECK_INT((int)(unsigned char)s.buf[N - 1], 0);
	for (int i = 0; i < 16; i++)
	{
		CHECK_INT((int)(unsigned char)s.pre[i], 0x7F);
		CHECK_INT((int)(unsigned char)s.post[i], 0x7F);
	}
}

static void TestBoundedLongNames()
{
	// Longer than every destination used below.
	char longName[1200];
	memset(longName, 'N', sizeof(longName) - 1);
	longName[sizeof(longName) - 1] = 0;

	// T15a ExportPsk.cpp: animation and bone names, char[64].
	CheckBoundedCopy<64>(longName);
	// T15b UnCoreSerialize.cpp: bulkFileName[256].
	CheckBoundedCopy<256>(longName);
	// T15c UnAnim3.cpp: AnimSetName[256].
	CheckBoundedCopy<256>(longName);
	// T15d Core.cpp: GError.History uses a larger fixed buffer.
	CheckBoundedCopy<1024>(longName);
	// T15e MaterialViewer.cpp: propNames[1024].
	CheckBoundedCopy<1024>(longName);
	// T15f Exporters.cpp: BaseExportDir[512].
	CheckBoundedCopy<512>(longName);

	// appSprintf must also terminate a truncated long name.
	char small[32];
	appSprintf(small, sizeof(small), "%s", longName);
	CHECK_INT((int)strlen(small), (int)sizeof(small) - 1);
	CHECK_INT((int)(unsigned char)small[sizeof(small) - 1], 0);
}

/*-----------------------------------------------------------------------------
	T13: GScanProgress lifetime

	Throw from the progress callback (both on the very first call and during the
	file loop), then start a second scan. Before the fix the second scan could
	call through a progress object that had already been destroyed.
-----------------------------------------------------------------------------*/

class FThrowingProgress : public IProgressCallback
{
public:
	int Calls;
	int ThrowAt;

	FThrowingProgress(int throwAt)
	:	Calls(0)
	,	ThrowAt(throwAt)
	{}

	virtual bool Progress(const char* /*package*/, int /*index*/, int /*total*/)
	{
		Calls++;
		if (Calls == ThrowAt)
		{
			ThrowAt = 0;		// throw only once
			appError("simulated progress callback failure");
		}
		return true;
	}
};

static void GetFixtureDirectory(char* out, int outSize)
{
	char file[MAX_PACKAGE_PATH];
	if (!GetFixturePath("test.pak", file, ARRAY_COUNT(file)))
	{
		out[0] = 0;
		return;
	}
	appStrncpyz(out, file, outSize);
	char* slash = strrchr(out, '/');
	char* bslash = strrchr(out, '\\');
	if (bslash && (!slash || bslash > slash)) slash = bslash;
	if (slash) *slash = 0;
}

static void TestScanProgressLifetime()
{
	char dir[MAX_PACKAGE_PATH];
	GetFixtureDirectory(dir, ARRAY_COUNT(dir));
	CHECK(dir[0] != 0);
	if (!dir[0]) return;

	// Throw on the initial "Scanning directory..." call.
	{
		FThrowingProgress progress(1);
		CHECK(Throws([&]() { appSetRootDirectory(dir, false, &progress); }));
		CHECK_INT(progress.Calls, 1);
	}

	// Throw inside the per-file progress loop.
	{
		FThrowingProgress progress(2);
		CHECK(Throws([&]() { appSetRootDirectory(dir, false, &progress); }));
		CHECK(progress.Calls >= 2);
	}

	// A fresh scan after the failures must complete and keep calling the new
	// progress object.
	{
		FThrowingProgress progress(0);
		appSetRootDirectory(dir, false, &progress);
		CHECK(progress.Calls >= 2);
	}

	// And a scan without a progress object must work after the earlier
	// throwing scans (the stale pointer must not be used).
	appSetRootDirectory(dir, false, NULL);
	CHECK(appGetGameFileCount() > 0);
}

/*-----------------------------------------------------------------------------
	T31: mount point validation

	The pak/IOStore mount point is the only directory prefix the reader trusts.
	It must be normalized and must never retain a parent component, otherwise a
	crafted index could combine it with an entry name into a traversal path.
-----------------------------------------------------------------------------*/

static void CheckMountPoint(const char* input, const char* expected)
{
	FString mountPoint(input);
	ValidateMountPoint(mountPoint, FString("test.pak"));
	CHECK_STR(*mountPoint, expected);
}

static void TestMountPointValidation()
{
	CheckMountPoint("../../../Game/Content", "/Game/Content/");
	CheckMountPoint("../../../Game//Content/", "/Game/Content/");
	CheckMountPoint("../../../Game/./Content", "/Game/Content/");
	CheckMountPoint("../../../Game/", "/Game/");
	CheckMountPoint("../../../", "/");
	CheckMountPoint("../../../.", "/");
	CheckMountPoint("../../../Game/..", "/");
	CheckMountPoint("../../../Game/../..", "/");
	CheckMountPoint("../../../Game/../../etc", "/");
	CheckMountPoint("../../../../etc", "/");
	CheckMountPoint("../../..\\Game\\Content", "/");
	CheckMountPoint("Game/Content", "/");
	CheckMountPoint("", "/");
	CheckMountPoint("../../../Game/\x01" "bad", "/");

	// A normalized root mount point must still concatenate correctly with an
	// entry name (the readers append without inserting a separator).
	FString rootMount("../../../");
	ValidateMountPoint(rootMount, FString("test.pak"));
	FString combined = rootMount;
	combined += "foo.txt";
	CHECK_STR(*combined, "/foo.txt");

	FString contentMount("../../../Game/Content");
	ValidateMountPoint(contentMount, FString("test.pak"));
	FString combined2 = contentMount;
	combined2 += "file.uasset";
	CHECK_STR(*combined2, "/Game/Content/file.uasset");
}

/*-----------------------------------------------------------------------------*/

void TestPhase1Regressions()
{
	printf("[T11 model filename filter]\n");
	TestModelFilenameFilter();
	printf("[T15 bounded long names]\n");
	TestBoundedLongNames();
	printf("[T13 scan progress lifetime]\n");
	TestScanProgressLifetime();
	printf("[T31 mount point validation]\n");
	TestMountPointValidation();
}
