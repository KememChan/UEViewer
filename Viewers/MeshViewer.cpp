#include "Core.h"
#include "UnCore.h"

#if RENDERING

#include "UnObject.h"
#include "UnrealMaterial/UnMaterial.h"

#include "ObjectViewer.h"
#include "../MeshInstance/MeshInstance.h"
#include "Mesh/MeshCommon.h"
#include "Mesh/SkeletalMesh.h"
#include "Mesh/StaticMesh.h"
#include "UnrealMesh/UnMathTools.h"
#include "UmodelTool/UmodelApp.h"
#include "Exporters/Exporters.h"
#include "RelevantModelFinder.h"

TArray<CStatMeshInstance*> CMeshViewer::TaggedStaticMeshes;
int CMeshViewer::LayoutMode = 0;
float CMeshViewer::ModelSpacing = 120.0f;

CMeshViewer::~CMeshViewer()
{
	delete Inst;
}

void CMeshViewer::UntagAllStaticMeshes()
{
	for (CStatMeshInstance* MeshInst : TaggedStaticMeshes)
	{
		FRelevantModelDetector::RemoveAttachment(MeshInst);
		delete MeshInst;
	}
	TaggedStaticMeshes.Empty();
	UpdateAppendedMeshTransforms();
}

bool CMeshViewer::AddTaggedStaticMesh(CStaticMesh* Mesh)
{
	if (!Mesh) return false;

	for (int i = 0; i < TaggedStaticMeshes.Num(); i++)
	{
		if (TaggedStaticMeshes[i]->GetMesh() == Mesh)
			return false; // already added
	}

	CStatMeshInstance* NewInst = new CStatMeshInstance();
	NewInst->SetMesh(Mesh);
	TaggedStaticMeshes.Add(NewInst);
	UpdateAppendedMeshTransforms();
	return true;
}

void CMeshViewer::RemoveTaggedStaticMesh(int index)
{
	if (index >= 0 && index < TaggedStaticMeshes.Num())
	{
		FRelevantModelDetector::RemoveAttachment(TaggedStaticMeshes[index]);
		delete TaggedStaticMeshes[index];
		TaggedStaticMeshes.RemoveAt(index);
		UpdateAppendedMeshTransforms();
	}
}

int CMeshViewer::GetAppendedMeshCount()
{
	int count = TaggedStaticMeshes.Num();
	count += CSkelMeshViewer::TaggedMeshes.Num();
	return count;
}

void CMeshViewer::UpdateAppendedMeshTransforms()
{
	if (GApplication.Viewer)
	{
		CMeshViewer* viewer = GApplication.Viewer->AsMeshViewer();
		if (viewer)
		{
			viewer->RecalculateBounds();
		}
	}
}

void CMeshViewer::RecalculateBounds()
{
	guard(CMeshViewer::RecalculateBounds);
	if (!Inst) return;

	CVec3 Mins, Maxs;
	bool bHasBounds = false;

	CSkelMeshViewer* skelViewer = AsSkelMeshViewer();
	if (skelViewer && skelViewer->GetMesh())
	{
		CSkeletalMesh* baseMesh = skelViewer->GetMesh();
		if (baseMesh->Lods.Num() && baseMesh->Lods[0].NumVerts)
		{
			const CSkelMeshLod &Lod = baseMesh->Lods[0];
			ComputeBounds(&Lod.Verts[0].Position, Lod.NumVerts, sizeof(CSkelMeshVertex), Mins, Maxs);
			CSkelMeshInstance* skelInst = static_cast<CSkelMeshInstance*>(Inst);
			skelInst->BaseTransformScaled.UnTransformPoint(Mins, Mins);
			skelInst->BaseTransformScaled.UnTransformPoint(Maxs, Maxs);
			bHasBounds = true;
		}
	}
	else
	{
		CStatMeshViewer* statViewer = AsStatMeshViewer();
		if (statViewer && statViewer->GetStaticMesh())
		{
			CStaticMesh* baseMesh = statViewer->GetStaticMesh();
			if (baseMesh->Lods.Num() && baseMesh->Lods[0].NumVerts)
			{
				const CStaticMeshLod &Lod = baseMesh->Lods[0];
				ComputeBounds(&Lod.Verts[0].Position, Lod.NumVerts, sizeof(CStaticMeshVertex), Mins, Maxs);
				bHasBounds = true;
			}
		}
	}

	if (!bHasBounds)
	{
		Mins = Maxs = nullVec3;
	}

	// Calculate bounds for appended models with layout spacing offset
	int slotIndex = 1;

	// Tagged skeletal meshes
	for (int i = 0; i < CSkelMeshViewer::TaggedMeshes.Num(); i++)
	{
		CSkelMeshInstance* tagInst = CSkelMeshViewer::TaggedMeshes[i];
		if (skelViewer && tagInst->pMesh == skelViewer->GetMesh())
			continue;

		CSkeletalMesh* tagMesh = tagInst->pMesh;
		if (tagMesh && tagMesh->Lods.Num() && tagMesh->Lods[0].NumVerts)
		{
			CVec3 B2[2];
			const CSkelMeshLod &Lod2 = tagMesh->Lods[0];
			ComputeBounds(&Lod2.Verts[0].Position, Lod2.NumVerts, sizeof(CSkelMeshVertex), B2[0], B2[1]);
			tagInst->BaseTransformScaled.UnTransformPoint(B2[0], B2[0]);
			tagInst->BaseTransformScaled.UnTransformPoint(B2[1], B2[1]);

			if (LayoutMode == 1) // Side-by-side
			{
				CVec3 offset;
				offset.Set(slotIndex * ModelSpacing, 0.0f, 0.0f);
				VectorAdd(B2[0], offset, B2[0]);
				VectorAdd(B2[1], offset, B2[1]);
			}

			if (!bHasBounds)
			{
				Mins = B2[0];
				Maxs = B2[1];
				bHasBounds = true;
			}
			else
			{
				ComputeBounds(B2, 2, sizeof(CVec3), Mins, Maxs, true);
			}
			slotIndex++;
		}
	}

	// Tagged static meshes
	for (int i = 0; i < TaggedStaticMeshes.Num(); i++)
	{
		CStatMeshInstance* tagInst = TaggedStaticMeshes[i];
		if (tagInst == Inst)
			continue;

		CStaticMesh* tagMesh = tagInst->GetMesh();
		if (tagMesh && tagMesh->Lods.Num() && tagMesh->Lods[0].NumVerts)
		{
			CVec3 B2[2];
			const CStaticMeshLod &Lod2 = tagMesh->Lods[0];
			ComputeBounds(&Lod2.Verts[0].Position, Lod2.NumVerts, sizeof(CStaticMeshVertex), B2[0], B2[1]);

			if (LayoutMode == 1) // Side-by-side
			{
				CVec3 offset;
				offset.Set(slotIndex * ModelSpacing, 0.0f, 0.0f);
				VectorAdd(B2[0], offset, B2[0]);
				VectorAdd(B2[1], offset, B2[1]);
			}

			if (!bHasBounds)
			{
				Mins = B2[0];
				Maxs = B2[1];
				bHasBounds = true;
			}
			else
			{
				ComputeBounds(B2, 2, sizeof(CVec3), Mins, Maxs, true);
			}
			slotIndex++;
		}
	}

	if (bHasBounds)
	{
		CVec3 tmp, Center;
		VectorAdd(Maxs, Mins, tmp);
		VectorScale(tmp, 0.5f, Center);
		VectorSubtract(Maxs, Center, tmp);
		float radius = tmp.GetLength();

		SetViewOffset(Center);
		SetDistScale((radius + 10) / 230);
	}
	unguard;
}

void CMeshViewer::PreDraw3D(float TimeDelta)
{
	guard(CMeshViewer::PreDraw3D);
	// For viewers that are not CSkelMeshViewer (e.g. CStatMeshViewer),
	// update any appended skeletal mesh animations
	if (!AsSkelMeshViewer())
	{
		for (CSkelMeshInstance* mesh : CSkelMeshViewer::TaggedMeshes)
		{
			mesh->UpdateAnimation(TimeDelta);
		}
	}
	unguard;
}

void CMeshViewer::Export()
{
	CObjectViewer::Export();

	for (CSkelMeshInstance* MeshInst : CSkelMeshViewer::TaggedMeshes)
	{
		if (MeshInst->pMesh && MeshInst->pMesh->OriginalMesh && MeshInst->pMesh->OriginalMesh != Object)
			ExportObject(MeshInst->pMesh->OriginalMesh);
	}

	for (CStatMeshInstance* MeshInst : TaggedStaticMeshes)
	{
		CStaticMesh* sm = MeshInst->GetMesh();
		if (sm && sm->OriginalMesh && sm->OriginalMesh != Object)
			ExportObject(sm->OriginalMesh);
	}
}

void CMeshViewer::InitViewerPosition(const CVec3 &Mins, const CVec3 &Maxs)
{
	CVec3 tmp, Center;
	VectorAdd(Maxs, Mins, tmp);
	VectorScale(tmp, 0.5f, Center);
	VectorSubtract(Maxs, Center, tmp);
	float radius = tmp.GetLength();

	SetViewOffset(Center);
	SetDistScale((radius + 10) / 230);
	float angle = 15;
	// Before UE4, all objects are looking at X direction (red axis). For UE4
	// default direction is changed to Y axis (green).
	if (Object && Object->GetGame() >= GAME_UE4_BASE)
		angle += 90;
	MoveCamera(angle, 20);
}

void CMeshViewer::Draw3D(float TimeDelta)
{
	guard(CMeshViewer::Draw3D);
	assert(Inst);

	if (GShowDebugInfo)
	{
		// draw axis
		BindDefaultMaterial(true);
		glBegin(GL_LINES);
		for (int i = 0; i < 3; i++)
		{
			CVec3 tmp = nullVec3;
			tmp[i] = 1;
			glColor3fv(tmp.v);
			tmp[i] = 70;
			glVertex3fv(tmp.v);
			glVertex3fv(nullVec3.v);
		}
		glEnd();
		glColor3f(1, 1, 1);
	}

	// draw base mesh
	glPolygonMode(GL_FRONT_AND_BACK, Wireframe ? GL_LINE : GL_FILL);
	DrawMesh(Inst);

	// Reset highlighted material
	Inst->HighlightMaterialIndex = -1;

	// If this viewer is not a CSkelMeshViewer (which handles its own drawing loop in CSkelMeshViewer::Draw3D),
	// draw appended skeletal and static meshes here.
	if (!AsSkelMeshViewer())
	{
		int slotIndex = 1;
		for (CSkelMeshInstance* mesh : CSkelMeshViewer::TaggedMeshes)
		{
			CVec3 offset;
			if (LayoutMode == 1) offset.Set(slotIndex * ModelSpacing, 0.0f, 0.0f);
			else offset.Zero();
			bool bOffset = (offset[0] != 0.0f || offset[1] != 0.0f || offset[2] != 0.0f);
			if (bOffset)
			{
				glPushMatrix();
				glTranslatef(offset[0], offset[1], offset[2]);
			}

			DrawMesh(mesh);
			mesh->HighlightMaterialIndex = -1;

			if (bOffset)
			{
				glPopMatrix();
			}
			slotIndex++;
		}

		for (CStatMeshInstance* mesh : TaggedStaticMeshes)
		{
			if (mesh == Inst) continue;

			CVec3 offset;
			if (LayoutMode == 1) offset.Set(slotIndex * ModelSpacing, 0.0f, 0.0f);
			else offset.Zero();
			bool bOffset = (offset[0] != 0.0f || offset[1] != 0.0f || offset[2] != 0.0f);
			if (bOffset)
			{
				glPushMatrix();
				glTranslatef(offset[0], offset[1], offset[2]);
			}

			DrawMesh(mesh);
			mesh->HighlightMaterialIndex = -1;

			if (bOffset)
			{
				glPopMatrix();
			}
			slotIndex++;
		}
	}

	unguard;
}


void CMeshViewer::DrawMesh(CMeshInstance *Inst)
{
	// Default DrawMesh implementation, not necessarily to be calles
	Inst->Draw(DrawFlags);
}

CVec3 CMeshViewer::GetObjectOrigin() const
{
	return Inst ? Inst->GetMeshOrigin() : nullVec3;
}



void CMeshViewer::DisplayUV(const CMeshVertex* Verts, int VertexSize, const CBaseMeshLod* Mesh, int UVIndex)
{
	guard(CMeshViewer::DisplayUV);

	int width, height;
	Window->GetWindowSize(width, height);
	int w = min(width, height);

	// add some border
	int x0 = width - w;
	int y0 = 10;
	w -= 20;

	glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);

	for (int MaterialIndex = 0; MaterialIndex < Mesh->Sections.Num(); MaterialIndex++)
	{
		const CMeshSection &Sec = Mesh->Sections[MaterialIndex];
		if (!Sec.NumFaces) continue;

		BindDefaultMaterial(true);
		glDisable(GL_CULL_FACE);
		unsigned color = CMeshInstance::GetMaterialDebugColor(MaterialIndex);
		glColor4ubv((GLubyte*)&color);

		CIndexBuffer::IndexAccessor_t Index = Mesh->Indices.GetAccessor();

		glBegin(GL_TRIANGLES);
		for (int i = Sec.FirstIndex; i < Sec.FirstIndex + Sec.NumFaces * 3; i++)
		{
			int VertIndex = Index(i);
			const CMeshVertex* V = OffsetPointer(Verts, VertIndex * VertexSize);
			const CMeshUVFloat& UV = (UVIndex == 0) ? V->UV : Mesh->ExtraUV[UVIndex-1][VertIndex];
			glVertex2f(UV.U * w + x0, UV.V * w + y0);
		}
		glEnd();
	}

	glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
	unguard;
}


void CMeshViewer::ShowHelp()
{
	CObjectViewer::ShowHelp();
	DrawKeyHelp("C", "show vertex colors");
	DrawKeyHelp("N", "show normals");
	DrawKeyHelp("W", "toggle wireframe");
	DrawKeyHelp("M", "colorize materials");
}

void CMeshViewer::ProcessKey(unsigned key)
{
	guard(CMeshViewer::ProcessKey);
	switch (key)
	{
	case 'n':
		DrawFlags ^= DF_SHOW_NORMALS;
		break;

	case 'm':
		Inst->bColorMaterials = !Inst->bColorMaterials;
		break;

	case 'c':
		Inst->bVertexColors = !Inst->bVertexColors;
		break;

	case 'w':
		Wireframe = !Wireframe;
		break;

	default:
		CObjectViewer::ProcessKey(key);
	}
	unguard;
}


void CMeshViewer::PrintMaterialInfo(int Index, UUnrealMaterial *Material, int NumFaces)
{
	bool bHighlight = false;
	unsigned color = CMeshInstance::GetMaterialDebugColor(Index);
	if (Material)
	{
		bool bClicked = DrawTextH(ETextAnchor::TopLeft, &bHighlight, color, "  %d: " S_HYPERLINK("%s (%s)") ", %d tris", Index, Material->Name, Material->GetClassName(), NumFaces);
		if (bClicked)
			JumpTo(Material);
	}
	else
	{
		DrawTextH(ETextAnchor::TopLeft, &bHighlight, color, "  %d: null, %d tris", Index, NumFaces);
	}
	if (bHighlight)
	{
		// HighlightMaterialIndex will be reset after mesh drawing. Can't reset it here because
		// if mat_0 = highlight, mat_1 = no_highlight will cause mat_1 to overwrite mat_0 'true' value.
		Inst->HighlightMaterialIndex = Index;
	}
}


#endif // RENDERING
