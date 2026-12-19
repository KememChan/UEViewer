#include "UITheme.h"
#include "GlWindow.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

namespace UITheme
{

struct ToastItem
{
	char message[256];
	ToastType type;
	float expireTime;
	float duration;
};

static const int MAX_TOASTS = 8;
static ToastItem GToasts[MAX_TOASTS];
static int GToastCount = 0;

void SetupTheme()
{
	ImGuiIO& io = ImGui::GetIO();
	float dpiScale = appGetWindowDpiScale(NULL);
	if (dpiScale < 1.0f) dpiScale = 1.0f;

	// Load Windows system font Segoe UI if not already loaded
	static bool bFontLoaded = false;
	if (!bFontLoaded)
	{
		ImFontConfig fontCfg;
		fontCfg.OversampleH = 2;
		fontCfg.OversampleV = 1;
		fontCfg.PixelSnapH = true;

		float baseFontSize = 15.0f * dpiScale;

		const char* fontPaths[] = {
			"C:\\Windows\\Fonts\\segoeui.ttf",
			"C:\\Windows\\Fonts\\tahoma.ttf",
			"C:\\Windows\\Fonts\\arial.ttf"
		};

		bool loaded = false;
		for (int i = 0; i < (int)ARRAY_COUNT(fontPaths); i++)
		{
			FILE* f = fopen(fontPaths[i], "rb");
			if (f)
			{
				fclose(f);
				io.Fonts->AddFontFromFileTTF(fontPaths[i], baseFontSize, &fontCfg);
				loaded = true;
				break;
			}
		}

		if (!loaded)
		{
			io.Fonts->AddFontDefault(&fontCfg);
		}

		bFontLoaded = true;
	}

	ImGuiStyle& style = ImGui::GetStyle();

	style.WindowRounding    = 6.0f * dpiScale;
	style.ChildRounding     = 5.0f * dpiScale;
	style.FrameRounding     = 5.0f * dpiScale;
	style.PopupRounding     = 6.0f * dpiScale;
	style.ScrollbarRounding = 4.0f * dpiScale;
	style.GrabRounding      = 4.0f * dpiScale;
	style.TabRounding       = 5.0f * dpiScale;

	style.WindowBorderSize  = 1.0f;
	style.ChildBorderSize   = 1.0f;
	style.FrameBorderSize   = 1.0f;
	style.PopupBorderSize   = 1.0f;
	style.TabBorderSize     = 0.0f;

	style.WindowPadding     = ImVec2(10.0f * dpiScale, 10.0f * dpiScale);
	style.FramePadding      = ImVec2(10.0f * dpiScale, 5.0f * dpiScale);
	style.ItemSpacing       = ImVec2(8.0f * dpiScale, 6.0f * dpiScale);
	style.ItemInnerSpacing  = ImVec2(6.0f * dpiScale, 4.0f * dpiScale);
	style.CellPadding       = ImVec2(6.0f * dpiScale, 4.0f * dpiScale);
	style.ScrollbarSize     = 10.0f * dpiScale;
	style.GrabMinSize       = 10.0f * dpiScale;

	ImVec4* colors = style.Colors;
	colors[ImGuiCol_Text]                  = ImVec4(0.95f, 0.96f, 0.98f, 1.00f);
	colors[ImGuiCol_TextDisabled]          = ImVec4(0.45f, 0.48f, 0.54f, 1.00f);
	colors[ImGuiCol_WindowBg]              = ImVec4(0.07f, 0.08f, 0.10f, 0.98f);
	colors[ImGuiCol_ChildBg]               = ImVec4(0.09f, 0.10f, 0.12f, 0.85f);
	colors[ImGuiCol_PopupBg]               = ImVec4(0.10f, 0.11f, 0.14f, 0.98f);
	colors[ImGuiCol_Border]                = ImVec4(0.18f, 0.20f, 0.24f, 0.85f);
	colors[ImGuiCol_BorderShadow]          = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);
	colors[ImGuiCol_FrameBg]               = ImVec4(0.12f, 0.13f, 0.16f, 1.00f);
	colors[ImGuiCol_FrameBgHovered]        = ImVec4(0.16f, 0.18f, 0.22f, 1.00f);
	colors[ImGuiCol_FrameBgActive]         = ImVec4(0.20f, 0.22f, 0.28f, 1.00f);
	colors[ImGuiCol_TitleBg]               = ImVec4(0.08f, 0.09f, 0.11f, 1.00f);
	colors[ImGuiCol_TitleBgActive]         = ImVec4(0.10f, 0.11f, 0.13f, 1.00f);
	colors[ImGuiCol_TitleBgCollapsed]      = ImVec4(0.08f, 0.09f, 0.11f, 0.75f);
	colors[ImGuiCol_MenuBarBg]             = ImVec4(0.08f, 0.09f, 0.11f, 1.00f);
	colors[ImGuiCol_ScrollbarBg]           = ImVec4(0.08f, 0.09f, 0.11f, 0.50f);
	colors[ImGuiCol_ScrollbarGrab]         = ImVec4(0.22f, 0.25f, 0.31f, 0.80f);
	colors[ImGuiCol_ScrollbarGrabHovered]  = ImVec4(0.30f, 0.34f, 0.42f, 0.90f);
	colors[ImGuiCol_ScrollbarGrabActive]   = ImVec4(0.38f, 0.44f, 0.54f, 1.00f);
	colors[ImGuiCol_CheckMark]             = ImVec4(0.22f, 0.54f, 0.98f, 1.00f);
	colors[ImGuiCol_SliderGrab]            = ImVec4(0.22f, 0.54f, 0.98f, 1.00f);
	colors[ImGuiCol_SliderGrabActive]      = ImVec4(0.30f, 0.62f, 1.00f, 1.00f);
	colors[ImGuiCol_Button]                = ImVec4(0.14f, 0.16f, 0.20f, 1.00f);
	colors[ImGuiCol_ButtonHovered]         = ImVec4(0.20f, 0.23f, 0.29f, 1.00f);
	colors[ImGuiCol_ButtonActive]          = ImVec4(0.16f, 0.38f, 0.68f, 1.00f);
	colors[ImGuiCol_Header]                = ImVec4(0.16f, 0.28f, 0.44f, 0.65f);
	colors[ImGuiCol_HeaderHovered]         = ImVec4(0.20f, 0.34f, 0.52f, 0.80f);
	colors[ImGuiCol_HeaderActive]          = ImVec4(0.22f, 0.48f, 0.80f, 0.95f);
	colors[ImGuiCol_Separator]             = ImVec4(0.18f, 0.20f, 0.24f, 0.85f);
	colors[ImGuiCol_SeparatorHovered]      = ImVec4(0.25f, 0.35f, 0.50f, 1.00f);
	colors[ImGuiCol_SeparatorActive]       = ImVec4(0.22f, 0.54f, 0.98f, 1.00f);
	colors[ImGuiCol_ResizeGrip]            = ImVec4(0.20f, 0.23f, 0.29f, 0.30f);
	colors[ImGuiCol_ResizeGripHovered]     = ImVec4(0.25f, 0.38f, 0.58f, 0.70f);
	colors[ImGuiCol_ResizeGripActive]      = ImVec4(0.22f, 0.54f, 0.98f, 0.95f);
	colors[ImGuiCol_Tab]                   = ImVec4(0.10f, 0.11f, 0.14f, 1.00f);
	colors[ImGuiCol_TabHovered]            = ImVec4(0.18f, 0.24f, 0.34f, 1.00f);
	colors[ImGuiCol_TabActive]             = ImVec4(0.14f, 0.20f, 0.30f, 1.00f);
	colors[ImGuiCol_TabUnfocused]          = ImVec4(0.08f, 0.09f, 0.11f, 1.00f);
	colors[ImGuiCol_TabUnfocusedActive]    = ImVec4(0.12f, 0.16f, 0.22f, 1.00f);
	colors[ImGuiCol_TableHeaderBg]         = ImVec4(0.10f, 0.11f, 0.14f, 1.00f);
	colors[ImGuiCol_TableBorderStrong]     = ImVec4(0.18f, 0.20f, 0.24f, 1.00f);
	colors[ImGuiCol_TableBorderLight]      = ImVec4(0.14f, 0.15f, 0.18f, 0.80f);
	colors[ImGuiCol_TableRowBg]            = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);
	colors[ImGuiCol_TableRowBgAlt]         = ImVec4(1.00f, 1.00f, 1.00f, 0.02f);
	colors[ImGuiCol_ModalWindowDimBg]      = ImVec4(0.03f, 0.03f, 0.05f, 0.75f);
}

void DrawBadge(const char* label, const ImVec4& color, const ImVec4& textColor)
{
	ImDrawList* drawList = ImGui::GetWindowDrawList();
	ImVec2 textSize = ImGui::CalcTextSize(label);
	ImVec2 pos = ImGui::GetCursorScreenPos();
	float padX = 6.0f;
	float padY = 2.0f;
	ImVec2 rectMin = pos;
	ImVec2 rectMax = ImVec2(pos.x + textSize.x + padX * 2, pos.y + textSize.y + padY * 2);

	drawList->AddRectFilled(rectMin, rectMax, ImGui::ColorConvertFloat4ToU32(color), 4.0f);
	drawList->AddText(ImVec2(pos.x + padX, pos.y + padY), ImGui::ColorConvertFloat4ToU32(textColor), label);

	ImGui::Dummy(ImVec2(textSize.x + padX * 2, textSize.y + padY * 2));
}

void DrawPillBadge(const char* text, const ImVec4& bg, const ImVec4& fg)
{
	ImDrawList* drawList = ImGui::GetWindowDrawList();
	ImVec2 textSize = ImGui::CalcTextSize(text);
	ImVec2 pos = ImGui::GetCursorScreenPos();
	float padX = 8.0f;
	float padY = 3.0f;
	ImVec2 rectMin = pos;
	ImVec2 rectMax = ImVec2(pos.x + textSize.x + padX * 2.0f, pos.y + textSize.y + padY * 2.0f);
	float rounding = (rectMax.y - rectMin.y) * 0.5f;

	drawList->AddRectFilled(rectMin, rectMax, ImGui::ColorConvertFloat4ToU32(bg), rounding);
	drawList->AddRect(rectMin, rectMax, ImGui::ColorConvertFloat4ToU32(ImVec4(fg.x, fg.y, fg.z, 0.25f)), rounding, 0, 1.0f);
	drawList->AddText(ImVec2(pos.x + padX, pos.y + padY), ImGui::ColorConvertFloat4ToU32(fg), text);

	ImGui::Dummy(ImVec2(textSize.x + padX * 2.0f, textSize.y + padY * 2.0f));
}

bool DrawTabPill(const char* label, bool bSelected, const ImVec2& size)
{
	ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 5.0f);
	if (bSelected)
	{
		ImGui::PushStyleColor(ImGuiCol_Button, Colors::PrimaryBg);
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Colors::PrimaryBg);
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, Colors::Primary);
		ImGui::PushStyleColor(ImGuiCol_Text, Colors::Primary);
	}
	else
	{
		ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Colors::FrameHover);
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, Colors::FrameActive);
		ImGui::PushStyleColor(ImGuiCol_Text, Colors::TextMuted);
	}
	bool clicked = ImGui::Button(label, size);
	ImGui::PopStyleColor(4);
	ImGui::PopStyleVar();
	return clicked;
}

void DrawBreadcrumbs(const char* fullPath)
{
	if (!fullPath || !fullPath[0])
	{
		ImGui::TextColored(Colors::TextMuted, "Root");
		return;
	}

	char buf[512];
	appStrncpyz(buf, fullPath, sizeof(buf));
	char* token = strtok(buf, "/\\");
	bool bFirst = true;

	while (token)
	{
		if (!bFirst)
		{
			ImGui::SameLine(0, 4.0f);
			DrawVectorIconInline(ICON_CHEVRON_RIGHT, 10.0f, ImGui::ColorConvertFloat4ToU32(Colors::TextMuted));
			ImGui::SameLine(0, 4.0f);
		}
		bFirst = false;

		ImGui::TextColored(Colors::TextBright, "%s", token);
		token = strtok(NULL, "/\\");
	}
}

void DrawStatusPill(const char* label, bool active)
{
	ImVec4 color = active ? Colors::Success : Colors::TextMuted;
	DrawBadge(label, ImVec4(color.x * 0.3f, color.y * 0.3f, color.z * 0.3f, 0.8f), color);
}

bool DrawSearchBar(const char* id, char* buffer, size_t bufferSize, const char* hint)
{
	ImGui::PushID(id);
	ImGui::PushItemWidth(-1.0f);

	bool changed = ImGui::InputTextWithHint("##search", hint, buffer, bufferSize);

	if (buffer[0] != '\0')
	{
		ImGui::SameLine();
		ImGui::SetCursorPosX(ImGui::GetCursorPosX() - 26.0f);
		if (DrawIconButton("##clearSearch", ICON_CLOSE, ImVec2(20.0f, 20.0f), "Clear search"))
		{
			buffer[0] = '\0';
			changed = true;
		}
	}

	ImGui::PopItemWidth();
	ImGui::PopID();
	return changed;
}

void DrawSectionHeader(const char* title, const char* subtitle)
{
	ImGui::Spacing();
	ImGui::TextColored(Colors::TextBright, "%s", title);
	if (subtitle && subtitle[0])
	{
		ImGui::SameLine();
		ImGui::TextColored(Colors::TextMuted, "(%s)", subtitle);
	}
	ImGui::Separator();
	ImGui::Spacing();
}

bool DrawPrimaryButton(const char* label, const ImVec2& size)
{
	ImGui::PushStyleColor(ImGuiCol_Button, Colors::Primary);
	ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Colors::PrimaryHover);
	ImGui::PushStyleColor(ImGuiCol_ButtonActive, Colors::PrimaryActive);
	bool clicked = ImGui::Button(label, size);
	ImGui::PopStyleColor(3);
	return clicked;
}

bool DrawDangerButton(const char* label, const ImVec2& size)
{
	ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.65f, 0.20f, 0.20f, 1.0f));
	ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.80f, 0.25f, 0.25f, 1.0f));
	ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.50f, 0.15f, 0.15f, 1.0f));
	bool clicked = ImGui::Button(label, size);
	ImGui::PopStyleColor(3);
	return clicked;
}

void DrawCaptionButtons(const ImVec2& startPos, float width, float height,
                        bool bCanMinimize, bool bCanMaximize, bool bCanClose,
                        bool* pOutClose, bool* pOutMinimize, bool* pOutMaximize)
{
	ImDrawList* drawList = ImGui::GetWindowDrawList();
	float curX = startPos.x;
	float curY = startPos.y;
	float btnW = width;
	float btnH = height;

	// Minimize Button
	if (bCanMinimize)
	{
		ImGui::SetCursorScreenPos(ImVec2(curX, curY));
		if (ImGui::InvisibleButton("##capMin", ImVec2(btnW, btnH)))
		{
			if (pOutMinimize) *pOutMinimize = true;
			else if (GCurrentApp) GCurrentApp->MinimizeWindow();
		}
		bool hovered = ImGui::IsItemHovered();
		bool active = ImGui::IsItemActive();

		if (active)
			drawList->AddRectFilled(ImVec2(curX, curY), ImVec2(curX + btnW, curY + btnH), IM_COL32(35, 40, 50, 255));
		else if (hovered)
			drawList->AddRectFilled(ImVec2(curX, curY), ImVec2(curX + btnW, curY + btnH), IM_COL32(50, 56, 68, 255));

		float midX = curX + btnW * 0.5f;
		float midY = curY + btnH * 0.5f + 1.0f;
		drawList->AddLine(ImVec2(midX - 5.0f, midY), ImVec2(midX + 5.0f, midY), IM_COL32(220, 224, 230, 255), 1.2f);

		curX += btnW;
	}

	// Maximize / Restore Button
	if (bCanMaximize)
	{
		ImGui::SetCursorScreenPos(ImVec2(curX, curY));
		if (ImGui::InvisibleButton("##capMax", ImVec2(btnW, btnH)))
		{
			if (pOutMaximize) *pOutMaximize = true;
			else if (GCurrentApp) GCurrentApp->ToggleMaximize();
		}
		bool hovered = ImGui::IsItemHovered();
		bool active = ImGui::IsItemActive();

		if (active)
			drawList->AddRectFilled(ImVec2(curX, curY), ImVec2(curX + btnW, curY + btnH), IM_COL32(35, 40, 50, 255));
		else if (hovered)
			drawList->AddRectFilled(ImVec2(curX, curY), ImVec2(curX + btnW, curY + btnH), IM_COL32(50, 56, 68, 255));

		bool isMax = (GCurrentApp && GCurrentApp->IsWindowMaximized());
		float midX = curX + btnW * 0.5f;
		float midY = curY + btnH * 0.5f;

		if (isMax)
		{
			// Restore icon: two overlapping rectangles
			drawList->AddRect(ImVec2(midX - 2.0f, midY - 5.0f), ImVec2(midX + 5.0f, midY + 2.0f), IM_COL32(220, 224, 230, 255), 0.0f, 0, 1.2f);
			drawList->AddRectFilled(ImVec2(midX - 5.0f, midY - 2.0f), ImVec2(midX + 2.0f, midY + 5.0f), IM_COL32(20, 23, 28, 255));
			drawList->AddRect(ImVec2(midX - 5.0f, midY - 2.0f), ImVec2(midX + 2.0f, midY + 5.0f), IM_COL32(220, 224, 230, 255), 0.0f, 0, 1.2f);
		}
		else
		{
			// Maximize icon: single rectangle
			drawList->AddRect(ImVec2(midX - 4.5f, midY - 4.5f), ImVec2(midX + 4.5f, midY + 4.5f), IM_COL32(220, 224, 230, 255), 0.0f, 0, 1.2f);
		}

		curX += btnW;
	}

	// Close Button
	if (bCanClose)
	{
		ImGui::SetCursorScreenPos(ImVec2(curX, curY));
		if (ImGui::InvisibleButton("##capClose", ImVec2(btnW, btnH)))
		{
			if (pOutClose) *pOutClose = true;
			else if (GCurrentApp) GCurrentApp->Exit();
		}
		bool hovered = ImGui::IsItemHovered();
		bool active = ImGui::IsItemActive();

		if (active)
			drawList->AddRectFilled(ImVec2(curX, curY), ImVec2(curX + btnW, curY + btnH), IM_COL32(232, 17, 35, 255));
		else if (hovered)
			drawList->AddRectFilled(ImVec2(curX, curY), ImVec2(curX + btnW, curY + btnH), IM_COL32(196, 43, 28, 255));

		// Draw close icon (diagonal cross)
		float midX = curX + btnW * 0.5f;
		float midY = curY + btnH * 0.5f;
		ImU32 iconColor = (hovered || active) ? IM_COL32(255, 255, 255, 255) : IM_COL32(220, 224, 230, 255);
		drawList->AddLine(ImVec2(midX - 4.5f, midY - 4.5f), ImVec2(midX + 4.5f, midY + 4.5f), iconColor, 1.2f);
		drawList->AddLine(ImVec2(midX + 4.5f, midY - 4.5f), ImVec2(midX - 4.5f, midY + 4.5f), iconColor, 1.2f);
	}
}

bool DrawWindowTitleBar(const char* title, bool bCanMinimize, bool bCanMaximize, bool bCanClose,
                        bool* pOutClose, bool* pOutMinimize, bool* pOutMaximize)
{
	ImDrawList* drawList = ImGui::GetWindowDrawList();
	ImVec2 winPos = ImGui::GetWindowPos();
	float winWidth = ImGui::GetWindowWidth();
	const float barHeight = 32.0f;

	// Background of custom titlebar
	ImVec2 pMin = winPos;
	ImVec2 pMax = ImVec2(winPos.x + winWidth, winPos.y + barHeight);
	drawList->AddRectFilled(pMin, pMax, IM_COL32(24, 25, 28, 255));
	drawList->AddLine(ImVec2(pMin.x, pMax.y), ImVec2(pMax.x, pMax.y), IM_COL32(40, 44, 52, 220), 1.0f);

	// Double-click empty titlebar area to maximize/restore
	float btnWidth = 44.0f;
	int numButtons = (bCanMinimize ? 1 : 0) + (bCanMaximize ? 1 : 0) + (bCanClose ? 1 : 0);
	float totalBtnWidth = numButtons * btnWidth;

	if (bCanMaximize && ImGui::IsMouseDoubleClicked(0))
	{
		ImVec2 mousePos = ImGui::GetMousePos();
		if (mousePos.x >= pMin.x && mousePos.x < pMax.x - totalBtnWidth &&
		    mousePos.y >= pMin.y && mousePos.y < pMax.y)
		{
			if (pOutMaximize) *pOutMaximize = true;
			else if (GCurrentApp) GCurrentApp->ToggleMaximize();
		}
	}

	// Left: App Logo Badge + Title
	ImGui::SetCursorPos(ImVec2(10.0f, 5.0f));
	DrawBadge("UE", Colors::Primary, ImVec4(1, 1, 1, 1));
	ImGui::SameLine(0, 8.0f);

	ImGui::SetCursorPosY(6.0f);
	ImGui::TextColored(Colors::TextBright, "%s", title ? title : "UE Viewer");

	// Right: Window Control Buttons
	float startBtnX = winPos.x + winWidth - totalBtnWidth;
	bool bCloseClicked = false;
	DrawCaptionButtons(ImVec2(startBtnX, winPos.y), btnWidth, barHeight,
	                   bCanMinimize, bCanMaximize, bCanClose,
	                   &bCloseClicked, pOutMinimize, pOutMaximize);

	if (pOutClose && bCloseClicked) *pOutClose = true;

	// Advance cursor below the title bar
	ImGui::SetCursorPosY(barHeight + 6.0f);

	return bCloseClicked;
}

// ----------------------------------------------------------------------------
// Vector Icons Implementation
// ----------------------------------------------------------------------------

void DrawVectorIcon(ImDrawList* drawList, EIcon icon, const ImVec2& center, float size, ImU32 color)
{
	float r = size * 0.5f;

	switch (icon)
	{
	case ICON_PLAY:
	{
		ImVec2 p1(center.x - r * 0.55f, center.y - r * 0.75f);
		ImVec2 p2(center.x + r * 0.75f, center.y);
		ImVec2 p3(center.x - r * 0.55f, center.y + r * 0.75f);
		drawList->AddTriangleFilled(p1, p2, p3, color);
		break;
	}
	case ICON_PAUSE:
	{
		float barW = max(2.0f, r * 0.38f);
		float barH = r * 1.45f;
		float gap = r * 0.30f;
		drawList->AddRectFilled(ImVec2(center.x - gap - barW, center.y - barH * 0.5f), ImVec2(center.x - gap, center.y + barH * 0.5f), color, 1.0f);
		drawList->AddRectFilled(ImVec2(center.x + gap, center.y - barH * 0.5f), ImVec2(center.x + gap + barW, center.y + barH * 0.5f), color, 1.0f);
		break;
	}
	case ICON_STEP_FORWARD:
	{
		ImVec2 p1(center.x - r * 0.45f, center.y - r * 0.65f);
		ImVec2 p2(center.x + r * 0.65f, center.y);
		ImVec2 p3(center.x - r * 0.45f, center.y + r * 0.65f);
		drawList->AddTriangleFilled(p1, p2, p3, color);
		break;
	}
	case ICON_STEP_BACK:
	{
		ImVec2 p1(center.x + r * 0.45f, center.y - r * 0.65f);
		ImVec2 p2(center.x - r * 0.65f, center.y);
		ImVec2 p3(center.x + r * 0.45f, center.y + r * 0.65f);
		drawList->AddTriangleFilled(p1, p2, p3, color);
		break;
	}
	case ICON_FIRST_FRAME:
	{
		float barW = max(1.8f, r * 0.26f);
		drawList->AddRectFilled(ImVec2(center.x - r * 0.80f, center.y - r * 0.75f), ImVec2(center.x - r * 0.80f + barW, center.y + r * 0.75f), color, 0.8f);
		ImVec2 p1(center.x + r * 0.75f, center.y - r * 0.68f);
		ImVec2 p2(center.x - r * 0.30f, center.y);
		ImVec2 p3(center.x + r * 0.75f, center.y + r * 0.68f);
		drawList->AddTriangleFilled(p1, p2, p3, color);
		break;
	}
	case ICON_LAST_FRAME:
	{
		float barW = max(1.8f, r * 0.26f);
		ImVec2 p1(center.x - r * 0.75f, center.y - r * 0.68f);
		ImVec2 p2(center.x + r * 0.30f, center.y);
		ImVec2 p3(center.x - r * 0.75f, center.y + r * 0.68f);
		drawList->AddTriangleFilled(p1, p2, p3, color);
		drawList->AddRectFilled(ImVec2(center.x + r * 0.80f - barW, center.y - r * 0.75f), ImVec2(center.x + r * 0.80f, center.y + r * 0.75f), color, 0.8f);
		break;
	}
	case ICON_CHEVRON_LEFT:
	{
		ImVec2 pts[3] = { ImVec2(center.x + r * 0.35f, center.y - r * 0.55f), ImVec2(center.x - r * 0.35f, center.y), ImVec2(center.x + r * 0.35f, center.y + r * 0.55f) };
		drawList->AddPolyline(pts, 3, color, false, 1.8f);
		break;
	}
	case ICON_CHEVRON_RIGHT:
	{
		ImVec2 pts[3] = { ImVec2(center.x - r * 0.35f, center.y - r * 0.55f), ImVec2(center.x + r * 0.35f, center.y), ImVec2(center.x - r * 0.35f, center.y + r * 0.55f) };
		drawList->AddPolyline(pts, 3, color, false, 1.8f);
		break;
	}
	case ICON_CHEVRON_UP:
	{
		ImVec2 pts[3] = { ImVec2(center.x - r * 0.55f, center.y + r * 0.35f), ImVec2(center.x, center.y - r * 0.35f), ImVec2(center.x + r * 0.55f, center.y + r * 0.35f) };
		drawList->AddPolyline(pts, 3, color, false, 1.8f);
		break;
	}
	case ICON_CHEVRON_DOWN:
	{
		ImVec2 pts[3] = { ImVec2(center.x - r * 0.55f, center.y - r * 0.35f), ImVec2(center.x, center.y + r * 0.35f), ImVec2(center.x + r * 0.55f, center.y - r * 0.35f) };
		drawList->AddPolyline(pts, 3, color, false, 1.8f);
		break;
	}
	case ICON_EXPAND_ALL:
	{
		ImVec2 p1[3] = { ImVec2(center.x - r * 0.50f, center.y - r * 0.45f), ImVec2(center.x, center.y - r * 0.05f), ImVec2(center.x + r * 0.50f, center.y - r * 0.45f) };
		ImVec2 p2[3] = { ImVec2(center.x - r * 0.50f, center.y + r * 0.05f), ImVec2(center.x, center.y + r * 0.45f), ImVec2(center.x + r * 0.50f, center.y + r * 0.45f) };
		drawList->AddPolyline(p1, 3, color, false, 1.5f);
		drawList->AddPolyline(p2, 3, color, false, 1.5f);
		break;
	}
	case ICON_COLLAPSE_ALL:
	{
		ImVec2 p1[3] = { ImVec2(center.x - r * 0.50f, center.y - r * 0.05f), ImVec2(center.x, center.y - r * 0.45f), ImVec2(center.x + r * 0.50f, center.y - r * 0.05f) };
		ImVec2 p2[3] = { ImVec2(center.x - r * 0.50f, center.y + r * 0.45f), ImVec2(center.x, center.y + r * 0.05f), ImVec2(center.x + r * 0.50f, center.y + r * 0.45f) };
		drawList->AddPolyline(p1, 3, color, false, 1.5f);
		drawList->AddPolyline(p2, 3, color, false, 1.5f);
		break;
	}
	case ICON_ROOT:
	{
		ImVec2 r1(center.x, center.y - r * 0.75f);
		ImVec2 r2(center.x + r * 0.70f, center.y - r * 0.05f);
		ImVec2 r3(center.x - r * 0.70f, center.y - r * 0.05f);
		drawList->AddTriangleFilled(r1, r2, r3, color);
		drawList->AddRectFilled(ImVec2(center.x - r * 0.50f, center.y - r * 0.05f), ImVec2(center.x + r * 0.50f, center.y + r * 0.70f), color, 1.0f);
		drawList->AddRectFilled(ImVec2(center.x - r * 0.20f, center.y + r * 0.20f), ImVec2(center.x + r * 0.20f, center.y + r * 0.70f), IM_COL32(18, 20, 24, 255), 0.5f);
		break;
	}
	case ICON_FOLDER:
	{
		drawList->AddRectFilled(ImVec2(center.x - r * 0.80f, center.y - r * 0.65f), ImVec2(center.x - r * 0.15f, center.y - r * 0.20f), color, 1.0f);
		drawList->AddRectFilled(ImVec2(center.x - r * 0.80f, center.y - r * 0.35f), ImVec2(center.x + r * 0.80f, center.y + r * 0.65f), color, 1.5f);
		break;
	}
	case ICON_FOLDER_OPEN:
	{
		drawList->AddRectFilled(ImVec2(center.x - r * 0.80f, center.y - r * 0.70f), ImVec2(center.x - r * 0.15f, center.y - r * 0.25f), color, 1.0f);
		drawList->AddRectFilled(ImVec2(center.x - r * 0.80f, center.y - r * 0.40f), ImVec2(center.x + r * 0.65f, center.y + r * 0.40f), IM_COL32(210, 165, 75, 200), 1.5f);
		ImVec2 flap[4] = {
			ImVec2(center.x - r * 0.90f, center.y + r * 0.65f),
			ImVec2(center.x - r * 0.65f, center.y - r * 0.10f),
			ImVec2(center.x + r * 0.85f, center.y - r * 0.10f),
			ImVec2(center.x + r * 0.65f, center.y + r * 0.65f)
		};
		drawList->AddConvexPolyFilled(flap, 4, color);
		break;
	}
	case ICON_CHECK:
	{
		ImVec2 pts[3] = {
			ImVec2(center.x - r * 0.65f, center.y + r * 0.05f),
			ImVec2(center.x - r * 0.15f, center.y + r * 0.55f),
			ImVec2(center.x + r * 0.75f, center.y - r * 0.55f)
		};
		drawList->AddPolyline(pts, 3, color, false, 2.0f);
		break;
	}
	case ICON_WARNING:
	{
		ImVec2 pTop(center.x, center.y - r * 0.85f);
		ImVec2 pRight(center.x + r * 0.85f, center.y + r * 0.75f);
		ImVec2 pLeft(center.x - r * 0.85f, center.y + r * 0.75f);
		drawList->AddTriangle(pTop, pRight, pLeft, color, 1.6f);
		drawList->AddLine(ImVec2(center.x, center.y - r * 0.35f), ImVec2(center.x, center.y + r * 0.18f), color, 1.8f);
		drawList->AddCircleFilled(ImVec2(center.x, center.y + r * 0.50f), 1.2f, color);
		break;
	}
	case ICON_ERROR:
	{
		drawList->AddCircle(center, r * 0.85f, color, 16, 1.5f);
		float d = r * 0.40f;
		drawList->AddLine(ImVec2(center.x - d, center.y - d), ImVec2(center.x + d, center.y + d), color, 1.8f);
		drawList->AddLine(ImVec2(center.x + d, center.y - d), ImVec2(center.x - d, center.y + d), color, 1.8f);
		break;
	}
	case ICON_INFO:
	{
		drawList->AddCircle(center, r * 0.85f, color, 16, 1.5f);
		drawList->AddCircleFilled(ImVec2(center.x, center.y - r * 0.38f), 1.2f, color);
		drawList->AddLine(ImVec2(center.x, center.y - r * 0.08f), ImVec2(center.x, center.y + r * 0.48f), color, 1.8f);
		break;
	}
	case ICON_CLOSE:
	{
		float d = r * 0.55f;
		drawList->AddLine(ImVec2(center.x - d, center.y - d), ImVec2(center.x + d, center.y + d), color, 1.5f);
		drawList->AddLine(ImVec2(center.x + d, center.y - d), ImVec2(center.x - d, center.y + d), color, 1.5f);
		break;
	}
	default:
		break;
	}
}

void DrawVectorIconInline(EIcon icon, float size, ImU32 color)
{
	if (color == 0)
		color = ImGui::GetColorU32(ImGuiCol_Text);

	ImDrawList* drawList = ImGui::GetWindowDrawList();
	ImVec2 pos = ImGui::GetCursorScreenPos();
	float lineHeight = ImGui::GetTextLineHeight();
	ImVec2 center(pos.x + size * 0.5f, pos.y + lineHeight * 0.5f);
	DrawVectorIcon(drawList, icon, center, size, color);
	ImGui::Dummy(ImVec2(size, lineHeight));
}

bool DrawIconButton(const char* str_id, EIcon icon, const ImVec2& size, const char* tooltip, bool bActive)
{
	ImVec2 btnSize = size;
	if (btnSize.x <= 0.0f) btnSize.x = 28.0f;
	if (btnSize.y <= 0.0f) btnSize.y = 26.0f;

	ImVec2 pos = ImGui::GetCursorScreenPos();
	bool clicked = ImGui::InvisibleButton(str_id, btnSize);
	bool hovered = ImGui::IsItemHovered();
	bool active = ImGui::IsItemActive();

	ImDrawList* drawList = ImGui::GetWindowDrawList();
	ImU32 bgCol;
	ImU32 borderCol;
	ImU32 iconCol;

	if (active || bActive)
	{
		bgCol = ImGui::ColorConvertFloat4ToU32(Colors::PrimaryBg);
		borderCol = ImGui::ColorConvertFloat4ToU32(Colors::Primary);
		iconCol = ImGui::ColorConvertFloat4ToU32(Colors::PrimaryHover);
	}
	else if (hovered)
	{
		bgCol = ImGui::ColorConvertFloat4ToU32(Colors::FrameHover);
		borderCol = ImGui::ColorConvertFloat4ToU32(Colors::BorderSubtle);
		iconCol = ImGui::ColorConvertFloat4ToU32(Colors::TextBright);
	}
	else
	{
		bgCol = ImGui::ColorConvertFloat4ToU32(Colors::FrameBg);
		borderCol = IM_COL32(40, 44, 52, 160);
		iconCol = ImGui::ColorConvertFloat4ToU32(Colors::TextMuted);
	}

	drawList->AddRectFilled(pos, ImVec2(pos.x + btnSize.x, pos.y + btnSize.y), bgCol, 4.0f);
	drawList->AddRect(pos, ImVec2(pos.x + btnSize.x, pos.y + btnSize.y), borderCol, 4.0f, 0, 1.0f);

	float iconSize = min(btnSize.x, btnSize.y) * 0.55f;
	ImVec2 center(pos.x + btnSize.x * 0.5f, pos.y + btnSize.y * 0.5f);
	DrawVectorIcon(drawList, icon, center, iconSize, iconCol);

	if (tooltip && hovered)
	{
		ImGui::SetTooltip("%s", tooltip);
	}

	return clicked;
}

bool DrawIconTextButton(const char* str_id, EIcon icon, const char* label, const ImVec2& size, const char* tooltip)
{
	ImVec2 textSize = ImGui::CalcTextSize(label ? label : "");
	float padX = 8.0f;
	float padY = 4.0f;
	float iconSize = 13.0f;
	float iconSpacing = (label && label[0]) ? 6.0f : 0.0f;

	ImVec2 btnSize = size;
	if (btnSize.x <= 0.0f) btnSize.x = padX * 2.0f + (icon != ICON_NONE ? (iconSize + iconSpacing) : 0.0f) + textSize.x;
	if (btnSize.y <= 0.0f) btnSize.y = textSize.y + padY * 2.0f;
	if (btnSize.y < 26.0f) btnSize.y = 26.0f;

	ImVec2 pos = ImGui::GetCursorScreenPos();
	bool clicked = ImGui::InvisibleButton(str_id, btnSize);
	bool hovered = ImGui::IsItemHovered();
	bool active = ImGui::IsItemActive();

	ImDrawList* drawList = ImGui::GetWindowDrawList();
	ImU32 bgCol = active ? ImGui::ColorConvertFloat4ToU32(Colors::PrimaryBg) :
	              (hovered ? ImGui::ColorConvertFloat4ToU32(Colors::FrameHover) :
	                         ImGui::ColorConvertFloat4ToU32(Colors::FrameBg));
	ImU32 borderCol = (active || hovered) ? ImGui::ColorConvertFloat4ToU32(Colors::BorderSubtle) : IM_COL32(40, 44, 52, 160);
	ImU32 iconCol = (active || hovered) ? ImGui::ColorConvertFloat4ToU32(Colors::TextBright) : ImGui::ColorConvertFloat4ToU32(Colors::TextMuted);
	ImU32 textCol = (active || hovered) ? ImGui::ColorConvertFloat4ToU32(Colors::TextBright) : ImGui::ColorConvertFloat4ToU32(Colors::TextMuted);

	drawList->AddRectFilled(pos, ImVec2(pos.x + btnSize.x, pos.y + btnSize.y), bgCol, 4.0f);
	drawList->AddRect(pos, ImVec2(pos.x + btnSize.x, pos.y + btnSize.y), borderCol, 4.0f, 0, 1.0f);

	float curX = pos.x + padX;
	if (icon != ICON_NONE)
	{
		ImVec2 iconCenter(curX + iconSize * 0.5f, pos.y + btnSize.y * 0.5f);
		DrawVectorIcon(drawList, icon, iconCenter, iconSize, iconCol);
		curX += iconSize + iconSpacing;
	}

	if (label && label[0])
	{
		float textY = pos.y + (btnSize.y - textSize.y) * 0.5f;
		drawList->AddText(ImVec2(curX, textY), textCol, label);
	}

	if (tooltip && hovered)
	{
		ImGui::SetTooltip("%s", tooltip);
	}

	return clicked;
}

void DrawAlertHeader(EIcon icon, const char* title, const ImVec4& color)
{
	DrawVectorIconInline(icon, 18.0f, ImGui::ColorConvertFloat4ToU32(color));
	ImGui::SameLine(0, 8.0f);
	ImGui::TextColored(color, "%s", title);
}

void DrawFPSBadge(float fps, float frameTimeMs, bool bDetailed)
{
	if (fps < 0.0f) fps = 0.0f;
	if (frameTimeMs <= 0.0f) frameTimeMs = (fps > 0.0f) ? (1000.0f / fps) : 0.0f;

	ImVec4 col;
	if (fps >= 55.0f) col = Colors::Success;
	else if (fps >= 30.0f) col = Colors::Warning;
	else col = Colors::Error;

	char text[64];
	if (bDetailed)
		snprintf(text, sizeof(text), "%.0f FPS (%.1f ms)", fps, frameTimeMs);
	else
		snprintf(text, sizeof(text), "%.0f FPS", fps);

	ImDrawList* drawList = ImGui::GetWindowDrawList();
	ImVec2 textSize = ImGui::CalcTextSize(text);
	ImVec2 pos = ImGui::GetCursorScreenPos();

	float dotRadius = 3.5f;
	float padX = 8.0f;
	float padY = 3.0f;
	float totalW = padX + dotRadius * 2.0f + 6.0f + textSize.x + padX;
	float totalH = textSize.y + padY * 2.0f;
	float rounding = totalH * 0.5f;

	ImVec2 pMin = pos;
	ImVec2 pMax = ImVec2(pos.x + totalW, pos.y + totalH);

	drawList->AddRectFilled(pMin, pMax, IM_COL32(16, 18, 22, 230), rounding);
	drawList->AddRect(pMin, pMax, ImGui::ColorConvertFloat4ToU32(ImVec4(col.x, col.y, col.z, 0.40f)), rounding, 0, 1.0f);

	ImVec2 dotCenter(pos.x + padX + dotRadius, pos.y + totalH * 0.5f);
	drawList->AddCircleFilled(dotCenter, dotRadius, ImGui::ColorConvertFloat4ToU32(col));

	drawList->AddText(ImVec2(dotCenter.x + dotRadius + 6.0f, pos.y + padY), ImGui::ColorConvertFloat4ToU32(col), text);
	ImGui::Dummy(ImVec2(totalW, totalH));
}

void PushToast(const char* message, ToastType type, float durationSec)
{
	if (!message || !message[0]) return;

	// Shift existing if full
	if (GToastCount >= MAX_TOASTS)
	{
		for (int i = 0; i < MAX_TOASTS - 1; i++)
			GToasts[i] = GToasts[i + 1];
		GToastCount = MAX_TOASTS - 1;
	}

	ToastItem& item = GToasts[GToastCount++];
	appStrncpyz(item.message, message, sizeof(item.message));
	item.type = type;
	item.duration = durationSec;
	item.expireTime = (float)appMilliseconds() / 1000.0f + durationSec;
}

void PushToastFormatted(ToastType type, float durationSec, const char* fmt, ...)
{
	char buf[256];
	va_list argptr;
	va_start(argptr, fmt);
	vsnprintf(buf, sizeof(buf), fmt, argptr);
	va_end(argptr);
	PushToast(buf, type, durationSec);
}

void RenderToasts()
{
	if (GToastCount == 0) return;

	float now = (float)appMilliseconds() / 1000.0f;

	// Prune expired
	int writeIdx = 0;
	for (int i = 0; i < GToastCount; i++)
	{
		if (GToasts[i].expireTime > now)
		{
			if (writeIdx != i)
				GToasts[writeIdx] = GToasts[i];
			writeIdx++;
		}
	}
	GToastCount = writeIdx;
	if (GToastCount == 0) return;

	ImGuiIO& io = ImGui::GetIO();
	float viewportWidth = io.DisplaySize.x;
	float viewportHeight = io.DisplaySize.y;

	float toastWidth = 320.0f;
	float margin = 20.0f;
	float currentY = viewportHeight - margin;

	for (int i = GToastCount - 1; i >= 0; i--)
	{
		ToastItem& item = GToasts[i];
		float remaining = item.expireTime - now;
		float alpha = 1.0f;
		if (remaining < 0.5f)
			alpha = remaining / 0.5f;

		ImVec4 borderCol;
		EIcon iconType = ICON_INFO;
		switch (item.type)
		{
		case TOAST_SUCCESS:
			borderCol = Colors::Success;
			iconType = ICON_CHECK;
			break;
		case TOAST_WARNING:
			borderCol = Colors::Warning;
			iconType = ICON_WARNING;
			break;
		case TOAST_ERROR:
			borderCol = Colors::Error;
			iconType = ICON_ERROR;
			break;
		default:
			borderCol = Colors::Primary;
			iconType = ICON_INFO;
			break;
		}

		char toastId[32];
		snprintf(toastId, sizeof(toastId), "##toast_%d", i);

		ImGui::SetNextWindowPos(ImVec2(viewportWidth - toastWidth - margin, currentY), ImGuiCond_Always, ImVec2(0.0f, 1.0f));
		ImGui::SetNextWindowSize(ImVec2(toastWidth, 0.0f));
		ImGui::SetNextWindowBgAlpha(0.92f * alpha);

		ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(borderCol.x, borderCol.y, borderCol.z, borderCol.w * alpha));
		ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(Colors::TextBright.x, Colors::TextBright.y, Colors::TextBright.z, alpha));

		ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
		                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
		                         ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove;

		if (ImGui::Begin(toastId, NULL, flags))
		{
			DrawVectorIconInline(iconType, 16.0f, ImGui::ColorConvertFloat4ToU32(ImVec4(borderCol.x, borderCol.y, borderCol.z, alpha)));
			ImGui::SameLine(0, 8.0f);
			ImGui::TextWrapped("%s", item.message);
			currentY -= ImGui::GetWindowHeight() + 8.0f;
		}
		ImGui::End();

		ImGui::PopStyleColor(2);
	}
}

} // namespace UITheme
