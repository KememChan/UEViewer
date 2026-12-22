#ifndef __UMODEL_SETINGS_H__
#define __UMODEL_SETINGS_H__

#include "TypeInfo.h"

struct CGameProfile
{
	int				GameId;
	FString			GamePath;
	FString			AesKeyUrl;
	bool			bOverrideGame;
	CGameProfile() : GameId(0), bOverrideGame(false) {}
};

struct CStartupSettings
{
	DECLARE_STRUCT(CStartupSettings);

	FString			GamePath;
	FString			AesKeyUrl;
	int				GameOverride;
	bool			GameOverrideEnabled;

	// enable/disable particular classes
	bool			UseSkeletalMesh;
	bool			UseAnimation;
	bool			UseStaticMesh;
	bool			UseVertMesh;
	bool			UseTexture;
	bool			UseMorphTarget;
	bool			UseLightmapTexture;
	bool			UseSound;
	bool			UseScaleForm;
	bool			UseFaceFx;

	// other compatibility options
	int				PackageCompression;
	int				Platform;

	// Per-directory profiles (path, detected/selected game, AES key source and
	// override mode), persisted in umodel_games.cfg.
	TArray<CGameProfile> GameProfiles;

	BEGIN_PROP_TABLE
		PROP_STRING(GamePath)
		PROP_STRING(AesKeyUrl)
		PROP_INT(GameOverride)
		PROP_BOOL(GameOverrideEnabled)
		PROP_BOOL(UseSkeletalMesh)
		PROP_BOOL(UseAnimation)
		PROP_BOOL(UseStaticMesh)
		PROP_BOOL(UseVertMesh)
		PROP_BOOL(UseTexture)
		PROP_BOOL(UseMorphTarget)
		PROP_BOOL(UseLightmapTexture)
		PROP_BOOL(UseSound)
		PROP_BOOL(UseScaleForm)
		PROP_BOOL(UseFaceFx)
		PROP_INT(PackageCompression)
		PROP_INT(Platform)
	END_PROP_TABLE

	CStartupSettings()
	{
		Reset();
	}

	CStartupSettings(const CStartupSettings& Other)
	{
		CopyFrom(Other);
	}

	CStartupSettings& operator=(const CStartupSettings& Other)
	{
		if (this != &Other)
			CopyFrom(Other);
		return *this;
	}

	void SetPath(const char* path);

	void Reset();

	void CopyFrom(const CStartupSettings& Other)
	{
		GamePath = Other.GamePath;
		AesKeyUrl = Other.AesKeyUrl;
		GameOverride = Other.GameOverride;
		GameOverrideEnabled = Other.GameOverrideEnabled;
		UseSkeletalMesh = Other.UseSkeletalMesh;
		UseAnimation = Other.UseAnimation;
		UseStaticMesh = Other.UseStaticMesh;
		UseVertMesh = Other.UseVertMesh;
		UseTexture = Other.UseTexture;
		UseMorphTarget = Other.UseMorphTarget;
		UseLightmapTexture = Other.UseLightmapTexture;
		UseSound = Other.UseSound;
		UseScaleForm = Other.UseScaleForm;
		UseFaceFx = Other.UseFaceFx;
		PackageCompression = Other.PackageCompression;
		Platform = Other.Platform;
		GameProfiles.Empty();
		for (int i = 0; i < Other.GameProfiles.Num(); i++)
		{
			CGameProfile Profile;
			Profile.GameId = Other.GameProfiles[i].GameId;
			Profile.GamePath = Other.GameProfiles[i].GamePath;
			Profile.AesKeyUrl = Other.GameProfiles[i].AesKeyUrl;
			Profile.bOverrideGame = Other.GameProfiles[i].bOverrideGame;
			GameProfiles.Add(Profile);
		}
	}

	CGameProfile* FindGameProfile(const char* GamePath);
	const CGameProfile* FindGameProfile(const char* GamePath) const;
	const CGameProfile* FindFirstGameProfileByGameId(int GameId) const;
	void SetGameProfile(const char* GamePath, int GameId, const char* AesKeyUrl, bool bOverrideGame);
	void RemoveGameProfile(const char* GamePath);
};

// True when two game directories refer to the same normalized path
// (slash direction, trailing separators and Windows case are ignored).
bool GameProfilePathEquals(const char* PathA, const char* PathB);

enum class EExportMeshFormat : int
{
	psk,
	md5,
	gltf,
	uemodel,
};

enum class ETextureExportFormat : int
{
	tga,
	tga_uncomp,
	png,
};

struct CExportSettings
{
	DECLARE_STRUCT(CExportSettings);

	FString			ExportPath;
	bool			ExportDdsTexture;
	EExportMeshFormat SkeletalMeshFormat;
	EExportMeshFormat StaticMeshFormat;
	ETextureExportFormat TextureFormat;
	bool			ExportMeshLods;
	bool			SaveUncooked;
	bool			SaveGroups;
	bool			DontOverwriteFiles;
	bool			ExportMaterials;
	bool			ExportMeshOnly;
	bool			FlatExport;
	bool			CompressUEModel;

	BEGIN_PROP_TABLE
		PROP_STRING(ExportPath)
		PROP_BOOL(ExportDdsTexture)
		PROP_INT(SkeletalMeshFormat)
		PROP_INT(StaticMeshFormat)
		PROP_INT(TextureFormat)
		PROP_BOOL(ExportMeshLods)
		PROP_BOOL(SaveUncooked)
		PROP_BOOL(SaveGroups)
		PROP_BOOL(DontOverwriteFiles)
		PROP_BOOL(ExportMaterials)
		PROP_BOOL(ExportMeshOnly)
		PROP_BOOL(FlatExport)
		PROP_BOOL(CompressUEModel)
	END_PROP_TABLE

	CExportSettings()
	{
		Reset();
	}

	void SetPath(const char* path);

	void Reset();
	void Apply();
};

struct CSavePackagesSettings
{
	DECLARE_STRUCT(CSavePackagesSettings);

	FString			SavePath;
	bool			KeepDirectoryStructure;

	BEGIN_PROP_TABLE
		PROP_STRING(SavePath)
		PROP_BOOL(KeepDirectoryStructure)
	END_PROP_TABLE

	CSavePackagesSettings()
	{
		Reset();
	}

	void SetPath(const char* path);

	void Reset();
};

struct CUmodelSettings
{
	DECLARE_STRUCT(CUmodelSettings);

	bool			bShowExportOptions;
	bool			bShowSaveOptions;
	CStartupSettings Startup;
	CExportSettings  Export;
	CSavePackagesSettings SavePackages;

	BEGIN_PROP_TABLE
		PROP_STRUC(Startup, CStartupSettings)
		PROP_STRUC(Export, CExportSettings)
		PROP_STRUC(SavePackages, CSavePackagesSettings)
		PROP_BOOL(bShowExportOptions)
		PROP_BOOL(bShowSaveOptions)
	END_PROP_TABLE

	CUmodelSettings()
	{
		Reset();
	}

	void Reset()
	{
		bShowExportOptions = true;
		bShowSaveOptions = true;
		Startup.Reset();
		Export.Reset();
		SavePackages.Reset();
	}

	void Save();
	void Load();
	void LoadGameProfiles();
	void SaveGameProfiles();
};

extern CUmodelSettings GSettings;

#endif // __UMODEL_SETINGS_H__
