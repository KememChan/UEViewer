#include "Core.h"
#include "UnCore.h"

#if RENDERING

#include "UnObject.h"
#include "ViewerUI.h"
#include "ObjectViewer.h"
#include "GlWindow.h"
#include "CoreGL.h"
#include "Mesh/SkeletalMesh.h"
#include "Mesh/StaticMesh.h"
#include "MeshInstance/MeshInstance.h"
#include "UnrealMaterial/UnMaterial.h"
#include "UmodelTool/UmodelApp.h"
#include "RelevantModelFinder.h"

#include <SDL2/SDL.h>
#include "UI/UITheme.h"
#include "UI/UIManager.h"
#include "UI/UIAutomation.h"
#include "imgui.h"
#include "UIManager.h"
#include "backends/imgui_impl_sdl2.h"
#include "backends/imgui_impl_opengl2.h"

namespace ViewerUI
{

template<typename T> static inline T Clamp(T v, T minV, T maxV) { return v < minV ? minV : (v > maxV ? maxV : v); }
template<typename T> static inline T Min(T a, T b) { return a < b ? a : b; }
template<typename T> static inline T Max(T a, T b) { return a > b ? a : b; }

static bool bInitialized = false;
static bool bShowUI = true;
static bool bShowInspector = false;
static bool bShowAnimPanel = true;
static bool bExpandAnimTable = false;
static float inspectorWidth = 330.0f;
static bool bShowFPSHUD = true;
static int activeInspectorTab = 0; // 0=View, 1=Mesh, 2=Shading, 3=Materials, 4=Stats, 5=Weapons

// Filter state for animations
static char searchAnimFilter[128] = "";
static int  animFilterType = 0; // 0 = All, 1 = Standard (Non-Additive), 2 = Additive Only
static bool bAnimLoop = true;
static float animSpeed = 1.0f;
static bool bAnimPlaying = true;

// Export status notification
static char exportStatusMsg[128] = "";
static unsigned exportStatusTimer = 0;

// Active viewer reference and play/pause helper
static CObjectViewer* GCurrentViewer = NULL;

static void TogglePlayPause()
{
	CSkelMeshViewer* skelViewer = GCurrentViewer ? GCurrentViewer->AsSkelMeshViewer() : NULL;
	if (!skelViewer) return;

	CSkelMeshInstance* meshInst = skelViewer->GetSkelInst();
	if (!meshInst) return;

	bool bPlaying = (meshInst->GetAnimRate(0) != 0.0f);
	if (bPlaying)
	{
		skelViewer->PauseCurrentAnim();
		bAnimPlaying = false;
	}
	else
	{
		skelViewer->PlayCurrentAnim(bAnimLoop, animSpeed);
		bAnimPlaying = true;
	}
}

void Init(SDL_Window* window)
{
	if (bInitialized) return;

	IMGUI_CHECKVERSION();
	ImGui::CreateContext();

	ImGui_ImplSDL2_InitForOpenGL(window, NULL);
	ImGui_ImplOpenGL2_Init();

	bInitialized = true;
}

void Shutdown()
{
	if (!bInitialized) return;

	GCurrentViewer = NULL;
	bInitialized = false;
}

bool ProcessEvent(const SDL_Event* evt)
{
	if (!bInitialized) return false;

	// Toggle UI shortcut: F1 or ` (Tilde)
	if (evt->type == SDL_KEYDOWN)
	{
		if (evt->key.keysym.sym == SDLK_F1 || evt->key.keysym.sym == SDLK_BACKQUOTE)
		{
			ToggleVisible();
			return true;
		}
		if ((evt->key.keysym.mod & KMOD_CTRL) && (evt->key.keysym.mod & KMOD_SHIFT) && (evt->key.keysym.sym == SDLK_a))
		{
			CSkelMeshViewer* skelViewer = GCurrentViewer ? GCurrentViewer->AsSkelMeshViewer() : NULL;
			if (skelViewer && skelViewer->GetMesh() && GCurrentViewer->Object)
			{
				const TArray<FCompanionModelInfo>& companions = FRelevantModelDetector::GetCompanionModels(GCurrentViewer->Object, skelViewer->GetMesh());
				for (int i = 0; i < companions.Num(); i++)
				{
					if (!FRelevantModelDetector::IsAttached(companions[i].FileInfo))
					{
						FRelevantModelDetector::LoadAndAttachCompanion(companions[i], skelViewer);
						break;
					}
				}
			}
			return true;
		}
	}

	ImGuiIO& io = ImGui::GetIO();

	// Play / Pause shortcut: Space bar (when not typing in an active text box)
	if (evt->type == SDL_KEYDOWN && evt->key.keysym.sym == SDLK_SPACE && !evt->key.repeat)
	{
		if (!io.WantTextInput)
		{
			TogglePlayPause();
			return true;
		}
	}
	if (evt->type == SDL_KEYUP && evt->key.keysym.sym == SDLK_SPACE)
	{
		if (!io.WantTextInput)
		{
			return true;
		}
	}

	UIAutomation::OnRealInputEvent(evt);
	ImGui_ImplSDL2_ProcessEvent(evt);

	if (evt->type == SDL_MOUSEBUTTONUP && Viewport::MouseButtons != 0)
	{
		return false;
	}
	if (!io.WantCaptureMouse && evt->type == SDL_MOUSEWHEEL)
	{
		CSkelMeshViewer* skelViewer = GCurrentViewer ? GCurrentViewer->AsSkelMeshViewer() : NULL;
		if (skelViewer && skelViewer->Inst)
		{
			CSkelMeshInstance* meshInst = static_cast<CSkelMeshInstance*>(skelViewer->Inst);
			const CAnimSequence* seq = meshInst->GetAnim(0);
			if (seq && seq->NumFrames > 1)
			{
				float step = (SDL_GetModState() & KMOD_SHIFT) ? 0.2f : ((SDL_GetModState() & KMOD_CTRL) ? 5.0f : 1.0f);
				ScrubAnim(evt->wheel.y > 0 ? step : -step);
				return true;
			}
		}
	}
	if (io.WantCaptureMouse && (evt->type == SDL_MOUSEMOTION || evt->type == SDL_MOUSEBUTTONDOWN || evt->type == SDL_MOUSEBUTTONUP || evt->type == SDL_MOUSEWHEEL))
	{
		return true;
	}
	if (bShowUI && io.WantCaptureKeyboard && (evt->type == SDL_KEYDOWN || evt->type == SDL_KEYUP))
	{
		return true;
	}

	return false;
}

void StopPlayback()
{
	bAnimPlaying = false;
}

void ScrubAnim(float deltaFrames)
{
	if (!GCurrentViewer) return;
	CSkelMeshViewer* skelViewer = GCurrentViewer->AsSkelMeshViewer();
	if (!skelViewer || !skelViewer->Inst) return;
	CSkelMeshInstance* meshInst = static_cast<CSkelMeshInstance*>(skelViewer->Inst);
	const CAnimSequence* seq = meshInst->GetAnim(0);
	if (!seq || seq->NumFrames <= 1) return;

	float maxFrames = (float)(seq->NumFrames - 1);
	float curFrame = meshInst->GetAnimFrame(0);
	float newFrame = bound(curFrame + deltaFrames, 0.0f, maxFrames);
	skelViewer->SetAnimFrame(newFrame);
	bAnimPlaying = false;
}

void CycleAnim(int delta)
{
	if (!GCurrentViewer) return;
	CSkelMeshViewer* skelViewer = GCurrentViewer->AsSkelMeshViewer();
	if (!skelViewer || !skelViewer->Inst) return;
	CSkelMeshInstance* meshInst = static_cast<CSkelMeshInstance*>(skelViewer->Inst);
	const CAnimSet* animSet = meshInst->GetAnim();
	int numAnims = animSet ? animSet->Sequences.Num() : 0;
	if (numAnims <= 0) return;

	int newIdx = skelViewer->AnimIndex + delta;
	if (newIdx < 0) newIdx = numAnims - 1;
	if (newIdx >= numAnims) newIdx = 0;

	skelViewer->SelectAnim(newIdx);
	if (bAnimPlaying)
		skelViewer->PlayCurrentAnim(bAnimLoop, animSpeed);
}

void NewFrame()
{
	if (!bInitialized) return;

	UIManager::BeginFrame();
}

void ToggleVisible()
{
	bShowUI = !bShowUI;
}

bool IsVisible()
{
	return bShowUI;
}

void SetVisible(bool bVisible)
{
	bShowUI = bVisible;
}

bool IsFPSCounterVisible()
{
	return bShowFPSHUD;
}

void SetFPSCounterVisible(bool bVisible)
{
	bShowFPSHUD = bVisible;
}

bool IsInspectorVisible()
{
	return bShowInspector;
}

void SetInspectorVisible(bool bVisible)
{
	bShowInspector = bVisible;
}

int GetActiveInspectorTab()
{
	return activeInspectorTab;
}

void SetActiveInspectorTab(int tab)
{
	if (tab >= 0 && tab <= 5) activeInspectorTab = tab;
}

bool IsAnimPanelVisible()
{
	return bShowAnimPanel;
}

void SetAnimPanelVisible(bool bVisible)
{
	bShowAnimPanel = bVisible;
}

bool IsAnimTableExpanded()
{
	return bExpandAnimTable;
}

void SetAnimTableExpanded(bool bVisible)
{
	bExpandAnimTable = bVisible;
}

const char* GetAnimSearchFilter()
{
	return searchAnimFilter;
}

void SetAnimSearchFilter(const char* text)
{
	appStrncpyz(searchAnimFilter, text ? text : "", sizeof(searchAnimFilter));
}

int GetAnimFilterType()
{
	return animFilterType;
}

void SetAnimFilterType(int type)
{
	if (type >= 0 && type <= 2) animFilterType = type;
}

bool GetAnimLoop()
{
	return bAnimLoop;
}

void SetAnimLoop(bool bLoop)
{
	bAnimLoop = bLoop;
}

float GetAnimSpeed()
{
	return animSpeed;
}

void SetAnimSpeed(float speed)
{
	if (speed <= 0.0f) return;
	animSpeed = speed;
	if (GCurrentViewer)
	{
		CSkelMeshViewer* skelViewer = GCurrentViewer->AsSkelMeshViewer();
		if (skelViewer) skelViewer->SetAnimSpeed(speed);
	}
}

bool IsAnimPlaying()
{
	if (GCurrentViewer)
	{
		CSkelMeshViewer* skelViewer = GCurrentViewer->AsSkelMeshViewer();
		if (skelViewer && skelViewer->GetSkelInst())
			return skelViewer->GetSkelInst()->GetAnimRate(0) != 0.0f;
	}
	return bAnimPlaying;
}

void PlayAnimation(bool bLoop, float speed)
{
	bAnimLoop = bLoop;
	if (speed > 0.0f) animSpeed = speed;
	if (!GCurrentViewer) return;
	CSkelMeshViewer* skelViewer = GCurrentViewer->AsSkelMeshViewer();
	if (!skelViewer) return;
	skelViewer->PlayCurrentAnim(bAnimLoop, animSpeed);
	bAnimPlaying = true;
}

void PauseAnimation()
{
	if (GCurrentViewer)
	{
		CSkelMeshViewer* skelViewer = GCurrentViewer->AsSkelMeshViewer();
		if (skelViewer) skelViewer->PauseCurrentAnim();
	}
	bAnimPlaying = false;
}

bool WantCaptureMouse()
{
	if (!bInitialized || !bShowUI) return false;
	return ImGui::GetIO().WantCaptureMouse;
}

bool WantCaptureKeyboard()
{
	if (!bInitialized || !bShowUI) return false;
	return ImGui::GetIO().WantCaptureKeyboard;
}

// ----------------------------------------------------------------------------
// ----------------------------------------------------------------------------
// UI Rendering Sections
// ----------------------------------------------------------------------------

static void DrawInspectorPanel(CObjectViewer* viewer)
{
	ImGuiIO& io = ImGui::GetIO();
	CMeshViewer* meshViewer = viewer ? viewer->AsMeshViewer() : NULL;
	CSkelMeshViewer* skelViewer = viewer ? viewer->AsSkelMeshViewer() : NULL;
	CStatMeshViewer* statViewer = viewer ? viewer->AsStatMeshViewer() : NULL;

	float topOffset = ImGui::GetFrameHeight();
	if (topOffset < 32.0f) topOffset = 32.0f;

	float maxAllowedW = io.DisplaySize.x * 0.45f;
	float currentWidth = Clamp(inspectorWidth, 220.0f, Max(220.0f, maxAllowedW));
	if (io.DisplaySize.x < 700.0f)
	{
		currentWidth = Min(currentWidth, io.DisplaySize.x * 0.38f);
	}

	float panelHeight = io.DisplaySize.y - topOffset;

	if (!bShowInspector)
	{
		ImGui::SetNextWindowPos(ImVec2(8.0f, topOffset + 8.0f));
		ImGui::SetNextWindowBgAlpha(0.85f);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 5.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
		if (ImGui::Begin("##InspectorToggle", NULL, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings))
		{
			if (UITheme::DrawIconTextButton("##ShowProps", UITheme::ICON_CHEVRON_RIGHT, "Properties", ImVec2(0, 0), "Show Properties Inspector"))
			{
				bShowInspector = true;
			}
		}
		ImGui::End();
		ImGui::PopStyleVar(2);
		return;
	}

	ImGui::SetNextWindowPos(ImVec2(0.0f, topOffset), ImGuiCond_Always);
	ImGui::SetNextWindowSize(ImVec2(currentWidth, panelHeight), ImGuiCond_Always);
	ImGui::SetNextWindowBgAlpha(0.96f);

	ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove |
	                         ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
	                         ImGuiWindowFlags_NoBringToFrontOnFocus;

	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 8.0f));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);

	if (ImGui::Begin("##ModelInspectorDock", NULL, flags))
	{
		// Clean File Pilot Header
		ImGui::TextColored(UITheme::Colors::TextBright, "PROPERTIES");
		ImGui::SameLine(0, 8.0f);
		if (skelViewer) UITheme::DrawPillBadge("Skeletal", UITheme::Colors::PrimaryBg, UITheme::Colors::Primary);
		else if (statViewer) UITheme::DrawPillBadge("Static", UITheme::Colors::PrimaryBg, UITheme::Colors::Primary);
		else UITheme::DrawPillBadge("Object", UITheme::Colors::PrimaryBg, UITheme::Colors::TextMuted);

		ImGui::SameLine(currentWidth - 34.0f);
		if (UITheme::DrawIconButton("##HideProps", UITheme::ICON_CHEVRON_LEFT, ImVec2(24.0f, 22.0f), "Hide Properties Inspector"))
		{
			bShowInspector = false;
		}

		ImGui::Separator();
		ImGui::Spacing();

		// Modern Pill Tab Navigation
		if (UITheme::DrawTabPill("View", activeInspectorTab == 0)) activeInspectorTab = 0;
		ImGui::SameLine(0, 4.0f);
		if (meshViewer)
		{
			if (UITheme::DrawTabPill("Mesh", activeInspectorTab == 1)) activeInspectorTab = 1;
			ImGui::SameLine(0, 4.0f);
		}
		if (skelViewer)
		{
			if (UITheme::DrawTabPill("Weapons", activeInspectorTab == 5)) activeInspectorTab = 5;
			ImGui::SameLine(0, 4.0f);
		}
		if (UITheme::DrawTabPill("Shading", activeInspectorTab == 2)) activeInspectorTab = 2;
		ImGui::SameLine(0, 4.0f);
		if (meshViewer)
		{
			if (UITheme::DrawTabPill("Materials", activeInspectorTab == 3)) activeInspectorTab = 3;
			ImGui::SameLine(0, 4.0f);
		}
		if (UITheme::DrawTabPill("Stats", activeInspectorTab == 4)) activeInspectorTab = 4;

		ImGui::Spacing();

		// Scrollable Content Area (Never cuts off controls)
		ImGui::BeginChild("##InspectorChildContent", ImVec2(0, 0), false, ImGuiWindowFlags_AlwaysVerticalScrollbar);

		// TAB 0: VIEW (Camera & Navigation)
		if (activeInspectorTab == 0)
		{
			ImGui::TextColored(UITheme::Colors::TextMuted, "Model Navigation");
			float navW = (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f;
			if (ImGui::Button("< Prev Model", ImVec2(navW, 26.0f)))
			{
				GApplication.CycleModel(-1);
			}
			if (ImGui::IsItemHovered()) ImGui::SetTooltip("Cycle to previous model in folder (PgUp / Ctrl+Left)");
			ImGui::SameLine(0, 6.0f);
			if (ImGui::Button("Next Model >", ImVec2(navW, 26.0f)))
			{
				GApplication.CycleModel(1);
			}
			if (ImGui::IsItemHovered()) ImGui::SetTooltip("Cycle to next model in folder (PgDn / Ctrl+Right)");

			ImGui::Spacing();
			ImGui::Separator();
			ImGui::Spacing();

			// Scene Models (Multi-model append management)
			int totalAppended = CMeshViewer::GetAppendedMeshCount();
			ImGui::TextColored(UITheme::Colors::TextMuted, "Scene Models (%d)", 1 + totalAppended);

			// Base primary model
			ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.12f, 0.14f, 0.18f, 0.70f));
			ImGui::BeginChild("##BaseModelCard", ImVec2(0, 32.0f), true, ImGuiWindowFlags_NoScrollbar);
			ImGui::TextColored(UITheme::Colors::Primary, "[Base]");
			ImGui::SameLine();
			const char* baseName = (viewer && viewer->Object) ? viewer->Object->Name : "None";
			ImGui::TextUnformatted(baseName);
			ImGui::EndChild();
			ImGui::PopStyleColor();

			// Appended skeletal models
			for (int i = 0; i < CSkelMeshViewer::TaggedMeshes.Num(); i++)
			{
				CSkelMeshInstance* tagInst = CSkelMeshViewer::TaggedMeshes[i];
				if (skelViewer && tagInst->pMesh == skelViewer->GetMesh())
					continue;

				ImGui::PushID(tagInst);
				ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.10f, 0.12f, 0.15f, 0.60f));
				char childId[32];
				snprintf(childId, sizeof(childId), "##Skel_%d", i);
				ImGui::BeginChild(childId, ImVec2(0, 32.0f), true, ImGuiWindowFlags_NoScrollbar);

				ImGui::TextColored(ImVec4(0.4f, 0.8f, 1.0f, 1.0f), "[Skel]");
				ImGui::SameLine();
				const char* mName = (tagInst->pMesh && tagInst->pMesh->OriginalMesh) ? tagInst->pMesh->OriginalMesh->Name : "SkelMesh";
				ImGui::TextUnformatted(mName);
				FMeshAttachment* attSkel = FRelevantModelDetector::GetAttachment(tagInst);
				if (attSkel && attSkel->bAttached)
				{
					ImGui::SameLine();
					UITheme::DrawPillBadge(attSkel->SocketOrBoneName, UITheme::Colors::SuccessBg, UITheme::Colors::Success);
				}

				ImGui::SameLine(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - 60.0f);
				ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.6f, 0.2f, 0.2f, 0.7f));
				ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.8f, 0.25f, 0.25f, 0.9f));
				if (ImGui::Button("Remove", ImVec2(60.0f, 20.0f)))
				{
					CSkelMeshViewer::RemoveTaggedMesh(i);
					ImGui::PopStyleColor(2);
					ImGui::EndChild();
					ImGui::PopStyleColor();
					ImGui::PopID();
					break;
				}
				ImGui::PopStyleColor(2);

				ImGui::EndChild();
				ImGui::PopStyleColor();
				ImGui::PopID();
			}

			// Appended static models
			for (int i = 0; i < CMeshViewer::TaggedStaticMeshes.Num(); i++)
			{
				CStatMeshInstance* tagInst = CMeshViewer::TaggedStaticMeshes[i];
				ImGui::PushID(tagInst);
				ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.10f, 0.12f, 0.15f, 0.60f));
				char childId[32];
				snprintf(childId, sizeof(childId), "##Stat_%d", i);
				ImGui::BeginChild(childId, ImVec2(0, 32.0f), true, ImGuiWindowFlags_NoScrollbar);

				ImGui::TextColored(ImVec4(0.9f, 0.7f, 0.3f, 1.0f), "[Stat]");
				ImGui::SameLine();
				CStaticMesh* sm = tagInst->GetMesh();
				const char* mName = (sm && sm->OriginalMesh) ? sm->OriginalMesh->Name : "StaticMesh";
				ImGui::TextUnformatted(mName);
				FMeshAttachment* attStat = FRelevantModelDetector::GetAttachment(tagInst);
				if (attStat && attStat->bAttached)
				{
					ImGui::SameLine();
					UITheme::DrawPillBadge(attStat->SocketOrBoneName, UITheme::Colors::SuccessBg, UITheme::Colors::Success);
				}

				ImGui::SameLine(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - 60.0f);
				ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.6f, 0.2f, 0.2f, 0.7f));
				ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.8f, 0.25f, 0.25f, 0.9f));
				if (ImGui::Button("Remove", ImVec2(60.0f, 20.0f)))
				{
					CMeshViewer::RemoveTaggedStaticMesh(i);
					ImGui::PopStyleColor(2);
					ImGui::EndChild();
					ImGui::PopStyleColor();
					ImGui::PopID();
					break;
				}
				ImGui::PopStyleColor(2);

				ImGui::EndChild();
				ImGui::PopStyleColor();
				ImGui::PopID();
			}

			ImGui::Spacing();
			float actW = (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f;
			if (ImGui::Button("+ Append Model...", ImVec2(actW, 26.0f)))
			{
				UIManager::DeferShowPackageUI(true);
			}
			if (ImGui::IsItemHovered()) ImGui::SetTooltip("Open package browser to append another model (Ctrl+Shift+O)");

			ImGui::SameLine(0, 6.0f);
			if (ImGui::Button("Clear All", ImVec2(actW, 26.0f)))
			{
				GApplication.ClearAppendedMeshes();
			}
			if (ImGui::IsItemHovered()) ImGui::SetTooltip("Clear all appended models from the scene");

			// Suggested Companions quick card
			if (skelViewer && skelViewer->GetMesh() && viewer->Object)
			{
				const TArray<FCompanionModelInfo>& companions = FRelevantModelDetector::GetCompanionModels(viewer->Object, skelViewer->GetMesh());
				if (companions.Num() > 0)
				{
					ImGui::Spacing();
					ImGui::TextColored(UITheme::Colors::Primary, "Suggested Companions (%d)", companions.Num());
					int dispCount = Min(companions.Num(), 3);
					for (int c = 0; c < dispCount; c++)
					{
						const FCompanionModelInfo& comp = companions[c];
						ImGui::PushID(c);
						ImGui::TextUnformatted(*comp.CleanFilename);
						ImGui::SameLine(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - 72.0f);
						bool bAttached = FRelevantModelDetector::IsAttached(comp.FileInfo);
						if (bAttached)
						{
							UITheme::DrawPillBadge("Attached", UITheme::Colors::SuccessBg, UITheme::Colors::Success);
						}
						else
						{
							if (ImGui::Button("+ Attach", ImVec2(72.0f, 20.0f)))
							{
								bool bOk = FRelevantModelDetector::LoadAndAttachCompanion(comp, skelViewer);
								if (bOk)
								{
									UITheme::PushToastFormatted(UITheme::TOAST_SUCCESS, 3.5f, "Attached: %s", *comp.CleanFilename);
								}
								else
								{
									UITheme::PushToastFormatted(UITheme::TOAST_ERROR, 3.5f, "Failed to attach %s", *comp.CleanFilename);
								}
							}
						}
						ImGui::PopID();
					}
					if (companions.Num() > 3)
					{
						if (ImGui::SmallButton("Manage Companions & Sockets ->"))
						{
							activeInspectorTab = 5;
						}
					}
				}
			}

			// Layout Mode (Multipart vs Side-by-Side)
			ImGui::Spacing();
			ImGui::TextColored(UITheme::Colors::TextMuted, "Layout Mode");
			float layoutBtnW = (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f;
			if (UITheme::DrawTabPill("Multipart (Origin)", CMeshViewer::LayoutMode == 0, ImVec2(layoutBtnW, 24.0f)))
			{
				CMeshViewer::LayoutMode = 0;
				CMeshViewer::UpdateAppendedMeshTransforms();
			}
			ImGui::SameLine(0, 6.0f);
			if (UITheme::DrawTabPill("Side-by-Side", CMeshViewer::LayoutMode == 1, ImVec2(layoutBtnW, 24.0f)))
			{
				CMeshViewer::LayoutMode = 1;
				CMeshViewer::UpdateAppendedMeshTransforms();
			}

			if (CMeshViewer::LayoutMode == 1)
			{
				ImGui::Spacing();
				ImGui::TextColored(UITheme::Colors::TextMuted, "Model Spacing: %.0f cm", CMeshViewer::ModelSpacing);
				ImGui::SetNextItemWidth(-1.0f);
				if (ImGui::SliderFloat("##ModelSpacing", &CMeshViewer::ModelSpacing, 20.0f, 500.0f, "%.0f cm"))
				{
					CMeshViewer::UpdateAppendedMeshTransforms();
				}
			}

			// Quick-add models from loaded packages (if any)
			int unappendedCount = 0;
			for (int objIdx = 0; objIdx < UObject::GObjObjects.Num() && unappendedCount < 5; objIdx++)
			{
				UObject* obj = UObject::GObjObjects[objIdx];
				if (!obj || (viewer && viewer->Object == obj)) continue;
				if (CUmodelApp::Is3DModel(obj))
				{
					bool bAlreadyTagged = false;
					for (int t = 0; t < CSkelMeshViewer::TaggedMeshes.Num(); t++)
					{
						if (CSkelMeshViewer::TaggedMeshes[t]->pMesh && CSkelMeshViewer::TaggedMeshes[t]->pMesh->OriginalMesh == obj)
						{
							bAlreadyTagged = true;
							break;
						}
					}
					for (int t = 0; t < CMeshViewer::TaggedStaticMeshes.Num(); t++)
					{
						if (CMeshViewer::TaggedStaticMeshes[t]->GetMesh() && CMeshViewer::TaggedStaticMeshes[t]->GetMesh()->OriginalMesh == obj)
						{
							bAlreadyTagged = true;
							break;
						}
					}
					if (!bAlreadyTagged)
					{
						if (unappendedCount == 0)
						{
							ImGui::Spacing();
							ImGui::TextColored(UITheme::Colors::TextMuted, "Quick Add (Loaded in Memory):");
						}
						unappendedCount++;
						char addLabel[128];
						snprintf(addLabel, sizeof(addLabel), "+ %s", obj->Name);
						if (ImGui::Button(addLabel, ImVec2(-1.0f, 22.0f)))
						{
							GApplication.AppendMesh(obj);
							break;
						}
					}
				}
			}

			ImGui::Spacing();
			ImGui::Separator();
			ImGui::Spacing();

			ImGui::TextColored(UITheme::Colors::TextMuted, "Camera Mode");
			const char* cameraModes[] = { "Free Camera", "Orbit & Track (Blender)" };
			int currentCam = GCameraMode;
			ImGui::SetNextItemWidth(-1.0f);
			if (ImGui::Combo("##CameraMode", &currentCam, cameraModes, IM_ARRAYSIZE(cameraModes)))
			{
				SetCameraMode(currentCam);
			}

			ImGui::Spacing();
			float fov = GetCameraFOV();
			ImGui::TextColored(UITheme::Colors::TextMuted, "Field of View (FOV): %.0f deg", fov);
			ImGui::SetNextItemWidth(-1.0f);
			if (ImGui::SliderFloat("##FOV", &fov, 10.0f, 120.0f, "%.0f deg"))
			{
				SetCameraFOV(fov);
			}

			ImGui::Spacing();
			float dist = GetCameraDistance();
			ImGui::TextColored(UITheme::Colors::TextMuted, "Camera Distance: %.0f", dist);
			ImGui::SetNextItemWidth(-1.0f);
			if (ImGui::SliderFloat("##Distance", &dist, 25.0f, 2048.0f, "%.0f"))
			{
				SetCameraDistance(dist);
			}

			ImGui::Spacing();
			ImGui::TextColored(UITheme::Colors::TextMuted, "Quick Alignment");
			float btnW = (ImGui::GetContentRegionAvail().x - 12.0f) / 3.0f;
			if (ImGui::Button("Front", ImVec2(btnW, 26.0f)))
			{
				SetCameraAngles(180.0f, 0.0f);
			}
			ImGui::SameLine(0, 6.0f);
			if (ImGui::Button("Side", ImVec2(btnW, 26.0f)))
			{
				SetCameraAngles(270.0f, 0.0f);
			}
			ImGui::SameLine(0, 6.0f);
			if (ImGui::Button("Top", ImVec2(btnW, 26.0f)))
			{
				SetCameraAngles(180.0f, -89.0f);
			}

			ImGui::Spacing();
			float btnHalf = (ImGui::GetContentRegionAvail().x - 6.0f) / 2.0f;
			if (ImGui::Button("Focus (F)", ImVec2(btnHalf, 28.0f)))
			{
				if (viewer) FocusCameraOnPoint(viewer->GetObjectOrigin());
			}
			ImGui::SameLine(0, 6.0f);
			if (ImGui::Button("Reset (R)", ImVec2(btnHalf, 28.0f)))
			{
				ResetView();
			}
		}
		// TAB 1: MESH (Geometry, Skeleton, Flags)
		else if (activeInspectorTab == 1 && meshViewer)
		{
			ImGui::TextColored(UITheme::Colors::TextMuted, "Display Flags");
			ImGui::Checkbox("Wireframe (W)", &meshViewer->Wireframe);

			bool bNormals = (meshViewer->DrawFlags & DF_SHOW_NORMALS) != 0;
			if (ImGui::Checkbox("Normals (N)", &bNormals))
			{
				if (bNormals) meshViewer->DrawFlags |= DF_SHOW_NORMALS;
				else          meshViewer->DrawFlags &= ~DF_SHOW_NORMALS;
			}

			CMeshInstance* inst = meshViewer->GetMeshInst();
			if (inst)
			{
				ImGui::Checkbox("Vertex Colors (C)", &inst->bVertexColors);
				ImGui::Checkbox("Material IDs (M)", &inst->bColorMaterials);
			}

			if (skelViewer && skelViewer->GetMesh())
			{
				CSkelMeshInstance* skelInst = skelViewer->GetSkelInst();
				CSkeletalMesh* skelMesh = skelViewer->GetMesh();
				int numLods = skelMesh->Lods.Num();
				if (skelInst && numLods > 1)
				{
					ImGui::Spacing();
					int currentLod = skelInst->LodIndex;
					if (currentLod < 0) currentLod = 0;
					ImGui::TextColored(UITheme::Colors::TextMuted, "LOD Level (L)");
					ImGui::SetNextItemWidth(-1.0f);
					if (ImGui::SliderInt("##LODLevel", &currentLod, 0, numLods - 1))
					{
						skelInst->LodIndex = currentLod;
					}
				}

				int lodIdx = (skelInst && skelInst->LodIndex >= 0 && skelInst->LodIndex < numLods) ? skelInst->LodIndex : 0;
				int numUV = (skelInst && numLods > 0) ? skelMesh->Lods[lodIdx].NumTexCoords : 1;
				if (skelInst && numUV > 1)
				{
					ImGui::Spacing();
					int currentUV = skelInst->UVIndex;
					ImGui::TextColored(UITheme::Colors::TextMuted, "UV Channel (U)");
					ImGui::SetNextItemWidth(-1.0f);
					if (ImGui::SliderInt("##UVChannel", &currentUV, 0, numUV - 1))
					{
						skelInst->UVIndex = currentUV;
					}
				}
			}

			if (skelViewer)
			{
				ImGui::Separator();
				ImGui::Spacing();
				ImGui::TextColored(UITheme::Colors::TextMuted, "Skeleton & Bones");
				const char* skelModes[] = { "Hide Skeleton", "Mesh + Bones", "Bones Only" };
				ImGui::SetNextItemWidth(-1.0f);
				ImGui::Combo("##SkelCombo", &skelViewer->ShowSkel, skelModes, IM_ARRAYSIZE(skelModes));

				ImGui::Checkbox("Bone Labels (B)", &skelViewer->ShowLabels);
				ImGui::Checkbox("Sockets (A)", &skelViewer->ShowAttach);

				bool bShowInf = (meshViewer->DrawFlags & DF_SHOW_INFLUENCES) != 0;
				if (ImGui::Checkbox("Vertex Weights (I)", &bShowInf))
				{
					if (bShowInf) meshViewer->DrawFlags |= DF_SHOW_INFLUENCES;
					else          meshViewer->DrawFlags &= ~DF_SHOW_INFLUENCES;
				}

				ImGui::Spacing();
				if (ImGui::Button("Dump Bones to Log", ImVec2(-1.0f, 26.0f)))
				{
					CSkelMeshInstance* skelInst = skelViewer->GetSkelInst();
					if (skelInst) skelInst->DumpBones();
				}
			}
		}
		// TAB 2: SHADING (Lighting Presets & Sliders)
		else if (activeInspectorTab == 2)
		{
			ImGui::TextColored(UITheme::Colors::TextMuted, "Lighting Preset");
			const char* lightModes[] = { "Anime Unlit (Pure)", "Studio HDRI", "Outdoor Sunlight", "Headlamp" };
			int currentLight = GLightingMode;
			ImGui::SetNextItemWidth(-1.0f);
			if (ImGui::Combo("##LightPreset", &currentLight, lightModes, IM_ARRAYSIZE(lightModes)))
			{
				GLightingMode = currentLight;
			}

			ImGui::Spacing();
			ImGui::TextColored(UITheme::Colors::TextMuted, "Brightness");
			ImGui::SetNextItemWidth(-1.0f);
			ImGui::SliderFloat("##Brightness", &GLightIntensity, 0.0f, 3.0f, "%.2fx");

			ImGui::Spacing();
			ImGui::TextColored(UITheme::Colors::TextMuted, "HDRI / Key Light Yaw");
			ImGui::SetNextItemWidth(-1.0f);
			ImGui::SliderFloat("##OrbitYaw", &GLightYaw, 0.0f, 360.0f, "%.0f deg");
			if (ImGui::IsItemHovered()) ImGui::SetTooltip("Rotate the studio/outdoor HDRI and key light around the character");

			ImGui::Spacing();
			ImGui::TextColored(UITheme::Colors::TextMuted, "HDRI / Key Light Pitch");
			ImGui::SetNextItemWidth(-1.0f);
			ImGui::SliderFloat("##OrbitPitch", &GLightPitch, -85.0f, 85.0f, "%.0f deg");
			if (ImGui::IsItemHovered()) ImGui::SetTooltip("Move the HDRI and key light between low bounce and overhead lighting");

			ImGui::Spacing();
			if (ImGui::Button("Reset Lighting", ImVec2(-1.0f, 28.0f)))
			{
				GLightingMode = LIGHTING_STUDIO;
				GLightIntensity = 1.0f;
				GLightYaw = 45.0f;
				GLightPitch = 35.0f;
			}
		}
		// TAB 3: MATERIALS
		else if (activeInspectorTab == 3 && meshViewer)
		{
			if (skelViewer && skelViewer->GetMesh())
			{
				CSkelMeshInstance* skelInst = skelViewer->GetSkelInst();
				CSkeletalMesh* skelMesh = skelViewer->GetMesh();
				if (skelInst && skelMesh && skelMesh->Lods.Num() > 0)
				{
					int lodIdx = (skelInst->LodIndex >= 0 && skelInst->LodIndex < skelMesh->Lods.Num()) ? skelInst->LodIndex : 0;
					const CSkelMeshLod& lod = skelMesh->Lods[lodIdx];
					if (ImGui::BeginTable("MaterialsTable", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0, 0)))
					{
						ImGui::TableSetupColumn("Slot", ImGuiTableColumnFlags_WidthFixed, 36.0f);
						ImGui::TableSetupColumn("Material", ImGuiTableColumnFlags_WidthStretch);
						ImGui::TableSetupColumn("Faces", ImGuiTableColumnFlags_WidthFixed, 55.0f);
						ImGui::TableHeadersRow();

						for (int s = 0; s < lod.Sections.Num(); s++)
						{
							const CMeshSection& sec = lod.Sections[s];
							ImGui::TableNextRow();
							ImGui::TableNextColumn();
							ImGui::Text("%d", s);
							ImGui::TableNextColumn();
							ImGui::TextUnformatted(sec.Material ? sec.Material->Name : "None");
							ImGui::TableNextColumn();
							ImGui::Text("%d", sec.NumFaces);
						}
						ImGui::EndTable();
					}
				}
			}
			else
			{
				ImGui::TextColored(UITheme::Colors::TextMuted, "No materials loaded.");
			}
		}
		// TAB 4: STATS
		else if (activeInspectorTab == 4)
		{
			float curFps = ImGui::GetIO().Framerate;
			float curMs = (curFps > 0.0f) ? (1000.0f / curFps) : 0.0f;
			ImGui::TextColored(UITheme::Colors::TextMuted, "Rendering Performance");
			UITheme::DrawFPSBadge(curFps, curMs, true);
			ImGui::Spacing();
			ImGui::Separator();
			ImGui::Spacing();

			const char* objName = (viewer && viewer->Object) ? viewer->Object->Name : "Unknown";
			if (skelViewer && skelViewer->GetMesh())
			{
				CSkeletalMesh* sm = skelViewer->GetMesh();
				ImGui::TextColored(UITheme::Colors::Primary, "%s", objName);
				ImGui::TextColored(UITheme::Colors::TextMuted, "Type: Skeletal Mesh");
				ImGui::Text("LOD Count: %d", sm->Lods.Num());
				ImGui::Separator();
				for (int l = 0; l < sm->Lods.Num(); l++)
				{
					const CSkelMeshLod& lod = sm->Lods[l];
					ImGui::BulletText("LOD %d: %d verts, %d sections", l, lod.NumVerts, lod.Sections.Num());
				}
			}
			else if (statViewer && statViewer->GetStaticMesh())
			{
				CStaticMesh* sm = statViewer->GetStaticMesh();
				ImGui::TextColored(UITheme::Colors::Primary, "%s", objName);
				ImGui::TextColored(UITheme::Colors::TextMuted, "Type: Static Mesh");
				ImGui::Text("LOD Count: %d", sm->Lods.Num());
				ImGui::Separator();
				for (int l = 0; l < sm->Lods.Num(); l++)
				{
					const CStaticMeshLod& lod = sm->Lods[l];
					ImGui::BulletText("LOD %d: %d verts, %d sections", l, lod.NumVerts, lod.Sections.Num());
				}
			}
			else
			{
				ImGui::TextColored(UITheme::Colors::TextMuted, "No mesh stats available.");
			}
		}
		// TAB 5: WEAPONS & PROPS (Smart Detection, Sockets & Synchronized Animation)
		else if (activeInspectorTab == 5 && skelViewer)
		{
			CSkeletalMesh* charMesh = skelViewer->GetMesh();
			ImGui::TextColored(UITheme::Colors::TextBright, "COMPANIONS & WEAPONS");
			ImGui::TextColored(UITheme::Colors::TextMuted, "Smart detection, sockets & anim sync");
			ImGui::Spacing();
			ImGui::Separator();
			ImGui::Spacing();

			// 1. Detected Companion Models
			const TArray<FCompanionModelInfo>& companions = FRelevantModelDetector::GetCompanionModels(viewer->Object, charMesh);

			// Category counts
			int countProps = 0;
			int countComp = 0;
			int countWeap = 0;
			int countParts = 0;
			for (int i = 0; i < companions.Num(); i++)
			{
				switch (companions[i].CategoryType)
				{
					case CAT_PROPS_SIGNATURE: countProps++; break;
					case CAT_COMPATIBLE_WEAPONS: countComp++; break;
					case CAT_ALL_WEAPONS: countWeap++; break;
					case CAT_PARTS: countParts++; break;
					default: break;
				}
			}

			static int s_CompCatFilter = -1; // -1 = All, 0 = Props, 1 = Compatible, 2 = Armory, 3 = Parts
			static char s_CompSearch[64] = "";

			ImGui::TextColored(UITheme::Colors::Primary, "Detected Models (%d)", companions.Num());
			if (companions.Num() == 0)
			{
				ImGui::TextColored(UITheme::Colors::TextMuted, "No companion models detected for this asset.");
				ImGui::Spacing();
				if (ImGui::Button("+ Append Model from Browser...", ImVec2(-1.0f, 26.0f)))
				{
					UIManager::DeferShowPackageUI(true);
				}
			}
			else
			{
				UITheme::DrawSearchBar("##compSearch", s_CompSearch, sizeof(s_CompSearch), "Search weapons & props...");
				ImGui::Spacing();

				// Category tabs
				char tabBuf[64];
				snprintf(tabBuf, sizeof(tabBuf), "All (%d)", companions.Num());
				if (UITheme::DrawTabPill(tabBuf, s_CompCatFilter == -1)) s_CompCatFilter = -1;

				if (countProps > 0)
				{
					ImGui::SameLine(0, 4.0f);
					snprintf(tabBuf, sizeof(tabBuf), "Props & Sig (%d)", countProps);
					if (UITheme::DrawTabPill(tabBuf, s_CompCatFilter == 0)) s_CompCatFilter = 0;
				}
				if (countComp > 0)
				{
					ImGui::SameLine(0, 4.0f);
					snprintf(tabBuf, sizeof(tabBuf), "Compatible (%d)", countComp);
					if (UITheme::DrawTabPill(tabBuf, s_CompCatFilter == 1)) s_CompCatFilter = 1;
				}
				if (countWeap > 0)
				{
					ImGui::SameLine(0, 4.0f);
					snprintf(tabBuf, sizeof(tabBuf), "Armory (%d)", countWeap);
					if (UITheme::DrawTabPill(tabBuf, s_CompCatFilter == 2)) s_CompCatFilter = 2;
				}
				if (countParts > 0)
				{
					ImGui::SameLine(0, 4.0f);
					snprintf(tabBuf, sizeof(tabBuf), "Parts (%d)", countParts);
					if (UITheme::DrawTabPill(tabBuf, s_CompCatFilter == 3)) s_CompCatFilter = 3;
				}
				ImGui::Spacing();

				int displayedCount = 0;
				int totalFilteredCount = 0;
				const int maxCardsToDisplay = 50;

				for (int c = 0; c < companions.Num(); c++)
				{
					const FCompanionModelInfo& comp = companions[c];
					if (s_CompCatFilter == 0 && comp.CategoryType != CAT_PROPS_SIGNATURE) continue;
					if (s_CompCatFilter == 1 && comp.CategoryType != CAT_COMPATIBLE_WEAPONS) continue;
					if (s_CompCatFilter == 2 && comp.CategoryType != CAT_ALL_WEAPONS) continue;
					if (s_CompCatFilter == 3 && comp.CategoryType != CAT_PARTS) continue;

					if (s_CompSearch[0] != '\0')
					{
						if (!appStristr(*comp.CleanFilename, s_CompSearch) &&
							!appStristr(*comp.PackagePath, s_CompSearch) &&
							!appStristr(*comp.Category, s_CompSearch))
						{
							continue;
						}
					}

					totalFilteredCount++;
					if (displayedCount >= maxCardsToDisplay) continue;
					displayedCount++;

					ImGui::PushID(c);

					ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.12f, 0.14f, 0.18f, 0.65f));
					char cardId[32];
					snprintf(cardId, sizeof(cardId), "##CompCard_%d", c);
					ImGui::BeginChild(cardId, ImVec2(0, 56.0f), ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar);

					ImGui::TextUnformatted(*comp.CleanFilename);
					ImGui::SameLine();
					UITheme::DrawPillBadge(*comp.Category, UITheme::Colors::PrimaryBg, UITheme::Colors::Primary);

					ImGui::TextColored(UITheme::Colors::TextMuted, "%s", *comp.PackagePath);

					float compBtnPos = ImGui::GetWindowWidth() - 105.0f;
					if (compBtnPos > ImGui::GetCursorPosX() + 10.0f) ImGui::SameLine(compBtnPos);
					else ImGui::SameLine();
					bool bAttached = FRelevantModelDetector::IsAttached(comp.FileInfo);
					if (bAttached)
					{
						UITheme::DrawPillBadge("Attached", UITheme::Colors::SuccessBg, UITheme::Colors::Success);
					}
					else
					{
						if (ImGui::Button("+ Attach & Sync", ImVec2(95.0f, 22.0f)))
						{
							bool bOk = FRelevantModelDetector::LoadAndAttachCompanion(comp, skelViewer);
							if (bOk)
							{
								UITheme::PushToastFormatted(UITheme::TOAST_SUCCESS, 3.5f, "Attached: %s", *comp.CleanFilename);
							}
							else
							{
								UITheme::PushToastFormatted(UITheme::TOAST_ERROR, 3.5f, "Failed to attach %s", *comp.CleanFilename);
							}
						}
					}

					ImGui::EndChild();
					ImGui::PopStyleColor();
					ImGui::PopID();
					ImGui::Spacing();
				}

				if (totalFilteredCount == 0)
				{
					ImGui::TextColored(UITheme::Colors::TextMuted, "No matching models found for this filter.");
				}
				else if (totalFilteredCount > maxCardsToDisplay)
				{
					ImGui::TextColored(UITheme::Colors::TextMuted, "(Showing top %d of %d matching models)", displayedCount, totalFilteredCount);
				}
			}

			ImGui::Spacing();
			ImGui::Separator();
			ImGui::Spacing();

			// 2. Active Attachments & Sockets
			int attCount = FRelevantModelDetector::GetAttachmentCount();
			ImGui::TextColored(UITheme::Colors::Primary, "Active Attachments (%d)", attCount);

			if (attCount == 0)
			{
				ImGui::TextColored(UITheme::Colors::TextMuted, "No models currently attached to character sockets.");
			}
			else
			{
				for (int a = 0; a < attCount; a++)
				{
					FMeshAttachment* att = FRelevantModelDetector::GetAttachmentByIndex(a);
					if (!att) continue;

					ImGui::PushID(a);
					ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.10f, 0.12f, 0.15f, 0.70f));
					
					char attChildId[32];
					snprintf(attChildId, sizeof(attChildId), "##AttCard_%d", a);
					ImGui::BeginChild(attChildId, ImVec2(0, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY, ImGuiWindowFlags_NoScrollbar);

					const char* modelName = "Attached Mesh";
					if (att->bIsSkeletal)
					{
						CSkelMeshInstance* smi = (CSkelMeshInstance*)att->MeshInst;
						if (smi && smi->pMesh && smi->pMesh->OriginalMesh) modelName = smi->pMesh->OriginalMesh->Name;
						ImGui::TextColored(ImVec4(0.4f, 0.8f, 1.0f, 1.0f), "[Skel]");
					}
					else
					{
						CStatMeshInstance* smi = (CStatMeshInstance*)att->MeshInst;
						if (smi && smi->GetMesh() && smi->GetMesh()->OriginalMesh) modelName = smi->GetMesh()->OriginalMesh->Name;
						ImGui::TextColored(ImVec4(0.9f, 0.7f, 0.3f, 1.0f), "[Stat]");
					}
					ImGui::SameLine();
					ImGui::TextUnformatted(modelName);

					float btnPos = ImGui::GetWindowWidth() - 145.0f;
					if (btnPos > ImGui::GetCursorPosX() + 10.0f) ImGui::SameLine(btnPos);
					else ImGui::SameLine();

					if (ImGui::Button("Detach", ImVec2(65.0f, 20.0f)))
					{
						FRelevantModelDetector::RemoveAttachment(att->MeshInst);
						ImGui::EndChild();
						ImGui::PopStyleColor();
						ImGui::PopID();
						break;
					}
					ImGui::SameLine();
					ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.6f, 0.2f, 0.2f, 0.7f));
					ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.8f, 0.25f, 0.25f, 0.9f));
					if (ImGui::Button("Remove", ImVec2(65.0f, 20.0f)))
					{
						void* instToRemove = att->MeshInst;
						if (att->bIsSkeletal)
						{
							for (int t = 0; t < CSkelMeshViewer::TaggedMeshes.Num(); t++)
							{
								if (CSkelMeshViewer::TaggedMeshes[t] == instToRemove)
								{
									CSkelMeshViewer::RemoveTaggedMesh(t);
									break;
								}
							}
						}
						else
						{
							for (int t = 0; t < CMeshViewer::TaggedStaticMeshes.Num(); t++)
							{
								if (CMeshViewer::TaggedStaticMeshes[t] == instToRemove)
								{
									CMeshViewer::RemoveTaggedStaticMesh(t);
									break;
								}
							}
						}
						FRelevantModelDetector::RemoveAttachment(instToRemove);
						ImGui::PopStyleColor(2);
						ImGui::EndChild();
						ImGui::PopStyleColor();
						ImGui::PopID();
						break;
					}
					ImGui::PopStyleColor(2);

					ImGui::Checkbox("Enable Attachment", &att->bAttached);

					if (att->bAttached && charMesh)
					{
						ImGui::TextColored(UITheme::Colors::TextMuted, "Socket / Bone:");
						ImGui::SetNextItemWidth(-1.0f);
						if (ImGui::BeginCombo("##SocketCombo", att->SocketOrBoneName))
						{
							{
								bool bSelected = (!stricmp(att->SocketOrBoneName, "(Skeleton)"));
								if (ImGui::Selectable("[Skeleton Space] (natural model space)", bSelected))
									FRelevantModelDetector::AttachMesh(att->MeshInst, att->bIsSkeletal, "(Skeleton)", charMesh);
								if (bSelected) ImGui::SetItemDefaultFocus();
							}
							for (int s = 0; s < charMesh->Sockets.Num(); s++)
							{
								const char* sName = *charMesh->Sockets[s].Name;
								bool bSelected = (!stricmp(att->SocketOrBoneName, sName));
								char label[128];
								appSprintf(ARRAY_ARG(label), "[Socket] %s", sName);
								if (ImGui::Selectable(label, bSelected))
								{
									FRelevantModelDetector::AttachMesh(att->MeshInst, att->bIsSkeletal, sName, charMesh);
								}
								if (bSelected) ImGui::SetItemDefaultFocus();
							}

							CSkelMeshInstance* skelInst = skelViewer->GetSkelInst();
							static const char* s_CommonBones[] = {
								"Weapon_R", "weapon_r_hand", "RightHand", "hand_r", "Bip001 R Hand", "Wp_Hand_R",
								"Weapon_L", "weapon_l_hand", "LeftHand", "hand_l", "Bip001 L Hand", "Wp_Hand_L",
								"spine_03", "spine_02", "Head", "head", "root", "Root"
							};
							for (int b = 0; b < ARRAY_COUNT(s_CommonBones); b++)
							{
								if (skelInst && skelInst->FindBone(s_CommonBones[b]) != INDEX_NONE)
								{
									bool bSelected = (!stricmp(att->SocketOrBoneName, s_CommonBones[b]));
									char label[128];
									appSprintf(ARRAY_ARG(label), "[Bone] %s", s_CommonBones[b]);
									if (ImGui::Selectable(label, bSelected))
									{
										FRelevantModelDetector::AttachMesh(att->MeshInst, att->bIsSkeletal, s_CommonBones[b], charMesh);
									}
									if (bSelected) ImGui::SetItemDefaultFocus();
								}
							}

							for (int b = 0; b < charMesh->RefSkeleton.Num(); b++)
							{
								const char* bName = *charMesh->RefSkeleton[b].Name;
								bool bIsCommon = false;
								for (int c = 0; c < ARRAY_COUNT(s_CommonBones); c++)
								{
									if (!stricmp(bName, s_CommonBones[c])) { bIsCommon = true; break; }
								}
								if (bIsCommon) continue;

								bool bSelected = (!stricmp(att->SocketOrBoneName, bName));
								char label[128];
								appSprintf(ARRAY_ARG(label), "[Bone] %s", bName);
								if (ImGui::Selectable(label, bSelected))
								{
									FRelevantModelDetector::AttachMesh(att->MeshInst, att->bIsSkeletal, bName, charMesh);
								}
								if (bSelected) ImGui::SetItemDefaultFocus();
							}
							ImGui::EndCombo();
						}

						ImGui::TextColored(UITheme::Colors::TextMuted, "Offset Pos (X, Y, Z cm):");
						ImGui::SetNextItemWidth(-1.0f);
						ImGui::DragFloat3("##OffsetPos", att->OffsetPos.v, 0.5f, -200.0f, 200.0f, "%.1f");

						ImGui::TextColored(UITheme::Colors::TextMuted, "Offset Rot (Pitch, Yaw, Roll):");
						ImGui::SetNextItemWidth(-1.0f);
						ImGui::DragFloat3("##OffsetRot", att->OffsetRot.v, 1.0f, -180.0f, 180.0f, "%.0f°");

						if (att->OffsetPos[0] != 0 || att->OffsetPos[1] != 0 || att->OffsetPos[2] != 0 ||
							att->OffsetRot[0] != 0 || att->OffsetRot[1] != 0 || att->OffsetRot[2] != 0)
						{
							if (ImGui::SmallButton("Reset Offsets"))
							{
								att->OffsetPos.Set(0, 0, 0);
								att->OffsetRot.Set(0, 0, 0);
							}
						}

						if (att->bIsSkeletal)
						{
							ImGui::Spacing();
							ImGui::Checkbox("Synchronize Animation with Character", &att->bSyncAnim);
							if (att->bSyncAnim)
							{
								if (att->MatchedAnim.Len() > 0)
								{
									ImGui::TextColored(UITheme::Colors::Success, "Paired: %s", *att->MatchedAnim);
								}
								else
								{
									ImGui::TextColored(UITheme::Colors::TextMuted, "No matching weapon anim sequence");
								}
							}
						}
					}

					ImGui::EndChild();
					ImGui::PopStyleColor();
					ImGui::PopID();
					ImGui::Spacing();
				}
			}
		}

		ImGui::EndChild();
	}
	ImGui::End();
	ImGui::PopStyleVar(3);

	// Interactive Splitter on the right edge of left-docked Inspector
	ImGui::SetNextWindowPos(ImVec2(currentWidth - 3.0f, topOffset));
	ImGui::SetNextWindowSize(ImVec2(6.0f, panelHeight));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
	if (ImGui::Begin("##InspectorSplitterWin", NULL, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings))
	{
		ImGui::InvisibleButton("##InspectorSplitter", ImVec2(6.0f, panelHeight));
		if (ImGui::IsItemHovered() || ImGui::IsItemActive())
		{
			ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
		}
		if (ImGui::IsItemActive())
		{
			float delta = ImGui::GetIO().MouseDelta.x;
			inspectorWidth += delta;
			if (inspectorWidth < 220.0f) inspectorWidth = 220.0f;
			if (inspectorWidth > io.DisplaySize.x * 0.5f) inspectorWidth = io.DisplaySize.x * 0.5f;
		}
	}
	ImGui::End();
	ImGui::PopStyleVar();
}

static void DrawAnimationStudio(CSkelMeshViewer* skelViewer)
{
	if (!skelViewer) return;

	ImGuiIO& io = ImGui::GetIO();
	float maxAllowedW = io.DisplaySize.x * 0.45f;
	float currentInspectorW = Clamp(inspectorWidth, 220.0f, Max(220.0f, maxAllowedW));
	if (io.DisplaySize.x < 700.0f)
	{
		currentInspectorW = Min(currentInspectorW, io.DisplaySize.x * 0.38f);
	}

	if (!bShowAnimPanel)
	{
		float animToggleX = bShowInspector ? (currentInspectorW + 16.0f) : 16.0f;
		ImGui::SetNextWindowPos(ImVec2(animToggleX, io.DisplaySize.y - 40.0f));
		ImGui::SetNextWindowBgAlpha(0.85f);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 5.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
		if (ImGui::Begin("##AnimToggle", NULL, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings))
		{
			if (UITheme::DrawIconTextButton("##ShowTimeline", UITheme::ICON_CHEVRON_UP, "Timeline", ImVec2(0, 0), "Show Animation Studio"))
			{
				bShowAnimPanel = true;
			}
		}
		ImGui::End();
		ImGui::PopStyleVar(2);
		return;
	}

	CSkelMeshInstance* meshInst = skelViewer->GetSkelInst();
	if (!meshInst) return;

	const CAnimSet* animSet = meshInst->GetAnim();
	if (!animSet) return;

	int totalAnims = animSet->Sequences.Num();
	if (totalAnims <= 0) return;

	float currentAnimHeight = bExpandAnimTable ? 280.0f : 54.0f;
	float animX = bShowInspector ? currentInspectorW : 0.0f;
	float availableWidth = io.DisplaySize.x - animX;

	ImGui::SetNextWindowPos(ImVec2(animX, io.DisplaySize.y - currentAnimHeight), ImGuiCond_Always);
	ImGui::SetNextWindowSize(ImVec2(availableWidth, currentAnimHeight), ImGuiCond_Always);
	ImGui::SetNextWindowBgAlpha(0.96f);

	ImGuiWindowFlags animFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove |
	                             ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
	                             ImGuiWindowFlags_NoBringToFrontOnFocus;

	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 6.0f));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);

	if (ImGui::Begin("##AnimationStudioDock", NULL, animFlags))
	{
		const CAnimSequence* currentSeq = meshInst->GetAnim(0);
		float currentFrame = meshInst->GetAnimFrame(0);
		float maxFrames = (currentSeq && currentSeq->NumFrames > 1) ? (float)(currentSeq->NumFrames - 1) : 0.0f;

		// Synchronize bAnimPlaying with playback state
		if (!bAnimLoop && currentSeq && currentSeq->NumFrames > 1 && currentFrame >= maxFrames)
		{
			bAnimPlaying = false;
		}
		else if (meshInst->GetAnimRate(0) != 0.0f)
		{
			bAnimPlaying = true;
		}

		// When expanded, show File Pilot-style virtualized sequence browser drawer
		if (bExpandAnimTable)
		{
			// Search and Category Pills
			ImGui::SetNextItemWidth(180.0f);
			ImGui::InputTextWithHint("##AnimSearch", "Search animation...", searchAnimFilter, sizeof(searchAnimFilter));
			ImGui::SameLine(0, 8.0f);

			if (UITheme::DrawTabPill("All", animFilterType == 0)) animFilterType = 0;
			ImGui::SameLine(0, 4.0f);
			if (UITheme::DrawTabPill("Standard", animFilterType == 1)) animFilterType = 1;
			ImGui::SameLine(0, 4.0f);
			if (UITheme::DrawTabPill("Additive", animFilterType == 2)) animFilterType = 2;

			if (exportStatusMsg[0] != '\0' && SDL_GetTicks() < exportStatusTimer)
			{
				ImGui::SameLine(0, 12.0f);
				UITheme::DrawVectorIconInline(UITheme::ICON_CHECK, 13.0f, ImGui::ColorConvertFloat4ToU32(UITheme::Colors::Success));
				ImGui::SameLine(0, 4.0f);
				ImGui::TextColored(UITheme::Colors::Success, "%s", exportStatusMsg);
			}

			ImGui::SameLine(ImGui::GetWindowWidth() - 95.0f);
			if (UITheme::DrawIconTextButton("##CollapseTable", UITheme::ICON_CHEVRON_DOWN, "Collapse", ImVec2(0, 0), "Collapse Animation Table"))
			{
				bExpandAnimTable = false;
			}

			// Virtualized Table
			float tableHeight = currentAnimHeight - 95.0f;
			if (ImGui::BeginTable("AnimSeqList", 7, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0, tableHeight)))
			{
				ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 32.0f);
				ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
				ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 115.0f);
				ImGui::TableSetupColumn("Frames", ImGuiTableColumnFlags_WidthFixed, 55.0f);
				ImGui::TableSetupColumn("FPS", ImGuiTableColumnFlags_WidthFixed, 45.0f);
				ImGui::TableSetupColumn("Duration", ImGuiTableColumnFlags_WidthFixed, 60.0f);
				ImGui::TableSetupColumn("Export", ImGuiTableColumnFlags_WidthFixed, 60.0f);
				ImGui::TableHeadersRow();

				TArray<int> filteredIndices;
				filteredIndices.Empty(totalAnims);
				for (int i = 0; i < totalAnims; i++)
				{
					const CAnimSequence* seq = animSet->Sequences[i];
					if (!seq) continue;

					if (animFilterType == 1 && seq->bAdditive) continue;
					if (animFilterType == 2 && !seq->bAdditive) continue;

					if (searchAnimFilter[0] != '\0')
					{
						if (!appStristr(*seq->Name, searchAnimFilter))
							continue;
					}
					filteredIndices.Add(i);
				}

				ImGuiListClipper clipper;
				clipper.Begin(filteredIndices.Num());
				while (clipper.Step())
				{
					for (int rowIdx = clipper.DisplayStart; rowIdx < clipper.DisplayEnd; rowIdx++)
					{
						int i = filteredIndices[rowIdx];
						const CAnimSequence* seq = animSet->Sequences[i];
						const char* name = *seq->Name;
						bool bAdditive = seq->bAdditive;
						int addType = seq->AdditiveType;
						bool bSelected = (skelViewer->AnimIndex == i);

						ImGui::TableNextRow();
						ImGui::TableNextColumn();
						ImGui::Text("%d", i + 1);

						ImGui::TableNextColumn();
						char label[256];
						appSprintf(ARRAY_ARG(label), "%s##seq%d", name, i);
						if (ImGui::Selectable(label, bSelected, ImGuiSelectableFlags_SpanAllColumns))
						{
							skelViewer->SelectAnim(i);
							if (bAnimPlaying)
								skelViewer->PlayCurrentAnim(bAnimLoop, animSpeed);
						}

						// Right-click context popup on sequence row
						if (ImGui::BeginPopupContextItem())
						{
							char exportCtxLabel[128];
							appSprintf(ARRAY_ARG(exportCtxLabel), "Export '%s'", name);
							if (ImGui::MenuItem(exportCtxLabel))
							{
								skelViewer->ExportAnimation(i);
								appSprintf(ARRAY_ARG(exportStatusMsg), "Exported: %s", name);
								exportStatusTimer = SDL_GetTicks() + 4000;
							}
							if (ImGui::MenuItem("Play Animation"))
							{
								skelViewer->SelectAnim(i);
								if (bAnimPlaying)
									skelViewer->PlayCurrentAnim(bAnimLoop, animSpeed);
							}
							if (ImGui::MenuItem("Copy Name"))
							{
								ImGui::SetClipboardText(name);
							}
							ImGui::EndPopup();
						}

						ImGui::TableNextColumn();
						if (bAdditive)
						{
							if (addType == 2)
								ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.3f, 1.0f), "[Add: Mesh]");
							else
								ImGui::TextColored(ImVec4(0.3f, 0.9f, 0.4f, 1.0f), "[Add: Local]");
						}
						else
						{
							ImGui::TextColored(ImVec4(0.6f, 0.65f, 0.7f, 1.0f), "[Standard]");
						}

						ImGui::TableNextColumn();
						ImGui::Text("%d", seq ? seq->NumFrames : 0);

						ImGui::TableNextColumn();
						ImGui::Text("%.1f", seq ? seq->Rate : 0.0f);

						ImGui::TableNextColumn();
						float duration = (seq && seq->Rate > 0) ? (float)seq->NumFrames / seq->Rate : 0.0f;
						ImGui::Text("%.2fs", duration);

						ImGui::TableNextColumn();
						char exportBtnId[64];
						appSprintf(ARRAY_ARG(exportBtnId), "Export##btn%d", i);
						if (ImGui::SmallButton(exportBtnId))
						{
							skelViewer->ExportAnimation(i);
							appSprintf(ARRAY_ARG(exportStatusMsg), "Exported: %s", name);
							exportStatusTimer = SDL_GetTicks() + 4000;
						}
					}
				}
				ImGui::EndTable();
			}

			ImGui::Separator();
			ImGui::Spacing();
		}

		// Responsive Unified Timeline & Transport Bar
		// Left: Transport Cluster
		if (UITheme::DrawIconButton("##FirstFrame", UITheme::ICON_FIRST_FRAME, ImVec2(30.0f, 26.0f), "First Frame (Home)"))
		{
			skelViewer->SetAnimFrame(0.0f);
			bAnimPlaying = false;
		}
		ImGui::SameLine(0, 3.0f);
		if (UITheme::DrawIconButton("##StepBack", UITheme::ICON_STEP_BACK, ImVec2(30.0f, 26.0f), "Step Backward (-0.2s)"))
		{
			float newF = bound(currentFrame - 0.2f, 0.0f, maxFrames);
			skelViewer->SetAnimFrame(newF);
			bAnimPlaying = false;
		}
		ImGui::SameLine(0, 3.0f);
		UITheme::EIcon playPauseIcon = bAnimPlaying ? UITheme::ICON_PAUSE : UITheme::ICON_PLAY;
		if (UITheme::DrawIconButton("##PlayPause", playPauseIcon, ImVec2(32.0f, 26.0f), bAnimPlaying ? "Pause (Space)" : "Play (Space)", bAnimPlaying))
		{
			TogglePlayPause();
		}
		ImGui::SameLine(0, 3.0f);
		if (UITheme::DrawIconButton("##StepForward", UITheme::ICON_STEP_FORWARD, ImVec2(30.0f, 26.0f), "Step Forward (+0.2s)"))
		{
			float newF = bound(currentFrame + 0.2f, 0.0f, maxFrames);
			skelViewer->SetAnimFrame(newF);
			bAnimPlaying = false;
		}
		ImGui::SameLine(0, 3.0f);
		if (UITheme::DrawIconButton("##LastFrame", UITheme::ICON_LAST_FRAME, ImVec2(30.0f, 26.0f), "Last Frame (End)"))
		{
			skelViewer->SetAnimFrame(maxFrames);
			bAnimPlaying = false;
		}
		ImGui::SameLine(0, 4.0f);
		if (UITheme::DrawTabPill("Loop", bAnimLoop))
		{
			bAnimLoop = !bAnimLoop;
			if (bAnimPlaying)
				skelViewer->PlayCurrentAnim(bAnimLoop, animSpeed);
		}

		// Sequence combo
		ImGui::SameLine(0, 6.0f);
		const char* curSelectedName = (skelViewer->AnimIndex >= 0 && skelViewer->AnimIndex < totalAnims)
			? *animSet->Sequences[skelViewer->AnimIndex]->Name : "None";
		char comboPreview[128];
		snprintf(comboPreview, sizeof(comboPreview), "%s", curSelectedName);
		ImGui::SetNextItemWidth(140.0f);
		if (ImGui::BeginCombo("##SeqCombo", comboPreview))
		{
			for (int i = 0; i < totalAnims; i++)
			{
				const CAnimSequence* seq = animSet->Sequences[i];
				if (!seq) continue;
				bool isSel = (skelViewer->AnimIndex == i);
				if (ImGui::Selectable(*seq->Name, isSel))
				{
					skelViewer->SelectAnim(i);
					if (bAnimPlaying)
						skelViewer->PlayCurrentAnim(bAnimLoop, animSpeed);
				}
				if (isSel) ImGui::SetItemDefaultFocus();
			}
			ImGui::EndCombo();
		}
		if (ImGui::IsItemHovered())
		{
			float wheel = io.MouseWheel;
			if (wheel != 0.0f)
			{
				CycleAnim(wheel > 0.0f ? -1 : 1);
			}
		}

		// Center: Dynamic Auto-Stretching Scrubber
		ImGui::SameLine(0, 6.0f);
		float availWidth = ImGui::GetContentRegionAvail().x;
		float rightToolsWidth = 230.0f; // Expand button + Export button + Speed
		float scrubWidth = Max(90.0f, availWidth - rightToolsWidth);

		float scrubVal = currentFrame;
		char frameFmt[64];
		appSprintf(ARRAY_ARG(frameFmt), "%.1f / %.0f", currentFrame, maxFrames + 1.0f);
		ImGui::SetNextItemWidth(scrubWidth);
		if (ImGui::SliderFloat("##Timeline", &scrubVal, 0.0f, maxFrames, frameFmt))
		{
			skelViewer->SetAnimFrame(scrubVal);
			bAnimPlaying = false;
		}
		if (ImGui::IsItemHovered())
		{
			float wheel = io.MouseWheel;
			if (wheel != 0.0f)
			{
				float step = io.KeyShift ? 0.2f : (io.KeyCtrl ? 5.0f : 1.0f);
				ScrubAnim(wheel > 0.0f ? step : -step);
			}
		}

		// Right Cluster: Expand Sequences, Export, Speed
		ImGui::SameLine(0, 6.0f);
		char expandLabel[64];
		if (bExpandAnimTable)
			snprintf(expandLabel, sizeof(expandLabel), "Sequences");
		else
			snprintf(expandLabel, sizeof(expandLabel), "Anims (%d)", totalAnims);

		if (UITheme::DrawIconTextButton("##ToggleAnimBrowser", bExpandAnimTable ? UITheme::ICON_CHEVRON_DOWN : UITheme::ICON_CHEVRON_UP, expandLabel, ImVec2(0, 0), "Browse All Animations"))
		{
			bExpandAnimTable = !bExpandAnimTable;
		}

		ImGui::SameLine(0, 4.0f);
		if (UITheme::DrawPrimaryButton(" Export "))
		{
			if (skelViewer->AnimIndex >= 0 && skelViewer->AnimIndex < totalAnims)
			{
				skelViewer->ExportAnimation(skelViewer->AnimIndex);
				appSprintf(ARRAY_ARG(exportStatusMsg), "Exported: %s", curSelectedName);
				exportStatusTimer = SDL_GetTicks() + 4000;
			}
		}

		ImGui::SameLine(0, 4.0f);
		char spdLabel[32];
		snprintf(spdLabel, sizeof(spdLabel), "%.2fx", animSpeed);
		ImGui::SetNextItemWidth(55.0f);
		if (ImGui::BeginCombo("##SpeedCombo", spdLabel))
		{
			if (ImGui::Selectable("0.25x", animSpeed == 0.25f)) { animSpeed = 0.25f; skelViewer->SetAnimSpeed(0.25f); }
			if (ImGui::Selectable("0.50x", animSpeed == 0.5f)) { animSpeed = 0.5f; skelViewer->SetAnimSpeed(0.5f); }
			if (ImGui::Selectable("1.00x", animSpeed == 1.0f)) { animSpeed = 1.0f; skelViewer->SetAnimSpeed(1.0f); }
			if (ImGui::Selectable("1.50x", animSpeed == 1.5f)) { animSpeed = 1.5f; skelViewer->SetAnimSpeed(1.5f); }
			if (ImGui::Selectable("2.00x", animSpeed == 2.0f)) { animSpeed = 2.0f; skelViewer->SetAnimSpeed(2.0f); }
			ImGui::EndCombo();
		}

		// Scroll timeline when hovering anywhere over the dock bar
		if (ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows) && !ImGui::IsAnyItemHovered())
		{
			float wheel = io.MouseWheel;
			if (wheel != 0.0f)
			{
				float step = io.KeyShift ? 0.2f : (io.KeyCtrl ? 5.0f : 1.0f);
				ScrubAnim(wheel > 0.0f ? step : -step);
			}
		}
	}
	ImGui::End();
	ImGui::PopStyleVar(3);
}

static void DrawOverlayToggle()
{
	if (bShowUI) return;

	ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
	                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
	                         ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove;

	float topOffset = ImGui::GetFrameHeight() + 8.0f;
	if (topOffset < 38.0f) topOffset = 38.0f;

	ImGui::SetNextWindowPos(ImVec2(16.0f, topOffset));
	ImGui::SetNextWindowBgAlpha(0.70f);

	if (ImGui::Begin("##OverlayToggle", NULL, flags))
	{
		if (UITheme::DrawIconTextButton("##OpenUI", UITheme::ICON_CHEVRON_RIGHT, "Open UI (F1)"))
		{
			ToggleVisible();
		}
	}
	ImGui::End();
}

void Draw(CObjectViewer* viewer)
{
	if (!bInitialized) return;

	GCurrentViewer = viewer;

	if (bShowUI)
	{
		DrawInspectorPanel(viewer);

		CSkelMeshViewer* skelViewer = viewer ? viewer->AsSkelMeshViewer() : NULL;
		if (skelViewer)
		{
			DrawAnimationStudio(skelViewer);
		}
	}
	else
	{
		DrawOverlayToggle();
	}
}

void Render()
{
	if (!bInitialized) return;

	ImGui::Render();

	// Ensure no custom shader is active for OpenGL2 fixed function pipeline
	if (GUseGLSL)
	{
		glUseProgram(0);
	}

	ImGui_ImplOpenGL2_RenderDrawData(ImGui::GetDrawData());
}

} // namespace ViewerUI

#endif // RENDERING
