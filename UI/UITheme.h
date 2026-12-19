#ifndef __UI_THEME_H__
#define __UI_THEME_H__

#include "Core.h"
#include "imgui.h"

namespace UITheme
{
	enum ToastType
	{
		TOAST_INFO,
		TOAST_SUCCESS,
		TOAST_WARNING,
		TOAST_ERROR
	};

	// Colors (File Pilot Fluent Dark Palette)
	namespace Colors
	{
		const ImVec4 BaseBg        = ImVec4(0.06f, 0.07f, 0.08f, 1.00f); // Ultra-deep dark foundation
		const ImVec4 SidebarBg     = ImVec4(0.08f, 0.09f, 0.11f, 0.98f); // Docked sidebar chrome
		const ImVec4 SurfaceCard   = ImVec4(0.10f, 0.11f, 0.13f, 1.00f); // Elevated card
		const ImVec4 FrameBg       = ImVec4(0.12f, 0.13f, 0.16f, 1.00f); // Inputs, sliders, combos
		const ImVec4 FrameHover    = ImVec4(0.16f, 0.18f, 0.22f, 1.00f);
		const ImVec4 FrameActive   = ImVec4(0.20f, 0.22f, 0.28f, 1.00f);
		const ImVec4 BorderSubtle  = ImVec4(0.18f, 0.20f, 0.24f, 0.85f); // 1px subtle File Pilot border
		const ImVec4 PanelBg       = ImVec4(0.09f, 0.10f, 0.12f, 0.98f);

		const ImVec4 Primary       = ImVec4(0.22f, 0.54f, 0.98f, 1.00f); // Vibrant Fluent blue accent
		const ImVec4 PrimaryHover  = ImVec4(0.30f, 0.62f, 1.00f, 1.00f);
		const ImVec4 PrimaryActive = ImVec4(0.18f, 0.46f, 0.88f, 1.00f);
		const ImVec4 PrimaryBg     = ImVec4(0.14f, 0.26f, 0.44f, 0.35f); // Subtle tinted pill bg

		const ImVec4 Success       = ImVec4(0.24f, 0.70f, 0.44f, 1.00f);
		const ImVec4 SuccessBg     = ImVec4(0.12f, 0.32f, 0.20f, 0.35f);
		const ImVec4 Warning       = ImVec4(0.90f, 0.65f, 0.22f, 1.00f);
		const ImVec4 Error         = ImVec4(0.85f, 0.30f, 0.28f, 1.00f);

		const ImVec4 TextMuted     = ImVec4(0.55f, 0.58f, 0.64f, 1.00f);
		const ImVec4 TextBright    = ImVec4(0.95f, 0.96f, 0.98f, 1.00f);
	}

	void SetupTheme();

	// Custom Widgets
	void DrawBadge(const char* label, const ImVec4& color, const ImVec4& textColor = ImVec4(1, 1, 1, 1));
	void DrawPillBadge(const char* text, const ImVec4& bg, const ImVec4& fg);
	bool DrawTabPill(const char* label, bool bSelected, const ImVec2& size = ImVec2(0, 0));
	void DrawBreadcrumbs(const char* fullPath);
	void DrawStatusPill(const char* label, bool active);
	bool DrawSearchBar(const char* id, char* buffer, size_t bufferSize, const char* hint = "Search...");
	void DrawSectionHeader(const char* title, const char* subtitle = NULL);
	bool DrawPrimaryButton(const char* label, const ImVec2& size = ImVec2(0, 0));
	bool DrawDangerButton(const char* label, const ImVec2& size = ImVec2(0, 0));
	bool DrawWindowTitleBar(const char* title, bool bCanMinimize = true, bool bCanMaximize = true, bool bCanClose = true,
	                        bool* pOutClose = NULL, bool* pOutMinimize = NULL, bool* pOutMaximize = NULL);
	void DrawCaptionButtons(const ImVec2& startPos, float width, float height,
	                        bool bCanMinimize = true, bool bCanMaximize = true, bool bCanClose = true,
	                        bool* pOutClose = NULL, bool* pOutMinimize = NULL, bool* pOutMaximize = NULL);

	// Vector Icons
	enum EIcon
	{
		ICON_NONE,
		ICON_PLAY,
		ICON_PAUSE,
		ICON_STEP_FORWARD,
		ICON_STEP_BACK,
		ICON_FIRST_FRAME,
		ICON_LAST_FRAME,
		ICON_CHEVRON_LEFT,
		ICON_CHEVRON_RIGHT,
		ICON_CHEVRON_UP,
		ICON_CHEVRON_DOWN,
		ICON_EXPAND_ALL,
		ICON_COLLAPSE_ALL,
		ICON_ROOT,
		ICON_FOLDER,
		ICON_FOLDER_OPEN,
		ICON_CHECK,
		ICON_WARNING,
		ICON_ERROR,
		ICON_INFO,
		ICON_CLOSE
	};

	// Vector Icon Drawing
	void DrawVectorIcon(ImDrawList* drawList, EIcon icon, const ImVec2& center, float size, ImU32 color);
	void DrawVectorIconInline(EIcon icon, float size = 14.0f, ImU32 color = 0);
	bool DrawIconButton(const char* str_id, EIcon icon, const ImVec2& size = ImVec2(0, 0), const char* tooltip = NULL, bool bActive = false);
	bool DrawIconTextButton(const char* str_id, EIcon icon, const char* label, const ImVec2& size = ImVec2(0, 0), const char* tooltip = NULL);
	void DrawAlertHeader(EIcon icon, const char* title, const ImVec4& color);
	void DrawFPSBadge(float fps, float frameTimeMs, bool bDetailed = true);

	// Toast notification system
	void PushToast(const char* message, ToastType type = TOAST_INFO, float durationSec = 3.5f);
	void PushToastFormatted(ToastType type, float durationSec, const char* fmt, ...);
	void RenderToasts();
}

#endif // __UI_THEME_H__
