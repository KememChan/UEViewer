#if _WIN32
#define _CRT_SECURE_NO_WARNINGS
#undef UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#pragma comment(lib, "winhttp.lib")
#endif

#include "Core.h"
#include "UnCore.h"
#include "GameDatabase.h"
#include "GameKeys.h"

#if UNREAL4

static unsigned GamePathCacheHash(const char* Path)
{
	if (!Path || !Path[0]) return 0;
	int Len = (int)strlen(Path);
	while (Len > 1 && (Path[Len - 1] == '/' || Path[Len - 1] == '\\')) Len--;
	unsigned Hash = 2166136261u;
	for (int i = 0; i < Len; i++)
	{
		unsigned char c = (unsigned char)Path[i];
		if (c == '\\') c = '/';
		if (c >= 'A' && c <= 'Z') c = (unsigned char)(c - 'A' + 'a');
		Hash ^= c;
		Hash *= 16777619u;
	}
	return Hash;
}

void GetGameKeyCachePath(int GameId, char* OutBuf, int BufSize, const char* GamePath)
{
	if (!OutBuf || BufSize <= 0) return;
	OutBuf[0] = 0;
	char baseDir[512];
#if _WIN32
	if (!GetModuleFileNameA(NULL, baseDir, sizeof(baseDir)))
		strcpy(baseDir, ".");
	char* slash = strrchr(baseDir, '\\');
	if (!slash) slash = strrchr(baseDir, '/');
	if (slash) *slash = 0;
#else
	strcpy(baseDir, ".");
#endif
	const char* tag = (GameId != GAME_UNKNOWN) ? GetGameTag(GameId) : "default";
	char safeTag[128];
	int n = 0;
	for (const char* p = tag; *p && n < (int)sizeof(safeTag) - 1; p++)
	{
		char c = *p;
		bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' || c == '-' || c == '_';
		safeTag[n++] = ok ? c : '_';
	}
	safeTag[n] = 0;
	if (!n) appSprintf(ARRAY_ARG(safeTag), "game_%X", GameId);
	unsigned PathHash = GamePathCacheHash(GamePath);
	if (PathHash)
		appSprintf(OutBuf, BufSize, "%s/keys_cache/%s_%08X.json", baseDir, safeTag, PathHash);
	else
		appSprintf(OutBuf, BufSize, "%s/keys_cache/%s.json", baseDir, safeTag);
}

static bool WriteFileContents(const char* Filename, const char* Data, int DataSize)
{
	appMakeDirectoryForFile(Filename);
	FILE* f = fopen(Filename, "wb");
	if (!f) return false;
	bool ok = (DataSize == 0) || (fwrite(Data, 1, DataSize, f) == (size_t)DataSize);
	fclose(f);
	return ok;
}

#if _WIN32
static bool DownloadUrlToBuffer(const char* Url, TArray<char>& OutData, FString& OutError)
{
	int wideLen = MultiByteToWideChar(CP_UTF8, 0, Url, -1, NULL, 0);
	if (wideLen <= 1)
	{
		OutError = "invalid URL encoding";
		return false;
	}
	TArray<wchar_t> WideUrl;
	WideUrl.SetNum(wideLen);
	MultiByteToWideChar(CP_UTF8, 0, Url, -1, WideUrl.GetData(), wideLen);

	URL_COMPONENTS uc;
	memset(&uc, 0, sizeof(uc));
	uc.dwStructSize = sizeof(uc);
	uc.dwSchemeLength = (DWORD)-1;
	uc.dwHostNameLength = (DWORD)-1;
	uc.dwUrlPathLength = (DWORD)-1;
	uc.dwExtraInfoLength = (DWORD)-1;
	if (!WinHttpCrackUrl(WideUrl.GetData(), 0, 0, &uc))
	{
		char buf[128];
		appSprintf(ARRAY_ARG(buf), "invalid URL (WinHTTP error %lu)", (unsigned long)GetLastError());
		OutError = buf;
		return false;
	}
	if (uc.dwHostNameLength == 0 || uc.dwHostNameLength >= 256)
	{
		OutError = "invalid URL host";
		return false;
	}
	wchar_t Host[256];
	memcpy(Host, uc.lpszHostName, uc.dwHostNameLength * sizeof(wchar_t));
	Host[uc.dwHostNameLength] = 0;

	bool bSecure = (uc.nScheme == INTERNET_SCHEME_HTTPS);
	int pathLen = (int)uc.dwUrlPathLength;
	int extraLen = (int)uc.dwExtraInfoLength;
	TArray<wchar_t> RequestPath;
	RequestPath.SetNum(pathLen + extraLen + 2);
	int pos = 0;
	if (pathLen == 0 || uc.lpszUrlPath[0] != L'/')
		RequestPath.GetData()[pos++] = L'/';
	if (pathLen > 0)
	{
		memcpy(RequestPath.GetData() + pos, uc.lpszUrlPath, pathLen * sizeof(wchar_t));
		pos += pathLen;
	}
	if (extraLen > 0)
	{
		memcpy(RequestPath.GetData() + pos, uc.lpszExtraInfo, extraLen * sizeof(wchar_t));
		pos += extraLen;
	}
	RequestPath.GetData()[pos] = 0;

	HINTERNET hSession = NULL;
	HINTERNET hConnect = NULL;
	HINTERNET hRequest = NULL;
	bool bSuccess = false;
	do
	{
		hSession = WinHttpOpen(L"UEViewer/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
		if (!hSession)
		{
			char buf[128];
			appSprintf(ARRAY_ARG(buf), "WinHttpOpen failed (%lu)", (unsigned long)GetLastError());
			OutError = buf;
			break;
		}
		WinHttpSetTimeouts(hSession, 10000, 10000, 15000, 15000);

		hConnect = WinHttpConnect(hSession, Host, uc.nPort, 0);
		if (!hConnect)
		{
			char buf[128];
			appSprintf(ARRAY_ARG(buf), "WinHttpConnect failed (%lu)", (unsigned long)GetLastError());
			OutError = buf;
			break;
		}

		hRequest = WinHttpOpenRequest(hConnect, L"GET", RequestPath.GetData(), NULL, WINHTTP_NO_REFERER,
			WINHTTP_DEFAULT_ACCEPT_TYPES, bSecure ? WINHTTP_FLAG_SECURE : 0);
		if (!hRequest)
		{
			char buf[128];
			appSprintf(ARRAY_ARG(buf), "WinHttpOpenRequest failed (%lu)", (unsigned long)GetLastError());
			OutError = buf;
			break;
		}

#ifdef WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS
		{
			DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
			WinHttpSetOption(hRequest, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));
		}
#endif

		if (!WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
			!WinHttpReceiveResponse(hRequest, NULL))
		{
			char buf[128];
			appSprintf(ARRAY_ARG(buf), "WinHTTP request failed (%lu)", (unsigned long)GetLastError());
			OutError = buf;
			break;
		}

		DWORD status = 0;
		DWORD statusSize = sizeof(status);
		if (!WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
			WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX))
		{
			char buf[128];
			appSprintf(ARRAY_ARG(buf), "WinHTTP status query failed (%lu)", (unsigned long)GetLastError());
			OutError = buf;
			break;
		}
		if (status != 200)
		{
			char buf[128];
			appSprintf(ARRAY_ARG(buf), "HTTP status %lu", (unsigned long)status);
			OutError = buf;
			break;
		}

		bool readOk = true;
		const int MaxDownloadSize = 32 * 1024 * 1024;
		while (true)
		{
			DWORD available = 0;
			if (!WinHttpQueryDataAvailable(hRequest, &available))
			{
				char buf[128];
				appSprintf(ARRAY_ARG(buf), "WinHTTP read failed (%lu)", (unsigned long)GetLastError());
				OutError = buf;
				readOk = false;
				break;
			}
			if (available == 0) break;
			if (OutData.Num() + (int)available > MaxDownloadSize)
			{
				OutError = "download is too large";
				readOk = false;
				break;
			}
			int oldSize = OutData.Num();
			OutData.SetNum(oldSize + (int)available);
			DWORD read = 0;
			if (!WinHttpReadData(hRequest, OutData.GetData() + oldSize, available, &read))
			{
				char buf[128];
				appSprintf(ARRAY_ARG(buf), "WinHTTP read failed (%lu)", (unsigned long)GetLastError());
				OutError = buf;
				readOk = false;
				break;
			}
			OutData.SetNum(oldSize + (int)read);
			if (read == 0) break;
		}
		if (!readOk) break;
		bSuccess = true;
	} while (0);

	if (hRequest) WinHttpCloseHandle(hRequest);
	if (hConnect) WinHttpCloseHandle(hConnect);
	if (hSession) WinHttpCloseHandle(hSession);
	return bSuccess;
}
#else
static bool DownloadUrlToBuffer(const char* Url, TArray<char>& OutData, FString& OutError)
{
	OutError = "URL fetching is only supported on Windows";
	return false;
}
#endif // _WIN32

bool FetchAndLoadGameAesKeys(int GameId, const char* Source, FString& OutStatus, const char* GamePath)
{
	guard(FetchAndLoadGameAesKeys);

	OutStatus.Empty();
	if (!Source || !Source[0])
	{
		OutStatus = "No AES key URL/file configured";
		return false;
	}
	FString Src = Source;
	Src.TrimStartAndEndInline();
	if (Src.IsEmpty())
	{
		OutStatus = "No AES key URL/file configured";
		return false;
	}

	char TextBuf[2048];
	bool isUrl = !strnicmp(*Src, "http://", 7) || !strnicmp(*Src, "https://", 8);
	if (!isUrl)
	{
		int keyCount = 0, dynamicCount = 0;
		if (LoadAesKeysFromJson(*Src, NULL, &keyCount, &dynamicCount))
		{
			appSprintf(ARRAY_ARG(TextBuf), "Loaded %d AES key(s) for game %s", keyCount, GetGameTag(GameId));
			OutStatus = TextBuf;
			return true;
		}
		appSprintf(ARRAY_ARG(TextBuf), "Unable to load AES keys from %s", *Src);
		OutStatus = TextBuf;
		return false;
	}

	char cachePath[1024];
	GetGameKeyCachePath(GameId, cachePath, ARRAY_COUNT(cachePath), GamePath);

	TArray<char> Data;
	FString DownloadError;
	bool downloaded = DownloadUrlToBuffer(*Src, Data, DownloadError);
	if (downloaded && Data.Num() > 0)
	{
		Data.Add(0);
		int keyCount = 0, dynamicCount = 0;
		if (LoadAesKeysFromJsonText(Data.GetData(), *Src, NULL, &keyCount, &dynamicCount))
		{
			bool cached = (cachePath[0] && WriteFileContents(cachePath, Data.GetData(), Data.Num() - 1));
			appSprintf(ARRAY_ARG(TextBuf), "Fetched %d AES key(s) from %s%s", keyCount, *Src,
				cached ? " (cached)" : "");
			OutStatus = TextBuf;
			return true;
		}
		DownloadError = "downloaded data contains no valid AES keys";
	}

	// Network/parse failure: fall back to the last successfully cached JSON.
	if (cachePath[0])
	{
		int keyCount = 0, dynamicCount = 0;
		if (LoadAesKeysFromJson(cachePath, NULL, &keyCount, &dynamicCount))
		{
			appSprintf(ARRAY_ARG(TextBuf), "Using %d cached AES key(s) for %s (fetch failed: %s)",
				keyCount, GetGameTag(GameId), *DownloadError);
			OutStatus = TextBuf;
			return true;
		}
		if (GamePath && GamePath[0])
		{
			// Also accept a legacy per-game cache from before directory-keyed caches.
			char legacyCache[1024];
			GetGameKeyCachePath(GameId, legacyCache, ARRAY_COUNT(legacyCache), NULL);
			if (strcmp(legacyCache, cachePath) != 0 &&
				LoadAesKeysFromJson(legacyCache, NULL, &keyCount, &dynamicCount))
			{
				appSprintf(ARRAY_ARG(TextBuf), "Using %d cached AES key(s) for %s (fetch failed: %s)",
					keyCount, GetGameTag(GameId), *DownloadError);
				OutStatus = TextBuf;
				return true;
			}
		}
	}

	appSprintf(ARRAY_ARG(TextBuf), "Unable to fetch AES keys from %s: %s", *Src,
		DownloadError.IsEmpty() ? "unknown error" : *DownloadError);
	OutStatus = TextBuf;
	return false;

	unguard;
}

#endif // UNREAL4
