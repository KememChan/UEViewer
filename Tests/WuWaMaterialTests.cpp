#include "Core.h"
#include "UnCore.h"
#include "UnObject.h"
#include "UnrealMaterial/UnMaterial.h"
#include "UnrealMaterial/UnMaterial3.h"
#include "UnrealMaterial/SilverPalaceMaterialSpec.h"
#include "UnrealMaterial/SilverPalaceMaterial.h"
#include "TestHarness.h"

static void TestWuWaSpecHelpers()
{
    CHECK_STR(WuWaFamilyName(EWuWaFamily::Body), "body");
    CHECK_STR(WuWaFamilyName(EWuWaFamily::Effect), "effect");
    CHECK(WuWaClassifyTextureRole("MainTex", "T_X_D") == ESPTextureRole::BaseMap);
    CHECK(WuWaClassifyTextureRole("Normal_Roughness_Metallic", "T_X_N") == ESPTextureRole::NormalMap);
    CHECK(WuWaClassifyTextureRole("TypeMask", "T_X_FTM") == ESPTextureRole::TypeMask);
    CHECK(WuWaClassifyTextureRole("RegionIDTex", "T_X_RGID") == ESPTextureRole::RegionId);
    CHECK(WuWaClassifyTextureRole("Ramp", "T_Skin") == ESPTextureRole::Ramp);
    CHECK(WuWaClassifyTextureRole("MatCapTex", "T_MC") == ESPTextureRole::Matcap);
    CHECK(WuWaClassifyTextureRole("MaskTex", "T_Face_SDF") == ESPTextureRole::SignalMask);
    CHECK(WuWaClassifyTextureRole("HairUVMap", "T_Hair_HN") == ESPTextureRole::HairUv);
    CHECK(WuWaClassifyTextureRole("EM", "T_Eye_EM") == ESPTextureRole::EyeEm);
    CHECK(WuWaClassifyTextureRole("HeightLightMap", "T_Eye_EG") == ESPTextureRole::EyeHighlight);
    CHECK(WuWaClassifyTextureRole("Second_RGB", "T_Second_D") == ESPTextureRole::SecondMap);
    CHECK(WuWaClassifyTextureRole("R_Noise_A_Mask", "T_Mask") == ESPTextureRole::NoiseMask);
    CHECK(WuWaClassifyTextureRole("Down01_FX", "T_Down01_FX") == ESPTextureRole::FxMap);
    CHECK(WuWaClassifyTextureRole("DetailTex", "T_Detail") == ESPTextureRole::DetailMap);
    CHECK(WuWaClassifyTextureRole("DissolveTex", "T_Dissolve") == ESPTextureRole::DissolveMap);

    FSPMaterialSpec Spec;
    Spec.MasterKind = ESPMasterKind::Wuwa;
    Spec.AncestorNames.Add("M_CharV2_Com");
    Spec.Textures.AddDefaulted();
    Spec.Textures[0].ParameterName = "maintex";
    Spec.Textures[0].TextureName = "T_Body_D";
    Spec.Textures.AddDefaulted();
    Spec.Textures[1].ParameterName = "typemask";
    Spec.Textures[1].TextureName = "T_Body_FTM";
    Spec.Textures.AddDefaulted();
    Spec.Textures[2].ParameterName = "normal_roughness_metallic";
    Spec.Textures[2].TextureName = "T_Body_N";
    Spec.Textures.AddDefaulted();
    Spec.Textures[3].ParameterName = "regionidtex";
    Spec.Textures[3].TextureName = "T_Body_RGID";
    WuWaAssignRoles(Spec);
    CHECK(Spec.FindBinding(ESPTextureRole::BaseMap) != NULL);
    CHECK(Spec.FindBinding(ESPTextureRole::TypeMask) != NULL);
    CHECK(Spec.FindBinding(ESPTextureRole::RegionId) != NULL);
    CHECK(WuWaClassifyFamily(Spec) == EWuWaFamily::Body);
    Spec.Switches.AddDefaulted();
    Spec.Switches[0].Name = "UsePBR";
    Spec.Switches[0].Value = true;
    bool Out = false;
    CHECK(Spec.GetSwitch("usepbr", Out) && Out);

    FString Json;
    SPWriteMaterialJson(Spec, "MaterialInstanceConstant", "/Game/Parent", Json);
    CHECK(strstr(*Json, "\"formatVersion\":2") != NULL);
    CHECK(strstr(*Json, "\"master\":\"wuwa\"") != NULL);
    CHECK(strstr(*Json, "\"wuwaFamily\":\"body\"") != NULL);
    CHECK(strstr(*Json, "\"switches\":{") != NULL);
    CHECK(strstr(*Json, "\"usepbr\":true") != NULL);
    CHECK(strstr(*Json, "\"type_mask\":\"T_Body_FTM\"") != NULL);
    CHECK(strstr(*Json, "\"region_id\":\"T_Body_RGID\"") != NULL);

    FSPMaterialSpec SPSpec;
    SPSpec.MasterKind = ESPMasterKind::CharacterPBR;
    FString SPJson;
    SPWriteMaterialJson(SPSpec, "MaterialInstanceConstant", "", SPJson);
    CHECK(strstr(*SPJson, "\"formatVersion\":1") != NULL);
    CHECK(strstr(*SPJson, "wuwaFamily") == NULL);
}

static void AddWuWaTex(FSPMaterialSpec& Spec, const char* Param, const char* Tex)
{
    int Index = Spec.Textures.AddDefaulted();
    Spec.Textures[Index].ParameterName = Param;
    Spec.Textures[Index].TextureName = Tex;
}

static void TestWuWaSignature()
{
    TArray<FString> Anc;
    TArray<FString> Tex;
    Anc.Add("M_CharV2_Com");
    CHECK(WuWaIsMaterialSignature(Anc, Tex));
    Anc[0] = "M_Char_Eye";
    CHECK(WuWaIsMaterialSignature(Anc, Tex));
    Anc[0] = "M_CharacterOutline";
    CHECK(WuWaIsMaterialSignature(Anc, Tex));
    Anc[0] = "M_WriteStencil";
    CHECK(WuWaIsMaterialSignature(Anc, Tex));
    Anc[0] = "M_Weapon_Test";
    CHECK(!WuWaIsMaterialSignature(Anc, Tex));
    Anc.Empty();

    Tex.Add("MainTex");
    CHECK(!WuWaIsMaterialSignature(Anc, Tex));
    Tex.Add("TypeMask");
    CHECK(WuWaIsMaterialSignature(Anc, Tex));
    Tex[1] = "Ramp";
    CHECK(WuWaIsMaterialSignature(Anc, Tex));
    Tex[1] = "MaskTex";
    CHECK(WuWaIsMaterialSignature(Anc, Tex));
    Tex[1] = "HairUVMap";
    CHECK(WuWaIsMaterialSignature(Anc, Tex));
    Tex[1] = "DetailTex";
    CHECK(WuWaIsMaterialSignature(Anc, Tex));
    Tex[1] = "DissolveTex";
    CHECK(WuWaIsMaterialSignature(Anc, Tex));
    Tex[1] = "Em";
    CHECK(WuWaIsMaterialSignature(Anc, Tex));
    Tex[1] = "HeightLightMap";
    CHECK(WuWaIsMaterialSignature(Anc, Tex));

    Tex.Empty();
    Tex.Add("TypeMask");
    Tex.Add("RegionIDTex");
    CHECK(WuWaIsMaterialSignature(Anc, Tex));
    Tex.Empty();
    Tex.Add("Second_RGB");
    Tex.Add("R_Noise_A_Mask");
    CHECK(WuWaIsMaterialSignature(Anc, Tex));

    Tex.Empty();
    Tex.Add("?Mobile?MainTex");
    Tex.Add("?Mobile?TypeMask");
    CHECK(WuWaIsMaterialSignature(Anc, Tex));
    Tex.Empty();
    Tex.Add("mobile MainTex");
    Tex.Add("mobile TypeMask");
    CHECK(WuWaIsMaterialSignature(Anc, Tex));
}

static void TestWuWaRolesAndSwitches()
{
    CHECK(WuWaClassifyTextureRole("Mask Tex", "T_Face") == ESPTextureRole::SignalMask);
    CHECK(WuWaClassifyTextureRole("Height Light Map", "T_Eye") == ESPTextureRole::EyeHighlight);
    CHECK(WuWaClassifyTextureRole("Hair UV Map", "T_Hair") == ESPTextureRole::HairUv);
    CHECK(WuWaClassifyTextureRole("R Noise A Mask", "T_Mask") == ESPTextureRole::NoiseMask);
    CHECK(WuWaClassifyTextureRole("?Mobile?TypeMask", "T_X_FTM") == ESPTextureRole::TypeMask);
    CHECK(WuWaClassifyTextureRole("?Mobile?EM", "T_Eye") == ESPTextureRole::EyeEm);

    CHECK(WuWaClassifyTextureRole("Aux", "T_X_D") == ESPTextureRole::BaseMap);
    CHECK(WuWaClassifyTextureRole("Aux", "T_X_N") == ESPTextureRole::NormalMap);
    CHECK(WuWaClassifyTextureRole("Aux", "T_X_RGID") == ESPTextureRole::RegionId);
    CHECK(WuWaClassifyTextureRole("Aux", "T_X_FTM") == ESPTextureRole::TypeMask);
    CHECK(WuWaClassifyTextureRole("Aux", "T_X_SDF") == ESPTextureRole::SignalMask);
    CHECK(WuWaClassifyTextureRole("Aux", "T_X_HM") == ESPTextureRole::SignalMask);
    CHECK(WuWaClassifyTextureRole("Aux", "T_X_HN") == ESPTextureRole::HairUv);
    CHECK(WuWaClassifyTextureRole("Aux", "T_X_EM") == ESPTextureRole::EyeEm);
    CHECK(WuWaClassifyTextureRole("Aux", "T_X_EG") == ESPTextureRole::EyeHighlight);

    FSPMaterialSpec Roles;
    AddWuWaTex(Roles, "?mobile?MainTex", "T_Mobile_D");
    AddWuWaTex(Roles, "MainTex", "T_Desktop_D");
    AddWuWaTex(Roles, "MainTex", "T_Leaf_D");
    WuWaAssignRoles(Roles);
    CHECK(Roles.FindBinding(ESPTextureRole::BaseMap) != NULL);
    if (Roles.FindBinding(ESPTextureRole::BaseMap))
        CHECK_STR(*Roles.FindBinding(ESPTextureRole::BaseMap)->TextureName, "T_Leaf_D");
    CHECK(Roles.Textures[0].Role == ESPTextureRole::None);
    CHECK(Roles.Textures[1].Role == ESPTextureRole::None);
    CHECK(Roles.Textures[2].Role == ESPTextureRole::BaseMap);

    FSPMaterialSpec PreferDesktop;
    AddWuWaTex(PreferDesktop, "MainTex", "T_Desktop_D");
    AddWuWaTex(PreferDesktop, "?mobile?MainTex", "T_Mobile_D");
    WuWaAssignRoles(PreferDesktop);
    CHECK(PreferDesktop.FindBinding(ESPTextureRole::BaseMap) != NULL);
    if (PreferDesktop.FindBinding(ESPTextureRole::BaseMap))
        CHECK_STR(*PreferDesktop.FindBinding(ESPTextureRole::BaseMap)->TextureName, "T_Desktop_D");
    CHECK(PreferDesktop.Textures[1].Role == ESPTextureRole::None);

    // Explicit parameter names beat later inherited root-default suffix guesses.
    FSPMaterialSpec PreferExplicit;
    AddWuWaTex(PreferExplicit, "MainTex", "T_Body_D");
    AddWuWaTex(PreferExplicit, "WC_CausticsTex", "T_DefaultColorWhite_D");
    AddWuWaTex(PreferExplicit, "CustomAux", "T_Last_D");
    WuWaAssignRoles(PreferExplicit);
    CHECK(PreferExplicit.FindBinding(ESPTextureRole::BaseMap) != NULL);
    if (PreferExplicit.FindBinding(ESPTextureRole::BaseMap))
        CHECK_STR(*PreferExplicit.FindBinding(ESPTextureRole::BaseMap)->TextureName, "T_Body_D");
    CHECK(PreferExplicit.Textures[1].Role == ESPTextureRole::None);
    CHECK(PreferExplicit.Textures[2].Role == ESPTextureRole::None);

    FSPMaterialSpec RootDefaultCollisions;
    AddWuWaTex(RootDefaultCollisions, "MainTexSwitchMap", "T_DefaultColorMainSwitchTex_D");
    AddWuWaTex(RootDefaultCollisions, "HairRamp", "T_RemapColor_V01");
    AddWuWaTex(RootDefaultCollisions, "MainTex", "T_Body_D");
    AddWuWaTex(RootDefaultCollisions, "Ramp", "T_Skin");
    WuWaAssignRoles(RootDefaultCollisions);
    CHECK(RootDefaultCollisions.FindBinding(ESPTextureRole::BaseMap) != NULL);
    if (RootDefaultCollisions.FindBinding(ESPTextureRole::BaseMap))
        CHECK_STR(*RootDefaultCollisions.FindBinding(ESPTextureRole::BaseMap)->TextureName, "T_Body_D");
    CHECK(RootDefaultCollisions.FindBinding(ESPTextureRole::Ramp) != NULL);
    if (RootDefaultCollisions.FindBinding(ESPTextureRole::Ramp))
        CHECK_STR(*RootDefaultCollisions.FindBinding(ESPTextureRole::Ramp)->TextureName, "T_Skin");
    CHECK(RootDefaultCollisions.Textures[0].Role == ESPTextureRole::None);
    CHECK(RootDefaultCollisions.Textures[1].Role == ESPTextureRole::None);

    FSPMaterialSpec SignalPriority;
    AddWuWaTex(SignalPriority, "sdf", "T_X_SDF");
    AddWuWaTex(SignalPriority, "MaskTex", "T_Hair_HM");
    WuWaAssignRoles(SignalPriority);
    CHECK(SignalPriority.FindBinding(ESPTextureRole::SignalMask) != NULL);
    if (SignalPriority.FindBinding(ESPTextureRole::SignalMask))
        CHECK_STR(*SignalPriority.FindBinding(ESPTextureRole::SignalMask)->TextureName, "T_Hair_HM");
    CHECK(SignalPriority.Textures[0].Role == ESPTextureRole::None);

    FSPMaterialSpec MobileOnly;
    AddWuWaTex(MobileOnly, "?mobile?TypeMask", "T_Mobile_FTM");
    WuWaAssignRoles(MobileOnly);
    CHECK(MobileOnly.FindBinding(ESPTextureRole::TypeMask) != NULL);

    FSPMaterialSpec Sw;
    Sw.Switches.AddDefaulted();
    Sw.Switches[0].Name = "?mobile?UsePBR";
    Sw.Switches[0].Value = true;
    Sw.Switches.AddDefaulted();
    Sw.Switches[1].Name = "UsePBR";
    Sw.Switches[1].Value = false;
    Sw.Switches.AddDefaulted();
    Sw.Switches[2].Name = "mobile UseHairHighlight";
    Sw.Switches[2].Value = true;
    bool Out = true;
    CHECK(Sw.GetSwitch("usepbr", Out));
    CHECK(!Out);
    CHECK(Sw.GetSwitch("UseHairHighlight", Out) && Out);
    CHECK(!Sw.GetSwitch("MissingSwitch", Out));
}

static void TestWuWaFamilyClassification()
{
    {
        FSPMaterialSpec S;
        S.MasterKind = ESPMasterKind::Wuwa;
        S.Name = "MI_Generic";
        S.AncestorNames.Add("M_Generic_Test");
        CHECK(WuWaClassifyFamily(S) == EWuWaFamily::Generic);
    }
    {
        FSPMaterialSpec S;
        S.MasterKind = ESPMasterKind::Wuwa;
        S.Name = "MI_Test";
        S.AncestorNames.Add("M_CharV2_Com");
        CHECK(WuWaClassifyFamily(S) == EWuWaFamily::Body);
        S.BlendMode = BLEND_Translucent;
        CHECK(WuWaClassifyFamily(S) == EWuWaFamily::Body);
    }
    {
        FSPMaterialSpec S;
        S.MasterKind = ESPMasterKind::Wuwa;
        S.Name = "MI_HairTest";
        S.AncestorNames.Add("M_CharV2_Com");
        AddWuWaTex(S, "HairUVMap", "T_Hair_HN");
        WuWaAssignRoles(S);
        CHECK(S.FindBinding(ESPTextureRole::HairUv) != NULL);
        CHECK(WuWaClassifyFamily(S) == EWuWaFamily::Hair);
    }
    {
        FSPMaterialSpec S;
        S.MasterKind = ESPMasterKind::Wuwa;
        S.Name = "MI_HairMask";
        S.AncestorNames.Add("M_CharV2_Com");
        AddWuWaTex(S, "MaskTex", "T_Hair_HM");
        WuWaAssignRoles(S);
        CHECK(WuWaClassifyFamily(S) == EWuWaFamily::Hair);
    }
    {
        // Root M_CharV2_Com defaults include HairUVMap/HairRamp/HairMaskChannel/
        // UseHairColorGradient for all character parts; those alone must not
        // classify cloth/body as hair.
        FSPMaterialSpec S;
        S.MasterKind = ESPMasterKind::Wuwa;
        S.Name = "MI_Cloth";
        S.AncestorNames.Add("M_CharV2_Com");
        S.AncestorNames.Add("MI_CharV2_Body");
        AddWuWaTex(S, "MainTex", "T_Cloth_D");
        AddWuWaTex(S, "HairUVMap", "T_DefaultColorWhite_Linear_D");
        AddWuWaTex(S, "HairRamp", "T_RemapColor_V01");
        int ScalarIdx = S.Scalars.AddDefaulted();
        S.Scalars[ScalarIdx].Name = "UseHairColorGradient";
        S.Scalars[ScalarIdx].Value = 0.5f;
        ScalarIdx = S.Scalars.AddDefaulted();
        S.Scalars[ScalarIdx].Name = "0_HairMaskChannel";
        S.Scalars[ScalarIdx].Value = 0.0f;
        WuWaAssignRoles(S);
        CHECK(S.FindBinding(ESPTextureRole::HairUv) != NULL);
        CHECK(WuWaClassifyFamily(S) == EWuWaFamily::Body);
        int SwitchIdx = S.Switches.AddDefaulted();
        S.Switches[SwitchIdx].Name = "UseUVGradient";
        S.Switches[SwitchIdx].Value = true;
        CHECK(WuWaClassifyFamily(S) == EWuWaFamily::Body);
    }
    {
        FSPMaterialSpec S;
        S.MasterKind = ESPMasterKind::Wuwa;
        S.Name = "MI_Bangs";
        S.AncestorNames.Add("M_CharV2_Com");
        CHECK(WuWaClassifyFamily(S) == EWuWaFamily::Hair);
    }
    {
        const char* HairSwitches[2] = { "UseHairHighlight", "UseHairVCGradient" };
        for (int i = 0; i < 2; i++)
        {
            FSPMaterialSpec S;
            S.MasterKind = ESPMasterKind::Wuwa;
            S.Name = "MI_CustomPart";
            S.AncestorNames.Add("M_CharV2_Com");
            S.AncestorNames.Add("MI_CharV2_Body");
            AddWuWaTex(S, "HairUVMap", "T_Hair_HN");
            int SwitchIdx = S.Switches.AddDefaulted();
            S.Switches[SwitchIdx].Name = HairSwitches[i];
            S.Switches[SwitchIdx].Value = true;
            CHECK(WuWaClassifyFamily(S) == EWuWaFamily::Hair);
        }
    }
    {
        FSPMaterialSpec S;
        S.MasterKind = ESPMasterKind::Wuwa;
        S.Name = "MI_DownWithSkinRamp";
        S.AncestorNames.Add("M_CharV2_Com");
        S.AncestorNames.Add("MI_CharV2_Body");
        int SwitchIdx = S.Switches.AddDefaulted();
        S.Switches[SwitchIdx].Name = "UseOnlySkinRampColor";
        S.Switches[SwitchIdx].Value = true;
        CHECK(WuWaClassifyFamily(S) == EWuWaFamily::Body);
    }
    {
        FSPMaterialSpec S;
        S.MasterKind = ESPMasterKind::Wuwa;
        S.Name = "MI_FaceTest";
        S.AncestorNames.Add("M_CharV2_Com");
        AddWuWaTex(S, "MaskTex", "T_Face_SDF");
        WuWaAssignRoles(S);
        CHECK(S.FindBinding(ESPTextureRole::SignalMask) != NULL);
        CHECK(WuWaClassifyFamily(S) == EWuWaFamily::Face);
    }
    {
        // Face stays face with root-style hair defaults and face switch.
        FSPMaterialSpec S;
        S.MasterKind = ESPMasterKind::Wuwa;
        S.Name = "MI_CustomSkin";
        S.AncestorNames.Add("M_CharV2_Com");
        S.AncestorNames.Add("MI_CharV2_Face");
        AddWuWaTex(S, "HairUVMap", "T_DefaultColorWhite_Linear_D");
        AddWuWaTex(S, "HairRamp", "T_RemapColor_V01");
        AddWuWaTex(S, "MaskTex", "T_Face_SDF");
        int ScalarIdx = S.Scalars.AddDefaulted();
        S.Scalars[ScalarIdx].Name = "UseHairColorGradient";
        S.Scalars[ScalarIdx].Value = 0.5f;
        int SwitchIdx = S.Switches.AddDefaulted();
        S.Switches[SwitchIdx].Name = "UseSDFShadow";
        S.Switches[SwitchIdx].Value = true;
        WuWaAssignRoles(S);
        CHECK(WuWaClassifyFamily(S) == EWuWaFamily::Face);
        CHECK(WuWaClassifyFamily(S) != EWuWaFamily::Hair);
    }
    {
        const char* FaceSwitches[3] = { "UseSDFShadow", "UseFaceRamp", "UseOnlySkinRampColor" };
        for (int i = 0; i < 3; i++)
        {
            FSPMaterialSpec S;
            S.MasterKind = ESPMasterKind::Wuwa;
            S.Name = "MI_SwitchTest";
            S.AncestorNames.Add("M_CharV2_Com");
            S.Switches.AddDefaulted();
            S.Switches[0].Name = FaceSwitches[i];
            S.Switches[0].Value = true;
            CHECK(WuWaClassifyFamily(S) == EWuWaFamily::Face);
        }
    }
    {
        FSPMaterialSpec S;
        S.MasterKind = ESPMasterKind::Wuwa;
        S.Name = "MI_EyeTest";
        S.AncestorNames.Add("M_Char_Eye");
        AddWuWaTex(S, "EM", "T_Eye_EM");
        AddWuWaTex(S, "HeightLightMap", "T_Eye_EG");
        WuWaAssignRoles(S);
        CHECK(WuWaClassifyFamily(S) == EWuWaFamily::Eye);
    }
    {
        FSPMaterialSpec S;
        S.MasterKind = ESPMasterKind::Wuwa;
        S.Name = "MI_EyeSdfBody";
        S.AncestorNames.Add("M_CharV2_Com");
        AddWuWaTex(S, "MaskTex", "T_Eye_SDF");
        WuWaAssignRoles(S);
        CHECK(S.FindBinding(ESPTextureRole::SignalMask) != NULL);
        CHECK(WuWaClassifyFamily(S) == EWuWaFamily::Body);
    }
    {
        FSPMaterialSpec S;
        S.MasterKind = ESPMasterKind::Wuwa;
        S.Name = "MI_Outline";
        S.AncestorNames.Add("M_CharacterOutline");
        CHECK(WuWaClassifyFamily(S) == EWuWaFamily::Outline);
    }
    {
        FSPMaterialSpec S;
        S.MasterKind = ESPMasterKind::Wuwa;
        S.Name = "MI_Hairol";
        S.AncestorNames.Add("M_Hairol_Default");
        CHECK(WuWaClassifyFamily(S) == EWuWaFamily::Outline);
    }
    {
        FSPMaterialSpec S;
        S.MasterKind = ESPMasterKind::Wuwa;
        S.Name = "MI_Stencil";
        S.AncestorNames.Add("M_WriteStencil");
        CHECK(WuWaClassifyFamily(S) == EWuWaFamily::Stencil);
    }
    {
        FSPMaterialSpec S;
        S.MasterKind = ESPMasterKind::Wuwa;
        S.Name = "MI_Weapon";
        S.AncestorNames.Add("M_Weapon_Test");
        AddWuWaTex(S, "MainTex", "T_Weapon_D");
        AddWuWaTex(S, "Normal_Roughness_Metallic", "T_Weapon_N");
        AddWuWaTex(S, "MatCapTex", "T_Weapon_MC");
        WuWaAssignRoles(S);
        CHECK(WuWaClassifyFamily(S) == EWuWaFamily::Weapon);
    }
    {
        FSPMaterialSpec S;
        S.MasterKind = ESPMasterKind::Wuwa;
        S.Name = "MI_Effect";
        S.AncestorNames.Add("M_Effect_Test");
        CHECK(WuWaClassifyFamily(S) == EWuWaFamily::Effect);
    }
    {
        FSPMaterialSpec S;
        S.MasterKind = ESPMasterKind::Wuwa;
        S.Name = "MI_GenericFx";
        S.AncestorNames.Add("M_Generic_Test");
        AddWuWaTex(S, "Down01_FX", "T_Down01_FX");
        WuWaAssignRoles(S);
        CHECK(S.FindBinding(ESPTextureRole::FxMap) != NULL);
        CHECK(WuWaClassifyFamily(S) == EWuWaFamily::Effect);
    }
    {
        FSPMaterialSpec S;
        S.MasterKind = ESPMasterKind::Wuwa;
        S.Name = "MI_GenericTranslucent";
        S.AncestorNames.Add("M_Generic_Test");
        S.BlendMode = BLEND_Translucent;
        CHECK(WuWaClassifyFamily(S) == EWuWaFamily::Effect);
    }
}

static void FillWuWaHairSpec(FSPMaterialSpec& S, const char* Name, const char* Ancestor,
    const char* HairParam, const char* HairTex, const char* SignalParam, const char* SignalTex)
{
    S.MasterKind = ESPMasterKind::Wuwa;
    S.Name = Name;
    S.AncestorNames.Add(Ancestor);
    if (HairParam && HairTex) AddWuWaTex(S, HairParam, HairTex);
    if (SignalParam && SignalTex) AddWuWaTex(S, SignalParam, SignalTex);
    WuWaAssignRoles(S);
}

static void TestWuWaHairFeatures()
{
    {
        // Realistic-root Face material inheriting HairUVMap + face SDF mask must
        // never run hair features (SignalMask is _SDF, not a hair _HM mask).
        FSPMaterialSpec S;
        FillWuWaHairSpec(S, "MI_CustomFace", "MI_CharV2_Face",
            "HairUVMap", "T_Hair_HN", "MaskTex", "T_Face_SDF");
        S.AncestorNames.Add("M_CharV2_Com");
        CHECK(WuWaClassifyFamily(S) == EWuWaFamily::Face);
        CHECK(S.FindBinding(ESPTextureRole::HairUv) != NULL);
        CHECK(S.FindBinding(ESPTextureRole::SignalMask) != NULL);
        CHECK(!WuWaHairFeaturesEnabled(S, EWuWaFamily::Face, true, true));
    }
    {
        // Face with root placeholder HairUVMap + SDF mask also excluded.
        FSPMaterialSpec S;
        FillWuWaHairSpec(S, "MI_CustomFace", "MI_CharV2_Face",
            "HairUVMap", "T_DefaultColorWhite_Linear_D", "MaskTex", "T_Face_SDF");
        CHECK(WuWaClassifyFamily(S) == EWuWaFamily::Face);
        CHECK(!WuWaHairFeaturesEnabled(S, EWuWaFamily::Face, true, true));
    }
    {
        // Body with inherited placeholder HairUVMap + _HM mask has no hair.
        FSPMaterialSpec S;
        FillWuWaHairSpec(S, "MI_Cloth", "M_CharV2_Com",
            "HairUVMap", "T_DefaultColorWhite_Linear_D", "MaskTex", "T_Hair_HM");
        CHECK(WuWaClassifyFamily(S) == EWuWaFamily::Body);
        CHECK(!WuWaHairFeaturesEnabled(S, EWuWaFamily::Body, true, true));
    }
    {
        // Body with genuine _HM hair mask + real HairUVMap uses role fallback.
        FSPMaterialSpec S;
        FillWuWaHairSpec(S, "MI_Cloth", "M_CharV2_Com",
            "HairUVMap", "T_Hair_HN", "MaskTex", "T_Hair_HM");
        CHECK(WuWaClassifyFamily(S) == EWuWaFamily::Body);
        CHECK(WuWaHairFeaturesEnabled(S, EWuWaFamily::Body, true, true));
        // SDF signal blocks the hair fallback even with a real HairUVMap.
        FSPMaterialSpec Sdf;
        FillWuWaHairSpec(Sdf, "MI_ClothSdf", "M_CharV2_Com",
            "HairUVMap", "T_Hair_HN", "MaskTex", "T_Face_SDF");
        CHECK(!WuWaHairFeaturesEnabled(Sdf, EWuWaFamily::Body, true, true));
        // HairMask parameter is a genuine hair mask even for custom texture names.
        FSPMaterialSpec HairMask;
        FillWuWaHairSpec(HairMask, "MI_ClothHairMask", "M_CharV2_Com",
            "HairUVMap", "T_Hair_HN", "HairMask", "T_CustomMask");
        CHECK(WuWaHairFeaturesEnabled(HairMask, EWuWaFamily::Body, true, true));
        // Missing either role disables the fallback.
        CHECK(!WuWaHairFeaturesEnabled(S, EWuWaFamily::Body, false, true));
        CHECK(!WuWaHairFeaturesEnabled(S, EWuWaFamily::Body, true, false));
    }
    {
        // Hair family always enables hair features, with or without maps.
        FSPMaterialSpec S;
        FillWuWaHairSpec(S, "MI_Hair", "M_CharV2_Com",
            "HairUVMap", "T_Hair_HN", "MaskTex", "T_Hair_HM");
        CHECK(WuWaClassifyFamily(S) == EWuWaFamily::Hair);
        CHECK(WuWaHairFeaturesEnabled(S, EWuWaFamily::Hair, true, true));
        CHECK(WuWaHairFeaturesEnabled(S, EWuWaFamily::Hair, false, false));
        // Non-body/non-hair families never get hair features even with _HM+HN.
        CHECK(!WuWaHairFeaturesEnabled(S, EWuWaFamily::Face, true, true));
        CHECK(!WuWaHairFeaturesEnabled(S, EWuWaFamily::Eye, true, true));
        CHECK(!WuWaHairFeaturesEnabled(S, EWuWaFamily::Outline, true, true));
        CHECK(!WuWaHairFeaturesEnabled(S, EWuWaFamily::Stencil, true, true));
        CHECK(!WuWaHairFeaturesEnabled(S, EWuWaFamily::Effect, true, true));
        CHECK(!WuWaHairFeaturesEnabled(S, EWuWaFamily::Weapon, true, true));
        CHECK(WuWaHairFeaturesEnabled(S, EWuWaFamily::Generic, true, true));
        CHECK(WuWaHairFeaturesEnabled(S, EWuWaFamily::Unknown, true, true));
    }
}

static void TestWuWaJsonVariants()
{
    FSPMaterialSpec S;
    S.MasterKind = ESPMasterKind::Wuwa;
    S.Name = "MI_NoSwitches";
    S.AncestorNames.Add("M_CharV2_Com");
    CHECK(S.WuWaFamily == EWuWaFamily::Unknown);
    FString Json;
    SPWriteMaterialJson(S, "MaterialInstanceConstant", "", Json);
    CHECK(strstr(*Json, "\"formatVersion\":2") != NULL);
    CHECK(strstr(*Json, "\"wuwaFamily\":\"body\"") != NULL);
    CHECK(strstr(*Json, "\"switches\":{}") != NULL);

    FSPMaterialSpec SPSpec;
    SPSpec.MasterKind = ESPMasterKind::CharacterPBR;
    FString SPJson;
    SPWriteMaterialJson(SPSpec, "MaterialInstanceConstant", "", SPJson);
    CHECK(strstr(*SPJson, "\"formatVersion\":1") != NULL);
    CHECK(strstr(*SPJson, "\"switches\"") == NULL);
}

#if UNREAL4
// Minimal texture stub for resolver tests; UnTexture3.cpp is not part of the
// minimal test target. UMaterial3::Serialize/PostLoad live in
// SilverPalaceMaterialTests.cpp and must not be redefined here.
void UTexture3::Serialize(FArchive& Ar)
{
    (void)Ar;
}

static TArray<UTexture3*> GWuWaTestTextures;

static UTexture3* WuWaTestTexture(const char* Name)
{
    UTexture3* Tex = new UTexture3;
    Tex->Package = NULL;
    Tex->Name = Name;
    Tex->Outer = NULL;
    GWuWaTestTextures.Add(Tex);
    return Tex;
}

static void WuWaFreeTestTextures()
{
    for (int i = 0; i < GWuWaTestTextures.Num(); i++)
        delete GWuWaTestTextures[i];
    GWuWaTestTextures.Empty();
}

static UMaterial3* WuWaTestRoot(const char* Name)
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

static UMaterialInstanceConstant* WuWaTestMI(const char* Name, UUnrealMaterial* Parent)
{
    UMaterialInstanceConstant* MI = new UMaterialInstanceConstant;
    MI->Package = NULL;
    MI->Name = Name;
    MI->Outer = NULL;
    MI->Parent = Parent;
    return MI;
}

static void WuWaAddTexture(UMaterialInstance* MI, const char* Param, const char* TexName)
{
    int Idx = MI->TextureParameterValues.AddDefaulted();
    MI->TextureParameterValues[Idx].ParameterInfo.Name = Param;
    MI->TextureParameterValues[Idx].ParameterValue = WuWaTestTexture(TexName);
}

static void WuWaAddScalar(UMaterialInstance* MI, const char* Param, float Value)
{
    int Idx = MI->ScalarParameterValues.AddDefaulted();
    MI->ScalarParameterValues[Idx].ParameterInfo.Name = Param;
    MI->ScalarParameterValues[Idx].ParameterValue = Value;
}

static void WuWaAddVector(UMaterialInstance* MI, const char* Param, float R, float G, float B, float A)
{
    int Idx = MI->VectorParameterValues.AddDefaulted();
    MI->VectorParameterValues[Idx].ParameterInfo.Name = Param;
    MI->VectorParameterValues[Idx].ParameterValue.Set(R, G, B, A);
}

static void WuWaAddSwitch(UMaterialInstance* MI, const char* Param, bool Value, bool bOverride = true)
{
    int Idx = MI->StaticParameters.StaticSwitchParameters.AddDefaulted();
    FStaticSwitchParameter& S = MI->StaticParameters.StaticSwitchParameters[Idx];
    S.ParameterInfo.Name = Param;
    S.bOverride = bOverride;
    S.Value = Value;
}

static void WuWaAddRootCachedScalar(UMaterial3* Root, const char* Param, float Value)
{
    FMaterialCachedParameters& P = Root->CachedExpressionData.Parameters;
    FMaterialCachedParameterEntry& E = P.Entries[(int)EMaterialParameterType::Scalar];
    int Idx = E.ParameterInfos.AddDefaulted();
    E.ParameterInfos[Idx].Name = Param;
    P.ScalarValues.Add(Value);
}

static void WuWaAddRootCachedVector(UMaterial3* Root, const char* Param, float R, float G, float B, float A)
{
    FMaterialCachedParameters& P = Root->CachedExpressionData.Parameters;
    FMaterialCachedParameterEntry& E = P.Entries[(int)EMaterialParameterType::Vector];
    int Idx = E.ParameterInfos.AddDefaulted();
    E.ParameterInfos[Idx].Name = Param;
    int ValueIdx = P.VectorValues.AddDefaulted();
    P.VectorValues[ValueIdx].Set(R, G, B, A);
}

static void WuWaAddRootCachedTexture(UMaterial3* Root, const char* Param, const char* TexName)
{
    FMaterialCachedParameters& P = Root->CachedExpressionData.Parameters;
    FMaterialCachedParameterEntry& E = P.Entries[(int)EMaterialParameterType::Texture];
    int Idx = E.ParameterInfos.AddDefaulted();
    E.ParameterInfos[Idx].Name = Param;
    P.TextureValues.Add(TexName ? WuWaTestTexture(TexName) : NULL);
}

static void WuWaAddRootCollectedScalar(UMaterial3* Root, const char* Param, float Value)
{
    int Idx = Root->CollectedScalarParameters.AddDefaulted();
    Root->CollectedScalarParameters[Idx].Name = Param;
    Root->CollectedScalarParameters[Idx].Value = Value;
}

static void WuWaAddRootCollectedVector(UMaterial3* Root, const char* Param, float R, float G, float B, float A)
{
    int Idx = Root->CollectedVectorParameters.AddDefaulted();
    Root->CollectedVectorParameters[Idx].Name = Param;
    Root->CollectedVectorParameters[Idx].Value.Set(R, G, B, A);
}

static void WuWaAddRootCollectedTexture(UMaterial3* Root, const char* Param, const char* TexName)
{
    int Idx = Root->CollectedTextureParameters.AddDefaulted();
    Root->CollectedTextureParameters[Idx].Name = Param;
    Root->CollectedTextureParameters[Idx].Texture = TexName ? WuWaTestTexture(TexName) : NULL;
}

static void TestWuWaResolverChainDefaultsAndSwitches()
{
    SPResetMaterialCache();

    UMaterial3* Root = WuWaTestRoot("M_CharV2_Com");
    WuWaAddRootCachedScalar(Root, "RampInt", 0.3f);
    WuWaAddRootCachedScalar(Root, "UseHairColorGradient", 0.5f);
    WuWaAddRootCachedScalar(Root, "0_HairMaskChannel", 0.0f);
    WuWaAddRootCachedVector(Root, "BaseColorTint", 1.0f, 1.0f, 1.0f, 1.0f);
    WuWaAddRootCachedTexture(Root, "MainTex", "T_Root_Main_D");
    WuWaAddRootCachedTexture(Root, "HairUVMap", "T_DefaultColorWhite_Linear_D");
    WuWaAddRootCachedTexture(Root, "HairRamp", "T_RemapColor_V01");
    UMaterialInstanceConstant* Mid = WuWaTestMI("MI_CharV2_Body", Root);
    WuWaAddSwitch(Mid, "UsePBR", true);
    WuWaAddSwitch(Mid, "UseRampColor", true);
    UMaterialInstanceConstant* Leaf = WuWaTestMI("MI_TestCloth", Mid);
    WuWaAddTexture(Leaf, "MainTex", "T_TestCloth_D");
    WuWaAddTexture(Leaf, "Normal_Roughness_Metallic", "T_TestCloth_N");
    WuWaAddTexture(Leaf, "TypeMask", "T_TestCloth_FTM");
    WuWaAddTexture(Leaf, "RegionIDTex", "T_TestCloth_RGID");
    WuWaAddTexture(Leaf, "Ramp", "T_TestCloth_Ramp");
    WuWaAddTexture(Leaf, "MatCapTex", "T_TestCloth_MC");
    WuWaAddScalar(Leaf, "RampInt", 0.7f);
    WuWaAddSwitch(Leaf, "UseRampColor", false);
    WuWaAddSwitch(Leaf, "UseUVGradient", true);
    WuWaAddSwitch(Leaf, "UseHairHighlight", false, false);
    Leaf->BasePropertyOverrides.bOverride_BlendMode = true;
    Leaf->BasePropertyOverrides.BlendMode = BLEND_Masked;
    Leaf->BasePropertyOverrides.bOverride_TwoSided = true;
    Leaf->BasePropertyOverrides.TwoSided = true;
    Leaf->BasePropertyOverrides.bOverride_OpacityMaskClipValue = true;
    Leaf->BasePropertyOverrides.OpacityMaskClipValue = 0.3f;

    // Parent chain inherits the root cached defaults and its own switch.
    const FSPMaterialSpec* MidSpec = SPResolveMaterial(Mid);
    CHECK(MidSpec != NULL);
    if (MidSpec)
    {
        CHECK(MidSpec->MasterKind == ESPMasterKind::Wuwa);
        CHECK(MidSpec->WuWaFamily == EWuWaFamily::Body);
        float Value = 0.0f;
        CHECK(MidSpec->GetScalar("RampInt", Value));
        CHECK(fabsf(Value - 0.3f) < 1e-5f);
        bool bSwitch = false;
        CHECK(MidSpec->GetSwitch("UsePBR", bSwitch) && bSwitch);
    }

    const FSPMaterialSpec* Spec = SPResolveMaterial(Leaf);
    CHECK(Spec != NULL);
    if (Spec)
    {
        CHECK(Spec->MasterKind == ESPMasterKind::Wuwa);
        CHECK(Spec->WuWaFamily == EWuWaFamily::Body);
        CHECK(Spec->FindBinding(ESPTextureRole::BaseMap) != NULL);
        CHECK(Spec->FindBinding(ESPTextureRole::HairUv) != NULL);
        CHECK(Spec->FindBinding(ESPTextureRole::NormalMap) != NULL);
        CHECK(Spec->FindBinding(ESPTextureRole::TypeMask) != NULL);
        CHECK(Spec->FindBinding(ESPTextureRole::RegionId) != NULL);
        CHECK(Spec->FindBinding(ESPTextureRole::Ramp) != NULL);
        CHECK(Spec->FindBinding(ESPTextureRole::Matcap) != NULL);
        float Value = 0.0f;
        CHECK(Spec->GetScalar("RampInt", Value));
        CHECK(fabsf(Value - 0.7f) < 1e-5f);
        FLinearColor Tint;
        CHECK(Spec->GetVector("BaseColorTint", Tint));
        CHECK(fabsf(Tint.R - 1.0f) < 1e-5f && fabsf(Tint.G - 1.0f) < 1e-5f &&
              fabsf(Tint.B - 1.0f) < 1e-5f && fabsf(Tint.A - 1.0f) < 1e-5f);
        bool bSwitch = false;
        CHECK(Spec->GetSwitch("UsePBR", bSwitch) && bSwitch);
        bSwitch = true;
        CHECK(Spec->GetSwitch("UseRampColor", bSwitch));
        CHECK(!bSwitch);
        CHECK(!Spec->GetSwitch("UseHairHighlight", bSwitch));
        CHECK(Spec->BlendMode == BLEND_Masked);
        CHECK(Spec->bTwoSided);
        CHECK(Spec->bIsMasked);
        CHECK(fabsf(Spec->OpacityMaskClipValue - 0.3f) < 1e-5f);
        FString Json;
        SPWriteMaterialJson(*Spec, "MaterialInstanceConstant", "", Json);
        CHECK(strstr(*Json, "\"formatVersion\":2") != NULL);
        CHECK(strstr(*Json, "\"master\":\"wuwa\"") != NULL);
        CHECK(strstr(*Json, "\"wuwaFamily\":\"body\"") != NULL);
        CHECK(strstr(*Json, "\"usepbr\":true") != NULL);
        CHECK(strstr(*Json, "\"userampcolor\":false") != NULL);
    }

    SPResetMaterialCache();
    delete Leaf;
    delete Mid;
    delete Root;
    WuWaFreeTestTextures();
}

static void TestWuWaResolverCollectedFallback()
{
    SPResetMaterialCache();

    UMaterial3* Root = WuWaTestRoot("M_CharV2_Com");
    WuWaAddRootCollectedScalar(Root, "RampInt", 0.45f);
    WuWaAddRootCollectedVector(Root, "BaseColorTint", 0.2f, 0.4f, 0.6f, 1.0f);
    WuWaAddRootCollectedTexture(Root, "MainTex", "T_Collected_D");
    UMaterialInstanceConstant* Leaf = WuWaTestMI("MI_Collected", Root);
    WuWaAddTexture(Leaf, "TypeMask", "T_Collected_FTM");

    const FSPMaterialSpec* Spec = SPResolveMaterial(Leaf);
    CHECK(Spec != NULL);
    if (Spec)
    {
        CHECK(Spec->MasterKind == ESPMasterKind::Wuwa);
        CHECK(Spec->WuWaFamily == EWuWaFamily::Body);
        float Value = 0.0f;
        CHECK(Spec->GetScalar("RampInt", Value));
        CHECK(fabsf(Value - 0.45f) < 1e-5f);
        FLinearColor Tint;
        CHECK(Spec->GetVector("BaseColorTint", Tint));
        CHECK(fabsf(Tint.R - 0.2f) < 1e-5f && fabsf(Tint.G - 0.4f) < 1e-5f &&
              fabsf(Tint.B - 0.6f) < 1e-5f);
        const FSPTextureBinding* Base = Spec->FindBinding(ESPTextureRole::BaseMap);
        CHECK(Base != NULL);
        if (Base) CHECK_STR(*Base->TextureName, "T_Collected_D");
        CHECK(Spec->FindBinding(ESPTextureRole::TypeMask) != NULL);
    }

    SPResetMaterialCache();
    delete Leaf;
    delete Root;
    WuWaFreeTestTextures();
}

static void TestWuWaResolverFamilies()
{
    {
        SPResetMaterialCache();
        UMaterial3* Root = WuWaTestRoot("M_CharV2_Com");
        UMaterialInstanceConstant* Leaf = WuWaTestMI("MI_HairTest", Root);
        WuWaAddTexture(Leaf, "HairUVMap", "T_Hair_HN");
        WuWaAddTexture(Leaf, "MaskTex", "T_Hair_HM");
        WuWaAddSwitch(Leaf, "UseHairHighlight", true);
        const FSPMaterialSpec* Spec = SPResolveMaterial(Leaf);
        CHECK(Spec != NULL);
        if (Spec)
        {
            CHECK(Spec->MasterKind == ESPMasterKind::Wuwa);
            CHECK(Spec->WuWaFamily == EWuWaFamily::Hair);
            CHECK(Spec->FindBinding(ESPTextureRole::HairUv) != NULL);
            CHECK(Spec->FindBinding(ESPTextureRole::SignalMask) != NULL);
            bool bSwitch = false;
            CHECK(Spec->GetSwitch("UseHairHighlight", bSwitch) && bSwitch);
        }
        SPResetMaterialCache();
        delete Leaf;
        delete Root;
        WuWaFreeTestTextures();
    }
    {
        // Hair switch alone classifies hair even without hair/bangs in the name.
        SPResetMaterialCache();
        UMaterial3* Root = WuWaTestRoot("M_CharV2_Com");
        UMaterialInstanceConstant* Leaf = WuWaTestMI("MI_CustomPart", Root);
        WuWaAddTexture(Leaf, "HairUVMap", "T_Hair_HN");
        WuWaAddSwitch(Leaf, "UseHairVCGradient", true);
        const FSPMaterialSpec* Spec = SPResolveMaterial(Leaf);
        CHECK(Spec != NULL);
        if (Spec)
        {
            CHECK(Spec->MasterKind == ESPMasterKind::Wuwa);
            CHECK(Spec->WuWaFamily == EWuWaFamily::Hair);
        }
        SPResetMaterialCache();
        delete Leaf;
        delete Root;
        WuWaFreeTestTextures();
    }
    {
        SPResetMaterialCache();
        UMaterial3* Root = WuWaTestRoot("M_CharV2_Com");
        WuWaAddRootCachedScalar(Root, "UseHairColorGradient", 0.5f);
        WuWaAddRootCachedScalar(Root, "0_HairMaskChannel", 0.0f);
        WuWaAddRootCachedTexture(Root, "HairUVMap", "T_DefaultColorWhite_Linear_D");
        WuWaAddRootCachedTexture(Root, "HairRamp", "T_RemapColor_V01");
        UMaterialInstanceConstant* Mid = WuWaTestMI("MI_CharV2_Face", Root);
        UMaterialInstanceConstant* Leaf = WuWaTestMI("MI_CustomFace", Mid);
        WuWaAddTexture(Leaf, "MaskTex", "T_Face_SDF");
        WuWaAddSwitch(Leaf, "UseSDFShadow", true);
        const FSPMaterialSpec* Spec = SPResolveMaterial(Leaf);
        CHECK(Spec != NULL);
        if (Spec)
        {
            CHECK(Spec->MasterKind == ESPMasterKind::Wuwa);
            CHECK(Spec->WuWaFamily == EWuWaFamily::Face);
            CHECK(Spec->FindBinding(ESPTextureRole::SignalMask) != NULL);
            bool bSwitch = false;
            CHECK(Spec->GetSwitch("UseSDFShadow", bSwitch) && bSwitch);
            bool bHasHairUv = Spec->FindBinding(ESPTextureRole::HairUv) != NULL;
            bool bHasSignal = Spec->FindBinding(ESPTextureRole::SignalMask) != NULL;
            CHECK(!WuWaHairFeaturesEnabled(*Spec, Spec->WuWaFamily, bHasHairUv, bHasSignal));
        }
        SPResetMaterialCache();
        delete Leaf;
        delete Mid;
        delete Root;
        WuWaFreeTestTextures();
    }
    {
        SPResetMaterialCache();
        UMaterial3* Root = WuWaTestRoot("M_CharV2_Com");
        UMaterialInstanceConstant* Leaf = WuWaTestMI("MI_FaceTest", Root);
        WuWaAddTexture(Leaf, "MaskTex", "T_Face_SDF");
        WuWaAddSwitch(Leaf, "UseSDFShadow", true);
        const FSPMaterialSpec* Spec = SPResolveMaterial(Leaf);
        CHECK(Spec != NULL);
        if (Spec)
        {
            CHECK(Spec->MasterKind == ESPMasterKind::Wuwa);
            CHECK(Spec->WuWaFamily == EWuWaFamily::Face);
            CHECK(Spec->FindBinding(ESPTextureRole::SignalMask) != NULL);
            bool bSwitch = false;
            CHECK(Spec->GetSwitch("UseSDFShadow", bSwitch) && bSwitch);
        }
        SPResetMaterialCache();
        delete Leaf;
        delete Root;
        WuWaFreeTestTextures();
    }
    {
        SPResetMaterialCache();
        UMaterial3* Root = WuWaTestRoot("M_Char_Eye");
        UMaterialInstanceConstant* Leaf = WuWaTestMI("MI_EyeTest", Root);
        WuWaAddTexture(Leaf, "EM", "T_Eye_EM");
        WuWaAddTexture(Leaf, "HeightLightMap", "T_Eye_EG");
        const FSPMaterialSpec* Spec = SPResolveMaterial(Leaf);
        CHECK(Spec != NULL);
        if (Spec)
        {
            CHECK(Spec->MasterKind == ESPMasterKind::Wuwa);
            CHECK(Spec->WuWaFamily == EWuWaFamily::Eye);
            CHECK(Spec->FindBinding(ESPTextureRole::EyeEm) != NULL);
            CHECK(Spec->FindBinding(ESPTextureRole::EyeHighlight) != NULL);
        }
        SPResetMaterialCache();
        delete Leaf;
        delete Root;
        WuWaFreeTestTextures();
    }
}

static void TestWuWaResolverAncestorAndParameterOnly()
{
    {
        SPResetMaterialCache();
        UMaterial3* Root = WuWaTestRoot("M_CharacterOutline");
        UMaterialInstanceConstant* Leaf = WuWaTestMI("MI_Outline", Root);
        const FSPMaterialSpec* Spec = SPResolveMaterial(Leaf);
        CHECK(Spec != NULL);
        if (Spec)
        {
            CHECK(Spec->MasterKind == ESPMasterKind::Wuwa);
            CHECK(Spec->WuWaFamily == EWuWaFamily::Outline);
        }
        SPResetMaterialCache();
        delete Leaf;
        delete Root;
        WuWaFreeTestTextures();
    }
    {
        SPResetMaterialCache();
        UMaterial3* Root = WuWaTestRoot("M_WriteStencil");
        UMaterialInstanceConstant* Leaf = WuWaTestMI("MI_Stencil", Root);
        const FSPMaterialSpec* Spec = SPResolveMaterial(Leaf);
        CHECK(Spec != NULL);
        if (Spec)
        {
            CHECK(Spec->MasterKind == ESPMasterKind::Wuwa);
            CHECK(Spec->WuWaFamily == EWuWaFamily::Stencil);
        }
        SPResetMaterialCache();
        delete Leaf;
        delete Root;
        WuWaFreeTestTextures();
    }
    {
        SPResetMaterialCache();
        UMaterial3* Root = WuWaTestRoot("M_Weapon_Test");
        UMaterialInstanceConstant* Leaf = WuWaTestMI("MI_Weapon", Root);
        WuWaAddTexture(Leaf, "MainTex", "T_Weapon_D");
        WuWaAddTexture(Leaf, "Normal_Roughness_Metallic", "T_Weapon_N");
        WuWaAddTexture(Leaf, "MatCapTex", "T_Weapon_MC");
        const FSPMaterialSpec* Spec = SPResolveMaterial(Leaf);
        CHECK(Spec != NULL);
        if (Spec)
        {
            CHECK(Spec->MasterKind == ESPMasterKind::Wuwa);
            CHECK(Spec->WuWaFamily == EWuWaFamily::Weapon);
            CHECK(Spec->FindBinding(ESPTextureRole::BaseMap) != NULL);
            CHECK(Spec->FindBinding(ESPTextureRole::NormalMap) != NULL);
            CHECK(Spec->FindBinding(ESPTextureRole::Matcap) != NULL);
        }
        SPResetMaterialCache();
        delete Leaf;
        delete Root;
        WuWaFreeTestTextures();
    }
    {
        SPResetMaterialCache();
        UMaterial3* Root = WuWaTestRoot("M_Effect_Test");
        UMaterialInstanceConstant* Leaf = WuWaTestMI("MI_Effect", Root);
        WuWaAddTexture(Leaf, "MainTex", "T_Effect_D");
        WuWaAddTexture(Leaf, "FxMap", "T_Down01_FX");
        Leaf->BasePropertyOverrides.bOverride_BlendMode = true;
        Leaf->BasePropertyOverrides.BlendMode = BLEND_Translucent;
        const FSPMaterialSpec* Spec = SPResolveMaterial(Leaf);
        CHECK(Spec != NULL);
        if (Spec)
        {
            CHECK(Spec->MasterKind == ESPMasterKind::Wuwa);
            CHECK(Spec->WuWaFamily == EWuWaFamily::Effect);
            CHECK(Spec->FindBinding(ESPTextureRole::FxMap) != NULL);
            CHECK(Spec->BlendMode == BLEND_Translucent);
        }
        SPResetMaterialCache();
        delete Leaf;
        delete Root;
        WuWaFreeTestTextures();
    }
    {
        SPResetMaterialCache();
        UMaterial3* Root = WuWaTestRoot("M_CharV2_Com");
        UMaterialInstanceConstant* Leaf = WuWaTestMI("MI_CharV2_ParamOnly", Root);
        const FSPMaterialSpec* Spec = SPResolveMaterial(Leaf);
        CHECK(Spec != NULL);
        if (Spec)
        {
            CHECK(Spec->MasterKind == ESPMasterKind::Wuwa);
            CHECK(Spec->WuWaFamily == EWuWaFamily::Body);
            CHECK(Spec->Textures.Num() == 0);
        }
        SPResetMaterialCache();
        delete Leaf;
        delete Root;
        WuWaFreeTestTextures();
    }
}

static void TestWuWaResolverSPNonRegression()
{
    SPResetMaterialCache();
    UMaterial3* Root = WuWaTestRoot("M_CharacterPBR");
    WuWaAddRootCachedScalar(Root, "RootDefaultOnly", 0.5f);
    UMaterialInstanceConstant* Leaf = WuWaTestMI("MI_SP_Chain", Root);
    WuWaAddScalar(Leaf, "Roughness", 0.25f);
    WuWaAddSwitch(Leaf, "UsePBR", true);
    const FSPMaterialSpec* Spec = SPResolveMaterial(Leaf);
    CHECK(Spec != NULL);
    if (Spec)
    {
        CHECK(Spec->MasterKind == ESPMasterKind::CharacterPBR);
        CHECK(Spec->MasterKind != ESPMasterKind::Wuwa);
        CHECK(Spec->WuWaFamily == EWuWaFamily::Unknown);
        CHECK(Spec->Switches.Num() == 0);
        float Value = 0.0f;
        CHECK(Spec->GetScalar("Roughness", Value));
        CHECK(fabsf(Value - 0.25f) < 1e-5f);
        CHECK(!Spec->GetScalar("RootDefaultOnly", Value));
    }
    SPResetMaterialCache();
    delete Leaf;
    delete Root;
    WuWaFreeTestTextures();

    // Realistic SP materials may carry generic UE parameter names (MainTex,
    // MaskTex, Ramp, DetailNormal) that the broad WuWa signature helper accepts.
    // A Silver Palace master must still resolve as SP, never WuWa.
    SPResetMaterialCache();
    Root = WuWaTestRoot("M_CharacterPBR");
    Root->BlendMode = BLEND_Masked;
    Leaf = WuWaTestMI("MI_SP_GenericTextureNames", Root);
    WuWaAddTexture(Leaf, "MainTex", "T_SP_Base_D");
    WuWaAddTexture(Leaf, "MaskTex", "T_SP_Mask");
    WuWaAddTexture(Leaf, "Ramp", "T_SP_Ramp");
    WuWaAddTexture(Leaf, "DetailNormal", "T_SP_Detail_N");
    Spec = SPResolveMaterial(Leaf);
    CHECK(Spec != NULL);
    if (Spec)
    {
        CHECK(Spec->MasterKind == ESPMasterKind::CharacterPBR);
        CHECK(Spec->MasterKind != ESPMasterKind::Wuwa);
        CHECK(Spec->WuWaFamily == EWuWaFamily::Unknown);
        CHECK(Spec->Switches.Num() == 0);
        CHECK(Spec->FindBinding(ESPTextureRole::BaseMap) != NULL);
        CHECK(Spec->FindBinding(ESPTextureRole::NormalMap) != NULL);
    }
    SPResetMaterialCache();
    delete Leaf;
    delete Root;
    WuWaFreeTestTextures();
}

static void TestWuWaResolverActivationGuards()
{
    // An effect-looking ancestor without Fx/Dissolve or non-opaque blend must
    // not promote an unrelated legacy material into WuWa.
    SPResetMaterialCache();
    UMaterial3* Root = WuWaTestRoot("M_Effect_Legacy");
    UMaterialInstanceConstant* Leaf = WuWaTestMI("MI_EffectLegacy", Root);
    WuWaAddTexture(Leaf, "CustomTex", "T_Noise");
    WuWaAddScalar(Leaf, "CustomScalar", 1.0f);
    CHECK(SPResolveMaterial(Leaf) == NULL);
    SPResetMaterialCache();
    delete Leaf;
    delete Root;
    WuWaFreeTestTextures();

    // Token boundaries: M_FXAA / M_FxMesh are not M_FX* effect ancestors.
    const char* NotEffectRoots[2] = { "M_FXAA", "M_FxMesh" };
    for (int i = 0; i < 2; i++)
    {
        SPResetMaterialCache();
        Root = WuWaTestRoot(NotEffectRoots[i]);
        Leaf = WuWaTestMI("MI_NotEffect", Root);
        WuWaAddTexture(Leaf, "MainTex", "T_NotEffect_D");
        WuWaAddTexture(Leaf, "FxMap", "T_NotEffect_FX");
        Leaf->BasePropertyOverrides.bOverride_BlendMode = true;
        Leaf->BasePropertyOverrides.BlendMode = BLEND_Translucent;
        CHECK(SPResolveMaterial(Leaf) == NULL);
        SPResetMaterialCache();
        delete Leaf;
        delete Root;
        WuWaFreeTestTextures();
    }

    // Effect ancestor needs corroboration: MainTex + opaque is not enough.
    SPResetMaterialCache();
    Root = WuWaTestRoot("M_Effect_Test");
    Leaf = WuWaTestMI("MI_EffectUncorroborated", Root);
    WuWaAddTexture(Leaf, "MainTex", "T_Effect_D");
    CHECK(SPResolveMaterial(Leaf) == NULL);
    SPResetMaterialCache();
    delete Leaf;
    delete Root;
    WuWaFreeTestTextures();

    // Effect ancestor + FxMap corroborates even when the blend stays opaque.
    SPResetMaterialCache();
    Root = WuWaTestRoot("M_Effect_Test");
    Leaf = WuWaTestMI("MI_EffectFxOpaque", Root);
    WuWaAddTexture(Leaf, "MainTex", "T_Effect_D");
    WuWaAddTexture(Leaf, "FxMap", "T_Effect_FX");
    const FSPMaterialSpec* Spec = SPResolveMaterial(Leaf);
    CHECK(Spec != NULL);
    if (Spec)
    {
        CHECK(Spec->MasterKind == ESPMasterKind::Wuwa);
        CHECK(Spec->WuWaFamily == EWuWaFamily::Effect);
        CHECK(Spec->FindBinding(ESPTextureRole::FxMap) != NULL);
    }
    SPResetMaterialCache();
    delete Leaf;
    delete Root;
    WuWaFreeTestTextures();

    // Effect ancestor + Dissolve map corroborates without FxMap or blend override.
    SPResetMaterialCache();
    Root = WuWaTestRoot("M_Effect_Test");
    Leaf = WuWaTestMI("MI_EffectDissolve", Root);
    WuWaAddTexture(Leaf, "MainTex", "T_Effect_D");
    WuWaAddTexture(Leaf, "DissolveTex", "T_Effect_Dissolve");
    Spec = SPResolveMaterial(Leaf);
    CHECK(Spec != NULL);
    if (Spec)
    {
        CHECK(Spec->MasterKind == ESPMasterKind::Wuwa);
        CHECK(Spec->WuWaFamily == EWuWaFamily::Effect);
        CHECK(Spec->FindBinding(ESPTextureRole::DissolveMap) != NULL);
    }
    SPResetMaterialCache();
    delete Leaf;
    delete Root;
    WuWaFreeTestTextures();

    // Effect ancestor + non-opaque blend corroborates without Fx/Dissolve map.
    SPResetMaterialCache();
    Root = WuWaTestRoot("M_Effect_Test");
    Leaf = WuWaTestMI("MI_EffectTranslucent", Root);
    WuWaAddTexture(Leaf, "MainTex", "T_Effect_D");
    Leaf->BasePropertyOverrides.bOverride_BlendMode = true;
    Leaf->BasePropertyOverrides.BlendMode = BLEND_Translucent;
    Spec = SPResolveMaterial(Leaf);
    CHECK(Spec != NULL);
    if (Spec)
    {
        CHECK(Spec->MasterKind == ESPMasterKind::Wuwa);
        CHECK(Spec->WuWaFamily == EWuWaFamily::Effect);
        CHECK(Spec->BlendMode == BLEND_Translucent);
    }
    SPResetMaterialCache();
    delete Leaf;
    delete Root;
    WuWaFreeTestTextures();

    // Weak generic names (MainTex + MaskTex/Ramp/Detail/Dissolve) must not
    // activate WuWa on an unrelated opaque legacy master.
    SPResetMaterialCache();
    Root = WuWaTestRoot("M_LegacyBase");
    Leaf = WuWaTestMI("MI_LegacyWeakNames", Root);
    WuWaAddTexture(Leaf, "MainTex", "T_Legacy_D");
    WuWaAddTexture(Leaf, "MaskTex", "T_Legacy_Mask");
    WuWaAddTexture(Leaf, "Ramp", "T_Legacy_Ramp");
    WuWaAddTexture(Leaf, "DetailNormal", "T_Legacy_Detail_N");
    WuWaAddTexture(Leaf, "DissolveTex", "T_Legacy_Dissolve");
    CHECK(SPResolveMaterial(Leaf) == NULL);
    SPResetMaterialCache();
    delete Leaf;
    delete Root;
    WuWaFreeTestTextures();

    // A single strong WuWa-distinctive marker does activate WuWa.
    SPResetMaterialCache();
    Root = WuWaTestRoot("M_LegacyBase");
    Leaf = WuWaTestMI("MI_TypeMaskOnly", Root);
    WuWaAddTexture(Leaf, "TypeMask", "T_Generic_FTM");
    Spec = SPResolveMaterial(Leaf);
    CHECK(Spec != NULL);
    if (Spec)
    {
        CHECK(Spec->MasterKind == ESPMasterKind::Wuwa);
        CHECK(Spec->WuWaFamily == EWuWaFamily::Generic);
        CHECK(Spec->FindBinding(ESPTextureRole::TypeMask) != NULL);
    }
    SPResetMaterialCache();
    delete Leaf;
    delete Root;
    WuWaFreeTestTextures();
}
#endif

void TestWuWaMaterial()
{
    TestWuWaSpecHelpers();
    TestWuWaSignature();
    TestWuWaRolesAndSwitches();
    TestWuWaFamilyClassification();
    TestWuWaHairFeatures();
    TestWuWaJsonVariants();
#if UNREAL4
    TestWuWaResolverChainDefaultsAndSwitches();
    TestWuWaResolverCollectedFallback();
    TestWuWaResolverFamilies();
    TestWuWaResolverAncestorAndParameterOnly();
    TestWuWaResolverSPNonRegression();
    TestWuWaResolverActivationGuards();
#endif
}
