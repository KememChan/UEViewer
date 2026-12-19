#ifndef __UI_MENU_BAR_H__
#define __UI_MENU_BAR_H__

#include "Core.h"

class CObjectViewer;
class FString;

namespace UIMenuBar
{
	void DrawMainMenuBar(CObjectViewer* viewer);
	bool ExportViewedModelAuto(CObjectViewer* viewer, const char* format, const char* outDir, FString& errorOut);
}

#endif // __UI_MENU_BAR_H__
