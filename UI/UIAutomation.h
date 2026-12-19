#ifndef __UI_AUTOMATION_H__
#define __UI_AUTOMATION_H__

#include "Core.h"

union SDL_Event;

namespace UIAutomation
{
	void Init();
	void Shutdown();
	void Pump();
	void BeforeImGuiFrame();
	void OnFrameRendered();
	void OnRealInputEvent(const SDL_Event* evt);

	void PushScreen(const char* name);
	void PopScreen();

	struct ScreenScope
	{
		explicit ScreenScope(const char* name);
		~ScreenScope();
	};
}

#endif // __UI_AUTOMATION_H__
