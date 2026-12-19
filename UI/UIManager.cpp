#include "UIManager.h"
#include "UITheme.h"
#include "UIAutomation.h"
#include "UIMenuBar.h"
#include "UIModals.h"
#include "UIProgress.h"
#include "Viewers/ViewerUI.h"
#include "UmodelTool/UmodelApp.h"
#include <SDL2/SDL.h>
#include "imgui.h"
#include "backends/imgui_impl_sdl2.h"
#include "backends/imgui_impl_opengl2.h"

namespace UIManager
{

static bool bInitialized = false;

void Init(SDL_Window* window)
{
	if (bInitialized) return;

	ViewerUI::Init(window);
	UITheme::SetupTheme();

	bInitialized = true;
	UIAutomation::Init();
}

void Shutdown()
{
	if (!bInitialized) return;

	UIAutomation::Shutdown();
	ViewerUI::Shutdown();
	if (ImGui::GetCurrentContext())
	{
		ImGui_ImplOpenGL2_Shutdown();
		ImGui_ImplSDL2_Shutdown();
		ImGui::DestroyContext();
	}

	bInitialized = false;
}

bool IsInitialized()
{
	return bInitialized;
}

bool ProcessEvent(const SDL_Event* evt)
{
	if (!bInitialized) return false;

	// Shortcut Ctrl+O / Ctrl+Shift+O / Alt+O to open package browser
	if (evt->type == SDL_KEYDOWN)
	{
		if (((evt->key.keysym.mod & KMOD_CTRL) && evt->key.keysym.sym == SDLK_o) ||
		    ((evt->key.keysym.mod & KMOD_ALT) && evt->key.keysym.sym == SDLK_o))
		{
			ImGuiIO& io = ImGui::GetIO();
			if (!io.WantTextInput)
			{
				bool bAppend = ((evt->key.keysym.mod & KMOD_SHIFT) != 0) || ((evt->key.keysym.mod & KMOD_ALT) != 0);
				DeferShowPackageUI(bAppend);
				return true;
			}
		}
	}

	return ViewerUI::ProcessEvent(evt);
}

void BeginFrame()
{
	ImGui_ImplOpenGL2_NewFrame();
	ImGui_ImplSDL2_NewFrame();
	UIAutomation::BeforeImGuiFrame();
	ImGui::NewFrame();
}

void NewFrame()
{
	if (!bInitialized) return;

	BeginFrame();
}

void Draw(CObjectViewer* viewer)
{
	if (!bInitialized) return;

	// Global Top Main Menu Bar
	UIMenuBar::DrawMainMenuBar(viewer);

	// Viewport Overlays (Model Inspector, Animation Studio)
	ViewerUI::Draw(viewer);

	// Active Modal Windows
	UIModals::RenderActiveModals();

	// Active Progress Overlays
	UIProgressDialog::RenderCurrent();

	// Toast Notifications
	UITheme::RenderToasts();
}

void Render()
{
	if (!bInitialized) return;

	ImGui::Render();
	ImGui_ImplOpenGL2_RenderDrawData(ImGui::GetDrawData());
}

static bool bDeferShowOptions = false;
static bool bDeferShowPackage = false;
static bool bDeferShowPackageAppend = false;
static bool bDeferShowPackageScan = false;

void DeferShowOptionsDialog()
{
	bDeferShowOptions = true;
}

void DeferShowPackageUI(bool bAppendMode)
{
	bDeferShowPackage = true;
	bDeferShowPackageAppend = bAppendMode;
}

void DeferShowPackageScanDialog()
{
	bDeferShowPackageScan = true;
}

void ProcessDeferredActions()
{
	if (GCurrentApp)
	{
		GCurrentApp->ProcessDeferredWindowActions();
	}

	if (bDeferShowOptions)
	{
		bDeferShowOptions = false;
		GApplication.ShowOptionsDialog();
	}
	else if (bDeferShowPackage)
	{
		bDeferShowPackage = false;
		bool bAppend = bDeferShowPackageAppend;
		bDeferShowPackageAppend = false;
		GApplication.ShowPackageUI(bAppend);
	}
	else if (bDeferShowPackageScan)
	{
		bDeferShowPackageScan = false;
		ShowPackageScanDialog();
	}
}

} // namespace UIManager
