#if _WIN32
#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS
#undef UNICODE
#include <windows.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <shlobj.h>
#include <commdlg.h>

#include <SDL2/SDL.h>
#include <SDL2/SDL_syswm.h>

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "comdlg32.lib")
#endif

#include "UIFileDialog.h"
#include "UITheme.h"
#include "imgui_internal.h"

namespace UIFileDialog
{

#if _WIN32
static void InitOLE()
{
	static bool bInitialized = false;
	if (!bInitialized)
	{
		OleInitialize(NULL);
		bInitialized = true;
	}
}

static HWND GetOwnerHWnd()
{
	SDL_Window* curWin = SDL_GL_GetCurrentWindow();
	if (curWin)
	{
		SDL_SysWMinfo wmInfo;
		SDL_VERSION(&wmInfo.version);
		if (SDL_GetWindowWMInfo(curWin, &wmInfo))
			return wmInfo.info.win.window;
	}
	return NULL;
}

static bool BrowseForFolderNew(const char* title, HWND ownerHWnd, FString& outPath)
{
	IFileOpenDialog* pFileDialog = NULL;
	HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pFileDialog));
	if (FAILED(hr))
		return false;

	DWORD dwFlags = 0;
	pFileDialog->GetOptions(&dwFlags);
	pFileDialog->SetOptions(dwFlags | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);

	if (title && title[0])
	{
		WCHAR wTitle[256];
		MultiByteToWideChar(CP_ACP, 0, title, -1, wTitle, 256);
		wTitle[255] = 0;
		pFileDialog->SetTitle(wTitle);
	}

	if (!outPath.IsEmpty())
	{
		char normPath[MAX_PATH];
		appStrncpyz(normPath, *outPath, sizeof(normPath));
		for (char* p = normPath; *p; p++)
			if (*p == '/') *p = '\\';

		WCHAR wPath[MAX_PATH];
		MultiByteToWideChar(CP_ACP, 0, normPath, -1, wPath, MAX_PATH);
		wPath[MAX_PATH - 1] = 0;

		WCHAR wFullPath[MAX_PATH];
		if (GetFullPathNameW(wPath, MAX_PATH, wFullPath, NULL) > 0)
		{
			IShellItem* pFolder = NULL;
			if (SUCCEEDED(SHCreateItemFromParsingName(wFullPath, NULL, IID_PPV_ARGS(&pFolder))))
			{
				pFileDialog->SetFolder(pFolder);
				pFolder->Release();
			}
		}
	}

	bool result = false;
	if (SUCCEEDED(pFileDialog->Show(ownerHWnd)))
	{
		IShellItem* pItem = NULL;
		if (SUCCEEDED(pFileDialog->GetResult(&pItem)))
		{
			PWSTR pszFilePath = NULL;
			if (SUCCEEDED(pItem->GetDisplayName(SIGDN_FILESYSPATH, &pszFilePath)))
			{
				char pathA[MAX_PATH];
				WideCharToMultiByte(CP_ACP, 0, pszFilePath, -1, pathA, MAX_PATH, NULL, NULL);
				pathA[MAX_PATH - 1] = 0;
				for (char* p = pathA; *p; p++)
					if (*p == '\\') *p = '/';
				outPath = pathA;
				CoTaskMemFree(pszFilePath);
				result = true;
			}
			pItem->Release();
		}
	}

	pFileDialog->Release();
	return result;
}

static int CALLBACK BrowseCallbackProc(HWND hwnd, UINT uMsg, LPARAM lParam, LPARAM lpData)
{
	if (uMsg == BFFM_INITIALIZED && lpData)
	{
		SendMessageA(hwnd, BFFM_SETSELECTIONA, TRUE, lpData);
	}
	return 0;
}

static bool BrowseForFolderOld(const char* title, HWND ownerHWnd, FString& outPath)
{
	char initialPath[MAX_PATH];
	appStrncpyz(initialPath, *outPath, sizeof(initialPath));
	for (char* p = initialPath; *p; p++)
		if (*p == '/') *p = '\\';

	char szDisplayName[MAX_PATH];
	szDisplayName[0] = 0;

	BROWSEINFOA bi;
	memset(&bi, 0, sizeof(bi));
	bi.hwndOwner      = ownerHWnd;
	bi.pidlRoot       = NULL;
	bi.pszDisplayName = szDisplayName;
	bi.lpszTitle      = title ? title : "Select Game Installation Folder";
	bi.ulFlags        = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
	bi.lpfn           = BrowseCallbackProc;
	bi.lParam         = (LPARAM)initialPath;

	LPITEMIDLIST pidl = SHBrowseForFolderA(&bi);
	if (pidl)
	{
		char szPathName[MAX_PATH];
		if (SHGetPathFromIDListA(pidl, szPathName))
		{
			for (char* p = szPathName; *p; p++)
				if (*p == '\\') *p = '/';
			outPath = szPathName;
			CoTaskMemFree(pidl);
			return true;
		}
		CoTaskMemFree(pidl);
	}
	return false;
}
#endif

bool BrowseForFolder(const char* title, FString& outPath)
{
#if _WIN32
	InitOLE();

	HWND ownerHWnd = GetOwnerHWnd();

	bool result = false;
	if (!BrowseForFolderNew(title, ownerHWnd, outPath))
	{
		result = BrowseForFolderOld(title, ownerHWnd, outPath);
	}
	else
	{
		result = true;
	}

	// Reset ImGui mouse buttons so that the click that opened the dialog doesn't linger
	ImGuiIO& io = ImGui::GetIO();
	for (int i = 0; i < IM_ARRAYSIZE(io.MouseDown); i++)
	{
		io.MouseDown[i] = false;
	}

	return result;
#else
	return false;
#endif
}

bool BrowseForFile(const char* title, const char* filter, FString& outPath)
{
#if _WIN32
	InitOLE();

	HWND ownerHWnd = GetOwnerHWnd();

	char filename[MAX_PATH];
	if (!outPath.IsEmpty())
	{
		appStrncpyz(filename, *outPath, sizeof(filename));
		for (char* p = filename; *p; p++)
			if (*p == '/') *p = '\\';
	}
	else
	{
		filename[0] = '\0';
	}

	OPENFILENAMEA ofn;
	memset(&ofn, 0, sizeof(ofn));
	ofn.lStructSize = sizeof(ofn);
	ofn.hwndOwner = ownerHWnd;

	// Build filter with double null termination
	char filterBuf[512];
	if (filter && filter[0])
	{
		int len = 0;
		const char* src = filter;
		while (*src && len < (int)sizeof(filterBuf) - 2)
		{
			if (*src == '|')
				filterBuf[len++] = '\0';
			else
				filterBuf[len++] = *src;
			src++;
		}
		filterBuf[len++] = '\0';
		filterBuf[len++] = '\0';
		ofn.lpstrFilter = filterBuf;
	}
	else
	{
		ofn.lpstrFilter = "All Files (*.*)\0*.*\0";
	}

	ofn.lpstrFile = filename;
	ofn.nMaxFile = sizeof(filename);
	ofn.lpstrTitle = title;
	ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

	bool result = false;
	if (GetOpenFileNameA(&ofn))
	{
		for (char* p = filename; *p; p++)
			if (*p == '\\') *p = '/';
		outPath = filename;
		result = true;
	}

	ImGuiIO& io = ImGui::GetIO();
	for (int i = 0; i < IM_ARRAYSIZE(io.MouseDown); i++)
	{
		io.MouseDown[i] = false;
	}

	return result;
#else
	return false;
#endif
}

bool DrawFolderPicker(const char* label, FString& path, const char* dialogTitle)
{
	bool changed = false;
	ImGui::PushID(label);

	char buf[512];
	appStrncpyz(buf, *path, sizeof(buf));

	float buttonWidth = 75.0f;
	float availWidth = ImGui::GetContentRegionAvail().x;
	ImGui::SetNextItemWidth(availWidth - buttonWidth - 8.0f);

	if (ImGui::InputText("##path", buf, sizeof(buf)))
	{
		path = buf;
		changed = true;
	}

	ImGui::SameLine();
	if (ImGui::Button("Browse...", ImVec2(buttonWidth, 0)))
	{
		FString newPath = path;
		if (BrowseForFolder(dialogTitle, newPath))
		{
			path = newPath;
			changed = true;
		}
	}

	ImGui::PopID();
	return changed;
}

bool DrawFilePicker(const char* label, FString& path, const char* filter, const char* dialogTitle)
{
	bool changed = false;
	ImGui::PushID(label);

	char buf[512];
	appStrncpyz(buf, *path, sizeof(buf));

	float buttonWidth = 75.0f;
	float availWidth = ImGui::GetContentRegionAvail().x;
	ImGui::SetNextItemWidth(availWidth - buttonWidth - 8.0f);

	if (ImGui::InputText("##path", buf, sizeof(buf)))
	{
		path = buf;
		changed = true;
	}

	ImGui::SameLine();
	if (ImGui::Button("Browse...", ImVec2(buttonWidth, 0)))
	{
		FString newPath = path;
		if (BrowseForFile(dialogTitle, filter, newPath))
		{
			path = newPath;
			changed = true;
		}
	}

	ImGui::PopID();
	return changed;
}

} // namespace UIFileDialog
