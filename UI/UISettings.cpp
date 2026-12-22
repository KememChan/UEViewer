#include "UISettings.h"
#include "UITheme.h"
#include "UIManager.h"
#include "UIAutomation.h"
#include "UIFileDialog.h"
#include "GlWindow.h"
#include <SDL2/SDL.h>
#include "backends/imgui_impl_sdl2.h"
#include "backends/imgui_impl_opengl2.h"
#include "imgui_internal.h"
#include <GL/gl.h>

static UISettingsDialog* GActiveSettingsDialog = NULL;

UISettingsDialog* UISettingsDialog::GetActive()
{
	return GActiveSettingsDialog;
}

UISettingsDialog::UISettingsDialog(CUmodelSettings& settings, OptionsKind kind)
:	Kind(kind)
,	OptRef(&settings)
,	Opt(settings)
{}

bool UISettingsDialog::Show()
{
	SDL_Window* window = SDL_GL_GetCurrentWindow();
	if (!window) return false;

	GActiveSettingsDialog = this;
	UIAutomation::ScreenScope automationScreen("settings");

	const char* windowTitle = "UE Viewer Options###SettingsModal";
	if (Kind == OPT_Export)
		windowTitle = "Export Options###SettingsModal";
	else if (Kind == OPT_Save)
		windowTitle = "Save Packages Options###SettingsModal";

	bConfirmed = false;
	bDone = false;

	struct FSettingsModalContext
	{
		UISettingsDialog* Dialog;
		SDL_Window* Window;
	};
	FSettingsModalContext modalCtx = { this, window };

	SetActiveModalRedraw([](void* data) {
		FSettingsModalContext* c = static_cast<FSettingsModalContext*>(data);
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
		*OptRef = Opt;
		OptRef->Export.Apply();
		OptRef->Save();
		GActiveSettingsDialog = NULL;
		return true;
	}

	GActiveSettingsDialog = NULL;
	return false;
}

void UISettingsDialog::DrawOneFrame(SDL_Window* window)
{
	ImGuiContext* g = ImGui::GetCurrentContext();
	if (!g || g->WithinFrameScope) return;

	UIManager::BeginFrame();

	ImGuiIO& io = ImGui::GetIO();
	ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
	ImGui::SetNextWindowSize(io.DisplaySize, ImGuiCond_Always);

		ImGuiWindowFlags winFlags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize |
		                            ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar |
		                            ImGuiWindowFlags_NoBringToFrontOnFocus;

		ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 6.0f));

		if (ImGui::Begin("##SettingsWindow", NULL, winFlags))
		{
			const char* titleBarText = "UE Viewer - Settings";
			if (Kind == OPT_Export)
				titleBarText = "UE Viewer - Export Options";
			else if (Kind == OPT_Save)
				titleBarText = "UE Viewer - Save Packages Options";

			SDL_SetWindowTitle(window, titleBarText);

			float contentHeight = ImGui::GetContentRegionAvail().y - 45.0f;
			ImGui::BeginChild("##SettingsContent", ImVec2(0, contentHeight), false);

			if (Kind == OPT_Export)
			{
				DrawExportTab();
			}
			else if (Kind == OPT_Save)
			{
				DrawSaveTab();
			}
			else
			{
				if (ImGui::BeginTabBar("##settingsTabs"))
				{
					if (ImGui::BeginTabItem("Export Options"))
					{
						DrawExportTab();
						ImGui::EndTabItem();
					}
					if (ImGui::BeginTabItem("Save Packages"))
					{
						DrawSaveTab();
						ImGui::EndTabItem();
					}
					if (ImGui::BeginTabItem("Preferences"))
					{
						DrawInterfaceTab();
						ImGui::EndTabItem();
					}
					ImGui::EndTabBar();
				}
			}

			ImGui::EndChild();

			ImGui::Separator();
			ImGui::Spacing();

			if (Kind == OPT_Export)
			{
				ImGui::Checkbox("Don't show this dialog window before export again", &Opt.bShowExportOptions);
			}
			else if (Kind == OPT_Save)
			{
				ImGui::Checkbox("Don't show this dialog window before save again", &Opt.bShowSaveOptions);
			}

			ImGui::SetCursorPosX(ImGui::GetWindowWidth() - 185.0f);
			if (UITheme::DrawPrimaryButton("OK", ImVec2(80.0f, 0.0f)))
			{
				bConfirmed = true;
				bDone = true;
			}
			ImGui::SameLine();
			if (ImGui::Button("Cancel", ImVec2(80.0f, 0.0f)))
			{
				bConfirmed = false;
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

		if (GCurrentApp)
		{
			GCurrentApp->ProcessDeferredWindowActions();
		}
}

void UISettingsDialog::DrawExportTab()
{
	UITheme::DrawSectionHeader("Destination Folder");
	UIFileDialog::DrawFolderPicker("Export Path", Opt.Export.ExportPath, "Select Export Target Folder");

	UITheme::DrawSectionHeader("Mesh Export Formats");

	// Skeletal mesh combo
	const char* const skelFormats[] = { "ActorX (psk / pskx)", "md5mesh", "glTF 2.0", "UEFormat (uemodel)" };
	int currentSkel = 0;
	if (Opt.Export.SkeletalMeshFormat == EExportMeshFormat::md5) currentSkel = 1;
	else if (Opt.Export.SkeletalMeshFormat == EExportMeshFormat::gltf) currentSkel = 2;
	else if (Opt.Export.SkeletalMeshFormat == EExportMeshFormat::uemodel) currentSkel = 3;

	ImGui::SetNextItemWidth(220.0f);
	if (ImGui::Combo("Skeletal Mesh", &currentSkel, skelFormats, ARRAY_COUNT(skelFormats)))
	{
		if (currentSkel == 0) Opt.Export.SkeletalMeshFormat = EExportMeshFormat::psk;
		else if (currentSkel == 1) Opt.Export.SkeletalMeshFormat = EExportMeshFormat::md5;
		else if (currentSkel == 2) Opt.Export.SkeletalMeshFormat = EExportMeshFormat::gltf;
		else if (currentSkel == 3) Opt.Export.SkeletalMeshFormat = EExportMeshFormat::uemodel;
	}

	// Static mesh combo
	const char* const statFormats[] = { "ActorX (pskx)", "glTF 2.0", "UEFormat (uemodel)" };
	int currentStat = 0;
	if (Opt.Export.StaticMeshFormat == EExportMeshFormat::gltf) currentStat = 1;
	else if (Opt.Export.StaticMeshFormat == EExportMeshFormat::uemodel) currentStat = 2;

	ImGui::SetNextItemWidth(220.0f);
	if (ImGui::Combo("Static Mesh", &currentStat, statFormats, ARRAY_COUNT(statFormats)))
	{
		if (currentStat == 0) Opt.Export.StaticMeshFormat = EExportMeshFormat::psk;
		else if (currentStat == 1) Opt.Export.StaticMeshFormat = EExportMeshFormat::gltf;
		else if (currentStat == 2) Opt.Export.StaticMeshFormat = EExportMeshFormat::uemodel;
	}

	ImGui::Checkbox("Export all available mesh LOD levels", &Opt.Export.ExportMeshLods);

	UITheme::DrawSectionHeader("Texture Export Formats");
	const char* const texFormats[] = { "TGA (RLE compressed)", "TGA (uncompressed)", "PNG" };
	int currentTex = 0;
	if (Opt.Export.TextureFormat == ETextureExportFormat::tga_uncomp) currentTex = 1;
	else if (Opt.Export.TextureFormat == ETextureExportFormat::png) currentTex = 2;

	ImGui::SetNextItemWidth(220.0f);
	if (ImGui::Combo("Texture Format", &currentTex, texFormats, ARRAY_COUNT(texFormats)))
	{
		if (currentTex == 0) Opt.Export.TextureFormat = ETextureExportFormat::tga;
		else if (currentTex == 1) Opt.Export.TextureFormat = ETextureExportFormat::tga_uncomp;
		else if (currentTex == 2) Opt.Export.TextureFormat = ETextureExportFormat::png;
	}

	ImGui::Checkbox("Export textures in DDS format when possible", &Opt.Export.ExportDdsTexture);

	UITheme::DrawSectionHeader("File Layout & Overwrite Rules");
	ImGui::Checkbox("Put all assets in one folder (model, materials, textures)", &Opt.Export.FlatExport);
	ImGui::Checkbox("Export material definitions (.mat) for Blender / DCC", &Opt.Export.ExportMaterials);
	ImGui::Checkbox("Mesh only (skip materials and textures)", &Opt.Export.ExportMeshOnly);
	ImGui::Checkbox("Compress UEFormat (.uemodel) with GZIP", &Opt.Export.CompressUEModel);
	ImGui::Checkbox("Use object groups instead of types for directory structure", &Opt.Export.SaveGroups);
	ImGui::Checkbox("Use original uncooked package names (UE3)", &Opt.Export.SaveUncooked);
	ImGui::Checkbox("Prevent existing files from being overwritten", &Opt.Export.DontOverwriteFiles);
}

void UISettingsDialog::DrawSaveTab()
{
	UITheme::DrawSectionHeader("Raw Packages Extraction");
	UIFileDialog::DrawFolderPicker("Save Target Path", Opt.SavePackages.SavePath, "Select Save Target Folder");

	ImGui::Spacing();
	ImGui::Checkbox("Preserve original directory hierarchy", &Opt.SavePackages.KeepDirectoryStructure);
}

void UISettingsDialog::DrawInterfaceTab()
{
	UITheme::DrawSectionHeader("Application & Viewport Preferences");
	ImGui::TextColored(UITheme::Colors::TextMuted, "Configuration is automatically saved to umodel.cfg");

	ImGui::Spacing();
	ImGui::Checkbox("Show Export Options dialog before export", &Opt.bShowExportOptions);
	ImGui::Checkbox("Show Save Packages dialog before raw save", &Opt.bShowSaveOptions);
}
