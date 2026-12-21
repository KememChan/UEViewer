#ifndef __EXPORT_COMBINED_H__
#define __EXPORT_COMBINED_H__

#include "Core.h"
#include "Math3D.h"

class CSkeletalMesh;
class CStaticMesh;
class UUnrealMaterial;
class CAnimSet;

// A source mesh to append to the base mesh during an export. The pointer pair
// identifies the source; renderer-side code builds these descriptors and the
// pure merge builder turns them into one canonical mesh.
struct FCombinedScenePart
{
	const CSkeletalMesh* Skel;
	const CStaticMesh* Stat;
	bool bRigidBind;
	int RigidBoneIndex;
	CCoords Transform;

	FCombinedScenePart();
};

// Attachment description supplied by the viewer layer, without depending on
// rendering-only headers.
struct FCombinedAttachment
{
	bool bAttached;
	const char* SocketOrBoneName;
	int SocketIndex;
	int BoneIndex;
	CVec3 OffsetPos;
	CVec3 OffsetRot;

	FCombinedAttachment();
};

// Result of resolving an attachment against the parent's rest skeleton.
struct FRestAttachmentResult
{
	bool bResolved;
	bool bIdentity;
	int TargetBone;
	CCoords Transform;

	FRestAttachmentResult();
};

// Compute model-space rest coordinates for every bone in Mesh.
void ComputeRestBoneCoords(const CSkeletalMesh& Mesh, TArray<CCoords>& OutCoords);

// Resolve Att against ParentMesh's rest skeleton, applying attachment offsets
// with the same composition order as the viewer renderer.
FRestAttachmentResult ComputeRestAttachment(const CSkeletalMesh& ParentMesh, const FCombinedAttachment& Att);

// Build a single skeletal mesh from Base plus Extras. Out must be constructed
// fresh by the caller (for example CSkeletalMesh Out(Base.OriginalMesh)).
// Returns false and sets *OutError when building fails.
bool BuildCombinedSkeletalMesh(const CSkeletalMesh& Base, const TArray<FCombinedScenePart>& Extras, bool bExportLods, CSkeletalMesh& Out, FString* OutError = NULL);

// Build a single static mesh from Base plus Extras. Out must be constructed
// fresh by the caller (for example CStaticMesh Out(Base.OriginalMesh)).
bool BuildCombinedStaticMesh(const CStaticMesh& Base, const TArray<FCombinedScenePart>& Extras, bool bExportLods, CStaticMesh& Out, FString* OutError = NULL);

#endif // __EXPORT_COMBINED_H__
