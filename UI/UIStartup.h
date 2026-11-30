#ifndef __UI_STARTUP_H__
#define __UI_STARTUP_H__

#include "Core.h"
#include "UnCore.h"
#include "UmodelSettings.h"

struct SDL_Window;

class UIStartupDialog
{
public:
	UIStartupDialog(CStartupSettings& settings);

	bool Show();
	void DrawOneFrame(SDL_Window* window);

protected:
	CStartupSettings& Opt;
	bool bOverrideGame;
	int SelectedEngineIndex;
	int SelectedGameEnum;
	bool bConfirmed;
	bool bDone;
	TArray<const char*> engineNames;

	void DrawGameLauncherUI();
};

#endif // __UI_STARTUP_H__
