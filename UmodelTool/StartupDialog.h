#ifndef __STARTUP_DIALOG_H__
#define __STARTUP_DIALOG_H__

#include "UmodelSettings.h"

class UIFilePathEditor;
class UITextEdit;

class UIStartupDialog : public UIBaseDialog
{
public:
	UIStartupDialog(CStartupSettings& settings);

	bool Show();

protected:
	CStartupSettings&	Opt;

	UICheckboxGroup*	OverrideGameGroup;
	UICombobox*			OverrideEngineCombo;
	UICombobox*			OverrideGameCombo;
	UIFilePathEditor*	GamePathEditor;
	UITextEdit*			KeyUrlEdit;
	int					CurrentProfileGame;

	void FillGameList();
	void OnEngineChanged(UICombobox* sender, int value, const char* text);
	void OnGameChanged(UICombobox* sender, int value, const char* text);
	void SyncCurrentControls();
	void SaveCurrentProfile();
	void LoadProfileForGame(int GameId, bool bKeepCurrentUrl);

	virtual bool CanCloseDialog(bool cancel) override;
	virtual void InitUI();
};

#endif // __STARTUP_DIALOG_H__
