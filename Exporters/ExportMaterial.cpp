#include "Core.h"
#include "UnCore.h"

#include "UnObject.h"
#include "UnrealMaterial/UnMaterial.h"
#include "UnrealMaterial/UnMaterial3.h"
#include "UnrealMaterial/SilverPalaceMaterial.h"

#include "Exporters.h"


void ExportMaterial(const UUnrealMaterial* Mat)
{
	guard(ExportMaterial);

#if RENDERING				// requires UUnrealMaterial::GetParams()

	if (!Mat) return;

	if (Mat->IsTextureCube())
	{
		ExportCubemap(Mat);
		return;
	}

	if (Mat->IsTexture())
	{
		ExportTexture(Mat);
		return;
	}

	//todo: handle Mat->IsTexture(), Mat->IsTextureCube() to select exporter code
	//todo: remove separate texture handling from Main.cpp exporter registraction

	TArray<UUnrealMaterial*> AllTextures;
	Mat->AppendReferencedTextures(AllTextures, false);

	CMaterialParams Params;
	Mat->GetParams(Params);
	if ((Params.IsNull() || Params.Diffuse == Mat) && AllTextures.Num() == 0 && Params.SP == NULL)
	{
		// empty/unknown material, or material itself is a texture
		appPrintf("Ignoring %s'%s' due to empty parameters\n", Mat->GetClassName(), Mat->Name);
		return;
	}

	FArchive* Ar = NULL;
	if (GExportMaterials)
	{
		Ar = CreateExportArchive(Mat, EFileArchiveOptions::TextFile, "%s.mat", Mat->Name);
	}

	TArray<UObject*> ToExport;

#define PROC(Arg)	\
	if (Params.Arg) \
	{				\
		if (Ar) Ar->Printf(#Arg"=%s\n", Params.Arg->Name); \
		ToExport.AddUnique(Params.Arg); \
	}

	PROC(Diffuse);
	PROC(Normal);
	PROC(Specular);
	PROC(SpecPower);
	PROC(Opacity);
	PROC(Emissive);
	PROC(Cube);
	PROC(Mask);

	if (Ar)
	{
		if (Params.SpecularFromAlpha)
			Ar->Printf("SpecularFromAlpha=1\n");
		if (Params.OpacityFromAlpha)
			Ar->Printf("OpacityFromAlpha=1\n");
		if (Params.PBRMaterial)
			Ar->Printf("PBRMaterial=1\n");
		if (Params.Emissive)
			Ar->Printf("EmissiveColor=%g,%g,%g,%g\n", Params.EmissiveColor.R, Params.EmissiveColor.G, Params.EmissiveColor.B, Params.EmissiveColor.A);
		if (Params.Mask)
		{
			static const char* channelNames[] = { "None", "R", "G", "B", "A", "1-A" };
			if (Params.EmissiveChannel < ARRAY_COUNT(channelNames))
				Ar->Printf("EmissiveChannel=%s\n", channelNames[Params.EmissiveChannel]);
			if (Params.SpecularMaskChannel < ARRAY_COUNT(channelNames))
				Ar->Printf("SpecularMaskChannel=%s\n", channelNames[Params.SpecularMaskChannel]);
			if (Params.SpecularPowerChannel < ARRAY_COUNT(channelNames))
				Ar->Printf("SpecularPowerChannel=%s\n", channelNames[Params.SpecularPowerChannel]);
			if (Params.CubemapMaskChannel < ARRAY_COUNT(channelNames))
				Ar->Printf("CubemapMaskChannel=%s\n", channelNames[Params.CubemapMaskChannel]);
		}
	}

	// Dump material properties to a separate file
	if (GExportMaterials)
	{
		FArchive* PropAr = CreateExportArchive(Mat, EFileArchiveOptions::TextFile, "%s.props.txt", Mat->Name);
		if (PropAr)
		{
			Mat->GetTypeinfo()->SaveProps(Mat, *PropAr);
			delete PropAr;
		}
	}

	// Write resolved Silver Palace material data for Blender / external consumers.
	if (GExportMaterials)
	{
		const FSPMaterialSpec* SPSpec = SPResolveMaterial(Mat);
		if (SPSpec)
		{
			FArchive* JsonAr = CreateExportArchive(Mat, EFileArchiveOptions::TextFile, "%s.spmat.json", Mat->Name);
			if (JsonAr)
			{
				FString ParentPath;
				SPGetParentPath(Mat, ParentPath);
				FString Json;
				SPWriteMaterialJson(*SPSpec, Mat->GetClassName(), *ParentPath, Json);
				if (Json.Len() > 0) JsonAr->Serialize((void*)*Json, Json.Len());
				delete JsonAr;
			}
		}
	}

	// Export other textures
	int numOtherTextures = 0;
	for (int i = 0; i < AllTextures.Num(); i++)
	{
		UUnrealMaterial* Tex = AllTextures[i];
		if (ToExport.FindItem(Tex) < 0)
		{
			if (Ar) Ar->Printf("Other[%d]=%s\n", numOtherTextures++, Tex->Name);
			ToExport.Add(Tex);
		}
	}

	if (Ar) delete Ar; // close .mat file

	// We have done with current object, now let's export referenced objects.

	for (UObject* Obj : ToExport)
	{
		if (Obj != Mat) // UTextureCube::GetParams() adds self to "Cube" field
			ExportObject(Obj);
	}

	// For MaterialInstanceConstant, export its parent too
	if (Mat->IsA("MaterialInstanceConstant"))
	{
		const UMaterialInstanceConstant* Inst = static_cast<const UMaterialInstanceConstant*>(Mat);
		if (Inst->Parent)
		{
			ExportMaterial(Inst->Parent);
		}
	}

#endif // RENDERING

	unguardf("%s'%s'", Mat->GetClassName(), Mat->Name);
}
