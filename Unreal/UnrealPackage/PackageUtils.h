#ifndef __PACKAGE_UTILS_H__
#define __PACKAGE_UTILS_H__


class UnPackage;
extern TArray<UnPackage*> GFullyLoadedPackages;

#ifndef __IPROGRESSCALLBACK_DEFINED__
#define __IPROGRESSCALLBACK_DEFINED__
// Virtual interface which could be used for progress indication.
class IProgressCallback
{
public:
	// Stop operating when these functions returns 'false'.
	virtual bool Progress(const char* package, int index, int total)
	{
		return true;
	}
	virtual bool Tick()
	{
		return true;
	}
};
#endif


bool LoadWholePackage(UnPackage* Package, IProgressCallback* progress = NULL);
void ReleaseAllObjects();


// Package scanner

struct FileInfo
{
	int		Ver;
	int		LicVer;
	int		Count;
	char	FileName[512];
};

bool ScanPackageVersions(TArray<FileInfo>& info, IProgressCallback* progress = NULL);

bool ScanContent(const TArray<const CGameFileInfo*>& Packages, IProgressCallback* Progress = NULL, bool bForceRescan = false);

// Package content cache persistence
#define PKG_CACHE_MAGIC   0x43504750 // "PGPC"
#define PKG_CACHE_VERSION 2

bool LoadPackageScanCache();
// Load a cache from an explicit file. Used by the tests to exercise corruption
// and stale-entry handling without touching the real cache.
bool LoadPackageScanCacheFile(const char* CachePath);
uint32 GetPackageScanCacheRootHash();
bool SavePackageScanCache();
bool ClearPackageScanCache();


// Class statistics

struct ClassStats
{
	const char*	Name;
	int			Count;

	ClassStats()
	{}

	ClassStats(const char* name)
	:	Name(name)
	,	Count(0)
	{}
};

void CollectPackageStats(const TArray<UnPackage*> &Packages, TArray<ClassStats>& Stats);


#endif // __PACKAGE_UTILS_H__
