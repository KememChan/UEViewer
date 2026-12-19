#ifndef __UI_MODALS_H__
#define __UI_MODALS_H__

#include "Core.h"
#include "UnCore.h"

namespace UIModals
{
	// About modal dialog
	void ShowAbout();
	void DrawAbout();

	// Fatal error modal dialog
	void ShowError();
	void DrawError();
	void ShowErrorModal();

	// UE4 Unversioned package version selector modal
	// Runs modal loop and returns selected version (or -1 on cancel)
	int ShowUE4Version(int verMin, int verMax);

	// UE4 AES Encryption Key entry modal
	// Runs modal loop and populates Values with parsed keys, returns true if accepted
	bool ShowUE4AesKey(TArray<FString>& Values);

	// Package content scanner / version report modal
	void ShowPackageScan();

	// Render any pending active modals
	void RenderActiveModals();

	bool IsAboutOpen();
	bool IsErrorOpen();
	bool IsPackageScanOpen();
}

// Backward-compatibility aliases for dialog headers
class UIAboutDialog
{
public:
	static void Show() { UIModals::ShowAbout(); }
};

class UIErrorDialog
{
public:
	void Show() { UIModals::ShowErrorModal(); }
	static void CopyToClipboard();
};

class UIUE4VersionDialog
{
public:
	int Show(int verMin, int verMax) { return UIModals::ShowUE4Version(verMin, verMax); }
};

class UIUE4AesKeyDialog
{
public:
	bool Show(TArray<FString>& Values) { return UIModals::ShowUE4AesKey(Values); }
};

void ShowPackageScanDialog();
void UISetExceptionHandler(void (*Handler)());

#endif // __UI_MODALS_H__
