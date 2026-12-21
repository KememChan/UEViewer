#ifndef __COMBINED_SCENE_EXPORT_H__
#define __COMBINED_SCENE_EXPORT_H__

#if RENDERING

#include "Core.h"

class CObjectViewer;
class CSkeletalMesh;
class CStaticMesh;

// Owns a temporary combined mesh built from the current viewer scene. The
// export functions use it after checking BuildCombinedExportScene().
struct FCombinedExportScene
{
	enum EKind
	{
		NONE,
		SKELETAL,
		STATIC,
	};

	EKind Kind;
	CSkeletalMesh* SkelMesh;
	CStaticMesh* StatMesh;
	int PartCount;
	FString Error;

	FCombinedExportScene();
	~FCombinedExportScene();
	FCombinedExportScene(const FCombinedExportScene&) = delete;
	FCombinedExportScene& operator=(const FCombinedExportScene&) = delete;
};

// Collect the currently viewed base mesh plus all appended skeletal/static
// models into one temporary mesh. Returns true and fills Out when appended
// models exist. Returns false with empty Out.Error when there is nothing to
// combine (viewer not a mesh viewer, or no appended models). Returns false
// with non-empty Out.Error when the combined mesh could not be built.
bool BuildCombinedExportScene(CObjectViewer* Viewer, bool bExportLods, FCombinedExportScene& Out);

#endif // RENDERING

#endif // __COMBINED_SCENE_EXPORT_H__
