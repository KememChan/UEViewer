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
	void SaveCurrentProfile();
	void LoadProfileForGame(int GameId);

	virtual void InitUI();
};

#endif // __STARTUP_DIALOG_H__
