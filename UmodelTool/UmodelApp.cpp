#include "Core.h"

#if RENDERING

#include <SDL2/SDL_syswm.h>			// for SDL_SysWMinfo, does <windows.h> includes
#undef UnregisterClass
#undef GetClassName
#undef Bool

#include "UnCore.h"
#include "UnObject.h"
#include "UnrealPackage/PackageUtils.h"
#include "UnrealPackage/UnPackage.h"

#include "UnrealMaterial/UnMaterial.h"
#include "UnrealMesh/UnMesh2.h"
#include "UnrealMesh/UnMesh3.h"
#include "UnrealMesh/UnMesh4.h"

#include "UmodelApp.h"
#include "UmodelCommands.h"
#include "UmodelSettings.h"
#include "Viewers/ViewerUI.h"

#include "Exporters/Exporters.h"	// for WriteTGA

#if HAS_UI
#include "UI/UITheme.h"
#include "UI/UIManager.h"
#include "UI/UIStartup.h"
#include "UI/UIPackageBrowser.h"
#include "UI/UISettings.h"
#include "UI/UIProgress.h"
#include "UI/UIModals.h"
#endif


CUmodelApp GApplication;

#define SCREENSHOTS_DIR		"Screenshots"

#if MAX_DEBUG
extern bool GShowShaderParams;
#endif

/*-----------------------------------------------------------------------------
	Object visualizer support
-----------------------------------------------------------------------------*/

bool CUmodelApp::FindObjectAndCreateVisualizer(int dir, bool forceVisualizer, bool newPackage)
{
	guard(CUmodelApp::FindObjectAndCreateVisualizer);

	if (newPackage)
	{
		if (dir > 0)
			ObjIndex = -1;
		else
			ObjIndex = UObject::GObjObjects.Num();
		BrowseHistory.Empty();
		CurrentHistoryItem = 0;
	}

	int looped = 0;
	UObject *Obj;
	while (true)
	{
		if (dir > 0)
		{
			ObjIndex++;
			if (ObjIndex >= UObject::GObjObjects.Num())
			{
				ObjIndex = 0;
				looped++;
			}
		}
		else
		{
			ObjIndex--;
			if (ObjIndex < 0)
			{
				ObjIndex = UObject::GObjObjects.Num()-1;
				looped++;
			}
		}
		if (looped > 1 || UObject::GObjObjects.Num() == 0)
		{
			if (forceVisualizer)
			{
				CreateVisualizer(NULL);
			#if HAS_MENU
				UpdateObjectMenu();
			#endif
				if (GFullyLoadedPackages.Num())
				{
					appPrintf("\nThe specified package(s) has no supported objects.\n\n");
					DisplayPackageStats(GFullyLoadedPackages);
				}
				return true;
			}
			return false;
		}
		Obj = UObject::GObjObjects[ObjIndex];
		if (ObjectSupported(Obj))
			break;
	}

	//todo: reuse VisualizeObject() function
	// change visualizer
	CreateVisualizer(Obj);
#if HAS_MENU
	UpdateObjectMenu();
#endif
	return true;

	unguard;
}


void CUmodelApp::VisualizeObject(int newIndex)
{
	guard(CUmodelApp::VisualizeObject);

	ObjIndex = newIndex;
	CreateVisualizer(UObject::GObjObjects[newIndex]);
#if HAS_MENU
	UpdateObjectMenu();
#endif

	unguard;
}


void CUmodelApp::ReleaseViewerAndObjects()
{
	// destroy a viewer before releasing packages
	CSkelMeshViewer::UntagAllMeshes();
	CMeshViewer::UntagAllStaticMeshes();
	delete Viewer;
	Viewer = NULL;

	ReleaseAllObjects();
}


#if HAS_UI

bool CUmodelApp::ShowStartupDialog(CStartupSettings& settings)
{
	GuiShown = true;
	if (!IsWindowCreated())
	{
		InitWindow("UE Viewer - Startup Options");
	}
	UIStartupDialog dialog(settings);
	return dialog.Show();
}


static UIPackageDialog GPackageDialog;

#if _WIN32
static HWND GetSDLWindowHandle(SDL_Window* window)
{
	if (!window) return 0;

	SDL_SysWMinfo info;
	SDL_VERSION(&info.version);
	SDL_GetWindowWMInfo(window, &info);
	return info.info.win.window;
}
#endif

static bool ExportClassIs3DModel(const char* cls);

// This function will return 'false' when dialog has popped up and cancelled. If
// user performs some action, and then pop up the dialog again - the function will
// always return true.
bool CUmodelApp::ShowPackageUI(bool bAppendMode)
{
	guard(CUmodelApp::ShowPackageUI);

	GuiShown = true;
	if (!IsWindowCreated())
	{
		InitWindow("UE Viewer - Package Browser");
	}

	while (true)
	{
		UIPackageDialog::EResult mode = GPackageDialog.Show(bAppendMode);

		if (mode == UIPackageDialog::QUIT)
		{
			GApplication.Exit();
			GApplication.ShutdownWindow();
			exit(0);
		}

		if (mode == UIPackageDialog::CANCEL)
		{
			if (UObject::GObjObjects.Num() == 0)
			{
				// When we're doing export, then switching back to GUI, then pressing "Esc",
				// we can't return to the visualizer which was used before doing export because
				// all object was unloaded. In this case, code will set 'packagesChanged' flag
				// to true, causing re-initialization of browser list.
				FindObjectAndCreateVisualizer(1, true, true);
			}
			return false;
		}

		UIProgressDialog progress;
		progress.Show(mode == UIPackageDialog::EXPORT ? "Exporting packages" : "Loading packages");
		bool cancelled = false;

		TRY {
			progress.SetDescription("Scanning package");
			TStaticArray<UnPackage*, 256> Packages;
			for (int i = 0; i < GPackageDialog.SelectedPackages.Num(); i++)
			{
				FStaticString<MAX_PACKAGE_PATH> RelativeName;
				GPackageDialog.SelectedPackages[i]->GetRelativeName(RelativeName);
				if (!progress.Progress(*RelativeName, i, GPackageDialog.SelectedPackages.Num()))
				{
					cancelled = true;
					break;
				}
				UnPackage* package = UnPackage::LoadPackage(GPackageDialog.SelectedPackages[i]);	// should always return non-NULL
				if (package) Packages.Add(package);
			}
			if (cancelled)
			{
				progress.CloseDialog();
				continue;
			}

			if (!Packages.Num())
			{
				// This will happen only if all selected packages has failed to load (wrong package tag etc).
				// Show the package UI again.
				progress.CloseDialog();
				continue;
			}

			// register exporters and classes (will be performed only once); use any package
			// to detect an engine version
			InitClassAndExportSystems(Packages[0]->Game);

			// here we're in visualize mode

			// check whether we need to perform package unloading
			bool needReload = false;
			if (mode != UIPackageDialog::APPEND)
			{
				for (int i = 0; i < GFullyLoadedPackages.Num(); i++)
				{
					if (Packages.FindItem(GFullyLoadedPackages[i]) < 0)
					{
						// One of currently loaded packages is not needed anymore. We can't safely
						// unload only one package because it could be linked by other loaded packages.
						// So, unload everything.
						needReload = true;
						break;
					}
				}
			}

			if (needReload || mode == UIPackageDialog::EXPORT)
			{
				// destroy a viewer before releasing packages
				ReleaseViewerAndObjects();
			}

			if (mode == UIPackageDialog::EXPORT)
			{
				progress.SetDescription("Exporting package");
				ExportPackages(Packages, &progress);
				progress.CloseDialog();
				continue;		// after export, show the dialog again
			}

			// fully load all selected packages
			progress.SetDescription("Loading package");
			for (int i = 0; i < Packages.Num(); i++)
			{
				UnPackage* package = Packages[i];
				if (!progress.Progress(package->Name, i, Packages.Num()))
				{
					cancelled = true;
					break;
				}
				if (!LoadWholePackage(package, &progress))
				{
					cancelled = true;
					break;
				}
			}

			if (cancelled)
			{
				appPrintf("Operation interrupted by user.\n");
			}

			progress.CloseDialog();

			// Viewer was released if we're releasing package which is currently used for viewing.
			if (!Viewer)
			{
				FindObjectAndCreateVisualizer(1, true, true);
			}
			else if (mode == UIPackageDialog::APPEND)
			{
				int appendedCount = 0;
				for (int p = 0; p < Packages.Num(); p++)
				{
					UnPackage* package = Packages[p];
					for (int i = 0; i < package->Summary.ExportCount; i++)
					{
						UObject* obj = package->GetExport(i).Object;
						if (!obj && ExportClassIs3DModel(package->GetClassNameFor(package->GetExport(i))))
						{
							obj = package->CreateExport(i);
							if (obj) UObject::EndLoad();
						}
						if (obj && Is3DModel(obj))
						{
							if (AppendMesh(obj))
								appendedCount++;
						}
					}
				}
				if (appendedCount > 0)
				{
					UITheme::PushToastFormatted(UITheme::TOAST_SUCCESS, 3.5f, "Appended %d model(s) to scene", appendedCount);
				}
				else
				{
					UITheme::PushToast("No new 3D models found to append", UITheme::TOAST_WARNING);
				}
			}
			break;
		} CATCH {
			progress.CloseDialog();
			UIModals::ShowErrorModal();
			continue;
		}
	}

	return true;

	unguard;
}

void CUmodelApp::SetPackage(UnPackage* package)
{
	GPackageDialog.SelectPackage(package);
}

bool CUmodelApp::Is3DModel(const UObject* Obj)
{
	if (!Obj) return false;
	if (Obj->IsA("SkeletalMesh") || Obj->IsA("StaticMesh") || Obj->IsA("VertMesh") || Obj->IsA("DestructibleMesh"))
		return true;
#if UNREAL3
	if (Obj->IsA("SkeletalMesh3") || Obj->IsA("StaticMesh3"))
		return true;
#endif
#if UNREAL4
	if (Obj->IsA("SkeletalMesh4") || Obj->IsA("StaticMesh4"))
		return true;
#endif
	return false;
}

CSkeletalMesh* CUmodelApp::GetSkelMeshFromObject(UObject* Obj)
{
	if (!Obj) return NULL;
	if (Obj->IsA("SkeletalMesh"))
		return static_cast<USkeletalMesh*>(Obj)->ConvertedMesh;
#if UNREAL3
	if (Obj->IsA("SkeletalMesh3"))
		return static_cast<USkeletalMesh3*>(Obj)->ConvertedMesh;
#endif
#if UNREAL4
	if (Obj->IsA("SkeletalMesh4"))
		return static_cast<USkeletalMesh4*>(Obj)->ConvertedMesh;
#endif
	return NULL;
}

CStaticMesh* CUmodelApp::GetStatMeshFromObject(UObject* Obj)
{
	if (!Obj) return NULL;
	if (Obj->IsA("StaticMesh"))
		return static_cast<UStaticMesh*>(Obj)->ConvertedMesh;
#if UNREAL3
	if (Obj->IsA("StaticMesh3"))
		return static_cast<UStaticMesh3*>(Obj)->ConvertedMesh;
#endif
#if UNREAL4
	if (Obj->IsA("StaticMesh4"))
		return static_cast<UStaticMesh4*>(Obj)->ConvertedMesh;
#endif
	return NULL;
}

bool CUmodelApp::AppendMesh(UObject* Obj)
{
	if (!Obj) return false;

	if (!Viewer)
	{
		CreateVisualizer(Obj);
		return true;
	}

	if (Viewer->Object == Obj)
		return false;

	CSkeletalMesh* skelMesh = GetSkelMeshFromObject(Obj);
	if (skelMesh)
	{
		bool res = CSkelMeshViewer::AddTaggedMesh(skelMesh);
		if (res && Viewer)
		{
			CMeshViewer* meshViewer = Viewer->AsMeshViewer();
			if (meshViewer) meshViewer->RecalculateBounds();
		}
		return res;
	}

	CStaticMesh* statMesh = GetStatMeshFromObject(Obj);
	if (statMesh)
	{
		bool res = CMeshViewer::AddTaggedStaticMesh(statMesh);
		if (res && Viewer)
		{
			CMeshViewer* meshViewer = Viewer->AsMeshViewer();
			if (meshViewer) meshViewer->RecalculateBounds();
		}
		return res;
	}

	return false;
}

bool CUmodelApp::AppendPackage(const CGameFileInfo* file)
{
	if (!file) return false;
	UnPackage* package = UnPackage::LoadPackage(file);
	if (!package) return false;
	if (!LoadWholePackage(package)) return false;

	int appendedCount = 0;
	for (int i = 0; i < package->Summary.ExportCount; i++)
	{
		UObject* obj = package->GetExport(i).Object;
		if (!obj && ExportClassIs3DModel(package->GetClassNameFor(package->GetExport(i))))
		{
			obj = package->CreateExport(i);
			if (obj) UObject::EndLoad();
		}
		if (obj && Is3DModel(obj))
		{
			if (AppendMesh(obj))
				appendedCount++;
		}
	}
	return appendedCount > 0;
}

void CUmodelApp::ClearAppendedMeshes()
{
	CSkelMeshViewer::UntagAllMeshes();
	CMeshViewer::UntagAllStaticMeshes();
	if (Viewer)
	{
		CMeshViewer* meshViewer = Viewer->AsMeshViewer();
		if (meshViewer) meshViewer->RecalculateBounds();
	}
}

static bool ExportClassIs3DModel(const char* cls)
{
	if (!cls) return false;
	if (appStristr(cls, "Component") != NULL ||
	    appStristr(cls, "Expression") != NULL ||
	    appStristr(cls, "Animation") != NULL)
	{
		return false;
	}

	if (!stricmp(cls, "SkeletalMesh") ||
	    !stricmp(cls, "StaticMesh") ||
	    !stricmp(cls, "DestructibleMesh") ||
	    !stricmp(cls, "VertMesh") ||
	    !stricmp(cls, "Mesh") ||
	    !stricmp(cls, "LodMesh"))
	{
		return true;
	}

	if (appStristr(cls, "SkeletalMesh") != NULL || appStristr(cls, "StaticMesh") != NULL)
	{
		return true;
	}

	return false;
}

bool CUmodelApp::CycleModel(int dir)
{
	guard(CUmodelApp::CycleModel);

#if HAS_UI
	// 1. Check if the current package has another 3D model in direction 'dir'
	// without wrapping around within the package.
	if (UObject::GObjObjects.Num() > 0 && UObject::GObjObjects.IsValidIndex(ObjIndex))
	{
		int startIdx = ObjIndex;
		int nextModelIdx = -1;

		if (dir > 0)
		{
			for (int i = startIdx + 1; i < UObject::GObjObjects.Num(); i++)
			{
				UObject* testObj = UObject::GObjObjects[i];
				if (Is3DModel(testObj))
				{
					nextModelIdx = i;
					break;
				}
			}
		}
		else
		{
			for (int i = startIdx - 1; i >= 0; i--)
			{
				UObject* testObj = UObject::GObjObjects[i];
				if (Is3DModel(testObj))
				{
					nextModelIdx = i;
					break;
				}
			}
		}

		if (nextModelIdx >= 0)
		{
			VisualizeObject(nextModelIdx);
			UObject* modelObj = UObject::GObjObjects[nextModelIdx];
			UITheme::PushToastFormatted(UITheme::TOAST_INFO, 3.0f, "Model: %s'%s'", modelObj->GetClassName(), modelObj->Name);
			return true;
		}
	}

	// 2. We reached the boundary of the current package (or the package has only 1 model).
	// Advance to the next/previous package in the active folder tree location, respecting active sort.
	GPackageDialog.InitPackagesAndFolders();

	// If DisplayedPackages is empty, ensure filters and sorts are applied
	if (GPackageDialog.GetDisplayedPackages().Num() == 0)
	{
		GPackageDialog.FilterAndSort();
	}

	const UIPackageDialog::PackageList& pkgs = GPackageDialog.GetDisplayedPackages();
	int numPkgs = pkgs.Num();
	if (numPkgs == 0)
	{
		UITheme::PushToast("No packages in current view", UITheme::TOAST_WARNING);
		return false;
	}

	// Determine current package file info
	const CGameFileInfo* curFileInfo = NULL;
	if (Viewer && Viewer->Object && Viewer->Object->Package)
	{
		curFileInfo = Viewer->Object->Package->FileInfo;
	}
	else if (GFullyLoadedPackages.Num() > 0 && GFullyLoadedPackages[0])
	{
		curFileInfo = GFullyLoadedPackages[0]->FileInfo;
	}

	// Locate current package index in DisplayedPackages
	int curPkgIdx = -1;
	if (curFileInfo)
	{
		curPkgIdx = pkgs.FindItem(curFileInfo);
		if (curPkgIdx < 0)
		{
			FStaticString<MAX_PACKAGE_PATH> curRel;
			curFileInfo->GetRelativeName(curRel);
			for (int i = 0; i < numPkgs; i++)
			{
				FStaticString<MAX_PACKAGE_PATH> pkgRel;
				pkgs[i]->GetRelativeName(pkgRel);
				if (!stricmp(*pkgRel, *curRel))
				{
					curPkgIdx = i;
					break;
				}
			}
		}
		if (curPkgIdx < 0)
		{
			for (int i = 0; i < numPkgs; i++)
			{
				if (!stricmp(pkgs[i]->GetCleanFilename(), curFileInfo->GetCleanFilename()))
				{
					curPkgIdx = i;
					break;
				}
			}
		}
	}

	if (curPkgIdx < 0)
	{
		curPkgIdx = (dir > 0) ? -1 : 0;
	}

	// Loop through packages in direction 'dir'
	int nextPkgIdx = curPkgIdx;
	for (int step = 0; step < numPkgs; step++)
	{
		if (dir > 0)
			nextPkgIdx = (nextPkgIdx + 1) % numPkgs;
		else
			nextPkgIdx = (nextPkgIdx - 1 + numPkgs) % numPkgs;

		// If we looped all the way around to the starting package, stop
		if (step > 0 && nextPkgIdx == curPkgIdx)
			break;

		const CGameFileInfo* file = pkgs[nextPkgIdx];
		if (!file) continue;

		// Fast check: if package was already scanned and has 0 meshes, skip immediately
		if (file->IsPackageScanned && (file->NumSkeletalMeshes == 0 && file->NumStaticMeshes == 0))
		{
			continue;
		}

		// Try loading package summary/export table
		UnPackage* package = UnPackage::LoadPackage(file, true);
		if (!package) continue;

		// Check if export table contains any 3D mesh classes
		bool bMayHaveMesh = false;
		for (int e = 0; e < package->Summary.ExportCount; e++)
		{
			const char* cls = package->GetClassNameFor(package->GetExport(e));
			if (ExportClassIs3DModel(cls))
			{
				bMayHaveMesh = true;
				break;
			}
		}

		if (!bMayHaveMesh)
		{
			const_cast<CGameFileInfo*>(file)->IsPackageScanned = true;
			const_cast<CGameFileInfo*>(file)->NumSkeletalMeshes = 0;
			const_cast<CGameFileInfo*>(file)->NumStaticMeshes = 0;
			continue;
		}

		// Candidate package found! Unload current viewer and objects
		ReleaseViewerAndObjects();

		InitClassAndExportSystems(package->Game);
		if (!LoadWholePackage(package, NULL))
		{
			continue;
		}

		// Update dialog selection to match the active package
		GPackageDialog.SetCurrentPackage(file);

		// Find 3D model in the newly loaded package
		// If dir > 0, find first 3D model; if dir < 0, find last 3D model
		int modelIdx = -1;
		if (dir > 0)
		{
			for (int i = 0; i < UObject::GObjObjects.Num(); i++)
			{
				if (Is3DModel(UObject::GObjObjects[i]))
				{
					modelIdx = i;
					break;
				}
			}
		}
		else
		{
			for (int i = UObject::GObjObjects.Num() - 1; i >= 0; i--)
			{
				if (Is3DModel(UObject::GObjObjects[i]))
				{
					modelIdx = i;
					break;
				}
			}
		}

		if (modelIdx >= 0)
		{
			BrowseHistory.Empty();
			CurrentHistoryItem = 0;
			VisualizeObject(modelIdx);
			if (Viewer && Viewer->Object)
			{
				UITheme::PushToastFormatted(UITheme::TOAST_INFO, 3.0f, "Loaded [%d/%d]: %s (%s)", nextPkgIdx + 1, numPkgs, file->GetCleanFilename(), Viewer->Object->Name);
				return true;
			}
		}

		// If package loaded but had no valid 3D model, release and continue loop
		ReleaseViewerAndObjects();
	}

	UITheme::PushToast("No other models found in this folder", UITheme::TOAST_WARNING);
	return false;
#else
	return FindObjectAndCreateVisualizer(dir);
#endif // HAS_UI

	unguard;
}

void CUmodelApp::ShowOptionsDialog()
{
	if (!IsWindowCreated())
		InitWindow("UE Viewer - Options");
	UISettingsDialog dialog(GSettings);
	dialog.Show();
}

void CUmodelApp::ShowErrorDialog()
{
	if (!IsWindowCreated())
	{
		InitWindow("UE Viewer");
	}
	UIModals::ShowErrorModal();
}

#if UNREAL4
int CUmodelApp::ShowUE4UnversionedPackageDialog(int verMin, int verMax)
{
	if (!IsWindowCreated())
		InitWindow("UE Viewer");
	UIUE4VersionDialog dialog;
	return dialog.Show(verMin, verMax);
}

bool CUmodelApp::ShowUE4AesKeyDialog(TArray<FString>& Values)
{
	if (!IsWindowCreated())
		InitWindow("UE Viewer");
	UIUE4AesKeyDialog dialog;
	return dialog.Show(Values);
}

#endif // UNREAL4

#endif // HAS_UI

#endif // RENDERING


/*-----------------------------------------------------------------------------
	GlWindow callbacks
-----------------------------------------------------------------------------*/

#if RENDERING

bool CUmodelApp::CreateVisualizer(UObject *Obj, bool test)
{
	guard(CreateVisualizer);

	if (!test && Viewer && Viewer->Object == Obj)
		return true;	// object is not changed

	// Create the replacement first. The old viewer is kept alive until the new
	// one is successfully constructed, so a failed load cannot leave us with a
	// null Viewer and a subsequent key/mouse crash.
	CObjectViewer* NewViewer = NULL;
	auto CommitViewer = [&]() -> bool
	{
		if (!test && NewViewer)
		{
			delete Viewer;
			Viewer = NewViewer;
		}
		return true;
	};

	if (!Obj)
	{
		// dummy visualizer
		if (!test) NewViewer = new CObjectViewer(NULL, this);
		return CommitViewer();
	}

	if (!test)
		appSetNotifyHeader("%s:  %s'%s'", *Obj->Package->GetFilename(), Obj->GetClassName(), Obj->Name);
	// create viewer class
#define CLASS_VIEWER(UClass, CViewer, extraCheck)	\
	if (Obj->IsA(#UClass + 1))						\
	{												\
		UClass *Obj2 = static_cast<UClass*>(Obj); 	\
		if (!(extraCheck)) return false;			\
		if (!test) NewViewer = new CViewer(Obj2, this);\
		return CommitViewer();						\
	}
#define MESH_VIEWER(UClass, CViewer)				\
	if (Obj->IsA(#UClass + 1))						\
	{												\
		if (!test)									\
		{											\
			UClass *Obj2 = static_cast<UClass*>(Obj); \
			if (!Obj2->ConvertedMesh)				\
				NewViewer = new CObjectViewer(Obj, this, true); \
			else									\
				NewViewer = new CViewer(Obj2->ConvertedMesh, this); \
		}											\
		return CommitViewer();						\
	}
	// create viewer for known class
	// note: when 'test' is not set, we'll create a visualizer in any case
	bool showAll = !(ShowMeshes || ShowMaterials) || !test;
	if (ShowMeshes || showAll)
	{
		CLASS_VIEWER(UVertMesh,       CVertMeshViewer, true);
		MESH_VIEWER (USkeletalMesh,   CSkelMeshViewer      );
		MESH_VIEWER (UStaticMesh,     CStatMeshViewer      );
#if UNREAL3
		MESH_VIEWER (USkeletalMesh3,  CSkelMeshViewer      );
		MESH_VIEWER (UStaticMesh3,    CStatMeshViewer      );
#endif
#if UNREAL4
		MESH_VIEWER (USkeletalMesh4,  CSkelMeshViewer      );
		MESH_VIEWER (UStaticMesh4,    CStatMeshViewer      );
#endif
	}
	if (ShowMaterials || showAll)
	{
		CLASS_VIEWER(UUnrealMaterial, CMaterialViewer, !ShowMaterials || !Obj2->IsTexture());
	}
	// fallback for unknown class
	if (!test)
	{
		NewViewer = new CObjectViewer(Obj, this, true);
		CommitViewer();
	}
	return false;
#undef CLASS_VIEWER
	unguardf("%s'%s'", Obj->GetClassName(), Obj->Name);
}


static void TakeScreenshot(const char *ObjectName, bool CatchAlpha)
{
	// Object names come from package data: keep them to a single filename
	// component before adding them to the screenshots directory.
	char safeName[200];
	appSanitizeFileName(ObjectName, ARRAY_ARG(safeName));
	char filename[256];
	appSprintf(ARRAY_ARG(filename), SCREENSHOTS_DIR "/%s.tga", safeName);
	int retry = 1;
	while (appFileExists(filename))
	{
		// if file exists, append an index
		appSprintf(ARRAY_ARG(filename), SCREENSHOTS_DIR "/%s_%02d.tga", safeName, ++retry);
	}
	if (!appPathIsContained(SCREENSHOTS_DIR, filename))
	{
		appPrintf("WARNING: refusing unsafe screenshot path \"%s\"\n", filename);
		return;
	}
	appPrintf("Writing screenshot %s\n", filename);
	appMakeDirectoryForFile(filename);
	FFileWriter Ar(filename);
	int width, height;
	GApplication.GetWindowSize(width, height);

	byte *pic = new byte [width * height * 4];
	glFinish();
	glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pic);

	if (CatchAlpha)
	{
		/*
		NOTES:
		- this will work in GL1 mode only, GL2 has depth buffer somewhere in CFramebuffer;
		  we are copying depth to the main framebuffer in bloom shader
		- rendering using black background for better semi-transparency
		- processing semi-transparency with alpha channel in framebuffer will not work because
		  some parts of image could have different blending modes (blend, add etc)
		- some translucent parts could be painted with no depthwrite, this will produce black
		  areas! (example: bloom has no depthwrite, it is screen-space effect)
		*/
		float *picDepth = new float [width * height];
		glReadPixels(0, 0, width, height, GL_DEPTH_COMPONENT, GL_FLOAT, picDepth);
		for (int i = 0; i < width * height; i++)
		{
			float v = picDepth[i];
			pic[i * 4 + 3] = (v == 1) ? 0 : 255;
		}
		delete picDepth;
	}

	WriteTGA(Ar, width, height, pic);
	delete pic;
}


CUmodelApp::CUmodelApp()
:	GuiShown(false)
#if RENDERING
,	Viewer(NULL)
,	DoScreenshot(0)
,	ShowMeshes(false)
,	ShowMaterials(false)
,	ObjIndex(0)
#endif
{}

CUmodelApp::~CUmodelApp()
{
#if RENDERING
	if (Viewer) delete Viewer;
#endif
}

void CUmodelApp::PreDraw3D(float TimeDelta)
{
	if (Viewer)
		Viewer->PreDraw3D(TimeDelta);
}

CVec3 CUmodelApp::GetTrackedObjectOrigin() const
{
	return Viewer ? Viewer->GetObjectOrigin() : nullVec3;
}


void CUmodelApp::Draw3D(float TimeDelta)
{
	UObject *Obj = (UObject::GObjObjects.IsValidIndex(ObjIndex)) ? UObject::GObjObjects[ObjIndex] : NULL;

	guard(CUmodelApp::Draw3D);

	bool AlphaBgShot = DoScreenshot >= 2;
	if (AlphaBgShot)
	{
		// screenshot with transparent background
		glClearColor(0, 0, 0, 0);
		glClear(GL_COLOR_BUFFER_BIT);
	}

	// draw the frame
	Viewer->Draw3D(TimeDelta);

	if (AlphaBgShot)
	{
		// take screenshot without 2D texts and with transparency
		TakeScreenshot(Obj->Name, true);
		DoScreenshot = 0;
	}

	unguardf("Obj=%s'%s'", Obj ? Obj->GetClassName() : "None", Obj ? Obj->Name : "None");
}


void CUmodelApp::BeforeSwap()
{
	guard(CUmodelApp::BeforeSwap);

	if (DoScreenshot)
	{
		// take regular screenshot
		UObject *Obj = UObject::GObjObjects[ObjIndex];
		TakeScreenshot(Obj->Name, false);
		DoScreenshot = 0;
	}

	if (Viewer->JumpAfterFrame)
	{
		// note: without "const_cast" FindItem won't compile
		int NewObjectIndex = UObject::GObjObjects.FindItem(const_cast<UObject*>(Viewer->JumpAfterFrame));
		Viewer->JumpAfterFrame = NULL;
		if (NewObjectIndex >= 0)
		{
			// Remember current object
			BrowseHistory.RemoveAt(CurrentHistoryItem, BrowseHistory.Num() - CurrentHistoryItem);
			BrowseHistory.Add(ObjIndex);
			CurrentHistoryItem = BrowseHistory.Num();
			// Switch to object
			VisualizeObject(NewObjectIndex);
		}
	}

	unguard;
}


void CUmodelApp::GoBack()
{
	// Remember current item
	if (CurrentHistoryItem == BrowseHistory.Num())
		BrowseHistory.Add(ObjIndex);

	if (CurrentHistoryItem > 0)
	{
		TRY {
			VisualizeObject(BrowseHistory[--CurrentHistoryItem]);
		} CATCH {
			UIModals::ShowErrorModal();
		}
	}
}


void CUmodelApp::GoForward()
{
	if (CurrentHistoryItem < BrowseHistory.Num() - 1)
	{
		TRY {
			VisualizeObject(BrowseHistory[++CurrentHistoryItem]);
		} CATCH {
			UIModals::ShowErrorModal();
		}
	}
}


void CUmodelApp::ProcessKey(unsigned key, bool isDown)
{
	guard(CUmodelApp::ProcessKey);

	CApplication::ProcessKey(key, isDown);

	if (!isDown)
	{
		if (Viewer)
			Viewer->ProcessKeyUp(key);
		return;
	}

	switch (key)
	{
	case SPEC_KEY(PAGEUP):
	case SDLK_KP_9:
		TRY {
			CycleModel(-1);
		} CATCH {
			UIModals::ShowErrorModal();
		}
		break;
	case SPEC_KEY(PAGEDOWN):
	case SDLK_KP_3:
		TRY {
			CycleModel(1);
		} CATCH {
			UIModals::ShowErrorModal();
		}
		break;
	case SPEC_KEY(LEFT)|KEY_CTRL:
		TRY {
			CycleModel(-1);
		} CATCH {
			UIModals::ShowErrorModal();
		}
		break;
	case SPEC_KEY(RIGHT)|KEY_CTRL:
		TRY {
			CycleModel(1);
		} CATCH {
			UIModals::ShowErrorModal();
		}
		break;
	case 's'|KEY_CTRL:
		DoScreenshot = 1;
		break;
	case 's'|KEY_ALT:
		DoScreenshot = 2;
		break;
	case SPEC_KEY(LEFT)|KEY_ALT:
		GoBack();
		break;
	case SPEC_KEY(RIGHT)|KEY_ALT:
		GoForward();
		break;
	case 'x'|KEY_CTRL:
#if HAS_UI
		if (Viewer && UISettingsDialog::ShowExportOptions(GSettings))
#else
		if (Viewer)
#endif
		{
			BeginExport();
			Viewer->Export();
			EndExport(true);
		}
		break;
#if HAS_UI
	case 'o':
	case 'o'|KEY_CTRL:
		ShowPackageUI(false);
		break;
	case 'o'|KEY_CTRL|KEY_SHIFT:
	case 'o'|KEY_ALT:
		ShowPackageUI(true);
		break;
	case 'p'|KEY_CTRL:
		ShowOptionsDialog();
		break;
#endif // HAS_UI
	}

	if (Viewer)
	{
		Viewer->ProcessKey(key);
	}

	unguardf("key=%X, down=%d", key, isDown);
}


void CUmodelApp::DrawTexts()
{
#if 0
	DrawTextBottomRight("History: [%d] <- %d", BrowseHistory.Num(), CurrentHistoryItem);
	for (int i = 0; i < BrowseHistory.Num(); i++)
	{
		DrawTextBottomRight("[%d] = %s", i, UObject::GObjObjects[BrowseHistory[i]]->Name);
	}
#endif

	guard(CUmodelApp::DrawTexts);
	CApplication::DrawTexts();
	if (IsHelpVisible)
	{
		DrawKeyHelp("PgUp/PgDn", "cycle model / object");
		DrawKeyHelp("Ctrl+Left/Right", "prev / next model");
#if HAS_UI
		DrawKeyHelp("O",         "open package");
		DrawKeyHelp("Ctrl+O",    "show options");
#endif
		DrawKeyHelp("Ctrl+X",	 "export object");
		DrawKeyHelp("Ctrl+S",    "take screenshot");
		DrawKeyHelp("Alt+Left/Right", "navigate history");
		Viewer->ShowHelp();
		DrawTextLeft("-----\n");		// divider
	}
	Viewer->Draw2D();
	unguard;
}

#if MAX_DEBUG

static void DumpMemory()
{
	appPrintf("Memory: allocated " FORMAT_SIZE("d") " bytes in %d blocks\n", GTotalAllocationSize, GTotalAllocationCount);
	appDumpMemoryAllocations();
}

#endif // MAX_DEBUG

void CUmodelApp::OnInitGL()
{
	guard(CUmodelApp::OnInitGL);
	UIManager::Init(GetWindow());
	unguard;
}

void CUmodelApp::OnShutdownGL()
{
	guard(CUmodelApp::OnShutdownGL);
	UIManager::Shutdown();
	unguard;
}

bool CUmodelApp::FilterEvent(const SDL_Event* evt)
{
	if (!evt) return false;
	return UIManager::ProcessEvent(evt);
}

void CUmodelApp::PostRender2D()
{
	guard(CUmodelApp::PostRender2D);
	TRY {
		UIManager::NewFrame();
		UIManager::Draw(Viewer);
		UIManager::Render();
		UIManager::ProcessDeferredActions();
	} CATCH {
		appPrintf("WARNING: Exception caught in PostRender2D UI loop\n");
	}
	unguard;
}

#if _WIN32
#include "res/resource.h"
#endif

void CUmodelApp::WindowCreated()
{
#if _WIN32
	HWND wnd = GetSDLWindowHandle(GetWindow());
	if (wnd)
	{
		HICON hIcon = LoadIcon(GetModuleHandle(NULL), MAKEINTRESOURCE(IDC_MAIN_ICON));
		if (hIcon)
		{
			SendMessage(wnd, WM_SETICON, (WPARAM)ICON_BIG, (LPARAM)hIcon);
			SendMessage(wnd, WM_SETICON, (WPARAM)ICON_SMALL, (LPARAM)hIcon);
		}
	}
#endif
}

#endif // RENDERING
