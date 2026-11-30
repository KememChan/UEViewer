#ifndef __UMODEL_APP_H__
#define __UMODEL_APP_H__

#include "UmodelSettings.h"

#if RENDERING || HAS_UI

#include "Viewers/ObjectViewer.h"

//!! TODO: verify: perhaps RENDERING=0 would keep some SDL stuff now (too much things has been changed)
class CUmodelApp : public CApplication
{
public:
	CUmodelApp();
	virtual ~CUmodelApp();

	virtual void WindowCreated();
	virtual void OnInitGL() override;
	virtual void OnShutdownGL() override;
	virtual bool FilterEvent(const SDL_Event* evt) override;
	virtual void PreDraw3D(float TimeDelta) override;
	virtual void Draw3D(float TimeDelta) override;
	virtual void DrawTexts() override;
	virtual void PostRender2D() override;
	virtual void BeforeSwap() override;
	virtual void ProcessKey(unsigned key, bool isDown) override;
	virtual CVec3 GetTrackedObjectOrigin() const override;

	// Release all loaded objects from memory, so any package loading or unloading operation
	// will be safe for viewer
	void ReleaseViewerAndObjects();

	bool AppendMesh(UObject* Obj);
	bool AppendPackage(const CGameFileInfo* file);
	void ClearAppendedMeshes();
	static bool Is3DModel(const UObject* Obj);
	static CSkeletalMesh* GetSkelMeshFromObject(UObject* Obj);
	static CStaticMesh* GetStatMeshFromObject(UObject* Obj);

#if RENDERING
	// Create visualizer for object. If 'test' is true, then visualizer will not be created, but
	// possibility of creation will be validated, and result of the function will be 'true' if
	// object can be viewed, or 'false' otherwise.
	bool CreateVisualizer(UObject *Obj, bool test = false);
	// dir = 1 - forward direction for search, dir = -1 - backward.
	// When forceVisualizer is true, dummy visualizer will be created if no supported object found
	bool FindObjectAndCreateVisualizer(int dir, bool forceVisualizer = false, bool newPackage = false);
	// Jump to selected object without checking for view filters.
	void VisualizeObject(int newIndex);
	// Cycle to next/previous model (dir = 1 forward, dir = -1 backward).
	// Searches inside the currently loaded package first, then seamlessly across packages
	// in the active folder tree location respecting current sorting and view filters.
	bool CycleModel(int dir);

	FORCEINLINE bool ObjectSupported(UObject *Obj)
	{
		return CreateVisualizer(Obj, true);
	}
#else // RENDERING
	// pure command line tool
	FORCEINLINE bool ObjectSupported(UObject *Obj)
	{
		return true;
	}
#endif // RENDERING

#if HAS_UI
	bool ShowStartupDialog(CStartupSettings& settings);
	bool ShowPackageUI(bool bAppendMode = false);
	void SetPackage(UnPackage* package);
	void ShowErrorDialog();
	void ShowOptionsDialog();
	#if UNREAL4
	int ShowUE4UnversionedPackageDialog(int verMin, int verMax);
	bool ShowUE4AesKeyDialog(TArray<FString>& Values);
	#endif
#endif // HAS_UI

protected:
	void GoBack();
	void GoForward();

	int			ObjIndex;			// index of the current object in UObject::GObjObjects array
	int			DoScreenshot;

	TArray<int>	BrowseHistory;
	int			CurrentHistoryItem;

public:
	bool		GuiShown;
#if RENDERING
	CObjectViewer *Viewer;			// used from GlWindow callbacks
	bool		ShowMeshes;
	bool		ShowMaterials;
	virtual bool HasTopMenuBar() const override
	{
		return Viewer != NULL;
	}
#endif
};

extern CUmodelApp GApplication;

#endif // RENDERING || HAS_UI

// Main.cpp functions
void InitClassAndExportSystems(int Game);


#endif // __UMODEL_APP_H__
