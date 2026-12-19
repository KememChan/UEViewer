#ifndef __VIEWER_UI_H__
#define __VIEWER_UI_H__

#if RENDERING

#include "Core.h"

struct SDL_Window;
union SDL_Event;
class CObjectViewer;

namespace ViewerUI
{
	void Init(SDL_Window* window);
	void Shutdown();
	bool ProcessEvent(const SDL_Event* evt);
	void NewFrame();
	void Draw(CObjectViewer* viewer);
	void Render();

	void ToggleVisible();
	bool IsVisible();
	void SetVisible(bool bVisible);

	bool IsFPSCounterVisible();
	void SetFPSCounterVisible(bool bVisible);

	bool WantCaptureMouse();
	bool WantCaptureKeyboard();

	void StopPlayback();
	void ScrubAnim(float deltaFrames);
	void CycleAnim(int delta);

	bool IsInspectorVisible();
	void SetInspectorVisible(bool bVisible);
	int GetActiveInspectorTab();
	void SetActiveInspectorTab(int tab);
	bool IsAnimPanelVisible();
	void SetAnimPanelVisible(bool bVisible);
	bool IsAnimTableExpanded();
	void SetAnimTableExpanded(bool bVisible);
	const char* GetAnimSearchFilter();
	void SetAnimSearchFilter(const char* text);
	int GetAnimFilterType();
	void SetAnimFilterType(int type);
	bool GetAnimLoop();
	void SetAnimLoop(bool bLoop);
	float GetAnimSpeed();
	void SetAnimSpeed(float speed);
	bool IsAnimPlaying();
	void PlayAnimation(bool bLoop, float speed);
	void PauseAnimation();
}

#endif // RENDERING

#endif // __VIEWER_UI_H__
