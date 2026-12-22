#include "Core.h"
#include "UnCore.h"
#include "UnObject.h"
#include "UnrealMaterial/UnMaterial.h"
#include "UnrealMaterial/UnMaterial3.h"
#include "SilverPalaceMaterial.h"

#include <string.h>

static TArray<const UUnrealMaterial*> GSPCachedKeys;
static TArray<FSPMaterialSpec*> GSPCachedSpecs;

static int FindCachedSpec(const UUnrealMaterial* Mat)
{
	for (int i = 0; i < GSPCachedKeys.Num(); i++)
	{
		if (GSPCachedKeys[i] == Mat) return i;
	}
	return -1;
}

static void CacheSpec(const UUnrealMaterial* Mat, FSPMaterialSpec* Spec)
{
	GSPCachedKeys.Add(Mat);
	GSPCachedSpecs.Add(Spec);
}

void SPResetMaterialCache()
{
	for (int i = 0; i < GSPCachedSpecs.Num(); i++)
		delete GSPCachedSpecs[i];
	GSPCachedSpecs.Empty();
	GSPCachedKeys.Empty();
}

static FSPTextureBinding* FindTextureBindingByName(FSPMaterialSpec& Spec, const FString& NormalizedName)
{
	for (int i = 0; i < Spec.Textures.Num(); i++)
	{
		if (SPNormalizeParameterName(*Spec.Textures[i].ParameterName) == NormalizedName)
			return &Spec.Textures[i];
	}
	return NULL;
}

static FSPParameterValue* FindScalarByName(FSPMaterialSpec& Spec, const FString& NormalizedName)
{
	for (int i = 0; i < Spec.Scalars.Num(); i++)
	{
		if (SPNormalizeParameterName(*Spec.Scalars[i].Name) == NormalizedName)
			return &Spec.Scalars[i];
	}
	return NULL;
}

static FSPVectorValue* FindVectorByName(FSPMaterialSpec& Spec, const FString& NormalizedName)
{
	for (int i = 0; i < Spec.Vectors.Num(); i++)
	{
		if (SPNormalizeParameterName(*Spec.Vectors[i].Name) == NormalizedName)
			return &Spec.Vectors[i];
	}
	return NULL;
}

const FSPMaterialSpec* SPResolveMaterial(const UUnrealMaterial* Mat)
{
	if (!Mat) return NULL;
	// Wuthering Waves materials share generic parameter names (MainTex,
	// MatCapTex, etc.) with Silver Palace and can pass the signature check, but
	// their material model is UE4.26, not the Silver Palace UE5.4 shader.
	// Never let the SP resolver override their legacy UE4 texture heuristics.
	if (Mat->GetGame() == GAME_WutheringWaves)
	{
		CacheSpec(Mat, NULL);
		return NULL;
	}
	int CacheIndex = FindCachedSpec(Mat);
	if (CacheIndex >= 0) return GSPCachedSpecs[CacheIndex];

	TArray<const UMaterialInstance*> Chain;
	const UMaterial3* RootMaterial = NULL;
	const UUnrealMaterial* Cur = Mat;
	while (Cur)
	{
		const char* Cls = Cur->GetClassName();
		if (Cls && strstr(Cls, "MaterialInstance"))
		{
			const UMaterialInstance* Inst = static_cast<const UMaterialInstance*>(Cur);
			Chain.Add(Inst);
			const UUnrealMaterial* Next = Inst->Parent;
			if (!Next || Next == Cur) break;
			Cur = Next;
			continue;
		}
		if (Cls && (!stricmp(Cls, "Material3") || !stricmp(Cls, "Material") || !stricmp(Cls, "MaterialInstanceConstant")))
		{
			if (!stricmp(Cls, "Material3") || !stricmp(Cls, "Material"))
				RootMaterial = static_cast<const UMaterial3*>(Cur);
		}
		break;
	}
	if (Chain.Num() == 0 && !RootMaterial)
	{
		CacheSpec(Mat, NULL);
		return NULL;
	}

	FSPMaterialSpec* Spec = new FSPMaterialSpec;
	Spec->Name = Mat->Name;
	Spec->BlendMode = BLEND_Opaque;
	Spec->bTwoSided = false;
	Spec->bIsMasked = false;
	Spec->OpacityMaskClipValue = 0.333f;
	if (RootMaterial)
	{
		Spec->AncestorNames.Add(RootMaterial->Name);
		Spec->BlendMode = RootMaterial->BlendMode;
		Spec->bTwoSided = RootMaterial->TwoSided;
		Spec->bIsMasked = RootMaterial->bIsMasked;
		Spec->OpacityMaskClipValue = RootMaterial->OpacityMaskClipValue;

		// Known character masters keep useful default textures (hair gradient/mask,
		// face line/matcap, crystal matcap/glitter) in ReferencedTextures rather than
		// as MaterialInstance parameters. Add the allowed ones before instance overrides
		// so explicit instance parameters still win by role.
		ESPMasterKind RootKind = ESPMasterKind::Unknown;
		if (SPClassifyMasterName(RootMaterial->Name, RootKind))
		{
			for (int i = 0; i < RootMaterial->ReferencedTextures.Num(); i++)
			{
				const UTexture3* Tex = RootMaterial->ReferencedTextures[i];
				if (!Tex || !Tex->Name) continue;
				ESPTextureRole Role = SPClassifyTextureRole(Tex->Name, Tex->Name);
				if (Role == ESPTextureRole::None || Role == ESPTextureRole::Count) continue;
				if (!SPIsRootReferenceRoleAllowed(RootKind, Role)) continue;
				FString Norm = SPNormalizeParameterName(Tex->Name);
				if (Norm.IsEmpty() || FindTextureBindingByName(*Spec, Norm)) continue;
				int Idx = Spec->Textures.AddDefaulted();
				FSPTextureBinding& B = Spec->Textures[Idx];
				B.ParameterName = Norm;
				B.TextureName = Tex->Name;
				B.Texture = Tex;
				B.Role = ESPTextureRole::None;
			}
		}
	}
	for (int i = Chain.Num() - 1; i >= 0; i--)
		Spec->AncestorNames.Add(Chain[i]->Name);

	// Apply overrides and parameters from root to leaf.
	for (int i = Chain.Num() - 1; i >= 0; i--)
	{
		const UMaterialInstance* Inst = Chain[i];
#if UNREAL4
		const FMaterialInstanceBasePropertyOverrides& O = Inst->BasePropertyOverrides;
		if (O.bOverride_BlendMode) Spec->BlendMode = O.BlendMode;
		if (O.bOverride_TwoSided) Spec->bTwoSided = O.TwoSided != 0;
		if (O.bOverride_OpacityMaskClipValue) Spec->OpacityMaskClipValue = O.OpacityMaskClipValue;
#endif
		for (int t = 0; t < Inst->TextureParameterValues.Num(); t++)
		{
			const FTextureParameterValue& P = Inst->TextureParameterValues[t];
			const char* RawName = P.GetName();
			if (!RawName || !RawName[0]) continue;
			FString Norm = SPNormalizeParameterName(RawName);
			if (Norm.IsEmpty()) continue;
			const char* TexName = P.ParameterValue ? P.ParameterValue->Name : "";
			FSPTextureBinding* Existing = FindTextureBindingByName(*Spec, Norm);
			bool NewMobile = SPIsMobileParameterName(RawName);
			if (Existing)
			{
				bool OldMobile = SPIsMobileParameterName(*Existing->ParameterName);
				if (!NewMobile || OldMobile)
				{
					Existing->TextureName = TexName;
					Existing->Texture = P.ParameterValue;
				}
			}
			else
			{
				int Idx = Spec->Textures.AddDefaulted();
				FSPTextureBinding& B = Spec->Textures[Idx];
				B.ParameterName = Norm;
				B.TextureName = TexName;
				B.Texture = P.ParameterValue;
				B.Role = ESPTextureRole::None;
			}
		}
		for (int s = 0; s < Inst->ScalarParameterValues.Num(); s++)
		{
			const FScalarParameterValue& P = Inst->ScalarParameterValues[s];
			const char* RawName = P.GetName();
			if (!RawName || !RawName[0]) continue;
			FString Norm = SPNormalizeParameterName(RawName);
			if (Norm.IsEmpty()) continue;
			bool NewMobile = SPIsMobileParameterName(RawName);
			FSPParameterValue* Existing = FindScalarByName(*Spec, Norm);
			if (Existing)
			{
				bool OldMobile = SPIsMobileParameterName(*Existing->Name);
				if (!NewMobile || OldMobile) Existing->Value = P.ParameterValue;
			}
			else
			{
				int Idx = Spec->Scalars.AddDefaulted();
				Spec->Scalars[Idx].Name = Norm;
				Spec->Scalars[Idx].Value = P.ParameterValue;
			}
		}
		for (int v = 0; v < Inst->VectorParameterValues.Num(); v++)
		{
			const FVectorParameterValue& P = Inst->VectorParameterValues[v];
			const char* RawName = P.GetName();
			if (!RawName || !RawName[0]) continue;
			FString Norm = SPNormalizeParameterName(RawName);
			if (Norm.IsEmpty()) continue;
			bool NewMobile = SPIsMobileParameterName(RawName);
			FSPVectorValue* Existing = FindVectorByName(*Spec, Norm);
			if (Existing)
			{
				bool OldMobile = SPIsMobileParameterName(*Existing->Name);
				if (!NewMobile || OldMobile) Existing->Value = P.ParameterValue;
			}
			else
			{
				int Idx = Spec->Vectors.AddDefaulted();
				Spec->Vectors[Idx].Name = Norm;
				Spec->Vectors[Idx].Value = P.ParameterValue;
			}
		}
	}

	// Assign roles, preferring non-mobile parameters and later leaf overrides.
	int Best[(int)ESPTextureRole::Count];
	for (int r = 0; r < (int)ESPTextureRole::Count; r++) Best[r] = -1;
	for (int i = 0; i < Spec->Textures.Num(); i++)
	{
		FSPTextureBinding& B = Spec->Textures[i];
		ESPTextureRole Role = SPClassifyTextureRole(*B.ParameterName, *B.TextureName);
		// DropMatcap is a rain-drop reflection map, not the eye/face matcap lookup.
		if (Role == ESPTextureRole::Matcap && strstr(*B.ParameterName, "dropmatcap")) Role = ESPTextureRole::None;
		B.Role = ESPTextureRole::None;
		if (Role == ESPTextureRole::None || Role == ESPTextureRole::Count) continue;
		int& BestIndex = Best[(int)Role];
		if (BestIndex < 0)
		{
			BestIndex = i;
		}
		else
		{
			bool OldMobile = SPIsMobileParameterName(*Spec->Textures[BestIndex].ParameterName);
			bool NewMobile = SPIsMobileParameterName(*B.ParameterName);
			if ((!NewMobile && OldMobile) || (NewMobile == OldMobile))
				BestIndex = i;
		}
	}
	for (int r = 1; r < (int)ESPTextureRole::Count; r++)
	{
		if (Best[r] >= 0) Spec->Textures[Best[r]].Role = (ESPTextureRole)r;
	}

	TArray<FString> ParamNames;
	for (int i = 0; i < Spec->Textures.Num(); i++)
		ParamNames.Add(Spec->Textures[i].ParameterName);
	// Classify only real root/master ancestors, never the leaf material-instance
	// name (e.g. MI_Weapon_Skin_Blue must not activate Silver Palace Skin).
	TArray<FString> MasterAncestors;
	if (RootMaterial) MasterAncestors.Add(RootMaterial->Name);
	for (int i = Chain.Num() - 1; i >= 1; i--)
		MasterAncestors.Add(Chain[i]->Name);
	ESPMasterKind Kind = ESPMasterKind::Unknown;
	if (!SPIsSilverPalaceSignature(MasterAncestors, ParamNames, Kind))
	{
		delete Spec;
		CacheSpec(Mat, NULL);
		return NULL;
	}
	Spec->MasterKind = Kind;
	if (SPIsMaskedBlend(Spec->BlendMode)) Spec->bIsMasked = true;
	CacheSpec(Mat, Spec);
	return Spec;
}

void SPGetParentPath(const UUnrealMaterial* Mat, FString& OutPath)
{
	OutPath = "";
	if (!Mat) return;
	const char* Cls = Mat->GetClassName();
	if (!Cls || !strstr(Cls, "MaterialInstance")) return;
	const UMaterialInstance* Inst = static_cast<const UMaterialInstance*>(Mat);
	if (!Inst->Parent || Inst->Parent == Mat) return;
	char Buf[1024];
	Inst->Parent->GetFullName(Buf, sizeof(Buf), true, true);
	OutPath = Buf;
}
