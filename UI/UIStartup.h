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

	const CStartupSettings& GetOptions() const { return Opt; }
	CStartupSettings& GetOptions() { return Opt; }
	bool& GetOverrideRef() { return bOverrideGame; }
	int& GetSelectedGameRef() { return SelectedGameEnum; }
	bool IsOverrideChecked() const { return bOverrideGame; }
	int GetSelectedGame() const { return SelectedGameEnum; }
	int GetDetectedGame() const { return DetectedGame; }
	void RefreshDetectedGame();
	void SyncOptionsState();
	void OnGamePathEdited(const char* NewPath);
	void SelectSavedProfile(int Index);
	void SaveCurrentProfile();
	void SetSelectedGame(int Game);
	void AutoConfirm() { bConfirmed = true; bDone = true; }
	void AutoCancel() { bConfirmed = false; bDone = true; }
	static UIStartupDialog* GetActive();

protected:
	CStartupSettings& Opt;
	bool bOverrideGame;
	int SelectedEngineIndex;
	int SelectedGameEnum;
	bool bConfirmed;
	bool bDone;
	TArray<const char*> engineNames;
	FString DetectedPath;
	int DetectedGame;
};

#endif // __UI_STARTUP_H__
