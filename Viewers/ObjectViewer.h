#ifndef __OBJECT_VIEWER_H__
#define __OBJECT_VIEWER_H__

#if RENDERING

#include "GlWindow.h"


class CMeshInstance;
class CVertMeshInstance;
class CSkelMeshInstance;
class CStatMeshInstance;

class CSkeletalMesh;
class CAnimSet;
class CStaticMesh;
struct CMeshVertex;
struct CBaseMeshLod;

class UUnrealMaterial;
class UVertMesh;
class USkeleton;

class UIMenuItem;

enum class EAnimRetargetingMode;

#define TEST_FILES		1		// comment line to disable some notifications


/*-----------------------------------------------------------------------------
	Basic object viewer
-----------------------------------------------------------------------------*/

class CObjectViewer
{
public:
	const UObject*	Object;
	CApplication*	Window;
	const UObject*	JumpAfterFrame;
	bool			bHasVisualObject;

	CObjectViewer(const UObject* Obj, CApplication* Win, bool InNonVisualObject = false);

	virtual ~CObjectViewer()
	{}

	virtual void Dump();

#if TEST_FILES
	virtual void Test()
	{}
#endif

	virtual void Export();
	virtual void ShowHelp();
	virtual void Draw2D();
	virtual void ProcessKey(unsigned key);
	virtual void ProcessKeyUp(unsigned key)
	{}

	virtual void PreDraw3D(float TimeDelta)
	{}
	virtual void Draw3D(float TimeDelta)
	{}
	virtual CVec3 GetObjectOrigin() const
	{
		return nullVec3;
	}

	void JumpTo(const UObject* Object)
	{
		JumpAfterFrame = Object;
	}

	virtual class CSkelMeshViewer* AsSkelMeshViewer() { return NULL; }
	virtual class CMeshViewer* AsMeshViewer() { return NULL; }
	virtual class CStatMeshViewer* AsStatMeshViewer() { return NULL; }
	virtual class CMaterialViewer* AsMaterialViewer() { return NULL; }
};


/*-----------------------------------------------------------------------------
	Material viewer
-----------------------------------------------------------------------------*/

class CMaterialViewer : public CObjectViewer
{
public:
	bool			IsTexture;
	static bool		ShowOutline;
	static bool		ShowChannels;
	static int		ShapeIndex;

	CMaterialViewer(UUnrealMaterial* Material, CApplication* Window);
	virtual ~CMaterialViewer() override;

	virtual void ShowHelp() override;
	virtual void ProcessKey(unsigned key) override;

	virtual void Draw2D() override;
	virtual void Draw3D(float TimeDelta) override;
	UUnrealMaterial* GetMaterial() const { return NonConstMaterial; }
	virtual CMaterialViewer* AsMaterialViewer() override { return this; }

protected:
	void FlushProps();
	void OutlineMaterial(const UObject *Obj, int indent = 0);

	UUnrealMaterial* NonConstMaterial;
};


/*-----------------------------------------------------------------------------
	Basic mesh viewer (ULodMesh)
-----------------------------------------------------------------------------*/

class CMeshViewer : public CObjectViewer
{
public:
	// linked data
	CMeshInstance	*Inst;
	// debug rendering
	unsigned		DrawFlags;
	bool			Wireframe;

	CMeshViewer(const UObject* Mesh, CApplication* Window)
	:	CObjectViewer(Mesh, Window)
	,	DrawFlags(0)
	,	Wireframe(false)
	{}
	virtual ~CMeshViewer() override;

	void InitViewerPosition(const CVec3 &Mins, const CVec3 &Maxs);	//?? CBox Bounds?

	virtual void ShowHelp() override;
	virtual void ProcessKey(unsigned key) override;

	virtual void PreDraw3D(float TimeDelta) override;
	virtual void Draw3D(float TimeDelta) override;
	virtual void Export() override;
	virtual CVec3 GetObjectOrigin() const override;

	virtual void DrawMesh(CMeshInstance *Inst);
	CMeshInstance* GetMeshInst() const { return Inst; }
	virtual CMeshViewer* AsMeshViewer() override { return this; }

	// Print a text about mesh material. Automatically highlights material if mouse points
	// at its text record on screen.
	void PrintMaterialInfo(int Index, UUnrealMaterial *Material, int NumFaces);

	void DisplayUV(const CMeshVertex* Verts, int VertexSize, const CBaseMeshLod* Mesh, int UVIndex);

	static TArray<CStatMeshInstance*> TaggedStaticMeshes;
	static void UntagAllStaticMeshes();
	static bool AddTaggedStaticMesh(CStaticMesh* Mesh);
	static void RemoveTaggedStaticMesh(int index);

	static int GetAppendedMeshCount();
	static void UpdateAppendedMeshTransforms();
	virtual void RecalculateBounds();

	static int LayoutMode;       // 0 = Multipart (Origin), 1 = Side-by-Side
	static float ModelSpacing;   // Distance between models in Side-by-Side mode
};


/*-----------------------------------------------------------------------------
	Vertex mesh viewer (UVertMesh)
-----------------------------------------------------------------------------*/

class CVertMeshViewer : public CMeshViewer
{
public:
	int				AnimIndex;

	CVertMeshViewer(UVertMesh* Mesh, CApplication* Window);

	virtual void ShowHelp() override;
	virtual void ProcessKey(unsigned key) override;
	virtual void Dump() override;
	virtual void Export() override;
#if TEST_FILES
	virtual void Test() override;
#endif
	virtual void Draw2D() override;
	virtual void PreDraw3D(float TimeDelta) override;
	virtual void Draw3D(float TimeDelta) override;
};


/*-----------------------------------------------------------------------------
	Skeletal mesh viewer (USkeletalMesh)
-----------------------------------------------------------------------------*/

extern UObject *GForceAnimSet;

class CSkelMeshViewer : public CMeshViewer
{
public:
	int				AnimIndex;
	bool			IsFollowingMesh;
	int				ShowSkel;					// 0 - mesh, 1 - mesh+skel, 2 - skel only
	bool			ShowLabels;
	bool			ShowAttach;
	bool			ShowUV;

	CSkelMeshViewer(CSkeletalMesh* Mesh, CApplication* Window);

	void TagMesh(CSkelMeshInstance *Inst);
	static void UntagAllMeshes();
	static bool AddTaggedMesh(CSkeletalMesh* Mesh);
	static void RemoveTaggedMesh(int index);

	virtual void ShowHelp() override;

	virtual void Dump() override;
	virtual void Export() override;
	virtual void Draw2D() override;
	virtual void PreDraw3D(float TimeDelta) override;
	virtual void Draw3D(float TimeDelta) override;
	virtual void ProcessKey(unsigned key) override;
	virtual void ProcessKeyUp(unsigned key) override;

	void SetAnim(const CAnimSet* AnimSet);

	void AttachAnimSet();
	void FindUE4Animations();

	virtual void DrawMesh(CMeshInstance *Inst) override;

	static TArray<CSkelMeshInstance*> TaggedMeshes;	// for displaying multipart meshes

	// Helpers for UI
	CSkeletalMesh* GetMesh() const { return Mesh; }
	const CAnimSet* GetActiveAnimSet() const { return Anim; }
	USkeleton* GetSkeleton() const { return Skeleton; }
	CSkelMeshInstance* GetSkelInst() const { return (CSkelMeshInstance*)Inst; }
	void SelectAnim(int index);
	void PlayCurrentAnim(bool bLoop = false, float speed = 1.0f);
	void PauseCurrentAnim();
	void TogglePlayPause(bool bLoop = false, float speed = 1.0f);
	bool IsAnimPlaying() const;
	void SetAnimFrame(float Frame);
	void SetAnimSpeed(float speed);
	void ExportAnimation(int index);
	virtual CSkelMeshViewer* AsSkelMeshViewer() override { return this; }

private:
	CSkeletalMesh*	Mesh;
	const CAnimSet*	Anim;
	bool			bIsUE4Mesh;
	USkeleton*		Skeleton;
	int				HighlightMeshIndex;

	void SetRetargetingMode(EAnimRetargetingMode NewMode);
};


/*-----------------------------------------------------------------------------
	Static mesh viewer (CStaticMesh)
-----------------------------------------------------------------------------*/

class CStatMeshViewer : public CMeshViewer
{
public:
	CStatMeshViewer(CStaticMesh* Mesh, CApplication* Window);

	virtual void ShowHelp() override;

	virtual void Dump() override;
	virtual void Draw2D() override;
	virtual void ProcessKey(unsigned key) override;

	CStaticMesh* GetStaticMesh() const { return Mesh; }
	virtual CStatMeshViewer* AsStatMeshViewer() override { return this; }

private:
	CStaticMesh		*Mesh;
	bool			ShowUV;
};


/*-----------------------------------------------------------------------------
	Macros for easier object format verification
-----------------------------------------------------------------------------*/

#if TEST_FILES

#define VERIFY(MeshField, MField) \
	if (Mesh->MeshField != Mesh->MField) appNotify(#MeshField" "#MField);
//#define VERIFY2(MeshField, MField) \
//	if (M->MeshField != Mesh->MField) appNotify(#MeshField" "#MField);
#define VERIFY_NULL(Field) \
	if (Mesh->Field != 0) appNotify("%s != 0", #Field);
#define VERIFY_NOT_NULL(Field) \
	if (Mesh->Field == 0) appNotify("%s == 0", #Field);


#define TEST_ARRAY(array)							\
	{												\
		int min = 0x40000000, max = -0x40000000;	\
		for (int i = 0; i < array.Num(); i++)		\
		{											\
			if (array[i] < min) min = array[i];		\
			if (array[i] > max) max = array[i];		\
		}											\
		if (array.Num())							\
			appPrintf(#array": [%d .. %d]\n", min, max); \
	}

#define TEST_ARRAY2(array,field)					\
	{												\
		int min = 0x40000000, max = -0x40000000;	\
		for (int i = 0; i < array.Num(); i++)		\
		{											\
			if (array[i].field < min) min = array[i].field; \
			if (array[i].field > max) max = array[i].field; \
		}											\
		if (array.Num())							\
			appPrintf(#array"."#field": [%d .. %d]\n", min, max); \
	}

#endif

#endif // RENDERING

#endif // __OBJECT_VIEWER_H__
