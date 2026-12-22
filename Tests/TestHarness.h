#ifndef __TEST_HARNESS_H__
#define __TEST_HARNESS_H__

#include "Core.h"

// Shared by the test translation units.
extern int G_Checks;
extern int G_Failures;

#define CHECK(cond) \
	do { \
		G_Checks++; \
		if (!(cond)) { \
			G_Failures++; \
			printf("FAIL: %s:%d: %s\n", __FILE__, __LINE__, #cond); \
		} \
	} while (0)

#define CHECK_INT(actual, expected) \
	do { \
		G_Checks++; \
		int a_ = (int)(actual); \
		int e_ = (int)(expected); \
		if (a_ != e_) { \
			G_Failures++; \
			printf("FAIL: %s:%d: %s == %d, expected %d\n", __FILE__, __LINE__, #actual, a_, e_); \
		} \
	} while (0)

#define CHECK_STR(actual, expected) \
	do { \
		G_Checks++; \
		const char *a_ = (actual); \
		const char *e_ = (expected); \
		if (!a_ || strcmp(a_, e_) != 0) { \
			G_Failures++; \
			printf("FAIL: %s:%d: %s == \"%s\", expected \"%s\"\n", __FILE__, __LINE__, #actual, a_ ? a_ : "(null)", e_); \
		} \
	} while (0)

// Returns true if the callable throws. appError() throws in guard-enabled builds,
// which is the behaviour the parser and callers rely on. Only use this from a
// translation unit built with /EHa (Main.cpp and RegressionTests.cpp).
template<typename Func>
static bool Throws(Func func)
{
	try
	{
		func();
	}
	catch (...)
	{
		GError.Reset();
		return true;
	}
	GError.Reset();
	return false;
}

// Resolves a fixture name against the supported working directories.
bool GetFixturePath(const char* name, char* out, int outSize);

// Implemented in PakFixture.cpp (compiled without /EHa, so it can include the
// pak headers which use inline __try guards).
void TestPakFixture();

// Implemented in PakFixture.cpp; reading errors are raised as SEH and are
// observed by the /EHa test translation units through Throws().
bool ReadPakFixtureFile(const char* pakPath, char* out, int outSize);
bool GetPakMountPoint(const char* pakPath, char* out, int outSize);

// Implemented in IOStoreFixture.cpp. AttachIOStoreFixture opens a TOC as a
// global container and returns false for a rejected TOC (no exception).
bool AttachIOStoreFixture(const char* tocPath);
// Attaches a TOC as an indexed container (not global) so its directory tree is
// walked and registered. On success the container is kept alive by design.
bool AttachIndexedIOStoreFixture(const char* tocPath);
bool ReadIOStoreFixtureFile(const char* tocPath, char* out, int outSize);
bool IOStoreOpenCloseStress(const char* tocPath, int iterations, char* out, int outSize);

// Implemented in RegressionTests.cpp (compiled with /EHa, like Main.cpp, so it
// can observe appError() thrown from progress callbacks).
void TestPhase1Regressions();

// Implemented in UEFormatWriterTests.cpp.
void TestUEFormatWriter();

// Implemented in UEModelTests.cpp.
void TestUEModelBuilder();

// Implemented in CombinedExportTests.cpp.
void TestCombinedExport();
void TestGameDetection();

// Implemented in SilverPalaceMaterialTests.cpp.
void TestSilverPalaceMaterial();

// Implemented in WuWaMaterialTests.cpp.
void TestWuWaMaterial();

// Implemented in ThreadProbe.cpp. Starts one OS thread with its own GError
// context, writes to it and resets it, then reports what it observed. Returns
// a combination of the TLEC_* flags; the main thread's history is left intact.
enum
{
	TLEC_SAW_EMPTY    = 1,	// worker started with an empty context
	TLEC_SAW_OWN_WRITE = 2,	// worker could write its own history
	TLEC_MAIN_INTACT  = 4,	// worker did not change the main thread's history
};
int RunThreadLocalErrorContextProbe();

#endif // __TEST_HARNESS_H__
