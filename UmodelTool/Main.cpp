#include "Core.h"

#if _WIN32
#include <signal.h>					// abort handler
#include <io.h>
extern "C" {
	__declspec(dllimport) int           __stdcall AttachConsole(unsigned long dwProcessId);
	__declspec(dllimport) void*         __stdcall GetStdHandle(unsigned long nStdHandle);
	__declspec(dllimport) unsigned long __stdcall GetFileType(void* hFile);
}
#define ATTACH_PARENT_PROCESS ((unsigned long)-1)
#define WIN_STD_INPUT_HANDLE  ((unsigned long)-10)
#define WIN_STD_OUTPUT_HANDLE ((unsigned long)-11)
#define WIN_STD_ERROR_HANDLE  ((unsigned long)-12)
#endif

// Classes for registration
#include "UnCore.h"
#include "UnObject.h"
#include "UnrealPackage/UnPackage.h"
#include "UnrealMesh/UnAnimNotify.h"

#include "UnrealMaterial/UnMaterial.h"
#include "UnrealMaterial/UnMaterial2.h"
#include "UnrealMaterial/UnMaterial3.h"
#include "UnrealMaterial/UnMaterialExpression.h"

#include "UnrealMesh/UnMesh2.h"
#include "UnrealMesh/UnMesh3.h"
#include "UnrealMesh/UnMesh4.h"

#include "UnSound.h"
#include "UnThirdParty.h"

#include "Exporters/Exporters.h"
#include "GameKeys.h"

#if DECLARE_VIEWER_PROPS
#include "Mesh/SkeletalMesh.h"
#include "Mesh/StaticMesh.h"
#endif

#include "GameDatabase.h"
#include "UnrealPackage/PackageUtils.h"

#include "UmodelApp.h"
#include "UmodelCommands.h"
#if HAS_UI
#include "UI/UIProgress.h"
#endif
#include "Viewers/ObjectViewer.h"
#include "MeshInstance/MeshInstance.h"
#include "Version.h"
#include "MiscStrings.h"

#define APP_CAPTION					"UE Viewer"

//#define SHOW_HIDDEN_SWITCHES		1
//#define DUMP_MEM_ON_EXIT			1


// Note: declaring this variable in global scope will have side effect that
// GSettings.Reset() will be called before main() executed.
CUmodelSettings GSettings;

#if THREADING
extern bool GEnableThreads;
#endif

/*-----------------------------------------------------------------------------
	Table of known Unreal classes
-----------------------------------------------------------------------------*/

static void RegisterCommonUnrealClasses()
{
	// classes and structures
	RegisterCoreClasses();
BEGIN_CLASS_TABLE

	REGISTER_MATERIAL_CLASSES
	REGISTER_ANIM_NOTIFY_CLASSES
#if BIOSHOCK
	REGISTER_MATERIAL_CLASSES_BIO
	REGISTER_MESH_CLASSES_BIO
#endif
#if SPLINTER_CELL
	REGISTER_MATERIAL_CLASSES_SCELL
#endif
#if UNREAL3
	REGISTER_MATERIAL_CLASSES_U3		//!! needed for Bioshock 2 too
#endif

#if DECLARE_VIEWER_PROPS
	REGISTER_SKELMESH_VCLASSES
	REGISTER_STATICMESH_VCLASSES
	REGISTER_MATERIAL_VCLASSES
#endif // DECLARE_VIEWER_PROPS

END_CLASS_TABLE
	// enumerations
	REGISTER_MATERIAL_ENUMS
#if UNREAL3
	REGISTER_MATERIAL_ENUMS_U3
	REGISTER_MESH_ENUMS_U3
#endif
}


static void RegisterUnrealClasses2()
{
BEGIN_CLASS_TABLE
	REGISTER_MESH_CLASSES_U2
#if UNREAL1
	REGISTER_MESH_CLASSES_U1
#endif
#if RUNE
	REGISTER_MESH_CLASSES_RUNE
#endif
END_CLASS_TABLE
}


static void RegisterUnrealClasses3()
{
#if UNREAL3
BEGIN_CLASS_TABLE
//	REGISTER_MATERIAL_CLASSES_U3 -- registered for Bioshock in RegisterCommonUnrealClasses()
	REGISTER_MESH_CLASSES_U3
	REGISTER_EXPRESSION_CLASSES
#if TUROK
	REGISTER_MESH_CLASSES_TUROK
#endif
#if MASSEFF
	REGISTER_MESH_CLASSES_MASSEFF
#endif
#if DCU_ONLINE
	REGISTER_MATERIAL_CLASSES_DCUO
#endif
#if TRANSFORMERS
	REGISTER_MESH_CLASSES_TRANS
#endif
#if MKVSDC
	REGISTER_MESH_CLASSES_MK
#endif
END_CLASS_TABLE
#endif // UNREAL3
	SuppressUnknownClass("UBodySetup");
	SuppressUnknownClass("UMaterialExpression*"); // wildcard
}


static void RegisterUnrealClasses4()
{
#if UNREAL4
BEGIN_CLASS_TABLE
	REGISTER_MESH_CLASSES_U4
	REGISTER_MATERIAL_CLASSES_U4
	REGISTER_EXPRESSION_CLASSES
END_CLASS_TABLE
	REGISTER_MATERIAL_ENUMS_U4
	REGISTER_MESH_ENUMS_U4
#endif // UNREAL4
	SuppressUnknownClass("UMaterialExpression*"); // wildcard
	SuppressUnknownClass("UMaterialFunction");
	SuppressUnknownClass("UPhysicalMaterial");
	SuppressUnknownClass("UBodySetup");
	SuppressUnknownClass("UNavCollision");
	SuppressUnknownClass("USkeletalMeshSocket");
}



static void RegisterUnrealSoundClasses()
{
BEGIN_CLASS_TABLE
	REGISTER_SOUND_CLASSES
#if UNREAL3
	REGISTER_SOUND_CLASSES_UE3
#endif
#if TRANSFORMERS
	REGISTER_SOUND_CLASSES_TRANS
#endif
#if UNREAL4
	REGISTER_SOUND_CLASSES_UE4
#endif
END_CLASS_TABLE
}


static void RegisterUnreal3rdPartyClasses()
{
#if UNREAL3
BEGIN_CLASS_TABLE
	REGISTER_3RDP_CLASSES
END_CLASS_TABLE
#endif
}

static void RegisterClasses(int game)
{
	// prepare classes
	// note: we are registering classes after loading package: in this case we can know engine version (1/2/3)
	RegisterCommonUnrealClasses();
	if (game < GAME_UE3)
	{
		RegisterUnrealClasses2();
	}
	else if (game < GAME_UE4_BASE)
	{
		RegisterUnrealClasses3();
		RegisterUnreal3rdPartyClasses();
	}
	else
	{
		RegisterUnrealClasses4();
	}
	if (GSettings.Startup.UseSound) RegisterUnrealSoundClasses();

	// remove some class loaders when requested by command line
	if (!GSettings.Startup.UseAnimation)
	{
		UnregisterClass("MeshAnimation", true);
		UnregisterClass("AnimSet", true);
		UnregisterClass("AnimSequence", true);
		UnregisterClass("AnimNotify", true);
	}
	if (!GSettings.Startup.UseSkeletalMesh)
	{
		UnregisterClass("SkeletalMesh", true);
		UnregisterClass("SkeletalMeshSocket", true);
		UnregisterClass("MorphTarget", false);
		if (!GSettings.Startup.UseAnimation)
			UnregisterClass("Skeleton", false);
	}
	if (!GSettings.Startup.UseStaticMesh) UnregisterClass("StaticMesh", true);
	if (!GSettings.Startup.UseVertMesh) UnregisterClass("VertMesh", true);
	if (!GSettings.Startup.UseTexture)
	{
		UnregisterClass("UnrealMaterial", true);
		UnregisterClass("MaterialExpression", true);
		SuppressUnknownClass("UMaterial*");
	}
	if (!GSettings.Startup.UseMorphTarget) UnregisterClass("MorphTarget", false);
	if (!GSettings.Startup.UseLightmapTexture) UnregisterClass("LightMapTexture2D", true);
	if (!GSettings.Startup.UseScaleForm) UnregisterClass("SwfMovie", true);
	if (!GSettings.Startup.UseFaceFx)
	{
		UnregisterClass("FaceFXAnimSet", true);
		UnregisterClass("FaceFXAsset", true);
	}
}


/*-----------------------------------------------------------------------------
	Exporters
-----------------------------------------------------------------------------*/


static void CallExportSkeletalMesh(const CSkeletalMesh* Mesh)
{
	assert(Mesh);
	switch (GSettings.Export.SkeletalMeshFormat)
	{
	case EExportMeshFormat::psk:
	default:
		ExportPsk(Mesh);
		break;
	case EExportMeshFormat::gltf:
#if UNREAL4 && (RENDERING || HAS_UI)
		// In command-line export, use the skeleton's anim set when compatible
		// animation packages were loaded alongside the mesh (e.g. with -anim=).
		if (!Mesh->Anim && !GApplication.GuiShown && Mesh->OriginalMesh && Mesh->OriginalMesh->IsA("SkeletalMesh4"))
		{
			const USkeletalMesh4* OriginalMesh = static_cast<const USkeletalMesh4*>(Mesh->OriginalMesh);
			const CAnimSet* SkeletonAnim = OriginalMesh->Skeleton ? OriginalMesh->Skeleton->ConvertedAnim : NULL;
			if (SkeletonAnim && SkeletonAnim->Sequences.Num())
			{
				CSkeletalMesh* MutableMesh = const_cast<CSkeletalMesh*>(Mesh);
				MutableMesh->Anim = SkeletonAnim;
				ExportSkeletalMeshGLTF(Mesh);
				MutableMesh->Anim = NULL;
				break;
			}
		}
#endif
		ExportSkeletalMeshGLTF(Mesh);
		break;
	case EExportMeshFormat::md5:
		ExportMd5Mesh(Mesh);
		break;
	case EExportMeshFormat::uemodel:
		ExportSkeletalMeshUEModel(Mesh);
		break;
	}
}

static void CallExportStaticMesh(const CStaticMesh* Mesh)
{
	assert(Mesh);
	switch (GSettings.Export.StaticMeshFormat)
	{
	case EExportMeshFormat::psk:
	default:
		ExportStaticMesh(Mesh);
		break;
	case EExportMeshFormat::gltf:
		ExportStaticMeshGLTF(Mesh);
		break;
	case EExportMeshFormat::uemodel:
		ExportStaticMeshUEModel(Mesh);
		break;
	}
}

static void CallExportAnimation(const CAnimSet* Anim)
{
	assert(Anim);
	switch (GSettings.Export.SkeletalMeshFormat)
	{
	case EExportMeshFormat::psk:
	default:
		ExportPsa(Anim);
		break;
	case EExportMeshFormat::gltf:
		if (Anim && Anim->Sequences.Num())
			appPrintf("ERROR: glTF animation could be exported from mesh viewer only.\n");
		break;
	case EExportMeshFormat::md5:
		ExportMd5Anim(Anim);
		break;
	case EExportMeshFormat::uemodel:
		if (Anim && Anim->Sequences.Num())
			appPrintf("ERROR: UEFormat animation export is not supported; only .uemodel meshes are available.\n");
		break;
	}
}

static void CallExportSingleAnimation(const CAnimSet* Anim, int SeqIndex)
{
	assert(Anim);
	if (SeqIndex < 0 || SeqIndex >= Anim->Sequences.Num()) return;

	switch (GSettings.Export.SkeletalMeshFormat)
	{
	case EExportMeshFormat::md5:
		ExportSingleMd5Anim(Anim, SeqIndex);
		break;
	case EExportMeshFormat::uemodel:
		appPrintf("ERROR: UEFormat animation export is not supported.\n");
		break;
	case EExportMeshFormat::psk:
	default:
		ExportSinglePsa(Anim, SeqIndex);
		break;
	}
}

static void RegisterExporters()
{
	RegisterExporter<USkeletalMesh>([](const USkeletalMesh* Mesh) { CallExportSkeletalMesh(Mesh->ConvertedMesh); });
	RegisterExporter<UMeshAnimation>([](const UMeshAnimation* Anim) { CallExportAnimation(Anim->ConvertedAnim); });
	RegisterExporter<UVertMesh>(Export3D);
	RegisterExporter<UStaticMesh>([](const UStaticMesh* Mesh) { CallExportStaticMesh(Mesh->ConvertedMesh); });
	RegisterExporter<USound>(ExportSound);
#if UNREAL3
	RegisterExporter<USkeletalMesh3>([](const USkeletalMesh3* Mesh) { CallExportSkeletalMesh(Mesh->ConvertedMesh); });
	RegisterExporter<UAnimSet>([](const UAnimSet* Anim) { CallExportAnimation(Anim->ConvertedAnim); });
	RegisterExporter<UStaticMesh3>([](const UStaticMesh3* Mesh) { CallExportStaticMesh(Mesh->ConvertedMesh); });
	RegisterExporter<USoundNodeWave>(ExportSoundNodeWave);
	RegisterExporter<USwfMovie>(ExportGfx);
	RegisterExporter<UFaceFXAnimSet>(ExportFaceFXAnimSet);
	RegisterExporter<UFaceFXAsset>(ExportFaceFXAsset);
#endif // UNREAL3
#if UNREAL4
	RegisterExporter<USkeletalMesh4>([](const USkeletalMesh4* Mesh) { CallExportSkeletalMesh(Mesh->ConvertedMesh); });
	RegisterExporter<UStaticMesh4>([](const UStaticMesh4* Mesh) { CallExportStaticMesh(Mesh->ConvertedMesh); });
	RegisterExporter<USkeleton>([](const USkeleton* Anim) { CallExportAnimation(Anim->ConvertedAnim); });
	RegisterExporter<USoundWave>(ExportSoundWave4);
#endif // UNREAL4
	RegisterExporter<UUnrealMaterial>(ExportMaterial);			// register this after Texture/Texture2D exporters
	RegisterSingleAnimExporter([](const CAnimSet* Anim, int SeqIndex) {
		CallExportSingleAnimation(Anim, SeqIndex);
	});
}


/*-----------------------------------------------------------------------------
	Initialization of class and export systems
-----------------------------------------------------------------------------*/

void InitClassAndExportSystems(int Game)
{
	static bool initialized = false;
	if (initialized) return;
	initialized = true;

	RegisterExporters();
	RegisterClasses(Game);
#if BIOSHOCK
	if (Game == GAME_Bioshock)
	{
		//!! should change this code!
		CTypeInfo::RemapProp("UShader", "Opacity", "Opacity_Bio"); //!!
	}
#endif // BIOSHOCK
}

/*-----------------------------------------------------------------------------
	Usage information
-----------------------------------------------------------------------------*/

static void PrintUsage()
{
	appPrintf(
			"UE Viewer - Unreal Engine viewer and exporter\n"
			"Usage: umodel [command] [options] <package> [<object> [<class>]]\n"
#if HAS_UI
			"       umodel [command] [options] <directory>\n"
#endif
			"       umodel @<response_file>\n"
			"\n"
			"    <package>       name of package to load - this could be a file name\n"
			"                    with or without extension, or wildcard\n"
			"    <object>        name of object to load\n"
			"    <class>         class of object to load (useful, when trying to load\n"
			"                    object with ambiguous name)\n"
#if HAS_UI
			"    <directory>     path to the game (see -path option)\n"
#endif
			"\n"
			"Commands:\n"
			"    -view           (default) visualize object; when no <object> specified\n"
			"                    will load whole package\n"
			"    -list           list contents of package\n"
			"    -export         export specified object or whole package\n"
			"    -save           save specified packages\n"
			"\n"
			"Help information:\n"
			"    -help           display this help page\n"
			"    -version        display umodel version information\n"
			"    -taglist        list of tags to override game autodetection (for -game=nnn option)\n"
			"    -gamelist       list of supported games\n"
			"\n"
			"Developer commands:\n"
			"    -log=file       write log to the specified file\n"
			"    -dump           dump object information to console\n"
			"    -pkginfo        load package and display its information\n"
			"    -testexport     perform fake export\n"
#if SHOW_HIDDEN_SWITCHES
			"    -check          check some assumptions, no other actions performed\n"
#	if VSTUDIO_INTEGRATION
			"    -debug          invoke system crash handler on errors\n"
#	endif
#	if THREADING
			"    -nomt           disable multithreading optimizations\n"
#	endif
#endif // SHOW_HIDDEN_SWITCHES
			"\n"
			"Options:\n"
			"    -path=PATH      path to game installation directory; if not specified,\n"
			"                    program will search for packages in current directory\n"
			"    -game=tag       override game autodetection (see -taglist for variants)\n"
			"    -pkgver=nnn     override package version (advanced option!)\n"
			"    -pkg=package    load extra package (in addition to <package>)\n"
			"    -obj=object     specify object(s) to load\n"
#if HAS_UI
			"    -gui            force startup UI to appear\n" //?? debug-only option?
#endif
			"    -aes=key        provide AES decryption key for encrypted pak files,\n"
			"                    key is ASCII or hex string (hex format is 0xAABBCCDD),\n"
			"                    multiple options could be provided for multi-key games\n"
			"    -aes=@file.txt  read AES decryption key(s) from a text file\n"
			"\n"
			"Compatibility options:\n"
			"    -nomesh         disable loading of SkeletalMesh classes in a case of\n"
			"                    unsupported data format\n"
			"    -noanim         disable loading of MeshAnimation classes\n"
			"    -nostat         disable loading of StaticMesh class\n"
			"    -novert         disable loading of VertMesh class\n"
			"    -notex          disable loading of Material classes\n"
			"    -nomorph        disable loading of MorphTarget class\n"
			"    -nolightmap     disable loading of Lightmap textures\n"
			"    -sounds         allow export of sounds\n"
			"    -3rdparty       allow 3rd party asset export (ScaleForm, FaceFX)\n"
			"    -lzo|lzx|zlib   force compression method for UE3 fully-compressed packages\n"
			"\n"
			"Platform selection:\n"
			"    -ps3            Playstation 3\n"
			"    -ps4            Playstation 4\n"
			"    -nsw            Nintendo Switch\n"
			"    -ios            iOS (iPhone/iPad)\n"
			"    -android        Android\n"
			"\n");

	appPrintf(
			"Viewer options:\n"
			"    -meshes         view meshes only\n"
			"    -materials      view materials only (excluding textures)\n"
			"    -anim=<set>     specify AnimSet to automatically attach to mesh\n"
 			"\n"
			"Export options:\n"
			"    -out=PATH       export everything into PATH instead of the current directory\n"
			"    -all            used with -dump, will dump all objects instead of specified one\n"
			"    -uncook         use original package name as a base export directory (UE3)\n"
			"    -groups         use group names instead of class names for directories (UE1-3)\n"
			"    -uc             create unreal script when possible\n"
			"    -psk            use ActorX format for meshes (default)\n"
			"    -md5            use md5mesh/md5anim format for skeletal mesh\n"
			"    -gltf           use glTF 2.0 format for mesh\n"
			"    -uemodel        use UEFormat .uemodel for meshes\n"
		"    -uemodelgzip    compress .uemodel files with GZIP\n"
		"    -meshonly       skip material and texture export\n"
			"    -lods           export all available mesh LOD levels\n"
			"    -dds            export textures in DDS format whenever possible\n"
			"    -png            export textures in PNG format instead of TGA\n"
			"    -notgacomp      disable TGA compression\n"
			"    -nooverwrite    prevent existing files from being overwritten (better\n"
			"                    performance)\n"
			"\n"
			"Supported resources for export:\n"
			"    SkeletalMesh    exported as ActorX psk file, MD5Mesh, glTF or UEFormat\n"
			"    MeshAnimation   exported as ActorX psa file or MD5Anim\n"
			"    VertMesh        exported as Unreal 3d file\n"
			"    StaticMesh      exported as psk file with no skeleton (pskx), glTF or UEFormat\n"
			"    Texture         exported in tga or dds format\n"
			"    Sounds          file extension depends on object contents\n"
			"    ScaleForm       gfx\n"
			"    FaceFX          fxa\n"
			"    Sound           exported \"as is\"\n"
			"\n"
			"For list of supported games please use -gamelist option.\n"
	);

	appPrintf(
			"\n"
			"For details and updates please visit %s\n", GUmodelHomepage
	);
}


static void PrintVersionInfo()
{
	appPrintf(
			"UE Viewer (UModel)\n" "%s\n" "%s\n" "%s\n%s\n",
			GBuildString, GCopyrightString, GLicenseString, GUmodelHomepage
	);
}


/*-----------------------------------------------------------------------------
	Main function
-----------------------------------------------------------------------------*/

struct OptionInfo
{
	const char	*name;
	byte		*variable;
	byte		value;
};

static bool ProcessOption(const OptionInfo *Info, int Count, const char *Option)
{
	for (int i = 0; i < Count; i++)
	{
		const OptionInfo& c = Info[i];
		if (stricmp(c.name, Option) != 0) continue;
		*c.variable = c.value;
		return true;
	}
	return false;
}

// Display error message about wrong command line and then exit.
static void CommandLineError(const char *fmt, ...)
{
	va_list	argptr;
	va_start(argptr, fmt);
	char buf[4096];
	int len = vsnprintf(ARRAY_ARG(buf), fmt, argptr);
	va_end(argptr);
	if (len < 0 || len >= sizeof(buf) - 1) exit(1);

	appPrintf("UModel: bad command line: %s\nTry \"umodel -help\" for more information.\n", buf);
	exit(1);
}

// forward
void UISetExceptionHandler(void (*Handler)());

static void ExceptionHandler()
{
	FFileWriter::CleanupOnError();
#if HAS_UI
	if (GApplication.GuiShown)
	{
		GApplication.ShowErrorDialog();
		return;
	}
#endif // HAS_UI
	exit(1);
}

#if _WIN32
// AbortHandler on linux will cause infinite recurse, but works well on Windows
static void AbortHandler(int signal)
{
	if (GError.History[0])
	{
		appPrintf("abort called during error handling\n", signal);
#if VSTUDIO_INTEGRATION
		__debugbreak();
#endif
		exit(1);
	}
	appError("abort() called");
}
#endif

#if UNREAL4

int UE4UnversionedPackage(int verMin, int verMax)
{
#if HAS_UI
	int version = GApplication.ShowUE4UnversionedPackageDialog(verMin, verMax);
	if (version >= 0) return version;
#endif
	appErrorNoLog("Unversioned UE4 packages are not supported. Please restart UModel and select UE4 version in range %d-%d using UI or command line.", verMin, verMax);
	return -1;
}

// Attempts to evaluate the provided Key as hex string, does inplace replacement
static void CheckHexAesKey(FString& Key)
{
#define ishex(c)		( (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') )
#define hextodigit(c)	( (c >= 'a') ? c - 'a' + 10 : c - '0' )

	if (Key.Len() < 3) return;
	const char* s = *Key;

	// Hex key starts with "0x"
	if (*s++ != '0') return;
	if (tolower(*s++) != 'x') return;

	FStaticString<256> NewKey;
	NewKey.Empty(Key.Len() / 2 + 1);

	int remains = Key.Len() - 2;
	if (remains & 1)
	{
		appErrorNoLog("Hexadecimal AES key contains odd number of characters");
	}
	while (remains > 0)
	{
		uint8 b = 0;
		if ((remains & 1) == 0)
		{
			// this code will not be executed only in a case of odd character count, for the first char
			char c = tolower(*s++);
			if (!ishex(c))
			{
				appErrorNoLog("Illegal character in hexadecimal AES key");
			}
			b = hextodigit(c) << 4;
			remains--;
		}
		char c = tolower(*s++);
		if (!ishex(c))
		{
			appErrorNoLog("Illegal character in hexadecimal AES key");
		}
		b |= hextodigit(c);
		remains--;

		NewKey.AppendChar((char)b);
	}

	Key = NewKey;
}

#if _WIN32
extern "C" __declspec(dllimport) unsigned long __stdcall GetModuleFileNameA(void* hModule, char* lpFilename, unsigned long nSize);
#endif

static void AddGlobalAesKey(const FString& Key, TArray<FString>& FileKeys)
{
	for (int i = 0; i < FileKeys.Num(); i++)
		if (FileKeys[i] == Key) return;
	FileKeys.Add(Key);
	for (int i = 0; i < GAesKeys.Num(); i++)
		if (GAesKeys[i] == Key) return;
	GAesKeys.Add(Key);
}

static void AddGlobalDynamicKey(const FGuid& Guid, const FString& Key)
{
	for (int i = 0; i < GAesDynamicKeys.Num(); i++)
	{
		FAesDynamicKey& Entry = GAesDynamicKeys[i];
		if (Entry.Guid.A == Guid.A && Entry.Guid.B == Guid.B && Entry.Guid.C == Guid.C && Entry.Guid.D == Guid.D)
		{
			Entry.Key = Key;
			return;
		}
	}
	FAesDynamicKey Entry;
	Entry.Guid = Guid;
	Entry.Key = Key;
	GAesDynamicKeys.Add(Entry);
}

// Parse optional quoted / 0x-prefixed 64 hex chars AES key. Returns number of characters consumed or 0.
static int ParseHexKeyToken(const char* p, FString& OutKey, int* OutHexChars = NULL)
{
	const char* start = p;
	while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
	bool quoted = false;
	if (*p == '"') { quoted = true; p++; }
	if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) p += 2;
	int hexCount = 0;
	while (hexCount < 64)
	{
		char c = p[hexCount];
		bool isHex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
		if (!isHex) break;
		hexCount++;
	}
	if (hexCount != 64) return 0;
	if (quoted && p[64] != '"') return 0;
	char buf[68];
	buf[0] = '0'; buf[1] = 'x';
	memcpy(buf + 2, p, 64);
	buf[66] = 0;
	OutKey = buf;
	CheckHexAesKey(OutKey);
	if (OutHexChars) *OutHexChars = 64;
	p += 64;
	if (quoted) p++;
	return int(p - start);
}

static bool ParseGuidHexString(const char* s, FGuid& Out)
{
	uint32 vals[4];
	for (int i = 0; i < 4; i++)
	{
		uint32 v = 0;
		for (int j = 0; j < 8; j++)
		{
			char c = s[i * 8 + j];
			int d;
			if (c >= '0' && c <= '9') d = c - '0';
			else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
			else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
			else return false;
			v = (v << 4) | d;
		}
		vals[i] = v;
	}
	Out.A = vals[0]; Out.B = vals[1]; Out.C = vals[2]; Out.D = vals[3];
	return true;
}

bool LoadAesKeysFromJson(const char* filename, FString* OutPrimaryKey, int* OutKeyCount, int* OutDynamicCount)
{
	FILE* f = fopen(filename, "rb");
	if (!f)
	{
#if _WIN32
		// Try relative to executable directory
		char exePath[512];
		if (GetModuleFileNameA(NULL, exePath, sizeof(exePath)))
		{
			char* s = strrchr(exePath, '\\');
			if (!s) s = strrchr(exePath, '/');
			if (s)
			{
				*s = '\0';
				char fullPath[512];
				appSprintf(ARRAY_ARG(fullPath), "%s/%s", exePath, filename);
				f = fopen(fullPath, "rb");
			}
		}
#endif
	}
	if (!f) return false;

	fseek(f, 0, SEEK_END);
	long fileSize = ftell(f);
	fseek(f, 0, SEEK_SET);

	if (fileSize <= 0 || fileSize > 32 * 1024 * 1024)
	{
		fclose(f);
		return false;
	}

	char* buffer = (char*)appMalloc(fileSize + 1);
	int bytesRead = (int)fread(buffer, 1, fileSize, f);
	fclose(f);
	buffer[bytesRead] = '\0';

	bool result = LoadAesKeysFromJsonText(buffer, filename, OutPrimaryKey, OutKeyCount, OutDynamicCount);
	appFree(buffer);
	return result;
}

bool LoadAesKeysFromJsonText(const char* buffer, const char* filename, FString* OutPrimaryKey, int* OutKeyCount, int* OutDynamicCount)
{
	TArray<FString> FileKeys;
	TArray<FAesDynamicKey> FileDynamic;
	int dynamicCount = 0;
	bool bFModel = false;

	// FModel key file schema: { "mainKey": "0x...", "dynamicKeys": [ { "guid": "...", "key": "0x..." }, ... ] }
	const char* mainPos = strstr(buffer, "\"mainKey\"");
	if (mainPos)
	{
		const char* p = mainPos + 9;
		while (*p && *p != ':') p++;
		if (*p == ':') p++;
		FString Key;
		if (ParseHexKeyToken(p, Key) > 0)
		{
			bFModel = true;
			GAesMainKey = Key;
			if (OutPrimaryKey) *OutPrimaryKey = Key;
			AddGlobalAesKey(Key, FileKeys);
		}
	}

	const char* dynPos = strstr(buffer, "\"dynamicKeys\"");
	if (dynPos)
	{
		const char* p = dynPos + 13;
		while (*p && *p != '[') p++;
		if (*p == '[')
		{
			bFModel = true;
			p++;
			while (*p && *p != ']')
			{
				if (*p == '{')
				{
					const char* objStart = p + 1;
					const char* objEnd = strchr(objStart, '}');
					if (!objEnd) break;
					FGuid Guid = {0, 0, 0, 0};
					bool bHasGuid = false, bHasKey = false;
					FString Key;
					// GUID: 32 hex chars after "guid"
					const char* gp = strstr(objStart, "\"guid\"");
					if (gp && gp < objEnd)
					{
						gp += 6;
						while (gp < objEnd && *gp != '"') gp++;
						if (gp < objEnd && *gp == '"' && gp + 33 <= objEnd && gp[33] == '"')
						{
							bHasGuid = ParseGuidHexString(gp + 1, Guid);
						}
					}
					const char* kp = strstr(objStart, "\"key\"");
					if (kp && kp < objEnd)
					{
						kp += 5;
						while (kp < objEnd && *kp != ':') kp++;
						if (kp < objEnd && *kp == ':') kp++;
						bHasKey = ParseHexKeyToken(kp, Key) > 0;
					}
					if (bHasGuid && bHasKey)
					{
						bool exists = false;
						for (int i = 0; i < FileDynamic.Num(); i++)
						{
							const FAesDynamicKey& E = FileDynamic[i];
							if (E.Guid.A == Guid.A && E.Guid.B == Guid.B && E.Guid.C == Guid.C && E.Guid.D == Guid.D)
							{
								FileDynamic[i].Key = Key;
								exists = true;
								break;
							}
						}
						if (!exists)
						{
							FAesDynamicKey E;
							E.Guid = Guid; E.Key = Key;
							FileDynamic.Add(E);
						}
						dynamicCount = FileDynamic.Num();
						AddGlobalDynamicKey(Guid, Key);
						AddGlobalAesKey(Key, FileKeys);
					}
										p = objEnd + 1;
					continue;
				}
				p++;
			}
		}
	}

	if (!bFModel)
	{
		// Legacy: scan for 0x-prefixed or quoted 64-hex keys
		FileKeys.Empty();
		const char* ptr = buffer;
		while (*ptr)
		{
			if (ptr[0] == '0' && (ptr[1] == 'x' || ptr[1] == 'X'))
			{
				FString Key;
				int consumed = ParseHexKeyToken(ptr, Key);
				if (consumed > 0)
				{
					AddGlobalAesKey(Key, FileKeys);
					ptr += consumed;
					continue;
				}
			}
			else if (ptr[0] == '"')
			{
				FString Key;
				int consumed = ParseHexKeyToken(ptr, Key);
				if (consumed > 0)
				{
					AddGlobalAesKey(Key, FileKeys);
					ptr += consumed;
					continue;
				}
			}
			ptr++;
		}
	}

	if (OutPrimaryKey && OutPrimaryKey->IsEmpty() && FileKeys.Num() > 0)
		*OutPrimaryKey = FileKeys[0];
	int keysLoaded = FileKeys.Num();
	if (OutKeyCount) *OutKeyCount = keysLoaded;
	if (OutDynamicCount) *OutDynamicCount = dynamicCount;

	if (keysLoaded > 0)
	{
		appPrintf("Loaded %d AES key(s) from %s (%d GUID-keyed)\n", keysLoaded, filename, dynamicCount);
		return true;
	}
	return false;
}

static bool GExplicitAesKeys = false;

static bool AutoLoadAesKeys()
{
	if (GExplicitAesKeys) return (GAesKeys.Num() > 0);
	bool loaded = false;

	// 1. Current working directory
	if (LoadAesKeysFromJson("keys.json"))
		loaded = true;

	// 2. Executable directory
#if _WIN32
	char exePath[512];
	if (GetModuleFileNameA(NULL, exePath, sizeof(exePath)))
	{
		char* s = strrchr(exePath, '\\');
		if (!s) s = strrchr(exePath, '/');
		if (s)
		{
			*s = '\0';
			char jsonPath[512];
			appSprintf(ARRAY_ARG(jsonPath), "%s/keys.json", exePath);
			if (LoadAesKeysFromJson(jsonPath))
				loaded = true;
		}
	}
#endif

	// 3. Configured game path
	if (!GSettings.Startup.GamePath.IsEmpty())
	{
		char jsonPath[512];
		appSprintf(ARRAY_ARG(jsonPath), "%s/keys.json", *GSettings.Startup.GamePath);
		if (LoadAesKeysFromJson(jsonPath))
			loaded = true;
		appSprintf(ARRAY_ARG(jsonPath), "%s/Content/Paks/keys.json", *GSettings.Startup.GamePath);
		if (LoadAesKeysFromJson(jsonPath))
			loaded = true;
	}

	return (GAesKeys.Num() > 0);
}

static bool NormalizeLegacyAesKey(const char* Text, FString& OutKey)
{
	const char* s = Text;
	if ((unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF) s += 3;
	FString Token;
	if (ParseHexKeyToken(s, Token) == 0) return false;
	if (Token.Len() != 32) return false;
	OutKey = Token;
	return true;
}

static void HandleAesKeyOption(const char* value)
{
	FStaticString<256> Key = value;
	Key.TrimStartAndEndInline();
	if (Key.IsEmpty()) return;

	const char* filename = *Key;
	if (filename[0] == '@') filename++;

	int len = strlen(filename);
	if (len > 5 && !stricmp(filename + len - 5, ".json"))
	{
		FString Primary;
		if (LoadAesKeysFromJson(filename, &Primary))
		{
			if (!GExplicitAesKeys && !Primary.IsEmpty())
				GAesMainKey = Primary;
			GExplicitAesKeys = true;
			return;
		}
		appPrintf("Warning: unable to load AES keys from %s\n", filename);
		return;
	}

	if (Key[0] == '@')
	{
		// Load a file with keys
		const char* KeyFile = *Key + 1;
		FILE* f = fopen(KeyFile, "r");
		if (f)
		{
			char buffer[1024];
			int added = 0;
			while (!feof(f))
			{
				if (fgets(buffer, ARRAY_COUNT(buffer), f))
				{
					FString ParsedKey;
					if (!NormalizeLegacyAesKey(buffer, ParsedKey)) continue;
					if (!GExplicitAesKeys)
					{
						GAesMainKey = ParsedKey;
						GExplicitAesKeys = true;
					}
					bool exists = false;
					for (int i = 0; i < GAesKeys.Num(); i++)
						if (GAesKeys[i] == ParsedKey) { exists = true; break; }
					if (!exists) GAesKeys.Add(ParsedKey);
					added++;
				}
			}
			fclose(f);
			if (added > 0)
				appPrintf("Loaded %d AES key(s) from %s (0 GUID-keyed)\n", added, KeyFile);
		}
		else
		{
			appPrintf("Warning: -aes option refers missing file %s\n", KeyFile);
		}
	}
	else
	{
		FString ParsedKey;
		if (!NormalizeLegacyAesKey(*Key, ParsedKey))
		{
			appPrintf("Warning: invalid AES key specified\n");
			return;
		}
		if (!GExplicitAesKeys)
		{
			GAesMainKey = ParsedKey;
			GExplicitAesKeys = true;
		}
		bool exists = false;
		for (int i = 0; i < GAesKeys.Num(); i++)
			if (GAesKeys[i] == ParsedKey) { exists = true; break; }
		if (!exists) GAesKeys.Add(ParsedKey);
	}
}

bool UE4EncryptedPak()
{
#if HAS_UI
	if (GAesKeys.Num() == 0)
	{
		AutoLoadAesKeys();
	}
	if (GAesKeys.Num() > 0)
	{
		return true;
	}

	// Don't ask for a key more than once
	static bool lock = false;
	if (lock) return false;
	lock = true;

	TArray<FString> Keys;
	if (!GApplication.ShowUE4AesKeyDialog(Keys))
	{
		// No key(s) has been provided
		return false;
	}
	for (FString& Key : Keys)
	{
		Key.TrimStartAndEndInline();
		if (Key.IsEmpty()) continue;
		if (Key.Len() > 5 && !stricmp(*Key + Key.Len() - 5, ".json"))
		{
			LoadAesKeysFromJson(*Key);
			continue;
		}
		CheckHexAesKey(Key);
		GAesKeys.Add(Key);
	}
	return (GAesKeys.Num() > 0);
#else
	return false;
#endif
}

#endif // UNREAL4

static void TestStrings()
{
#define TEST(text, func) \
	{ \
		FString s(text) ; \
		s = s.func(); \
		printf(STR(func) "(\"" text "\") -> \"%s\"\n", *s); \
	}

	appResetProfiler();

	{
		FString s1("  NonEmptyString  ") ;
		FString s2 = s1.TrimStartAndEnd();
		printf(STR(func) "() -> \"%s\"\n", *s2); \
	}

/*	TEST("", TrimStart);
	TEST("", TrimEnd);
	TEST("", TrimStartAndEnd);
	TEST(" ", TrimStart);
	TEST(" ", TrimEnd);
	TEST(" ", TrimStartAndEnd);
	TEST("abcdef ", TrimStart);
	TEST("abcdef ", TrimEnd);
	TEST("abcdef ", TrimStartAndEnd);
	TEST(" abcdef", TrimStart);
	TEST(" abcdef", TrimEnd);
	TEST(" abcdef", TrimStartAndEnd);
	TEST(" abcdef ", TrimStart);
	TEST(" abcdef ", TrimEnd);
	TEST(" abcdef ", TrimStartAndEnd); */

	{
	FStaticString<256> ss1("test_static_string");
	FString ss2 = ss1;
	printf("[%s]\n", *ss2);
	}

	{
	FString ss1("test_static_string_2");
	FStaticString<256> ss2 = ss1;
	printf("[%s]\n", *ss2);
	}

	{
	FStaticString<256> ss1("test_static_string_2");
	FStaticString<256> ss2;
	FString& p1 = ss1;
	FString& p2 = ss2;
	p2 = p1;
	printf("[%s]\n", *p2);
	}

	appPrintProfiler();
	printf("Exitting ...\n");
	exit(0);
}

#define OPT_BOOL(name,var)				{ name, (byte*)&var, true  },
#define OPT_NBOOL(name,var)				{ name, (byte*)&var, false },
#define OPT_VALUE(name,var,value)		{ name, (byte*)&var, value },

int main(int argc, const char **argv)
{
#if _WIN32
	bool hasConsole = AttachConsole(ATTACH_PARENT_PROCESS) != 0;

	void* hOut = GetStdHandle(WIN_STD_OUTPUT_HANDLE);
	unsigned long outType = (hOut && hOut != (void*)(intptr_t)-1) ? GetFileType(hOut) : 0;
	if (outType == 1 || outType == 3) // FILE_TYPE_DISK (1) or FILE_TYPE_PIPE (3)
	{
		int fd = _open_osfhandle((intptr_t)hOut, 0);
		if (fd >= 0)
		{
			_dup2(fd, 1);
			_close(fd);
		}
	}
	else if (hasConsole)
	{
		FILE* dummy;
		freopen_s(&dummy, "CONOUT$", "w", stdout);
	}
	setvbuf(stdout, NULL, _IONBF, 0);

	void* hErr = GetStdHandle(WIN_STD_ERROR_HANDLE);
	unsigned long errType = (hErr && hErr != (void*)(intptr_t)-1) ? GetFileType(hErr) : 0;
	if (errType == 1 || errType == 3)
	{
		int fd = _open_osfhandle((intptr_t)hErr, 0);
		if (fd >= 0)
		{
			_dup2(fd, 2);
			_close(fd);
		}
	}
	else if (hasConsole)
	{
		FILE* dummy;
		freopen_s(&dummy, "CONOUT$", "w", stderr);
	}
	setvbuf(stderr, NULL, _IONBF, 0);

	void* hIn = GetStdHandle(WIN_STD_INPUT_HANDLE);
	unsigned long inType = (hIn && hIn != (void*)(intptr_t)-1) ? GetFileType(hIn) : 0;
	if (inType == 1 || inType == 3)
	{
		int fd = _open_osfhandle((intptr_t)hIn, 0);
		if (fd >= 0)
		{
			_dup2(fd, 0);
			_close(fd);
		}
	}
	else if (hasConsole)
	{
		FILE* dummy;
		freopen_s(&dummy, "CONIN$", "r", stdin);
	}
#endif

	appInitPlatform();

#if PRIVATE_BUILD
	appPrintf("PRIVATE BUILD\n");
#endif
#if MAX_DEBUG
	appPrintf("DEBUG BUILD\n");
#endif

	// Set up exception handling
#if DO_GUARD
	TRY {
#endif

#if _WIN32
	signal(SIGABRT, AbortHandler);
#endif
	GError.SetErrorHandler(ExceptionHandler);

	PROFILE_IF(false);
	guard(Main);

	// Process command line

	if (argc == 2 && argv[1][0] == '@')
	{
		// Should read command line from a file
		const char* appName = argv[0];
		appParseResponseFile(argv[1]+1, argc, argv);
		argv[0] = appName;
	}

	// display usage
#if !HAS_UI
	if (argc < 2)
	{
		PrintUsage();
		exit(0);
	}
#endif // HAS_UI

	GSettings.Load();
#if UNREAL4
	AutoLoadAesKeys();
#endif

	// parse command line
	enum
	{
		CMD_View,
		CMD_Dump,
		CMD_Check,
		CMD_PkgInfo,
		CMD_List,
		CMD_Export,
		CMD_Save,
		CMD_TestAnim,
		CMD_Scan,
	};

	static byte mainCmd = CMD_View;
	static int GScanLimit = 0;
	static bool bAll = false, forceUI = false;
	static bool hasRootDir = false;
	bool cmdGameOverride = false;
	if (!GSettings.Startup.GamePath.IsEmpty())
		hasRootDir = true;
	TArray<const char*> packagesToLoad, objectsToLoad;
	TArray<const char*> params;
	const char *attachAnimName = NULL;
	for (int arg = 1; arg < argc; arg++)
	{
		const char *opt = argv[arg];
		if (opt[0] != '-')
		{
			params.Add(opt);
			continue;
		}

		opt++;			// skip '-'
		// simple options
		static const OptionInfo options[] =
		{
			OPT_VALUE("view",     mainCmd, CMD_View)
			OPT_VALUE("dump",     mainCmd, CMD_Dump)
			OPT_VALUE("check",    mainCmd, CMD_Check)
			OPT_VALUE("export",   mainCmd, CMD_Export)
			OPT_VALUE("save",     mainCmd, CMD_Save)
			OPT_VALUE("pkginfo",  mainCmd, CMD_PkgInfo)
			OPT_VALUE("list",     mainCmd, CMD_List)
			OPT_VALUE("testanim", mainCmd, CMD_TestAnim)
			OPT_VALUE("scan",     mainCmd, CMD_Scan)
#if VSTUDIO_INTEGRATION
			OPT_BOOL ("debug",   GUseDebugger)
#endif
#if RENDERING
			OPT_BOOL ("meshes",    GApplication.ShowMeshes)
			OPT_BOOL ("materials", GApplication.ShowMaterials)
#endif
			OPT_BOOL ("uncook",  GSettings.Export.SaveUncooked)
			OPT_BOOL ("groups",  GSettings.Export.SaveGroups)
			OPT_BOOL ("lods",    GSettings.Export.ExportMeshLods)
			OPT_BOOL ("flat",    GSettings.Export.FlatExport)
			OPT_NBOOL("noflat",  GSettings.Export.FlatExport)
			OPT_BOOL ("uc",      GExportScripts)
			// disable classes
			OPT_NBOOL("nomesh",  GSettings.Startup.UseSkeletalMesh)
			OPT_NBOOL("nostat",  GSettings.Startup.UseStaticMesh)
			OPT_NBOOL("novert",  GSettings.Startup.UseVertMesh)
			OPT_NBOOL("noanim",  GSettings.Startup.UseAnimation)
			OPT_NBOOL("notex",   GSettings.Startup.UseTexture)
			OPT_NBOOL("nomorph", GSettings.Startup.UseMorphTarget)
			OPT_NBOOL("nolightmap", GSettings.Startup.UseLightmapTexture)
			OPT_BOOL ("sounds",  GSettings.Startup.UseSound)
			OPT_BOOL ("dds",     GSettings.Export.ExportDdsTexture)
			OPT_BOOL ("notgacomp", GNoTgaCompress)
			OPT_BOOL ("nooverwrite", GDontOverwriteFiles)
#if HAS_UI
			OPT_BOOL ("gui",     forceUI)
#endif
			// platform
			OPT_VALUE("ps3",     GSettings.Startup.Platform, PLATFORM_PS3)
			OPT_VALUE("ps4",     GSettings.Startup.Platform, PLATFORM_PS4)
			OPT_VALUE("nsw",     GSettings.Startup.Platform, PLATFORM_SWITCH)
			OPT_VALUE("ios",     GSettings.Startup.Platform, PLATFORM_IOS)
			OPT_VALUE("android", GSettings.Startup.Platform, PLATFORM_ANDROID)
			// UE3 compression method
			OPT_VALUE("lzo",     GSettings.Startup.PackageCompression, COMPRESS_LZO )
			OPT_VALUE("zlib",    GSettings.Startup.PackageCompression, COMPRESS_ZLIB)
			OPT_VALUE("lzx",     GSettings.Startup.PackageCompression, COMPRESS_LZX )
		};
		if (ProcessOption(ARRAY_ARG(options), opt))
			continue;
		if (!stricmp(opt, "psk"))
		{
			GSettings.Export.SkeletalMeshFormat = GSettings.Export.StaticMeshFormat = EExportMeshFormat::psk;
			continue;
		}
		if (!stricmp(opt, "png"))
		{
			GSettings.Export.TextureFormat = ETextureExportFormat::png;
			//!! todo: also screenshots
		}
		else if (!stricmp(opt, "md5"))
		{
			GSettings.Export.SkeletalMeshFormat = GSettings.Export.StaticMeshFormat = EExportMeshFormat::md5;
		}
		else if (!stricmp(opt, "gltf"))
		{
			GSettings.Export.SkeletalMeshFormat = GSettings.Export.StaticMeshFormat = EExportMeshFormat::gltf;
		}
		else if (!stricmp(opt, "uemodel"))
		{
			GSettings.Export.SkeletalMeshFormat = GSettings.Export.StaticMeshFormat = EExportMeshFormat::uemodel;
		}
		else if (!stricmp(opt, "uemodelgzip"))
		{
			GSettings.Export.CompressUEModel = true;
		}
		else if (!stricmp(opt, "meshonly"))
		{
			GSettings.Export.ExportMeshOnly = true;
		}
		else if (!stricmp(opt, "all") && mainCmd == CMD_Dump)
		{
			// -all should be used only with -dump
			bAll = true;
		}
		// more complex options
		else if (!strnicmp(opt, "log=", 4))
		{
			appOpenLogFile(opt+4);
		}
		else if (!strnicmp(opt, "path=", 5))
		{
			GSettings.Startup.SetPath(opt+5);
			hasRootDir = true;
		}
		else if (!strnicmp(opt, "out=", 4))
		{
			GSettings.Export.SetPath(opt+4);
		}
		else if (!strnicmp(opt, "game=", 5))
		{
			int tag = FindGameTag(opt+5);
			if (tag == -1)
			{
				appPrintf("ERROR: unknown game tag \"%s\". Use -taglist option to display available tags.\n", opt+5);
				exit(0);
			}
			GSettings.Startup.GameOverride = tag;
			GSettings.Startup.GameOverrideEnabled = true;
			cmdGameOverride = true;
		}
		else if (!strnicmp(opt, "pkgver=", 7))
		{
			int ver = atoi(opt+7);
			if (ver < 1)
			{
				appPrintf("ERROR: pkgver number is not valid: %s\n", opt+7);
				exit(0);
			}
			GForcePackageVersion = ver;
		}
		else if (!strnicmp(opt, "scanlimit=", 10))
		{
			GScanLimit = atoi(opt + 10);
		}
		else if (!strnicmp(opt, "pkg=", 4))
		{
			const char *pkg = opt+4;
			packagesToLoad.Add(pkg);
		}
		else if (!strnicmp(opt, "obj=", 4))
		{
			const char *obj = opt+4;
			objectsToLoad.Add(obj);
		}
		else if (!strnicmp(opt, "anim=", 5))
		{
			const char *obj = opt+5;
			objectsToLoad.Add(obj);
			attachAnimName = obj;
		}
		else if (!stricmp(opt, "3rdparty"))
		{
			GSettings.Startup.UseScaleForm = GSettings.Startup.UseFaceFx = true;
		}
		else if (!strnicmp(opt, "aes=", 4))
		{
			HandleAesKeyOption(opt+4);
		}
		// information commands
		else if (!stricmp(opt, "taglist"))
		{
			PrintGameList(true);
			return 0;
		}
		else if (!stricmp(opt, "gamelist"))
		{
			appPrintf("List of supported games:\n\n");
			PrintGameList();
			return 0;
		}
		else if (!stricmp(opt, "help"))
		{
			PrintUsage();
			return 0;
		}
		else if (!stricmp(opt, "version"))
		{
			PrintVersionInfo();
			return 0;
		}
#if THREADING
		else if (!stricmp(opt, "nomt"))
		{
			GEnableThreads = false;
		}
#endif
		else if (!stricmp(opt, "testexport"))
		{
			mainCmd = CMD_Export;
			GDummyExport = true;
		}
		else if (!stricmp(opt, "debug"))
		{
			// Do nothing if this option is not supported
		}
		else
		{
			CommandLineError("invalid option: -%s", opt);
		}
	}

	// Parse UMODEL [package_name [obj_name [class_name]]]
	const char *argPkgName   = (params.Num() >= 1) ? params[0] : NULL;
	const char *argObjName   = (params.Num() >= 2) ? params[1] : NULL;
	const char *argClassName = (params.Num() >= 3) ? params[2] : NULL;
	if (params.Num() > 3)
	{
		CommandLineError("too many arguments, please check your command line.\nYou specified: package=%s, object=%s, class=%s",
			argPkgName, argObjName, argClassName);
	}

#if HAS_UI
	if (argPkgName && !argObjName && !argClassName && !hasRootDir)
	{
		// only 1 parameter has been specified - check if this is a directory name
		// note: this is only meaningful for UI version of umodel, because there's nothing to
		// do with directory without UI
		if (appGetFileType(argPkgName) == FS_DIR)
		{
			GSettings.Startup.SetPath(argPkgName);
			hasRootDir = true;
			argPkgName = NULL;
		}
	}

	if (argc < 2 || (!hasRootDir && !argPkgName) || forceUI)
	{
		// no arguments provided - display startup options
		bool res = GApplication.ShowStartupDialog(GSettings.Startup);
		if (!res)
		{
			GApplication.ShutdownWindow();
			exit(0);
		}
		hasRootDir = true;
		GSettings.Save();
#if UNREAL4
		AutoLoadAesKeys();
#endif
	}
#endif // HAS_UI

	// apply some of GSettings
	// Resolve the game for the selected directory before key loading so
	// auto-detected directories (and their own AES key URL) work without a
	// manual game override.
	const CGameProfile* StartupProfile = GSettings.Startup.FindGameProfile(*GSettings.Startup.GamePath);
	int StartupGame = GAME_UNKNOWN;
	if (cmdGameOverride)
	{
		StartupGame = GSettings.Startup.GameOverride;
	}
	else if (StartupProfile)
	{
		// Saved directory profiles are authoritative when switching folders,
		// including switching via CLI -path while another profile is current.
		if (StartupProfile->bOverrideGame && StartupProfile->GameId != GAME_UNKNOWN)
			StartupGame = StartupProfile->GameId;
		else
		{
			StartupGame = appDetectGameFromDirectory(*GSettings.Startup.GamePath);
			if (StartupGame == GAME_UNKNOWN)
				StartupGame = StartupProfile->GameId;
		}
	}
	else if (GSettings.Startup.GameOverrideEnabled && GSettings.Startup.GameOverride != GAME_UNKNOWN)
	{
		StartupGame = GSettings.Startup.GameOverride;
	}
	else
	{
		StartupGame = appDetectGameFromDirectory(*GSettings.Startup.GamePath);
	}
	GForceGame = StartupGame;	// force game for scanning any game files
	GForcePlatform = GSettings.Startup.Platform;
	GForceCompMethod = GSettings.Startup.PackageCompression;
#if UNREAL4
	AutoLoadAesKeys();
	if (!GExplicitAesKeys)
	{
		int KeyGame = StartupGame;
		FString KeySource;
		if (StartupProfile && !StartupProfile->AesKeyUrl.IsEmpty())
			KeySource = StartupProfile->AesKeyUrl;
		else if (!GSettings.Startup.AesKeyUrl.IsEmpty())
			KeySource = GSettings.Startup.AesKeyUrl;
		else if (KeyGame != GAME_UNKNOWN)
		{
			// Legacy profile format was keyed only by game ID; use it when no
			// directory-specific profile exists for the selected folder.
			const CGameProfile* LegacyProfile = GSettings.Startup.FindFirstGameProfileByGameId(KeyGame);
			if (LegacyProfile)
				KeySource = LegacyProfile->AesKeyUrl;
		}
		if (!KeySource.IsEmpty())
		{
			FString Status;
			bool bLoaded = FetchAndLoadGameAesKeys(KeyGame, *KeySource, Status, *GSettings.Startup.GamePath);
			appPrintf("%s%s\n", bLoaded ? "" : "WARNING: ", *Status);
		}
	}
#endif
	if (hasRootDir)
	{
#if HAS_UI
		if (!GApplication.IsWindowCreated() && (mainCmd == CMD_View || forceUI || argc < 2))
		{
			GApplication.InitWindow("UE Viewer");
		}
		if (GApplication.IsWindowCreated())
		{
			UIProgressDialog progress;
			progress.Show("Loading Game");
			progress.SetDescription("Scanning game directory and mounting packages...");
			appSetRootDirectory(*GSettings.Startup.GamePath, true, &progress);
			progress.CloseDialog();
		}
		else
		{
			appSetRootDirectory(*GSettings.Startup.GamePath);
		}
#else
		appSetRootDirectory(*GSettings.Startup.GamePath);
#endif
	}
	GSettings.Export.Apply();
	GSettings.Save();

	TArray<UnPackage*> Packages;
	TArray<UObject*> Objects;

	if (argPkgName)
	{
		packagesToLoad.Insert(argPkgName, 0);
		// don't use argPkgName beyond this point
	}
	if (argObjName)
	{
		objectsToLoad.Insert(argObjName, 0);
		// don't use argObjName beyond this point
	}

#if !HAS_UI
	if (!packagesToLoad.Num() || !params.Num())
	{
		CommandLineError("package name was not specified.");
	}
#endif // !HAS_UI

	// load the package

#if PROFILE
	appResetProfiler();
#endif

	// setup NotifyInfo to describe package only
	if (packagesToLoad.Num() == 1)
		appSetNotifyHeader(argPkgName);

	// setup root directory
	if (!hasRootDir && packagesToLoad.Num())
	{
		//!! - place this code before UIStartupDialog, set game path in options so UI
		//!!   could pick it up
		//!! - appSetRootDirectory2(): replace with appGetRootDirectoryFromFile() + appSetRootDirectory()
		const char* packageName = packagesToLoad[0];
		appSetRootDirectory2(packageName);
	}
	else if (!hasRootDir)
	{
		// no packages were specified
		appSetRootDirectory(".");			// scan for packages
	}

	bool bShouldLoadPackages = (mainCmd != CMD_Save);
	TArray<const CGameFileInfo*> GameFiles;

	// Try to load all packages first.
	// Note: in this code, packages will be loaded without creating any exported objects.
	for (int i = 0; i < packagesToLoad.Num(); i++)
	{
		TStaticArray<const CGameFileInfo*, 32> Files;
		appFindGameFiles(packagesToLoad[i], Files);

		if (!Files.Num())
		{
			// Handling case when only full package name has been passes: appFindGameFiles
			// won't handle this, but UnPackage::LoadPackage() has a possibility to find a
			// package with a full file name.
			UnPackage* Package = UnPackage::LoadPackage(packagesToLoad[i]);
			if (!Package)
			{
				appPrintf("WARNING: unable to find package %s\n", packagesToLoad[i]);
			}
			else
			{
				Packages.Add(Package);
				GameFiles.Add(Package->FileInfo);
			}
		}
		else
		{
			for (int j = 0; j < Files.Num(); j++)
			{
				bool failed = false;
				if (bShouldLoadPackages)
				{
					UnPackage* Package = UnPackage::LoadPackage(Files[j]);
					if (Package)
					{
						Packages.Add(Package);
					}
					else
					{
						failed = true;
					}
				}
				if (!failed)
				{
					GameFiles.Add(Files[j]);
				}
			}
		}
	}

#if !HAS_UI
	if (!GameFiles.Num())
	{
		if (mainCmd == CMD_Scan)
		{
			appEnumGameFiles<TArray<const CGameFileInfo*>&>(
				[](const CGameFileInfo* file, TArray<const CGameFileInfo*>& list) -> bool
				{
					if (file->IsPackage())
						list.Add(file);
					return true;
				}, GameFiles);
		}
		else
		{
			CommandLineError("failed to load provided packages");
		}
	}
#else
	if (!GameFiles.Num())
	{
		if (mainCmd == CMD_Scan)
		{
			appEnumGameFiles<TArray<const CGameFileInfo*>&>(
				[](const CGameFileInfo* file, TArray<const CGameFileInfo*>& list) -> bool
				{
					if (file->IsPackage())
						list.Add(file);
					return true;
				}, GameFiles);
		}
		else if (mainCmd != CMD_View)
		{
			CommandLineError("failed to load provided packages");
		}
		else
		{
			// open package selection UI
			if (!GApplication.ShowPackageUI())
			{
				GApplication.ShutdownWindow();
				return 0;		// user has cancelled the dialog when it appears for the first time
			}
			goto main_loop;
		}
	}
#endif // HAS_UI

	if (mainCmd == CMD_Scan)
	{
		bool success = false;
		guard(Scan);
		appPrintf("Starting content scan on %d packages (limit: %d)...\n", GameFiles.Num(), GScanLimit);
		if (GScanLimit > 0 && GameFiles.Num() > GScanLimit)
		{
			GameFiles.RemoveAt(GScanLimit, GameFiles.Num() - GScanLimit);
			appPrintf("Clamped scan to %d packages\n", GameFiles.Num());
		}

		class CConsoleScanProgress : public IProgressCallback
		{
		public:
			int LastPrint = 0;
			virtual bool Progress(const char* package, int index, int total) override
			{
				int now = appMilliseconds();
				if (now - LastPrint > 250 || index == total)
				{
					LastPrint = now;
					appPrintf("[%d/%d] (%.1f%%) %s\n", index, total, total > 0 ? (float)index * 100.0f / total : 0.0f, package ? package : "");
				}
				return true;
			}
			virtual bool Tick() override
			{
				return true;
			}
		};

		CConsoleScanProgress progress;
		int startTime = appMilliseconds();
		success = ScanContent(GameFiles, &progress, /*bForceRescan=*/ true);
		int elapsed = appMilliseconds() - startTime;

		int numSkel = 0, numStat = 0, numAnim = 0, numTex = 0;
		for (int i = 0; i < GameFiles.Num(); i++)
		{
			const CGameFileInfo* f = GameFiles[i];
			if (f->NumSkeletalMeshes) numSkel++;
			if (f->NumStaticMeshes) numStat++;
			if (f->NumAnimations) numAnim++;
			if (f->NumTextures) numTex++;
		}

		appPrintf("\nScan completed in %.2f sec (success=%d):\n", (float)elapsed / 1000.0f, success);
		appPrintf("Packages with SkeletalMeshes: %d\n", numSkel);
		appPrintf("Packages with StaticMeshes:   %d\n", numStat);
		appPrintf("Packages with Animations:     %d\n", numAnim);
		appPrintf("Packages with Textures:       %d\n", numTex);

		unguard;
		return success ? 0 : 1;
	}

	if (mainCmd == CMD_List)
	{
		guard(List);

		for (int packageIndex = 0; packageIndex < Packages.Num(); packageIndex++)
		{
			UnPackage* Package = Packages[packageIndex];
			if (Packages.Num() > 1)
			{
				appPrintf("\n%s\n", *Package->GetFilename());
			}
			// dump package exports table
			for (int i = 0; i < Package->Summary.ExportCount; i++)
			{
				const FObjectExport &Exp = Package->ExportTable[i];
				appPrintf("%4d %8X %8X %s %s\n", i, Exp.SerialOffset, Exp.SerialSize, Package->GetClassNameFor(Exp), *Exp.ObjectName);
			}
		}
		unguard;
		return 0;
	}

	if (mainCmd == CMD_Save)
	{
		SavePackages(GameFiles);
		return 0;
	}

	// register exporters and classes
	InitClassAndExportSystems(Packages[0]->Game);

	if (mainCmd == CMD_PkgInfo)
	{
		DisplayPackageStats(Packages);
		return 0;					// already displayed when loaded package; extend it?
	}

	bool bShouldLoadObjects = (mainCmd != CMD_Export) || (objectsToLoad.Num() > 0);

	// load requested objects if any, or fully load everything
	UObject::BeginLoad();
	if (objectsToLoad.Num())
	{
		// selectively load objects
		int totalFound = 0;
		for (int objIdx = 0; objIdx < objectsToLoad.Num(); objIdx++)
		{
			const char *objName   = objectsToLoad[objIdx];
			const char *className = (objIdx == 0) ? argClassName : NULL;
			int found = 0;
			for (int pkg = 0; pkg < Packages.Num(); pkg++)
			{
				UnPackage *Package2 = Packages[pkg];
				// load specific object(s)
				int idx = -1;
				while (true)
				{
					idx = Package2->FindExport(objName, className, idx + 1);
					if (idx == INDEX_NONE) break;		// not found in this package

					found++;
					totalFound++;
					appPrintf("Export \"%s\" was found in package \"%s\"\n", objName, *Package2->GetFilename());

					// create object from package
					UObject *Obj = Package2->CreateExport(idx);
					if (Obj)
					{
						Objects.Add(Obj);
#if RENDERING
						if (objName == attachAnimName && (Obj->IsA("MeshAnimation") || Obj->IsA("AnimSet")))
							GForceAnimSet = Obj;
#endif
					}
				}
				if (found) break;
			}
			if (!found)
			{
				appPrintf("Export \"%s\" was not found in specified package(s)\n", objName);
				exit(1);
			}
		}
		appPrintf("Found %d object(s)\n", totalFound);
	}
	else if (bShouldLoadObjects)
	{
		// fully load all packages
		for (int pkg = 0; pkg < Packages.Num(); pkg++)
			LoadWholePackage(Packages[pkg]);
	}
	UObject::EndLoad();

	bool bNoSupportedObjects = !UObject::GObjObjects.Num() && bShouldLoadObjects;
#if HAS_UI
	bNoSupportedObjects &= !GApplication.GuiShown;
#endif

	if (bNoSupportedObjects)
	{
		appPrintf("\nThe specified package(s) has no supported objects.\n\n");
	no_objects:
		appPrintf("Selected package(s):\n");
		for (int i = 0; i < Packages.Num(); i++)
			appPrintf("  %s\n", *Packages[i]->GetFilename());
		appPrintf("\n");
		// display list of classes
		DisplayPackageStats(Packages);
		return 0;
	}

#if PROFILE
	appPrintProfiler();
#endif

#if UNREAL4
	// UE4 animations are attached to the skeleton/mesh for glTF/UEFormat export.
	// Avoid reporting them as unsupported standalone objects when a mesh is selected.
	if (mainCmd == CMD_Export &&
		(GSettings.Export.SkeletalMeshFormat == EExportMeshFormat::gltf ||
		 GSettings.Export.SkeletalMeshFormat == EExportMeshFormat::uemodel))
	{
		bool hasSkeletalMesh = false;
		for (UObject* Obj : Objects)
		{
			if (Obj->IsA("SkeletalMesh4"))
			{
				hasSkeletalMesh = true;
				break;
			}
		}
		if (hasSkeletalMesh)
		{
			for (int i = Objects.Num() - 1; i >= 0; i--)
			{
				if (Objects[i]->IsA("AnimSequence4"))
					Objects.RemoveAt(i);
			}
		}
	}
#endif

	if (mainCmd == CMD_Export)
	{
		// If we have list of objects, the process only those ones. Otherwise, process full packages.
		if (Objects.Num())
		{
			BeginExport(true);
	        ExportObjects(&Objects); // will export everything if "Objects" array is empty, however we're calling ExportPackages() in this case
			EndExport();
		}
		else
		{
			ExportPackages(Packages);
		}
#if HAS_UI || RENDERING
		if (!GApplication.GuiShown)
			return 0;
		// switch to a viewer in GUI mode
		mainCmd = CMD_View;
#else
		return 0;
#endif
	}

#if RENDERING
	if (mainCmd == CMD_TestAnim)
	{
		appPrintf("=== RUNNING AUTOMATED ANIMATION TEST ===\n");
		TArray<const char*> testPackages;
		for (int i = 0; i < packagesToLoad.Num(); i++)
			testPackages.Add(packagesToLoad[i]);
		// Repeat first package at the end to test switching back (cache hit)
		if (testPackages.Num() > 1)
			testPackages.Add(testPackages[0]);

		for (int pass = 0; pass < testPackages.Num(); pass++)
		{
			const char* pkgPath = testPackages[pass];
			appPrintf("\n--- [PASS %d/%d] Testing model: %s ---\n", pass + 1, testPackages.Num(), pkgPath);

			GApplication.ReleaseViewerAndObjects();

			const CGameFileInfo* fileInfo = CGameFileInfo::Find(pkgPath);
			if (!fileInfo)
			{
				appPrintf("ERROR: File not found for package %s\n", pkgPath);
				continue;
			}
			UnPackage* pkg = UnPackage::LoadPackage(fileInfo, /*silent=*/false);
			if (!pkg)
			{
				appPrintf("ERROR: Could not load package %s\n", pkgPath);
				continue;
			}
			LoadWholePackage(pkg);

			USkeletalMesh4* targetMesh = NULL;
			for (int idx = 0; idx < UObject::GObjObjects.Num(); idx++)
			{
				UObject* obj = UObject::GObjObjects[idx];
				if (obj->IsA("SkeletalMesh4"))
				{
					targetMesh = static_cast<USkeletalMesh4*>(obj);
					break;
				}
			}

			if (!targetMesh)
			{
				appPrintf("ERROR: No SkeletalMesh4 found in %s\n", pkgPath);
				continue;
			}

			GApplication.CreateVisualizer(targetMesh);
			if (GApplication.Viewer)
			{
				CSkelMeshViewer* skelViewer = static_cast<CSkelMeshViewer*>(GApplication.Viewer);
				int startTick = appMilliseconds();
				skelViewer->ProcessKey(KEY_CTRL | 'a');
				int elapsed = appMilliseconds() - startTick;

				CSkelMeshInstance* meshInst = static_cast<CSkelMeshInstance*>(skelViewer->Inst);
				int animCount = meshInst ? meshInst->GetAnimCount() : 0;
				appPrintf(">>> RESULT: Mesh=%s Skeleton=%s Time=%d ms AnimsLoaded=%d <<<\n",
					targetMesh->Name,
					targetMesh->Skeleton ? targetMesh->Skeleton->Name : "None",
					elapsed, animCount);

				if (targetMesh->ConvertedMesh && targetMesh->ConvertedMesh->Lods.Num())
				{
					const CSkelMeshLod& lod = targetMesh->ConvertedMesh->Lods[0];
					for (int s = 0; s < lod.Sections.Num(); s++)
					{
						const CMeshSection& sec = lod.Sections[s];
						appPrintf("  [Section %d] Material: %s (%s)\n", s,
							sec.Material ? sec.Material->Name : "null",
							sec.Material ? sec.Material->GetClassName() : "");
						if (sec.Material)
						{
							CMaterialParams p;
							sec.Material->GetParams(p);
							appPrintf("     Diffuse: %s\n", p.Diffuse ? p.Diffuse->Name : "null");
							appPrintf("     Normal: %s\n", p.Normal ? p.Normal->Name : "null");
							appPrintf("     SpecPower: %s\n", p.SpecPower ? p.SpecPower->Name : "null");
							appPrintf("     Opacity: %s\n", p.Opacity ? p.Opacity->Name : "null");
							appPrintf("     Emissive: %s\n", p.Emissive ? p.Emissive->Name : "null");
						}
					}
				}
			}
		}
		GApplication.ReleaseViewerAndObjects();
		appPrintf("\n=== AUTOMATED ANIMATION TEST COMPLETED SUCCESSFULLY ===\n");
		return 0;
	}

	if (mainCmd == CMD_Dump)
	{
		// dump object(s)
		for (int idx = 0; idx < UObject::GObjObjects.Num(); idx++)
		{
			UObject* ExpObj = UObject::GObjObjects[idx];
			if (!bAll)
			{
				if (Packages.FindItem(ExpObj->Package) < 0)					// refine object by package
					continue;
				if (objectsToLoad.Num() && (Objects.FindItem(ExpObj) < 0))	// refine object by name
					continue;
			}

			GApplication.CreateVisualizer(ExpObj);
			if (GApplication.Viewer)
				GApplication.Viewer->Dump();								// dump info to console
		}
		return 0;
	}

	// find any object to display
	if (!GApplication.FindObjectAndCreateVisualizer(1, GApplication.GuiShown, true))	//!! don't need to pass GuiShown there
	{
		appPrintf("\nThe specified package(s) has no objects to display.\n\n");
		goto no_objects;
	}
	assert(GApplication.Viewer != NULL);

#if TEST_FILES
	// print mesh info
	GApplication.Viewer->Test();
#endif

	if (mainCmd == CMD_View)
	{
#if HAS_UI
		// Put argPkgName into package selection dialog, so when opening a package window for the first
		// time, currently opened package will be selected
		if (!GApplication.GuiShown) GApplication.SetPackage(Packages[0]);
#endif // HAS_UI
	main_loop:
		// show object
		vpInvertXAxis = true;
	#if HAS_UI
		UISetExceptionHandler(ExceptionHandler);
	#endif
		char Caption[512];
		appSprintf(ARRAY_ARG(Caption), "%s (build %s) [%s]", APP_CAPTION, STR(GIT_REVISION), GRootDirectory);
		GApplication.VisualizerLoop(Caption);
	}
#endif // RENDERING

//	ReleaseAllObjects();
#if DUMP_MEM_ON_EXIT
	//!! note: CUmodelApp is not destroyed here
	appPrintf("Memory: allocated " FORMAT_SIZE("d") " bytes in %d blocks\n", GTotalAllocationSize, GTotalAllocationCount);
	appDumpMemoryAllocations();
#endif

	unguardf("umodel_build=%s", STR(GIT_REVISION));	// using string constant to allow non-git builds (with GIT_REVISION 'unknown')

#if DO_GUARD
	} CATCH_CRASH {
		GError.HandleError();
#if HAS_UI
		if (GApplication.GuiShown && GApplication.IsWindowCreated())
		{
			GError.History[0] = 0;
			GError.IsSwError = false;
			GApplication.ShowPackageUI();
		}
#endif
	}
#endif

	return 0;
}
