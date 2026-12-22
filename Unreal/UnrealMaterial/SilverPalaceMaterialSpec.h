#ifndef __SILVER_PALACE_MATERIAL_SPEC_H__
#define __SILVER_PALACE_MATERIAL_SPEC_H__

#include "Core.h"
#include "UnCore.h"
#include "UnObject.h"
#include "UnrealMaterial/UnMaterial.h"
#include "UnrealMaterial/UnMaterial3.h"

class UUnrealMaterial;

enum class ESPMasterKind
{
	Unknown = 0,
	Generic,
	Reactor,
	CharacterPBR,
	Skin,
	NewHair,
	Face,
	Eye,
	EyeMatcap,
	EyeLens,
	IrisRing,
	CrystalShoes,
	HairFire,
	Wuwa,
};

enum class EWuWaFamily
{
	Unknown = 0,
	Generic,
	Body,
	Hair,
	Face,
	Eye,
	Outline,
	Stencil,
	Weapon,
	Effect,
};

enum class ESPTextureRole
{
	None = 0,
	BaseMap,
	NormalMap,
	MraMap,
	LightingBlendMask,
	AnisotropyMask,
	WetMask,
	EmissiveFireMask,
	GlitterMask,
	GlitterTexture,
	DistortionMap,
	DripsTex,
	SkinMask,
	HairGradient,
	HairMask,
	CrownLight,
	JitterNormal,
	HairShadowNoise,
	FaceLine,
	Matcap,
	FlowMap,
	LavaNoise,
	RainDrop,
	ReactorCentralTex,
	ReactorRefractionMap,
	ReactorFlowColor,
	ReactorFlowMask,
	TypeMask,
	RegionId,
	Ramp,
	SignalMask,
	HairUv,
	EyeEm,
	EyeHighlight,
	SecondMap,
	NoiseMask,
	FxMap,
	DetailMap,
	DissolveMap,
	Count,
};

struct FSPTextureBinding
{
	FString ParameterName;
	FString TextureName;
	const UUnrealMaterial* Texture;
	ESPTextureRole Role;
};

struct FSPParameterValue
{
	FString Name;
	float Value;
};

struct FSPVectorValue
{
	FString Name;
	FLinearColor Value;
};

struct FSPBoolValue
{
	FString Name;
	bool Value;
};

struct FSPMaterialSpec
{
	FString Name;
	ESPMasterKind MasterKind;
	EBlendMode BlendMode;
	bool bTwoSided;
	bool bIsMasked;
	float OpacityMaskClipValue;
	// Runtime-only flag: avoid retrying a failed shader compile every frame.
	mutable bool ShaderFailed;
	TArray<FString> AncestorNames;
	TArray<FSPTextureBinding> Textures;
	TArray<FSPParameterValue> Scalars;
	TArray<FSPVectorValue> Vectors;
	EWuWaFamily WuWaFamily;
	TArray<FSPBoolValue> Switches;

	FSPMaterialSpec();
	const FSPTextureBinding* FindBinding(ESPTextureRole Role) const;
	bool GetScalar(const char* Name, float& OutValue) const;
	bool GetVector(const char* Name, FLinearColor& OutValue) const;
	bool GetSwitch(const char* Name, bool& OutValue) const;
};

FString SPNormalizeParameterName(const char* Name);
bool SPIsMobileParameterName(const char* Name);
bool SPClassifyMasterName(const char* AncestorName, ESPMasterKind& OutKind);
ESPTextureRole SPClassifyTextureRole(const char* ParameterName, const char* TextureName);
bool SPIsSilverPalaceSignature(const TArray<FString>& AncestorNames, const TArray<FString>& TextureParamNames, ESPMasterKind& OutKind);
bool SPIsMaskedBlend(EBlendMode Mode);
bool SPIsRootReferenceRoleAllowed(ESPMasterKind Master, ESPTextureRole Role);
const char* SPMasterKindName(ESPMasterKind Kind);
const char* SPTextureRoleName(ESPTextureRole Role);
const char* SPBlendModeName(EBlendMode Mode);
void SPWriteMaterialJson(const FSPMaterialSpec& Spec, const char* ClassName, const char* ParentPath, FString& OutJson);

bool WuWaIsMaterialSignature(const TArray<FString>& AncestorNames, const TArray<FString>& TextureParamNames);
ESPTextureRole WuWaClassifyTextureRole(const char* ParameterName, const char* TextureName);
void WuWaAssignRoles(FSPMaterialSpec& Spec);
EWuWaFamily WuWaClassifyFamily(const FSPMaterialSpec& Spec);
bool WuWaHairFeaturesEnabled(const FSPMaterialSpec& Spec, EWuWaFamily Family, bool HasHairUv, bool HasSignal);
const char* WuWaFamilyName(EWuWaFamily Family);

#endif // __SILVER_PALACE_MATERIAL_SPEC_H__
