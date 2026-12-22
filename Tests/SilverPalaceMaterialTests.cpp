#include "Core.h"
#include "UnCore.h"
#include "UnObject.h"
#include "UnrealMaterial/UnMaterial.h"
#include "UnrealMaterial/UnMaterial3.h"
#include "UnrealMaterial/SilverPalaceMaterialSpec.h"
#include "UnrealMaterial/SilverPalaceMaterial.h"

#include "TestHarness.h"

static void TestSPSpecNormalizationAndRoles()
{
	CHECK_STR(*SPNormalizeParameterName("  MRA   Map  "), "mra map");
	CHECK(SPIsMobileParameterName("?Mobile?Drop Scale"));
	CHECK(SPIsMobileParameterName(" ?mobile?Rain Drop Tex "));
	CHECK(!SPIsMobileParameterName("MRA Map"));

	ESPMasterKind Kind = ESPMasterKind::Unknown;
	CHECK(SPClassifyMasterName("MIT_CharacterPBR_EmissiveFire_MaskShadow_Glitter", Kind));
	CHECK(Kind == ESPMasterKind::CharacterPBR);
	CHECK(SPClassifyMasterName("MIT_Skin_EmissiveFire", Kind));
	CHECK(Kind == ESPMasterKind::Skin);
	CHECK(SPClassifyMasterName("M_NewHair", Kind));
	CHECK(Kind == ESPMasterKind::NewHair);
	CHECK(SPClassifyMasterName("MIT_Face", Kind));
	CHECK(Kind == ESPMasterKind::Face);
	CHECK(SPClassifyMasterName("M_NewReactor", Kind));
	CHECK(Kind == ESPMasterKind::Reactor);
	CHECK(SPClassifyMasterName("MIT_GeneralReactor_FlowLight", Kind));
	CHECK(Kind == ESPMasterKind::Reactor);
	CHECK(SPClassifyMasterName("MIT_GeneralReactor", Kind));
	CHECK(Kind == ESPMasterKind::Reactor);
	CHECK_STR(SPMasterKindName(ESPMasterKind::Reactor), "reactor");
	CHECK(SPClassifyMasterName("M_EyeMatcap", Kind));
	CHECK(Kind == ESPMasterKind::EyeMatcap);
	CHECK(SPClassifyMasterName("MIT_EyeLenses", Kind));
	CHECK(Kind == ESPMasterKind::EyeLens);
	CHECK(SPClassifyMasterName("M_IrisRing", Kind));
	CHECK(Kind == ESPMasterKind::IrisRing);
	CHECK(SPClassifyMasterName("M_Eye", Kind));
	CHECK(Kind == ESPMasterKind::Eye);
	CHECK(SPClassifyMasterName("M_CrystalShoes", Kind));
	CHECK(Kind == ESPMasterKind::CrystalShoes);
	CHECK(SPClassifyMasterName("M_HairFire2_Large", Kind));
	CHECK(Kind == ESPMasterKind::HairFire);
	CHECK(!SPClassifyMasterName("MI_Unknown", Kind));
	CHECK(SPClassifyMasterName("M_CrystalShoes", Kind));
	CHECK(Kind == ESPMasterKind::CrystalShoes);
	CHECK(SPClassifyMasterName("M_HairFire2_Large", Kind));
	CHECK(Kind == ESPMasterKind::HairFire);
	CHECK(!SPClassifyMasterName("M_Surface", Kind));
	CHECK(!SPClassifyMasterName("M_Eyebrow", Kind));
	CHECK(!SPClassifyMasterName("MI_Skinny", Kind));

	CHECK(SPClassifyTextureRole("BaseMap", "T_X_D") == ESPTextureRole::BaseMap);
	CHECK(SPClassifyTextureRole("Diffuse", "T_X_D") == ESPTextureRole::BaseMap);
	CHECK(SPClassifyTextureRole("NormalMap", "T_X_N") == ESPTextureRole::NormalMap);
	CHECK(SPClassifyTextureRole("MRA Map", "T_X_MRA") == ESPTextureRole::MraMap);
	CHECK(SPClassifyTextureRole("Skin Mask", "T_X_MRA") == ESPTextureRole::MraMap);
	CHECK(SPClassifyTextureRole("Lighting Blend Mask", "T_X_LB") == ESPTextureRole::LightingBlendMask);
	CHECK(SPClassifyTextureRole("Anisotropy Mask", "T_X_Aniso") == ESPTextureRole::AnisotropyMask);
	CHECK(SPClassifyTextureRole("Wet Mask", "T_X_Wet") == ESPTextureRole::WetMask);
	CHECK(SPClassifyTextureRole("Emissive Fire Mask", "T_X_EFMask") == ESPTextureRole::EmissiveFireMask);
	CHECK(SPClassifyTextureRole("Glitter Mask", "T_X_GlitterMask") == ESPTextureRole::GlitterMask);
	CHECK(SPClassifyTextureRole("Glitter Texture", "T_Glitter_1") == ESPTextureRole::GlitterTexture);
	CHECK(SPClassifyTextureRole("Distortion Map", "T_Lava_Noise") == ESPTextureRole::DistortionMap);
	CHECK(SPClassifyTextureRole("Drips Tex", "T_Drip_05") == ESPTextureRole::DripsTex);
	CHECK(SPClassifyTextureRole("?Mobile?Rain Drop Tex", "T_Common_Rainy_MobileDrop002_DropMC") == ESPTextureRole::RainDrop);
	CHECK(SPClassifyTextureRole("M_Gradient", "T_FX_Fire") == ESPTextureRole::HairGradient);
	CHECK(SPClassifyTextureRole("Hair Mask", "T_HairMask") == ESPTextureRole::HairMask);
	CHECK(SPClassifyTextureRole("Crown Light", "T_CrownLight") == ESPTextureRole::CrownLight);
	CHECK(SPClassifyTextureRole("Jitter Normal", "T_Jitter_Combined_N") == ESPTextureRole::JitterNormal);
	CHECK(SPClassifyTextureRole("Hair Shadow Noise", "T_HairShadowNoise") == ESPTextureRole::HairShadowNoise);
	CHECK(SPClassifyTextureRole("Face Line", "T_NPC_C_FaceLine_002") == ESPTextureRole::FaceLine);
	CHECK(SPClassifyTextureRole("?Mobile?DropMatcap", "T_Matcap_57") == ESPTextureRole::Matcap);
	CHECK(SPClassifyTextureRole("Flowmap", "T_Flow") == ESPTextureRole::FlowMap);
	CHECK(SPClassifyTextureRole("Central Tex", "T_gravity") == ESPTextureRole::ReactorCentralTex);
	CHECK(SPClassifyTextureRole("Refraction Map", "T_Noise_2") == ESPTextureRole::ReactorRefractionMap);
	CHECK(SPClassifyTextureRole("FlowLight_ColorTex", "T_FX_Noise_402") == ESPTextureRole::ReactorFlowColor);
	CHECK(SPClassifyTextureRole("FlowLight_Mask", "T_FX_Reactor_FlowLight_01") == ESPTextureRole::ReactorFlowMask);
	CHECK_STR(SPTextureRoleName(ESPTextureRole::ReactorCentralTex), "reactor_central_tex");
	CHECK_STR(SPTextureRoleName(ESPTextureRole::ReactorRefractionMap), "reactor_refraction_map");
	CHECK_STR(SPTextureRoleName(ESPTextureRole::ReactorFlowColor), "reactor_flow_color");
	CHECK_STR(SPTextureRoleName(ESPTextureRole::ReactorFlowMask), "reactor_flow_mask");
	CHECK(!SPIsRootReferenceRoleAllowed(ESPMasterKind::Reactor, ESPTextureRole::ReactorCentralTex));
	CHECK(SPClassifyTextureRole("UnknownParam", "T_Unknown") == ESPTextureRole::None);
	// WuWa auxiliary parameters reference default _D/_N textures; they must not steal roles.
	CHECK(SPClassifyTextureRole("MainTex", "T_R2T1AnnaMd10011Cloth01_D") == ESPTextureRole::BaseMap);
	CHECK(SPClassifyTextureRole("Second_RGB", "T_DefaultColorWhite_D") == ESPTextureRole::None);
	CHECK(SPClassifyTextureRole("TypeMask", "T_R2T1AnnaMd10011Cloth01_FTM") == ESPTextureRole::None);
	CHECK(SPClassifyTextureRole("RegionIDTex", "T_R2T1AnnaMd10011Cloth01_RGID") == ESPTextureRole::None);
	CHECK(SPClassifyTextureRole("Ramp", "T_R2T1AnnaMd10011_Skin") == ESPTextureRole::None);
	CHECK(SPClassifyTextureRole("R_Noise_A_Mask", "T_DefaultMaskGreen_M") == ESPTextureRole::None);
	CHECK(SPClassifyTextureRole("Normal_Roughness_Metallic", "T_R2T1AnnaMd10011Cloth01_N") == ESPTextureRole::NormalMap);
	CHECK(SPClassifyTextureRole("BaseMap_Backface", "T_Back_D") == ESPTextureRole::None);
	CHECK(SPClassifyTextureRole("MRA Map_Backface", "T_Back_MRA") == ESPTextureRole::None);
	CHECK(SPClassifyTextureRole("NormalMap2", "T_Extra_N") == ESPTextureRole::None);
	CHECK(SPClassifyTextureRole("firetex", "T_FX_FireAll") == ESPTextureRole::EmissiveFireMask);
	CHECK(SPClassifyTextureRole("noise", "T_FX_Fire2_0_Noise") == ESPTextureRole::DistortionMap);
	CHECK(!SPIsRootReferenceRoleAllowed(ESPMasterKind::Face, ESPTextureRole::FaceLine));
	CHECK(!SPIsRootReferenceRoleAllowed(ESPMasterKind::Face, ESPTextureRole::Matcap));
	CHECK(!SPIsRootReferenceRoleAllowed(ESPMasterKind::Face, ESPTextureRole::GlitterMask));
	CHECK(SPIsRootReferenceRoleAllowed(ESPMasterKind::NewHair, ESPTextureRole::HairGradient));
	CHECK(!SPIsRootReferenceRoleAllowed(ESPMasterKind::NewHair, ESPTextureRole::Matcap));
	CHECK(SPIsRootReferenceRoleAllowed(ESPMasterKind::CrystalShoes, ESPTextureRole::GlitterTexture));
	CHECK(!SPIsRootReferenceRoleAllowed(ESPMasterKind::Skin, ESPTextureRole::Matcap));
}

static void TestSPSignatureAndGeneric()
{
	ESPMasterKind Kind = ESPMasterKind::Unknown;
	TArray<FString> Anc;
	TArray<FString> Params;
	Params.Add("BaseMap");
	CHECK(!SPIsSilverPalaceSignature(Anc, Params, Kind));
	Params.Add("MRA Map");
	CHECK(SPIsSilverPalaceSignature(Anc, Params, Kind));
	CHECK(Kind == ESPMasterKind::Generic);

	TArray<FString> KnownAnc;
	KnownAnc.Add("M_CharacterPBR");
	TArray<FString> NoParams;
	CHECK(SPIsSilverPalaceSignature(KnownAnc, NoParams, Kind));
	CHECK(Kind == ESPMasterKind::CharacterPBR);

	TArray<FString> OtherAnc;
	OtherAnc.Add("M_OtherGameMaterial");
	TArray<FString> OtherParams;
	OtherParams.Add("Foo");
	OtherParams.Add("Bar");
	CHECK(!SPIsSilverPalaceSignature(OtherAnc, OtherParams, Kind));

	TArray<FString> LbParams;
	LbParams.Add("Lighting Blend Mask");
	LbParams.Add("Wet Mask");
	CHECK(SPIsSilverPalaceSignature(Anc, LbParams, Kind));
	CHECK(Kind == ESPMasterKind::Generic);

	TArray<FString> GenericPairs;
	GenericPairs.Add("BaseMap");
	GenericPairs.Add("NormalMap");
	CHECK(!SPIsSilverPalaceSignature(Anc, GenericPairs, Kind));

	TArray<FString> BaseColorNormal;
	BaseColorNormal.Add("BaseColor");
	BaseColorNormal.Add("Normal");
	CHECK(!SPIsSilverPalaceSignature(Anc, BaseColorNormal, Kind));

	TArray<FString> BasePlusMra;
	BasePlusMra.Add("BaseMap");
	BasePlusMra.Add("MRA Map");
	CHECK(SPIsSilverPalaceSignature(Anc, BasePlusMra, Kind));
	CHECK(Kind == ESPMasterKind::Generic);
}

static void TestSPMaterialSpecJsonAndLookup()
{
	FSPMaterialSpec Spec;
	Spec.MasterKind = ESPMasterKind::CharacterPBR;
	Spec.BlendMode = BLEND_Masked;
	Spec.bTwoSided = true;
	Spec.bIsMasked = true;
	Spec.OpacityMaskClipValue = 0.35f;
	Spec.AncestorNames.Add("M_CharacterPBR");
	Spec.AncestorNames.Add("MI_Test");

	int Idx = Spec.Textures.AddDefaulted();
	FSPTextureBinding& B = Spec.Textures[Idx];
	B.ParameterName = "basemap";
	B.TextureName = "T_Base";
	B.Texture = NULL;
	B.Role = ESPTextureRole::BaseMap;
	Idx = Spec.Textures.AddDefaulted();
	FSPTextureBinding& B2 = Spec.Textures[Idx];
	B2.ParameterName = "mra map";
	B2.TextureName = "T_MRA";
	B2.Texture = NULL;
	B2.Role = ESPTextureRole::MraMap;

	Idx = Spec.Scalars.AddDefaulted();
	FSPParameterValue& S1 = Spec.Scalars[Idx];
	S1.Name = "roughness";
	S1.Value = 0.75f;
	Idx = Spec.Scalars.AddDefaulted();
	FSPParameterValue& S2 = Spec.Scalars[Idx];
	S2.Name = "weird \"\\ name";
	S2.Value = 1.25f;

	Idx = Spec.Vectors.AddDefaulted();
	FSPVectorValue& V = Spec.Vectors[Idx];
	V.Name = "fire color 1";
	V.Value.Set(0.1f, 0.2f, 0.3f, 1.0f);

	CHECK(Spec.FindBinding(ESPTextureRole::BaseMap) != NULL);
	CHECK_STR(*Spec.FindBinding(ESPTextureRole::BaseMap)->TextureName, "T_Base");
	CHECK(Spec.FindBinding(ESPTextureRole::MraMap) != NULL);
	CHECK(Spec.FindBinding(ESPTextureRole::WetMask) == NULL);
	float Val = 0.0f;
	CHECK(Spec.GetScalar("Roughness", Val));
	CHECK(fabsf(Val - 0.75f) < 1e-5f);
	CHECK(Spec.GetScalar("MISSING", Val) == false);
	FLinearColor C;
	CHECK(Spec.GetVector("Fire Color 1", C));
	CHECK(fabsf(C.R - 0.1f) < 1e-5f && fabsf(C.B - 0.3f) < 1e-5f);

	// Mobile-only scalar/vector fallback, then non-mobile preference.
	Idx = Spec.Scalars.AddDefaulted();
	Spec.Scalars[Idx].Name = "?Mobile?Drop Scale";
	Spec.Scalars[Idx].Value = 0.2f;
	CHECK(Spec.GetScalar("Drop Scale", Val));
	CHECK(fabsf(Val - 0.2f) < 1e-5f);
	Idx = Spec.Scalars.AddDefaulted();
	Spec.Scalars[Idx].Name = "Drop Scale";
	Spec.Scalars[Idx].Value = 0.5f;
	CHECK(Spec.GetScalar("Drop Scale", Val));
	CHECK(fabsf(Val - 0.5f) < 1e-5f);
	Idx = Spec.Vectors.AddDefaulted();
	Spec.Vectors[Idx].Name = "?Mobile?Drop Tilling&Offset";
	Spec.Vectors[Idx].Value.Set(11.0f, 9.0f, 0.0f, 0.0f);
	CHECK(Spec.GetVector("Drop Tilling&Offset", C));
	CHECK(fabsf(C.R - 11.0f) < 1e-5f && fabsf(C.G - 9.0f) < 1e-5f);

	FString Json;
	SPWriteMaterialJson(Spec, "MaterialInstanceConstant", "/Game/Test/Mat", Json);
	CHECK(Json.Len() > 0);
	CHECK(strstr(*Json, "\"formatVersion\":1") != NULL);
	CHECK(strstr(*Json, "\"master\":\"character_pbr\"") != NULL);
	CHECK(strstr(*Json, "\"blendMode\":\"masked\"") != NULL);
	CHECK(strstr(*Json, "\"twoSided\":true") != NULL);
	CHECK(strstr(*Json, "\"opacityMaskClipValue\":0.35") != NULL);
	CHECK(strstr(*Json, "\"basemap\":\"T_Base\"") != NULL);
	CHECK(strstr(*Json, "\"base_map\":\"T_Base\"") != NULL);
	CHECK(strstr(*Json, "\"mra_map\":\"T_MRA\"") != NULL);
	CHECK(strstr(*Json, "\"roughness\":0.75") != NULL);
	CHECK(strstr(*Json, "weird \\\"\\\\ name") != NULL);
	CHECK(strstr(*Json, "\"fire color 1\":[0.1,0.2,0.3,1]") != NULL);
}

#if UNREAL4
// Tests construct transient UMaterial3/UMaterialInstanceConstant objects to exercise
// the resolver chain; UnTexture4.cpp is not part of the minimal test target.
void UMaterial3::Serialize(FArchive& Ar) {}
void UMaterial3::PostLoad() {}

static void SPTestAddTextureParam(UMaterialInstanceConstant* MI, const char* Name)
{
	int Idx = MI->TextureParameterValues.AddDefaulted();
	MI->TextureParameterValues[Idx].ParameterInfo.Name = Name;
	MI->TextureParameterValues[Idx].ParameterValue = NULL;
}

static void SPTestAddScalarParam(UMaterialInstanceConstant* MI, const char* Name, float Value)
{
	int Idx = MI->ScalarParameterValues.AddDefaulted();
	MI->ScalarParameterValues[Idx].ParameterInfo.Name = Name;
	MI->ScalarParameterValues[Idx].ParameterValue = Value;
}

static void SPTestAddVectorParam(UMaterialInstanceConstant* MI, const char* Name, float R, float G, float B, float A)
{
	int Idx = MI->VectorParameterValues.AddDefaulted();
	MI->VectorParameterValues[Idx].ParameterInfo.Name = Name;
	MI->VectorParameterValues[Idx].ParameterValue.Set(R, G, B, A);
}

static UMaterial3* SPTestNewRoot(const char* Name)
{
	UMaterial3* Root = new UMaterial3;
	Root->Package = NULL;
	Root->Name = Name;
	Root->Outer = NULL;
	Root->BlendMode = BLEND_Opaque;
	Root->TwoSided = false;
	Root->bIsMasked = false;
	Root->OpacityMaskClipValue = 0.333f;
	return Root;
}

static UMaterialInstanceConstant* SPTestNewMI(const char* Name, UUnrealMaterial* Parent)
{
	UMaterialInstanceConstant* MI = new UMaterialInstanceConstant;
	MI->Package = NULL;
	MI->Name = Name;
	MI->Outer = NULL;
	MI->Parent = Parent;
	return MI;
}

static void TestSPResolverChainActivationAndPrecedence()
{
	SPResetMaterialCache();

	// Unrelated leaf names containing SP master words must NOT activate SP just
	// from the leaf material-instance name.
	UMaterial3* UnrelatedRoot = SPTestNewRoot("M_UnrelatedBase");
	UMaterialInstanceConstant* UnrelatedLeaf = SPTestNewMI("MI_Weapon_Skin_Blue", UnrelatedRoot);
	CHECK(SPResolveMaterial(UnrelatedLeaf) == NULL);
	SPTestAddTextureParam(UnrelatedLeaf, "BaseMap");
	SPResetMaterialCache();
	CHECK(SPResolveMaterial(UnrelatedLeaf) == NULL);
	SPTestAddTextureParam(UnrelatedLeaf, "MRA Map");
	SPResetMaterialCache();
	const FSPMaterialSpec* GenericSpec = SPResolveMaterial(UnrelatedLeaf);
	CHECK(GenericSpec != NULL);
	if (GenericSpec)
	{
		CHECK(GenericSpec->MasterKind == ESPMasterKind::Generic);
		CHECK(GenericSpec->FindBinding(ESPTextureRole::BaseMap) != NULL);
		CHECK(GenericSpec->FindBinding(ESPTextureRole::MraMap) != NULL);
	}
	SPResetMaterialCache();
	delete UnrelatedLeaf;
	delete UnrelatedRoot;

	SPResetMaterialCache();
	UMaterial3* Root = SPTestNewRoot("M_CharacterPBR");
	Root->BlendMode = BLEND_Masked;
	UMaterialInstanceConstant* Mid = SPTestNewMI("MIT_CharacterPBR", Root);
	SPTestAddScalarParam(Mid, "Roughness", 0.25f);
	SPTestAddTextureParam(Mid, "BaseMap");
	UMaterialInstanceConstant* Leaf = SPTestNewMI("MI_Prop_Face_Glass", Mid);
	SPTestAddTextureParam(Leaf, "MRA Map");
	SPTestAddScalarParam(Leaf, "Roughness", 0.75f);
	SPTestAddScalarParam(Leaf, "?Mobile?Drop Scale", 0.2f);
	SPTestAddVectorParam(Leaf, "?Mobile?Drop Tilling&Offset", 11.0f, 9.0f, 0.0f, 0.0f);
	Leaf->BasePropertyOverrides.bOverride_BlendMode = true;
	Leaf->BasePropertyOverrides.BlendMode = BLEND_Translucent;
	Leaf->BasePropertyOverrides.bOverride_TwoSided = true;
	Leaf->BasePropertyOverrides.TwoSided = true;
	Leaf->BasePropertyOverrides.bOverride_OpacityMaskClipValue = true;
	Leaf->BasePropertyOverrides.OpacityMaskClipValue = 0.4f;
	const FSPMaterialSpec* Spec = SPResolveMaterial(Leaf);
	CHECK(Spec != NULL);
	if (Spec)
	{
		CHECK(Spec->MasterKind == ESPMasterKind::CharacterPBR);
		CHECK(Spec->BlendMode == BLEND_Translucent);
		CHECK(Spec->bTwoSided);
		CHECK(fabsf(Spec->OpacityMaskClipValue - 0.4f) < 1e-5f);
		float Value = 0.0f;
		CHECK(Spec->GetScalar("Roughness", Value));
		CHECK(fabsf(Value - 0.75f) < 1e-5f);
		CHECK(Spec->GetScalar("Drop Scale", Value));
		CHECK(fabsf(Value - 0.2f) < 1e-5f);
		FLinearColor Vec;
		CHECK(Spec->GetVector("Drop Tilling&Offset", Vec));
		CHECK(fabsf(Vec.R - 11.0f) < 1e-5f && fabsf(Vec.G - 9.0f) < 1e-5f);
		CHECK(Spec->FindBinding(ESPTextureRole::BaseMap) != NULL);
		CHECK(Spec->FindBinding(ESPTextureRole::MraMap) != NULL);
	}
	SPResetMaterialCache();
	delete Leaf;
	delete Mid;
	delete Root;

	// GeneralReactor/FlowLight materials (e.g. Munin Body01_C) must resolve as
	// structured SP materials instead of falling through to legacy heuristics.
	SPResetMaterialCache();
	UMaterial3* ReactorRoot = SPTestNewRoot("M_NewReactor");
	ReactorRoot->BlendMode = BLEND_Masked;
	UMaterialInstanceConstant* ReactorMid = SPTestNewMI("MIT_GeneralReactor_FlowLight", ReactorRoot);
	UMaterialInstanceConstant* ReactorLeaf = SPTestNewMI("MI_Munin_Reactor_Test", ReactorMid);
	SPTestAddTextureParam(ReactorLeaf, "Central Tex");
	SPTestAddTextureParam(ReactorLeaf, "Refraction Map");
	SPTestAddTextureParam(ReactorLeaf, "FlowLight_ColorTex");
	SPTestAddTextureParam(ReactorLeaf, "FlowLight_Mask");
	SPTestAddVectorParam(ReactorLeaf, "Center Color Tint", 0.37f, 0.33f, 1.0f, 1.0f);
	const FSPMaterialSpec* ReactorSpec = SPResolveMaterial(ReactorLeaf);
	CHECK(ReactorSpec != NULL);
	if (ReactorSpec)
	{
		CHECK(ReactorSpec->MasterKind == ESPMasterKind::Reactor);
		CHECK(ReactorSpec->FindBinding(ESPTextureRole::ReactorCentralTex) != NULL);
		CHECK(ReactorSpec->FindBinding(ESPTextureRole::ReactorRefractionMap) != NULL);
		CHECK(ReactorSpec->FindBinding(ESPTextureRole::ReactorFlowColor) != NULL);
		CHECK(ReactorSpec->FindBinding(ESPTextureRole::ReactorFlowMask) != NULL);
		CHECK(ReactorSpec->bIsMasked);
	}
	SPResetMaterialCache();
	delete ReactorLeaf;
	delete ReactorMid;
	delete ReactorRoot;
}
#endif

void TestSilverPalaceMaterial()
{
	TestSPSpecNormalizationAndRoles();
	TestSPSignatureAndGeneric();
	TestSPMaterialSpecJsonAndLookup();
#if UNREAL4
	TestSPResolverChainActivationAndPrecedence();
#endif
}
