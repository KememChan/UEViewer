#include "Core.h"
#include "UnCore.h"

#if RENDERING

#include "UnObject.h"

#include "ObjectViewer.h"
#include "../MeshInstance/MeshInstance.h"
#include "UnrealMesh/UnMathTools.h"

#include "UnrealMesh/UnMesh2.h"		// for UE2 USkeletalMesh and UMeshAnimation
#include "UnrealMesh/UnMesh3.h"		// for UAnimSet
#include "UnrealMesh/UnMesh4.h"
#include "Mesh/SkeletalMesh.h"
#include "UI/UIProgress.h"

#include "Exporters/Exporters.h"
#include "UnrealPackage/UnPackage.h"
#include "UnrealPackage/PackageUtils.h"
#include "UmodelTool/UmodelApp.h"
#include "RelevantModelFinder.h"


#define TEST_ANIMS			1

//#define SHOW_BOUNDS		1

#define HIGHLIGHT_DURATION	0.5f		// seconds
#define HIGHLIGHT_STRENGTH	2.0f


static float TimeSinceCreate;

TArray<CSkelMeshInstance*> CSkelMeshViewer::TaggedMeshes;
UObject *GForceAnimSet = NULL;


static CAnimSet *GetAnimSet(const UObject *Obj)
{
	if (Obj->IsA("MeshAnimation"))		// UE1,UE2
		return static_cast<const UMeshAnimation*>(Obj)->ConvertedAnim;
#if UNREAL3
	if (Obj->IsA("AnimSet"))			// UE3
		return static_cast<const UAnimSet*>(Obj)->ConvertedAnim;
#endif
#if UNREAL4
	if (Obj->IsA("Skeleton"))
		return static_cast<const USkeleton*>(Obj)->ConvertedAnim;
#endif
	return NULL;
}


CSkelMeshViewer::CSkelMeshViewer(CSkeletalMesh* Mesh0, CApplication* Window)
:	CMeshViewer(Mesh0->OriginalMesh, Window)
,	Mesh(Mesh0)
,	Anim(NULL)
,	AnimIndex(-1)
,	IsFollowingMesh(false)
,	ShowSkel(0)
,	ShowLabels(false)
,	ShowAttach(false)
,	ShowUV(false)
,	bIsUE4Mesh(false)
,	HighlightMeshIndex(-1)
{
	guard(CSkelMeshViewer::CSkelMeshViewer);

	CSkelMeshInstance *SkelInst = new CSkelMeshInstance();
	Inst = SkelInst;
	SkelInst->SetMesh(Mesh);

	// Automatically attach animation if any
	CAnimSet* AttachAnim = NULL;
	if (GForceAnimSet)
	{
		AttachAnim = GetAnimSet(GForceAnimSet);
		if (!AttachAnim)
		{
			appPrintf("WARNING: specified wrong AnimSet (%s class) object to attach\n", GForceAnimSet->GetClassName());
			GForceAnimSet = NULL;
		}
	}
	else if (Mesh->OriginalMesh->IsA("SkeletalMesh"))	// UE2 class
	{
		const USkeletalMesh *OriginalMesh = static_cast<const USkeletalMesh*>(Mesh->OriginalMesh);
		if (OriginalMesh->Animation)
			AttachAnim = OriginalMesh->Animation->ConvertedAnim;
	}
#if UNREAL4
	else if (Mesh->OriginalMesh->IsA("SkeletalMesh4"))
	{
		// UE4 SkeletalMesh has USkeleton reference, which collects all compatible animations in its PostLoad method
		const USkeletalMesh4* OriginalMesh = static_cast<const USkeletalMesh4*>(Mesh->OriginalMesh);
		bIsUE4Mesh = true;
		Skeleton = OriginalMesh->Skeleton;
		if (Skeleton)
			AttachAnim = Skeleton->ConvertedAnim;
	}
#endif // UNREAL4
	if (AttachAnim)
		SetAnim(AttachAnim);

	// compute bounds for the current mesh
	CVec3 Mins, Maxs;
	if (Mesh0->Lods.Num())
	{
		const CSkelMeshLod &Lod = Mesh0->Lods[0];
		ComputeBounds(&Lod.Verts[0].Position, Lod.NumVerts, sizeof(CSkelMeshVertex), Mins, Maxs);
		// ... transform bounds
		SkelInst->BaseTransformScaled.UnTransformPoint(Mins, Mins);
		SkelInst->BaseTransformScaled.UnTransformPoint(Maxs, Maxs);
	}
	else
	{
		Mins = Maxs = nullVec3;
	}
	// extend bounds with additional meshes
	for (CSkelMeshInstance* Inst : TaggedMeshes)
	{
		if (Inst->pMesh != SkelInst->pMesh)
		{
			const CSkeletalMesh *Mesh2 = Inst->pMesh;
			// the same code for Inst
			CVec3 Bounds2[2];
			const CSkelMeshLod &Lod2 = Mesh2->Lods[0];
			ComputeBounds(&Lod2.Verts[0].Position, Lod2.NumVerts, sizeof(CSkelMeshVertex), Bounds2[0], Bounds2[1]);
			Inst->BaseTransformScaled.UnTransformPoint(Bounds2[0], Bounds2[0]);
			Inst->BaseTransformScaled.UnTransformPoint(Bounds2[1], Bounds2[1]);
			ComputeBounds(Bounds2, 2, sizeof(CVec3), Mins, Maxs, true);	// include Bounds2 into Mins/Maxs
		}
		// reset animation for all meshes
		Inst->TweenAnim(NULL, 0);
	}
	InitViewerPosition(Mins, Maxs);

	TimeSinceCreate = -2;		// ignore first 2 frames: 1st frame will be called after mesh changing, 2nd frame could load textures etc

#if SHOW_BOUNDS
	appPrintf("Bounds.min = %g %g %g\n", VECTOR_ARG(Mesh->BoundingBox.Min));
	appPrintf("Bounds.max = %g %g %g\n", VECTOR_ARG(Mesh->BoundingBox.Max));
	appPrintf("Origin     = %g %g %g\n", VECTOR_ARG(Mesh->MeshOrigin));
	appPrintf("Sphere     = %g %g %g R=%g\n", VECTOR_ARG(Mesh->BoundingSphere), Mesh->BoundingSphere.R);
#endif // SHOW_BOUNDS

	unguard;
}


void CSkelMeshViewer::SetAnim(const CAnimSet* AnimSet)
{
	guard(CSkelMeshViewer::SetAnim);

	// Store animation reference locally in viewer class
	Anim = AnimSet;

	// Set animation for base mesh
	CSkelMeshInstance *MeshInst = static_cast<CSkelMeshInstance*>(Inst);
	MeshInst->SetAnim(AnimSet);

	// Set animation to all tagged meshes
	for (CSkelMeshInstance* MeshInst : TaggedMeshes)
		MeshInst->SetAnim(AnimSet);

	unguard;
}

void CSkelMeshViewer::Dump()
{
	CMeshViewer::Dump();
	appPrintf("\n");
	Mesh->GetTypeinfo()->DumpProps(Mesh);

#if 0
	if (Mesh->OriginalMesh->IsA("SkeletalMesh"))	// UE2 class
	{
		const USkeletalMesh *OriginalMesh = static_cast<USkeletalMesh*>(Mesh->OriginalMesh);

		appPrintf(
			"\nSkelMesh info:\n==============\n"
			"Bones  # %4d  Points    # %4d  Points2  # %4d\n"
			"Wedges # %4d  Triangles # %4d\n"
			"CollapseWedge # %4d  f1C8      # %4d\n"
			"BoneDepth      %d\n"
			"WeightIds # %d  BoneInfs # %d  VertInfs # %d\n"
			"Attachments #  %d\n"
			"LODModels # %d\n"
			"Animations: %s\n",
			OriginalMesh->RefSkeleton.Num(),
			OriginalMesh->Points.Num(), OriginalMesh->Points2.Num(),
			OriginalMesh->Wedges.Num(), OriginalMesh->Triangles.Num(),
			OriginalMesh->CollapseWedge.Num(), OriginalMesh->f1C8.Num(),
			OriginalMesh->SkeletalDepth,
			OriginalMesh->WeightIndices.Num(), OriginalMesh->BoneInfluences.Num(), OriginalMesh->VertInfluences.Num(),
			OriginalMesh->AttachBoneNames.Num(),
			OriginalMesh->LODModels.Num(),
			OriginalMesh->Animation ? OriginalMesh->Animation->Name : "None"
		);

		int i;

		// check bone sort order (assumed, that child go after parent)
		for (i = 0; i < OriginalMesh->RefSkeleton.Num(); i++)
		{
			const FMeshBone &B = OriginalMesh->RefSkeleton[i];
			if (B.ParentIndex >= i + 1) appNotify("bone[%d] has parent %d", i+1, B.ParentIndex);
		}

		for (i = 0; i < OriginalMesh->LODModels.Num(); i++)
		{
			appPrintf("model # %d\n", i);
			const FStaticLODModel &lod = OriginalMesh->LODModels[i];
			appPrintf(
				"  SkinningData=%d  SkinPoints=%d inf=%d  wedg=%d dynWedges=%d faces=%d  points=%d\n"
				"  DistanceFactor=%g  Hysteresis=%g  SharedVerts=%d  MaxInfluences=%d  114=%d  118=%d\n"
				"  smoothInds=%d  rigidInds=%d  vertStream.Size=%d\n",
				lod.SkinningData.Num(),
				lod.SkinPoints.Num(),
				lod.VertInfluences.Num(),
				lod.Wedges.Num(), lod.NumDynWedges,
				lod.Faces.Num(),
				lod.Points.Num(),
				lod.LODDistanceFactor, lod.LODHysteresis, lod.NumSharedVerts, lod.LODMaxInfluences, lod.f114, lod.f118,
				lod.SmoothIndices.Indices.Num(), lod.RigidIndices.Indices.Num(), lod.VertexStream.Verts.Num());

			int i0 = 99999999, i1 = -99999999;
			int j;
			for (j = 0; j < lod.SmoothIndices.Indices.Num(); j++)
			{
				int x = lod.SmoothIndices.Indices[j];
				if (x < i0) i0 = x;
				if (x > i1) i1 = x;
			}
			appPrintf("  smoothIndices: [%d .. %d]\n", i0, i1);
			i0 = 99999999; i1 = -99999999;
			for (j = 0; j < lod.RigidIndices.Indices.Num(); j++)
			{
				int x = lod.RigidIndices.Indices[j];
				if (x < i0) i0 = x;
				if (x > i1) i1 = x;
			}
			appPrintf("  rigidIndices:  [%d .. %d]\n", i0, i1);

			const TArray<FSkelMeshSection> *sec[2];
			sec[0] = &lod.SmoothSections;
			sec[1] = &lod.RigidSections;
			static const char *secNames[] = { "smooth", "rigid" };
			for (int k = 0; k < 2; k++)
			{
				appPrintf("  %s sections: %d\n", secNames[k], sec[k]->Num());
				for (int j = 0; j < sec[k]->Num(); j++)
				{
					const FSkelMeshSection &S = (*sec[k])[j];
					appPrintf("    %d:  mat=%d %d [w=%d .. %d] %d b=%d %d [f=%d + %d]\n", j,
						S.MaterialIndex, S.MinStreamIndex, S.MinWedgeIndex, S.MaxWedgeIndex,
						S.NumStreamIndices, S.BoneIndex, S.fE, S.FirstFace, S.NumFaces);
				}
			}
		}
	}
#endif
}


void CSkelMeshViewer::Export()
{
	// Export base mesh and animation
	Mesh->Anim = Anim;
	CMeshViewer::Export();
	Mesh->Anim = NULL;
}


void CSkelMeshViewer::TagMesh(CSkelMeshInstance *Inst)
{
	for (int i = 0; i < TaggedMeshes.Num(); i++)
	{
		if (TaggedMeshes[i]->pMesh == Inst->pMesh)
		{
			// already tagged, remove
			TaggedMeshes[i]->SetAnim(NULL);
			FRelevantModelDetector::RemoveAttachment(TaggedMeshes[i]);
			delete TaggedMeshes[i];
			TaggedMeshes.RemoveAt(i);
			CMeshViewer::UpdateAppendedMeshTransforms();
			return;
		}
	}
	// not tagged yet, create a copy of the mesh
	CSkelMeshInstance* NewInst = new CSkelMeshInstance();
	NewInst->SetMesh(Inst->pMesh);
	// remember animation which is linked to the object (UE2, UE4)
	NewInst->SetAnim(Anim);
	TaggedMeshes.Add(NewInst);
	CMeshViewer::UpdateAppendedMeshTransforms();
}


void CSkelMeshViewer::UntagAllMeshes()
{
	for (CSkelMeshInstance* MeshInst : TaggedMeshes)
	{
		MeshInst->SetAnim(NULL);
		delete MeshInst;
	}
	TaggedMeshes.Empty();
	FRelevantModelDetector::ClearAllAttachments();
	CMeshViewer::UpdateAppendedMeshTransforms();
}

bool CSkelMeshViewer::AddTaggedMesh(CSkeletalMesh* Mesh)
{
	if (!Mesh) return false;

	for (int i = 0; i < TaggedMeshes.Num(); i++)
	{
		if (TaggedMeshes[i]->pMesh == Mesh)
			return false;
	}

	CSkelMeshInstance* NewInst = new CSkelMeshInstance();
	NewInst->SetMesh(Mesh);

	if (GApplication.Viewer)
	{
		CSkelMeshViewer* skelViewer = GApplication.Viewer->AsSkelMeshViewer();
		if (skelViewer && skelViewer->Anim)
		{
			NewInst->SetAnim(skelViewer->Anim);
		}
	}

	TaggedMeshes.Add(NewInst);
	CMeshViewer::UpdateAppendedMeshTransforms();
	return true;
}

void CSkelMeshViewer::RemoveTaggedMesh(int index)
{
	if (index >= 0 && index < TaggedMeshes.Num())
	{
		TaggedMeshes[index]->SetAnim(NULL);
		FRelevantModelDetector::RemoveAttachment(TaggedMeshes[index]);
		delete TaggedMeshes[index];
		TaggedMeshes.RemoveAt(index);
		CMeshViewer::UpdateAppendedMeshTransforms();
	}
}


void CSkelMeshViewer::Draw2D()
{
	CMeshViewer::Draw2D();

	if (!Mesh->Lods.Num())
	{
		DrawTextLeft(S_RED "Mesh has no LODs");
		return;
	}

	CSkelMeshInstance *MeshInst = static_cast<CSkelMeshInstance*>(Inst);
	const CSkelMeshLod &Lod = Mesh->Lods[MeshInst->LodIndex];

	if (ShowUV)
	{
		DisplayUV(Lod.Verts, sizeof(CSkelMeshVertex), &Lod, MeshInst->UVIndex);
	}

#if UNREAL4
	if (bIsUE4Mesh)
	{
		if (Skeleton)
		{
			bool bClicked = DrawTextH(ETextAnchor::TopLeft, NULL, S_GREEN "Skeleton: " S_WHITE S_HYPERLINK("%s"), Skeleton->Name);
			if (bClicked)
				JumpTo(Skeleton);
		}
		else
		{
			DrawTextBottomLeft(S_RED"WARNING: no skeleton, animation will not work!");
		}
	}
#endif // UNREAL4

	if (Mesh->Morphs.Num())
	{
		DrawTextLeft(S_GREEN "Moprhs  : " S_WHITE "%d", Mesh->Morphs.Num());
	}

	// mesh
	DrawTextLeft(S_GREEN "LOD     : " S_WHITE "%d/%d\n"
				 S_GREEN "Verts   : " S_WHITE "%d\n"
				 S_GREEN "Tris    : " S_WHITE "%d\n"
				 S_GREEN "UV Set  : " S_WHITE "%d/%d\n"
				 S_GREEN "Colors  : " S_WHITE "%s\n"
				 S_GREEN "Bones   : " S_WHITE "%d\n",
				 MeshInst->LodIndex+1, Mesh->Lods.Num(),
				 Lod.NumVerts, Lod.Indices.Num() / 3,
				 MeshInst->UVIndex+1, Lod.NumTexCoords,
				 Lod.VertexColors ? "present" : "none",
				 Mesh->RefSkeleton.Num());
	//!! show MaxInfluences etc

	// materials
	if (Inst->bColorMaterials)
	{
		for (int i = 0; i < Lod.Sections.Num(); i++)
			PrintMaterialInfo(i, Lod.Sections[i].Material, Lod.Sections[i].NumFaces);
		DrawTextLeft("");
	}

	// show extra meshes
	HighlightMeshIndex = -1;
	for (int i = 0; i < TaggedMeshes.Num(); i++)
	{
		CSkeletalMesh* TaggedMesh = TaggedMeshes[i]->pMesh;
		bool bHighlight;
		bool bClicked = DrawTextH(ETextAnchor::TopLeft, &bHighlight, "%s%d: " S_HYPERLINK("%s"), (TaggedMesh == MeshInst->pMesh) ? S_RED : S_WHITE, i, TaggedMesh->OriginalMesh->Name);
		if (bHighlight)
		{
			TimeSinceCreate = 1000.0f; // disable another highlight
			HighlightMeshIndex = i;
		}
		if (bClicked && TaggedMesh != Mesh)
		{
			TimeSinceCreate = 1000.0f; // disable another highlight
			JumpTo(TaggedMesh->OriginalMesh);
		}
	}

	// show animation information
	if (Anim)
	{
		DrawTextLeft("\n"); // Add a newline. Hyperlinks can't start with '\n', it will fail to parse - so don't insert \n into the hypelink's text
		if (DrawTextH(ETextAnchor::BottomLeft, NULL, S_GREEN "AnimSet: " S_WHITE S_HYPERLINK("%s"), Anim->OriginalAnim->Name))
		{
			JumpTo(Anim->OriginalAnim);
		}

		const char *OnOffStatus = NULL;
		switch ((EAnimRetargetingMode)MeshInst->RetargetingModeOverride)
		{
		case EAnimRetargetingMode::AnimSet:
			OnOffStatus = "default";
			break;
		case EAnimRetargetingMode::AnimRotationOnly:
			OnOffStatus = S_YELLOW "force mesh translation";
			break;
		case EAnimRetargetingMode::NoRetargeting:
			OnOffStatus = S_RED "disabled";
			break;
		}
		if (DrawTextBottomLeftH(NULL, S_GREEN S_HYPERLINK("Retargeting:" S_WHITE " %s"), OnOffStatus))
		{
			// Allow retargeting toggle with a mouse click
			if (MeshInst->RetargetingModeOverride == EAnimRetargetingMode::AnimSet)
				SetRetargetingMode(EAnimRetargetingMode::NoRetargeting);
			else
				SetRetargetingMode(EAnimRetargetingMode::AnimSet);
		}

		const CAnimSequence* Seq = MeshInst->GetAnim(0);
		if (Seq)
		{
			const char* AdditiveText = "";
			if (Seq->bAdditive)
			{
				AdditiveText = (Seq->AdditiveType == 2) ? S_YELLOW" [additive: mesh]" : S_GREEN" [additive: local]";
			}
			if (Seq->OriginalSequence)
			{
				// Draw sequence name as hyperlink
				bool bClicked = DrawTextH(ETextAnchor::BottomLeft, NULL, S_GREEN "Anim:" S_WHITE " %d/%d "
					"(" S_HYPERLINK("%s") ") "
					S_GREEN " Rate:" S_WHITE " %g " S_GREEN "Frames:" S_WHITE " %d%s",
					AnimIndex+1, MeshInst->GetAnimCount(), *Seq->Name, Seq->Rate, Seq->NumFrames,
					AdditiveText);
				if (bClicked)
					JumpTo(Seq->OriginalSequence);
			}
			else
			{
				DrawTextBottomLeft(S_GREEN "Anim:" S_WHITE " %d/%d (%s)"
					S_GREEN " Rate:" S_WHITE " %g " S_GREEN "Frames:" S_WHITE " %d%s",
					AnimIndex+1, MeshInst->GetAnimCount(), *Seq->Name, Seq->Rate, Seq->NumFrames,
					AdditiveText);
			}
			DrawTextBottomRight(S_GREEN "Frame:" S_WHITE " %4.1f/%d", MeshInst->GetAnimFrame(0), Seq->NumFrames);
#if ANIM_DEBUG_INFO
			const FString& DebugText = Seq->DebugInfo;
			if (DebugText.Num())
				DrawTextBottomLeft(S_RED"Info:" S_WHITE " %s", *DebugText);
#endif
		}
		else
		{
			DrawTextBottomLeft(S_GREEN "Anim:" S_WHITE " 0/%d (none)", MeshInst->GetAnimCount());
		}
	}

	if (Mesh->Morphs.Num())
	{
		int MorphIndex = MeshInst->MorphIndex;
		int MorphCount = Mesh->Morphs.Num();
		if (MeshInst->MorphIndex >= 0)
		{
			DrawTextBottomLeft(S_GREEN "Morph: " S_WHITE " %d/%d (%s)", MorphIndex+1, MorphCount, *Mesh->Morphs[MorphIndex]->Name);
		}
		else
		{
			DrawTextBottomLeft(S_GREEN "Morph: " S_WHITE " 0/%d (none)", MorphCount);
		}
	}
}


void CSkelMeshViewer::PreDraw3D(float TimeDelta)
{
	guard(CSkelMeshViewer::PreDraw3D);
	if (!Inst) return;

	CSkelMeshInstance *MeshInst = static_cast<CSkelMeshInstance*>(Inst);
	MeshInst->UpdateAnimation(TimeDelta);

	FRelevantModelDetector::SyncAnimations(this);

	for (CSkelMeshInstance* mesh : TaggedMeshes)
	{
		if (mesh->pMesh == MeshInst->pMesh) continue;
		mesh->UpdateAnimation(TimeDelta);
	}
	unguard;
}


void CSkelMeshViewer::Draw3D(float TimeDelta)
{
	guard(CSkelMeshViewer::Draw3D);
	assert(Inst);

	CSkelMeshInstance *MeshInst = static_cast<CSkelMeshInstance*>(Inst);

	CSkelMeshInstance* HighlightInstance = NULL;
	if (HighlightMeshIndex >= 0)
	{
		HighlightInstance = TaggedMeshes[HighlightMeshIndex];
	}

	if (TimeSinceCreate < 0)
		TimeSinceCreate += 1.0f;			// ignore this frame for highlighting
	else
		TimeSinceCreate += TimeDelta;

	// Support for highlighting. Using 'glMaterial' for fixed pipeline implementation.
	// Request current light parameters.
	float savedAmbient[4];
	float savedDiffuse[4];
	glGetLightfv(GL_LIGHT0, GL_AMBIENT, savedAmbient);
	glGetLightfv(GL_LIGHT0, GL_DIFFUSE, savedDiffuse);

	float highlightTime = max(TimeSinceCreate, 0);
	static const float dark[4] = { 0.01f, 0.01f, 0.01f, 1.0f };

	if (TaggedMeshes.Num() && (highlightTime < HIGHLIGHT_DURATION) && (HighlightInstance == NULL))
	{
		if (highlightTime > HIGHLIGHT_DURATION / 2)
			highlightTime = HIGHLIGHT_DURATION - highlightTime;	// fade
		float boost = HIGHLIGHT_STRENGTH * highlightTime / (HIGHLIGHT_DURATION / 2);

		float newAmbient[4];
		memcpy(newAmbient, savedAmbient, sizeof(newAmbient));
		newAmbient[0] += boost; newAmbient[1] += boost; newAmbient[2] += boost;
		glLightfv(GL_LIGHT0, GL_AMBIENT, newAmbient);
		glMaterialfv(GL_FRONT, GL_AMBIENT, newAmbient);
	}

	if (HighlightInstance != NULL && HighlightInstance->pMesh != MeshInst->pMesh)
	{
		// Darken the mesh
		glLightfv(GL_LIGHT0, GL_DIFFUSE, dark);
		glMaterialfv(GL_FRONT, GL_DIFFUSE, dark);
	}

	// draw main mesh
	CMeshViewer::Draw3D(TimeDelta);

	// Restore light parameters
	glLightfv(GL_LIGHT0, GL_AMBIENT, savedAmbient);
	glMaterialfv(GL_FRONT, GL_AMBIENT, savedAmbient);
	glLightfv(GL_LIGHT0, GL_DIFFUSE, savedDiffuse);
	glMaterialfv(GL_FRONT, GL_DIFFUSE, savedDiffuse);

	int i;

#if SHOW_BOUNDS
	//?? separate function for drawing wireframe Box (pass CCoords, Mins and Maxs to function)
	BindDefaultMaterial(true);
	glBegin(GL_LINES);
	CVec3 verts[8];
	static const int inds[] =
	{
		0,1, 2,3, 0,2, 1,3,
		4,5, 6,7, 4,6, 5,7,
		0,4, 1,5, 2,6, 3,7
	};
	const FBox &B = MeshInst->pMesh->BoundingBox;
	for (i = 0; i < 8; i++)
	{
		CVec3 &v = verts[i];
		v[0] = (i & 1) ? B.Min.X : B.Max.X;
		v[1] = (i & 2) ? B.Min.Y : B.Max.Y;
		v[2] = (i & 4) ? B.Min.Z : B.Max.Z;
		MeshInst->BaseTransformScaled.UnTransformPoint(v, v);
	}
	// can use glDrawElements(), but this will require more GL setup
	glColor3f(0.5,0.5,1);
	for (i = 0; i < ARRAY_COUNT(inds) / 2; i++)
	{
		glVertex3fv(verts[inds[i*2  ]].v);
		glVertex3fv(verts[inds[i*2+1]].v);
	}
	glEnd();
	glColor3f(1, 1, 1);
#endif // SHOW_BOUNDS

	int currentSlot = 1;
	for (CSkelMeshInstance* mesh : TaggedMeshes)
	{
		if (mesh->pMesh == MeshInst->pMesh) continue;	// avoid duplicates

		FMeshAttachment* att = FRelevantModelDetector::GetAttachment(mesh);
		if (att && att->bAttached)
		{
			CCoords socketCoords;
			if (FRelevantModelDetector::ComputeAttachmentCoords(MeshInst, *att, socketCoords))
			{
				float mat[16] = {
					socketCoords.axis[0][0], socketCoords.axis[0][1], socketCoords.axis[0][2], 0.0f,
					socketCoords.axis[1][0], socketCoords.axis[1][1], socketCoords.axis[1][2], 0.0f,
					socketCoords.axis[2][0], socketCoords.axis[2][1], socketCoords.axis[2][2], 0.0f,
					socketCoords.origin[0],  socketCoords.origin[1],  socketCoords.origin[2],  1.0f
				};
				glPushMatrix();
				glMultMatrixf(mat);

				if (att->OffsetRot[2] != 0.0f) glRotatef(att->OffsetRot[2], 0, 0, 1);
				if (att->OffsetRot[0] != 0.0f) glRotatef(att->OffsetRot[0], 1, 0, 0);
				if (att->OffsetRot[1] != 0.0f) glRotatef(att->OffsetRot[1], 0, 1, 0);

				if (att->OffsetPos[0] != 0.0f || att->OffsetPos[1] != 0.0f || att->OffsetPos[2] != 0.0f)
					glTranslatef(att->OffsetPos[0], att->OffsetPos[1], att->OffsetPos[2]);

				glEnable(GL_NORMALIZE);
				DrawMesh(mesh);
				glDisable(GL_NORMALIZE);

				glPopMatrix();
				continue;
			}
		}

		CVec3 offset;
		if (LayoutMode == 1) offset.Set(currentSlot * ModelSpacing, 0.0f, 0.0f);
		else offset.Zero();
		bool bOffset = (offset[0] != 0.0f || offset[1] != 0.0f || offset[2] != 0.0f);
		if (bOffset)
		{
			glPushMatrix();
			glTranslatef(offset[0], offset[1], offset[2]);
		}

		if (HighlightInstance != mesh && HighlightInstance != NULL)
		{
			// Darken the mesh
			glLightfv(GL_LIGHT0, GL_AMBIENT, dark);
			glMaterialfv(GL_FRONT, GL_AMBIENT, dark);
			glLightfv(GL_LIGHT0, GL_DIFFUSE, dark);
			glMaterialfv(GL_FRONT, GL_DIFFUSE, dark);
			// Draw the mesh
			DrawMesh(mesh);
			// Restore light parameters
			glLightfv(GL_LIGHT0, GL_AMBIENT, savedAmbient);
			glMaterialfv(GL_FRONT, GL_AMBIENT, savedAmbient);
			glLightfv(GL_LIGHT0, GL_DIFFUSE, savedDiffuse);
			glMaterialfv(GL_FRONT, GL_DIFFUSE, savedDiffuse);
		}
		else
		{
			DrawMesh(mesh);
		}

		if (bOffset)
		{
			glPopMatrix();
		}
		currentSlot++;
	}

	// Draw tagged static meshes
	for (CStatMeshInstance* statMesh : CMeshViewer::TaggedStaticMeshes)
	{
		FMeshAttachment* att = FRelevantModelDetector::GetAttachment(statMesh);
		if (att && att->bAttached)
		{
			CCoords socketCoords;
			if (FRelevantModelDetector::ComputeAttachmentCoords(MeshInst, *att, socketCoords))
			{
				float mat[16] = {
					socketCoords.axis[0][0], socketCoords.axis[0][1], socketCoords.axis[0][2], 0.0f,
					socketCoords.axis[1][0], socketCoords.axis[1][1], socketCoords.axis[1][2], 0.0f,
					socketCoords.axis[2][0], socketCoords.axis[2][1], socketCoords.axis[2][2], 0.0f,
					socketCoords.origin[0],  socketCoords.origin[1],  socketCoords.origin[2],  1.0f
				};
				glPushMatrix();
				glMultMatrixf(mat);

				if (att->OffsetRot[2] != 0.0f) glRotatef(att->OffsetRot[2], 0, 0, 1);
				if (att->OffsetRot[0] != 0.0f) glRotatef(att->OffsetRot[0], 1, 0, 0);
				if (att->OffsetRot[1] != 0.0f) glRotatef(att->OffsetRot[1], 0, 1, 0);

				if (att->OffsetPos[0] != 0.0f || att->OffsetPos[1] != 0.0f || att->OffsetPos[2] != 0.0f)
					glTranslatef(att->OffsetPos[0], att->OffsetPos[1], att->OffsetPos[2]);

				glEnable(GL_NORMALIZE);
				CMeshViewer::DrawMesh(statMesh);
				glDisable(GL_NORMALIZE);

				glPopMatrix();
				statMesh->HighlightMaterialIndex = -1;
				continue;
			}
		}

		CVec3 offset;
		if (LayoutMode == 1) offset.Set(currentSlot * ModelSpacing, 0.0f, 0.0f);
		else offset.Zero();
		bool bOffset = (offset[0] != 0.0f || offset[1] != 0.0f || offset[2] != 0.0f);
		if (bOffset)
		{
			glPushMatrix();
			glTranslatef(offset[0], offset[1], offset[2]);
		}

		CMeshViewer::DrawMesh(statMesh);
		statMesh->HighlightMaterialIndex = -1;

		if (bOffset)
		{
			glPopMatrix();
		}
		currentSlot++;
	}

	//?? make this common - place into DrawMesh() ?
	//?? problem: overdraw of skeleton when displaying multiple meshes
	//?? (especially when ShowInfluences is on, and meshes has different bone counts - the same bone
	//?? will be painted multiple times with different colors)
	if (ShowSkel)
		MeshInst->DrawSkeleton(ShowLabels, (DrawFlags & DF_SHOW_INFLUENCES) != 0);
	if (ShowAttach)
		MeshInst->DrawAttachments();

	if (IsFollowingMesh && GCameraMode == CAMERA_MODE_FREE)
		FocusCameraOnPoint(MeshInst->GetMeshOrigin());

	unguard;
}


void CSkelMeshViewer::DrawMesh(CMeshInstance *Inst)
{
	if (ShowSkel == 2) return;	// no mesh should be painted in this mode

	CSkelMeshInstance *mesh = static_cast<CSkelMeshInstance*>(Inst);
	mesh->Draw(DrawFlags);
}


void CSkelMeshViewer::ShowHelp()
{
	CMeshViewer::ShowHelp();
	DrawKeyHelp("[]",     "prev/next animation");
	DrawKeyHelp("<>",     "prev/next frame");
	DrawKeyHelp("Space",  "play animation");
	DrawKeyHelp("X",      "play looped animation");
	DrawKeyHelp("L",      "cycle mesh LODs");
	DrawKeyHelp("Ctrl+[]", "prev/next morph");
	DrawKeyHelp("U",      "cycle UV sets");
	DrawKeyHelp("S",      "show skeleton");
	DrawKeyHelp("B",      "show bone names");
	DrawKeyHelp("I",      "show influences");
	DrawKeyHelp("A",      "show attach sockets");
	DrawKeyHelp("F",      "focus camera on mesh");
	DrawKeyHelp("Ctrl+B", "dump skeleton to console");
	DrawKeyHelp("Ctrl+A", bIsUE4Mesh ? "find animations (UE4)" : "cycle mesh animation sets");
	DrawKeyHelp("Ctrl+R", "toggle animation retargeting mode");
	DrawKeyHelp("Ctrl+T", "tag/untag mesh");
	DrawKeyHelp("Ctrl+U", "display UV");
}

void CSkelMeshViewer::ProcessKey(unsigned key)
{
	guard(CSkelMeshViewer::ProcessKey);
#if TEST_ANIMS
	static float Alpha = -1.0f; //!!!!
#endif
	int i;

	CSkelMeshInstance *MeshInst = static_cast<CSkelMeshInstance*>(Inst);
	int NumAnims = MeshInst->GetAnimCount();	//?? use Meshes[] instead ...

	const char *AnimName;
	float		Frame;
	float		NumFrames;
	float		Rate;
	MeshInst->GetAnimParams(0, AnimName, Frame, NumFrames, Rate);

	switch (key)
	{
	// animation control
	case '[':
	case ']':
		if (NumAnims)
		{
			if (key == '[')
			{
				if (--AnimIndex < -1)
					AnimIndex = NumAnims - 1;
			}
			else
			{
				if (++AnimIndex >= NumAnims)
					AnimIndex = -1;
			}
			// note: AnimIndex changed now
			AnimName = MeshInst->GetAnimName(AnimIndex);
			MeshInst->TweenAnim(AnimName, 0.25);	// change animation with tweening
			for (CSkelMeshInstance* mesh : TaggedMeshes)
				mesh->TweenAnim(AnimName, 0.25);
		}
		break;

	case '['|KEY_CTRL:
	case ']'|KEY_CTRL:
		if (Mesh->Morphs.Num())
		{
			int& MorphIndex = MeshInst->MorphIndex; // pointer
			int NumMorphs = Mesh->Morphs.Num();
			if (key == ('['|KEY_CTRL))
			{
				if (--MorphIndex < -1)
					MorphIndex = NumMorphs - 1;
			}
			else
			{
				if (++MorphIndex >= NumMorphs)
					MorphIndex = -1;
			}
		}
		break;

	case ',':		// '<'
	case '.':		// '>'
		if (NumFrames)
		{
			if (key == ',')
				Frame -= 0.2f;
			else
				Frame += 0.2f;
			Frame = bound(Frame, 0, NumFrames-1);
			MeshInst->FreezeAnimAt(Frame);
			for (CSkelMeshInstance* mesh : TaggedMeshes)
				mesh->FreezeAnimAt(Frame);
		}
		break;

	case ' ':
		if (AnimIndex >= 0)
		{
			TogglePlayPause();
		}
		break;
	case 'x':
		if (AnimIndex >= 0)
		{
			MeshInst->LoopAnim(AnimName);
			for (CSkelMeshInstance* mesh : TaggedMeshes)
				mesh->LoopAnim(AnimName);
		}
		break;

	// mesh debug output
	case 'l':
		if (++MeshInst->LodIndex >= Mesh->Lods.Num())
			MeshInst->LodIndex = 0;
		break;
	case 'u':
		if (++MeshInst->UVIndex >= Mesh->Lods[MeshInst->LodIndex].NumTexCoords)
			MeshInst->UVIndex = 0;
		break;
	case 's':
		if (++ShowSkel > 2)
			ShowSkel = 0;
		break;
	case 'b':
		ShowLabels = !ShowLabels;
		break;
	case 'a':
		ShowAttach = !ShowAttach;
		break;
	case 'i':
		DrawFlags ^= DF_SHOW_INFLUENCES;
		break;
	case 'b'|KEY_CTRL:
		MeshInst->DumpBones();
		break;

#if TEST_ANIMS
	//!! testing, remove later
	case 'y':
		if (Alpha >= 0)
		{
			Alpha = -1;
			MeshInst->ClearSkelAnims();
			return;
		}
		Alpha = 0;
		MeshInst->LoopAnim("CrouchF", 1, 0, 2);
//		MeshInst->LoopAnim("WalkF", 1, 0, 2);
//		MeshInst->LoopAnim("RunR", 1, 0, 2);
//		MeshInst->LoopAnim("SwimF", 1, 0, 2);
		MeshInst->SetSecondaryAnim(2, "RunF");
		break;
	case 'y'|KEY_CTRL:
		MeshInst->SetBlendParams(0, 1.0f, "b_MF_Forearm_R");
//		MeshInst->SetBlendParams(0, 1.0f, "b_MF_Hand_R");
//		MeshInst->SetBlendParams(0, 1.0f, "b_MF_ForeTwist2_R");
		break;
	case 'c'|KEY_CTRL:
		Alpha -= 0.02;
		if (Alpha < 0) Alpha = 0;
		MeshInst->SetSecondaryBlend(2, Alpha);
		break;
	case 'v'|KEY_CTRL:
		Alpha += 0.02;
		if (Alpha > 1) Alpha = 1;
		MeshInst->SetSecondaryBlend(2, Alpha);
		break;

/*	case 'u'|KEY_CTRL:
		MeshInst->LoopAnim("Gesture_Taunt02", 1, 0, 1);
		MeshInst->SetBlendParams(1, 1.0f, "Bip01 Spine1");
		MeshInst->LoopAnim("WalkF", 1, 0, 2);
		MeshInst->SetBlendParams(2, 1.0f, "Bip01 R Thigh");
		MeshInst->LoopAnim("AssSmack", 1, 0, 4);
		MeshInst->SetBlendParams(4, 1.0f, "Bip01 L UpperArm");
		break; */
#endif // TEST_ANIMS

	case 'a'|KEY_CTRL:
		AttachAnimSet();
		break;

	case 't'|KEY_CTRL:
		TagMesh(MeshInst);
		break;

	case 'r'|KEY_CTRL:
		{
			EAnimRetargetingMode mode = EAnimRetargetingMode((int)MeshInst->RetargetingModeOverride + 1);
			if (mode >= EAnimRetargetingMode::Count) mode = EAnimRetargetingMode::AnimSet;
			SetRetargetingMode(mode);
		}
		break;

	case 'u'|KEY_CTRL:
		ShowUV = !ShowUV;
		break;

	case 'f':
		FocusCameraOnPoint(MeshInst->GetMeshOrigin());
		IsFollowingMesh = true;
		break;

	default:
		CMeshViewer::ProcessKey(key);
	}

	unguard;
}

void CSkelMeshViewer::SetRetargetingMode(EAnimRetargetingMode NewMode)
{
	CSkelMeshInstance *MeshInst = static_cast<CSkelMeshInstance*>(Inst);
	MeshInst->RetargetingModeOverride = NewMode;
	for (CSkelMeshInstance* mesh : TaggedMeshes)
		mesh->RetargetingModeOverride = NewMode;
}

void CSkelMeshViewer::AttachAnimSet()
{
	guard(CSkelMeshViewer::AttachAnimSet);

	FindUE4Animations();

	CSkelMeshInstance *MeshInst = static_cast<CSkelMeshInstance*>(Inst);

	const CAnimSet *PrevAnim = Anim;
	// find next animation set (code is similar to PAGEDOWN handler)
	int looped = 0;
	int ObjIndex = -1;
	bool found = (PrevAnim == NULL);			// whether previous AnimSet was found; NULL -> any
	while (true)
	{
		ObjIndex++;
		if (ObjIndex >= UObject::GObjObjects.Num())
		{
			ObjIndex = 0;
			looped++;
			if (looped > 1) break;				// no other objects
		}
		const UObject *Obj = UObject::GObjObjects[ObjIndex];
		const CAnimSet *NewAnim = GetAnimSet(Obj);
		if (!NewAnim) continue;

		if (NewAnim == PrevAnim)
		{
			// Check for loop while iterating (found the same object twice)
			if (found) break;
			// 'NewAnim' is the current animation set, skip it - try to find something else
			found = true;
			continue;
		}

		if (found && NewAnim)
		{
			// Passed over current skeleton object
			if (NewAnim->Sequences.Num())
			{
				// found desired animation set
				SetAnim(NewAnim);
				AnimIndex = -1;
				appPrintf("Bound %s'%s' to %s'%s'\n", Object->GetClassName(), Object->Name, Obj->GetClassName(), Obj->Name);
				break;
			}
			else
			{
#if MAX_DEBUG
				appPrintf("Skeleton %s has no animations, continuing search\n", Obj->Name);
#endif
			}
		}
	}

	unguard;
}



// Session cache for animations per skeleton: SkeletonName -> list of CGameFileInfo
struct FSkeletonAnimCacheEntry
{
	FString SkeletonName;
	TArray<const CGameFileInfo*> Files;
};
static TArray<FSkeletonAnimCacheEntry> GSkeletonAnimCache;
static bool GAllGameAnimsIndexed = false;

static void RegisterSkeletonAnimFile(const char* skeletonName, const CGameFileInfo* file)
{
	if (!skeletonName || !skeletonName[0]) return;
	for (int i = 0; i < GSkeletonAnimCache.Num(); i++)
	{
		if (!stricmp(*GSkeletonAnimCache[i].SkeletonName, skeletonName))
		{
			if (file && GSkeletonAnimCache[i].Files.FindItem(file) < 0)
			{
				GSkeletonAnimCache[i].Files.Add(file);
			}
			return;
		}
	}
	int idx = GSkeletonAnimCache.AddDefaulted();
	GSkeletonAnimCache[idx].SkeletonName = skeletonName;
	if (file)
	{
		GSkeletonAnimCache[idx].Files.Add(file);
	}
}

// Case-insensitive test for an exact path segment (bounded by separators).
static bool PathHasSegment(const char* path, const char* segment)
{
	if (!path || !segment || !segment[0]) return false;
	int segLen = strlen(segment);
	const char* p = path;
	while (*p)
	{
		while (*p == '/' || *p == '\\') p++;
		if (!*p) break;
		const char* start = p;
		while (*p && *p != '/' && *p != '\\') p++;
		if (p - start == segLen && !strnicmp(start, segment, segLen)) return true;
	}
	return false;
}

// Extract character root folder and search tokens from skeleton path and skeleton name
static void ExtractCharacterScope(const char* skelFolderPath, const char* lookupSkeletonName,
	char* outCharRootDir, int maxRootDirLen,
	char* outCharName, int maxCharNameLen,
	char* outSkelToken, int maxTokenLen)
{
	outCharRootDir[0] = 0;
	outCharName[0] = 0;
	outSkelToken[0] = 0;

	char pathCopy[1024];
	const char* segments[64];
	int numSegments = 0;

	if (skelFolderPath && skelFolderPath[0])
	{
		appStrncpyz(pathCopy, skelFolderPath, ARRAY_COUNT(pathCopy));
		int pathLen = strlen(pathCopy);
		while (pathLen > 0 && (pathCopy[pathLen - 1] == '/' || pathCopy[pathLen - 1] == '\\'))
			pathCopy[--pathLen] = 0;

		char* cur = pathCopy;
		while (*cur && numSegments < ARRAY_COUNT(segments))
		{
			while (*cur == '/' || *cur == '\\') cur++;
			if (!*cur) break;
			segments[numSegments++] = cur;
			while (*cur && *cur != '/' && *cur != '\\') cur++;
			if (*cur)
			{
				*cur = 0;
				cur++;
			}
		}
	}

	static const char* const s_GenericFolders[] = {
		"model", "models", "mesh", "meshes", "skeletalmesh", "skeleton", "skeletons",
		"anim", "anims", "animation", "animations", "commonanim", "customanim",
		"texture", "textures", "material", "materials", "physics", "physic",
		"role", "roles", "default", "combat", "battle", "nbattle", "show", "skin",
		"world", "data", "curve", "curves", "blueprint", "blueprints", "weapon", "weapons",
		"prop", "props", "actor", "actors", "npc", "npcs", "mob", "mobs", "monster", "monsters",
		"assistant", "common", "shared", "share",
		"femalez", "femalexl", "femalem", "females", "malez", "malexl", "malem", "males"
	};

	auto IsGenericFolder = [](const char* name) -> bool {
		for (int k = 0; k < ARRAY_COUNT(s_GenericFolders); k++)
			if (!stricmp(name, s_GenericFolders[k])) return true;
		return false;
	};

	int charSegIdx = -1;

	// Silver Palace / modern UE5 layout:
	// /Game/ArtRes/CharRes/{Hero|Boss|NPC|Mob}/[Class_X/]<CharacterName>/...
	for (int i = 0; i < numSegments; i++)
	{
		if (stricmp(segments[i], "CharRes")) continue;
		int p = i + 1;
		if (p >= numSegments) break;
		const char* cat = segments[p];
		bool isCategory = (!stricmp(cat, "Hero") || !stricmp(cat, "Boss") || !stricmp(cat, "NPC") ||
			!stricmp(cat, "Mob") || !stricmp(cat, "Monster") || !stricmp(cat, "Character") ||
			!stricmp(cat, "Player") || !stricmp(cat, "Common"));
		if (isCategory) p++;
		// Skip classification/body-type folders such as Class_S, Class_A, FemaleZ.
		if (p < numSegments && !strnicmp(segments[p], "Class", 5)) p++;
		if (p < numSegments && !IsGenericFolder(segments[p]))
			charSegIdx = p;
		break;
	}

	// Generic fallback: walk backwards over generic leaf folders (Role, Meshes,
	// Combat, Default, Show, Materials, Textures, ...) and take the character folder.
	if (charSegIdx < 0)
	{
		for (int i = numSegments - 1; i >= 0; i--)
		{
			const char* seg = segments[i];
			if (IsGenericFolder(seg)) continue;
			// Skip pure numeric / model-code tokens.
			bool allDigits = true;
			for (const char* c = seg; *c; c++) if (*c < '0' || *c > '9') { allDigits = false; break; }
			if (allDigits) continue;
			if (strlen(seg) < 2) continue;
			charSegIdx = i;
			break;
		}
	}

	if (charSegIdx >= 0)
	{
		appStrncpyz(outCharName, segments[charSegIdx], maxCharNameLen);
		outCharRootDir[0] = 0;
		for (int i = 0; i <= charSegIdx; i++)
		{
			int curLen = strlen(outCharRootDir);
			if (curLen + 2 >= maxRootDirLen) break;
			appSprintf(outCharRootDir + curLen, maxRootDirLen - curLen, "/%s", segments[i]);
		}
	}
	else if (numSegments > 0)
	{
		appStrncpyz(outCharName, segments[numSegments - 1], maxCharNameLen);
		appStrncpyz(outCharRootDir, skelFolderPath ? skelFolderPath : "", maxRootDirLen);
	}

	// Extract clean token from skeleton name
	if (lookupSkeletonName && lookupSkeletonName[0])
	{
		char tokenBuf[128];
		appStrncpyz(tokenBuf, lookupSkeletonName, ARRAY_COUNT(tokenBuf));

		// Strip "_Skeleton" or "Skeleton" suffix
		int len = strlen(tokenBuf);
		if (len > 9 && !stricmp(tokenBuf + len - 9, "_Skeleton"))
			tokenBuf[len - 9] = 0;
		else if (len > 8 && !stricmp(tokenBuf + len - 8, "Skeleton"))
			tokenBuf[len - 8] = 0;

		// Strip "Md10011", "Md00411", etc. suffix
		char* mdPtr = const_cast<char*>(appStristr(tokenBuf, "Md"));
		if (mdPtr && mdPtr != tokenBuf)
		{
			bool allDigits = true;
			for (char* d = mdPtr + 2; *d; d++)
			{
				if (*d < '0' || *d > '9') { allDigits = false; break; }
			}
			if (allDigits) *mdPtr = 0;
		}

		// Strip common prefixes
		const char* tokenStart = tokenBuf;
		if (!strnicmp(tokenStart, "R1T1", 4) || !strnicmp(tokenStart, "R1T2", 4) ||
		    !strnicmp(tokenStart, "R2T1", 4) || !strnicmp(tokenStart, "R2T2", 4))
		{
			tokenStart += 4;
		}
		else if (!strnicmp(tokenStart, "Seq_", 4))
		{
			tokenStart += 4;
		}
		else if (!strnicmp(tokenStart, "BP_", 3) || !strnicmp(tokenStart, "SK_", 3))
		{
			tokenStart += 3;
		}
		else if ((!strnicmp(tokenStart, "MB", 2) || !strnicmp(tokenStart, "ME", 2)) && tokenStart[2] >= '0' && tokenStart[2] <= '9')
		{
			tokenStart += 2;
			while (*tokenStart >= '0' && *tokenStart <= '9') tokenStart++;
		}
		else if (!strnicmp(tokenStart, "EF", 2))
		{
			tokenStart += 2;
		}

		if (strlen(tokenStart) >= 3)
		{
			appStrncpyz(outSkelToken, tokenStart, maxTokenLen);
		}
	}

	// Fallback token to charName if token couldn't be extracted from skeleton
	if (!outSkelToken[0] && outCharName[0])
	{
		appStrncpyz(outSkelToken, outCharName, maxTokenLen);
	}
}

// Find animations for currently selected skeleton
void CSkelMeshViewer::FindUE4Animations()
{
#if UNREAL4
	guard(CSkelMeshViewer::FindUE4Animations);

	if (!bIsUE4Mesh)
		return;

	if (!Skeleton)
	{
		appPrintf("No Skeleton object attached to the mesh, doing nothing\n");
		return;
	}

	// If animations for this skeleton are already converted and attached, don't rescan
	if (Skeleton->ConvertedAnim && Skeleton->ConvertedAnim->Sequences.Num() > 0)
	{
		return;
	}

	const char* lookupSkeletonName = Skeleton->Name;
	const CGameFileInfo* skelFileInfo = Skeleton->Package ? Skeleton->Package->FileInfo : NULL;
	int skelFolderIndex = skelFileInfo ? skelFileInfo->FolderIndex : -1;
	const FString* skelFolderPathPtr = skelFileInfo ? &skelFileInfo->GetPath() : NULL;
	const char* skelFolderPath = skelFolderPathPtr ? **skelFolderPathPtr : "";
	int skelFolderLen = strlen(skelFolderPath);

	// Extract robust character root scope and tokens
	char charRootDir[512];
	char charName[128];
	char skelToken[128];
	ExtractCharacterScope(skelFolderPath, lookupSkeletonName,
		charRootDir, ARRAY_COUNT(charRootDir),
		charName, ARRAY_COUNT(charName),
		skelToken, ARRAY_COUNT(skelToken));

	int charRootDirLen = strlen(charRootDir);
	int charNameLen = strlen(charName);
	int skelTokenLen = strlen(skelToken);

	// Variant folder directly under the character root (e.g. Mob/WaxMaskMan/WaxMaskMale).
	char charAlias[128] = "";
	if (charRootDirLen > 0 && !strnicmp(skelFolderPath, charRootDir, charRootDirLen))
	{
		const char* p = skelFolderPath + charRootDirLen;
		if (*p == '/' || *p == '\\') p++;
		const char* end = p;
		while (*end && *end != '/' && *end != '\\') end++;
		int len = (int)(end - p);
		if (len > 1 && len < ARRAY_COUNT(charAlias))
		{
			char sub[128];
			memcpy(sub, p, len);
			sub[len] = 0;
			static const char* const s_GenericSub[] = {
				"Default", "Show", "Role", "Meshes", "Mesh", "Weapon", "Weapons",
				"Materials", "Textures", "Combat", "Skin", "World", "Assistant"
			};
			bool generic = false;
			for (int k = 0; k < ARRAY_COUNT(s_GenericSub); k++)
				if (!stricmp(sub, s_GenericSub[k])) { generic = true; break; }
			if (!generic) appStrncpyz(charAlias, sub, ARRAY_COUNT(charAlias));
		}
	}

	// Short core token: "AshleyDefault_C_Body01" -> "Ashley", "WaxMaskMan01" -> "WaxMaskMan".
	char charCore[128] = "";
	if (skelTokenLen >= 2)
	{
		appStrncpyz(charCore, skelToken, ARRAY_COUNT(charCore));
		char* us = strchr(charCore, '_');
		if (us) *us = 0;
		int clen = strlen(charCore);
		if (clen > 7 && !stricmp(charCore + clen - 7, "Default")) charCore[clen - 7] = 0;
		else if (clen > 4 && !stricmp(charCore + clen - 4, "Boss")) charCore[clen - 4] = 0;
		clen = strlen(charCore);
		while (clen > 0 && charCore[clen - 1] >= '0' && charCore[clen - 1] <= '9') charCore[--clen] = 0;
		if (strlen(charCore) < 2) charCore[0] = 0;
	}

	bool useCharNameMatch = (charNameLen >= 3);
	bool useTokenMatch = (skelTokenLen >= 3 && stricmp(skelToken, charName) != 0);

	UIProgressDialog progress;
	progress.Show("Finding animations");

	TArray<UnPackage*> packagesToLoad;
	packagesToLoad.Empty(512);

	bool bCacheHit = false;

	// Check if we already scanned and cached animation files for this skeleton in this session
	for (int c = 0; c < GSkeletonAnimCache.Num(); c++)
	{
		if (!stricmp(*GSkeletonAnimCache[c].SkeletonName, lookupSkeletonName))
		{
			bCacheHit = true;
			const TArray<const CGameFileInfo*>& cachedFiles = GSkeletonAnimCache[c].Files;
			for (int i = 0; i < cachedFiles.Num(); i++)
			{
				const CGameFileInfo* file = cachedFiles[i];
				if (!file) continue;
				UnPackage* package = file->Package;
				if (!package)
				{
					package = UnPackage::LoadPackage(file, /*silent=*/true);
					if (!package) continue;
				}
				packagesToLoad.Add(package);
				package->CloseReader();
			}
			break;
		}
	}

	if (!bCacheHit)
	{
		// Pre-compute excluded folders to filter out UI, Audio, Video, Level/Map, FX, Config, Materials, etc.
		int numFolders = appGetGameFolderCount();
		TArray<bool> folderExcluded;
		folderExcluded.AddZeroed(numFolders);

		static const char* const s_ExcludedFolderKeywords[] = {
			"/ui/",
			"/audio/",
			"/sound/",
			"/sounds/",
			"/wwise/",
			"/akaudio/",
			"/movies/",
			"/movie/",
			"/video/",
			"/scene/",
			"/scenes/",
			"/levels/",
			"/maps/",
			"/world/",
			"/landscape/",
			"/foliage/",
			"/effect/",
			"/effects/",
			"/particle/",
			"/particles/",
			"/niagara/",
			"/config/",
			"/configdb/",
			"/engine/",
			"/materials/",
			"/material/",
			"/shaders/",
			"/font/",
			"/fonts/",
			"/localization/",
			"/localize/",
			"/l10n/",
			"/widget/",
			"/wbp/",
			"/umg/",
			"/table/",
			"/tables/",
			"/datatable/",
			"/datatables/"
		};

		for (int f = 0; f < numFolders; f++)
		{
			if (f == skelFolderIndex)
			{
				folderExcluded[f] = false;
				continue;
			}

			const FString& folderPath = CGameFileInfo::GetPathByIndex(f);
			// Never exclude folders which belong to the selected character's scope
			// (e.g. /Game/ArtRes/AnimRes/Hero/Ashley/Skin/World contains valid animations
			// even though "/world/" is normally an environment keyword).
			if (charRootDirLen > 0 && !strnicmp(*folderPath, charRootDir, charRootDirLen) ||
				(charName[0] && PathHasSegment(*folderPath, charName)) ||
				(charAlias[0] && PathHasSegment(*folderPath, charAlias)) ||
				(charCore[0] && PathHasSegment(*folderPath, charCore)))
			{
				folderExcluded[f] = false;
				continue;
			}

			char wrappedPath[1024];
			appSprintf(ARRAY_ARG(wrappedPath), "/%s/", *folderPath);

			for (int k = 0; k < ARRAY_COUNT(s_ExcludedFolderKeywords); k++)
			{
				if (appStristr(wrappedPath, s_ExcludedFolderKeywords[k]))
				{
					folderExcluded[f] = true;
					break;
				}
			}
		}

		// Collect candidate packages, partitioning into Tier 1 (targeted character folder) and Tier 2 (other game folders)
		struct CandidateContext
		{
			const TArray<bool>* folderExcluded;
			int skelFolderIndex;
			const char* skelFolderPath;
			int skelFolderLen;
			const char* charRootDir;
			int charRootDirLen;
			const char* charName;
			const char* charAlias;
			const char* charCore;
			bool useCharNameMatch;
			const char* skelToken;
			bool useTokenMatch;
			const char* lookupSkeletonName;
			TArray<const CGameFileInfo*> priorityCandidates;
			TArray<const CGameFileInfo*> looseCharCandidates;
			TArray<const CGameFileInfo*> otherCandidates;
		};

		CandidateContext ctx;
		ctx.folderExcluded = &folderExcluded;
		ctx.skelFolderIndex = skelFolderIndex;
		ctx.skelFolderPath = skelFolderPath;
		ctx.skelFolderLen = skelFolderLen;
		ctx.charRootDir = charRootDir;
		ctx.charRootDirLen = charRootDirLen;
		ctx.charName = charName;
		ctx.charAlias = charAlias;
		ctx.charCore = charCore;
		ctx.useCharNameMatch = useCharNameMatch;
		ctx.skelToken = skelToken;
		ctx.useTokenMatch = useTokenMatch;
		ctx.lookupSkeletonName = lookupSkeletonName;
		ctx.priorityCandidates.Empty(1024);
		ctx.looseCharCandidates.Empty(1024);
		ctx.otherCandidates.Empty(4096);

		appEnumGameFiles<CandidateContext>(
			[](const CGameFileInfo* file, CandidateContext& param) -> bool
			{
				if (!file->IsPackage())
					return true;

				if (file->FolderIndex < param.folderExcluded->Num() && (*param.folderExcluded)[file->FolderIndex])
					return true;

				if (file->IsPackageScanned && file->NumAnimations == 0)
					return true;

				static const char* const s_ExcludedPrefixes[] = {
					"MI_",
					"MIC_",
					"MF_",
					"MPC_",
					"SM_",
					"DM_",
					"WBP_",
					"WB_",
					"DT_",
					"DA_",
					"Curve_",
					"FloatCurve_",
					"NS_",
					"FX_",
					"BP_FX_"
				};

				const char* cleanName = file->GetCleanFilename();
				for (int p = 0; p < ARRAY_COUNT(s_ExcludedPrefixes); p++)
				{
					int len = strlen(s_ExcludedPrefixes[p]);
					if (!strnicmp(cleanName, s_ExcludedPrefixes[p], len))
						return true;
				}

				const FString& folderPathStr = CGameFileInfo::GetPathByIndex(file->FolderIndex);
				const char* folderPath = *folderPathStr;

				bool isPriority = false;
				if (file->FolderIndex == param.skelFolderIndex || (param.skelFolderLen > 0 && !strnicmp(folderPath, param.skelFolderPath, param.skelFolderLen)))
				{
					isPriority = true;
				}
				// 1. Subfolder of the detected character root directory
				if (!isPriority && param.charRootDirLen > 0 && !strnicmp(folderPath, param.charRootDir, param.charRootDirLen))
				{
					char nextChar = folderPath[param.charRootDirLen];
					if (nextChar == '/' || nextChar == '\\' || nextChar == 0)
						isPriority = true;
				}
				// 2. Exact character path segment (e.g. /AnimRes/Hero/Ashley/...).
				// Do not substring match: AshleyNPC / BossAshley / AshleyWorld are different characters.
				if (!isPriority && param.charName[0] && PathHasSegment(folderPath, param.charName))
					isPriority = true;
				if (!isPriority && param.charAlias[0] && PathHasSegment(folderPath, param.charAlias))
					isPriority = true;
				if (!isPriority && param.charCore[0] && PathHasSegment(folderPath, param.charCore))
					isPriority = true;
				if (!isPriority && param.skelToken[0] && PathHasSegment(folderPath, param.skelToken))
					isPriority = true;
				if (!isPriority && param.useCharNameMatch && appStristr(cleanName, param.lookupSkeletonName))
					isPriority = true;

				// Animation assets live in animation folders or use AN_/Anim_* names.
				bool isAnimHint = (appStristr(folderPath, "/Anim") != NULL ||
					appStristr(folderPath, "Sequence") != NULL ||
					!strnicmp(cleanName, "AN_", 3) ||
					!strnicmp(cleanName, "Anim_", 5) ||
					!strnicmp(cleanName, "Animation", 9));

				if (isAnimHint && isPriority)
				{
					param.priorityCandidates.Add(file);
				}
				else if (isPriority)
				{
					param.looseCharCandidates.Add(file);
				}
				else if (isAnimHint)
				{
					param.otherCandidates.Add(file);
				}
				return true;
			}, ctx);

		auto ScanCandidateList = [&](const TArray<const CGameFileInfo*>& fileList, const char* desc) -> bool
		{
			progress.SetDescription(desc);
			for (int i = 0; i < fileList.Num(); i++)
			{
				const CGameFileInfo* file = fileList[i];

				if (!progress.Progress(file->GetCleanFilename(), i, fileList.Num()))
				{
					appPrintf("Cancelled by user\n");
					return false;
				}

				if (file->IsPackageScanned && file->NumAnimations == 0)
					continue;

				UnPackage* package = file->Package;
				bool wasLoaded = (package != NULL);

				if (!package)
				{
					package = UnPackage::LoadPackage(file, /*silent=*/true);
					if (!package) continue;
				}

				// Find which skeleton this animation package imports
				const char* importedSkelName = NULL;
				for (int importIndex = 0; importIndex < package->Summary.ImportCount; importIndex++)
				{
					FObjectImport& imp = package->GetImport(importIndex);
					if (!stricmp(*imp.ClassName, "Skeleton"))
					{
						importedSkelName = *imp.ObjectName;
						break;
					}
				}

				if (importedSkelName)
				{
					// Register into global skeleton anim cache
					RegisterSkeletonAnimFile(importedSkelName, file);
				}

				// Check if this package belongs to our requested skeleton
				bool skeletonMatch = false;
				if (importedSkelName && !stricmp(importedSkelName, lookupSkeletonName))
				{
					skeletonMatch = true;
				}
				else if (package->ContainsName(lookupSkeletonName, /*bIgnoreCase=*/true))
				{
					for (int importIndex = 0; importIndex < package->Summary.ImportCount; importIndex++)
					{
						FObjectImport& imp = package->GetImport(importIndex);
						if (!stricmp(*imp.ClassName, "Skeleton") && !stricmp(*imp.ObjectName, lookupSkeletonName))
						{
							skeletonMatch = true;
							break;
						}
					}
				}

				if (!skeletonMatch)
				{
					if (!wasLoaded)
					{
						UnPackage::UnloadPackage(package);
					}
					continue;
				}

				// Verify that package actually exports an animation sequence
				bool hasAnimExport = false;
				for (int expIdx = 0; expIdx < package->Summary.ExportCount; expIdx++)
				{
					const char* ObjectClass = package->GetClassNameFor(package->GetExport(expIdx));
					if (!stricmp(ObjectClass, "AnimSequence") || !stricmp(ObjectClass, "AnimSequence4") || !stricmp(ObjectClass, "Animation"))
					{
						hasAnimExport = true;
						break;
					}
				}

				if (!hasAnimExport)
				{
					const_cast<CGameFileInfo*>(file)->IsPackageScanned = true;
					const_cast<CGameFileInfo*>(file)->NumAnimations = 0;
					if (!wasLoaded)
					{
						UnPackage::UnloadPackage(package);
					}
					continue;
				}

				// Matched! Add to load queue and close reader handle
				packagesToLoad.Add(package);
				package->CloseReader();

				const_cast<CGameFileInfo*>(file)->IsPackageScanned = true;
				const_cast<CGameFileInfo*>(file)->NumAnimations = 1;
			}
			return true;
		};

		int scanStartMs = appMilliseconds();
		int priorityCount = ctx.priorityCandidates.Num();
		int otherCount = ctx.otherCandidates.Num();
		appPrintf("Animation scan scope: skel='%s' char='%s' root='%s' token='%s' alias='%s' core='%s' priority=%d loose=%d other=%d\n",
			lookupSkeletonName, charName, charRootDir, skelToken, charAlias, charCore,
			priorityCount, ctx.looseCharCandidates.Num(), otherCount);

		// Stage 1: strict character animation folders/files (e.g. /AnimRes/Hero/Ashley).
		if (ctx.priorityCandidates.Num() > 0)
		{
			if (!ScanCandidateList(ctx.priorityCandidates, "Scanning character animations"))
				return;
		}

		// Stage 1b: character folder files without an animation-like path/name.
		// This keeps non-standard package naming working without slowing the fast path.
		if (packagesToLoad.Num() == 0 && ctx.looseCharCandidates.Num() > 0)
		{
			if (!ScanCandidateList(ctx.looseCharCandidates, "Scanning character assets"))
				return;
		}

		// Stage 2: fallback to other animation packages in the game only if the character
		// scope produced nothing, and only once per process.
		if (packagesToLoad.Num() == 0 && !GAllGameAnimsIndexed && ctx.otherCandidates.Num() > 0)
		{
			if (!ScanCandidateList(ctx.otherCandidates, "Scanning animations"))
				return;
			GAllGameAnimsIndexed = true;
		}

		if (packagesToLoad.Num() > 0)
		{
			appPrintf("Animation scan for %s: %d priority, %d other candidates; matched %d package(s) in %d ms\n",
				lookupSkeletonName, priorityCount, otherCount, packagesToLoad.Num(), appMilliseconds() - scanStartMs);
		}

		// Ensure entry exists in GSkeletonAnimCache for lookupSkeletonName (even if 0 found) so we never rescan
		RegisterSkeletonAnimFile(lookupSkeletonName, NULL);
		for (int i = 0; i < packagesToLoad.Num(); i++)
		{
			if (packagesToLoad[i]->FileInfo)
				RegisterSkeletonAnimFile(lookupSkeletonName, packagesToLoad[i]->FileInfo);
		}
	}

	if (packagesToLoad.Num() == 0)
	{
		appPrintf("No animations found for skeleton %s\n", lookupSkeletonName);
		return;
	}

	// Sort packages by name for easier navigation after loading
	packagesToLoad.Sort([](UnPackage* const& a, UnPackage* const& b) -> int
		{
			return stricmp(a->Name, b->Name);
		});

	// Load queued packages. PostLoad registers lightweight placeholders; actual
	// track decoding is deferred until an animation is selected/played/exported.
	progress.SetDescription("Loading animations");
	int loadStartMs = appMilliseconds();
	extern bool GDeferAnimConversion;
	GDeferAnimConversion = true;
	for (int i = 0; i < packagesToLoad.Num(); i++)
	{
		guard(Load);
		UnPackage* package = packagesToLoad[i];
		const char* cleanName = package->FileInfo ? package->FileInfo->GetCleanFilename() : *package->GetFilename();
		if (!progress.Progress(cleanName, i, packagesToLoad.Num()))
			break;
		LoadWholePackage(package);
		package->CloseReader();
		unguardf("%d/%d", i, packagesToLoad.Num());
	}
	GDeferAnimConversion = false;
	appPrintf("Loaded %d animation package(s) in %d ms, %d sequence(s) (lazy conversion)\n",
		packagesToLoad.Num(), appMilliseconds() - loadStartMs,
		Skeleton->ConvertedAnim ? Skeleton->ConvertedAnim->Sequences.Num() : 0);

	unguard;
#endif // UNREAL4
}


void CSkelMeshViewer::ProcessKeyUp(unsigned key)
{
	CSkelMeshInstance *MeshInst = static_cast<CSkelMeshInstance*>(Inst);
	switch (key)
	{
	case 'f':
		FocusCameraOnPoint(MeshInst->GetMeshOrigin());
		IsFollowingMesh = false;
		break;
	default:
		CMeshViewer::ProcessKeyUp(key);
	}
}


void CSkelMeshViewer::SelectAnim(int index)
{
	guard(CSkelMeshViewer::SelectAnim);
	CSkelMeshInstance *MeshInst = static_cast<CSkelMeshInstance*>(Inst);
	if (!MeshInst) return;
	int NumAnims = MeshInst->GetAnimCount();
	if (index < -1 || index >= NumAnims) return;
	AnimIndex = index;
	const char* AnimName = MeshInst->GetAnimName(AnimIndex);
	MeshInst->TweenAnim(AnimName, 0.25f);
	for (CSkelMeshInstance* mesh : TaggedMeshes)
		mesh->TweenAnim(AnimName, 0.25f);
	unguard;
}

void CSkelMeshViewer::PlayCurrentAnim(bool bLoop, float speed)
{
	guard(CSkelMeshViewer::PlayCurrentAnim);
	CSkelMeshInstance *MeshInst = static_cast<CSkelMeshInstance*>(Inst);
	if (!MeshInst || AnimIndex < 0) return;
	const char* AnimName = MeshInst->GetAnimName(AnimIndex);
	if (!AnimName) return;
	if (bLoop)
	{
		MeshInst->LoopAnim(AnimName, speed);
	}
	else
	{
		MeshInst->PlayAnim(AnimName, speed);
	}

	for (CSkelMeshInstance* mesh : TaggedMeshes)
	{
		if (mesh == MeshInst) continue;

		FMeshAttachment* att = FRelevantModelDetector::GetAttachment(mesh);
		if (att && att->bAttached && att->bSyncAnim)
		{
			const char* matched = FRelevantModelDetector::FindMatchingAnim(AnimName, mesh);
			if (matched)
			{
				att->MatchedAnim = matched;
				if (bLoop) mesh->LoopAnim(matched, speed);
				else mesh->PlayAnim(matched, speed);
				continue;
			}
		}

		if (bLoop) mesh->LoopAnim(AnimName, speed);
		else mesh->PlayAnim(AnimName, speed);
	}
	unguard;
}

void CSkelMeshViewer::SetAnimSpeed(float speed)
{
	guard(CSkelMeshViewer::SetAnimSpeed);
	CSkelMeshInstance *MeshInst = static_cast<CSkelMeshInstance*>(Inst);
	if (!MeshInst) return;
	MeshInst->SetAnimRate(speed);
	for (CSkelMeshInstance* mesh : TaggedMeshes)
		mesh->SetAnimRate(speed);
	unguard;
}

void CSkelMeshViewer::PauseCurrentAnim()
{
	guard(CSkelMeshViewer::PauseCurrentAnim);
	CSkelMeshInstance *MeshInst = static_cast<CSkelMeshInstance*>(Inst);
	if (!MeshInst) return;
	float Frame = MeshInst->GetAnimFrame(0);
	MeshInst->FreezeAnimAt(Frame);

	float charNumFrames = 1.0f;
	const CAnimSequence* charSeq = MeshInst->GetAnim(0);
	if (charSeq) charNumFrames = charSeq->NumFrames;

	for (CSkelMeshInstance* mesh : TaggedMeshes)
	{
		if (mesh == MeshInst) continue;

		FMeshAttachment* att = FRelevantModelDetector::GetAttachment(mesh);
		if (att && att->bAttached && att->bSyncAnim)
		{
			const CAnimSequence* wSeq = mesh->GetAnim(0);
			if (wSeq && wSeq->NumFrames > 1 && charNumFrames > 1.0f)
			{
				float progress = Frame / (charNumFrames - 1.0f);
				float wFrame = progress * (float)(wSeq->NumFrames - 1);
				mesh->FreezeAnimAt(wFrame);
				continue;
			}
		}

		mesh->FreezeAnimAt(Frame);
	}
	unguard;
}

void CSkelMeshViewer::TogglePlayPause(bool bLoop, float speed)
{
	guard(CSkelMeshViewer::TogglePlayPause);
	if (IsAnimPlaying())
		PauseCurrentAnim();
	else
		PlayCurrentAnim(bLoop, speed);
	unguard;
}

bool CSkelMeshViewer::IsAnimPlaying() const
{
	CSkelMeshInstance *MeshInst = static_cast<CSkelMeshInstance*>(Inst);
	if (!MeshInst) return false;
	return MeshInst->GetAnimRate(0) != 0.0f;
}

void CSkelMeshViewer::SetAnimFrame(float Frame)
{
	guard(CSkelMeshViewer::SetAnimFrame);
	CSkelMeshInstance *MeshInst = static_cast<CSkelMeshInstance*>(Inst);
	if (!MeshInst) return;
	MeshInst->FreezeAnimAt(Frame);

	float charNumFrames = 1.0f;
	const CAnimSequence* charSeq = MeshInst->GetAnim(0);
	if (charSeq) charNumFrames = charSeq->NumFrames;

	for (CSkelMeshInstance* mesh : TaggedMeshes)
	{
		if (mesh == MeshInst) continue;

		FMeshAttachment* att = FRelevantModelDetector::GetAttachment(mesh);
		if (att && att->bAttached && att->bSyncAnim)
		{
			const CAnimSequence* wSeq = mesh->GetAnim(0);
			if (wSeq && wSeq->NumFrames > 1 && charNumFrames > 1.0f)
			{
				float progress = Frame / (charNumFrames - 1.0f);
				float wFrame = progress * (float)(wSeq->NumFrames - 1);
				mesh->FreezeAnimAt(wFrame);
				continue;
			}
		}

		mesh->FreezeAnimAt(Frame);
	}
	unguard;
}

void CSkelMeshViewer::ExportAnimation(int index)
{
	guard(CSkelMeshViewer::ExportAnimation);
	if (!Anim || index < 0 || index >= Anim->Sequences.Num()) return;

	EnsureCAnimSequenceConverted(Anim->Sequences[index]);
	ExportSingleAnimation(Anim, index);
	unguard;
}


#endif // RENDERING
