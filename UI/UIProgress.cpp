#include "UIProgress.h"
#include "UITheme.h"
#include "UIManager.h"
#include "UIAutomation.h"
#include "GlWindow.h"
#include <SDL2/SDL.h>
#include "backends/imgui_impl_sdl2.h"
#include "backends/imgui_impl_opengl2.h"
#include "imgui_internal.h"
#include <GL/gl.h>

static UIProgressDialog* GActiveProgress = NULL;

UIProgressDialog* UIProgressDialog::GetActive()
{
	return GActiveProgress;
}

UIProgressDialog::UIProgressDialog()
:	CurrentIndex(0)
,	TotalItems(0)
,	LastTick(0)
,	bActive(false)
,	bCancelled(false)
{
	Title[0] = '\0';
	Description[0] = '\0';
	CurrentPackage[0] = '\0';
}

UIProgressDialog::~UIProgressDialog()
{
	CloseDialog();
}

void UIProgressDialog::Show(const char* title)
{
	appStrncpyz(Title, title ? title : "Please wait...", sizeof(Title));
	Description[0] = '\0';
	CurrentPackage[0] = '\0';
	CurrentIndex = 0;
	TotalItems = 0;
	bActive = true;
	bCancelled = false;
	LastTick = 0;
	StartTime = appMilliseconds();
	GActiveProgress = this;

	DrawFrame();
}

void UIProgressDialog::SetDescription(const char* text)
{
	if (text)
		appStrncpyz(Description, text, sizeof(Description));
	else
		Description[0] = '\0';
	if (bActive)
		DrawFrame();
}

void UIProgressDialog::CloseDialog()
{
	bActive = false;
	if (GActiveProgress == this)
		GActiveProgress = NULL;
}

bool UIProgressDialog::Progress(const char* package, int index, int total)
{
	if (bCancelled) return false;

	if (package)
		appStrncpyz(CurrentPackage, package, sizeof(CurrentPackage));
	CurrentIndex = index;
	TotalItems = total;

	int now = appMilliseconds();
	if (now - LastTick > 25 || index == total - 1)
	{
		LastTick = now;
		DrawFrame();
	}

	return !bCancelled;
}

bool UIProgressDialog::Tick()
{
	if (bCancelled) return false;

	int now = appMilliseconds();
	if (now - LastTick > 25)
	{
		LastTick = now;
		DrawFrame();
	}

	return !bCancelled;
}

void UIProgressDialog::DrawFrame()
{
	SDL_Window* window = SDL_GL_GetCurrentWindow();
	if (!window) return;

	// If called while an ImGui frame is already active, we must not invoke NewFrame/Render
	ImGuiContext* g = ImGui::GetCurrentContext();
	if (!g || g->WithinFrameScope) return;

	UIAutomation::Pump();

	// Process window events so the window doesn't freeze
	SDL_Event evt;
	while (SDL_PollEvent(&evt))
	{
		UIAutomation::OnRealInputEvent(&evt);
		ImGui_ImplSDL2_ProcessEvent(&evt);
		if (evt.type == SDL_QUIT)
		{
			bCancelled = true;
			break;
		}
		else if (evt.type == SDL_KEYDOWN && evt.key.keysym.sym == SDLK_ESCAPE)
		{
			bCancelled = true;
			break;
		}
	}

	if (bCancelled) return;

	UIManager::BeginFrame();

	RenderCurrent();

	ImGui::Render();

	int w, h;
	SDL_GetWindowSize(window, &w, &h);
	glViewport(0, 0, w, h);
	glClearColor(0.06f, 0.07f, 0.08f, 1.0f);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

	ImGui_ImplOpenGL2_RenderDrawData(ImGui::GetDrawData());
	UIAutomation::OnFrameRendered();
	SDL_GL_SwapWindow(window);
}

void UIProgressDialog::RenderCurrent()
{
	if (!GActiveProgress || !GActiveProgress->bActive) return;

	UIProgressDialog* dlg = GActiveProgress;
	ImGuiIO& io = ImGui::GetIO();
	ImDrawList* bgDrawList = ImGui::GetBackgroundDrawList();

	// Dim backdrop over any underlying window/canvas
	bgDrawList->AddRectFilled(ImVec2(0, 0), io.DisplaySize, IM_COL32(8, 10, 14, 210));

	const float cardWidth = 520.0f;
	ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(ImVec2(cardWidth, 0.0f));

	ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
	                         ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize |
	                         ImGuiWindowFlags_NoSavedSettings;

	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 12.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24.0f, 22.0f));
	ImGui::PushStyleColor(ImGuiCol_WindowBg, UITheme::Colors::SurfaceCard);
	ImGui::PushStyleColor(ImGuiCol_Border, UITheme::Colors::BorderSubtle);

	if (ImGui::Begin("##LoadingModal", NULL, flags))
	{
		ImDrawList* drawList = ImGui::GetWindowDrawList();

		// Clean modern header without circular spinner
		ImGui::TextColored(UITheme::Colors::TextBright, "%s", dlg->Title[0] ? dlg->Title : "Loading");
		if (dlg->Description[0])
		{
			ImGui::Spacing();
			ImGui::TextColored(UITheme::Colors::TextMuted, "%s", dlg->Description);
		}
		ImGui::Spacing();

		// Current Item / Active Archive Banner
		if (dlg->CurrentPackage[0])
		{
			ImVec2 itemBoxPos = ImGui::GetCursorScreenPos();
			float availW = ImGui::GetContentRegionAvail().x;
			ImVec2 itemBoxSize = ImVec2(availW, 28.0f);

			// Inset background
			drawList->AddRectFilled(itemBoxPos, ImVec2(itemBoxPos.x + itemBoxSize.x, itemBoxPos.y + itemBoxSize.y),
			                        ImGui::GetColorU32(UITheme::Colors::FrameBg), 6.0f);
			drawList->AddRect(itemBoxPos, ImVec2(itemBoxPos.x + itemBoxSize.x, itemBoxPos.y + itemBoxSize.y),
			                  ImGui::GetColorU32(UITheme::Colors::BorderSubtle), 6.0f);

			// Small vector folder icon
			ImVec2 iconPos = ImVec2(itemBoxPos.x + 14.0f, itemBoxPos.y + 14.0f);
			UITheme::DrawVectorIcon(drawList, UITheme::ICON_FOLDER, iconPos, 11.0f, ImGui::GetColorU32(UITheme::Colors::Primary));

			// Middle truncate if too long
			char shortPkg[100];
			const char* pkgName = dlg->CurrentPackage;
			int pkgLen = strlen(pkgName);
			if (pkgLen > 54)
			{
				snprintf(shortPkg, sizeof(shortPkg), "...%s", pkgName + (pkgLen - 51));
			}
			else
			{
				appStrncpyz(shortPkg, pkgName, sizeof(shortPkg));
			}

			ImGui::SetCursorScreenPos(ImVec2(itemBoxPos.x + 28.0f, itemBoxPos.y + 5.0f));
			ImGui::TextColored(UITheme::Colors::TextBright, "%s", shortPkg);

			ImGui::SetCursorScreenPos(ImVec2(itemBoxPos.x, itemBoxPos.y + itemBoxSize.y + 12.0f));
		}

		// Progress Bar Area
		ImVec2 barPos = ImGui::GetCursorScreenPos();
		float barW = ImGui::GetContentRegionAvail().x;
		float barH = 10.0f;

		// Track background
		drawList->AddRectFilled(barPos, ImVec2(barPos.x + barW, barPos.y + barH),
		                        ImGui::GetColorU32(UITheme::Colors::FrameBg), 5.0f);
		drawList->AddRect(barPos, ImVec2(barPos.x + barW, barPos.y + barH),
		                  ImGui::GetColorU32(UITheme::Colors::BorderSubtle), 5.0f);

		if (dlg->TotalItems > 0)
		{
			// Determinate progress
			float fraction = (float)(dlg->CurrentIndex + 1) / (float)dlg->TotalItems;
			if (fraction < 0.0f) fraction = 0.0f;
			if (fraction > 1.0f) fraction = 1.0f;

			float fillW = barW * fraction;
			if (fillW > 0.0f)
			{
				drawList->AddRectFilled(barPos, ImVec2(barPos.x + fillW, barPos.y + barH),
				                        ImGui::GetColorU32(UITheme::Colors::Primary), 5.0f);
			}

			ImGui::SetCursorScreenPos(ImVec2(barPos.x, barPos.y + barH + 6.0f));
			ImGui::TextColored(UITheme::Colors::TextMuted, "%d of %d items", dlg->CurrentIndex + 1, dlg->TotalItems);
			ImGui::SameLine(barPos.x + barW - 45.0f);
			ImGui::TextColored(UITheme::Colors::TextBright, "%.0f%%", fraction * 100.0f);
		}
		else
		{
			// Indeterminate animated sweep
			float sweepPeriod = 1.8f;
			float st = fmodf((float)appMilliseconds() * 0.001f, sweepPeriod) / sweepPeriod;
			float pillFrac = 0.35f;
			float startFrac = st * (1.0f + pillFrac) - pillFrac;
			float endFrac = startFrac + pillFrac;
			if (startFrac < 0.0f) startFrac = 0.0f;
			if (endFrac > 1.0f) endFrac = 1.0f;

			if (endFrac > startFrac)
			{
				ImVec2 sweepMin = ImVec2(barPos.x + startFrac * barW, barPos.y);
				ImVec2 sweepMax = ImVec2(barPos.x + endFrac * barW, barPos.y + barH);
				drawList->AddRectFilled(sweepMin, sweepMax, ImGui::GetColorU32(UITheme::Colors::Primary), 5.0f);
			}

			ImGui::SetCursorScreenPos(ImVec2(barPos.x, barPos.y + barH + 6.0f));
			ImGui::TextColored(UITheme::Colors::TextMuted, "Processing...");
		}

		ImGui::Spacing();
		ImGui::Separator();
		ImGui::Spacing();

		// Live Metrics Footer: Files, Folders, Memory
		int numFiles = appGetGameFileCount();
		int numFolders = appGetGameFolderCount();
		float memMB = (float)GTotalAllocationSize / (1024.0f * 1024.0f);

		if (numFiles > 0)
		{
			ImGui::TextColored(UITheme::Colors::Primary, "%d", numFiles);
			ImGui::SameLine(0, 4.0f);
			ImGui::TextColored(UITheme::Colors::TextMuted, "files");

			ImGui::SameLine(0, 10.0f);
			ImGui::TextColored(UITheme::Colors::TextMuted, "|");
			ImGui::SameLine(0, 10.0f);

			ImGui::TextColored(UITheme::Colors::Primary, "%d", numFolders);
			ImGui::SameLine(0, 4.0f);
			ImGui::TextColored(UITheme::Colors::TextMuted, "folders");

			ImGui::SameLine(0, 10.0f);
			ImGui::TextColored(UITheme::Colors::TextMuted, "|");
			ImGui::SameLine(0, 10.0f);
		}

		ImGui::TextColored(UITheme::Colors::TextMuted, "%.1f MB", memMB);

		// Cancel button on bottom right
		ImGui::SameLine(ImGui::GetWindowWidth() - 95.0f);
		if (ImGui::Button("Cancel", ImVec2(75.0f, 24.0f)))
		{
			dlg->bCancelled = true;
		}

		ImGui::End();
	}

	ImGui::PopStyleColor(2);
	ImGui::PopStyleVar(3);
}
