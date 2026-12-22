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

void TestWuWaMaterial()
{
    TestWuWaSpecHelpers();
}
