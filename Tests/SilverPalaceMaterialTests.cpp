#include "Core.h"
#include "UnCore.h"
#include "UnObject.h"
#include "UnrealMaterial/UnMaterial.h"
#include "UnrealMaterial/UnMaterial3.h"
#include "UnrealMaterial/SilverPalaceMaterialSpec.h"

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
	CHECK(SPClassifyTextureRole("UnknownParam", "T_Unknown") == ESPTextureRole::None);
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

void TestSilverPalaceMaterial()
{
	TestSPSpecNormalizationAndRoles();
	TestSPSignatureAndGeneric();
	TestSPMaterialSpecJsonAndLookup();
}
