#include "Core.h"
#include "UnCore.h"
#include "UmodelSettings.h"

#include "Exporters/Exporters.h"	// appSetBaseExportDirectory

#if _WIN32
#include <direct.h>					// getcwd
#endif

#define CONFIG_FILE			"umodel.cfg"
#define GAME_PROFILES_FILE	"umodel_games.cfg"
#define EXPORT_DIRECTORY	"UmodelExport"
#define SAVE_DIRECTORY		"UmodelSaved"

// When bUseCwd is true, relative path will be computed based on current working directory.
// Currently this option is primarily intended for Linux as Windows version always use current directory as a base.
static void SetPathOption(FString& where, const char* value, bool bUseCwd = false)
{
	// determine whether absolute path is used
	FStaticString<512> value2;
	if (*value == '"')
	{
		// path enclosed into double quotes
		value2 = value+1;
		// remove closing quote
		value2.RemoveFromEnd("\"");
	}
	else
	{
		value2 = value;
	}

#if _WIN32
	int isAbsPath = (!value2.IsEmpty() && (value2[1] == ':'));
#else
	int isAbsPath = (!value2.IsEmpty() && (value2[0] == '~' || value2[0] == '/'));
#endif
	if (!isAbsPath)
	{
		// relative path, combine with working directory
		char path[512];
#if _WIN32
		if (!getcwd(ARRAY_ARG(path)))
			strcpy(path, ".");	// path is too long, or other error occurred
#else
		// for Unix OS, store everything to the HOME directory ("~/...")
		if (bUseCwd || (!value2.IsEmpty() && value2[0] == '.' && value2[1] == '/'))
		{
			// just use working dir
			strcpy(path, ".");
		}
		else if (const char* s = getenv("HOME"))
		{
			appStrncpyz(path, s, ARRAY_COUNT(path));
		}
		else
		{
			// fallback: when HOME variable is not registered, store to the path of umodel executable
			strcpy(path, ".");
		}
#endif

		if (value2.IsEmpty())
		{
			// empty path - use working directory
			value2 = path;
		}
		else
		{
			// relative path - prepend working directory
			char buffer[512];
			appSprintf(ARRAY_ARG(buffer), "%s/%s", path, *value2);
			value2 = buffer;
		}
	}

	char finalName[512];
	appStrncpyz(finalName, *value2, ARRAY_COUNT(finalName)-1);
	appNormalizeFilename(finalName);

	where = finalName;

	// strip possible trailing double quote
	int len = where.Len();
	if (len > 0 && where[len-1] == '"')
		where.RemoveAt(len-1);
}


void CStartupSettings::SetPath(const char* path)
{
	SetPathOption(GamePath, path, true);
}

static void NormalizeGameProfilePath(const char* Path, FString& OutPath)
{
	OutPath.Empty();
	if (!Path) return;
	const char* Start = Path;
	while (*Start == ' ' || *Start == '\t') Start++;
	const char* End = Start + strlen(Start);
	while (End > Start && (End[-1] == ' ' || End[-1] == '\t')) End--;
	char Buf[1024];
	int Len = 0;
	bool LastSlash = false;
	for (const char* p = Start; p < End && Len < (int)sizeof(Buf) - 1; p++)
	{
		char c = *p;
		if (c == '\\') c = '/';
		if (c == '/')
		{
			if (LastSlash) continue;
			LastSlash = true;
		}
		else
		{
			LastSlash = false;
		}
		Buf[Len++] = c;
	}
	// Strip trailing separators, except keep a drive root like "C:/".
	while (Len > 1 && Buf[Len - 1] == '/')
	{
		if (Len == 3 && Buf[1] == ':') break;
		Len--;
	}
	Buf[Len] = 0;
	OutPath = Buf;
}

bool GameProfilePathEquals(const char* PathA, const char* PathB)
{
	FString A, B;
	NormalizeGameProfilePath(PathA, A);
	NormalizeGameProfilePath(PathB, B);
	if (A.IsEmpty() || B.IsEmpty()) return false;
	return stricmp(*A, *B) == 0;
}

CGameProfile* CStartupSettings::FindGameProfile(const char* GamePath)
{
	if (!GamePath || !GamePath[0]) return NULL;
	for (int i = 0; i < GameProfiles.Num(); i++)
	{
		if (GameProfilePathEquals(*GameProfiles[i].GamePath, GamePath))
			return &GameProfiles[i];
	}
	return NULL;
}

const CGameProfile* CStartupSettings::FindGameProfile(const char* GamePath) const
{
	if (!GamePath || !GamePath[0]) return NULL;
	for (int i = 0; i < GameProfiles.Num(); i++)
	{
		if (GameProfilePathEquals(*GameProfiles[i].GamePath, GamePath))
			return &GameProfiles[i];
	}
	return NULL;
}

const CGameProfile* CStartupSettings::FindFirstGameProfileByGameId(int GameId) const
{
	if (GameId == GAME_UNKNOWN) return NULL;
	for (int i = 0; i < GameProfiles.Num(); i++)
	{
		if (GameProfiles[i].GameId == GameId)
			return &GameProfiles[i];
	}
	return NULL;
}

void CStartupSettings::SetGameProfile(const char* InGamePath, int GameId, const char* InAesKeyUrl, bool bOverrideGame)
{
	FString Norm;
	NormalizeGameProfilePath(InGamePath, Norm);
	if (Norm.IsEmpty()) return;
	CGameProfile* Profile = FindGameProfile(*Norm);
	if (!Profile)
	{
		CGameProfile NewProfile;
		NewProfile.GameId = GameId;
		NewProfile.GamePath = Norm;
		NewProfile.AesKeyUrl = InAesKeyUrl ? InAesKeyUrl : "";
		NewProfile.bOverrideGame = bOverrideGame;
		GameProfiles.Add(NewProfile);
		return;
	}
	Profile->GamePath = Norm;
	Profile->GameId = GameId;
	Profile->AesKeyUrl = InAesKeyUrl ? InAesKeyUrl : "";
	Profile->bOverrideGame = bOverrideGame;
}

void CStartupSettings::RemoveGameProfile(const char* GamePath)
{
	if (!GamePath || !GamePath[0]) return;
	for (int i = 0; i < GameProfiles.Num(); i++)
	{
		if (GameProfilePathEquals(*GameProfiles[i].GamePath, GamePath))
		{
			GameProfiles.RemoveAt(i);
			return;
		}
	}
}

void CStartupSettings::Reset()
{
	GameOverride = GAME_UNKNOWN;
	GameOverrideEnabled = true;
	SetPath("");
	AesKeyUrl.Empty();
	GameProfiles.Empty();

	UseSkeletalMesh = true;
	UseAnimation = true;
	UseStaticMesh = true;
	UseVertMesh = true;
	UseTexture = true;
	UseMorphTarget = true;
	UseLightmapTexture = true;

	UseSound = false;
	UseScaleForm = false;
	UseFaceFx = false;

	PackageCompression = 0;
	Platform = PLATFORM_UNKNOWN;
}


void CExportSettings::SetPath(const char* path)
{
	SetPathOption(ExportPath, path);
}

void CExportSettings::Reset()
{
	SetPath(EXPORT_DIRECTORY);

	ExportDdsTexture = false;
	SkeletalMeshFormat = EExportMeshFormat::psk;
	StaticMeshFormat = EExportMeshFormat::psk;
	TextureFormat = ETextureExportFormat::png;
	ExportMeshLods = false;
	SaveUncooked = false;
	SaveGroups = false;
	DontOverwriteFiles = false;
	ExportMaterials = true;
	ExportMeshOnly = false;
	FlatExport = true;
	CompressUEModel = false;
}

void CExportSettings::Apply()
{
	// Process export path. Do not assume that this is absolute path, so pass it
	// through SetPathOption().
	FString TmpExportPath;
	SetPathOption(TmpExportPath, *ExportPath);
	appSetBaseExportDirectory(*TmpExportPath);

	GNoTgaCompress = (TextureFormat == ETextureExportFormat::tga_uncomp);
	GExportPNG = (TextureFormat == ETextureExportFormat::png);
	GExportDDS = ExportDdsTexture;

	GExportLods = ExportMeshLods;
	GUncook = SaveUncooked;
	GUseGroups = SaveGroups;
	GDontOverwriteFiles = DontOverwriteFiles;
	GExportMaterials = ExportMaterials;
	GExportMeshOnly = ExportMeshOnly;
	GExportFlat = FlatExport;
	GCompressUEModel = CompressUEModel;
}

void CSavePackagesSettings::SetPath(const char* path)
{
	SetPathOption(SavePath, path);
}

void CSavePackagesSettings::Reset()
{
	SetPath(SAVE_DIRECTORY);
	KeepDirectoryStructure = true;
}

static void RegisterClasses()
{
	static bool registered = false;
	if (!registered)
	{
		BEGIN_CLASS_TABLE
			REGISTER_CLASS(CStartupSettings)
			REGISTER_CLASS(CExportSettings)
			REGISTER_CLASS(CSavePackagesSettings)
			REGISTER_CLASS(CUmodelSettings)
		END_CLASS_TABLE
		registered = true;
	}
}

#if _WIN32
extern "C" __declspec(dllimport) unsigned long __stdcall GetModuleFileNameA(void* hModule, char* lpFilename, unsigned long nSize);
#endif

static FString GetConfigFilePath(const char* filename = CONFIG_FILE)
{
#if _WIN32
	char exePath[512];
	if (GetModuleFileNameA(NULL, exePath, sizeof(exePath)))
	{
		char* s = strrchr(exePath, '\\');
		if (!s) s = strrchr(exePath, '/');
		if (s)
		{
			*s = '\0';
			char cfgPath[512];
			appSprintf(ARRAY_ARG(cfgPath), "%s/%s", exePath, filename);
			appNormalizeFilename(cfgPath);
			return FString(cfgPath);
		}
	}
#endif
	FString ConfigFile;
	SetPathOption(ConfigFile, filename);
	return ConfigFile;
}

void CUmodelSettings::Save()
{
	guard(CUmodelSettings::Save);

	RegisterClasses();

	FString ConfigFile = GetConfigFilePath();

	FArchive* Ar = new FFileWriter(*ConfigFile, EFileArchiveOptions::TextFile | EFileArchiveOptions::NoOpenError);
	if (!Ar->IsOpen())
	{
		delete Ar;
		SetPathOption(ConfigFile, CONFIG_FILE);
		Ar = new FFileWriter(*ConfigFile, EFileArchiveOptions::TextFile | EFileArchiveOptions::NoOpenError);
		if (!Ar->IsOpen())
		{
			delete Ar;
			appPrintf("Error creating file \"%s\" ...\n", *ConfigFile);
			return;
		}
	}

	const CTypeInfo* TypeInfo = CUmodelSettings::StaticGetTypeinfo();
	TypeInfo->SaveProps(this, *Ar);

	delete Ar;

	SaveGameProfiles();

	unguard;
}

void CUmodelSettings::Load()
{
	guard(CUmodelSettings::Load);

	RegisterClasses();

	FString ConfigFile = GetConfigFilePath();

	FArchive* Ar = new FFileReader(*ConfigFile, EFileArchiveOptions::NoOpenError); // can't use TextFile because of FFileReader::IsEof will not work fine with it
	if (!Ar->IsOpen())
	{
		delete Ar;
		Ar = NULL;
		FString FallbackConfigFile;
		SetPathOption(FallbackConfigFile, CONFIG_FILE);
		if (FallbackConfigFile != ConfigFile)
		{
			FArchive* FallbackAr = new FFileReader(*FallbackConfigFile, EFileArchiveOptions::NoOpenError);
			if (FallbackAr && FallbackAr->IsOpen())
			{
				Ar = FallbackAr;
				ConfigFile = FallbackConfigFile;
			}
			else
			{
				if (FallbackAr) delete FallbackAr;
			}
		}
	}

	if (Ar)
	{
		const CTypeInfo* TypeInfo = CUmodelSettings::StaticGetTypeinfo();
		if (!TypeInfo->LoadProps(this, *Ar))
		{
			appPrintf("There's an error in %s, ignoring configuration file\n", *ConfigFile);
			Reset();
		}

		delete Ar;
	}

	LoadGameProfiles();

	unguard;
}

void CUmodelSettings::LoadGameProfiles()
{
	guard(CUmodelSettings::LoadGameProfiles);

	Startup.GameProfiles.Empty();

	FString ProfilesFile = GetConfigFilePath(GAME_PROFILES_FILE);
	FILE* f = fopen(*ProfilesFile, "rb");
	if (!f)
	{
		// Fallback to current directory, matching CUmodelSettings::Load behavior.
		FString FallbackFile;
		SetPathOption(FallbackFile, GAME_PROFILES_FILE);
		if (FallbackFile != ProfilesFile)
			f = fopen(*FallbackFile, "rb");
	}
	if (!f) return;

	char line[4096];
	int currentGame = GAME_UNKNOWN;
	FString currentPath;
	FString currentUrl;
	bool currentOverride = false;
	bool hasOverrideField = false;
	bool hasAny = false;

	auto ResetBlock = [&]()
	{
		currentGame = GAME_UNKNOWN;
		currentPath.Empty();
		currentUrl.Empty();
		currentOverride = false;
		hasOverrideField = false;
		hasAny = false;
	};
	auto Commit = [&]()
	{
		if (hasAny && !currentPath.IsEmpty())
		{
			// Legacy profile format had no OverrideGame field; those profiles
			// were created from manually selected game overrides.
			bool bOverride = hasOverrideField ? currentOverride : (currentGame != GAME_UNKNOWN);
			Startup.SetGameProfile(*currentPath, currentGame, *currentUrl, bOverride);
		}
		ResetBlock();
	};

	while (fgets(line, sizeof(line), f))
	{
		int len = (int)strlen(line);
		while (len > 0 && (line[len-1] == '\r' || line[len-1] == '\n'))
			line[--len] = 0;
		if (!len || line[0] == '#') continue;
		if (!strnicmp(line, "GameId=", 7))
		{
			if (hasAny) Commit();
			currentGame = atoi(line + 7);
			hasAny = true;
		}
		else if (!strnicmp(line, "GamePath=", 9))
		{
			if (!currentPath.IsEmpty()) Commit();
			currentPath = line + 9;
			hasAny = true;
		}
		else if (!strnicmp(line, "AesKeyUrl=", 10))
		{
			if (!currentUrl.IsEmpty()) Commit();
			currentUrl = line + 10;
			hasAny = true;
		}
		else if (!strnicmp(line, "OverrideGame=", 13))
		{
			currentOverride = (atoi(line + 13) != 0);
			hasOverrideField = true;
			hasAny = true;
		}
	}
	Commit();
	fclose(f);

	// Migrate a legacy profile saved for a game ID when the configured path is
	// a parent/child alias of the remembered directory (for example the Silver
	// Palace launcher root vs its SilverPalace/ install folder).
	if (!Startup.GamePath.IsEmpty() && !Startup.FindGameProfile(*Startup.GamePath) &&
		Startup.GameOverride != GAME_UNKNOWN)
	{
		const CGameProfile* Match = NULL;
		int Matches = 0;
		for (int i = 0; i < Startup.GameProfiles.Num(); i++)
		{
			const CGameProfile& P = Startup.GameProfiles[i];
			if (P.GameId != Startup.GameOverride || P.GamePath.IsEmpty()) continue;
			if (appPathIsContained(*Startup.GamePath, *P.GamePath) ||
				appPathIsContained(*P.GamePath, *Startup.GamePath))
			{
				Match = &P;
				Matches++;
			}
		}
		if (Matches == 1 && Match)
		{
			Startup.GamePath = Match->GamePath;
			if (Startup.AesKeyUrl.IsEmpty())
				Startup.AesKeyUrl = Match->AesKeyUrl;
			Startup.GameOverrideEnabled = Match->bOverrideGame;
		}
	}

	unguard;
}

void CUmodelSettings::SaveGameProfiles()
{
	guard(CUmodelSettings::SaveGameProfiles);

	FString ProfilesFile = GetConfigFilePath(GAME_PROFILES_FILE);
	FILE* f = fopen(*ProfilesFile, "wb");
	if (!f)
	{
		FString FallbackFile;
		SetPathOption(FallbackFile, GAME_PROFILES_FILE);
		f = fopen(*FallbackFile, "wb");
	}
	if (!f) return;

	fprintf(f, "# Per-game UE Viewer settings\n");
	for (int i = 0; i < Startup.GameProfiles.Num(); i++)
	{
		const CGameProfile& Profile = Startup.GameProfiles[i];
		if (Profile.GamePath.IsEmpty()) continue;
		fprintf(f, "GameId=%d\nGamePath=%s\nOverrideGame=%d\nAesKeyUrl=%s\n",
			Profile.GameId, *Profile.GamePath, Profile.bOverrideGame ? 1 : 0, *Profile.AesKeyUrl);
	}
	fclose(f);

	unguard;
}
