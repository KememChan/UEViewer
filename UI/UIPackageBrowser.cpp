#include "UIPackageBrowser.h"
#include "UITheme.h"
#include "UIManager.h"
#include "UIAutomation.h"
#include "UIProgress.h"
#include "UISettings.h"
#include "UIModals.h"
#include "UmodelCommands.h"
#include "Version.h"
#include "UnrealPackage/PackageUtils.h"
#include "FileSystem/GameFileSystem.h"
#include "GlWindow.h"
#include <SDL2/SDL.h>
#include "backends/imgui_impl_sdl2.h"
#include "backends/imgui_impl_opengl2.h"
#include "imgui_internal.h"
#include <GL/gl.h>
#include "UnrealPackage/UnPackage.h"
#include "Parallel.h"

static UIPackageDialog* GActivePackageDialog = NULL;

UIPackageDialog* UIPackageDialog::GetActive()
{
	return GActivePackageDialog;
}

UIPackageDialog::UIPackageDialog()
:	ModalResult(CANCEL)
,	bDone(false)
,	RootFolderNode(NULL)
,	bUseFlatView(false)
,	bIncludeSubfolders(true)
,	SelectedFolderIndex(-1)
,	SelectedFolderNode(NULL)
,	TreePaneWidth(280.0f)
,	ExpandAllTrigger(0)
,	SortColumn(0)
,	bSortAscending(true)
,	bSyncTableSortSpecs(true)
,	ContextTarget(NULL)
,	ContextFolderTarget(NULL)
{
	SearchFilter[0] = '\0';
	FolderSearchFilter[0] = '\0';
}

UIPackageDialog::~UIPackageDialog()
{
	if (ScanState.bActive)
	{
		{
			CMutex::ScopedLock Lock(ScanState.Mutex);
			ScanState.bCancelled = true;
		}
		if (ScanState.WorkerThread)
		{
			ScanState.WorkerThread->Join();
			delete ScanState.WorkerThread;
			ScanState.WorkerThread = NULL;
		}
	}
	if (RootFolderNode)
	{
		delete RootFolderNode;
		RootFolderNode = NULL;
	}
}

void UIPackageDialog::InitPackagesAndFolders()
{
	if (AllPackages.Num() > 0) return;

	UIProgressDialog progress;
	progress.Show("Preparing Package Browser");
	progress.SetDescription("Cataloging game files and packages...");
	progress.Progress("Cataloging game packages...", 0, 4);

	// Enumerate all packages
	int numPackages = 0;
	appEnumGameFiles<int&>(
		[](const CGameFileInfo* file, int& param) -> bool
		{
			param++;
			return true;
		}, numPackages);

	AllPackages.Empty(numPackages);
	appEnumGameFiles<PackageList>(
		[](const CGameFileInfo* file, PackageList& param) -> bool
		{
			param.Add(file);
			return true;
		}, AllPackages);

	progress.Progress("Sorting package index...", 1, 4);

	// Pre-sort AllPackages once by CleanFilename to eliminate per-folder sorting lag
	AllPackages.Sort([](const CGameFileInfo* const& a, const CGameFileInfo* const& b) -> int
	{
		return stricmp(a->GetCleanFilename(), b->GetCleanFilename());
	});

	progress.Progress("Sorting folder hierarchy...", 2, 4);

	// Enumerate folders
	Folders.Empty(512);
	appEnumGameFolders<TArray<FString> >(
		[](const FString& Folder, int NumFiles, TArray<FString>& OutFolders) -> bool
		{
			OutFolders.Add(Folder);
			return true;
		}, Folders);

	// Sort folders alphabetically
	Folders.Sort([](const FString& A, const FString& B) -> int
	{
		return stricmp(*A, *B);
	});

	progress.Progress("Building folder tree...", 3, 4);

	// Build full hierarchical folder tree
	BuildFolderTree();

	// Automatically load cached package content scan metrics if available.
	// A truncated/corrupt cache must not prevent the browser from opening.
	TRY {
		if (LoadPackageScanCache())
		{
			UITheme::PushToast("Restored cached package metrics", UITheme::TOAST_INFO);
		}
	} CATCH {
		appPrintf("WARNING: ignoring invalid package scan cache\n");
		GError.Reset();
	}

	// Select root by default (shows all packages)
	SelectedFolderNode = RootFolderNode;
	SelectedFolderIndex = -1;
	SelectedFolderPath = "";

	progress.Progress("Applying view filters...", 4, 4);
	FilterAndSort();

	progress.CloseDialog();
}

void UIPackageDialog::BuildFolderTree()
{
	if (RootFolderNode)
	{
		delete RootFolderNode;
		RootFolderNode = NULL;
	}

	RootFolderNode = new CFolderTreeNode("All Packages", "", -1);

	int maxFolderCount = appGetGameFolderCount();
	TArray<CFolderTreeNode*> FolderIndexToNode;
	FolderIndexToNode.AddZeroed(maxFolderCount + 1);

	// Insert each folder from Folders into the tree hierarchy
	for (int i = 0; i < Folders.Num(); i++)
	{
		const FString& folderPath = Folders[i];
		const char* p = *folderPath;
		if (!p || p[0] == '\0') continue;

		while (*p == '/' || *p == '\\') p++;
		if (!*p) continue;

		char pathBuf[MAX_PACKAGE_PATH];
		appStrncpyz(pathBuf, p, sizeof(pathBuf));

		CFolderTreeNode* currNode = RootFolderNode;
		FString accumulatedPath = "";

		char* segment = strtok(pathBuf, "/\\");
		while (segment)
		{
			if (accumulatedPath.IsEmpty())
			{
				accumulatedPath = segment;
			}
			else
			{
				accumulatedPath += "/";
				accumulatedPath += segment;
			}

			CFolderTreeNode* childNode = NULL;
			for (int c = 0; c < currNode->Children.Num(); c++)
			{
				if (!stricmp(*currNode->Children[c]->Name, segment))
				{
					childNode = currNode->Children[c];
					break;
				}
			}

			if (!childNode)
			{
				int folderIdx = appGetGameFolderIndex(*accumulatedPath);
				if (folderIdx < 0)
				{
					FString slashPath = "/";
					slashPath += accumulatedPath;
					folderIdx = appGetGameFolderIndex(*slashPath);
				}
				childNode = new CFolderTreeNode(segment, *accumulatedPath, folderIdx);
				currNode->Children.Add(childNode);

				if (folderIdx >= 0 && folderIdx < FolderIndexToNode.Num())
				{
					FolderIndexToNode[folderIdx] = childNode;
				}
			}

			currNode = childNode;
			segment = strtok(NULL, "/\\");
		}
	}

	// O(1) package assignment to corresponding tree nodes via FolderIndex
	for (int i = 0; i < AllPackages.Num(); i++)
	{
		const CGameFileInfo* file = AllPackages[i];
		int idx = file->FolderIndex;
		CFolderTreeNode* target = (idx >= 0 && idx < FolderIndexToNode.Num()) ? FolderIndexToNode[idx] : NULL;
		if (!target) target = RootFolderNode;

		target->DirectPackages.Add(file);
		target->DirectPackageCount++;
	}

	// Recursive helper struct to compute counts and sort children
	struct FTreeHelper
	{
		static int Compute(CFolderTreeNode* node)
		{
			int total = node->DirectPackageCount;
			for (int i = 0; i < node->Children.Num(); i++)
			{
				total += Compute(node->Children[i]);
			}
			node->TotalPackageCount = total;

			auto sortCmp = [](CFolderTreeNode* const& a, CFolderTreeNode* const& b) -> int
			{
				return stricmp(*a->Name, *b->Name);
			};
			node->Children.Sort(sortCmp);

			return total;
		}
	};

	FTreeHelper::Compute(RootFolderNode);
	RootFolderNode->TotalPackageCount = AllPackages.Num();
}

void UIPackageDialog::UpdateFolderSearchFilter()
{
	if (!RootFolderNode) return;

	bool bHasFilter = (FolderSearchFilter[0] != '\0');

	struct FSearchHelper
	{
		static bool FilterNode(CFolderTreeNode* node, const char* filter, bool bHasFilter)
		{
			bool selfMatch = false;
			if (!bHasFilter)
			{
				selfMatch = true;
			}
			else
			{
				if (appStristr(*node->Name, filter) != NULL ||
				    appStristr(*node->FullPath, filter) != NULL)
				{
					selfMatch = true;
				}
			}
			node->bMatchesFilter = selfMatch;

			bool childMatch = false;
			for (int i = 0; i < node->Children.Num(); i++)
			{
				if (FilterNode(node->Children[i], filter, bHasFilter))
				{
					childMatch = true;
				}
			}
			node->bHasMatchingChild = childMatch;

			return selfMatch || childMatch;
		}
	};

	FSearchHelper::FilterNode(RootFolderNode, FolderSearchFilter, bHasFilter);
}

void UIPackageDialog::GetPackagesForFolder(const char* folderPath, PackageList& outPackages, bool bRecursive)
{
	outPackages.Empty(AllPackages.Num());
	if (!folderPath || folderPath[0] == '\0')
	{
		for (int i = 0; i < AllPackages.Num(); i++)
			outPackages.Add(AllPackages[i]);
		return;
	}

	const char* pFolder = folderPath;
	while (*pFolder == '/' || *pFolder == '\\') pFolder++;
	int folderLen = strlen(pFolder);

	for (int i = 0; i < AllPackages.Num(); i++)
	{
		const CGameFileInfo* file = AllPackages[i];
		const FString& path = file->GetPath();
		const char* pPath = *path;
		while (*pPath == '/' || *pPath == '\\') pPath++;

		if (bRecursive)
		{
			if (strnicmp(pPath, pFolder, folderLen) == 0)
			{
				if (pPath[folderLen] == '\0' || pPath[folderLen] == '/' || pPath[folderLen] == '\\')
				{
					outPackages.Add(file);
				}
			}
		}
		else
		{
			if (stricmp(pPath, pFolder) == 0)
			{
				outPackages.Add(file);
			}
		}
	}
}

void UIPackageDialog::FilterAndSort()
{
	DisplayedPackages.Empty(AllPackages.Num());

	// Parse search keywords
	TArray<FString> keywords;
	if (SearchFilter[0] != '\0')
	{
		char temp[256];
		appStrncpyz(temp, SearchFilter, sizeof(temp));
		char* tok = strtok(temp, " ");
		while (tok)
		{
			if (tok[0] != '\0')
				keywords.Add(tok);
			tok = strtok(NULL, " ");
		}
	}

	// 1. Collect candidate packages based on selected folder
	struct FPackageCollector
	{
		static void CollectRecursive(CFolderTreeNode* node, PackageList& outList)
		{
			int srcNum = node->DirectPackages.Num();
			if (srcNum > 0)
			{
				int destIdx = outList.AddUninitialized(srcNum);
				memcpy(outList.GetData() + destIdx, node->DirectPackages.GetData(), srcNum * sizeof(const CGameFileInfo*));
			}
			for (int i = 0; i < node->Children.Num(); i++)
				CollectRecursive(node->Children[i], outList);
		}
	};

	const PackageList* pCandidates = NULL;

	if (!bUseFlatView && SelectedFolderNode && SelectedFolderNode != RootFolderNode)
	{
		if (bIncludeSubfolders)
		{
			if (!SelectedFolderNode->bSubtreeCached)
			{
				SelectedFolderNode->AllSubtreePackages.Empty(SelectedFolderNode->TotalPackageCount + 32);
				FPackageCollector::CollectRecursive(SelectedFolderNode, SelectedFolderNode->AllSubtreePackages);
				SelectedFolderNode->bSubtreeCached = true;
			}
			pCandidates = &SelectedFolderNode->AllSubtreePackages;
		}
		else
		{
			pCandidates = &SelectedFolderNode->DirectPackages;
		}
	}
	else
	{
		pCandidates = &AllPackages;
	}

	const PackageList& candidates = *pCandidates;

	// 2. Filter keywords
	if (keywords.Num() > 0)
	{
		for (int i = 0; i < candidates.Num(); i++)
		{
			const CGameFileInfo* file = candidates[i];
			const char* matchText = bUseFlatView ? NULL : file->GetCleanFilename();
			FStaticString<MAX_PACKAGE_PATH> relName;
			if (bUseFlatView)
			{
				file->GetRelativeName(relName);
				matchText = *relName;
			}

			bool bMatchAll = true;
			for (int k = 0; k < keywords.Num(); k++)
			{
				if (!appStristr(matchText, *keywords[k]))
				{
					bMatchAll = false;
					break;
				}
			}
			if (bMatchAll)
			{
				DisplayedPackages.Add(file);
			}
		}
	}
	else
	{
		int n = candidates.Num();
		DisplayedPackages.Empty(n);
		if (n > 0)
		{
			int destIdx = DisplayedPackages.AddUninitialized(n);
			memcpy(DisplayedPackages.GetData() + destIdx, candidates.GetData(), n * sizeof(const CGameFileInfo*));
		}
	}

	// 3. Sort DisplayedPackages
	static int s_SortColumn = 0;
	static bool s_bSortAscending = true;
	static bool s_bUseFlatView = false;
	s_SortColumn = SortColumn;
	s_bSortAscending = bSortAscending;
	s_bUseFlatView = bUseFlatView;

	auto cmpFunc = [](const CGameFileInfo* const& a, const CGameFileInfo* const& b) -> int
	{
		int cmp = 0;
		switch (s_SortColumn)
		{
		case 0: // Name
			{
				if (s_bUseFlatView)
				{
					cmp = CGameFileInfo::CompareNames(*a, *b);
				}
				else
				{
					cmp = stricmp(a->GetCleanFilename(), b->GetCleanFilename());
				}
			}
			break;
		case 1: // Skel
			cmp = (int)a->NumSkeletalMeshes - (int)b->NumSkeletalMeshes;
			break;
		case 2: // Stat
			cmp = (int)a->NumStaticMeshes - (int)b->NumStaticMeshes;
			break;
		case 3: // Anim
			cmp = (int)a->NumAnimations - (int)b->NumAnimations;
			break;
		case 4: // Tex
			cmp = (int)a->NumTextures - (int)b->NumTextures;
			break;
		case 5: // Size
			{
				int64 sizeA = (int64)a->SizeInKb + a->ExtraSizeInKb;
				int64 sizeB = (int64)b->SizeInKb + b->ExtraSizeInKb;
				if (sizeA > sizeB) cmp = 1;
				else if (sizeA < sizeB) cmp = -1;
				else cmp = 0;
			}
			break;
		}

		if (cmp == 0)
		{
			// Stable tie-breaker: always sort alphabetically by name ascending
			if (s_bUseFlatView)
				return CGameFileInfo::CompareNames(*a, *b);
			else
				return stricmp(a->GetCleanFilename(), b->GetCleanFilename());
		}

		return s_bSortAscending ? cmp : -cmp;
	};

	DisplayedPackages.Sort(cmpFunc);
}

void UIPackageDialog::SetSort(int column, bool bAscending)
{
	SortColumn = column;
	bSortAscending = bAscending;
	bSyncTableSortSpecs = true;

	// If sorting by mesh/texture counts and packages in current view have not been scanned, auto-scan
	if (column >= 1 && column <= 4)
	{
		bool bAnyUnscanned = false;
		for (int i = 0; i < DisplayedPackages.Num(); i++)
		{
			if (!DisplayedPackages[i]->IsPackageScanned)
			{
				bAnyUnscanned = true;
				break;
			}
		}
		if (bAnyUnscanned && !ScanState.bActive)
		{
			StartScan(DisplayedPackages, "Scanning Packages for Meshes...", false);
			return; // StartScan will call FilterAndSort when complete!
		}
	}

	FilterAndSort();
}

CFolderTreeNode* UIPackageDialog::FindFolderNode(const char* path)
{
	if (!RootFolderNode || !path) return NULL;
	if (!path[0] || !strcmp(path, "/") || !strcmp(path, "\\")) return RootFolderNode;

	const char* pTarget = path;
	while (*pTarget == '/' || *pTarget == '\\') pTarget++;
	FStaticString<MAX_PACKAGE_PATH> normTarget(pTarget);
	while (normTarget.Len() > 0 && (normTarget[normTarget.Len() - 1] == '/' || normTarget[normTarget.Len() - 1] == '\\'))
	{
		normTarget.RemoveAt(normTarget.Len() - 1);
	}

	struct FFindHelper
	{
		static CFolderTreeNode* Find(CFolderTreeNode* node, const char* target)
		{
			const char* pNode = *node->FullPath;
			while (*pNode == '/' || *pNode == '\\') pNode++;
			FStaticString<MAX_PACKAGE_PATH> normNode(pNode);
			while (normNode.Len() > 0 && (normNode[normNode.Len() - 1] == '/' || normNode[normNode.Len() - 1] == '\\'))
			{
				normNode.RemoveAt(normNode.Len() - 1);
			}

			if (!stricmp(*normNode, target))
				return node;

			for (int i = 0; i < node->Children.Num(); i++)
			{
				CFolderTreeNode* found = Find(node->Children[i], target);
				if (found) return found;
			}
			return NULL;
		}
	};

	return FFindHelper::Find(RootFolderNode, *normTarget);
}

CFolderTreeNode* UIPackageDialog::FindFolderNode(int folderIndex)
{
	if (!RootFolderNode || folderIndex < 0) return NULL;

	struct FFindHelper
	{
		static CFolderTreeNode* Find(CFolderTreeNode* node, int idx)
		{
			if (node->FolderIndex == idx)
				return node;
			for (int i = 0; i < node->Children.Num(); i++)
			{
				CFolderTreeNode* found = Find(node->Children[i], idx);
				if (found) return found;
			}
			return NULL;
		}
	};

	return FFindHelper::Find(RootFolderNode, folderIndex);
}

void UIPackageDialog::SelectFolder(const char* path)
{
	InitPackagesAndFolders();
	CFolderTreeNode* node = FindFolderNode(path);
	if (node)
	{
		SelectedFolderNode = node;
		SelectedFolderPath = node->FullPath;
		SelectedFolderIndex = node->FolderIndex;
	}
	else
	{
		SelectedFolderNode = RootFolderNode;
		SelectedFolderPath = "";
		SelectedFolderIndex = -1;
	}
	FilterAndSort();
}

void UIPackageDialog::SelectPackage(UnPackage* package)
{
	if (!package || !package->FileInfo) return;
	InitPackagesAndFolders();
	MultiSelection.Empty();
	MultiSelection.Add(package->FileInfo);

	// Also select its directory
	SelectedFolderIndex = package->FileInfo->FolderIndex;
	SelectedFolderPath = package->FileInfo->GetPath();
	CFolderTreeNode* foundNode = FindFolderNode(*SelectedFolderPath);
	if (!foundNode && SelectedFolderIndex >= 0)
		foundNode = FindFolderNode(SelectedFolderIndex);
	SelectedFolderNode = foundNode ? foundNode : RootFolderNode;
	FilterAndSort();
}

static bool AutoPackageMatches(const CGameFileInfo* file, const char* spec, bool exact)
{
	if (!file || !spec || !spec[0]) return false;
	FString rel, clean;
	file->GetRelativeName(rel);
	file->GetCleanName(clean);
	const char* relStr = *rel;
	const char* cleanStr = *clean;
	const char* last = NULL;
	for (const char* s = relStr; *s; s++)
	{
		if (*s == '/' || *s == '\\') last = s;
	}
	const char* base = last ? last + 1 : relStr;
	auto match = [&](const char* s) -> bool
	{
		if (!s || !*s) return false;
		return exact ? (stricmp(s, spec) == 0) : (appStristr(s, spec) != NULL);
	};
	return match(relStr) || match(cleanStr) || match(base);
}

void UIPackageDialog::AutoSetFilter(const char* text)
{
	appStrncpyz(SearchFilter, text ? text : "", sizeof(SearchFilter));
	FilterAndSort();
}

void UIPackageDialog::AutoSetFolderFilter(const char* text)
{
	appStrncpyz(FolderSearchFilter, text ? text : "", sizeof(FolderSearchFilter));
	UpdateFolderSearchFilter();
}

bool UIPackageDialog::AutoSelectFolder(const char* path)
{
	if (!RootFolderNode) return false;
	CFolderTreeNode* node = FindFolderNode(path ? path : "");
	if (!node) return false;
	SelectedFolderNode = node;
	SelectedFolderPath = node->FullPath;
	SelectedFolderIndex = node->FolderIndex;
	FilterAndSort();
	return true;
}

int UIPackageDialog::AutoSelectPackage(const char* spec)
{
	if (!spec || !spec[0]) return -1;
	const CGameFileInfo* found = NULL;
	for (int i = 0; i < DisplayedPackages.Num() && !found; i++)
		if (AutoPackageMatches(DisplayedPackages[i], spec, true)) found = DisplayedPackages[i];
	for (int i = 0; i < AllPackages.Num() && !found; i++)
		if (AutoPackageMatches(AllPackages[i], spec, true)) found = AllPackages[i];
	for (int i = 0; i < DisplayedPackages.Num() && !found; i++)
		if (AutoPackageMatches(DisplayedPackages[i], spec, false)) found = DisplayedPackages[i];
	for (int i = 0; i < AllPackages.Num() && !found; i++)
		if (AutoPackageMatches(AllPackages[i], spec, false)) found = AllPackages[i];
	if (!found) return -1;
	MultiSelection.Empty();
	MultiSelection.Add(found);
	return AllPackages.FindItem(found);
}

int UIPackageDialog::AutoAddSelection(const char* spec)
{
	if (!spec || !spec[0]) return -1;
	const CGameFileInfo* found = NULL;
	for (int i = 0; i < DisplayedPackages.Num() && !found; i++)
		if (AutoPackageMatches(DisplayedPackages[i], spec, true)) found = DisplayedPackages[i];
	for (int i = 0; i < AllPackages.Num() && !found; i++)
		if (AutoPackageMatches(AllPackages[i], spec, true)) found = AllPackages[i];
	for (int i = 0; i < DisplayedPackages.Num() && !found; i++)
		if (AutoPackageMatches(DisplayedPackages[i], spec, false)) found = DisplayedPackages[i];
	for (int i = 0; i < AllPackages.Num() && !found; i++)
		if (AutoPackageMatches(AllPackages[i], spec, false)) found = AllPackages[i];
	if (!found) return -1;
	if (MultiSelection.FindItem(found) < 0) MultiSelection.Add(found);
	return AllPackages.FindItem(found);
}

void UIPackageDialog::AutoClearSelection()
{
	MultiSelection.Empty();
}

void UIPackageDialog::AutoSelectAll()
{
	MultiSelection.Empty(DisplayedPackages.Num());
	for (int i = 0; i < DisplayedPackages.Num(); i++)
		MultiSelection.Add(DisplayedPackages[i]);
}

void UIPackageDialog::AutoSetFlatView(bool value)
{
	bUseFlatView = value;
	FilterAndSort();
}

void UIPackageDialog::AutoSetIncludeSubfolders(bool value)
{
	bIncludeSubfolders = value;
	FilterAndSort();
}

void UIPackageDialog::AutoSetSort(int column, bool ascending)
{
	if (column < 0) column = 0;
	if (column > 5) column = 5;
	SetSort(column, ascending);
}

void UIPackageDialog::AutoFinish(EResult result)
{
	ModalResult = result;
	bDone = true;
}

void UIPackageDialog::AutoStartScan(bool force)
{
	if (ScanState.bActive) return;
	PackageList list;
	if (MultiSelection.Num() > 0)
	{
		for (int i = 0; i < MultiSelection.Num(); i++) list.Add(MultiSelection[i]);
	}
	else
	{
		for (int i = 0; i < AllPackages.Num(); i++) list.Add(AllPackages[i]);
	}
	if (list.Num() > 0)
	{
		StartScan(list, force ? "Rescanning Package Content" : "Scanning Package Content", force);
	}
}

void UIPackageDialog::AutoCancelScan()
{
	CMutex::ScopedLock Lock(ScanState.Mutex);
	ScanState.bCancelled = true;
}

UIPackageDialog::EResult UIPackageDialog::Show(bool inAppendMode)
{
	bAppendMode = inAppendMode;
	SDL_Window* window = SDL_GL_GetCurrentWindow();
	if (!window) return CANCEL;

	InitPackagesAndFolders();

	UIAutomation::ScreenScope automationScreen("package_browser");
	GActivePackageDialog = this;

	ModalResult = CANCEL;
	bDone = false;

	struct FPackageModalContext
	{
		UIPackageDialog* Dialog;
		SDL_Window* Window;
	};
	FPackageModalContext modalCtx = { this, window };

	SetActiveModalRedraw([](void* data) {
		FPackageModalContext* c = static_cast<FPackageModalContext*>(data);
		if (c && c->Dialog)
		{
			c->Dialog->DrawOneFrame(c->Window);
		}
	}, &modalCtx);

	while (!bDone)
	{
		UIAutomation::Pump();
		SDL_Event evt;
		if (SDL_WaitEventTimeout(&evt, 16))
		{
			do
			{
				UIAutomation::OnRealInputEvent(&evt);
				ImGui_ImplSDL2_ProcessEvent(&evt);
				if (evt.type == SDL_QUIT)
				{
					ModalResult = QUIT;
					bDone = true;
					break;
				}
				else if (evt.type == SDL_KEYDOWN && evt.key.keysym.sym == SDLK_ESCAPE)
				{
					if (ScanState.bActive)
					{
						CMutex::ScopedLock Lock(ScanState.Mutex);
						ScanState.bCancelled = true;
					}
					else
					{
						ModalResult = CANCEL;
						bDone = true;
						break;
					}
				}
				else if (evt.type == SDL_WINDOWEVENT &&
				        (evt.window.event == SDL_WINDOWEVENT_RESIZED || evt.window.event == SDL_WINDOWEVENT_SIZE_CHANGED))
				{
					::ResizeWindow(evt.window.data1, evt.window.data2);
				}
			} while (SDL_PollEvent(&evt));
		}

		if (bDone) break;

		TRY {
			DrawOneFrame(window);
		} CATCH {
			UIModals::ShowErrorModal();
			GError.Reset();
		}
	}

	if (ScanState.bActive)
	{
		{
			CMutex::ScopedLock Lock(ScanState.Mutex);
			ScanState.bCancelled = true;
		}
		if (ScanState.WorkerThread)
		{
			ScanState.WorkerThread->Join();
			delete ScanState.WorkerThread;
			ScanState.WorkerThread = NULL;
		}
		ScanState.bActive = false;
	}

	SetActiveModalRedraw(NULL, NULL);

	// Clean the screen completely before exiting to prevent stale package browser pixels in 3D viewer
	int finalW, finalH;
	SDL_GetWindowSize(window, &finalW, &finalH);
	::ResizeWindow(finalW, finalH);
	glViewport(0, 0, finalW, finalH);
	glDisable(GL_SCISSOR_TEST);
	glClearColor(0.05f, 0.05f, 0.05f, 1.0f);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
	UIAutomation::OnFrameRendered();
	SDL_GL_SwapWindow(window);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
	UIAutomation::OnFrameRendered();
	SDL_GL_SwapWindow(window);

	// Transfer multi-selection to SelectedPackages
	SelectedPackages.Empty();
	for (int i = 0; i < MultiSelection.Num(); i++)
	{
		SelectedPackages.Add(MultiSelection[i]);
	}

	GActivePackageDialog = NULL;
	return ModalResult;
}

void UIPackageDialog::DrawOneFrame(SDL_Window* window)
{
	ImGuiContext* g = ImGui::GetCurrentContext();
	if (!g || g->WithinFrameScope) return;

	UIManager::BeginFrame();

	ImGuiIO& io = ImGui::GetIO();
	ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
	ImGui::SetNextWindowSize(io.DisplaySize, ImGuiCond_Always);

	ImGuiWindowFlags windowFlags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize |
	                               ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar |
	                               ImGuiWindowFlags_NoBringToFrontOnFocus;

	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 6.0f));

	if (ImGui::Begin("##PackageBrowserWindow", NULL, windowFlags))
	{
		char titleBarText[128];
		if (bAppendMode)
			snprintf(titleBarText, sizeof(titleBarText), "UE Viewer - Append to Scene (%d packages)", AllPackages.Num());
		else
			snprintf(titleBarText, sizeof(titleBarText), "UE Viewer - Package Browser (%d packages)", AllPackages.Num());
		SDL_SetWindowTitle(window, titleBarText);

		// Subheader / Top Toolbar
		ImGui::TextColored(UITheme::Colors::PrimaryHover, bAppendMode ? "Append to Scene" : "Package Browser");
		ImGui::SameLine();
		char countBadge[64];
		snprintf(countBadge, sizeof(countBadge), "%d / %d Packages", DisplayedPackages.Num(), AllPackages.Num());
		UITheme::DrawBadge(countBadge, UITheme::Colors::Primary);

		ImGui::SameLine(0, 16.0f);
		if (ImGui::Checkbox("Flat View", &bUseFlatView))
		{
			FilterAndSort();
		}

		ImGui::SameLine(0, 16.0f);
		if (ImGui::Checkbox("Include Subfolders", &bIncludeSubfolders))
		{
			FilterAndSort();
		}

		// Quick Sort Pills
		ImGui::SameLine(0, 16.0f);
		ImGui::AlignTextToFramePadding();
		ImGui::TextColored(UITheme::Colors::TextMuted, "Sort:");
		ImGui::SameLine(0, 6.0f);

		// Name sort button
		bool bNameActive = (SortColumn == 0);
		if (bNameActive) ImGui::PushStyleColor(ImGuiCol_Button, UITheme::Colors::Primary);
		char nameBtn[32];
		snprintf(nameBtn, sizeof(nameBtn), "Name %s", bNameActive ? (bSortAscending ? "^" : "v") : "");
		if (ImGui::SmallButton(bNameActive ? nameBtn : "Name"))
		{
			SetSort(0, bNameActive ? !bSortAscending : true);
		}
		if (ImGui::IsItemHovered()) ImGui::SetTooltip("Sort by Package Name");
		if (bNameActive) ImGui::PopStyleColor();

		ImGui::SameLine(0, 4.0f);
		// Skel sort button (defaults to descending)
		bool bSkelActive = (SortColumn == 1);
		if (bSkelActive) ImGui::PushStyleColor(ImGuiCol_Button, UITheme::Colors::Primary);
		char skelBtn[32];
		snprintf(skelBtn, sizeof(skelBtn), "Skel %s", bSkelActive ? (bSortAscending ? "^" : "v") : "");
		if (ImGui::SmallButton(bSkelActive ? skelBtn : "Skel"))
		{
			SetSort(1, bSkelActive ? !bSortAscending : false);
		}
		if (ImGui::IsItemHovered()) ImGui::SetTooltip("Sort by Skeletal Mesh count (scans packages if needed)");
		if (bSkelActive) ImGui::PopStyleColor();

		ImGui::SameLine(0, 4.0f);
		// Size sort button (defaults to descending)
		bool bSizeActive = (SortColumn == 5);
		if (bSizeActive) ImGui::PushStyleColor(ImGuiCol_Button, UITheme::Colors::Primary);
		char sizeBtn[32];
		snprintf(sizeBtn, sizeof(sizeBtn), "Size %s", bSizeActive ? (bSortAscending ? "^" : "v") : "");
		if (ImGui::SmallButton(bSizeActive ? sizeBtn : "Size"))
		{
			SetSort(5, bSizeActive ? !bSortAscending : false);
		}
		if (ImGui::IsItemHovered()) ImGui::SetTooltip("Sort by File Size");
		if (bSizeActive) ImGui::PopStyleColor();

		ImGui::SameLine();
		float searchWidth = 260.0f;
		float desiredSearchX = ImGui::GetWindowWidth() - searchWidth - 10.0f;
		if (desiredSearchX > ImGui::GetCursorPosX() + 10.0f)
		{
			ImGui::SetCursorPosX(desiredSearchX);
		}
		if (UITheme::DrawSearchBar("##pkgFilter", SearchFilter, sizeof(SearchFilter), "Filter packages..."))
		{
			FilterAndSort();
		}

		ImGui::Separator();

		// Main Content Splitter (Left: Folders, Right: Table)
		float availableHeight = ImGui::GetContentRegionAvail().y - 42.0f;

		if (!bUseFlatView)
		{
			ImGui::BeginChild("##FolderTreePane", ImVec2(TreePaneWidth, availableHeight), true);
			DrawTreePane();
			ImGui::EndChild();

			ImGui::SameLine();

			// Draggable vertical splitter
			ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.22f, 0.28f, 0.5f));
			ImGui::PushStyleColor(ImGuiCol_ButtonHovered, UITheme::Colors::PrimaryHover);
			ImGui::PushStyleColor(ImGuiCol_ButtonActive, UITheme::Colors::Primary);
			ImGui::Button("##vsplitter", ImVec2(5.0f, availableHeight));
			if (ImGui::IsItemActive())
			{
				TreePaneWidth += ImGui::GetIO().MouseDelta.x;
				if (TreePaneWidth < 160.0f) TreePaneWidth = 160.0f;
				if (TreePaneWidth > io.DisplaySize.x - 300.0f) TreePaneWidth = io.DisplaySize.x - 300.0f;
			}
			if (ImGui::IsItemHovered())
			{
				ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
			}
			ImGui::PopStyleColor(3);

			ImGui::SameLine();
		}

		ImGui::BeginChild("##PackageTablePane", ImVec2(0, availableHeight), true);
		DrawTablePane();
		ImGui::EndChild();

		// Bottom Toolbar
		DrawBottomToolbar();

		// Render background scan modal if active (must be within window scope)
		DrawScanModal();

		ImGui::End();
	}
	ImGui::PopStyleVar(3);

	UIModals::RenderActiveModals();
	UITheme::RenderToasts();

	ImGui::Render();

	int w, h;
	SDL_GetWindowSize(window, &w, &h);
	glDisable(GL_SCISSOR_TEST);
	glViewport(0, 0, w, h);
	glClearColor(0.08f, 0.09f, 0.11f, 1.0f);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

	ImGui_ImplOpenGL2_RenderDrawData(ImGui::GetDrawData());
	UIAutomation::OnFrameRendered();
	SDL_GL_SwapWindow(window);

	if (GCurrentApp)
	{
		GCurrentApp->ProcessDeferredWindowActions();
	}
}

void UIPackageDialog::DrawFolderTreeNode(CFolderTreeNode* node)
{
	if (!node) return;

	// Check search filter visibility
	if (FolderSearchFilter[0] != '\0')
	{
		if (!node->bMatchesFilter && !node->bHasMatchingChild)
			return;
	}

	bool bIsSelected = false;
	if (SelectedFolderPath.IsEmpty())
	{
		bIsSelected = (node == RootFolderNode);
	}
	else
	{
		bIsSelected = (stricmp(*SelectedFolderPath, *node->FullPath) == 0);
	}

	ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick | ImGuiTreeNodeFlags_SpanAvailWidth;
	if (bIsSelected)
		flags |= ImGuiTreeNodeFlags_Selected;

	if (node->Children.Num() == 0)
		flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_Bullet;

	// Auto-expand triggers
	if (FolderSearchFilter[0] != '\0' && node->bHasMatchingChild)
	{
		ImGui::SetNextItemOpen(true, ImGuiCond_Always);
	}
	else if (ExpandAllTrigger == 1)
	{
		ImGui::SetNextItemOpen(true, ImGuiCond_Always);
	}
	else if (ExpandAllTrigger == -1)
	{
		if (node != RootFolderNode)
			ImGui::SetNextItemOpen(false, ImGuiCond_Always);
	}
	else if (node == RootFolderNode)
	{
		ImGui::SetNextItemOpen(true, ImGuiCond_Once);
	}

	// Format label with clean folder name and package counts (no [D]/[F] prefixes)
	char nodeLabel[MAX_PACKAGE_PATH + 64];
	int displayCount = bIncludeSubfolders ? node->TotalPackageCount : node->DirectPackageCount;

	if (node == RootFolderNode)
	{
		snprintf(nodeLabel, sizeof(nodeLabel), "All Folders (%d)###tree_root", AllPackages.Num());
	}
	else if (displayCount > 0)
	{
		snprintf(nodeLabel, sizeof(nodeLabel), "%s (%d)###node_%s", *node->Name, displayCount, *node->FullPath);
	}
	else
	{
		snprintf(nodeLabel, sizeof(nodeLabel), "%s###node_%s", *node->Name, *node->FullPath);
	}

	bool bNodeOpen = ImGui::TreeNodeEx(nodeLabel, flags);

	// Double-click folder item label to toggle expand / collapse
	if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0) && node->Children.Num() > 0)
	{
		ImGuiID id = ImGui::GetID(nodeLabel);
		ImGuiStorage* storage = ImGui::GetStateStorage();
		storage->SetInt(id, bNodeOpen ? 0 : 1);
	}

	// Handle selection click (when clicking node item itself, not toggling arrow)
	if (ImGui::IsItemClicked(0) && !ImGui::IsItemToggledOpen())
	{
		if (SelectedFolderNode != node)
		{
			SelectedFolderNode = node;
			if (node == RootFolderNode)
			{
				SelectedFolderPath = "";
				SelectedFolderIndex = -1;
			}
			else
			{
				SelectedFolderPath = node->FullPath;
				SelectedFolderIndex = node->FolderIndex;
			}
			FilterAndSort();
		}
	}

	// Right-click context popup on folder node
	if (ImGui::BeginPopupContextItem())
	{
		ContextFolderTarget = node;

		ImGui::TextColored(UITheme::Colors::PrimaryHover, "%s", node->FullPath.IsEmpty() ? "All Folders" : *node->FullPath);
		ImGui::Separator();

		if (ImGui::MenuItem("View (Include Subfolders)", NULL, bIncludeSubfolders))
		{
			bIncludeSubfolders = true;
			SelectedFolderNode = node;
			if (node == RootFolderNode)
			{
				SelectedFolderPath = "";
				SelectedFolderIndex = -1;
			}
			else
			{
				SelectedFolderPath = node->FullPath;
				SelectedFolderIndex = node->FolderIndex;
			}
			FilterAndSort();
		}

		if (ImGui::MenuItem("View (Direct Only)", NULL, !bIncludeSubfolders))
		{
			bIncludeSubfolders = false;
			SelectedFolderNode = node;
			if (node == RootFolderNode)
			{
				SelectedFolderPath = "";
				SelectedFolderIndex = -1;
			}
			else
			{
				SelectedFolderPath = node->FullPath;
				SelectedFolderIndex = node->FolderIndex;
			}
			FilterAndSort();
		}

		if (!node->FullPath.IsEmpty())
		{
			ImGui::Separator();
			if (ImGui::MenuItem("Copy Folder Path"))
			{
				appCopyTextToClipboard(*node->FullPath);
				UITheme::PushToast("Folder path copied to clipboard", UITheme::TOAST_INFO);
			}
		}

		ImGui::Separator();
		ImGui::BeginDisabled(ScanState.bActive);

		if (ImGui::MenuItem("Scan Folder Content"))
		{
			PackageList folderPackages;
			GetPackagesForFolder(node->FullPath.IsEmpty() ? "" : *node->FullPath, folderPackages, true);
			if (folderPackages.Num() > 0)
			{
				StartScan(folderPackages, "Scanning Folder Content", false);
			}
		}
		if (ImGui::MenuItem("Rescan Folder Content"))
		{
			PackageList folderPackages;
			GetPackagesForFolder(node->FullPath.IsEmpty() ? "" : *node->FullPath, folderPackages, true);
			if (folderPackages.Num() > 0)
			{
				StartScan(folderPackages, "Rescanning Folder Content", true);
			}
		}

		ImGui::EndDisabled();

		ImGui::EndPopup();
	}

	// Draw child nodes
	if (bNodeOpen)
	{
		for (int i = 0; i < node->Children.Num(); i++)
		{
			DrawFolderTreeNode(node->Children[i]);
		}
		ImGui::TreePop();
	}
}

void UIPackageDialog::DrawTreePane()
{
	// Header bar for Tree
	ImGui::TextColored(UITheme::Colors::TextBright, "Folder Navigation");

	ImGui::Spacing();

	// Search filter for folders
	if (UITheme::DrawSearchBar("##folderFilter", FolderSearchFilter, sizeof(FolderSearchFilter), "Search folders..."))
	{
		UpdateFolderSearchFilter();
	}

	ImGui::Spacing();

	// Quick action buttons
	if (UITheme::DrawIconTextButton("##ExpandAllFolders", UITheme::ICON_EXPAND_ALL, "All", ImVec2(54, 0), "Expand all folders"))
	{
		ExpandAllTrigger = 1;
	}

	ImGui::SameLine(0, 4.0f);
	if (UITheme::DrawIconTextButton("##CollapseAllFolders", UITheme::ICON_COLLAPSE_ALL, "All", ImVec2(54, 0), "Collapse all folders"))
	{
		ExpandAllTrigger = -1;
	}

	ImGui::SameLine(0, 4.0f);
	if (UITheme::DrawIconTextButton("##RootFolder", UITheme::ICON_ROOT, "Root", ImVec2(56, 0), "Reset selection to root folder"))
	{
		SelectedFolderNode = RootFolderNode;
		SelectedFolderPath = "";
		SelectedFolderIndex = -1;
		FilterAndSort();
	}

	ImGui::SameLine(0, 6.0f);
	if (ImGui::Checkbox("Subs", &bIncludeSubfolders))
	{
		FilterAndSort();
	}
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("Include subfolders when selecting a directory");
	}

	ImGui::Separator();

	// Scrollable area for tree hierarchy
	ImGui::BeginChild("##FolderTreeScroll", ImVec2(0, 0), false, ImGuiWindowFlags_HorizontalScrollbar);

	if (RootFolderNode)
	{
		DrawFolderTreeNode(RootFolderNode);
	}
	else
	{
		ImGui::TextColored(UITheme::Colors::TextMuted, "No folders available");
	}

	ImGui::EndChild();

	// Reset one-shot expansion trigger after drawing
	ExpandAllTrigger = 0;
}

void UIPackageDialog::DrawTablePane()
{
	// File Pilot-Style Breadcrumb Navigation Bar
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6.0f, 3.0f));
	ImGui::BeginChild("##BreadcrumbBar", ImVec2(0, 26.0f), false, ImGuiWindowFlags_NoScrollbar);
	ImGui::AlignTextToFramePadding();
	ImGui::TextColored(UITheme::Colors::Primary, "Location:");
	ImGui::SameLine(0, 6.0f);
	UITheme::DrawBreadcrumbs(SelectedFolderNode ? *SelectedFolderNode->FullPath : "All Packages");
	ImGui::EndChild();
	ImGui::PopStyleVar();
	ImGui::Separator();

	ImGuiTableFlags tableFlags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
	                             ImGuiTableFlags_Resizable | ImGuiTableFlags_Sortable |
	                             ImGuiTableFlags_ScrollY;

	if (ImGui::BeginTable("##PackagesTable", 6, tableFlags))
	{
		ImGui::TableSetupColumn("Package Name", ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_DefaultSort, 250.0f, 0);
		ImGui::TableSetupColumn("Skel", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending, 45.0f, 1);
		ImGui::TableSetupColumn("Stat", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending, 45.0f, 2);
		ImGui::TableSetupColumn("Anim", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending, 45.0f, 3);
		ImGui::TableSetupColumn("Tex",  ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending, 45.0f, 4);
		ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending, 75.0f, 5);
		ImGui::TableSetupScrollFreeze(0, 1);

		// Synchronize table sort indicator with SortColumn and bSortAscending if requested
		if (bSyncTableSortSpecs)
		{
			if (SortColumn >= 0 && SortColumn <= 5)
			{
				ImGuiSortDirection dir = bSortAscending ? ImGuiSortDirection_Ascending : ImGuiSortDirection_Descending;
				ImGui::TableSetColumnSortDirection(SortColumn, dir, false);
			}
			bSyncTableSortSpecs = false;
		}

		ImGui::TableHeadersRow();

		// Handle table header sort clicks
		if (ImGuiTableSortSpecs* sortSpecs = ImGui::TableGetSortSpecs())
		{
			if (sortSpecs->SpecsDirty)
			{
				if (sortSpecs->SpecsCount > 0)
				{
					int newCol = sortSpecs->Specs[0].ColumnUserID;
					bool newAsc = (sortSpecs->Specs[0].SortDirection == ImGuiSortDirection_Ascending);
					if (newCol != SortColumn || newAsc != bSortAscending)
					{
						SetSort(newCol, newAsc);
					}
				}
				sortSpecs->SpecsDirty = false;
			}
		}

		ImGuiListClipper clipper;
		clipper.Begin(DisplayedPackages.Num());

		while (clipper.Step())
		{
			for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; i++)
			{
				const CGameFileInfo* file = DisplayedPackages[i];
				ImGui::TableNextRow();

				bool bIsSelected = (MultiSelection.FindItem(file) >= 0);

				ImGui::TableNextColumn();
				FStaticString<MAX_PACKAGE_PATH> displayName;
				if (bUseFlatView)
					file->GetRelativeName(displayName);
				else
					file->GetCleanName(displayName);

				char itemLabel[MAX_PACKAGE_PATH + 16];
				snprintf(itemLabel, sizeof(itemLabel), "%s##item_%d", *displayName, i);

				ImGuiSelectableFlags selectFlags = ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick;
				if (ImGui::Selectable(itemLabel, bIsSelected, selectFlags))
				{
					ImGuiIO& io = ImGui::GetIO();
					if (io.KeyCtrl)
					{
						// Multi-select toggle
						int idx = MultiSelection.FindItem(file);
						if (idx >= 0)
							MultiSelection.RemoveAt(idx);
						else
							MultiSelection.Add(file);
					}
					else
					{
						// Single select
						MultiSelection.Empty();
						MultiSelection.Add(file);
					}

					// Double click immediately opens or appends
					if (ImGui::IsMouseDoubleClicked(0))
					{
						ModalResult = bAppendMode ? APPEND : OPEN;
						bDone = true;
					}
				}

				// Right-click context popup
				if (ImGui::BeginPopupContextItem())
				{
					ContextTarget = file;
					if (MultiSelection.FindItem(file) < 0)
					{
						MultiSelection.Empty();
						MultiSelection.Add(file);
					}

					ImGui::TextColored(UITheme::Colors::PrimaryHover, "%s", *displayName);
					ImGui::Separator();

					if (ImGui::MenuItem("Open / View"))
					{
						ModalResult = OPEN;
						bDone = true;
					}
					if (ImGui::MenuItem("Append to Scene"))
					{
						ModalResult = APPEND;
						bDone = true;
					}
					if (ImGui::MenuItem("Export Package"))
					{
						ModalResult = EXPORT;
						bDone = true;
					}
					ImGui::Separator();
					if (ImGui::MenuItem("Copy Path to Clipboard"))
					{
						FStaticString<MAX_PACKAGE_PATH> path;
						file->GetRelativeName(path);
						appCopyTextToClipboard(*path);
						UITheme::PushToast("Path copied to clipboard", UITheme::TOAST_INFO);
					}
					ImGui::Separator();
					if (ImGui::BeginMenu("Sort By"))
					{
						if (ImGui::MenuItem("Name (A to Z)", NULL, SortColumn == 0 && bSortAscending))
							SetSort(0, true);
						if (ImGui::MenuItem("Name (Z to A)", NULL, SortColumn == 0 && !bSortAscending))
							SetSort(0, false);
						ImGui::Separator();
						if (ImGui::MenuItem("Skeletal Meshes (Highest first)", NULL, SortColumn == 1 && !bSortAscending))
							SetSort(1, false);
						if (ImGui::MenuItem("Static Meshes (Highest first)", NULL, SortColumn == 2 && !bSortAscending))
							SetSort(2, false);
						if (ImGui::MenuItem("Animations (Highest first)", NULL, SortColumn == 3 && !bSortAscending))
							SetSort(3, false);
						if (ImGui::MenuItem("Textures (Highest first)", NULL, SortColumn == 4 && !bSortAscending))
							SetSort(4, false);
						ImGui::Separator();
						if (ImGui::MenuItem("Size (Largest first)", NULL, SortColumn == 5 && !bSortAscending))
							SetSort(5, false);
						if (ImGui::MenuItem("Size (Smallest first)", NULL, SortColumn == 5 && bSortAscending))
							SetSort(5, true);
						ImGui::EndMenu();
					}
					ImGui::Separator();
					ImGui::BeginDisabled(ScanState.bActive);

					if (ImGui::MenuItem("Scan Selected Content"))
					{
						StartScan(MultiSelection, "Scanning Package Content", false);
					}
					if (ImGui::MenuItem("Rescan Selected Content"))
					{
						StartScan(MultiSelection, "Rescanning Package Content", true);
					}

					ImGui::EndDisabled();

					ImGui::EndPopup();
				}

				// Columns: Skel, Stat, Anim, Tex, Size
				ImGui::TableNextColumn();
				if (file->IsPackageScanned && file->NumSkeletalMeshes > 0)
					ImGui::TextColored(UITheme::Colors::PrimaryHover, "%d", file->NumSkeletalMeshes);

				ImGui::TableNextColumn();
				if (file->IsPackageScanned && file->NumStaticMeshes > 0)
					ImGui::Text("%d", file->NumStaticMeshes);

				ImGui::TableNextColumn();
				if (file->IsPackageScanned && file->NumAnimations > 0)
					ImGui::Text("%d", file->NumAnimations);

				ImGui::TableNextColumn();
				if (file->IsPackageScanned && file->NumTextures > 0)
					ImGui::Text("%d", file->NumTextures);

				ImGui::TableNextColumn();
				int64 sizeKb = (int64)file->SizeInKb + file->ExtraSizeInKb;
				if (sizeKb >= 1024 * 1024)
					ImGui::Text("%.2f GB", (float)sizeKb / (1024.0f * 1024.0f));
				else if (sizeKb >= 1024)
					ImGui::Text("%.1f MB", (float)sizeKb / 1024.0f);
				else
					ImGui::Text("%d KB", (int)sizeKb);
			}
		}

		ImGui::EndTable();
	}
}

void UIPackageDialog::DrawBottomToolbar()
{
	ImGui::Spacing();

	// Quick selection buttons
	if (ImGui::Button("Select All", ImVec2(85, 0)))
	{
		MultiSelection.Empty(DisplayedPackages.Num());
		for (int i = 0; i < DisplayedPackages.Num(); i++)
			MultiSelection.Add(DisplayedPackages[i]);
	}
	ImGui::SameLine();
	if (ImGui::Button("Select None", ImVec2(85, 0)))
	{
		MultiSelection.Empty();
	}

	ImGui::SameLine();
	ImGui::TextColored(UITheme::Colors::TextMuted, "Selected: %d package(s)", MultiSelection.Num());

	// Action buttons on the right
	float rightWidth = 590.0f;
	float availWidth = ImGui::GetWindowWidth();
	if (availWidth > rightWidth + 300.0f)
	{
		ImGui::SameLine(availWidth - rightWidth);
	}
	else
	{
		ImGui::SameLine();
	}

	bool hasSelection = (MultiSelection.Num() > 0);

	if (!hasSelection)
		ImGui::BeginDisabled();

	if (bAppendMode)
	{
		if (UITheme::DrawPrimaryButton("Append to Scene", ImVec2(130, 0)))
		{
			ModalResult = APPEND;
			bDone = true;
		}

		ImGui::SameLine();
		if (ImGui::Button("Open / View", ImVec2(90, 0)))
		{
			ModalResult = OPEN;
			bDone = true;
		}
	}
	else
	{
		if (UITheme::DrawPrimaryButton("Open / View", ImVec2(100, 0)))
		{
			ModalResult = OPEN;
			bDone = true;
		}

		ImGui::SameLine();
		if (ImGui::Button("Append", ImVec2(75, 0)))
		{
			ModalResult = APPEND;
			bDone = true;
		}
	}

	ImGui::SameLine();
	if (ImGui::Button("Export", ImVec2(75, 0)))
	{
		ModalResult = EXPORT;
		bDone = true;
	}

	if (!hasSelection)
		ImGui::EndDisabled();

	// Scan Content is always available (scans selected if selection exists, else scans all packages)
	ImGui::SameLine();
	char scanLabel[64];
	if (hasSelection)
		appSprintf(ARRAY_ARG(scanLabel), "Scan Selected (%d)", MultiSelection.Num());
	else
		appSprintf(ARRAY_ARG(scanLabel), "Scan All (%d)", AllPackages.Num());

	ImGui::BeginDisabled(ScanState.bActive);

	if (ImGui::Button(scanLabel, ImVec2(hasSelection ? 135.0f : 110.0f, 0)))
	{
		StartScan(hasSelection ? MultiSelection : AllPackages, "Scanning Package Content", false);
	}

	ImGui::SameLine();
	if (ImGui::Button("Rescan", ImVec2(70, 0)))
	{
		StartScan(hasSelection ? MultiSelection : AllPackages, "Rescanning Package Content", true);
	}

	ImGui::EndDisabled();

	ImGui::SameLine();
	if (ImGui::Button("Cancel", ImVec2(75, 0)))
	{
		ModalResult = CANCEL;
		bDone = true;
	}
}

class CScanWorkerThread : public CThread
{
public:
	UIPackageDialog::FScanState* State;

	CScanWorkerThread(UIPackageDialog::FScanState* InState)
	: State(InState)
	{
	}

	class FAsyncScanProgress : public IProgressCallback
	{
	public:
		UIPackageDialog::FScanState* State;
		FAsyncScanProgress(UIPackageDialog::FScanState* InState) : State(InState) {}

		virtual bool Progress(const char* package, int index, int total) override
		{
			if (!State) return false;
			CMutex::ScopedLock Lock(State->Mutex);
			if (State->bCancelled) return false;
			State->Current = index;
			State->Total = total;
			if (package)
			{
				appStrncpyz(State->CurrentFile, package, sizeof(State->CurrentFile));
			}
			return true;
		}

		virtual bool Tick() override
		{
			if (!State) return false;
			CMutex::ScopedLock Lock(State->Mutex);
			return !State->bCancelled;
		}
	};

	virtual void Run() override
	{
		FAsyncScanProgress progress(State);
		bool ok = false;
		TRY {
			ok = ScanContent(State->PackagesToScan, &progress, State->bForceRescan);
		} CATCH {
			// Never leave the UI waiting forever if a package throws.
			GError.Reset();
			ok = false;
		}
		CMutex::ScopedLock Lock(State->Mutex);
		State->bSuccess = ok;
		State->bCompleted = true;
	}
};

void UIPackageDialog::StartScan(const PackageList& packages, const char* title, bool bForce)
{
	if (ScanState.bActive)
		return;

	if (packages.Num() == 0)
	{
		UITheme::PushToast("No packages to scan", UITheme::TOAST_INFO);
		return;
	}

	ScanState.bActive = true;
	ScanState.bCancelled = false;
	ScanState.bCompleted = false;
	ScanState.bSuccess = false;
	ScanState.Current = 0;
	ScanState.Total = packages.Num();
	ScanState.bForceRescan = bForce;
	appStrncpyz(ScanState.Title, title ? title : "Scanning Content", sizeof(ScanState.Title));
	ScanState.CurrentFile[0] = '\0';

	ScanState.PackagesToScan.Empty(packages.Num());
	for (int i = 0; i < packages.Num(); i++)
	{
		ScanState.PackagesToScan.Add(packages[i]);
	}

	CScanWorkerThread* worker = new CScanWorkerThread(&ScanState);
	ScanState.WorkerThread = worker;
	worker->Start();
}

void UIPackageDialog::DrawScanModal()
{
	if (!ScanState.bActive)
		return;

	// The scan worker writes progress through the same mutex. Take one snapshot
	// per frame instead of reading partially updated strings and counters.
	bool bCompleted, bCancelled, bSuccess;
	int cur, total;
	char currentFile[256];
	char title[64];
	{
		CMutex::ScopedLock Lock(ScanState.Mutex);
		bCompleted = ScanState.bCompleted;
		bCancelled = ScanState.bCancelled;
		bSuccess = ScanState.bSuccess;
		cur = ScanState.Current;
		total = ScanState.Total;
		appStrncpyz(currentFile, ScanState.CurrentFile, sizeof(currentFile));
		appStrncpyz(title, ScanState.Title, sizeof(title));
	}

	const char* modalId = "Scan Progress###ScanModal";
	if (!ImGui::IsPopupOpen(modalId))
	{
		ImGui::OpenPopup(modalId);
	}

	ImGuiIO& io = ImGui::GetIO();
	ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(ImVec2(480.0f, 0.0f), ImGuiCond_Appearing);

	if (ImGui::BeginPopupModal(modalId, NULL, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove))
	{
		if (bCompleted)
		{
			if (ScanState.WorkerThread)
			{
				ScanState.WorkerThread->Join();
				delete ScanState.WorkerThread;
				ScanState.WorkerThread = NULL;
			}

			bool ok = bSuccess && !bCancelled;
			bool bForce = ScanState.bForceRescan;
			ScanState.bActive = false;
			ScanState.PackagesToScan.Empty();

			ImGui::CloseCurrentPopup();
			ImGui::EndPopup();

			FilterAndSort();

			if (ok)
				UITheme::PushToast(bForce ? "Rescan completed" : "Scan completed", UITheme::TOAST_SUCCESS);
			else
				UITheme::PushToast(bCancelled ? "Scan cancelled" : "Scan completed with warnings", UITheme::TOAST_WARNING);

			return;
		}

		ImGui::Spacing();
		ImGui::TextColored(UITheme::Colors::PrimaryHover, "%s", title[0] ? title : "Scanning Package Content");
		ImGui::Spacing();
		ImGui::Separator();
		ImGui::Spacing();

		float progress = (total > 0) ? (float)cur / (float)total : 0.0f;
		if (progress > 1.0f) progress = 1.0f;

		char overlay[64];
		snprintf(overlay, sizeof(overlay), "%d / %d (%.1f%%)", cur, total, progress * 100.0f);
		ImGui::ProgressBar(progress, ImVec2(-1.0f, 22.0f), overlay);

		ImGui::Spacing();
		if (currentFile[0])
		{
			ImGui::TextDisabled("Current: %s", currentFile);
		}
		else
		{
			ImGui::TextDisabled("Preparing scan...");
		}

		ImGui::Spacing();
		ImGui::Separator();
		ImGui::Spacing();

		if (bCancelled)
		{
			ImGui::BeginDisabled(true);
			ImGui::Button("Cancelling...", ImVec2(100.0f, 0.0f));
			ImGui::EndDisabled();
		}
		else
		{
			float btnWidth = 100.0f;
			ImGui::SetCursorPosX(ImGui::GetWindowWidth() - btnWidth - ImGui::GetStyle().WindowPadding.x);
			if (ImGui::Button("Cancel", ImVec2(btnWidth, 0.0f)) || ImGui::IsKeyPressed(ImGuiKey_Escape))
			{
				CMutex::ScopedLock Lock(ScanState.Mutex);
				ScanState.bCancelled = true;
			}
		}

		ImGui::EndPopup();
	}
	else if (bCompleted)
	{
		if (ScanState.WorkerThread)
		{
			ScanState.WorkerThread->Join();
			delete ScanState.WorkerThread;
			ScanState.WorkerThread = NULL;
		}

		bool ok = bSuccess && !bCancelled;
		bool bForce = ScanState.bForceRescan;
		ScanState.bActive = false;
		ScanState.PackagesToScan.Empty();

		FilterAndSort();

		if (ok)
			UITheme::PushToast(bForce ? "Rescan completed" : "Scan completed", UITheme::TOAST_SUCCESS);
		else
			UITheme::PushToast(bCancelled ? "Scan cancelled" : "Scan completed with warnings", UITheme::TOAST_WARNING);
	}
}
