#ifndef __UI_PACKAGE_BROWSER_H__
#define __UI_PACKAGE_BROWSER_H__

#include "Core.h"
#include "UnCore.h"
#include "Parallel.h"

struct CFolderTreeNode
{
	FString Name;              // Local folder segment (e.g. "Plugins")
	FString FullPath;          // Full folder path (e.g. "/Client/Plugins")
	int FolderIndex;           // Index in GameFolders (-1 if purely intermediate node)
	int DirectPackageCount;    // Packages directly in this folder
	int TotalPackageCount;     // Packages in this folder + all subfolders
	TArray<const CGameFileInfo*> DirectPackages;
	TArray<const CGameFileInfo*> AllSubtreePackages;
	bool bSubtreeCached;
	TArray<CFolderTreeNode*> Children;
	bool bMatchesFilter;       // Search match flag
	bool bHasMatchingChild;    // Descendant match flag for auto-expansion

	CFolderTreeNode(const char* InName = "", const char* InFullPath = "", int InIndex = -1)
	:	Name(InName)
	,	FullPath(InFullPath)
	,	FolderIndex(InIndex)
	,	DirectPackageCount(0)
	,	TotalPackageCount(0)
	,	bSubtreeCached(false)
	,	bMatchesFilter(true)
	,	bHasMatchingChild(false)
	{}

	~CFolderTreeNode()
	{
		for (int i = 0; i < Children.Num(); i++)
			delete Children[i];
	}
};

class UIPackageDialog
{
public:
	typedef TArray<const CGameFileInfo*> PackageList;

	enum EResult
	{
		OPEN,
		APPEND,
		EXPORT,
		CANCEL,
		QUIT,
	};

	UIPackageDialog();
	~UIPackageDialog();

	EResult Show(bool inAppendMode = false);
	void SelectPackage(UnPackage* package);
	void DrawOneFrame(struct SDL_Window* window);

	bool bAppendMode;

	PackageList SelectedPackages;

	void InitPackagesAndFolders();
	void FilterAndSort();

	const PackageList& GetDisplayedPackages() const { return DisplayedPackages; }
	PackageList& GetDisplayedPackages() { return DisplayedPackages; }
	const PackageList& GetAllPackages() const { return AllPackages; }
	CFolderTreeNode* GetSelectedFolderNode() const { return SelectedFolderNode; }
	const FString& GetSelectedFolderPath() const { return SelectedFolderPath; }
	int GetSelectedFolderIndex() const { return SelectedFolderIndex; }
	int GetSortColumn() const { return SortColumn; }
	bool IsSortAscending() const { return bSortAscending; }

	const char* GetSearchFilter() const { return SearchFilter; }
	const char* GetFolderSearchFilter() const { return FolderSearchFilter; }
	bool IsFlatView() const { return bUseFlatView; }
	bool IsIncludeSubfolders() const { return bIncludeSubfolders; }
	const PackageList& GetMultiSelection() const { return MultiSelection; }
	bool IsAppendMode() const { return bAppendMode; }
	bool IsDone() const { return bDone; }

	void AutoSetFilter(const char* text);
	void AutoSetFolderFilter(const char* text);
	bool AutoSelectFolder(const char* path);
	int AutoSelectPackage(const char* spec);
	int AutoAddSelection(const char* spec);
	void AutoClearSelection();
	void AutoSelectAll();
	void AutoSetFlatView(bool value);
	void AutoSetIncludeSubfolders(bool value);
	void AutoSetSort(int column, bool ascending);
	void AutoFinish(EResult result);
	void AutoStartScan(bool force);
	void AutoCancelScan();
	static UIPackageDialog* GetActive();

	CFolderTreeNode* FindFolderNode(const char* fullPath);
	CFolderTreeNode* FindFolderNode(int folderIndex);
	void SelectFolder(const char* fullPath);
	void SetCurrentPackage(const CGameFileInfo* file)
	{
		SelectedPackages.Empty();
		if (file) SelectedPackages.Add(file);
		MultiSelection.Empty();
		if (file) MultiSelection.Add(file);
	}

protected:
	void BuildFolderTree();
	void DrawTreePane();
	void DrawFolderTreeNode(CFolderTreeNode* node);
	void UpdateFolderSearchFilter();
	void GetPackagesForFolder(const char* folderPath, PackageList& outPackages, bool bRecursive = true);
	void SetSort(int column, bool bAscending);
	void DrawTablePane();
	void DrawBottomToolbar();

	EResult ModalResult;
	bool bDone;

	// All game packages and folders
	PackageList AllPackages;
	PackageList DisplayedPackages;
	TArray<FString> Folders;
	CFolderTreeNode* RootFolderNode;

	// Filter state
	char SearchFilter[256];
	char FolderSearchFilter[128];
	bool bUseFlatView;
	bool bIncludeSubfolders;
	int SelectedFolderIndex;
	FString SelectedFolderPath;
	CFolderTreeNode* SelectedFolderNode;

	// Tree layout & interaction
	float TreePaneWidth;
	int ExpandAllTrigger;   // 1 = expand all, -1 = collapse all, 0 = none

	// Sorting
	int SortColumn;
	bool bSortAscending;
	bool bSyncTableSortSpecs;

	// Selection state: set of selected file pointers for fast lookup
	TArray<const CGameFileInfo*> MultiSelection;

	// Context menu target
	const CGameFileInfo* ContextTarget;
	const CFolderTreeNode* ContextFolderTarget;

public:
	friend class CScanWorkerThread;

	// Background Scan State
	//
	// Synchronization: bActive, bForceRescan, Title and PackagesToScan are
	// written on the UI thread before WorkerThread starts and are only read
	// afterwards (thread creation publishes them). Everything the worker
	// updates while it runs (cancellation, progress counters, CurrentFile and
	// the completion flags) is read and written under Mutex; DrawScanModal
	// takes one snapshot per frame. volatile is deliberately NOT used for
	// these fields: it does not synchronize threads, the mutex does.
	struct FScanState
	{
		CMutex Mutex;
		bool bActive;
		bool bCancelled;
		bool bCompleted;
		bool bSuccess;
		int Current;
		int Total;
		char CurrentFile[256];
		char Title[64];
		PackageList PackagesToScan;
		bool bForceRescan;
		class CThread* WorkerThread;

		FScanState()
		: bActive(false)
		, bCancelled(false)
		, bCompleted(false)
		, bSuccess(false)
		, Current(0)
		, Total(0)
		, bForceRescan(false)
		, WorkerThread(NULL)
		{
			CurrentFile[0] = 0;
			Title[0] = 0;
		}
	};

	FScanState ScanState;

	void StartScan(const PackageList& packages, const char* title, bool bForce);
	void DrawScanModal();
};

#endif // __UI_PACKAGE_BROWSER_H__
