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

CGameProfile* CStartupSettings::FindGameProfile(int GameId)
{
	if (GameId == GAME_UNKNOWN) return NULL;
	for (int i = 0; i < GameProfiles.Num(); i++)
	{
		if (GameProfiles[i].GameId == GameId)
			return &GameProfiles[i];
	}
	return NULL;
}

const CGameProfile* CStartupSettings::FindGameProfile(int GameId) const
{
	if (GameId == GAME_UNKNOWN) return NULL;
	for (int i = 0; i < GameProfiles.Num(); i++)
	{
		if (GameProfiles[i].GameId == GameId)
			return &GameProfiles[i];
	}
	return NULL;
}

void CStartupSettings::SetGameProfile(int GameId, const char* InGamePath, const char* InAesKeyUrl)
{
	if (GameId == GAME_UNKNOWN) return;
	CGameProfile* Profile = FindGameProfile(GameId);
	if (!Profile)
	{
		CGameProfile NewProfile;
		NewProfile.GameId = GameId;
		NewProfile.GamePath.Empty();
		NewProfile.AesKeyUrl.Empty();
		GameProfiles.Add(NewProfile);
		Profile = &GameProfiles[GameProfiles.Num() - 1];
	}
	Profile->GamePath = InGamePath ? InGamePath : "";
	Profile->AesKeyUrl = InAesKeyUrl ? InAesKeyUrl : "";
}

void CStartupSettings::Reset()
{
	GameOverride = GAME_UNKNOWN;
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

	auto Commit = [&]()
	{
		if (currentGame != GAME_UNKNOWN)
			Startup.SetGameProfile(currentGame, *currentPath, *currentUrl);
		currentGame = GAME_UNKNOWN;
		currentPath.Empty();
		currentUrl.Empty();
	};

	while (fgets(line, sizeof(line), f))
	{
		int len = (int)strlen(line);
		while (len > 0 && (line[len-1] == '\r' || line[len-1] == '\n'))
			line[--len] = 0;
		if (!len || line[0] == '#') continue;
		if (!strnicmp(line, "GameId=", 7))
		{
			Commit();
			currentGame = atoi(line + 7);
		}
		else if (!strnicmp(line, "GamePath=", 9))
		{
			currentPath = line + 9;
		}
		else if (!strnicmp(line, "AesKeyUrl=", 10))
		{
			currentUrl = line + 10;
		}
	}
	Commit();
	fclose(f);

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
		if (Profile.GameId == GAME_UNKNOWN) continue;
		fprintf(f, "GameId=%d\nGamePath=%s\nAesKeyUrl=%s\n",
			Profile.GameId, *Profile.GamePath, *Profile.AesKeyUrl);
	}
	fclose(f);

	unguard;
}
