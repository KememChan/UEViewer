#include "Core.h"
#include "UnCore.h"
#include "UnrealPackage/UnPackage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#endif

/*-----------------------------------------------------------------------------
	Hooks normally provided by the application front-end.
-----------------------------------------------------------------------------*/

#if UNREAL4

int UE4UnversionedPackage(int verMin, int verMax)
{
	appErrorNoLog("Unversioned UE4 packages are not supported by the fuzz harness (range %d-%d)", verMin, verMax);
	return -1;
}

bool UE4EncryptedPak()
{
	return false;
}

#endif // UNREAL4

/*-----------------------------------------------------------------------------
	Targets implemented in FuzzPak.cpp (compiled with the application's /EHs- so
	the pak header's inline __try guards compile).
-----------------------------------------------------------------------------*/

void FuzzPak(const byte* data, int size);
void FuzzDecompress(const byte* data, int size);
void FuzzBC7Prep(const byte* data, int size);
void FuzzIOStore(const byte* data, int size);

/*-----------------------------------------------------------------------------
	Temp file handling shared with FuzzPak.cpp

	The package and pak readers take file paths, so mutated inputs are written
	to a unique temporary file. Every path is remembered and removed by the
	driver after each iteration, even if the target raised an error.
-----------------------------------------------------------------------------*/

static TArray<FString> GTempFiles;
static int GTempIndex;

bool WriteFuzzTempFile(const char* prefix, const byte* data, int size, char* outPath, int outSize)
{
	const char* dir = getenv("TEMP");
	if (!dir || !dir[0]) dir = getenv("TMPDIR");
	if (!dir || !dir[0]) dir = ".";

	appSprintf(outPath, outSize, "%s/ueviewer_fuzz_%s_%d_%d.bin", dir, prefix, (int)appMilliseconds(), GTempIndex++);

	FILE* f = fopen(outPath, "wb");
	if (!f)
	{
		outPath[0] = 0;
		return false;
	}
	bool ok = (size == 0) || (fwrite(data, 1, (size_t)size, f) == (size_t)size);
	fclose(f);
	if (!ok)
	{
		remove(outPath);
		outPath[0] = 0;
		return false;
	}

	GTempFiles.Add(outPath);
	return true;
}

// Companion files (for example a .ucas next to a .utoc) are created directly
// by a target and must be cleaned up with the main temp file.
void AddFuzzTempFile(const char* path)
{
	GTempFiles.Add(path);
}

static void CleanupTempFiles()
{
	for (int i = 0; i < GTempFiles.Num(); i++)
		remove(*GTempFiles[i]);
	GTempFiles.Empty();
}

/*-----------------------------------------------------------------------------
	Targets: package summary, name/import/export tables
-----------------------------------------------------------------------------*/

static void FuzzPackage(const byte* data, int size)
{
	char path[MAX_PACKAGE_PATH];
	if (!WriteFuzzTempFile("pkg", data, size, path, ARRAY_COUNT(path)))
		return;

	// First byte selects the parser family so both the UE3 and UE4 summary and
	// table readers are exercised.
	GForceGame = (size > 0 && (data[0] & 1)) ? GAME_UE4_BASE : GAME_UE3;
	GForcePackageVersion = 0;

	UnPackage* pkg = UnPackage::LoadPackage(path, true);
	if (pkg)
		UnPackage::UnloadPackage(pkg);

	GForceGame = GAME_UNKNOWN;
}

/*-----------------------------------------------------------------------------
	Targets: FString and TArray deserialization
-----------------------------------------------------------------------------*/

static void FuzzFString(const byte* data, int size)
{
	FMemReader Ar(data, size);
	// UE1 uses FCompactIndex lengths, UE3/UE4 plain int32 lengths.
	Ar.Game = (size > 0 && (data[0] & 1)) ? GAME_UE1 : GAME_UE3;
	Ar.ArVer = 800;
	Ar.ArLicenseeVer = 0;

	FString S;
	Ar << S;
}

static void FuzzTArray(const byte* data, int size)
{
	FMemReader Ar(data, size);
	Ar.Game = GAME_UE3;
	Ar.ArVer = 800;

	switch (size ? (data[0] % 3) : 0)
	{
	case 0:
		{
			TArray<int> a;
			Ar << a;
			break;
		}
	case 1:
		{
			TArray<FColor> a;
			Ar << a;
			break;
		}
	default:
		{
			TArray<FString> a;
			Ar << a;
			break;
		}
	}
}

/*-----------------------------------------------------------------------------
	Mutation driver
-----------------------------------------------------------------------------*/

enum
{
	MAX_TARGETS = 8,
	MAX_SEEDS = 24,
	MAX_INPUT_SIZE = 8192,
};

struct FuzzTargetInfo
{
	const char* Name;
	void (*Func)(const byte*, int);
};

static const FuzzTargetInfo GTargets[] = {
	{ "package",     FuzzPackage },
	{ "package",     FuzzPackage },
	{ "fstring",     FuzzFString },
	{ "tarray",      FuzzTArray },
	{ "pak",         FuzzPak },
	{ "decompress",  FuzzDecompress },
	{ "bc7prep",     FuzzBC7Prep },
	{ "iostore",     FuzzIOStore },
};
enum { NUM_TARGETS = ARRAY_COUNT(GTargets) };

static TArray<byte> GSeeds[MAX_TARGETS][MAX_SEEDS];
static int GSeedCount[MAX_TARGETS];

static uint64 GRng;

static uint32 NextRand()
{
	// xorshift64*: deterministic and independent of the platform's rand().
	GRng ^= GRng >> 12;
	GRng ^= GRng << 25;
	GRng ^= GRng >> 27;
	return (uint32)((GRng * 2685821657736338717ULL) >> 32);
}

static bool LoadFile(const char* path, TArray<byte>& out)
{
	FILE* f = fopen(path, "rb");
	if (!f)
		return false;
	fseek(f, 0, SEEK_END);
	long fileSize = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (fileSize < 0 || fileSize > 1024 * 1024)
	{
		fclose(f);
		return false;
	}
	out.Empty((int)fileSize);
	out.AddUninitialized((int)fileSize);
	bool ok = (fileSize == 0) || (fread(out.GetData(), 1, (size_t)fileSize, f) == (size_t)fileSize);
	fclose(f);
	return ok;
}

static bool LoadSeedFile(const char* name, TArray<byte>& out)
{
	static const char* prefixes[] = { "Tests/fixtures/", "fixtures/", "../fixtures/" };
	char path[MAX_PACKAGE_PATH];

	for (const char* prefix : prefixes)
	{
		appSprintf(path, ARRAY_COUNT(path), "%s%s", prefix, name);
		if (appGetFileType(path) == FS_FILE)
			return LoadFile(path, out);
	}
	return false;
}

static void AddSeed(int target, const byte* data, int size)
{
	TArray<byte>& seed = GSeeds[target][GSeedCount[target]];
	seed.Empty(size);
	seed.AddUninitialized(size);
	if (size)
		memcpy(seed.GetData(), data, size);
	GSeedCount[target]++;
}

static void AddFixtureSeed(int target, const char* name)
{
	TArray<byte> data;
	if (LoadSeedFile(name, data))
		AddSeed(target, data.GetData(), data.Num());
}

static void AddIntSeed(int target, const char* text)
{
	AddSeed(target, (const byte*)text, (int)strlen(text));
}

static void InitSeeds()
{
	// Package targets: the valid corpus plus the malformed crash corpus.
	static const char* packageFixtures[] = {
		"ue2_valid.upkg", "ue3_valid.upkg", "ue4_valid.uasset",
		"not_a_package.bin",
		"ue3_bad_export_count.upkg", "ue3_bad_import_count.upkg",
		"ue3_bad_name_count.upkg", "ue3_negative_name_count.upkg",
		"ue3_bad_import_table_size.upkg", "ue3_bad_name_offset.upkg",
		"ue3_bad_export_offset.upkg", "ue3_bad_import_offset.upkg",
		"ue3_truncated.upkg",
		"ue4_bad_export_count.uasset", "ue4_bad_name_count.uasset",
		"ue4_bad_name_offset.uasset", "ue4_bad_export_offset.uasset",
		"ue4_bad_import_table_size.uasset",
	};
	for (const char* name : packageFixtures)
	{
		AddFixtureSeed(0, name);
		AddFixtureSeed(1, name);
	}

	// FString: empty, ANSI, unicode, negative and extreme lengths.
	{
		static const byte empty[] = { 0, 0, 0, 0 };
		static const byte ansi[] = { 6, 0, 0, 0, 'h', 'e', 'l', 'l', 'o', 0 };
		static const byte unicode[] = { 0xFE, 0xFF, 0xFF, 0xFF, 'h', 0, 'i', 0, 0, 0 };
		static const byte huge[] = { 0xFF, 0xFF, 0xFF, 0x7F, 0, 0, 0, 0 };
		static const byte compact[] = { 0x06, 'h', 'e', 'l', 'l', 'o', 0 };
		AddSeed(2, empty, sizeof(empty));
		AddSeed(2, ansi, sizeof(ansi));
		AddSeed(2, unicode, sizeof(unicode));
		AddSeed(2, huge, sizeof(huge));
		AddSeed(2, compact, sizeof(compact));
	}

	// TArray: empty, small, negative count, huge count.
	{
		static const byte emptySeed[] = { 0, 0, 0, 0 };
		static const byte smallSeed[] = { 2, 0, 0, 0, 1, 0, 0, 0, 2, 0, 0, 0 };
		static const byte negativeSeed[] = { 0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0 };
		static const byte hugeSeed[] = { 0xFF, 0xFF, 0xFF, 0x7F, 0, 0, 0, 0 };
		AddSeed(3, emptySeed, sizeof(emptySeed));
		AddSeed(3, smallSeed, sizeof(smallSeed));
		AddSeed(3, negativeSeed, sizeof(negativeSeed));
		AddSeed(3, hugeSeed, sizeof(hugeSeed));
	}

	// Pak: the valid pak plus synthetic index prefixes.
	AddFixtureSeed(4, "test.pak");
	AddIntSeed(4, "../../../");
	AddIntSeed(4, "hello.txt");

	// IOStore: a valid TOC and malformed TOC/block variants. The target writes a
	// matching .ucas companion for every input.
	static const char* iostoreFixtures[] = {
		"test_iostore.utoc",
		"test_iostore_indexed.utoc",
		"test_iostore_bad_dir.utoc",
		"test_iostore_bad_block_index.utoc",
		"test_iostore_bad_block_size.utoc",
		"test_iostore_zero_block.utoc",
		"test_iostore_bad_block_offset.utoc",
		"test_iostore_bad_chunk_offset.utoc",
		"test_iostore_truncated.utoc",
		"test_iostore_bad_counts.utoc",
		"test_iostore_bad_dir_index.utoc",
		"test_iostore_bad_method_name.utoc",
	};
	for (const char* name : iostoreFixtures)
		AddFixtureSeed(7, name);

	// Block decompression: a zlib stream for "hello" prefixed by the method
	// byte, plus raw bytes for the other codecs (they must reject cleanly).
	{
		static const byte zlibHello[] = { COMPRESS_ZLIB, 0x78, 0x9C, 0xCB, 0x48, 0xCD, 0xC9, 0xC9, 0x07, 0x00, 0x06, 0x2C, 0x02, 0x15 };
		AddSeed(5, zlibHello, sizeof(zlibHello));
		AddIntSeed(5, "not compressed data");
	}

	// BC7Prep: one block of mode 0, with a matching 16-byte payload + nibble.
	{
		byte seed[4 + 40 + 17];
		memset(seed, 0, sizeof(seed));
		seed[0] = 1;			// modes[0] = 1
		memcpy(seed + 44, "0123456789abcdef", 16);
		seed[60] = 0;			// mode nibble 0
		AddSeed(6, seed, sizeof(seed));
	}

	// Always provide at least one seed per target so a missing corpus does not
	// silently skip that target.
	for (int t = 0; t < NUM_TARGETS; t++)
		if (GSeedCount[t] == 0)
			AddSeed(t, (const byte*)"\0\0\0\0", 4);
}

static void Mutate(const TArray<byte>& seed, TArray<byte>& out)
{
	out.Empty(seed.Num() + 32);
	out.AddUninitialized(seed.Num());
	if (seed.Num())
		memcpy(out.GetData(), seed.GetData(), seed.Num());

	static const uint32 interesting[] = { 0, 1, 0x7FFFFFFF, 0xFFFFFFFF, 0xFFFF };
	int ops = 1 + (NextRand() % 6);

	for (int i = 0; i < ops; i++)
	{
		int n = out.Num();
		switch (NextRand() % 7)
		{
		case 0:		// flip one bit
			if (n) out[NextRand() % n] ^= (byte)(1u << (NextRand() & 7));
			break;
		case 1:		// replace one byte
			if (n) out[NextRand() % n] = (byte)NextRand();
			break;
		case 2:		// overwrite with an interesting integer
			if (n)
			{
				int pos = NextRand() % n;
				uint32 v = interesting[NextRand() % ARRAY_COUNT(interesting)];
				int cnt = min((int)sizeof(v), n - pos);
				memcpy(&out[pos], &v, cnt);
			}
			break;
		case 3:		// delete a range
			if (n > 1)
			{
				int pos = NextRand() % n;
				int cnt = 1 + (NextRand() % (n - pos));
				out.RemoveAt(pos, cnt);
			}
			break;
		case 4:		// insert a random range
			if (n < MAX_INPUT_SIZE)
			{
				int pos = NextRand() % (n + 1);
				int cnt = 1 + (NextRand() % 16);
				out.InsertZeroed(pos, cnt);
				for (int j = 0; j < cnt; j++)
					out[pos + j] = (byte)NextRand();
			}
			break;
		case 5:		// truncate
			if (n) out.SetNum(NextRand() % (n + 1));
			break;
		default:	// fill a range with 0x00/0xFF
			if (n)
			{
				int pos = NextRand() % n;
				int cnt = min(8, n - pos);
				memset(&out[pos], (NextRand() & 1) ? 0 : 0xFF, cnt);
			}
			break;
		}
	}

	if (out.Num() == 0)
		out.Add(0);
}

// Run one target. On Windows appError() raises the application's SEH code
// (0xE0000001, see Core/CoreWin32.cpp); that is the only exception treated as a
// rejection. Access violations and every other structured exception propagate
// so the harness actually fails on memory corruption. WIN32_USE_SEH is only set
// for the MSVC build; GCC (including the MinGW UBSan build) uses C++ exceptions.
#if WIN32_USE_SEH
static bool RunTargetGuarded(void (*func)(const byte*, int), const byte* data, int size)
{
	__try
	{
		func(data, size);
		return true;
	}
	__except (GetExceptionCode() == 0xE0000001 ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH)
	{
		GError.Reset();
		return false;
	}
}
#else
static bool RunTargetGuarded(void (*func)(const byte*, int), const byte* data, int size)
{
	try
	{
		func(data, size);
		return true;
	}
	catch (...)
	{
		GError.Reset();
		return false;
	}
}
#endif

// libFuzzer entry point. The MSVC/GCC builds use main() below; a Clang
// libFuzzer build can exclude it with -DUMODEL_LIBFUZZER and link this
// function instead.
extern "C" int LLVMFuzzerTestOneInput(const unsigned char* data, size_t dataSize)
{
	if (dataSize > MAX_INPUT_SIZE)
		dataSize = MAX_INPUT_SIZE;
	for (int i = 0; i < NUM_TARGETS; i++)
	{
		RunTargetGuarded(GTargets[i].Func, data, (int)dataSize);
	}
	CleanupTempFiles();
	return 0;
}

#ifndef UMODEL_LIBFUZZER
static void Usage()
{
	printf("Usage: fuzz [--iterations=N] [--seed=N] [--target=NAME] [--file=PATH]\n");
	printf("Targets:");
	for (int i = 0; i < NUM_TARGETS; i++)
		printf(" %s", GTargets[i].Name);
	printf("\n");
}

int main(int argc, char** argv)
{
	int iterations = 500;
	uint64 seed = 0x9E3779B97F4A7C15ULL;
	const char* onlyTarget = NULL;
	const char* inputFile = NULL;

	for (int i = 1; i < argc; i++)
	{
		const char* a = argv[i];
		if (!strncmp(a, "--iterations=", 13))
			iterations = atoi(a + 13);
		else if (!strncmp(a, "--seed=", 7))
			seed = (uint64)strtoull(a + 7, NULL, 10);
		else if (!strncmp(a, "--target=", 9))
			onlyTarget = a + 9;
		else if (!strncmp(a, "--file=", 7))
			inputFile = a + 7;
		else
		{
			Usage();
			return 2;
		}
	}

	if (inputFile)
	{
		// Run one target on an existing file (useful for reproducing a crash).
		TArray<byte> fileData;
		if (!LoadFile(inputFile, fileData))
		{
			printf("fuzz: cannot read %s\n", inputFile);
			return 2;
		}
		for (int i = 0; i < NUM_TARGETS; i++)
		{
			if (onlyTarget && stricmp(onlyTarget, GTargets[i].Name))
				continue;
			bool ok = RunTargetGuarded(GTargets[i].Func, fileData.GetData(), fileData.Num());
			printf("fuzz: %s on %s: %s\n", GTargets[i].Name, inputFile, ok ? "accepted" : "rejected");
			return ok ? 0 : 1;
		}
		printf("fuzz: unknown target %s\n", onlyTarget ? onlyTarget : "(none)");
		return 2;
	}

	if (iterations <= 0)
		iterations = 1;
	if (iterations > 1000000)
		iterations = 1000000;

	InitSeeds();
	GRng = seed ? seed : 1;

	int accepted = 0, rejected = 0, executed = 0;
	unsigned startTime = appMilliseconds();
	TArray<byte> input;

	for (int iteration = 0; iteration < iterations; iteration++)
	{
		// Round-robin the targets, but keep the sequence deterministic.
		int target = iteration % NUM_TARGETS;
		if (onlyTarget && stricmp(onlyTarget, GTargets[target].Name))
			continue;

		int seedIndex = NextRand() % GSeedCount[target];
		Mutate(GSeeds[target][seedIndex], input);

		bool ok = RunTargetGuarded(GTargets[target].Func, input.GetData(), input.Num());

		if (ok) accepted++; else rejected++;
		executed++;
		CleanupTempFiles();
	}

	unsigned elapsed = appMilliseconds() - startTime;
	printf("fuzz: %d iteration(s) in %u ms, %d accepted, %d rejected, 0 crash(es)\n",
		executed, elapsed, accepted, rejected);
	CleanupTempFiles();
	return 0;
}
#endif // UMODEL_LIBFUZZER
