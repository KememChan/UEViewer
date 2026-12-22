#include "Core.h"
#include "UnCore.h"
#include "GameDatabase.h"
#include "../UmodelTool/UmodelSettings.h"

#include "TestHarness.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if _WIN32
#include <direct.h>
#endif

static void GD_MakeFile(const char* path)
{
	appMakeDirectoryForFile(path);
	FILE* f = fopen(path, "wb");
	if (f)
	{
		fputs("test", f);
		fclose(f);
	}
}

static void GD_RemoveFile(const char* path)
{
	remove(path);
}

static void GD_CleanupBase(const char* base)
{
	// Marker files are beneath the temp root; remove them and directories.
	static const char* files[] =
	{
		"/wuwa/Wuthering Waves.exe",
		"/wuwa/Client/Content/Paks/pakchunk0-WindowsNoEditor.pak",
		"/wuwa/Client/Content/SD/pakchunk20-SD-WindowsNoEditor.pak",
		"/silver/Content/Paks/global.utoc",
		"/silver/Content/Paks/pakchunk0-Project-WindowsClient.utoc",
		"/outer/SilverPalace/Content/Paks/global.utoc",
		"/outer/SilverPalace/Content/Paks/pakchunk0-Project-WindowsClient.utoc",
		"/ue4/Engine/Build/Build.version",
		"/ue5/Engine/Build/Build.version",
		NULL
	};
	char path[1024];
	for (int i = 0; files[i]; i++)
	{
		appSprintf(ARRAY_ARG(path), "%s%s", base, files[i]);
		GD_RemoveFile(path);
	}
	// Remove deepest directories manually via normal filesystem calls.
#if _WIN32
	static const char* dirs[] =
	{
		"/wuwa/Client/Content/Paks", "/wuwa/Client/Content/SD", "/wuwa/Client/Content", "/wuwa/Client",
		"/wuwa/Engine/Build", "/wuwa/Engine", "/wuwa",
		"/silver/Content/Paks", "/silver/Content", "/silver",
		"/outer/SilverPalace/Content/Paks", "/outer/SilverPalace/Content", "/outer/SilverPalace", "/outer",
		"/ue4/Engine/Build", "/ue4/Engine", "/ue4",
		"/ue5/Engine/Build", "/ue5/Engine", "/ue5",
		NULL
	};
	for (int i = 0; dirs[i]; i++)
	{
		appSprintf(ARRAY_ARG(path), "%s%s", base, dirs[i]);
		_rmdir(path);
	}
	_rmdir(base);
#endif
}

static void TestGameDirectoryDetection()
{
	char tmp[512];
	const char* env = getenv("TEMP");
	if (!env || !env[0]) env = getenv("TMP");
	if (!env || !env[0]) env = ".";
	appSprintf(ARRAY_ARG(tmp), "%s/umodel_gd_%u", env, (unsigned)appMilliseconds());
	appMakeDirectory(tmp);

	// Empty/unknown directory and invalid inputs.
	CHECK_INT(appDetectGameFromDirectory(NULL), GAME_UNKNOWN);
	CHECK_INT(appDetectGameFromDirectory(""), GAME_UNKNOWN);
	CHECK_INT(appDetectGameFromDirectory(tmp), GAME_UNKNOWN);

	// Wuthering Waves: user-facing game root with Client/Content/Paks and exe.
	char wuwa[1024], p[1024];
	appSprintf(ARRAY_ARG(wuwa), "%s/wuwa", tmp);
	appSprintf(ARRAY_ARG(p), "%s/Wuthering Waves.exe", wuwa); GD_MakeFile(p);
	appSprintf(ARRAY_ARG(p), "%s/Client/Content/Paks/pakchunk0-WindowsNoEditor.pak", wuwa); GD_MakeFile(p);
	CHECK_INT(appDetectGameFromDirectory(wuwa), GAME_WutheringWaves);
	// Selecting the Client child or Paks folder still detects the same game.
	appSprintf(ARRAY_ARG(p), "%s/Client", wuwa);
	CHECK_INT(appDetectGameFromDirectory(p), GAME_WutheringWaves);
	appSprintf(ARRAY_ARG(p), "%s/Client/Content/Paks", wuwa);
	CHECK_INT(appDetectGameFromDirectory(p), GAME_WutheringWaves);

	// Silver Palace: both the canonical nested folder and the outer launcher folder.
	char silver[1024], outer[1024];
	appSprintf(ARRAY_ARG(silver), "%s/silver", tmp);
	appSprintf(ARRAY_ARG(p), "%s/Content/Paks/global.utoc", silver); GD_MakeFile(p);
	appSprintf(ARRAY_ARG(p), "%s/Content/Paks/pakchunk0-Project-WindowsClient.utoc", silver); GD_MakeFile(p);
	CHECK_INT(appDetectGameFromDirectory(silver), GAME_SilverPalace);
	appSprintf(ARRAY_ARG(outer), "%s/outer", tmp);
	appSprintf(ARRAY_ARG(p), "%s/SilverPalace/Content/Paks/global.utoc", outer); GD_MakeFile(p);
	appSprintf(ARRAY_ARG(p), "%s/SilverPalace/Content/Paks/pakchunk0-Project-WindowsClient.utoc", outer); GD_MakeFile(p);
	CHECK_INT(appDetectGameFromDirectory(outer), GAME_SilverPalace);

	// Generic engine detection from Engine/Build/Build.version.
	char ue4[1024], ue5[1024];
	appSprintf(ARRAY_ARG(ue4), "%s/ue4", tmp);
	appSprintf(ARRAY_ARG(p), "%s/Engine/Build/Build.version", ue4); GD_MakeFile(p);
	FILE* f = fopen(p, "wb");
	if (f) { fputs("{\"MajorVersion\":4,\"MinorVersion\":27,\"PatchVersion\":2}", f); fclose(f); }
	CHECK_INT(appDetectGameFromDirectory(ue4), GAME_UE4(27));
	appSprintf(ARRAY_ARG(ue5), "%s/ue5", tmp);
	appSprintf(ARRAY_ARG(p), "%s/Engine/Build/Build.version", ue5); GD_MakeFile(p);
	f = fopen(p, "wb");
	if (f) { fputs("{\"MajorVersion\":5,\"MinorVersion\":4,\"PatchVersion\":0}", f); fclose(f); }
	CHECK_INT(appDetectGameFromDirectory(ue5), GAME_UE5(4));

	GD_CleanupBase(tmp);
}

static void TestGameDisplayNames()
{
	CHECK_STR(GetGameDisplayName(GAME_WutheringWaves), "Wuthering Waves");
	CHECK_STR(GetGameDisplayName(GAME_SilverPalace), "Silver Palace");
	CHECK_STR(GetGameDisplayName(GAME_UE4(27)), "Unreal Engine 4.27");
	CHECK_STR(GetGameDisplayName(GAME_UE5(4)), "Unreal Engine 5.4");
	CHECK_STR(GetGameDisplayName(GAME_UNKNOWN), "Not detected");
}

static void TestDirectoryProfiles()
{
	CStartupSettings S;
	S.Reset();
	CHECK(S.FindGameProfile("C:/Games/Wuthering Waves/Wuthering Waves Game") == NULL);

	S.SetGameProfile("C:/Games/Wuthering Waves/Wuthering Waves Game", GAME_WutheringWaves, "https://example.invalid/wuwa.json", false);
	S.SetGameProfile("C:/Games/SilverPalace", GAME_SilverPalace, "C:/keys/sp.json", false);
	CHECK_INT(S.GameProfiles.Num(), 2);

	// Path identity is normalized: slash direction, trailing slash, and case.
	const CGameProfile* Wuwa = S.FindGameProfile("c:\\games\\wuthering waves\\wuthering waves game\\");
	CHECK(Wuwa != NULL);
	if (Wuwa)
	{
		CHECK_INT(Wuwa->GameId, GAME_WutheringWaves);
		CHECK_STR(*Wuwa->AesKeyUrl, "https://example.invalid/wuwa.json");
		CHECK(!Wuwa->bOverrideGame);
	}

	// Updating the same directory replaces its key/detection, not duplicates it.
	S.SetGameProfile("C:\\Games\\Wuthering Waves\\Wuthering Waves Game\\", GAME_WutheringWaves, "https://example.invalid/new.json", true);
	CHECK_INT(S.GameProfiles.Num(), 2);
	Wuwa = S.FindGameProfile("C:/Games/Wuthering Waves/Wuthering Waves Game");
	CHECK(Wuwa != NULL);
	if (Wuwa)
	{
		CHECK_STR(*Wuwa->AesKeyUrl, "https://example.invalid/new.json");
		CHECK(Wuwa->bOverrideGame);
	}

	// Multiple directories sharing one game ID remain separate profiles.
	S.SetGameProfile("D:/Backup/Wuthering Waves Game", GAME_WutheringWaves, "D:/keys/wuwa.json", false);
	CHECK_INT(S.GameProfiles.Num(), 3);
	const CGameProfile* Other = S.FindGameProfile("D:/Backup/Wuthering Waves Game");
	CHECK(Other != NULL && Other != Wuwa);
	if (Other)
	{
		CHECK_STR(*Other->AesKeyUrl, "D:/keys/wuwa.json");
	}

	// Copy/assignment preserve profile fields and the override-enabled setting.
	S.GameOverrideEnabled = false;
	CStartupSettings Copied(S);
	CHECK_INT(Copied.GameProfiles.Num(), 3);
	CHECK(!Copied.GameOverrideEnabled);
	const CGameProfile* CopiedWuwa = Copied.FindGameProfile("C:/Games/Wuthering Waves/Wuthering Waves Game");
	CHECK(CopiedWuwa != NULL && CopiedWuwa->bOverrideGame);

	S.RemoveGameProfile("C:/Games/SilverPalace");
	CHECK_INT(S.GameProfiles.Num(), 2);
	CHECK(S.FindGameProfile("C:/Games/SilverPalace") == NULL);

	// Unknown games still keep a directory profile and its AES URL.
	S.SetGameProfile("E:/MysteryGame", GAME_UNKNOWN, "E:/mystery-keys.json", false);
	CHECK_INT(S.GameProfiles.Num(), 3);
	const CGameProfile* Mystery = S.FindGameProfile("e:\\mysterygame\\");
	CHECK(Mystery != NULL);
	if (Mystery)
	{
		CHECK_INT(Mystery->GameId, GAME_UNKNOWN);
		CHECK_STR(*Mystery->AesKeyUrl, "E:/mystery-keys.json");
		CHECK(!Mystery->bOverrideGame);
	}
}

void TestGameDetection()
{
	TestGameDirectoryDetection();
	TestGameDisplayNames();
	TestDirectoryProfiles();
}
