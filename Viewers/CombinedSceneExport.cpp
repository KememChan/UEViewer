#include "Core.h"
#include "UnCore.h"

#if RENDERING

#include "UnObject.h"
#include "ObjectViewer.h"
#include "Mesh/SkeletalMesh.h"
#include "Mesh/StaticMesh.h"
#include "MeshInstance/MeshInstance.h"
#include "UmodelTool/UmodelApp.h"
#include "RelevantModelFinder.h"
#include "../Exporters/ExportCombined.h"

#include "CombinedSceneExport.h"

FCombinedExportScene::FCombinedExportScene()
:	Kind(NONE)
,	SkelMesh(NULL)
,	StatMesh(NULL)
,	PartCount(0)
{
}

FCombinedExportScene::~FCombinedExportScene()
{
	delete SkelMesh;
	delete StatMesh;
}

static bool IsSeenSkeletalMesh(const TArray<const CSkeletalMesh*>& Seen, const CSkeletalMesh* Mesh)
{
	for (int i = 0; i < Seen.Num(); i++)
	{
		if (Seen[i] == Mesh) return true;
	}
	return false;
}

static bool IsSeenStaticMesh(const TArray<const CStaticMesh*>& Seen, const CStaticMesh* Mesh)
{
	for (int i = 0; i < Seen.Num(); i++)
	{
		if (Seen[i] == Mesh) return true;
	}
	return false;
}

static void BuildCombinedAttachment(const FMeshAttachment* Attachment, FCombinedAttachment& Out)
{
	if (!Attachment)
	{
		Out.bAttached = false;
		return;
	}
	Out.bAttached = Attachment->bAttached;
	Out.SocketOrBoneName = Attachment->SocketOrBoneName;
	Out.SocketIndex = Attachment->SocketIndex;
	Out.BoneIndex = Attachment->BoneIndex;
	Out.OffsetPos = Attachment->OffsetPos;
	Out.OffsetRot = Attachment->OffsetRot;
}

static void ResetCombinedScene(FCombinedExportScene& Out)
{
	delete Out.SkelMesh;
	delete Out.StatMesh;
	Out.SkelMesh = NULL;
	Out.StatMesh = NULL;
	Out.Kind = FCombinedExportScene::NONE;
	Out.PartCount = 0;
}

bool BuildCombinedExportScene(CObjectViewer* Viewer, bool bExportLods, FCombinedExportScene& Out)
{
	ResetCombinedScene(Out);
	Out.Error = "";
	if (!Viewer || !Viewer->Object)
	{
		return false;
	}

	UObject* Obj = const_cast<UObject*>(Viewer->Object);
	CSkeletalMesh* BaseSkel = CUmodelApp::GetSkelMeshFromObject(Obj);
	CStaticMesh* BaseStat = CUmodelApp::GetStatMeshFromObject(Obj);
	if (!BaseSkel && !BaseStat)
	{
		return false;
	}

	if (BaseSkel)
	{
		TArray<FCombinedScenePart> Parts;
		TArray<const CSkeletalMesh*> SeenSkel;
		TArray<const CStaticMesh*> SeenStat;
		SeenSkel.Add(BaseSkel);

		// Appended skeletal models first (matches the viewer scene list order),
		// then appended static models.
		for (int i = 0; i < CSkelMeshViewer::TaggedMeshes.Num(); i++)
		{
			CSkelMeshInstance* Inst = CSkelMeshViewer::TaggedMeshes[i];
			if (!Inst || !Inst->pMesh) continue;
			const CSkeletalMesh* Mesh = Inst->pMesh;
			if (Mesh == BaseSkel || (Mesh->OriginalMesh && Mesh->OriginalMesh == Obj)) continue;
			if (IsSeenSkeletalMesh(SeenSkel, Mesh)) continue;
			SeenSkel.Add(Mesh);

			const FMeshAttachment* Att = FRelevantModelDetector::GetAttachment(Inst);
			FCombinedAttachment CA;
			BuildCombinedAttachment(Att, CA);
			FRestAttachmentResult R = ComputeRestAttachment(*BaseSkel, CA);
			if (CA.bAttached && !R.bResolved)
			{
				appPrintf("WARNING: combined export: unresolved attachment '%s'; placing skeletal part at origin\n", CA.SocketOrBoneName ? CA.SocketOrBoneName : "");
			}

			FCombinedScenePart Part;
			Part.Skel = Mesh;
			if (R.bResolved && R.bIdentity)
			{
				Part.bRigidBind = false;
				Part.Transform = identCoords;
			}
			else
			{
				Part.bRigidBind = true;
				Part.RigidBoneIndex = R.bResolved ? R.TargetBone : 0;
				Part.Transform = R.bResolved ? R.Transform : identCoords;
			}
			Parts.Add(Part);
		}

		for (int i = 0; i < CMeshViewer::TaggedStaticMeshes.Num(); i++)
		{
			CStatMeshInstance* Inst = CMeshViewer::TaggedStaticMeshes[i];
			if (!Inst) continue;
			const CStaticMesh* Mesh = Inst->GetMesh();
			if (!Mesh) continue;
			if (Mesh == BaseStat || (Mesh->OriginalMesh && Mesh->OriginalMesh == Obj)) continue;
			if (IsSeenStaticMesh(SeenStat, Mesh)) continue;
			SeenStat.Add(Mesh);

			const FMeshAttachment* Att = FRelevantModelDetector::GetAttachment(Inst);
			FCombinedAttachment CA;
			BuildCombinedAttachment(Att, CA);
			FRestAttachmentResult R = ComputeRestAttachment(*BaseSkel, CA);
			if (CA.bAttached && !R.bResolved)
			{
				appPrintf("WARNING: combined export: unresolved attachment '%s'; placing static part at origin\n", CA.SocketOrBoneName ? CA.SocketOrBoneName : "");
			}

			FCombinedScenePart Part;
			Part.Stat = Mesh;
			Part.bRigidBind = true;
			Part.RigidBoneIndex = R.bResolved ? R.TargetBone : 0;
			Part.Transform = R.bResolved ? R.Transform : identCoords;
			Parts.Add(Part);
		}

		if (Parts.Num() == 0)
		{
			return false;
		}

		Out.SkelMesh = new CSkeletalMesh(BaseSkel->OriginalMesh);
		Out.Kind = FCombinedExportScene::SKELETAL;
		if (!BuildCombinedSkeletalMesh(*BaseSkel, Parts, bExportLods, *Out.SkelMesh, &Out.Error))
		{
			ResetCombinedScene(Out);
			return false;
		}
		Out.PartCount = Parts.Num();
		return true;
	}

	// Static base: appended models are merged at rest into a static mesh.
	TArray<FCombinedScenePart> Parts;
	TArray<const CSkeletalMesh*> SeenSkel;
	TArray<const CStaticMesh*> SeenStat;
	SeenStat.Add(BaseStat);
	for (int i = 0; i < CSkelMeshViewer::TaggedMeshes.Num(); i++)
	{
		CSkelMeshInstance* Inst = CSkelMeshViewer::TaggedMeshes[i];
		if (!Inst || !Inst->pMesh) continue;
		const CSkeletalMesh* Mesh = Inst->pMesh;
		if (Mesh->OriginalMesh && Mesh->OriginalMesh == Obj) continue;
		if (IsSeenSkeletalMesh(SeenSkel, Mesh)) continue;
		SeenSkel.Add(Mesh);
		FCombinedScenePart Part;
		Part.Skel = Mesh;
		Part.bRigidBind = false;
		Part.Transform = identCoords;
		Parts.Add(Part);
	}
	for (int i = 0; i < CMeshViewer::TaggedStaticMeshes.Num(); i++)
	{
		CStatMeshInstance* Inst = CMeshViewer::TaggedStaticMeshes[i];
		if (!Inst) continue;
		const CStaticMesh* Mesh = Inst->GetMesh();
		if (!Mesh) continue;
		if (Mesh == BaseStat || (Mesh->OriginalMesh && Mesh->OriginalMesh == Obj)) continue;
		if (IsSeenStaticMesh(SeenStat, Mesh)) continue;
		SeenStat.Add(Mesh);
		FCombinedScenePart Part;
		Part.Stat = Mesh;
		Part.bRigidBind = false;
		Part.Transform = identCoords;
		Parts.Add(Part);
	}
	if (Parts.Num() == 0)
	{
		return false;
	}

	Out.StatMesh = new CStaticMesh(BaseStat->OriginalMesh);
	Out.Kind = FCombinedExportScene::STATIC;
	if (!BuildCombinedStaticMesh(*BaseStat, Parts, bExportLods, *Out.StatMesh, &Out.Error))
	{
		ResetCombinedScene(Out);
		return false;
	}
	Out.PartCount = Parts.Num();
	return true;
}

#endif // RENDERING
