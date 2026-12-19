#include "UIModals.h"
#include "UITheme.h"
#include "UIManager.h"
#include "UIAutomation.h"
#include "UIProgress.h"
#include "MiscStrings.h"
#include "UnrealPackage/PackageUtils.h"
#include "GlWindow.h"
#include <SDL2/SDL.h>
#include "imgui_internal.h"
#include "backends/imgui_impl_sdl2.h"
#include "backends/imgui_impl_opengl2.h"
#include <GL/gl.h>

namespace UIModals
{

static bool bShowAboutModal = false;
static bool bShowErrorModal = false;
static bool bShowPackageScanModal = false;
static TArray<FileInfo> GScanPackageInfo;
static void (*GExceptionHandler)() = nullptr;

} // namespace UIModals

void UISetExceptionHandler(void (*Handler)())
{
	UIModals::GExceptionHandler = Handler;
}

namespace UIModals
{

bool IsAboutOpen() { return bShowAboutModal; }
bool IsErrorOpen() { return bShowErrorModal; }
bool IsPackageScanOpen() { return bShowPackageScanModal; }

static void OpenURL(const char* url)
{
	appOpenURL(url);
}

void ShowAbout()
{
	bShowAboutModal = true;
}

void DrawAbout()
{
	if (!bShowAboutModal) return;

	ImGui::OpenPopup("About UE Viewer###AboutModal");

	ImGuiIO& io = ImGui::GetIO();
	ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(ImVec2(480.0f, 0.0f), ImGuiCond_Always);

	if (ImGui::BeginPopupModal("About UE Viewer###AboutModal", &bShowAboutModal, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove))
	{
		ImGui::Spacing();
		ImGui::TextColored(UITheme::Colors::PrimaryHover, "UE Viewer (UModel)");
		ImGui::TextColored(UITheme::Colors::TextBright, "%s", GBuildString);
		ImGui::TextColored(UITheme::Colors::TextMuted, "%s", GCopyrightString);
		ImGui::TextColored(UITheme::Colors::TextMuted, "%s", GLicenseString);

		ImGui::Spacing();
		ImGui::Separator();
		ImGui::Spacing();

		if (ImGui::Button("Visit Homepage", ImVec2(140, 0)))
		{
			OpenURL(GUmodelHomepage);
		}
		ImGui::SameLine();
		if (ImGui::Button("Donate to Project", ImVec2(140, 0)))
		{
			OpenURL("https://www.gildor.org/en/donate");
		}
		ImGui::SameLine();
		if (ImGui::Button("GitHub Repo", ImVec2(140, 0)))
		{
			OpenURL("https://github.com/gildor2/UModel");
		}

		ImGui::Spacing();
		ImGui::Separator();
		ImGui::Spacing();

		ImGui::SetCursorPosX(ImGui::GetWindowWidth() - 95.0f);
		if (ImGui::Button("Close", ImVec2(80.0f, 0.0f)))
		{
			bShowAboutModal = false;
			ImGui::CloseCurrentPopup();
		}

		ImGui::EndPopup();
	}
}

void ShowError()
{
	bShowErrorModal = true;
}

void DrawError()
{
	if (!bShowErrorModal) return;

	ImGui::OpenPopup("Fatal Error###ErrorModal");

	ImGuiIO& io = ImGui::GetIO();
	ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(ImVec2(600.0f, 400.0f), ImGuiCond_FirstUseEver);

	if (ImGui::BeginPopupModal("Fatal Error###ErrorModal", &bShowErrorModal))
	{
#if DO_GUARD
		char message[256];
		char* s = strchr(GError.History, '\n');
		const char* log = "";
		if (s)
		{
			appStrncpyz(message, GError.History, min(s - GError.History + 1, ARRAY_COUNT(message)));
			log = s + 1;
		}
		else
		{
			appStrncpyz(message, GError.History, ARRAY_COUNT(message));
		}

		UITheme::DrawAlertHeader(UITheme::ICON_ERROR, "An error has occurred:", UITheme::Colors::Error);
		ImGui::Spacing();
		ImGui::TextWrapped("%s", message);
		ImGui::Spacing();

		ImGui::TextColored(UITheme::Colors::TextMuted, "Call stack & crash details:");
		ImGui::BeginChild("##errorLog", ImVec2(0, -45.0f), true, ImGuiWindowFlags_HorizontalScrollbar);
		ImGui::TextUnformatted(log);
		ImGui::EndChild();

		ImGui::Spacing();
		if (ImGui::Button("Copy Crash Details to Clipboard", ImVec2(240, 0)))
		{
			appCopyTextToClipboard(GError.History);
			UITheme::PushToast("Crash report copied to clipboard", UITheme::TOAST_SUCCESS);
		}

		ImGui::SameLine(ImGui::GetWindowWidth() - 95.0f);
		if (ImGui::Button("Close", ImVec2(80.0f, 0.0f)))
		{
			bShowErrorModal = false;
			ImGui::CloseCurrentPopup();
		}
#else
		ImGui::TextColored(UITheme::Colors::Error, "A fatal error has occurred.");
		if (ImGui::Button("Close", ImVec2(80.0f, 0.0f)))
		{
			bShowErrorModal = false;
			ImGui::CloseCurrentPopup();
		}
#endif
		ImGui::EndPopup();
	}
}

void ShowErrorModal()
{
	SDL_Window* window = SDL_GL_GetCurrentWindow();
	if (!window)
	{
#if DO_GUARD
		if (GError.History[0])
			appPrintf("ERROR: %s\n", GError.History);
#endif
		return;
	}

	// Safely reset any interrupted or unclosed frame state so NewFrame() won't assert
	ImGuiContext* g = ImGui::GetCurrentContext();
	if (g)
	{
		while (g->CurrentWindowStack.Size > 1)
		{
			g->CurrentWindowStack.pop_back();
		}
		if (g->CurrentWindowStack.Size == 1)
		{
			g->CurrentWindow = g->CurrentWindowStack[0].Window;
		}
		g->CurrentTable = NULL;
		g->BeginPopupStack.resize(0);
		g->OpenPopupStack.resize(0);
		g->ColorStack.resize(0);
		g->StyleVarStack.resize(0);
		g->FontStack.resize(0);
		g->WithinFrameScope = false;
		g->WithinFrameScopeWithImplicitWindow = false;
		g->FrameCountEnded = g->FrameCount;
	}

	bShowErrorModal = true;
	bool bDone = false;
	UIAutomation::ScreenScope automationScreen("error_modal");

	while (!bDone)
	{
		UIAutomation::Pump();
		SDL_Event evt;
		if (SDL_WaitEventTimeout(&evt, 16))
		{
			do
			{
				UIAutomation::OnRealInputEvent(&evt);
				ImGui_ImplSDL2_ProcessEvent(&evt);
				if (evt.type == SDL_QUIT)
				{
					bDone = true;
					break;
				}
				else if (evt.type == SDL_KEYDOWN && evt.key.keysym.sym == SDLK_ESCAPE)
				{
					bDone = true;
					break;
				}
				else if (evt.type == SDL_WINDOWEVENT &&
				        (evt.window.event == SDL_WINDOWEVENT_RESIZED || evt.window.event == SDL_WINDOWEVENT_SIZE_CHANGED))
				{
					::ResizeWindow(evt.window.data1, evt.window.data2);
				}
			} while (SDL_PollEvent(&evt));
		}

		if (bDone) break;

		UIManager::BeginFrame();

		ImGuiIO& io = ImGui::GetIO();
		ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
		ImGui::SetNextWindowSize(io.DisplaySize, ImGuiCond_Always);

		ImGuiWindowFlags winFlags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize |
		                            ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar |
		                            ImGuiWindowFlags_NoBringToFrontOnFocus;

		ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16.0f, 10.0f));

		if (ImGui::Begin("##ErrorModalView", NULL, winFlags))
		{
			SDL_SetWindowTitle(window, "UE Viewer - Error Report");

			ImGui::Spacing();
			UITheme::DrawAlertHeader(UITheme::ICON_ERROR, "An error occurred during this operation:", UITheme::Colors::Error);
			ImGui::Spacing();

#if DO_GUARD
			char message[512];
			char* s = strchr(GError.History, '\n');
			const char* log = "";
			if (s)
			{
				int copyLen = (int)(s - GError.History + 1);
				if (copyLen > (int)sizeof(message)) copyLen = sizeof(message);
				appStrncpyz(message, GError.History, copyLen);
				log = s + 1;
			}
			else
			{
				appStrncpyz(message, GError.History, sizeof(message));
			}

			ImGui::TextWrapped("%s", message);
			ImGui::Spacing();

			ImGui::TextColored(UITheme::Colors::TextMuted, "Call stack & crash details:");
			float availY = ImGui::GetContentRegionAvail().y - 50.0f;
			if (availY < 80.0f) availY = 80.0f;
			ImGui::BeginChild("##errorFullLog", ImVec2(0, availY), true, ImGuiWindowFlags_HorizontalScrollbar);
			ImGui::TextUnformatted(log);
			ImGui::EndChild();

			ImGui::Spacing();
			if (ImGui::Button("Copy Crash Details to Clipboard", ImVec2(240, 0)))
			{
				appCopyTextToClipboard(GError.History);
				UITheme::PushToast("Crash report copied to clipboard", UITheme::TOAST_SUCCESS);
			}

			ImGui::SameLine(ImGui::GetWindowWidth() - 110.0f);
			if (UITheme::DrawPrimaryButton("Close", ImVec2(90.0f, 0.0f)))
			{
				bDone = true;
			}
#else
			ImGui::TextColored(UITheme::Colors::Error, "A fatal error has occurred.");
			if (UITheme::DrawPrimaryButton("Close", ImVec2(90.0f, 0.0f)))
			{
				bDone = true;
			}
#endif

			UITheme::RenderToasts();
			ImGui::End();
		}
		ImGui::PopStyleVar(3);

		ImGui::Render();

		int w, h;
		SDL_GetWindowSize(window, &w, &h);
		glDisable(GL_SCISSOR_TEST);
		glViewport(0, 0, w, h);
		glClearColor(0.08f, 0.09f, 0.11f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

		ImGui_ImplOpenGL2_RenderDrawData(ImGui::GetDrawData());
		UIAutomation::OnFrameRendered();
		SDL_GL_SwapWindow(window);

		if (GCurrentApp)
		{
			GCurrentApp->ProcessDeferredWindowActions();
		}
	}

	bShowErrorModal = false;
#if DO_GUARD
	GError.History[0] = 0;
	GError.IsSwError = false;
#endif
}

int ShowUE4Version(int verMin, int verMax)
{
	SDL_Window* window = SDL_GL_GetCurrentWindow();
	if (!window) return -1;

	int selectedVersion = verMax;
	int result = -1;
	bool bDone = false;
	UIAutomation::ScreenScope automationScreen("ue4_version_modal");

	while (!bDone)
	{
		UIAutomation::Pump();
		SDL_Event evt;
		if (SDL_WaitEventTimeout(&evt, 16))
		{
			do
			{
				UIAutomation::OnRealInputEvent(&evt);
				ImGui_ImplSDL2_ProcessEvent(&evt);
				if (evt.type == SDL_QUIT)
				{
					result = -1;
					bDone = true;
					break;
				}
				else if (evt.type == SDL_KEYDOWN && evt.key.keysym.sym == SDLK_ESCAPE)
				{
					result = -1;
					bDone = true;
					break;
				}
				else if (evt.type == SDL_WINDOWEVENT &&
				        (evt.window.event == SDL_WINDOWEVENT_RESIZED || evt.window.event == SDL_WINDOWEVENT_SIZE_CHANGED))
				{
					::ResizeWindow(evt.window.data1, evt.window.data2);
				}
			} while (SDL_PollEvent(&evt));
		}

		if (bDone) break;

		UIManager::BeginFrame();

		ImGuiIO& io = ImGui::GetIO();
		ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
		ImGui::SetNextWindowSize(io.DisplaySize, ImGuiCond_Always);

		ImGuiWindowFlags winFlags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize |
		                            ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar |
		                            ImGuiWindowFlags_NoBringToFrontOnFocus;

		ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 8.0f));

		if (ImGui::Begin("##UE4VerModal", NULL, winFlags))
		{
			SDL_SetWindowTitle(window, "UE Viewer - UE4 Version Required");

			ImGui::Spacing();
			UITheme::DrawAlertHeader(UITheme::ICON_WARNING, "Unversioned UE4 Package Detected", UITheme::Colors::Warning);
			ImGui::Spacing();
			ImGui::TextWrapped("This package does not contain engine version tags. Please select which Unreal Engine 4 version this game was built with:");
			ImGui::Spacing();

			char preview[64];
			snprintf(preview, sizeof(preview), "Unreal Engine 4.%d", selectedVersion);

			if (ImGui::BeginCombo("UE4 Version", preview))
			{
				for (int v = verMax; v >= verMin; v--)
				{
					char item[64];
					snprintf(item, sizeof(item), "Unreal Engine 4.%d", v);
					bool isSelected = (selectedVersion == v);
					if (ImGui::Selectable(item, isSelected))
						selectedVersion = v;
					if (isSelected)
						ImGui::SetItemDefaultFocus();
				}
				ImGui::EndCombo();
			}

			ImGui::Spacing();
			ImGui::Separator();
			ImGui::Spacing();

			if (UITheme::DrawPrimaryButton("Confirm", ImVec2(100.0f, 0.0f)))
			{
				result = selectedVersion;
				bDone = true;
			}
			ImGui::SameLine();
			if (ImGui::Button("Cancel", ImVec2(90.0f, 0.0f)))
			{
				result = -1;
				bDone = true;
			}

			ImGui::End();
		}
		ImGui::PopStyleVar(3);

		ImGui::Render();

		int w, h;
		SDL_GetWindowSize(window, &w, &h);
		glDisable(GL_SCISSOR_TEST);
		glViewport(0, 0, w, h);
		glClearColor(0.08f, 0.09f, 0.11f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

		ImGui_ImplOpenGL2_RenderDrawData(ImGui::GetDrawData());
		UIAutomation::OnFrameRendered();
		SDL_GL_SwapWindow(window);
	}

	return result;
}

bool ShowUE4AesKey(TArray<FString>& Values)
{
	SDL_Window* window = SDL_GL_GetCurrentWindow();
	if (!window) return false;

	char keyInputBuf[2048] = "";
	bool bAccepted = false;
	bool bDone = false;
	UIAutomation::ScreenScope automationScreen("ue4_aes_modal");

	while (!bDone)
	{
		UIAutomation::Pump();
		SDL_Event evt;
		if (SDL_WaitEventTimeout(&evt, 16))
		{
			do
			{
				UIAutomation::OnRealInputEvent(&evt);
				ImGui_ImplSDL2_ProcessEvent(&evt);
				if (evt.type == SDL_QUIT)
				{
					bAccepted = false;
					bDone = true;
					break;
				}
				else if (evt.type == SDL_KEYDOWN && evt.key.keysym.sym == SDLK_ESCAPE)
				{
					bAccepted = false;
					bDone = true;
					break;
				}
				else if (evt.type == SDL_WINDOWEVENT &&
				        (evt.window.event == SDL_WINDOWEVENT_RESIZED || evt.window.event == SDL_WINDOWEVENT_SIZE_CHANGED))
				{
					::ResizeWindow(evt.window.data1, evt.window.data2);
				}
			} while (SDL_PollEvent(&evt));
		}

		if (bDone) break;

		UIManager::BeginFrame();

		ImGuiIO& io = ImGui::GetIO();
		ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
		ImGui::SetNextWindowSize(io.DisplaySize, ImGuiCond_Always);

		ImGuiWindowFlags winFlags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize |
		                            ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar |
		                            ImGuiWindowFlags_NoBringToFrontOnFocus;

		ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 8.0f));

		if (ImGui::Begin("##UE4AesModal", NULL, winFlags))
		{
			SDL_SetWindowTitle(window, "UE Viewer - AES Decryption Key");

			ImGui::Spacing();
			UITheme::DrawAlertHeader(UITheme::ICON_WARNING, "Encrypted Game Archive Detected", UITheme::Colors::Warning);
			ImGui::Spacing();
			ImGui::TextWrapped("Please enter the AES-256 decryption key in hex format (0x...) or Base64 format. Multiple keys can be separated by space or newline:");
			ImGui::Spacing();

			ImGui::InputTextMultiline("##aesKeys", keyInputBuf, sizeof(keyInputBuf), ImVec2(-1.0f, 140.0f));

			ImGui::Spacing();
			ImGui::Separator();
			ImGui::Spacing();

			if (UITheme::DrawPrimaryButton("OK", ImVec2(100.0f, 0.0f)))
			{
				Values.Empty();
				const char* begin = keyInputBuf;
				int len = strlen(keyInputBuf);
				for (int i = 0; i <= len; i++)
				{
					if (keyInputBuf[i] == ' ' || keyInputBuf[i] == '\n' || keyInputBuf[i] == '\r' || keyInputBuf[i] == '\0')
					{
						if (&keyInputBuf[i] > begin)
						{
							FString code((int)(&keyInputBuf[i] - begin), begin);
							code.TrimStartAndEndInline();
							if (code.Len())
								Values.Add(code);
						}
						begin = &keyInputBuf[i] + 1;
					}
				}
				bAccepted = (Values.Num() > 0);
				bDone = true;
			}
			ImGui::SameLine();
			if (ImGui::Button("Cancel", ImVec2(80.0f, 0.0f)))
			{
				bAccepted = false;
				bDone = true;
			}

			ImGui::End();
		}
		ImGui::PopStyleVar(3);

		ImGui::Render();

		int w, h;
		SDL_GetWindowSize(window, &w, &h);
		glDisable(GL_SCISSOR_TEST);
		glViewport(0, 0, w, h);
		glClearColor(0.08f, 0.09f, 0.11f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

		ImGui_ImplOpenGL2_RenderDrawData(ImGui::GetDrawData());
		UIAutomation::OnFrameRendered();
		SDL_GL_SwapWindow(window);
	}

	return bAccepted;
}

void ShowPackageScan()
{
	UIProgressDialog progress;
	progress.Show("Scanning package versions...");
	progress.SetDescription("Analyzing packages in directory...");

	GScanPackageInfo.Empty();
	bool done = ScanPackageVersions(GScanPackageInfo, &progress);
	progress.CloseDialog();

	if (done && GScanPackageInfo.Num() > 0)
		bShowPackageScanModal = true;
}

static void DrawPackageScan()
{
	if (!bShowPackageScanModal) return;

	ImGuiIO& io = ImGui::GetIO();
	ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(ImVec2(640.0f, 440.0f), ImGuiCond_FirstUseEver);

	if (ImGui::Begin("Package Version Audit Report###ScanModal", &bShowPackageScanModal))
	{
		ImGui::TextColored(UITheme::Colors::TextBright, "Scanned %d unique package version records:", GScanPackageInfo.Num());
		ImGui::Spacing();

		if (ImGui::BeginTable("##scanTable", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0, -45.0f)))
		{
			ImGui::TableSetupColumn("Version", ImGuiTableColumnFlags_WidthFixed, 80.0f);
			ImGui::TableSetupColumn("License", ImGuiTableColumnFlags_WidthFixed, 80.0f);
			ImGui::TableSetupColumn("Count",   ImGuiTableColumnFlags_WidthFixed, 70.0f);
			ImGui::TableSetupColumn("Sample Package Path", ImGuiTableColumnFlags_WidthStretch);
			ImGui::TableHeadersRow();

			ImGuiListClipper clipper;
			clipper.Begin(GScanPackageInfo.Num());
			while (clipper.Step())
			{
				for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; i++)
				{
					const FileInfo& info = GScanPackageInfo[i];
					ImGui::TableNextRow();

					ImGui::TableNextColumn();
					ImGui::Text("%d (0x%X)", info.Ver, info.Ver);

					ImGui::TableNextColumn();
					ImGui::Text("%d (0x%X)", info.LicVer, info.LicVer);

					ImGui::TableNextColumn();
					ImGui::Text("%d", info.Count);

					ImGui::TableNextColumn();
					ImGui::TextUnformatted(info.FileName);
				}
			}
			ImGui::EndTable();
		}

		ImGui::Spacing();
		if (ImGui::Button("Copy Full Report to Clipboard", ImVec2(220.0f, 0.0f)))
		{
			FString report;
			report.Empty(GScanPackageInfo.Num() * 128);
			for (int i = 0; i < GScanPackageInfo.Num(); i++)
			{
				const FileInfo& info = GScanPackageInfo[i];
				char buf[256];
				appSprintf(ARRAY_ARG(buf), "%3d (0x%X)  %3d (0x%X)  %4d  %s\n",
					info.Ver, info.Ver, info.LicVer, info.LicVer, info.Count, info.FileName);
				report += buf;
			}
			appCopyTextToClipboard(*report);
			UITheme::PushToast("Package version report copied to clipboard", UITheme::TOAST_SUCCESS);
		}

		ImGui::SameLine(ImGui::GetWindowWidth() - 95.0f);
		if (ImGui::Button("Close", ImVec2(80.0f, 0.0f)))
		{
			bShowPackageScanModal = false;
		}

		ImGui::End();
	}
}

void RenderActiveModals()
{
	DrawAbout();
	DrawError();
	DrawPackageScan();
}

} // namespace UIModals

void UIErrorDialog::CopyToClipboard()
{
#if DO_GUARD
	appCopyTextToClipboard(GError.History);
#endif
}

void ShowPackageScanDialog()
{
	UIModals::ShowPackageScan();
}
