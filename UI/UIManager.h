#ifndef __UI_MANAGER_H__
#define __UI_MANAGER_H__

#include "Core.h"

struct SDL_Window;
union SDL_Event;
class CObjectViewer;

namespace UIManager
{
	void Init(SDL_Window* window);
	void Shutdown();
	bool ProcessEvent(const SDL_Event* evt);
	void NewFrame();
	void BeginFrame();
	void Draw(CObjectViewer* viewer);
	void Render();

	// Deferred modal actions to prevent nested ImGui frame corruption
	void DeferShowOptionsDialog();
	void DeferShowPackageUI(bool bAppendMode = false);
	void DeferShowPackageScanDialog();
	void ProcessDeferredActions();

	bool IsInitialized();
}

#endif // __UI_MANAGER_H__
