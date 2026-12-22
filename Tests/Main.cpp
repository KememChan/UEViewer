#include "Core.h"
#include "UnCore.h"
#include "UnrealPackage/UnPackage.h"
#include "FileSystem/GameFileSystem.h"
#include "UnrealPackage/PackageUtils.h"

#include <stdio.h>
#include <string.h>
#include <limits.h>

#include "TestHarness.h"

#if _WIN32
extern "C" __declspec(dllimport) int __stdcall FreeLibrary(void* hLibModule);
#endif

/*-----------------------------------------------------------------------------
	Hooks normally provided by the application front-end.
-----------------------------------------------------------------------------*/

#if UNREAL4

int UE4UnversionedPackage(int verMin, int verMax)
{
	appErrorNoLog("Unversioned UE4 packages are not supported by the test executable (range %d-%d)", verMin, verMax);
	return -1;
}

bool UE4EncryptedPak()
{
	return false;
}

#endif // UNREAL4

/*-----------------------------------------------------------------------------
	Minimal assertion framework
-----------------------------------------------------------------------------*/

int G_Checks = 0;
int G_Failures = 0;

// A minimal non-simple raw type so the TArray::SerializeRaw path can be tested
// without pulling in mesh headers.
struct TestRawPair
{
	int A, B;
};
RAW_TYPE(TestRawPair);

static FArchive& operator<<(FArchive& Ar, TestRawPair& P)
{
	return Ar << P.A << P.B;
}

/*-----------------------------------------------------------------------------
	Bounded string helpers
-----------------------------------------------------------------------------*/

static void TestStringHelpers()
{
	char buf[8];

	// Exact fit: "abcdefg" needs 8 bytes including NUL.
	memset(buf, 0xCC, sizeof(buf));
	appStrncpyz(buf, "abcdefg", sizeof(buf));
	CHECK_STR(buf, "abcdefg");

	// Truncation: must always be NUL-terminated inside the buffer.
	memset(buf, 0xCC, sizeof(buf));
	appStrncpyz(buf, "0123456789", sizeof(buf));
	CHECK_STR(buf, "0123456");
	CHECK_INT(buf[7], 0);

	// count == 1 produces an empty string.
	memset(buf, 0xCC, sizeof(buf));
	appStrncpyz(buf, "abc", 1);
	CHECK_STR(buf, "");

	// count == 0 leaves the destination untouched.
	memset(buf, 'x', sizeof(buf));
	appStrncpyz(buf, "abc", 0);
	CHECK_INT(buf[0], 'x');

	// appStrcatn never overflows.
	memset(buf, 0xCC, sizeof(buf));
	appStrncpyz(buf, "abc", sizeof(buf));
	appStrcatn(buf, sizeof(buf), "defgh");
	CHECK_STR(buf, "abcdefg");

	// Concatenating into a full buffer is a no-op.
	appStrcatn(buf, sizeof(buf), "zzz");
	CHECK_STR(buf, "abcdefg");

	// Lower-case copy.
	memset(buf, 0, sizeof(buf));
	appStrncpylwr(buf, "AbC", sizeof(buf));
	CHECK_STR(buf, "abc");

	// Case-insensitive search returns a pointer into the original string.
	const char *src = "Hello/World";
	const char *found = appStristr(src, "world");
	CHECK(found == src + 6);

	// appSprintf truncates safely and always NUL-terminates. MSVC's legacy
	// vsnprintf returns -1 instead of the required length, so accept both.
	char small[6];
	int len = appSprintf(small, sizeof(small), "%s", "abcdefgh");
	CHECK(len < 0 || len == 8);
	CHECK_STR(small, "abcde");

	// Wildcards.
	CHECK(appMatchWildcard("texture.tga", "*.tga"));
	CHECK(!appMatchWildcard("texture.tga", "*.png"));
	CHECK(appMatchWildcard("TEXTURE.TGA", "*.tga", true));

	// appStrdup copies the whole string.
	char *dup = appStrdup("hello");
	CHECK_STR(dup, "hello");
	appFree(dup);
}

/*-----------------------------------------------------------------------------
	FString
-----------------------------------------------------------------------------*/

static void TestFString()
{
	FString s;
	CHECK(s.IsEmpty());
	CHECK_INT(s.Len(), 0);
	CHECK_STR(*s, "");

	s = "abc";
	CHECK_INT(s.Len(), 3);
	CHECK_STR(*s, "abc");

	s += "def";
	CHECK_INT(s.Len(), 6);
	CHECK_STR(*s, "abcdef");

	s.AppendChar('!');
	CHECK_STR(*s, "abcdef!");
	CHECK(s.EndsWith("!"));

	s.RemoveFromEnd("!");
	CHECK_STR(*s, "abcdef");

	CHECK(s.StartsWith("abc"));
	CHECK(!s.StartsWith("bc"));

	s.RemoveFromStart("abc");
	CHECK_STR(*s, "def");

	FString other("def");
	CHECK(s == other);

	FString copy(s);
	CHECK(copy == s);
	CHECK_INT(copy.Len(), 3);

	// FString(int count, const char* src) copies at most 'count' bytes.
	FString partial(3, "abcdef");
	CHECK_STR(*partial, "abc");

	// Trim helpers. Keep the returned FString alive: its internal buffer is
	// what CHECK_STR reads.
	FString trimmed("  padded  ");
	FString trimmedStart = trimmed.TrimStart();
	CHECK_STR(*trimmedStart, "padded  ");
	FString trimmedBoth = trimmed.TrimStartAndEnd();
	CHECK_STR(*trimmedBoth, "padded");

	// Empty must not leave stale contents.
	trimmed.Empty();
	CHECK(trimmed.IsEmpty());

	// Embedded modifications through operator[].
	FString indexed("abc");
	indexed[1] = 'X';
	CHECK_STR(*indexed, "aXc");
}

/*-----------------------------------------------------------------------------
	TArray
-----------------------------------------------------------------------------*/

static void TestTArray()
{
	TArray<int> a;
	CHECK_INT(a.Num(), 0);

	for (int i = 0; i < 5; i++)
	{
		int index = a.Add(i);
		CHECK_INT(index, i);
	}
	CHECK_INT(a.Num(), 5);
	for (int i = 0; i < 5; i++)
		CHECK_INT(a[i], i);

	// Remove a range: 0,1,2,3,4 -> 0,3,4
	a.RemoveAt(1, 2);
	CHECK_INT(a.Num(), 3);
	CHECK_INT(a[0], 0);
	CHECK_INT(a[1], 3);
	CHECK_INT(a[2], 4);

	// RemoveAtSwap copies the last item into the hole: 0,3,4 -> 4,3
	a.RemoveAtSwap(0);
	CHECK_INT(a.Num(), 2);
	CHECK_INT(a[0], 4);
	CHECK_INT(a[1], 3);

	// Insert shifts items: 4,3 -> 4,9,3
	a.Insert(9, 1);
	CHECK_INT(a.Num(), 3);
	CHECK_INT(a[0], 4);
	CHECK_INT(a[1], 9);
	CHECK_INT(a[2], 3);
	CHECK_INT(a.FindItem(9), 1);
	CHECK_INT(a.FindItem(12345), INDEX_NONE);

	CHECK_INT(a.Last(), 3);

	// AddUnique does not duplicate.
	CHECK_INT(a.AddUnique(9), 1);
	CHECK_INT(a.Num(), 3);
	CHECK_INT(a.AddUnique(77), 3);
	CHECK_INT(a.Num(), 4);

	// SetNum resizes; the added elements are uninitialized (POD), so use
	// AddZeroed when zeroed storage is required.
	a.SetNum(6);
	CHECK_INT(a.Num(), 6);
	a.SetNum(2);
	CHECK_INT(a.Num(), 2);
	int zeroIndex = a.AddZeroed(4);
	CHECK_INT(zeroIndex, 2);
	CHECK_INT(a.Num(), 6);
	CHECK_INT(a[5], 0);

	// Empty releases data.
	a.Empty();
	CHECK_INT(a.Num(), 0);

	// TArray of non-POD items: destructors must run on removal (checked by not
	// crashing and by the accounting below).
	TArray<FString> strings;
	strings.Add(FString("one"));
	strings.Add(FString("two"));
	strings.Add(FString("three"));
	CHECK_INT(strings.Num(), 3);
	CHECK_STR(*strings[2], "three");
	strings.RemoveAt(1);
	CHECK_INT(strings.Num(), 2);
	CHECK_STR(*strings[0], "one");
	CHECK_STR(*strings[1], "three");
	strings.Empty();

	// Large but valid allocation still works.
	TArray<byte> big;
	big.Reserve(1 << 20);
	CHECK_INT(big.Num(), 0);
	big.AddZeroed(1024);
	CHECK_INT(big.Num(), 1024);

	// Rejected counts must fail before allocation or writes.
	CHECK(Throws([&]() { TArray<int> bad; bad.Empty(INT_MAX); }));
	CHECK(Throws([&]() { TArray<int> bad; bad.Empty(-1); }));
	CHECK(Throws([&]() { TArray<int> bad; bad.Reserve(INT_MAX); }));

	// AddUninitialized/AddZeroed must reject negative and overflowing counts
	// before the size addition wraps.
	CHECK(Throws([&]() { TArray<int> bad; bad.AddUninitialized(-1); }));
	CHECK(Throws([&]() { TArray<int> bad; bad.AddZeroed(-4); }));
	CHECK(Throws([&]() { TArray<int> bad; bad.AddZeroed(INT_MAX); }));
	{
		TArray<int> full;
		full.AddZeroed(4);
		CHECK(Throws([&]() { full.AddZeroed(INT_MAX - 2); }));
		CHECK_INT(full.Num(), 4);
	}
}

/*-----------------------------------------------------------------------------
	Serialization of TArray and FString
-----------------------------------------------------------------------------*/

static void InitReader(FMemReader &Ar)
{
	// UE3+ serializes lengths/table counts as plain int32 and disables FCompactIndex.
	Ar.Game = GAME_UE3;
	Ar.ArVer = 800;
}

static void TestArraySerialization()
{
	// Valid array of 3 ints.
	{
		byte data[4 + 3 * 4];
		int count = 3;
		memcpy(data, &count, 4);
		int values[3] = { 11, 22, 33 };
		memcpy(data + 4, values, sizeof(values));

		FMemReader Ar(data, sizeof(data));
		InitReader(Ar);
		TArray<int> a;
		Ar << a;
		CHECK_INT(a.Num(), 3);
		if (a.Num() == 3)
		{
			CHECK_INT(a[0], 11);
			CHECK_INT(a[1], 22);
			CHECK_INT(a[2], 33);
		}
		CHECK_INT(Ar.Tell(), (int)sizeof(data));
	}

	// Zero items.
	{
		byte data[4];
		int count = 0;
		memcpy(data, &count, 4);

		FMemReader Ar(data, sizeof(data));
		InitReader(Ar);
		TArray<int> a;
		Ar << a;
		CHECK_INT(a.Num(), 0);
	}

	// Negative count is rejected.
	{
		byte data[4];
		int count = -1;
		memcpy(data, &count, 4);

		FMemReader Ar(data, sizeof(data));
		InitReader(Ar);
		CHECK(Throws([&]() { TArray<int> a; Ar << a; }));
	}

	// INT_MAX items would overflow the allocation limit.
	{
		byte data[4];
		int count = INT_MAX;
		memcpy(data, &count, 4);

		FMemReader Ar(data, sizeof(data));
		InitReader(Ar);
		CHECK(Throws([&]() { TArray<int> a; Ar << a; }));
	}

	// Claimed count exceeds the archive bytes: the read must fail, not over-read.
	{
		byte data[4];
		int count = 1000;
		memcpy(data, &count, 4);

		FMemReader Ar(data, sizeof(data));
		InitReader(Ar);
		CHECK(Throws([&]() { TArray<int> a; Ar << a; }));
	}

	// Count that fits the allocation limit but not the remaining archive:
	// rejected before the element storage is allocated.
	{
		byte data[4 + 8];
		int count = 100;
		memcpy(data, &count, 4);
		memset(data + 4, 0, 8);

		FMemReader Ar(data, sizeof(data));
		InitReader(Ar);
		CHECK(Throws([&]() { TArray<int> a; Ar << a; }));
	}

	// Same check for the raw serializer.
	{
		byte data[4 + 8];
		int count = 100;
		memcpy(data, &count, 4);
		memset(data + 4, 0, 8);

		FMemReader Ar(data, sizeof(data));
		InitReader(Ar);
		CHECK(Throws([&]() { TArray<TestRawPair> a; Ar << a; }));
	}

	// Raw serializer with a valid count.
	{
		byte data[4 + 2 * 8];
		int count = 2;
		memcpy(data, &count, 4);
		TestRawPair values[2] = { { 1, 2 }, { 3, 4 } };
		memcpy(data + 4, values, sizeof(values));

		FMemReader Ar(data, sizeof(data));
		InitReader(Ar);
		TArray<TestRawPair> a;
		Ar << a;
		CHECK_INT(a.Num(), 2);
		if (a.Num() == 2)
		{
			CHECK_INT(a[0].A, 1);
			CHECK_INT(a[0].B, 2);
			CHECK_INT(a[1].A, 3);
			CHECK_INT(a[1].B, 4);
		}
	}

	// Simple serializer (FColor uses SerializeSimple): valid and huge counts.
	{
		byte data[4 + 2 * 4];
		int count = 2;
		memcpy(data, &count, 4);
		FColor colors[2] = { { 1, 2, 3, 4 }, { 5, 6, 7, 8 } };
		memcpy(data + 4, colors, sizeof(colors));

		FMemReader Ar(data, sizeof(data));
		InitReader(Ar);
		TArray<FColor> a;
		Ar << a;
		CHECK_INT(a.Num(), 2);
	}

	{
		byte data[4];
		int count = INT_MAX;
		memcpy(data, &count, 4);

		FMemReader Ar(data, sizeof(data));
		InitReader(Ar);
		CHECK(Throws([&]() { TArray<FColor> a; Ar << a; }));
	}

	// A rejected resize must leave the existing array untouched.
	{
		TArray<int> a;
		a.Add(11);
		a.Add(22);
		CHECK(Throws([&]() { a.Empty(INT_MAX); }));
			CHECK_INT(a.Num(), 2);
			if (a.Num() == 2)
		{
			CHECK_INT(a[0], 11);
			CHECK_INT(a[1], 22);
		}
	}

	// Array of non-POD items.
	{
		const char *texts[2] = { "abc", "de" };
		byte data[256];
		byte *p = data;
		int count = 2;
		memcpy(p, &count, 4); p += 4;
		for (int i = 0; i < 2; i++)
		{
			int len = (int)strlen(texts[i]) + 1;
			memcpy(p, &len, 4); p += 4;
			memcpy(p, texts[i], len); p += len;
		}
		FMemReader Ar(data, p - data);
		InitReader(Ar);
		TArray<FString> strings;
		Ar << strings;
		CHECK_INT(strings.Num(), 2);
		if (strings.Num() == 2)
		{
			CHECK_STR(*strings[0], "abc");
			CHECK_STR(*strings[1], "de");
		}
	}

	// A malformed item in the middle of a non-POD array must not leave
	// unconstructed elements in the array. The destructor may only see the
	// successfully constructed prefix.
	{
		byte data[64];
		byte* p = data;
		int count = 3;
		memcpy(p, &count, 4); p += 4;
		int len = 2;
		memcpy(p, &len, 4); p += 4;
		memcpy(p, "a", 2); p += 2;
		int badLen = INT_MAX;
		memcpy(p, &badLen, 4); p += 4;

		FMemReader Ar(data, (int)(p - data));
		InitReader(Ar);
		TArray<FString> strings;
		CHECK(Throws([&]() { Ar << strings; }));
		CHECK_INT(strings.Num(), 1);
		if (strings.Num() == 1)
			CHECK_STR(*strings[0], "a");
	}
}

static void TestFStringSerialization()
{
	// ANSI string with trailing NUL.
	{
		byte data[64];
		int len = 6;
		memcpy(data, &len, 4);
		memcpy(data + 4, "Hello", 6);

		FMemReader Ar(data, 4 + 6);
		InitReader(Ar);
		FString s;
		Ar << s;
		CHECK_STR(*s, "Hello");
		CHECK_INT(s.Len(), 5);
	}

	// Empty string.
	{
		byte data[4];
		int len = 0;
		memcpy(data, &len, 4);

		FMemReader Ar(data, 4);
		InitReader(Ar);
		FString s("not empty");
		Ar << s;
		CHECK(s.IsEmpty());
		CHECK_STR(*s, "");
	}

	// Missing NUL terminator is rejected.
	{
		byte data[64];
		int len = 5;
		memcpy(data, &len, 4);
		memcpy(data + 4, "Hello", 5);

		FMemReader Ar(data, 4 + 5);
		InitReader(Ar);
		CHECK(Throws([&]() { FString s; Ar << s; }));
	}

	// Unicode string (negative length, UTF-16 data) is converted to ANSI.
	{
		byte data[64];
		// UE stores the terminating NUL in the character count.
		int len = -4;
		memcpy(data, &len, 4);
		uint16 chars[4] = { 'a', 'b', 'c', 0 };
		memcpy(data + 4, chars, sizeof(chars));

		FMemReader Ar(data, 4 + 8);
		InitReader(Ar);
		FString s;
		Ar << s;
		CHECK_STR(*s, "abc");
	}

	// INT_MIN must not be negated into UB.
	{
		byte data[4];
		int len = INT_MIN;
		memcpy(data, &len, 4);

		FMemReader Ar(data, 4);
		InitReader(Ar);
		CHECK(Throws([&]() { FString s; Ar << s; }));
	}

	// Huge positive length is rejected before allocation.
	{
		byte data[4];
		int len = INT_MAX;
		memcpy(data, &len, 4);

		FMemReader Ar(data, 4);
		InitReader(Ar);
		CHECK(Throws([&]() { FString s; Ar << s; }));
	}

	// Length that fits the allocation limit but not the archive must fail.
	{
		byte data[4];
		int len = 100;
		memcpy(data, &len, 4);

		FMemReader Ar(data, 4 + 10);
		InitReader(Ar);
		CHECK(Throws([&]() { FString s; Ar << s; }));
	}

	// ANSI length is rejected against the remaining bytes before the string
	// storage is allocated or read: the position stays right after the length.
	{
		byte data[4 + 10];
		int len = 100;
		memcpy(data, &len, 4);
		memset(data + 4, 'A', 10);

		FMemReader Ar(data, sizeof(data));
		InitReader(Ar);
		CHECK(Throws([&]() { FString s; Ar << s; }));
		CHECK_INT(Ar.Tell(), 4);
	}

	// The exact-fit ANSI string (length includes the terminating NUL) is valid.
	{
		byte data[4 + 2];
		int len = 2;
		memcpy(data, &len, 4);
		data[4] = 'a';
		data[5] = 0;

		FMemReader Ar(data, sizeof(data));
		InitReader(Ar);
		FString s;
		Ar << s;
		CHECK_STR(*s, "a");
		CHECK_INT(Ar.Tell(), (int)sizeof(data));
	}

	// Unicode strings consume two bytes per character, so a negative length
	// that looks small for ANSI is validated with a doubled byte count.
	{
		byte data[4 + 10];
		int len = -100;
		memcpy(data, &len, 4);

		FMemReader Ar(data, sizeof(data));
		InitReader(Ar);
		CHECK(Throws([&]() { FString s; Ar << s; }));
		CHECK_INT(Ar.Tell(), 4);
	}

	// Exact-fit Unicode string.
	{
		byte data[4 + 4];
		int len = -2;
		memcpy(data, &len, 4);
		uint16 chars[2] = { 'a', 0 };
		memcpy(data + 4, chars, sizeof(chars));

		FMemReader Ar(data, sizeof(data));
		InitReader(Ar);
		FString s;
		Ar << s;
		CHECK_STR(*s, "a");
	}

	// Unicode string without a terminating NUL is rejected after a valid read.
	{
		byte data[4 + 4];
		int len = -2;
		memcpy(data, &len, 4);
		uint16 chars[2] = { 'a', 'b' };
		memcpy(data + 4, chars, sizeof(chars));

		FMemReader Ar(data, sizeof(data));
		InitReader(Ar);
		CHECK(Throws([&]() { FString s; Ar << s; }));
	}

	// Negative INT_MAX is a valid int but exceeds the allocation limit.
	{
		byte data[4];
		int len = -INT_MAX;
		memcpy(data, &len, 4);

		FMemReader Ar(data, sizeof(data));
		InitReader(Ar);
		CHECK(Throws([&]() { FString s; Ar << s; }));
	}

	// A malformed UE1 compact index with endless continuation bytes must be
	// rejected before the 32-bit shift overflows.
	{
		byte data[8] = { 0x40, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
		FMemReader Ar(data, sizeof(data));
		InitReader(Ar);
		Ar.Game = GAME_UE1;
		FCompactIndex index;
		CHECK(Throws([&]() { Ar << index; }));
	}
}

/*-----------------------------------------------------------------------------
	Archive bounds and allocation limits
-----------------------------------------------------------------------------*/

static void TestArchiveBounds()
{
	byte data[8];
	memset(data, 0x5A, sizeof(data));

	// Valid access.
	{
		FMemReader Ar(data, sizeof(data));
		int v = 0;
		Ar << v;
		CHECK_INT(Ar.Tell(), 4);
		CHECK_INT(v, 0x5A5A5A5A);
	}

	// Read past the end.
	{
		FMemReader Ar(data, 4);
		int v1 = 0, v2 = 0;
		Ar << v1;
		CHECK(Throws([&]() { Ar << v2; }));
	}

	// Negative serialize size.
	{
		FMemReader Ar(data, sizeof(data));
		char tiny[4];
		CHECK(Throws([&]() { Ar.Serialize(tiny, -1); }));
	}

	// Constructing a reader with NULL data is a hard error.
	CHECK(Throws([]() { FMemReader Ar(NULL, 0); }));

	// Seek to the end is allowed; reading then fails.
	{
		FMemReader Ar(data, 4);
		Ar.Seek(4);
		CHECK(Ar.IsEof());
		int v = 0;
		CHECK(Throws([&]() { Ar << v; }));
	}

	// A NULL destination with a non-zero size must be rejected before memcpy.
	{
		FMemReader Ar(data, sizeof(data));
		CHECK(Throws([&]() { Ar.Serialize(NULL, 4); }));
		CHECK_INT(Ar.Tell(), 0);
	}

	// Negative positions are rejected by Serialize even if a caller bypasses
	// the Seek assertion (e.g. through a corrupted seek target).
	{
		FMemReader Ar(data, sizeof(data));
		CHECK(Throws([&]() { Ar.Seek(-1); }));
	}

	// A negative buffer size cannot be constructed.
	CHECK(Throws([&]() { FMemReader Ar(data, -1); }));

	// FMemWriter validates its arguments and grow arithmetic instead of
	// wrapping the destination size.
	{
		FMemWriter W;
		byte items[4] = { 0x42, 0x43, 0x44, 0x45 };
		W.Serialize(items, 1);
		CHECK_INT(W.GetData().Num(), 1);
		W.Serialize(items, 3);
		CHECK_INT(W.GetData().Num(), 4);
		CHECK(Throws([&]() { W.Serialize(items, -1); }));
		CHECK(Throws([&]() { W.Serialize(NULL, 1); }));
		CHECK_INT(W.GetData().Num(), 4);
	}

	// FFileReader rejects negative sizes, NULL destinations and reads past EOF.
	{
		char path[MAX_PACKAGE_PATH];
		CHECK(GetFixturePath("not_a_package.bin", path, ARRAY_COUNT(path)));
		if (path[0])
		{
			FFileReader Ar(path);
			byte first[4];
			Ar.Serialize(first, 4);
			CHECK_INT(Ar.Tell(), 4);
			CHECK(Throws([&]() { Ar.Serialize(first, -1); }));
			CHECK(Throws([&]() { Ar.Serialize(NULL, 4); }));
			CHECK(Throws([&]() { Ar.Serialize(first, 1 << 20); }));
		}
	}

	// The global operator new rejects impossible sizes before narrowing.
	CHECK(Throws([]() { (void)::operator new((size_t)MAX_ALLOCATION_SIZE); }));
	CHECK(Throws([]() { (void)::operator new[]((size_t)MAX_ALLOCATION_SIZE + 4096); }));

	// The allocator itself accepts size_t, so a request above INT_MAX (or a
	// wrapped APP_SIZE_MAX) must be rejected instead of being truncated to int.
	CHECK(Throws([]() { appMalloc((size_t)MAX_ALLOCATION_SIZE); }));
	CHECK(Throws([]() { appMalloc((size_t)MAX_ALLOCATION_SIZE + 4096); }));
	CHECK(Throws([]() { appMalloc((size_t)INT_MAX); }));
	CHECK(Throws([]() { appMalloc((size_t)-1); }));

	// A rejected realloc must leave the original block untouched.
	{
		byte* block = (byte*)appMalloc(64);
		block[0] = 0xAB;
		block[63] = 0xCD;
		CHECK(Throws([&]() { appRealloc(block, (size_t)MAX_ALLOCATION_SIZE); }));
		CHECK_INT(block[0], 0xAB);
		CHECK_INT(block[63], 0xCD);
		appFree(block);
	}
	CHECK(Throws([]() { appRealloc(NULL, (size_t)MAX_ALLOCATION_SIZE + 1); }));
}

/*-----------------------------------------------------------------------------
	Synthetic package and pak fixtures
-----------------------------------------------------------------------------*/

bool GetFixturePath(const char* name, char* out, int outSize)
{
	// The tests can be started from the repository root or from Tests/.
	static const char* prefixes[] = { "Tests/fixtures/", "fixtures/", "../fixtures/" };
	for (const char* prefix : prefixes)
	{
		appSprintf(out, outSize, "%s%s", prefix, name);
		if (appGetFileType(out) == FS_FILE)
			return true;
	}
	out[0] = 0;
	return false;
}

static void TestUe2Fixture()
{
	char path[MAX_PACKAGE_PATH];
	CHECK(GetFixturePath("ue2_valid.upkg", path, ARRAY_COUNT(path)));
	if (!path[0]) return;

	// Version 68/licensee 0 does not match any known game, so the generic UE2
	// parser is used.
	GForceGame = GAME_UNKNOWN;
	GForcePackageVersion = 0;

	UnPackage* pkg = UnPackage::LoadPackage(path, true);
	CHECK(pkg != NULL);
	if (!pkg) return;

	CHECK_INT(pkg->Summary.NameCount, 4);
	CHECK_INT(pkg->Summary.ImportCount, 1);
	CHECK_INT(pkg->Summary.ExportCount, 1);
	CHECK_STR(pkg->GetName(1), "Package");
	CHECK_STR(pkg->GetName(3), "Class");
	CHECK_STR(*pkg->GetImport(0).ClassName, "Class");
	CHECK_STR(*pkg->GetImport(0).ObjectName, "Object");
	CHECK_STR(*pkg->GetExport(0).ObjectName, "Object");
	CHECK_INT(pkg->GetExport(0).ClassIndex, -1);

	UnPackage::UnloadPackage(pkg);
}

static void TestUe3Fixture()
{
	char path[MAX_PACKAGE_PATH];
	CHECK(GetFixturePath("ue3_valid.upkg", path, ARRAY_COUNT(path)));
	if (!path[0]) return;

	// Force the generic UE3 parser: otherwise a version match could select a
	// game-specific code path.
	GForceGame = GAME_UE3;
	GForcePackageVersion = 0;

	UnPackage* pkg = UnPackage::LoadPackage(path, true);
	CHECK(pkg != NULL);
	if (!pkg)
	{
		GForceGame = GAME_UNKNOWN;
		return;
	}

	CHECK_INT(pkg->Summary.NameCount, 4);
	CHECK_INT(pkg->Summary.ImportCount, 1);
	CHECK_INT(pkg->Summary.ExportCount, 1);
	CHECK_STR(pkg->GetName(0), "None");
	CHECK_STR(pkg->GetName(1), "Package");
	CHECK_STR(pkg->GetName(2), "Object");
	CHECK_STR(pkg->GetName(3), "Class");

	const FObjectImport& imp = pkg->GetImport(0);
	CHECK_STR(*imp.ClassName, "Class");
	CHECK_STR(*imp.ObjectName, "Object");
	CHECK_INT(imp.PackageIndex, 0);

	const FObjectExport& exp = pkg->GetExport(0);
	CHECK_STR(*exp.ObjectName, "Object");
	CHECK_INT(exp.ClassIndex, -1);
	CHECK_INT(exp.SerialSize, 0);

	UnPackage::UnloadPackage(pkg);
	GForceGame = GAME_UNKNOWN;
}

static void TestUe4Fixture()
{
	char path[MAX_PACKAGE_PATH];
	CHECK(GetFixturePath("ue4_valid.uasset", path, ARRAY_COUNT(path)));
	if (!path[0]) return;

	GForceGame = GAME_UE4_BASE;
	GForcePackageVersion = 0;

	UnPackage* pkg = UnPackage::LoadPackage(path, true);
	CHECK(pkg != NULL);
	if (!pkg)
	{
		GForceGame = GAME_UNKNOWN;
		return;
	}

	CHECK_INT(pkg->Summary.NameCount, 4);
	CHECK_INT(pkg->Summary.ImportCount, 1);
	CHECK_INT(pkg->Summary.ExportCount, 1);
	CHECK_INT(pkg->Summary.FileVersion, 300);
	CHECK_STR(pkg->GetName(1), "Package");
	CHECK_STR(pkg->GetName(3), "Class");
	CHECK_STR(*pkg->GetImport(0).ClassName, "Class");
	CHECK_STR(*pkg->GetExport(0).ObjectName, "Object");

	UnPackage::UnloadPackage(pkg);
	GForceGame = GAME_UNKNOWN;
}

static void TestPakCompression()
{
	char path[MAX_PACKAGE_PATH];
	char data[64];

	// A valid single-block compressed pak must decode to the original payload.
	CHECK(GetFixturePath("test_compressed.pak", path, ARRAY_COUNT(path)));
	if (path[0])
	{
		memset(data, 0, sizeof(data));
		CHECK(ReadPakFixtureFile(path, data, sizeof(data) - 1));
		CHECK_STR(data, "hello pak fixture\n");
	}

	// A corrupt compressed block must raise an error instead of returning
	// zero-filled data.
	CHECK(GetFixturePath("test_compressed_corrupt.pak", path, ARRAY_COUNT(path)));
	if (path[0])
		CHECK(Throws([&]() { ReadPakFixtureFile(path, data, sizeof(data) - 1); }));

	// An unknown compression method falls back to codec detection and succeeds.
	CHECK(GetFixturePath("test_compressed_bad_method.pak", path, ARRAY_COUNT(path)));
	if (path[0])
	{
		memset(data, 0, sizeof(data));
		CHECK(ReadPakFixtureFile(path, data, sizeof(data) - 1));
		CHECK_STR(data, "hello pak fixture\n");
	}

	// A compression block that extends past the end of the file must be
	// rejected before the read.
	CHECK(GetFixturePath("test_compressed_truncated.pak", path, ARRAY_COUNT(path)));
	if (path[0])
		CHECK(Throws([&]() { ReadPakFixtureFile(path, data, sizeof(data) - 1); }));
}

static void TestPakMountPointFixture()
{
	char path[MAX_PACKAGE_PATH];
	char mount[MAX_PACKAGE_PATH];
	char data[64];

	// The mount point tries to climb above the pak root. It must be repaired to
	// "/" before the entry name is appended, and the file must remain readable.
	CHECK(GetFixturePath("test_pak_bad_mount.pak", path, ARRAY_COUNT(path)));
	if (!path[0]) return;

	CHECK(GetPakMountPoint(path, mount, ARRAY_COUNT(mount)));
	CHECK_STR(mount, "/");
	CHECK(strstr(mount, "etc") == NULL);
	CHECK(strstr(mount, "..") == NULL);

	memset(data, 0, sizeof(data));
	CHECK(ReadPakFixtureFile(path, data, sizeof(data) - 1));
	CHECK_STR(data, "hello pak fixture\n");
}

static void TestIOStoreFixtures()
{
	char path[MAX_PACKAGE_PATH];
	char data[64];

	// A valid global container with one uncompressed chunk.
	CHECK(GetFixturePath("test_iostore.utoc", path, ARRAY_COUNT(path)));
	if (!path[0]) return;
	memset(data, 0, sizeof(data));
	CHECK(ReadIOStoreFixtureFile(path, data, sizeof(data) - 1));
	CHECK_STR(data, "hello iostore fixture\n");

	// T28: repeated open/read/close must not leak or corrupt the reader state.
	CHECK(IOStoreOpenCloseStress(path, 256, data, sizeof(data)));
	CHECK_STR(data, "hello iostore fixture\n");

	// T31: a valid indexed container must walk its directory tree and register
	// the file and folder under the normalized mount point.
	path[0] = 0;
	CHECK(GetFixturePath("test_iostore_indexed.utoc", path, ARRAY_COUNT(path)));
	if (path[0])
	{
		CHECK(AttachIndexedIOStoreFixture(path));
		const CGameFileInfo* file = CGameFileInfo::Find("hello_iostore.txt");
		CHECK(file != NULL);
		if (file)
		{
			CHECK(file->IsIOStoreFile());
			CHECK_INT((int)file->Size, (int)strlen("hello iostore fixture\n"));
			FString rel = file->GetRelativeName();
			CHECK_STR(*rel, "/Game/Content/hello_iostore.txt");

			FArchive* ar = file->CreateReader(true);
			CHECK(ar != NULL);
			if (ar)
			{
				memset(data, 0, sizeof(data));
				ar->Serialize(data, (int)strlen("hello iostore fixture\n"));
				CHECK_STR(data, "hello iostore fixture\n");
				delete ar;
			}
		}
	}

	// An indexed TOC whose directory name contains ".." must not register any
	// file from that directory.
	path[0] = 0;
	CHECK(GetFixturePath("test_iostore_bad_dir.utoc", path, ARRAY_COUNT(path)));
	if (path[0])
	{
		CHECK(AttachIndexedIOStoreFixture(path));
		CHECK(CGameFileInfo::Find("traversal_victim.txt") == NULL);
	}

	// TOCs that must be rejected before any read.
	static const char* badTocs[] = {
		"test_iostore_bad_block_offset.utoc",
		"test_iostore_bad_chunk_offset.utoc",
		"test_iostore_truncated.utoc",
		"test_iostore_bad_counts.utoc",
		"test_iostore_bad_dir_index.utoc",
		"test_iostore_bad_method_name.utoc",
	};
	for (const char* name : badTocs)
	{
		path[0] = 0;
		CHECK(GetFixturePath(name, path, ARRAY_COUNT(path)));
		if (!path[0]) continue;
		bool attached = AttachIOStoreFixture(path);
		if (attached) printf("      (unexpected TOC acceptance for %s)\n", name);
		CHECK(!attached);
	}

	// TOCs which attach but describe broken blocks: the first read must fail
	// through the normal error path instead of reading out of bounds.
	static const char* badBlocks[] = {
		"test_iostore_bad_block_index.utoc",
		"test_iostore_bad_block_size.utoc",
		"test_iostore_zero_block.utoc",
	};
	for (const char* name : badBlocks)
	{
		path[0] = 0;
		CHECK(GetFixturePath(name, path, ARRAY_COUNT(path)));
		if (!path[0]) continue;
		CHECK(AttachIOStoreFixture(path));
		bool threw = Throws([&]() { ReadIOStoreFixtureFile(path, data, sizeof(data) - 1); });
		if (!threw) printf("      (no block error for %s)\n", name);
		CHECK(threw);
	}
}

static void TestMalformedFixtures()
{
	char path[MAX_PACKAGE_PATH];

	// Not a package: rejected with a NULL result, no exception.
	CHECK(GetFixturePath("not_a_package.bin", path, ARRAY_COUNT(path)));
	if (path[0])
	{
		GForceGame = GAME_UNKNOWN;
		CHECK(UnPackage::LoadPackage(path, true) == NULL);
	}

	// Negative export count must fail before allocating the export table.
	CHECK(GetFixturePath("ue3_bad_export_count.upkg", path, ARRAY_COUNT(path)));
	if (path[0])
	{
		GForceGame = GAME_UE3;
		CHECK(Throws([&]() {
			UnPackage* pkg = UnPackage::LoadPackage(path, true);
			UnPackage::UnloadPackage(pkg);
		}));
		GForceGame = GAME_UNKNOWN;
	}

	// Name table offset past the end of the file must fail cleanly.
	CHECK(GetFixturePath("ue3_bad_name_offset.upkg", path, ARRAY_COUNT(path)));
	if (path[0])
	{
		GForceGame = GAME_UE3;
		CHECK(Throws([&]() {
			UnPackage* pkg = UnPackage::LoadPackage(path, true);
			UnPackage::UnloadPackage(pkg);
		}));
		GForceGame = GAME_UNKNOWN;
	}

	// Crash corpus: malformed tables, offsets and a truncated summary. Every
	// case must raise an error or return NULL, never read outside the file or
	// allocate an unreasonable amount of memory.
	static const struct
	{
		const char* name;
		int game;
	} badPackages[] = {
		{ "ue3_bad_import_count.upkg", GAME_UE3 },
		{ "ue3_bad_name_count.upkg",   GAME_UE3 },
		{ "ue3_negative_name_count.upkg", GAME_UE3 },
		{ "ue3_bad_import_table_size.upkg", GAME_UE3 },
		{ "ue3_bad_export_offset.upkg", GAME_UE3 },
		{ "ue3_bad_import_offset.upkg", GAME_UE3 },
		{ "ue3_truncated.upkg",         GAME_UE3 },
		{ "ue4_bad_export_count.uasset", GAME_UE4_BASE },
		{ "ue4_bad_name_count.uasset",   GAME_UE4_BASE },
		{ "ue4_bad_name_offset.uasset",  GAME_UE4_BASE },
		{ "ue4_bad_export_offset.uasset", GAME_UE4_BASE },
		{ "ue4_bad_import_table_size.uasset", GAME_UE4_BASE },
	};

	for (const auto& bad : badPackages)
	{
		path[0] = 0;
		CHECK(GetFixturePath(bad.name, path, ARRAY_COUNT(path)));
		if (!path[0]) continue;

		GForceGame = bad.game;
		bool badThrew = Throws([&]() {
			UnPackage* pkg = UnPackage::LoadPackage(path, true);
			UnPackage::UnloadPackage(pkg);
		});
		if (!badThrew) printf("      (no error for %s)\n", bad.name);
		CHECK(badThrew);
		GForceGame = GAME_UNKNOWN;
	}
}

/*-----------------------------------------------------------------------------
	T27: failed IOStore package loading must not leave a stale registration
-----------------------------------------------------------------------------*/

#if UNREAL4

namespace
{

class FTruncatedPackageVfs : public FVirtualFileSystem
{
public:
	explicit FTruncatedPackageVfs(const char* InPath)
	: Path(InPath)
	{}

	virtual bool AttachReader(FArchive* reader, FString& error) override
	{
		error = "not used by this test";
		return false;
	}

	virtual FArchive* CreateReader(int index) override
	{
		// The registered name ends in .uasset so that it is treated as a package,
		// while the contents are too small to hold an IOStore summary.
		return new FFileReader(*Path, EFileArchiveOptions::Default);
	}

	FString Path;
};

} // namespace

static void TestIOStoreRegistrationRollback()
{
	char truncatedPath[MAX_PACKAGE_PATH];
	if (!GetFixturePath("not_a_package.bin", ARRAY_ARG(truncatedPath)))
		return;

	// Keep the VFS alive: the registered CGameFileInfo keeps a pointer to it.
	static FTruncatedPackageVfs vfs(truncatedPath);

	CRegisterFileInfo info;
	info.Filename = "T27/Truncated.uasset";
	info.Size = 20;			// must stay >= 16 so that the package flag is kept
	info.Flags = CGameFileInfo::GFI_IOStoreFile;
	info.IndexInArchive = 0;

	CGameFileInfo* file = vfs.RegisterFile(info);
	CHECK(file != NULL);
	if (!file) return;
	CHECK(file->IsPackage());
	CHECK(file->IsIOStoreFile());
	CHECK(file->Package == NULL);

	int packageCount = UnPackage::GetPackageMap().Num();
	for (int attempt = 0; attempt < 3; attempt++)
	{
		CHECK(Throws([&]() {
			UnPackage* pkg = UnPackage::LoadPackage(file, true);
			UnPackage::UnloadPackage(pkg);
		}));
		// A failed load must not leave the file pointing at freed memory, and
		// a retry must take the same path instead of returning a stale package.
		CHECK(file->Package == NULL);
		CHECK(UnPackage::GetPackageMap().Num() == packageCount);
	}
}

#endif // UNREAL4

/*-----------------------------------------------------------------------------
	T32: package scan cache validation
-----------------------------------------------------------------------------*/

static void WriteCacheU32(FILE* f, uint32 v)
{
	fwrite(&v, sizeof(v), 1, f);
}

static void WriteCacheI64(FILE* f, int64 v)
{
	fwrite(&v, sizeof(v), 1, f);
}

static void WriteCacheU16(FILE* f, uint16 v)
{
	fwrite(&v, sizeof(v), 1, f);
}

// TArray<char> (and therefore FString) uses the UE compact index when the
// archive has no UE3+ game set, which is the case for the cache writer.
static void WriteCacheCompactIndex(FILE* f, int32 value)
{
	byte b = 0;
	int v = value;
	if (v < 0)
	{
		v = -v;
		b |= 0x80;
	}
	b |= (byte)(v & 0x3F);
	if (v <= 0x3F)
	{
		fputc(b, f);
		return;
	}
	b |= 0x40;
	v >>= 6;
	fputc(b, f);
	while (v)
	{
		b = (byte)(v & 0x7F);
		v >>= 7;
		if (v) b |= 0x80;
		fputc(b, f);
	}
}

static void WriteCacheString(FILE* f, const char* s)
{
	int32 len = (int32)strlen(s) + 1;
	WriteCacheCompactIndex(f, len);
	fwrite(s, 1, (size_t)len, f);
}

static void WriteCacheEntry(FILE* f, const char* name, int64 size, int64 fileTime,
	int skel, int stat, int anim, int tex)
{
	WriteCacheString(f, name);
	WriteCacheI64(f, size);
	WriteCacheI64(f, fileTime);
	WriteCacheU16(f, (uint16)skel);
	WriteCacheU16(f, (uint16)stat);
	WriteCacheU16(f, (uint16)anim);
	WriteCacheU16(f, (uint16)tex);
}

static void WriteCacheHeader(FILE* f, uint32 magic, uint32 version, uint32 rootHash, uint32 entryCount)
{
	WriteCacheU32(f, magic);
	WriteCacheU32(f, version);
	WriteCacheU32(f, rootHash);
	WriteCacheI64(f, 0);
	WriteCacheU32(f, entryCount);
	WriteCacheString(f, "test-root");
}

static void TestPackageScanCache()
{
	char truncatedPath[MAX_PACKAGE_PATH];
	if (!GetFixturePath("not_a_package.bin", ARRAY_ARG(truncatedPath)))
		return;

	// The cache loader looks files up in the global file list, so register
	// entries with known sizes/times. The VFS is static because the registered
	// CGameFileInfo keeps a pointer to it.
	static FTruncatedPackageVfs vfs(truncatedPath);
	auto Register = [&](const char* name, int64 size, int64 fileTime) -> CGameFileInfo*
	{
		CRegisterFileInfo info;
		info.Filename = name;
		info.Size = size;
		info.FileTime = fileTime;
		info.IndexInArchive = 0;
		CGameFileInfo* file = vfs.RegisterFile(info);
		if (file)
		{
			file->IsPackageScanned = false;
			file->NumSkeletalMeshes = file->NumStaticMeshes = 0;
			file->NumAnimations = file->NumTextures = 0;
		}
		return file;
	};

	CGameFileInfo* good = Register("T32/CacheGood.uasset", 1234, 111);
	CGameFileInfo* badSize = Register("T32/CacheBadSize.uasset", 2345, 222);
	CGameFileInfo* badTime = Register("T32/CacheBadTime.uasset", 3456, 333);
	CHECK(good && badSize && badTime);
	if (!good || !badSize || !badTime) return;

	const char* cachePath = "test_pkgcache_tmp.dat";
	uint32 rootHash = GetPackageScanCacheRootHash();

	// A valid cache restores matching entries and rejects stale size/time.
	FILE* f = fopen(cachePath, "wb");
	CHECK(f != NULL);
	if (!f) return;
	WriteCacheHeader(f, PKG_CACHE_MAGIC, PKG_CACHE_VERSION, rootHash, 3);
	WriteCacheEntry(f, "T32/CacheGood.uasset", 1234, 111, 1, 2, 3, 4);
	WriteCacheEntry(f, "T32/CacheBadSize.uasset", 9999, 222, 5, 6, 7, 8);
	WriteCacheEntry(f, "T32/CacheBadTime.uasset", 3456, 9999, 9, 10, 11, 12);
	fclose(f);

	CHECK(LoadPackageScanCacheFile(cachePath));
	CHECK(good->IsPackageScanned);
	CHECK_INT(good->NumSkeletalMeshes, 1);
	CHECK_INT(good->NumStaticMeshes, 2);
	CHECK_INT(good->NumAnimations, 3);
	CHECK_INT(good->NumTextures, 4);
	CHECK(!badSize->IsPackageScanned);
	CHECK(!badTime->IsPackageScanned);

	// Wrong magic or version is ignored without throwing.
	good->IsPackageScanned = false;
	f = fopen(cachePath, "wb");
	WriteCacheHeader(f, 0x12345678, PKG_CACHE_VERSION, rootHash, 0);
	fclose(f);
	CHECK(!LoadPackageScanCacheFile(cachePath));
	CHECK(!good->IsPackageScanned);

	f = fopen(cachePath, "wb");
	WriteCacheHeader(f, PKG_CACHE_MAGIC, PKG_CACHE_VERSION + 1, rootHash, 0);
	fclose(f);
	CHECK(!LoadPackageScanCacheFile(cachePath));

	// A cache for another game directory is ignored.
	f = fopen(cachePath, "wb");
	WriteCacheHeader(f, PKG_CACHE_MAGIC, PKG_CACHE_VERSION, rootHash + 1, 0);
	fclose(f);
	CHECK(!LoadPackageScanCacheFile(cachePath));

	// Truncated entry after one valid record: the valid prefix is restored and
	// the loader stops at the damage instead of raising an engine error.
	good->IsPackageScanned = false;
	f = fopen(cachePath, "wb");
	WriteCacheHeader(f, PKG_CACHE_MAGIC, PKG_CACHE_VERSION, rootHash, 2);
	WriteCacheEntry(f, "T32/CacheGood.uasset", 1234, 111, 7, 8, 9, 10);
	WriteCacheCompactIndex(f, 0);	// empty name of the truncated second entry
	WriteCacheI64(f, 1);			// only part of its fixed payload
	fwrite("abc", 1, 3, f);			// keep it above the minimum-entry precheck
	fclose(f);
	CHECK(!Throws([&]() { LoadPackageScanCacheFile(cachePath); }));
	CHECK(good->IsPackageScanned);
	CHECK_INT(good->NumTextures, 10);

	// A corrupt string length must be rejected before any read.
	good->IsPackageScanned = false;
	f = fopen(cachePath, "wb");
	WriteCacheHeader(f, PKG_CACHE_MAGIC, PKG_CACHE_VERSION, rootHash, 1);
	WriteCacheCompactIndex(f, 0x7FFFFFFF);
	WriteCacheI64(f, 0);
	WriteCacheI64(f, 0);
	WriteCacheI64(f, 0);
	fclose(f);
	CHECK(!Throws([&]() { LoadPackageScanCacheFile(cachePath); }));
	CHECK(!good->IsPackageScanned);

	// An absurd entry count is rejected before the loop.
	f = fopen(cachePath, "wb");
	WriteCacheHeader(f, PKG_CACHE_MAGIC, PKG_CACHE_VERSION, rootHash, 0xFFFFFFFF);
	fclose(f);
	CHECK(!LoadPackageScanCacheFile(cachePath));

	// Round-trip through the real writer and the real location. This catches a
	// mismatch between the FString serialization used by Save and the explicit
	// parser used by Load.
	good->IsPackageScanned = true;
	good->NumTextures = 42;
	CHECK(SavePackageScanCache());
	good->IsPackageScanned = false;
	good->NumTextures = 0;
	CHECK(LoadPackageScanCache());
	CHECK(good->IsPackageScanned);
	CHECK_INT(good->NumTextures, 42);
	CHECK(ClearPackageScanCache());

	remove(cachePath);
}

/*-----------------------------------------------------------------------------
	Checked arithmetic
-----------------------------------------------------------------------------*/

static void TestCheckedArithmetic()
{
	int64 r64 = 0;

	// int64 add
	CHECK(CheckedAdd(1, 2, r64));           CHECK(r64 == 3);
	CHECK(CheckedAdd(APP_INT64_MAX, 0, r64));   CHECK(r64 == APP_INT64_MAX);
	CHECK(CheckedAdd(APP_INT64_MIN, 0, r64));   CHECK(r64 == APP_INT64_MIN);
	CHECK(CheckedAdd(APP_INT64_MIN, APP_INT64_MAX, r64)); CHECK(r64 == -1);
	CHECK(!CheckedAdd(APP_INT64_MAX, 1, r64));
	CHECK(!CheckedAdd(APP_INT64_MIN, -1, r64));

	// int64 subtract
	CHECK(CheckedSub(5, 7, r64));           CHECK(r64 == -2);
	CHECK(CheckedSub(APP_INT64_MAX, APP_INT64_MAX, r64)); CHECK(r64 == 0);
	CHECK(CheckedSub(APP_INT64_MIN, APP_INT64_MIN, r64)); CHECK(r64 == 0);
	CHECK(!CheckedSub(APP_INT64_MAX, -1, r64));
	CHECK(!CheckedSub(APP_INT64_MIN, 1, r64));

	// int64 multiply
	CHECK(CheckedMul(0, APP_INT64_MIN, r64));   CHECK(r64 == 0);
	CHECK(CheckedMul(APP_INT64_MIN, 1, r64));   CHECK(r64 == APP_INT64_MIN);
	CHECK(CheckedMul(-1, 42, r64));         CHECK(r64 == -42);
	CHECK(CheckedMul(-3, -4, r64));         CHECK(r64 == 12);
	CHECK(!CheckedMul(APP_INT64_MAX, 2, r64));
	CHECK(!CheckedMul(APP_INT64_MIN, -1, r64));
	CHECK(!CheckedMul(APP_INT64_MAX, APP_INT64_MAX, r64));

	// size_t variants
	size_t rs = 0;
	CHECK(CheckedAddSize(1, 2, rs));        CHECK(rs == 3);
	CHECK(CheckedAddSize(0, APP_SIZE_MAX, rs)); CHECK(rs == APP_SIZE_MAX);
	CHECK(!CheckedAddSize(APP_SIZE_MAX, 1, rs));
	CHECK(CheckedSubSize(7, 5, rs));        CHECK(rs == 2);
	CHECK(!CheckedSubSize(5, 7, rs));
	CHECK(CheckedMulSize(6, 7, rs));        CHECK(rs == 42);
	CHECK(CheckedMulSize(0, APP_SIZE_MAX, rs)); CHECK(rs == 0);
	CHECK(!CheckedMulSize(APP_SIZE_MAX, 2, rs));

	// count * elementSize against a byte limit
	int64 bytes = 0;
	CHECK(CheckedArrayBytes(10, 8, 1024, bytes));  CHECK(bytes == 80);
	CHECK(CheckedArrayBytes(0, 8, 1024, bytes));   CHECK(bytes == 0);
	CHECK(!CheckedArrayBytes(-1, 8, 1024, bytes));
	CHECK(!CheckedArrayBytes(10, 0, 1024, bytes));
	CHECK(!CheckedArrayBytes(10, 8, 79, bytes));
	CHECK(!CheckedArrayBytes(APP_INT64_MAX, 8, APP_INT64_MAX, bytes));
	CHECK(!CheckedArrayBytes(APP_INT64_MAX / 2, 4, APP_INT64_MAX, bytes));
}

/*-----------------------------------------------------------------------------
	Path sanitizer
-----------------------------------------------------------------------------*/

static void TestPathSanitizer()
{
	CHECK(appPathContainsParent("../evil"));
	CHECK(appPathContainsParent("..\\evil"));
	CHECK(appPathContainsParent("a/../b"));
	CHECK(appPathContainsParent("a/..\\b"));
	CHECK(appPathContainsParent(".."));
	CHECK(!appPathContainsParent(""));
	CHECK(!appPathContainsParent("a/..b/c"));
	CHECK(!appPathContainsParent("a/.../c"));
	CHECK(!appPathContainsParent("normal/path/file.txt"));
	CHECK(!appPathContainsParent("./normal"));
	CHECK(!appPathContainsParent(NULL));

	char name[32];
	appStrncpyz(name, "a\\b//c.txt", sizeof(name));
	appNormalizeFilename(name);
	CHECK_STR(name, "a/b/c.txt");

	// T29: shared normalization. Slashes are unified, "." is dropped and ".."
	// is resolved; escaping above the root is rejected.
	char out[APP_PATH_MAX];
	CHECK(appNormalizePath("a/b/c", out, sizeof(out)));
	CHECK_STR(out, "a/b/c");
	CHECK(appNormalizePath("a\\b//c", out, sizeof(out)));
	CHECK_STR(out, "a/b/c");
	CHECK(appNormalizePath("./a/./b/", out, sizeof(out)));
	CHECK_STR(out, "a/b");
	CHECK(appNormalizePath("a/../b", out, sizeof(out)));
	CHECK_STR(out, "b");
	CHECK(appNormalizePath("a/b/../../c", out, sizeof(out)));
	CHECK_STR(out, "c");
	CHECK(appNormalizePath("/a//b/../c/", out, sizeof(out)));
	CHECK_STR(out, "/a/c");
	CHECK(appNormalizePath("C:\\Games\\Out\\", out, sizeof(out)));
	CHECK_STR(out, "C:/Games/Out");
	CHECK(appNormalizePath("\\\\server\\share\\dir", out, sizeof(out)));
	CHECK_STR(out, "//server/share/dir");
	CHECK(appNormalizePath(".", out, sizeof(out)));
	CHECK_STR(out, ".");
	CHECK(!appNormalizePath("", out, sizeof(out)));
	CHECK_STR(out, "");
	CHECK(!appNormalizePath("../x", out, sizeof(out)));
	CHECK(!appNormalizePath("a/../../x", out, sizeof(out)));
	CHECK(!appNormalizePath("//server", out, sizeof(out)));
	CHECK(!appNormalizePath("a\nb", out, sizeof(out)));
	CHECK(!appNormalizePath("a/\x01" "b", out, sizeof(out)));
	// Truncation must fail instead of writing past a smaller buffer.
	CHECK(!appNormalizePath("abcdef", out, 3));
	CHECK(!appNormalizePath("a/b", out, 3));

	// T29: containment. A name from a package cannot escape the output root.
	CHECK(appPathIsContained("C:/Out", "C:/Out/file.txt"));
	CHECK(appPathIsContained("C:/Out", "C:/Out"));
	CHECK(appPathIsContained("C:/Out", "C:\\Out\\Sub\\file"));
	CHECK(appPathIsContained("C:/Out", "C:/Out/Sub/../file"));
	CHECK(!appPathIsContained("C:/Out", "C:/Out2/file"));
	CHECK(!appPathIsContained("C:/Out", "C:/Out/../evil"));
	CHECK(!appPathIsContained("C:/Out", "C:/Out/a/../../evil"));
	CHECK(!appPathIsContained("C:/Out", "D:/Out/file"));
	CHECK(appPathIsContained("Export", "Export/a"));
	CHECK(appPathIsContained("Export/", "Export/a/b"));
	CHECK(!appPathIsContained("Export", "Other/a"));
	CHECK(!appPathIsContained("Export", "Export/../Other"));
	CHECK(appPathIsContained(".", "foo/bar"));
	CHECK(appPathIsContained(".", "foo/../bar"));
	CHECK(!appPathIsContained(".", "../evil"));
	CHECK(!appPathIsContained(".", "/abs"));
	CHECK(!appPathIsContained(".", "C:/x"));
	CHECK(!appPathIsContained("C:/Out", "C:/Out/\x01x"));
	// The configured base may legitimately contain leading ".." components.
	CHECK(appPathIsContained("../Out", "../Out/file"));
	CHECK(appPathIsContained("../Out", "../Out/sub/../file"));
	CHECK(appPathIsContained("../Out", "../Out/../Out/other"));
	CHECK(!appPathIsContained("../Out", "../Other/file"));
	CHECK(!appPathIsContained("../Out", "../Out/../../evil"));
	// Absolute paths must not climb above their root.
	CHECK(!appPathIsContained("C:/", "C:/../evil"));
	CHECK(!appPathIsContained("C:/Out", "C:/Out/../../../evil"));
	// Windows removes trailing dots/spaces, which must not turn a component
	// into a parent reference.
	CHECK(!appNormalizePath("a/.. /b", out, sizeof(out)));
	CHECK(!appNormalizePath("a/.../b", out, sizeof(out)));
	CHECK(!appPathIsContained("C:/Out", "C:/Out/.. /evil"));
	CHECK(!appPathIsContained("C:/Out", "C:/Out/.../evil"));

	// T29: relative-path validation used before combining with entry names.
	CHECK(appIsSafeRelativePath("Game/Content/Map"));
	CHECK(appIsSafeRelativePath("a/../b"));
	CHECK(!appIsSafeRelativePath("../x"));
	CHECK(!appIsSafeRelativePath("/abs"));
	CHECK(!appIsSafeRelativePath("\\\\server\\share"));
	CHECK(!appIsSafeRelativePath("C:/x"));
	CHECK(!appIsSafeRelativePath(""));
	CHECK(!appIsSafeRelativePath("a\nb"));

	// T29: filename-component sanitization for object and package names.
	appSanitizeFileName("../../evil", out, sizeof(out));
	CHECK_STR(out, ".._.._evil");
	appSanitizeFileName("a/b\\c:d*e?f\"g<h>i|j", out, sizeof(out));
	CHECK_STR(out, "a_b_c_d_e_f_g_h_i_j");
	appSanitizeFileName("..", out, sizeof(out));
	CHECK_STR(out, "_");
	appSanitizeFileName(".", out, sizeof(out));
	CHECK_STR(out, "_");
	appSanitizeFileName("", out, sizeof(out));
	CHECK_STR(out, "_");
	appSanitizeFileName("name. ", out, sizeof(out));
	CHECK_STR(out, "name");
	appSanitizeFileName("CON", out, sizeof(out));
	CHECK_STR(out, "_CON");
	appSanitizeFileName("con.txt", out, sizeof(out));
	CHECK_STR(out, "_con.txt");
	appSanitizeFileName("COM1", out, sizeof(out));
	CHECK_STR(out, "_COM1");
	appSanitizeFileName("LPT9", out, sizeof(out));
	CHECK_STR(out, "_LPT9");
	appSanitizeFileName("Console", out, sizeof(out));
	CHECK_STR(out, "Console");

	char longName[64];
	memset(longName, 'A', sizeof(longName) - 1);
	longName[sizeof(longName) - 1] = 0;
	appSanitizeFileName(longName, out, 16);
	CHECK_INT((int)strlen(out), 15);
	CHECK(out[15] == 0);
}

/*-----------------------------------------------------------------------------
	T33: thread-local error context

	A worker must own a separate GError context: resetting or overwriting it
	must not clear the error history of the main thread. The probe lives in
	ThreadProbe.cpp because it needs an OS thread API, not the C++ <thread>
	header (which conflicts with the engine's custom operator new).
-----------------------------------------------------------------------------*/

static void TestThreadLocalErrorContext()
{
	int result = RunThreadLocalErrorContextProbe();
	CHECK((result & TLEC_SAW_EMPTY) != 0);
	CHECK((result & TLEC_SAW_OWN_WRITE) != 0);
	CHECK((result & TLEC_MAIN_INTACT) != 0);

	GError.Reset();
}

/*-----------------------------------------------------------------------------
	T38: executable-relative DLL loading
-----------------------------------------------------------------------------*/

static void TestExecutableRelativeLoading()
{
	char exePath[APP_PATH_MAX * 2];
	char exeDir[APP_PATH_MAX];
	char path[APP_PATH_MAX];

	CHECK(appGetExecutablePath(ARRAY_ARG(exePath)));
	CHECK(exePath[0] != 0);
	CHECK(appGetExecutableDir(ARRAY_ARG(exeDir)));
	CHECK(exeDir[0] != 0);
	CHECK(appPathIsContained(exeDir, exePath));

	// The main module itself is by definition inside the executable directory.
	CHECK(appIsModuleInExecutableDir(NULL));

	// Candidate DLL names are always resolved next to the executable.
	CHECK(appBuildExecutableRelativePath("SDL2_64.dll", ARRAY_ARG(path)));
	CHECK(appPathIsContained(exeDir, path));
	CHECK(strstr(path, "SDL2_64.dll") != NULL);
	CHECK(appBuildExecutableRelativePath("libs/SDL2/x64/SDL2.dll", ARRAY_ARG(path)));
	CHECK(appPathIsContained(exeDir, path));

	// Absolute names, traversal and UNC paths cannot be used to reach a DLL
	// somewhere else on the machine.
	CHECK(!appBuildExecutableRelativePath("../evil.dll", ARRAY_ARG(path)));
	CHECK(!appBuildExecutableRelativePath("libs/../../evil.dll", ARRAY_ARG(path)));
	CHECK(!appBuildExecutableRelativePath("C:/evil.dll", ARRAY_ARG(path)));
	CHECK(!appBuildExecutableRelativePath("//server/share/evil.dll", ARRAY_ARG(path)));
	CHECK(!appBuildExecutableRelativePath("", ARRAY_ARG(path)));

	// Missing files fail cleanly instead of falling back to the CWD search path.
	CHECK(appLoadLibraryFromExecutableDir("ueviewer-no-such-module.dll") == NULL);

	// Loading a module by absolute executable-relative path works and the
	// loaded image is validated. Use the test executable itself as a stable
	// module in this directory.
	const char* name = strrchr(exePath, '\\');
	if (!name) name = strrchr(exePath, '/');
	name = name ? name + 1 : exePath;
	if (name[0])
	{
		void* module = appLoadLibraryFromExecutableDir(name);
		CHECK(module != NULL);
		if (module)
		{
			CHECK(appIsModuleInExecutableDir(module));
			FreeLibrary(module);
		}
	}

	// Optional smoke test for the modules shipped next to the viewer. This is
	// skipped in the normal Tests/ directory; run a copy of tests.exe from
	// dist/ to check the actual distribution DLLs.
	static const char* optionalDlls[] = { "oo2core_9_win64.dll", "SDL2_64.dll" };
	for (const char* dll : optionalDlls)
	{
		if (!appBuildExecutableRelativePath(dll, ARRAY_ARG(path)))
			continue;
		FILE* f = fopen(path, "rb");
		if (!f)
			continue;
		fclose(f);
		void* module = appLoadLibraryFromExecutableDir(dll);
		CHECK(module != NULL);
		if (module)
		{
			CHECK(appIsModuleInExecutableDir(module));
			FreeLibrary(module);
		}
	}
}

/*-----------------------------------------------------------------------------*/

int main()
{
	setvbuf(stdout, NULL, _IONBF, 0);
	printf("UEViewer first-party tests\n");


	printf("[string helpers]\n");
	TestStringHelpers();
	printf("[FString]\n");
	TestFString();
	printf("[TArray]\n");
	TestTArray();
	printf("[TArray serialization]\n");
	TestArraySerialization();
	printf("[FString serialization]\n");
	TestFStringSerialization();
	printf("[archive bounds]\n");
	TestArchiveBounds();
	printf("[checked arithmetic]\n");
	TestCheckedArithmetic();
	printf("[path sanitizer]\n");
	TestPathSanitizer();
	printf("[package scan cache]\n");
	TestPackageScanCache();
	printf("[thread-local error context]\n");
	TestThreadLocalErrorContext();
#if _WIN32
	printf("[executable-relative loading]\n");
	TestExecutableRelativeLoading();
#endif
	printf("[UE2 package fixture]\n");
	TestUe2Fixture();
	printf("[UE3 package fixture]\n");
	TestUe3Fixture();
	printf("[UE4 package fixture]\n");
	TestUe4Fixture();
	printf("[malformed fixtures]\n");
	TestMalformedFixtures();
#if UNREAL4
	printf("[iostore registration rollback]\n");
	TestIOStoreRegistrationRollback();
#endif
	printf("[pak fixture]\n");
	TestPakFixture();
	printf("[pak compression]\n");
	TestPakCompression();
	printf("[pak mount point]\n");
	TestPakMountPointFixture();
	printf("[iostore fixtures]\n");
	TestIOStoreFixtures();
	printf("[phase 1 regressions]\n");
	TestPhase1Regressions();
	printf("[ueformat writer]\n");
	TestUEFormatWriter();
	printf("[uemodel builder]\n");
	TestUEModelBuilder();
	printf("[combined export]\n");
	TestCombinedExport();
	printf("[silver palace material]\n");
	TestSilverPalaceMaterial();
	printf("[wuwa material]\n");
	TestWuWaMaterial();
	printf("[game detection]\n");
	TestGameDetection();

	printf("%d checks, %d failure(s)\n", G_Checks, G_Failures);
	return G_Failures ? 1 : 0;
}
