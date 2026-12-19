#ifndef __UI_SETTINGS_H__
#define __UI_SETTINGS_H__

#include "Core.h"
#include "UnCore.h"
#include "UmodelSettings.h"

struct SDL_Window;

class UISettingsDialog
{
public:
	enum OptionsKind
	{
		OPT_Full,
		OPT_Export,
		OPT_Save,
	};

	UISettingsDialog(CUmodelSettings& settings, OptionsKind kind = OPT_Full);

	bool Show();
	void DrawOneFrame(SDL_Window* window);

	CUmodelSettings& GetOptions() { return Opt; }
	const CUmodelSettings& GetOptions() const { return Opt; }
	OptionsKind GetKind() const { return Kind; }
	void AutoConfirm() { bConfirmed = true; bDone = true; }
	void AutoCancel() { bConfirmed = false; bDone = true; }
	static UISettingsDialog* GetActive();

	static bool ShowExportOptions(CUmodelSettings& settings)
	{
		if (!settings.bShowExportOptions)
			return true;
		UISettingsDialog dialog(settings, OPT_Export);
		return dialog.Show();
	}

	static bool ShowSavePackagesOptions(CUmodelSettings& settings)
	{
		if (!settings.bShowSaveOptions)
			return true;
		UISettingsDialog dialog(settings, OPT_Save);
		return dialog.Show();
	}

protected:
	OptionsKind       Kind;
	CUmodelSettings*  OptRef;
	CUmodelSettings   Opt;
	bool              bConfirmed;
	bool              bDone;

	void DrawExportTab();
	void DrawSaveTab();
	void DrawInterfaceTab();
};

#endif // __UI_SETTINGS_H__
