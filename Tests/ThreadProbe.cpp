#include "Core.h"
#include "TestHarness.h"

// The C++ <thread> header pulls in vcruntime_new.h, which redefines the
// placement operator new that Core.h provides. Use the platform thread API
// directly instead; the probe only needs one thread and a join.

#if _WIN32
#include <windows.h>
#else
#include <pthread.h>
#endif

struct FProbeResult
{
	bool bSawEmpty;
	bool bSawOwnWrite;
};

#if _WIN32
static DWORD WINAPI ProbeThread(void* data)
#else
static void* ProbeThread(void* data)
#endif
{
	FProbeResult* result = (FProbeResult*)data;

	// A new thread must start with a fresh error context.
	result->bSawEmpty = (GError.History[0] == 0);

	appStrncpyz(GError.History, "worker-context", ARRAY_COUNT(GError.History));
	result->bSawOwnWrite = (strcmp(GError.History, "worker-context") == 0);

	// The thread pool calls this after a failed task. With a thread-local
	// context it can only clear this thread's history.
	GError.Reset();

#if _WIN32
	return 0;
#else
	return NULL;
#endif
}

int RunThreadLocalErrorContextProbe()
{
	appStrncpyz(GError.History, "main-thread-context", ARRAY_COUNT(GError.History));
	GError.IsSwError = true;

	FProbeResult probe = { false, false };
	bool bStarted = false;

#if _WIN32
	HANDLE thread = CreateThread(NULL, 0, ProbeThread, &probe, 0, NULL);
	if (thread)
	{
		bStarted = true;
		WaitForSingleObject(thread, INFINITE);
		CloseHandle(thread);
	}
#else
	pthread_t thread;
	if (pthread_create(&thread, NULL, ProbeThread, &probe) == 0)
	{
		bStarted = true;
		pthread_join(thread, NULL);
	}
#endif

	int result = 0;
	if (bStarted && probe.bSawEmpty)
		result |= TLEC_SAW_EMPTY;
	if (bStarted && probe.bSawOwnWrite)
		result |= TLEC_SAW_OWN_WRITE;
	if (strcmp(GError.History, "main-thread-context") == 0 && GError.IsSwError)
		result |= TLEC_MAIN_INTACT;
	return result;
}
