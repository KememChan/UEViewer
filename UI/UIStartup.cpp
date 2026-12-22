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
,	bOverrideGame(false)
,	SelectedEngineIndex(3) // Default to UE4
,	SelectedGameEnum(settings.GameOverride != GAME_UNKNOWN ? settings.GameOverride : GAME_UE4(27))
,	DetectedGame(GAME_UNKNOWN)
{}

static void GetProfileDisplayLabel(const CGameProfile& Profile, char* Out, int OutSize)
{
	const char* Base = *Profile.GamePath;
	const char* Slash = strrchr(Base, '/');
	const char* BackSlash = strrchr(Base, '\\');
	if (BackSlash && (!Slash || BackSlash > Slash)) Slash = BackSlash;
	if (Slash) Base = Slash + 1;
	appSprintf(Out, OutSize, "%s  [%s]", Base, GetGameDisplayName(Profile.GameId));
}

void UIStartupDialog::SetSelectedGame(int Game)
{
	if (Game == GAME_UNKNOWN) return;
	SelectedGameEnum = Game;
	const char* EngineName = GetEngineName(Game);
	for (int i = 0; i < engineNames.Num(); i++)
	{
		if (!strcmp(engineNames[i], EngineName))
		{
			SelectedEngineIndex = i;
			break;
		}
	}
}

void UIStartupDialog::RefreshDetectedGame()
{
	const FString CurPath = Opt.GamePath;
	if (CurPath != DetectedPath)
	{
		DetectedPath = CurPath;
		DetectedGame = appDetectGameFromDirectory(*CurPath);
	}
	if (!bOverrideGame && DetectedGame != GAME_UNKNOWN)
	{
		SetSelectedGame(DetectedGame);
	}
}

void UIStartupDialog::SyncOptionsState()
{
	DetectedPath.Empty();
	RefreshDetectedGame();
	if (!bOverrideGame && DetectedGame != GAME_UNKNOWN)
		SetSelectedGame(DetectedGame);
}

void UIStartupDialog::OnGamePathEdited(const char* NewPath)
{
	Opt.SetPath(NewPath ? NewPath : "");
	const CGameProfile* Profile = Opt.FindGameProfile(*Opt.GamePath);
	if (Profile)
	{
		Opt.AesKeyUrl = Profile->AesKeyUrl;
		bOverrideGame = Profile->bOverrideGame && Profile->GameId != GAME_UNKNOWN;
		if (Profile->GameId != GAME_UNKNOWN)
			SetSelectedGame(Profile->GameId);
	}
	else
	{
		Opt.AesKeyUrl.Empty();
		bOverrideGame = false;
	}
	DetectedPath.Empty();
	RefreshDetectedGame();
}

void UIStartupDialog::SaveCurrentProfile()
{
	if (Opt.GamePath.IsEmpty()) return;
	RefreshDetectedGame();
	bool bManual = bOverrideGame && SelectedGameEnum != GAME_UNKNOWN;
	int StoredGame;
	if (bManual)
		StoredGame = SelectedGameEnum;
	else if (DetectedGame != GAME_UNKNOWN)
		StoredGame = DetectedGame;
	else
	{
		const CGameProfile* Existing = Opt.FindGameProfile(*Opt.GamePath);
		StoredGame = Existing ? Existing->GameId : GAME_UNKNOWN;
	}
	Opt.SetGameProfile(*Opt.GamePath, StoredGame, *Opt.AesKeyUrl, bManual);
}

void UIStartupDialog::SelectSavedProfile(int Index)
{
	if (Index < 0 || Index >= Opt.GameProfiles.Num()) return;
	FString NewPath = Opt.GameProfiles[Index].GamePath;
	FString NewUrl = Opt.GameProfiles[Index].AesKeyUrl;
	int NewGame = Opt.GameProfiles[Index].GameId;
	bool bNewOverride = Opt.GameProfiles[Index].bOverrideGame;

	SaveCurrentProfile();
	Opt.GamePath = NewPath;
	Opt.AesKeyUrl = NewUrl;
	bOverrideGame = bNewOverride && NewGame != GAME_UNKNOWN;
	if (NewGame != GAME_UNKNOWN)
		SetSelectedGame(NewGame);
	DetectedPath.Empty();
	RefreshDetectedGame();
}

bool UIStartupDialog::Show()
{
	SDL_Window* window = SDL_GL_GetCurrentWindow();
	if (!window) return false;

	GActiveStartupDialog = this;
	UIAutomation::ScreenScope automationScreen("startup");

	SDL_SetWindowTitle(window, "UE Viewer - Startup Options");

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

	// Restore options for the current directory profile.
	bOverrideGame = Opt.GameOverrideEnabled && Opt.GameOverride != GAME_UNKNOWN;
	if (bOverrideGame)
		SetSelectedGame(Opt.GameOverride);
	if (const CGameProfile* Profile = Opt.FindGameProfile(*Opt.GamePath))
	{
		Opt.AesKeyUrl = Profile->AesKeyUrl;
		if (Profile->bOverrideGame && Profile->GameId != GAME_UNKNOWN)
		{
			bOverrideGame = true;
			SetSelectedGame(Profile->GameId);
		}
		else
		{
			bOverrideGame = false;
		}
	}
	DetectedPath.Empty();
	RefreshDetectedGame();

	// Find current engine index
	const char* curEngine = GetEngineName(SelectedGameEnum);
	for (int i = 0; i < engineNames.Num(); i++)
	{
		if (!strcmp(engineNames[i], curEngine))
		{
			SelectedEngineIndex = i;
			break;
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
		RefreshDetectedGame();
		SaveCurrentProfile();
		bool bManual = bOverrideGame && SelectedGameEnum != GAME_UNKNOWN;
		Opt.GameOverrideEnabled = bManual;
		if (bManual)
			Opt.GameOverride = SelectedGameEnum;
		else
			Opt.GameOverride = (DetectedGame != GAME_UNKNOWN) ? DetectedGame : GAME_UNKNOWN;

		GActiveStartupDialog = NULL;
		return true;
	}

	GActiveStartupDialog = NULL;
	return false;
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

			RefreshDetectedGame();

			UITheme::DrawSectionHeader("Saved Game Directories", "switch saved folder, detected game and AES key");
			int CurrentSaved = -1;
			for (int i = 0; i < Opt.GameProfiles.Num(); i++)
			{
				if (GameProfilePathEquals(*Opt.GameProfiles[i].GamePath, *Opt.GamePath))
				{
					CurrentSaved = i;
					break;
				}
			}
			char profilePreview[700];
			if (CurrentSaved >= 0)
				GetProfileDisplayLabel(Opt.GameProfiles[CurrentSaved], profilePreview, sizeof(profilePreview));
			else
				appStrncpyz(profilePreview, "Select a saved game directory...", sizeof(profilePreview));
			ImGui::SetNextItemWidth(-1.0f);
			int SwitchTo = -1;
			if (ImGui::BeginCombo("##SavedGameDirs", profilePreview))
			{
				for (int i = 0; i < Opt.GameProfiles.Num(); i++)
				{
					char label[700];
					GetProfileDisplayLabel(Opt.GameProfiles[i], label, sizeof(label));
					bool isSelected = (i == CurrentSaved);
					if (ImGui::Selectable(label, isSelected))
						SwitchTo = i;
					if (ImGui::IsItemHovered())
					{
						const CGameProfile& P = Opt.GameProfiles[i];
						ImGui::SetTooltip("%s\nGame: %s\nAES key: %s", *P.GamePath,
							GetGameDisplayName(P.GameId),
							P.AesKeyUrl.IsEmpty() ? "(none)" : *P.AesKeyUrl);
					}
					if (isSelected) ImGui::SetItemDefaultFocus();
				}
				ImGui::EndCombo();
			}
			if (SwitchTo >= 0)
				SelectSavedProfile(SwitchTo);

			UITheme::DrawSectionHeader("Game Installation Directory", "folder containing .pak, .utoc, or game packages");
			if (UIFileDialog::DrawFolderPicker("Game Path", Opt.GamePath, "Select Game Installation Folder"))
				OnGamePathEdited(*Opt.GamePath);
			RefreshDetectedGame();

			UITheme::DrawSectionHeader("Game Detection");
			ImGui::TextColored(UITheme::Colors::TextMuted, "Auto-detected: %s", GetGameDisplayName(DetectedGame));
			if (ImGui::Checkbox("Override auto-detected game engine", &bOverrideGame))
			{
				if (bOverrideGame && DetectedGame != GAME_UNKNOWN)
					SetSelectedGame(DetectedGame);
				else if (!bOverrideGame)
					RefreshDetectedGame();
			}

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
				bool bExactUE4Version = !strcmp(selectedEngineName, "Unreal engine 4") &&
					SelectedGameEnum >= GAME_UE4_BASE && SelectedGameEnum < GAME_UE5_BASE &&
					SelectedGameEnum == GAME_UE4(GAME_UE4_GET_MINOR(SelectedGameEnum));
				if (bExactUE4Version)
				{
					snprintf(gameTitlePreview, sizeof(gameTitlePreview), "Unreal engine 4.%d", GAME_UE4_GET_MINOR(SelectedGameEnum));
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
						}
						if (isSelected) ImGui::SetItemDefaultFocus();
					}
					ImGui::EndCombo();
				}

				ImGui::Unindent(16.0f);
			}

			ImGui::Spacing();
			ImGui::TextUnformatted("AES key JSON URL or local file (optional)");
			char urlBuf[1024];
			appStrncpyz(urlBuf, *Opt.AesKeyUrl, sizeof(urlBuf));
			ImGui::SetNextItemWidth(-1.0f);
			if (ImGui::InputText("##AesKeyUrl", urlBuf, sizeof(urlBuf)))
				Opt.AesKeyUrl = urlBuf;
			ImGui::SameLine();
			if (ImGui::IsItemHovered())
				ImGui::SetTooltip("Saved per game directory and loaded automatically when that folder is opened");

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
