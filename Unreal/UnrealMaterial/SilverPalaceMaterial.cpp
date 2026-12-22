#include "Core.h"
#include "UnCore.h"
#include "UnObject.h"
#include "UnrealMaterial/UnMaterial.h"
#include "UnrealMaterial/UnMaterial3.h"
#include "SilverPalaceMaterial.h"

#include <ctype.h>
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

static bool SPWuWaTokenMatch(const char* Name, const char* Token)
{
	size_t TokenLen = strlen(Token);
	const char* p = Name;
	while ((p = strstr(p, Token)) != NULL)
	{
		bool StartOk = (p == Name) || !isalnum((unsigned char)p[-1]);
		const char* After = p + TokenLen;
		bool EndOk = (*After == 0) || !isalnum((unsigned char)*After) || isdigit((unsigned char)*After);
		if (StartOk && EndOk) return true;
		p++;
	}
	return false;
}

static bool SPIsWuWaEffectAncestor(const FString& Name)
{
	FString N = SPNormalizeParameterName(*Name);
	const char* s = *N;
	return SPWuWaTokenMatch(s, "effect") || SPWuWaTokenMatch(s, "fx");
}

static FString SPWuWaCompactParameterName(const char* Name)
{
	FString N = SPNormalizeParameterName(Name);
	const char* p = *N;
	for (;;)
	{
		if (strncmp(p, "?mobile?", 8) == 0) p += 8;
		else if (strncmp(p, "mobile ", 7) == 0) p += 7;
		else break;
	}
	FString Out;
	for (; *p; p++)
	{
		unsigned char c = (unsigned char)*p;
		if (isalnum(c)) Out.AppendChar((char)c);
	}
	return Out;
}

static bool SPIsWuWaStrongTextureMarker(const char* Name)
{
	FString C = SPWuWaCompactParameterName(Name);
	const char* c = *C;
	return strcmp(c, "typemask") == 0 || strcmp(c, "regionidtex") == 0 ||
		strcmp(c, "normalroughnessmetallic") == 0 || strcmp(c, "secondrgb") == 0 ||
		strcmp(c, "rnoiseamask") == 0 || strcmp(c, "hairuvmap") == 0;
}

static bool SPIsWuWaEffectTexture(const char* ParamName, const char* TextureName)
{
	ESPTextureRole Role = WuWaClassifyTextureRole(ParamName ? ParamName : "", TextureName ? TextureName : "");
	return Role == ESPTextureRole::FxMap || Role == ESPTextureRole::DissolveMap;
}

static void SPAccumulateWuWaTextureEvidence(const char* RawName, const char* TextureName, bool& bStrongMarker, bool& bEffectTexture)
{
	if (!RawName || !RawName[0]) return;
	if (SPIsWuWaStrongTextureMarker(RawName)) bStrongMarker = true;
	if (SPIsWuWaEffectTexture(RawName, TextureName)) bEffectTexture = true;
}

static bool SPDetectWuWa(const UUnrealMaterial* Mat, const TArray<const UMaterialInstance*>& Chain, const UMaterial3* RootMaterial)
{
	if (Mat->GetGame() == GAME_WutheringWaves) return true;

	TArray<FString> Ancestors;
	if (RootMaterial && RootMaterial->Name) Ancestors.Add(RootMaterial->Name);
	for (int i = Chain.Num() - 1; i >= 1; i--)
	{
		if (Chain[i]->Name) Ancestors.Add(Chain[i]->Name);
	}

	TArray<FString> NoTextureNames;
	if (WuWaIsMaterialSignature(Ancestors, NoTextureNames)) return true;

	bool bEffectAncestor = false;
	for (int i = 0; i < Ancestors.Num(); i++)
	{
		if (SPIsWuWaEffectAncestor(Ancestors[i]))
		{
			bEffectAncestor = true;
			break;
		}
	}

	bool bStrongMarker = false;
	bool bEffectTexture = false;
	for (int i = 0; i < Chain.Num(); i++)
	{
		const UMaterialInstance* Inst = Chain[i];
		for (int t = 0; t < Inst->TextureParameterValues.Num(); t++)
		{
			const FTextureParameterValue& P = Inst->TextureParameterValues[t];
			const char* TexName = P.ParameterValue ? P.ParameterValue->Name : "";
			SPAccumulateWuWaTextureEvidence(P.GetName(), TexName, bStrongMarker, bEffectTexture);
		}
	}
	if (RootMaterial)
	{
#if UNREAL4
		const FMaterialCachedParameters& P = RootMaterial->CachedExpressionData.Parameters;
		const FMaterialCachedParameterEntry& TexEntry = P.Entries[(int)EMaterialParameterType::Texture];
		int CachedNames = 0;
		for (int i = 0; i < P.TextureValues.Num() && i < TexEntry.ParameterInfos.Num(); i++)
		{
			const char* N = TexEntry.ParameterInfos[i].Name;
			if (N && N[0])
			{
				const UTexture3* Tex = P.TextureValues[i];
				const char* TexName = (Tex && Tex->Name) ? Tex->Name : "";
				SPAccumulateWuWaTextureEvidence(N, TexName, bStrongMarker, bEffectTexture);
				CachedNames++;
			}
		}
		if (CachedNames == 0)
		{
			for (int i = 0; i < RootMaterial->CollectedTextureParameters.Num(); i++)
			{
				const CTextureParameterValue& P2 = RootMaterial->CollectedTextureParameters[i];
				const char* N = P2.Name;
				if (!N || !N[0]) continue;
				const char* TexName = (P2.Texture && P2.Texture->Name) ? P2.Texture->Name : "";
				SPAccumulateWuWaTextureEvidence(N, TexName, bStrongMarker, bEffectTexture);
			}
		}
#endif
	}

	if (bStrongMarker) return true;
	if (bEffectAncestor)
	{
		if (bEffectTexture) return true;
		EBlendMode Blend = RootMaterial ? RootMaterial->BlendMode : BLEND_Opaque;
		for (int i = Chain.Num() - 1; i >= 0; i--)
		{
#if UNREAL4
			const FMaterialInstanceBasePropertyOverrides& O = Chain[i]->BasePropertyOverrides;
			if (O.bOverride_BlendMode) Blend = O.BlendMode;
#endif
		}
		if (Blend != BLEND_Opaque) return true;
	}
	return false;
}

static void SPAddScalarIfMissing(FSPMaterialSpec& Spec, const char* RawName, float Value)
{
	if (!RawName || !RawName[0]) return;
	FString Norm = SPNormalizeParameterName(RawName);
	if (Norm.IsEmpty()) return;
	if (FindScalarByName(Spec, Norm)) return;
	int Idx = Spec.Scalars.AddDefaulted();
	Spec.Scalars[Idx].Name = Norm;
	Spec.Scalars[Idx].Value = Value;
}

static void SPAddVectorIfMissing(FSPMaterialSpec& Spec, const char* RawName, const FLinearColor& Value)
{
	if (!RawName || !RawName[0]) return;
	FString Norm = SPNormalizeParameterName(RawName);
	if (Norm.IsEmpty()) return;
	if (FindVectorByName(Spec, Norm)) return;
	int Idx = Spec.Vectors.AddDefaulted();
	Spec.Vectors[Idx].Name = Norm;
	Spec.Vectors[Idx].Value = Value;
}

static void SPAddTextureIfMissing(FSPMaterialSpec& Spec, const char* RawName, const UUnrealMaterial* Tex)
{
	if (!RawName || !RawName[0]) return;
	FString Norm = SPNormalizeParameterName(RawName);
	if (Norm.IsEmpty()) return;
	if (FindTextureBindingByName(Spec, Norm)) return;
	int Idx = Spec.Textures.AddDefaulted();
	FSPTextureBinding& B = Spec.Textures[Idx];
	B.ParameterName = Norm;
	B.TextureName = (Tex && Tex->Name) ? Tex->Name : "";
	B.Texture = Tex;
	B.Role = ESPTextureRole::None;
}

static void SPMergeWuWaRootDefaults(FSPMaterialSpec& Spec, const UMaterial3* Root)
{
#if UNREAL4
	if (!Root) return;
	const FMaterialCachedParameters& P = Root->CachedExpressionData.Parameters;
	const FMaterialCachedParameterEntry& ScalarEntry = P.Entries[(int)EMaterialParameterType::Scalar];
	for (int i = 0; i < P.ScalarValues.Num() && i < ScalarEntry.ParameterInfos.Num(); i++)
		SPAddScalarIfMissing(Spec, ScalarEntry.ParameterInfos[i].Name, P.ScalarValues[i]);
	if (P.ScalarValues.Num() == 0)
	{
		for (int i = 0; i < Root->CollectedScalarParameters.Num(); i++)
			SPAddScalarIfMissing(Spec, Root->CollectedScalarParameters[i].Name, Root->CollectedScalarParameters[i].Value);
	}

	const FMaterialCachedParameterEntry& VectorEntry = P.Entries[(int)EMaterialParameterType::Vector];
	for (int i = 0; i < P.VectorValues.Num() && i < VectorEntry.ParameterInfos.Num(); i++)
		SPAddVectorIfMissing(Spec, VectorEntry.ParameterInfos[i].Name, P.VectorValues[i]);
	if (P.VectorValues.Num() == 0)
	{
		for (int i = 0; i < Root->CollectedVectorParameters.Num(); i++)
			SPAddVectorIfMissing(Spec, Root->CollectedVectorParameters[i].Name, Root->CollectedVectorParameters[i].Value);
	}

	const FMaterialCachedParameterEntry& TextureEntry = P.Entries[(int)EMaterialParameterType::Texture];
	for (int i = 0; i < P.TextureValues.Num() && i < TextureEntry.ParameterInfos.Num(); i++)
		SPAddTextureIfMissing(Spec, TextureEntry.ParameterInfos[i].Name, P.TextureValues[i]);
	if (P.TextureValues.Num() == 0)
	{
		for (int i = 0; i < Root->CollectedTextureParameters.Num(); i++)
			SPAddTextureIfMissing(Spec, Root->CollectedTextureParameters[i].Name, Root->CollectedTextureParameters[i].Texture);
	}
#endif
}

static void SPUpsertSwitch(FSPMaterialSpec& Spec, const FString& NormalizedName, bool Value)
{
	for (int i = 0; i < Spec.Switches.Num(); i++)
	{
		if (SPNormalizeParameterName(*Spec.Switches[i].Name) == NormalizedName)
		{
			Spec.Switches[i].Value = Value;
			return;
		}
	}
	int Idx = Spec.Switches.AddDefaulted();
	Spec.Switches[Idx].Name = NormalizedName;
	Spec.Switches[Idx].Value = Value;
}

const FSPMaterialSpec* SPResolveMaterial(const UUnrealMaterial* Mat)
{
	if (!Mat) return NULL;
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

	const bool IsWuWa = SPDetectWuWa(Mat, Chain, RootMaterial);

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
		if (!IsWuWa && SPClassifyMasterName(RootMaterial->Name, RootKind))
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

	if (IsWuWa && RootMaterial)
		SPMergeWuWaRootDefaults(*Spec, RootMaterial);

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
		if (IsWuWa)
		{
#if UNREAL4
			for (int sw = 0; sw < Inst->StaticParameters.StaticSwitchParameters.Num(); sw++)
			{
				const FStaticSwitchParameter& P = Inst->StaticParameters.StaticSwitchParameters[sw];
				if (!P.bOverride) continue;
				const char* RawName = P.ParameterInfo.Name;
				if (!RawName || !RawName[0]) continue;
				FString Norm = SPNormalizeParameterName(RawName);
				if (Norm.IsEmpty()) continue;
				SPUpsertSwitch(*Spec, Norm, P.Value);
			}
#endif
		}
	}

	if (IsWuWa)
	{
		WuWaAssignRoles(*Spec);
		Spec->WuWaFamily = WuWaClassifyFamily(*Spec);
		Spec->MasterKind = ESPMasterKind::Wuwa;
		if (SPIsMaskedBlend(Spec->BlendMode)) Spec->bIsMasked = true;
		CacheSpec(Mat, Spec);
		return Spec;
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
