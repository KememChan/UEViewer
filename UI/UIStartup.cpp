#include "UIStartup.h"
#include "UITheme.h"
#include "UIManager.h"
#include "UIAutomation.h"
#include "UIFileDialog.h"
#include "UISettings.h"
#include "UIModals.h"
#include "GameDatabase.h"
#include "MiscStrings.h"
#include "GlWindow.h"
#include <SDL2/SDL.h>
#include "backends/imgui_impl_sdl2.h"
#include "backends/imgui_impl_opengl2.h"
#include "imgui_internal.h"
#include <GL/gl.h>

static UIStartupDialog* GActiveStartupDialog = NULL;

UIStartupDialog* UIStartupDialog::GetActive()
{
	return GActiveStartupDialog;
}

UIStartupDialog::UIStartupDialog(CStartupSettings& settings)
:	Opt(settings)
,	bOverrideGame(settings.GameOverride != GAME_UNKNOWN)
,	SelectedEngineIndex(3) // Default to UE4
,	SelectedGameEnum(settings.GameOverride != GAME_UNKNOWN ? settings.GameOverride : GAME_UE4(27))
,	CurrentProfileGame(settings.GameOverride)
{}

bool UIStartupDialog::Show()
{
	SDL_Window* window = SDL_GL_GetCurrentWindow();
	if (!window) return false;

	GActiveStartupDialog = this;
	UIAutomation::ScreenScope automationScreen("startup");

	SDL_SetWindowTitle(window, "UE Viewer - Startup Options");

	// Restore remembered path/URL for the initially selected game before drawing.
	if (Opt.GameOverride != GAME_UNKNOWN)
	{
		const CGameProfile* Profile = Opt.FindGameProfile(Opt.GameOverride);
		if (Profile)
		{
			if (!Profile->GamePath.IsEmpty())
				Opt.GamePath = Profile->GamePath;
			Opt.AesKeyUrl = Profile->AesKeyUrl;
		}
	}
	CurrentProfileGame = Opt.GameOverride;

	bConfirmed = false;
	bDone = false;

	// Populate unique engine list
	engineNames.Empty();
	const char* lastEngine = NULL;
	for (int i = 0; /* empty */; i++)
	{
		const GameInfo& info = GListOfGames[i];
		if (!info.Name) break;
		const char* engine = GetEngineName(info.Enum);
		if (engine != lastEngine)
		{
			lastEngine = engine;
			engineNames.Add(engine);
		}
	}

	// Find current engine index
	if (Opt.GameOverride != GAME_UNKNOWN)
	{
		const char* curEngine = GetEngineName(Opt.GameOverride);
		for (int i = 0; i < engineNames.Num(); i++)
		{
			if (!strcmp(engineNames[i], curEngine))
			{
				SelectedEngineIndex = i;
				break;
			}
		}
	}

	struct FStartupModalContext
	{
		UIStartupDialog* Dialog;
		SDL_Window* Window;
	};
	FStartupModalContext modalCtx = { this, window };

	SetActiveModalRedraw([](void* data) {
		FStartupModalContext* c = static_cast<FStartupModalContext*>(data);
		if (c && c->Dialog)
		{
			c->Dialog->DrawOneFrame(c->Window);
		}
	}, &modalCtx);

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
					bConfirmed = false;
					break;
				}
				else if (evt.type == SDL_KEYDOWN && evt.key.keysym.sym == SDLK_ESCAPE)
				{
					bDone = true;
					bConfirmed = false;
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

		DrawOneFrame(window);
	}

	SetActiveModalRedraw(NULL, NULL);

	if (bConfirmed)
	{
		if (!bOverrideGame || SelectedGameEnum == GAME_UNKNOWN)
		{
			Opt.GameOverride = GAME_UNKNOWN;
		}
		else
		{
			Opt.GameOverride = SelectedGameEnum;
			Opt.SetGameProfile(SelectedGameEnum, *Opt.GamePath, *Opt.AesKeyUrl);
		}

		GActiveStartupDialog = NULL;
		return true;
	}

	GActiveStartupDialog = NULL;
	return false;
}

void UIStartupDialog::SaveCurrentProfile()
{
	if (CurrentProfileGame != GAME_UNKNOWN)
		Opt.SetGameProfile(CurrentProfileGame, *Opt.GamePath, *Opt.AesKeyUrl);
}

void UIStartupDialog::LoadProfileForGame(int GameId, bool bKeepCurrentUrl)
{
	CurrentProfileGame = GameId;
	if (GameId == GAME_UNKNOWN)
	{
		// No game chosen yet (e.g. an engine without a selected title).
		if (!bKeepCurrentUrl)
			Opt.AesKeyUrl.Empty();
		return;
	}

	const CGameProfile* Profile = Opt.FindGameProfile(GameId);
	if (Profile)
	{
		Opt.GamePath = Profile->GamePath;
		Opt.AesKeyUrl = Profile->AesKeyUrl;
	}
	else if (!bKeepCurrentUrl)
	{
		// Do not carry another game's saved key URL into this profile.
		Opt.AesKeyUrl.Empty();
	}
}

void UIStartupDialog::SwitchProfileGame(int NewGame)
{
	bool bKeepCurrentUrl = true;
	if (CurrentProfileGame != GAME_UNKNOWN)
	{
		const CGameProfile* OldProfile = Opt.FindGameProfile(CurrentProfileGame);
		if (OldProfile && !OldProfile->AesKeyUrl.IsEmpty() && OldProfile->AesKeyUrl == Opt.AesKeyUrl)
			bKeepCurrentUrl = false;
	}
	SaveCurrentProfile();
	LoadProfileForGame(NewGame, bKeepCurrentUrl);
}

void UIStartupDialog::DrawOneFrame(SDL_Window* window)
{
	ImGuiContext* g = ImGui::GetCurrentContext();
	if (!g || g->WithinFrameScope) return;

	UIManager::BeginFrame();

	ImGuiIO& io = ImGui::GetIO();
	ImGui::SetNextWindowPos(ImVec2(0, 0));
	ImGui::SetNextWindowSize(io.DisplaySize);

	ImGuiWindowFlags winFlags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize |
	                            ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar;

	if (ImGui::Begin("##StartupWindow", NULL, winFlags))
	{
			ImGui::Spacing();
			ImGui::Indent(12.0f);
			ImGui::TextColored(UITheme::Colors::PrimaryHover, "UE Viewer (UModel)");
			ImGui::SameLine();
			UITheme::DrawBadge(GBuildString, UITheme::Colors::Primary, UITheme::Colors::TextBright);
			ImGui::Spacing();

			float contentHeight = ImGui::GetContentRegionAvail().y - 48.0f;
			ImGui::BeginChild("##StartupContent", ImVec2(0, contentHeight), false);

			UITheme::DrawSectionHeader("Game Installation Directory", "folder containing .pak, .utoc, or game packages");
			UIFileDialog::DrawFolderPicker("Game Path", Opt.GamePath, "Select Game Installation Folder");

			UITheme::DrawSectionHeader("Game Detection Override");
			ImGui::Checkbox("Override auto-detected game engine", &bOverrideGame);

			if (bOverrideGame && engineNames.Num() > 0)
			{
				ImGui::Indent(16.0f);

				// Engine selector
				if (SelectedEngineIndex < 0 || SelectedEngineIndex >= engineNames.Num())
					SelectedEngineIndex = 0;

				ImGui::SetNextItemWidth(260.0f);
				if (ImGui::BeginCombo("Engine Generation", engineNames[SelectedEngineIndex]))
				{
					for (int i = 0; i < engineNames.Num(); i++)
					{
						bool isSelected = (SelectedEngineIndex == i);
						if (ImGui::Selectable(engineNames[i], isSelected))
						{
							SelectedEngineIndex = i;
#if UNREAL4
							if (!strcmp(engineNames[i], "Unreal engine 4"))
								SelectedGameEnum = GAME_UE4(27);
							else
								SelectedGameEnum = GAME_UNKNOWN;
#endif
							SwitchProfileGame(SelectedGameEnum);
						}
						if (isSelected) ImGui::SetItemDefaultFocus();
					}
					ImGui::EndCombo();
				}

				// Game titles list for selected engine
				const char* selectedEngineName = engineNames[SelectedEngineIndex];
				TArray<const GameInfo*> matchingGames;
				for (int i = 0; /* empty */; i++)
				{
					const GameInfo& info = GListOfGames[i];
					if (!info.Name) break;
					if (!strcmp(GetEngineName(info.Enum), selectedEngineName))
					{
						matchingGames.Add(&info);
					}
				}

				ImGui::SameLine();
				ImGui::SetNextItemWidth(280.0f);

				// Current game title preview
				char gameTitlePreview[128] = "Select Game Title...";
#if UNREAL4
				if (!strcmp(selectedEngineName, "Unreal engine 4") && SelectedGameEnum >= GAME_UE4(0) && SelectedGameEnum <= GAME_UE4(LATEST_SUPPORTED_UE4_VERSION))
				{
					snprintf(gameTitlePreview, sizeof(gameTitlePreview), "Unreal engine 4.%d", SelectedGameEnum - GAME_UE4(0));
				}
				else
#endif
				{
					for (int i = 0; i < matchingGames.Num(); i++)
					{
						if (matchingGames[i]->Enum == SelectedGameEnum)
						{
							appStrncpyz(gameTitlePreview, matchingGames[i]->Name, sizeof(gameTitlePreview));
							break;
						}
					}
				}

				if (ImGui::BeginCombo("Game / Version", gameTitlePreview))
				{
#if UNREAL4
					if (!strcmp(selectedEngineName, "Unreal engine 4"))
					{
						for (int v = LATEST_SUPPORTED_UE4_VERSION; v >= 0; v--)
						{
							char verName[64];
							snprintf(verName, sizeof(verName), "Unreal engine 4.%d", v);
							bool isSelected = (SelectedGameEnum == GAME_UE4(v));
							if (ImGui::Selectable(verName, isSelected))
								SelectedGameEnum = GAME_UE4(v);
							if (isSelected) ImGui::SetItemDefaultFocus();
						}
					}
#endif
					for (int i = 0; i < matchingGames.Num(); i++)
					{
						bool isSelected = (SelectedGameEnum == matchingGames[i]->Enum);
						if (ImGui::Selectable(matchingGames[i]->Name, isSelected))
						{
							SelectedGameEnum = matchingGames[i]->Enum;
							SwitchProfileGame(SelectedGameEnum);
						}
						if (isSelected) ImGui::SetItemDefaultFocus();
					}
					ImGui::EndCombo();
				}

				ImGui::Spacing();
				ImGui::TextUnformatted("AES key JSON URL or local file (optional)");
				char urlBuf[1024];
				appStrncpyz(urlBuf, *Opt.AesKeyUrl, sizeof(urlBuf));
				ImGui::SetNextItemWidth(-1.0f);
				if (ImGui::InputText("##AesKeyUrl", urlBuf, sizeof(urlBuf)))
					Opt.AesKeyUrl = urlBuf;

				ImGui::Unindent(16.0f);
			}

			UITheme::DrawSectionHeader("Asset Types to Explore");
			ImGui::Columns(3, "##assetColumns", false);

			ImGui::TextColored(UITheme::Colors::TextBright, "Geometry");
			ImGui::Checkbox("Skeletal Mesh", &Opt.UseSkeletalMesh);
			ImGui::Checkbox("Morph Target", &Opt.UseMorphTarget);
			ImGui::Checkbox("Animation", &Opt.UseAnimation);
			ImGui::Checkbox("Static Mesh", &Opt.UseStaticMesh);
			ImGui::Checkbox("Vertex Mesh", &Opt.UseVertMesh);

			ImGui::NextColumn();
			ImGui::TextColored(UITheme::Colors::TextBright, "Materials");
			ImGui::Checkbox("Texture", &Opt.UseTexture);
			ImGui::Checkbox("Lightmap", &Opt.UseLightmapTexture);

			ImGui::NextColumn();
			ImGui::TextColored(UITheme::Colors::TextBright, "Audio & 3rd-Party");
			ImGui::Checkbox("Sound Waves", &Opt.UseSound);
			ImGui::Checkbox("ScaleForm (UE3)", &Opt.UseScaleForm);
			ImGui::Checkbox("FaceFX (UE3)", &Opt.UseFaceFx);

			ImGui::Columns(1);

			UITheme::DrawSectionHeader("Platform & Package Settings");
			ImGui::Columns(2, "##platformColumns", false);

			const char* const platformNames[] = {
				"Auto Detect", "PC (Windows)", "XBox 360", "PlayStation 3",
				"PlayStation 4", "Nintendo Switch", "iOS", "Android"
			};
			const int platformValues[] = {
				PLATFORM_UNKNOWN, PLATFORM_PC, PLATFORM_XBOX360, PLATFORM_PS3,
				PLATFORM_PS4, PLATFORM_SWITCH, PLATFORM_IOS, PLATFORM_ANDROID
			};

			int curPlatIndex = 0;
			for (int p = 0; p < ARRAY_COUNT(platformValues); p++)
			{
				if (Opt.Platform == platformValues[p])
				{
					curPlatIndex = p;
					break;
				}
			}

			ImGui::SetNextItemWidth(180.0f);
			if (ImGui::Combo("Target Platform", &curPlatIndex, platformNames, ARRAY_COUNT(platformNames)))
			{
				Opt.Platform = platformValues[curPlatIndex];
			}

			ImGui::NextColumn();
			const char* const compNames[] = { "Auto (Default)", "LZO", "zlib", "LZX" };
			const int compValues[] = { 0, COMPRESS_LZO, COMPRESS_ZLIB, COMPRESS_LZX };

			int curCompIndex = 0;
			for (int c = 0; c < ARRAY_COUNT(compValues); c++)
			{
				if (Opt.PackageCompression == compValues[c])
				{
					curCompIndex = c;
					break;
				}
			}

			ImGui::SetNextItemWidth(180.0f);
			if (ImGui::Combo("UE3 Compression", &curCompIndex, compNames, ARRAY_COUNT(compNames)))
			{
				Opt.PackageCompression = compValues[curCompIndex];
			}

			ImGui::Columns(1);
			ImGui::EndChild();

			ImGui::Spacing();
			ImGui::Separator();
			ImGui::Spacing();

			if (ImGui::Button("About UModel", ImVec2(110.0f, 0.0f)))
			{
				UIModals::ShowAbout();
			}

			ImGui::SameLine(ImGui::GetWindowWidth() - 255.0f);
			if (UITheme::DrawPrimaryButton("Open Game", ImVec2(140.0f, 0.0f)))
			{
				bConfirmed = true;
				bDone = true;
			}

			ImGui::SameLine();
			if (ImGui::Button("Exit", ImVec2(90.0f, 0.0f)))
			{
				bConfirmed = false;
				bDone = true;
			}

			ImGui::Unindent(12.0f);
			UIModals::RenderActiveModals();

			ImGui::End();
		}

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
