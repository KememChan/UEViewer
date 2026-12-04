#include "UIMenuBar.h"
#include "UIManager.h"
#include "UITheme.h"
#include "UIModals.h"
#include "UISettings.h"
#include "Viewers/ViewerUI.h"
#include "Viewers/ObjectViewer.h"
#include "UnObject.h"
#include "MeshInstance/MeshInstance.h"
#include "UmodelTool/UmodelApp.h"
#include "Exporters/Exporters.h"
#include "GlWindow.h"
#include "imgui.h"

namespace UIMenuBar
{

static void ExportViewedModelUEModel(CObjectViewer* viewer)
{
	if (!viewer || !viewer->Object)
	{
		UITheme::PushToast("No viewed model to export", UITheme::TOAST_WARNING);
		return;
	}

	UObject* Obj = const_cast<UObject*>(viewer->Object);
	CSkeletalMesh* SkelMesh = CUmodelApp::GetSkelMeshFromObject(Obj);
	CStaticMesh* StatMesh = CUmodelApp::GetStatMeshFromObject(Obj);
	if (!SkelMesh && !StatMesh)
	{
		UITheme::PushToast("The viewed object is not a supported mesh", UITheme::TOAST_WARNING);
		return;
	}

	BeginExport();
	if (SkelMesh)
		ExportSkeletalMeshUEModel(SkelMesh);
	else
		ExportStaticMeshUEModel(StatMesh);
	EndExport(true);

	UITheme::PushToastFormatted(UITheme::TOAST_SUCCESS, 3.5f, "Exported %s.uemodel", Obj->Name);
}

void DrawMainMenuBar(CObjectViewer* viewer)
{
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8.0f, 7.0f));
	if (!ImGui::BeginMainMenuBar())
	{
		ImGui::PopStyleVar();
		return;
	}

	if (ImGui::BeginMenu("File"))
	{
		if (ImGui::MenuItem("Open Package...", "Ctrl+O"))
		{
			UIManager::DeferShowPackageUI(false);
		}
		if (ImGui::MenuItem("Append Package...", "Ctrl+Shift+O / Alt+O"))
		{
			UIManager::DeferShowPackageUI(true);
		}

		ImGui::Separator();

		if (ImGui::MenuItem("Next Model", "PgDn / Ctrl+Right"))
		{
			GApplication.CycleModel(1);
		}
		if (ImGui::MenuItem("Previous Model", "PgUp / Ctrl+Left"))
		{
			GApplication.CycleModel(-1);
		}

		ImGui::Separator();

		if (ImGui::MenuItem("Export Viewed Model (.uemodel)", NULL, false, viewer && viewer->Object))
		{
			ExportViewedModelUEModel(viewer);
		}
		if (ImGui::MenuItem("Export Options..."))
		{
			UIManager::DeferShowOptionsDialog();
		}

		ImGui::Separator();

		if (ImGui::MenuItem("Exit", "Esc"))
		{
			GApplication.Exit();
		}

		ImGui::EndMenu();
	}

	if (ImGui::BeginMenu("View"))
	{
		CMeshViewer* meshViewer = viewer ? viewer->AsMeshViewer() : NULL;
		CSkelMeshViewer* skelViewer = viewer ? viewer->AsSkelMeshViewer() : NULL;

		if (meshViewer)
		{
			bool bWire = meshViewer->Wireframe;
			if (ImGui::MenuItem("Wireframe", "W", &bWire))
			{
				meshViewer->ProcessKey('w');
			}

			bool bNormals = (meshViewer->DrawFlags & DF_SHOW_NORMALS) != 0;
			if (ImGui::MenuItem("Show Normals", "N", &bNormals))
			{
				meshViewer->ProcessKey('n');
			}

			if (meshViewer->Inst)
			{
				bool bVertCols = meshViewer->Inst->bVertexColors;
				if (ImGui::MenuItem("Vertex Colors", "C", &bVertCols))
				{
					meshViewer->ProcessKey('c');
				}

				bool bMatIds = meshViewer->Inst->bColorMaterials;
				if (ImGui::MenuItem("Material IDs", "M", &bMatIds))
				{
					meshViewer->ProcessKey('m');
				}
			}

			ImGui::Separator();
		}

		if (skelViewer)
		{
			bool bBones = skelViewer->ShowLabels;
			if (ImGui::MenuItem("Bone Names", "B", &bBones))
			{
				skelViewer->ProcessKey('b');
			}

			bool bSockets = skelViewer->ShowAttach;
			if (ImGui::MenuItem("Sockets", "A", &bSockets))
			{
				skelViewer->ProcessKey('a');
			}

			if (ImGui::MenuItem("Cycle Skeleton Display", "S"))
			{
				skelViewer->ProcessKey('s');
			}

			ImGui::Separator();
		}

		// Camera mode
		const char* camName = (GCameraMode == CAMERA_MODE_ORBIT_OBJECT) ? "Orbit & Track Object (Blender)" : "Free Camera";
		if (ImGui::BeginMenu("Camera Mode"))
		{
			if (ImGui::MenuItem("Free Camera", NULL, GCameraMode == CAMERA_MODE_FREE))
				SetCameraMode(CAMERA_MODE_FREE);
			if (ImGui::MenuItem("Orbit & Track Object", NULL, GCameraMode == CAMERA_MODE_ORBIT_OBJECT))
				SetCameraMode(CAMERA_MODE_ORBIT_OBJECT);
			ImGui::EndMenu();
		}

		// Lighting mode
		if (ImGui::BeginMenu("Lighting Preset"))
		{
			if (ImGui::MenuItem("Unlit (Pure Anime)", NULL, GLightingMode == LIGHTING_UNLIT))
				GLightingMode = LIGHTING_UNLIT;
			if (ImGui::MenuItem("Studio HDRI", NULL, GLightingMode == LIGHTING_STUDIO))
				GLightingMode = LIGHTING_STUDIO;
			if (ImGui::MenuItem("Sunlight", NULL, GLightingMode == LIGHTING_SUNLIGHT))
				GLightingMode = LIGHTING_SUNLIGHT;
			if (ImGui::MenuItem("Headlamp", NULL, GLightingMode == LIGHTING_HEADLAMP))
				GLightingMode = LIGHTING_HEADLAMP;
			ImGui::EndMenu();
		}

		bool bShowFPS = ViewerUI::IsFPSCounterVisible();
		if (ImGui::MenuItem("Show FPS HUD", NULL, &bShowFPS))
		{
			ViewerUI::SetFPSCounterVisible(bShowFPS);
		}

		if (ImGui::MenuItem("Reset View", "Home"))
		{
			ResetView();
		}

		ImGui::EndMenu();
	}

	if (ImGui::BeginMenu("Tools"))
	{
		CMeshViewer* meshViewer = viewer ? viewer->AsMeshViewer() : NULL;
		CSkelMeshViewer* skelViewer = viewer ? viewer->AsSkelMeshViewer() : NULL;
		if (skelViewer)
		{
			if (ImGui::MenuItem("Find Animations...", "Ctrl+A"))
			{
				skelViewer->ProcessKey(KEY_CTRL | 'a');
			}
			if (ImGui::MenuItem("Tag / Append Current Mesh", "Ctrl+T"))
			{
				skelViewer->ProcessKey(KEY_CTRL | 't');
			}
		}

		if (meshViewer)
		{
			int appendedCount = CMeshViewer::GetAppendedMeshCount();
			char clearLabel[64];
			appSprintf(ARRAY_ARG(clearLabel), "Clear Appended Meshes (%d)", appendedCount);
			if (ImGui::MenuItem(clearLabel, NULL, false, appendedCount > 0))
			{
				GApplication.ClearAppendedMeshes();
			}
			ImGui::Separator();
		}

		if (ImGui::MenuItem("Scan Package Versions..."))
		{
			UIManager::DeferShowPackageScanDialog();
		}

		ImGui::Separator();
		bool bUIVisible = ViewerUI::IsVisible();
		if (ImGui::MenuItem("Toggle Viewport UI", "F1 / `", &bUIVisible))
		{
			ViewerUI::ToggleVisible();
		}

		ImGui::EndMenu();
	}

	if (ImGui::BeginMenu("Help"))
	{
		if (ImGui::MenuItem("About UE Viewer..."))
		{
			UIModals::ShowAbout();
		}
		ImGui::EndMenu();
	}

	// Real-time FPS Counter Pill Badge pinned to the right edge
	ImVec2 winPos = ImGui::GetWindowPos();
	float winWidth = ImGui::GetIO().DisplaySize.x;
	if (winWidth <= 0.0f) winWidth = ImGui::GetWindowWidth();
	float barHeight = ImGui::GetWindowHeight();

	if (ViewerUI::IsFPSCounterVisible())
	{
		float fps = ImGui::GetIO().Framerate;
		float ms = (fps > 0.0f) ? (1000.0f / fps) : 0.0f;
		char fpsBuf[64];
		snprintf(fpsBuf, sizeof(fpsBuf), "%.0f FPS (%.1f ms)", fps, ms);
		ImVec2 fpsTextSize = ImGui::CalcTextSize(fpsBuf);
		float badgeWidth = fpsTextSize.x + 36.0f;
		float badgeHeight = fpsTextSize.y + 6.0f;
		float fpsStartX = winPos.x + winWidth - badgeWidth - 12.0f;
		float fpsStartY = winPos.y + (barHeight - badgeHeight) * 0.5f;

		ImGui::SetCursorScreenPos(ImVec2(fpsStartX, fpsStartY));
		UITheme::DrawFPSBadge(fps, ms, true);
	}

	ImGui::EndMainMenuBar();
	ImGui::PopStyleVar();
}

} // namespace UIMenuBar
