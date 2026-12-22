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

void TestWuWaMaterial()
{
    TestWuWaSpecHelpers();
    TestWuWaSignature();
    TestWuWaRolesAndSwitches();
    TestWuWaFamilyClassification();
    TestWuWaJsonVariants();
}
