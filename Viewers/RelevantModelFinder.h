#ifndef __RELEVANT_MODEL_FINDER_H__
#define __RELEVANT_MODEL_FINDER_H__

#if RENDERING

#include "Core.h"
#include "UnCore.h"

class CSkeletalMesh;
class CStaticMesh;
class CSkelMeshViewer;
class CSkelMeshInstance;
class CStatMeshInstance;
class CGameFileInfo;
struct CCoords;

enum ECompanionCategory
{
	CAT_PROPS_SIGNATURE = 0,
	CAT_COMPATIBLE_WEAPONS,
	CAT_ALL_WEAPONS,
	CAT_PARTS,
	CAT_COUNT
};

struct FCompanionModelInfo
{
	FString                 PackagePath;       // Full relative path in VFS
	FString                 CleanFilename;     // e.g. EAimisiWeaponMd10011.uasset
	FString                 DisplayName;       // Human-readable title
	FString                 Category;          // "Primary Weapon", "Transform Sword", "Prop", etc.
	const CGameFileInfo*    FileInfo;
	int                     ConfidenceScore;   // Relevance ranking
	int                     CategoryType;      // ECompanionCategory
	bool                    bIsSkeletal;
	bool                    bAlreadyAttached;

	FCompanionModelInfo()
	: FileInfo(NULL)
	, ConfidenceScore(0)
	, CategoryType(0)
	, bIsSkeletal(true)
	, bAlreadyAttached(false)
	{}
};

struct FMeshAttachment
{
	void*       MeshInst;            // CSkelMeshInstance* or CStatMeshInstance*
	bool        bIsSkeletal;         // true if CSkelMeshInstance, false if CStatMeshInstance
	bool        bAttached;           // whether attachment is active
	char        SocketOrBoneName[64];// Target socket name or bone name
	int         SocketIndex;         // Index in ParentMesh->Sockets (-1 if using direct bone)
	int         BoneIndex;           // Parent bone index
	CVec3       OffsetPos;           // Translation offset (cm)
	CVec3       OffsetRot;           // Euler rotation angles (Pitch, Yaw, Roll in degrees)
	bool        bSyncAnim;           // Synchronize animation timeline
	FString     MatchedAnim;         // Current synced weapon animation name
	FString     CurrentCharAnim;     // Last synced character animation name

	FMeshAttachment()
	: MeshInst(NULL)
	, bIsSkeletal(true)
	, bAttached(true)
	, SocketIndex(-1)
	, BoneIndex(-1)
	, bSyncAnim(true)
	{
		SocketOrBoneName[0] = 0;
		OffsetPos.Set(0, 0, 0);
		OffsetRot.Set(0, 0, 0);
	}
};

class FRelevantModelDetector
{
public:
	// Find and rank companion models for the currently loaded character mesh
	static void FindCompanionModels(const UObject* CurrentObj, const CSkeletalMesh* CharMesh, TArray<FCompanionModelInfo>& OutModels);

	// High-performance zero-allocation cached access to companion models
	static const TArray<FCompanionModelInfo>& GetCompanionModels(const UObject* CurrentObj, const CSkeletalMesh* CharMesh);

	// Check if a companion file is currently attached to the scene
	static bool IsAttached(const CGameFileInfo* FileInfo);

	// Invalidate cached companion search results (e.g. when changing models)
	static void ClearCache();

	// Attachment Management
	static void AttachMesh(void* MeshInst, bool bIsSkeletal, const char* SocketOrBoneName, const CSkeletalMesh* ParentMesh);
	static void DetachMesh(void* MeshInst);
	static FMeshAttachment* GetAttachment(const void* MeshInst);
	static void RemoveAttachment(const void* MeshInst);
	static void ClearAllAttachments();
	static int  GetAttachmentCount();
	static FMeshAttachment* GetAttachmentByIndex(int index);

	// Compute world coordinates for an attached mesh
	static bool ComputeAttachmentCoords(const CSkelMeshInstance* ParentInst, const FMeshAttachment& Att, CCoords& OutCoords);

	// Select best default socket/bone on character mesh for weapon/prop
	static const char* FindBestAttachmentPoint(const CSkeletalMesh* CharMesh, const char* WeaponName, const char* PackagePath = NULL);

	// Animation Synchronization
	static const char* FindMatchingAnim(const char* CharAnimName, const CSkelMeshInstance* WeaponInst);
	static void SyncAnimations(CSkelMeshViewer* Viewer);

	// High-level: load companion package, add to scene, attach to socket, and sync animation
	static bool LoadAndAttachCompanion(const FCompanionModelInfo& Companion, CSkelMeshViewer* Viewer);

	// Attachment list
	static TArray<FMeshAttachment> AttachedMeshes;

private:
	static TArray<FCompanionModelInfo> CachedResults;
	static const UObject*              LastAnalyzedObject;
};

#endif // RENDERING

#endif // __RELEVANT_MODEL_FINDER_H__
