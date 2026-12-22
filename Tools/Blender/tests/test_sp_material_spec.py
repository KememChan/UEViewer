import json
import os
import sys
import tempfile
import unittest
from pathlib import Path

ADDON_DIR = Path(__file__).resolve().parent.parent / "io_import_scene_ueviewer"
if str(ADDON_DIR) not in sys.path:
    sys.path.insert(0, str(ADDON_DIR))

import sp_material_spec as sp


class TestNormalizationAndClassification(unittest.TestCase):
    def test_normalize_and_mobile(self):
        self.assertEqual(sp.normalize_param_name("  MRA   Map  "), "mra map")
        self.assertEqual(sp.normalize_param_name("Color\tOffset in  Light"), "color offset in light")
        self.assertTrue(sp.is_mobile_param_name("?Mobile?Drop Scale"))
        self.assertTrue(sp.is_mobile_param_name(" ?mobile?Rain Drop Tex "))
        self.assertTrue(sp.is_mobile_param_name("Mobile Drop Scale"))
        self.assertFalse(sp.is_mobile_param_name("MRA Map"))
        self.assertFalse(sp.is_mobile_param_name(None))

    def test_classify_master(self):
        self.assertEqual(sp.classify_master_name("MIT_CharacterPBR_EmissiveFire_MaskShadow_Glitter"), "character_pbr")
        self.assertEqual(sp.classify_master_name("MIT_Skin_EmissiveFire"), "skin")
        self.assertEqual(sp.classify_master_name("M_NewHair"), "new_hair")
        self.assertEqual(sp.classify_master_name("MIT_Face"), "face")
        self.assertEqual(sp.classify_master_name("M_NewReactor"), "reactor")
        self.assertEqual(sp.classify_master_name("MIT_GeneralReactor_FlowLight"), "reactor")
        self.assertEqual(sp.classify_master_name("MIT_GeneralReactor"), "reactor")
        self.assertEqual(sp.classify_master_name("M_EyeMatcap"), "eye_matcap")
        self.assertEqual(sp.classify_master_name("MIT_EyeLenses"), "eye_lens")
        self.assertEqual(sp.classify_master_name("M_IrisRing"), "iris_ring")
        self.assertEqual(sp.classify_master_name("M_Eye"), "eye")
        self.assertEqual(sp.classify_master_name("M_CrystalShoes"), "crystal_shoes")
        self.assertEqual(sp.classify_master_name("M_HairFire2_Large"), "hair_fire")
        self.assertIsNone(sp.classify_master_name("MI_Unknown"))
        self.assertIsNone(sp.classify_master_name("M_Surface"))
        self.assertIsNone(sp.classify_master_name("M_Eyebrow"))
        self.assertIsNone(sp.classify_master_name("MI_Skinny"))

    def test_classify_texture_roles(self):
        cases = [
            ("BaseMap", "T_X_D", "base_map"),
            ("Diffuse", "T_X_D", "base_map"),
            ("NormalMap", "T_X_N", "normal_map"),
            ("MRA Map", "T_X_MRA", "mra_map"),
            ("Skin Mask", "T_X_MRA", "mra_map"),
            ("Lighting Blend Mask", "T_X_LB", "lighting_blend_mask"),
            ("Anisotropy Mask", "T_X_Aniso", "anisotropy_mask"),
            ("Wet Mask", "T_X_Wet", "wet_mask"),
            ("Emissive Fire Mask", "T_X_EFMask", "emissive_fire_mask"),
            ("Glitter Mask", "T_X_GlitterMask", "glitter_mask"),
            ("Glitter Texture", "T_Glitter_1", "glitter_texture"),
            ("Distortion Map", "T_Lava_Noise", "distortion_map"),
            ("Drips Tex", "T_Drip_05", "drips_tex"),
            ("?Mobile?Rain Drop Tex", "T_Common_Rainy_MobileDrop002_DropMC", "rain_drop"),
            ("M_Gradient", "T_FX_Fire", "hair_gradient"),
            ("Hair Mask", "T_HairMask", "hair_mask"),
            ("Crown Light", "T_CrownLight", "crown_light"),
            ("Jitter Normal", "T_Jitter_Combined_N", "jitter_normal"),
            ("Hair Shadow Noise", "T_HairShadowNoise", "hair_shadow_noise"),
            ("Face Line", "T_NPC_C_FaceLine_002", "face_line"),
            ("?Mobile?DropMatcap", "T_Matcap_57", "matcap"),
            ("Flowmap", "T_Flow", "flow_map"),
            ("Central Tex", "T_gravity", "reactor_central_tex"),
            ("Refraction Map", "T_Noise_2", "reactor_refraction_map"),
            ("FlowLight_ColorTex", "T_FX_Noise_402", "reactor_flow_color"),
            ("FlowLight_Mask", "T_FX_Reactor_FlowLight_01", "reactor_flow_mask"),
            ("firetex", "T_FX_FireAll", "emissive_fire_mask"),
            ("noise", "T_FX_Fire2_0_Noise", "distortion_map"),
            ("UnknownParam", "T_Unknown", "none"),
            ("BaseMap_Backface", "T_Back_D", "none"),
            ("MRA Map_Backface", "T_Back_MRA", "none"),
            ("NormalMap2", "T_Extra_N", "none"),
            # Wuthering Waves auxiliary params must not steal roles via _D/_N suffixes.
            ("MainTex", "T_R2T1AnnaMd10011Cloth01_D", "base_map"),
            ("Normal_Roughness_Metallic", "T_R2T1AnnaMd10011Cloth01_N", "normal_map"),
            ("Second_RGB", "T_DefaultColorWhite_D", "none"),
            ("TypeMask", "T_R2T1AnnaMd10011Cloth01_FTM", "none"),
            ("RegionIDTex", "T_R2T1AnnaMd10011Cloth01_RGID", "none"),
            ("Ramp", "T_R2T1AnnaMd10011_Skin", "none"),
            ("R_Noise_A_Mask", "T_DefaultMaskGreen_M", "none"),
        ]
        for param, tex, expected in cases:
            with self.subTest(param=param, tex=tex):
                self.assertEqual(sp.classify_texture_role(param, tex), expected)
        # texture-name fallback when the parameter name is generic
        self.assertEqual(sp.classify_texture_role("Other0", "T_AshleyDefault_Body01_A_MRA"), "mra_map")
        self.assertEqual(sp.classify_texture_role("Other0", "T_AshleyDefault_Body01_A_N"), "normal_map")
        self.assertEqual(sp.classify_texture_role("Other0", "T_FX_Fire2_0_Noise"), "distortion_map")

    def test_signature_and_generic(self):
        self.assertIsNone(sp.is_silver_palace_signature([], ["BaseMap"]))
        self.assertEqual(sp.is_silver_palace_signature([], ["BaseMap", "MRA Map"]), "generic")
        self.assertEqual(sp.is_silver_palace_signature(["M_CharacterPBR"], []), "character_pbr")
        self.assertEqual(sp.is_silver_palace_signature(["M_NewReactor"], []), "reactor")
        self.assertEqual(sp.is_silver_palace_signature(["MIT_GeneralReactor_FlowLight"], []), "reactor")
        self.assertIsNone(sp.is_silver_palace_signature(["M_OtherGameMaterial"], ["Foo", "Bar"]))
        self.assertEqual(sp.is_silver_palace_signature([], ["Lighting Blend Mask", "Wet Mask"]), "generic")
        # Ordinary UE BaseColor/Diffuse + Normal pairs are not SP-distinctive.
        self.assertIsNone(sp.is_silver_palace_signature([], ["BaseMap", "NormalMap"]))
        self.assertIsNone(sp.is_silver_palace_signature([], ["BaseColor", "Normal"]))
        self.assertIsNone(sp.is_silver_palace_signature([], ["Diffuse", "Normal"]))
        self.assertEqual(sp.classify_texture_role("Difference", "T_X"), "none")


class TestSPMaterialSpec(unittest.TestCase):
    def test_spec_methods_and_json(self):
        with tempfile.TemporaryDirectory() as td:
            path = Path(td) / "MI_Test.spmat.json"
            payload = {
                "formatVersion": 1,
                "name": "MI_Test",
                "className": "MaterialInstanceConstant",
                "parentPath": "/Game/Master/MIT_CharacterPBR",
                "master": "character_pbr",
                "blendMode": "masked",
                "twoSided": True,
                "isMasked": True,
                "opacityMaskClipValue": 0.35,
                "ancestors": ["M_CharacterPBR", "MIT_CharacterPBR", "MI_Test"],
                "textures": {"basemap": "T_Base", "mra map": "T_MRA"},
                "roles": {"base_map": "T_Base", "mra_map": "T_MRA"},
                "scalars": {"roughness": 0.75, "dialog": 1.25},
                "vectors": {"fire color 1": [0.1, 0.2, 0.3, 1.0]},
            }
            path.write_text(json.dumps(payload), encoding="utf-8")
            spec = sp.parse_spmat_json(str(path))
            self.assertTrue(spec.is_recognized())
            self.assertEqual(spec.name, "MI_Test")
            self.assertEqual(spec.master, "character_pbr")
            self.assertEqual(spec.blend_mode, "masked")
            self.assertTrue(spec.two_sided)
            self.assertTrue(spec.is_masked)
            self.assertAlmostEqual(spec.opacity_mask_clip, 0.35)
            self.assertEqual(spec.ancestors, payload["ancestors"])
            self.assertEqual(spec.find_texture("base_map"), "T_Base")
            self.assertEqual(spec.find_texture("mra_map"), "T_MRA")
            self.assertIsNone(spec.find_texture("wet_mask"))
            self.assertTrue(spec.has_role("mra_map"))
            self.assertAlmostEqual(spec.get_scalar("Roughness"), 0.75)
            self.assertEqual(spec.get_scalar("missing", 3.0), 3.0)
            self.assertEqual(spec.get_vector("Fire Color 1"), (0.1, 0.2, 0.3, 1.0))
            self.assertEqual(spec.get_vector("missing", (1, 1, 1, 1)), (1, 1, 1, 1))

    def test_malformed_json(self):
        with tempfile.TemporaryDirectory() as td:
            path = Path(td) / "Bad.spmat.json"
            path.write_text("{ not valid json", encoding="utf-8")
            with self.assertRaises(ValueError):
                sp.parse_spmat_json(str(path))
            with self.assertRaises((OSError, ValueError)):
                sp.parse_spmat_json(str(Path(td) / "missing.spmat.json"))

    def test_load_json_case_insensitive_and_fallback(self):
        with tempfile.TemporaryDirectory() as td:
            sub = Path(td) / "Materials"
            sub.mkdir()
            (sub / "MI_JsonOnly.SPMAT.JSON").write_text(json.dumps({
                "formatVersion": 1, "name": "MI_JsonOnly", "master": "skin",
                "blendMode": "masked", "isMasked": True,
                "textures": {"basemap": "T_D", "skin mask": "T_MRA"},
                "roles": {"base_map": "T_D", "mra_map": "T_MRA"},
                "scalars": {}, "vectors": {}, "ancestors": ["M_Skin", "MI_JsonOnly"],
            }), encoding="utf-8")
            spec = sp.load_sp_material_spec("MI_JsonOnly", [td])
            self.assertIsNotNone(spec)
            self.assertEqual(spec.master, "skin")
            self.assertEqual(spec.find_texture("mra_map"), "T_MRA")

            bad = Path(td) / "MI_Bad.spmat.json"
            bad.write_text("{broken", encoding="utf-8")
            props = Path(td) / "MI_Bad.props.txt"
            props.write_text("""Parent = Material3'/Game/Master/M_CharacterPBR.M_CharacterPBR'
TextureParameterValues[2] =
{
    TextureParameterValues[0] =
    {
        ParameterInfo = { Name=BaseMap }
        ParameterValue = Texture2D'/Game/T/T_D.T_D'
        ParameterName = None
    }
    TextureParameterValues[1] =
    {
        ParameterInfo = { Name=MRA Map }
        ParameterValue = Texture2D'/Game/T/T_MRA.T_MRA'
        ParameterName = None
    }
}
""", encoding="utf-8")
            spec2 = sp.load_sp_material_spec("MI_Bad", [td])
            self.assertIsNotNone(spec2)
            self.assertEqual(spec2.master, "character_pbr")
            self.assertEqual(spec2.find_texture("base_map"), "T_D")
            self.assertEqual(spec2.find_texture("mra_map"), "T_MRA")

    def test_props_parent_chain_overrides_and_mobile(self):
        with tempfile.TemporaryDirectory() as td:
            (Path(td) / "M_CharacterPBR.props.txt").write_text("""TwoSided = false
bIsMasked = false
BlendMode = BLEND_Masked (1)
OpacityMaskClipValue = 0.333
""", encoding="utf-8")
            (Path(td) / "MIT_CharacterPBR.props.txt").write_text("""Parent = Material3'/Game/Master/M_CharacterPBR.M_CharacterPBR'
ScalarParameterValues[1] =
{
    ScalarParameterValues[0] =
    {
        ParameterInfo = { Name=Roughness }
        ParameterValue = 0.25
        ParameterName = None
    }
}
TextureParameterValues[1] =
{
    TextureParameterValues[0] =
    {
        ParameterInfo = { Name=BaseMap }
        ParameterValue = Texture2D'/Game/T/T_Parent_D.T_Parent_D'
        ParameterName = None
    }
}
VectorParameterValues[1] =
{
    VectorParameterValues[0] =
    {
        ParameterInfo = { Name=Color Offset in Light }
        ParameterValue = { R=0.5, G=0.75, B=1, A=1 }
        ParameterName = None
    }
}
BasePropertyOverrides =
{
    bOverride_BlendMode = false
    BlendMode = BLEND_Masked (1)
    bOverride_TwoSided = false
    TwoSided = false
    bOverride_OpacityMaskClipValue = false
    OpacityMaskClipValue = 0.3333
}
""", encoding="utf-8")
            (Path(td) / "MI_PropsTest.props.txt").write_text("""Parent = MaterialInstanceConstant'/Game/Master/MIT_CharacterPBR.MIT_CharacterPBR'
ScalarParameterValues[3] =
{
    ScalarParameterValues[0] =
    {
        ParameterInfo = { Name=Roughness }
        ParameterValue = 0.75
        ParameterName = None
    }
    ScalarParameterValues[1] =
    {
        ParameterInfo = { Name=?Mobile?Drop Scale }
        ParameterValue = 0.2
        ParameterName = None
    }
    ScalarParameterValues[2] =
    {
        ParameterInfo = { Name=Aniso Dirction }
        ParameterValue = -0.5
        ParameterName = None
    }
}
TextureParameterValues[4] =
{
    TextureParameterValues[0] =
    {
        ParameterInfo = { Name=BaseMap }
        ParameterValue = Texture2D'/Game/T/T_Base_D.T_Base_D'
        ParameterName = None
    }
    TextureParameterValues[1] =
    {
        ParameterInfo = { Name=MRA Map }
        ParameterValue = Texture2D'/Game/T/T_MRA.T_MRA'
        ParameterName = None
    }
    TextureParameterValues[2] =
    {
        ParameterInfo = { Name=NormalMap }
        ParameterValue = Texture2D'/Game/T/T_N.T_N'
        ParameterName = None
    }
    TextureParameterValues[3] =
    {
        ParameterInfo = { Name=?Mobile?DropMatcap }
        ParameterValue = Texture2D'/Game/T/T_Matcap_57.T_Matcap_57'
        ParameterName = None
    }
}
VectorParameterValues[2] =
{
    VectorParameterValues[0] =
    {
        ParameterInfo = { Name=Color Offset in Light }
        ParameterValue = { R=0.588415, G=0.838542, B=0.788122, A=1 }
        ParameterName = None
    }
    VectorParameterValues[1] =
    {
        ParameterInfo = { Name=Drop Tilling&Offset }
        ParameterValue = { R=300, G=250, B=0, A=0 }
        ParameterName = None
    }
}
BasePropertyOverrides =
{
    bOverride_BlendMode = true
    BlendMode = BLEND_Translucent (2)
    bOverride_TwoSided = true
    TwoSided = true
    bOverride_OpacityMaskClipValue = true
    OpacityMaskClipValue = 0.4
}
""", encoding="utf-8")
            spec = sp.load_sp_material_spec("MI_PropsTest", [td])
            self.assertIsNotNone(spec)
            self.assertEqual(spec.master, "character_pbr")
            self.assertEqual(spec.name, "MI_PropsTest")
            self.assertEqual(spec.ancestors[0], "M_CharacterPBR")
            self.assertEqual(spec.ancestors[-1], "MI_PropsTest")
            self.assertEqual(spec.blend_mode, "translucent")
            self.assertTrue(spec.two_sided)
            # blend override changed away from masked; explicit masked flag was not set
            self.assertFalse(spec.is_masked)
            self.assertAlmostEqual(spec.opacity_mask_clip, 0.4)
            self.assertAlmostEqual(spec.get_scalar("Roughness"), 0.75)
            self.assertAlmostEqual(spec.get_scalar("?mobile?drop scale"), 0.2)
            self.assertAlmostEqual(spec.get_scalar("Aniso Dirction"), -0.5)
            self.assertEqual(spec.get_vector("Color Offset in Light"), (0.588415, 0.838542, 0.788122, 1.0))
            self.assertEqual(spec.find_texture("base_map"), "T_Base_D")
            self.assertEqual(spec.find_texture("normal_map"), "T_N")
            self.assertEqual(spec.find_texture("mra_map"), "T_MRA")
            self.assertFalse(spec.has_role("matcap"))  # DropMatcap is not eye matcap

    def test_props_parse_direct_with_parent_loader(self):
        child = """Parent = MaterialInstanceConstant'/Game/Master/M_CharacterPBR.M_CharacterPBR'
TextureParameterValues[1] =
{
    TextureParameterValues[0] =
    {
        ParameterInfo = { Name=BaseMap }
        ParameterValue = Texture2D'/Game/T/Child_D.Child_D'
        ParameterName = None
    }
}
"""
        parent = sp.SPMaterialSpec(name="M_CharacterPBR", master="character_pbr")
        parent.textures["mra map"] = "T_Parent_MRA"
        spec = sp.parse_props_text(child, parent_loader=lambda name: parent)
        self.assertTrue(spec.is_recognized())
        self.assertEqual(spec.find_texture("base_map"), "Child_D")
        self.assertEqual(spec.find_texture("mra_map"), "T_Parent_MRA")

    def test_mat_fallback(self):
        with tempfile.TemporaryDirectory() as td:
            (Path(td) / "MI_Mat.mat").write_text("""Diffuse=T_Diff_D
Normal=T_Diff_N
Other[0]=T_Diff_MRA
Other[1]=T_Diff_LBMaskSP
""", encoding="utf-8")
            spec = sp.load_sp_material_spec("MI_Mat", [td])
            self.assertIsNotNone(spec)
            self.assertEqual(spec.master, "generic")
            self.assertEqual(spec.find_texture("base_map"), "T_Diff_D")
            self.assertEqual(spec.find_texture("normal_map"), "T_Diff_N")
            self.assertEqual(spec.find_texture("mra_map"), "T_Diff_MRA")
            self.assertEqual(spec.find_texture("lighting_blend_mask"), "T_Diff_LBMaskSP")

            (Path(td) / "MI_Single.mat").write_text("Diffuse=T_Only_D\n")
            self.assertIsNone(sp.load_sp_material_spec("MI_Single", [td]))

    def test_unknown_and_empty(self):
        self.assertIsNone(sp.load_sp_material_spec("DoesNotExist", []))
        spec = sp.parse_mat_text("Diffuse=A\nNormal=B\n")
        self.assertFalse(spec.is_recognized())
        self.assertEqual(spec.master, "unknown")
        self.assertTrue(sp.parse_mat_text("Diffuse=A\nOther[0]=T_MRA\n").is_recognized())
        self.assertFalse(sp.parse_mat_text("").is_recognized())

    def test_unrelated_leaf_names_do_not_activate_sp(self):
        with tempfile.TemporaryDirectory() as td:
            (Path(td) / "M_Unrelated.props.txt").write_text("BlendMode = BLEND_Opaque (0)\n", encoding="utf-8")
            (Path(td) / "MI_Weapon_Skin_Blue.props.txt").write_text("""Parent = Material3'/Game/M_Unrelated.M_Unrelated'
TextureParameterValues[1] =
{
    TextureParameterValues[0] =
    {
        ParameterInfo = { Name=BaseMap }
        ParameterValue = Texture2D'/Game/T/T_D.T_D'
        ParameterName = None
    }
}
""", encoding="utf-8")
            self.assertIsNone(sp.load_sp_material_spec("MI_Weapon_Skin_Blue", [td]))
            (Path(td) / "MI_Weapon_Face_Glass.props.txt").write_text("""Parent = Material3'/Game/M_Unrelated.M_Unrelated'
TextureParameterValues[2] =
{
    TextureParameterValues[0] =
    {
        ParameterInfo = { Name=BaseColor }
        ParameterValue = Texture2D'/Game/T/T_D.T_D'
        ParameterName = None
    }
    TextureParameterValues[1] =
    {
        ParameterInfo = { Name=Normal }
        ParameterValue = Texture2D'/Game/T/T_N.T_N'
        ParameterName = None
    }
}
""", encoding="utf-8")
            self.assertIsNone(sp.load_sp_material_spec("MI_Weapon_Face_Glass", [td]))
            # Two roles including a distinctive MRA role => Generic, never Skin.
            (Path(td) / "MI_Prop_Eye_Generic.props.txt").write_text("""Parent = Material3'/Game/M_Unrelated.M_Unrelated'
TextureParameterValues[2] =
{
    TextureParameterValues[0] =
    {
        ParameterInfo = { Name=BaseMap }
        ParameterValue = Texture2D'/Game/T/T_D.T_D'
        ParameterName = None
    }
    TextureParameterValues[1] =
    {
        ParameterInfo = { Name=MRA Map }
        ParameterValue = Texture2D'/Game/T/T_MRA.T_MRA'
        ParameterName = None
    }
}
""", encoding="utf-8")
            spec = sp.load_sp_material_spec("MI_Prop_Eye_Generic", [td])
            self.assertIsNotNone(spec)
            self.assertEqual(spec.master, "generic")

    def test_props_override_flags_false_and_mobile_fallback(self):
        with tempfile.TemporaryDirectory() as td:
            (Path(td) / "M_CharacterPBR.props.txt").write_text("""TwoSided = false
bIsMasked = false
BlendMode = BLEND_Translucent (2)
OpacityMaskClipValue = 0.333
TextureParameterValues[1] =
{
    TextureParameterValues[0] =
    {
        ParameterInfo = { Name=BaseMap }
        ParameterValue = Texture2D'/Game/T/Parent_D.Parent_D'
        ParameterName = None
    }
}
""", encoding="utf-8")
            (Path(td) / "MI_Hidden_Leaf.props.txt").write_text("""Parent = MaterialInstanceConstant'/Game/M_CharacterPBR.M_CharacterPBR'
ScalarParameterValues[1] =
{
    ScalarParameterValues[0] =
    {
        ParameterInfo = { Name=?Mobile?Drop Scale }
        ParameterValue = 0.2
        ParameterName = None
    }
}
VectorParameterValues[1] =
{
    VectorParameterValues[0] =
    {
        ParameterInfo = { Name=?Mobile?Drop Tilling&Offset }
        ParameterValue = { R=11, G=9, B=0, A=0 }
        ParameterName = None
    }
}
TextureParameterValues[1] =
{
    TextureParameterValues[0] =
    {
        ParameterInfo = { Name=MRA Map }
        ParameterValue = Texture2D'/Game/T/Leaf_MRA.Leaf_MRA'
        ParameterName = None
    }
}
BasePropertyOverrides =
{
    bOverride_BlendMode = false
    BlendMode = BLEND_Opaque (0)
    bOverride_TwoSided = false
    TwoSided = true
    bOverride_OpacityMaskClipValue = false
    OpacityMaskClipValue = 0.9
}
""", encoding="utf-8")
            spec = sp.load_sp_material_spec("MI_Hidden_Leaf", [td])
            self.assertIsNotNone(spec)
            self.assertEqual(spec.master, "character_pbr")
            # False override flags must NOT replace inherited root state.
            self.assertEqual(spec.blend_mode, "translucent")
            self.assertFalse(spec.two_sided)
            self.assertAlmostEqual(spec.opacity_mask_clip, 0.333, places=5)
            self.assertEqual(spec.find_texture("base_map"), "Parent_D")
            self.assertEqual(spec.find_texture("mra_map"), "Leaf_MRA")
            # Mobile-only scalar/vector values are used as fallback when no non-mobile entry exists.
            self.assertAlmostEqual(spec.get_scalar("Drop Scale"), 0.2)
            self.assertEqual(spec.get_vector("Drop Tilling&Offset"), (11.0, 9.0, 0.0, 0.0))

    def test_known_master_mat_fallback(self):
        with tempfile.TemporaryDirectory() as td:
            (Path(td) / "M_Face.mat").write_text("Diffuse=T_Face_D\nNormal=T_Face_N\n", encoding="utf-8")
            spec = sp.load_sp_material_spec("M_Face", [td])
            self.assertIsNotNone(spec)
            self.assertEqual(spec.master, "face")
            self.assertEqual(spec.find_texture("base_map"), "T_Face_D")
            # Unknown generic BaseMap+Normal only .mat is not strict SP anymore.
            (Path(td) / "MI_Prop.mat").write_text("Diffuse=T_D\nNormal=T_N\n", encoding="utf-8")
            self.assertIsNone(sp.load_sp_material_spec("MI_Prop", [td]))

    def test_json_malformed_structure_and_stale_roles(self):
        with tempfile.TemporaryDirectory() as td:
            p1 = Path(td) / "BadTex.spmat.json"
            p1.write_text(json.dumps({"master": "skin", "textures": []}), encoding="utf-8")
            with self.assertRaises(ValueError):
                sp.parse_spmat_json(str(p1))
            p2 = Path(td) / "BadRoles.spmat.json"
            p2.write_text(json.dumps({"master": "skin", "textures": {"basemap": "T_D"}, "roles": []}), encoding="utf-8")
            with self.assertRaises(ValueError):
                sp.parse_spmat_json(str(p2))
            p3 = Path(td) / "Stale.spmat.json"
            p3.write_text(json.dumps({
                "formatVersion": 1, "name": "Stale", "master": "character_pbr",
                "textures": {
                    "basemap": "T_New_D",
                    "basemap_backface": "T_Back_D",
                    "normalmap2": "T_Extra_N",
                    "?mobile?dropmatcap": "T_Matcap_57",
                },
                "roles": {"base_map": "T_Old_D", "matcap": "T_Matcap_57", "normal_map": "T_Extra_N"},
            }), encoding="utf-8")
            spec = sp.parse_spmat_json(str(p3))
            self.assertEqual(spec.find_texture("base_map"), "T_New_D")
            self.assertFalse(spec.has_role("matcap"))
            self.assertFalse(spec.has_role("normal_map"))
            self.assertEqual(spec.roles, {"base_map": "T_New_D"})

    def test_feature_recipe(self):
        def make(master, roles):
            s = sp.SPMaterialSpec(name="X", master=master)
            s.roles = dict(roles)
            return s

        body = make("character_pbr", {
            "base_map": "D", "mra_map": "MRA", "lighting_blend_mask": "LB",
            "anisotropy_mask": "A", "wet_mask": "W", "emissive_fire_mask": "E",
            "glitter_mask": "G",
        })
        r = sp.build_sp_feature_recipe(body)
        for key in ("pbr", "mra", "fresnel", "fire", "wet", "aniso", "glitter", "hair", "eye", "face", "crystal", "reactor"):
            self.assertIn(key, r)
        self.assertFalse(r["reactor"])
        self.assertTrue(r["pbr"] and r["mra"] and r["fresnel"] and r["fire"] and r["wet"] and r["aniso"] and r["glitter"])
        self.assertFalse(r["hair"] or r["eye"] or r["face"] or r["crystal"])
        hair = make("new_hair", {"base_map": "D", "hair_gradient": "H", "matcap": "M"})
        rh = sp.build_sp_feature_recipe(hair)
        self.assertTrue(rh["hair"] and rh["pbr"])
        self.assertFalse(rh["eye"] or rh["crystal"])
        eye = make("eye_matcap", {"base_map": "D", "matcap": "M"})
        re = sp.build_sp_feature_recipe(eye)
        self.assertTrue(re["eye"] and not re["hair"])
        crystal = make("crystal_shoes", {"base_map": "D", "matcap": "M", "glitter_texture": "G"})
        rc = sp.build_sp_feature_recipe(crystal)
        self.assertTrue(rc["crystal"] and rc["glitter"] and rc["fresnel"] is False)
        face = make("face", {"base_map": "D", "lighting_blend_mask": "LB"})
        rf = sp.build_sp_feature_recipe(face)
        self.assertTrue(rf["face"] and rf["fresnel"])
        reactor = make("reactor", {
            "reactor_central_tex": "T_gravity",
            "reactor_refraction_map": "T_Noise_2",
            "reactor_flow_color": "T_FX_Noise_402",
            "reactor_flow_mask": "T_FX_Reactor_FlowLight_01",
        })
        rr = sp.build_sp_feature_recipe(reactor)
        self.assertTrue(rr["pbr"] and rr["reactor"])
        self.assertFalse(rr["fresnel"] or rr["hair"] or rr["eye"])
        self.assertIn("tuning", r)
        self.assertIn("specular_scale", r["tuning"])

    def test_wuwa_material_roles_and_props(self):
        self.assertEqual(sp.MASTER_WUWA, "wuwa")
        with tempfile.TemporaryDirectory() as td:
            (Path(td) / "M_CharV2_Com.props.txt").write_text(
                "BlendMode = BLEND_Opaque (0)\nTwoSided = false\n",
                encoding="utf-8",
            )
            (Path(td) / "MI_R2T1AnnaMd10011Cloth01.props.txt").write_text("""Parent = Material3'/Game/Aki/Render/Shaders/Character/M_CharV2_Com.M_CharV2_Com'
BasePropertyOverrides =
{
    bOverride_BlendMode = true
    BlendMode = BLEND_Masked (1)
    bOverride_TwoSided = true
    TwoSided = true
    bOverride_OpacityMaskClipValue = true
    OpacityMaskClipValue = 0.3
}
TextureParameterValues[8] =
{
    TextureParameterValues[0] =
    {
        ParameterInfo = { Name=MainTex }
        ParameterValue = Texture2D'/Game/Aki/Cloth/T_Cloth01_D.T_Cloth01_D'
        ParameterName = None
    }
    TextureParameterValues[1] =
    {
        ParameterInfo = { Name=TypeMask }
        ParameterValue = Texture2D'/Game/Aki/Cloth/T_Cloth01_FTM.T_Cloth01_FTM'
        ParameterName = None
    }
    TextureParameterValues[2] =
    {
        ParameterInfo = { Name=RegionIDTex }
        ParameterValue = Texture2D'/Game/Aki/Cloth/T_Cloth01_RGID.T_Cloth01_RGID'
        ParameterName = None
    }
    TextureParameterValues[3] =
    {
        ParameterInfo = { Name=Ramp }
        ParameterValue = Texture2D'/Game/Aki/Cloth/T_Skin.T_Skin'
        ParameterName = None
    }
    TextureParameterValues[4] =
    {
        ParameterInfo = { Name=Normal_Roughness_Metallic }
        ParameterValue = Texture2D'/Game/Aki/Cloth/T_Cloth01_N.T_Cloth01_N'
        ParameterName = None
    }
    TextureParameterValues[5] =
    {
        ParameterInfo = { Name=MatCapTex }
        ParameterValue = Texture2D'/Game/Aki/Cloth/T_MC_premake25_D.T_MC_premake25_D'
        ParameterName = None
    }
    TextureParameterValues[6] =
    {
        ParameterInfo = { Name=R_Noise_A_Mask }
        ParameterValue = Texture2D'/Game/Aki/T_DefaultMaskGreen_M.T_DefaultMaskGreen_M'
        ParameterName = None
    }
    TextureParameterValues[7] =
    {
        ParameterInfo = { Name=Second_RGB }
        ParameterValue = Texture2D'/Game/Aki/T_DefaultColorWhite_D.T_DefaultColorWhite_D'
        ParameterName = None
    }
    TextureParameterValues[8] =
    {
        ParameterInfo = { Name=d }
        ParameterValue = Texture2D'/Game/Aki/T_3XingStar_D.T_3XingStar_D'
        ParameterName = None
    }
}
""", encoding="utf-8")
            spec = sp.load_sp_material_spec("MI_R2T1AnnaMd10011Cloth01", [td])
            self.assertIsNotNone(spec)
            self.assertEqual(spec.master, "wuwa")
            self.assertEqual(spec.blend_mode, "masked")
            self.assertTrue(spec.is_masked)
            self.assertTrue(spec.two_sided)
            self.assertAlmostEqual(spec.opacity_mask_clip, 0.3)
            self.assertEqual(spec.find_texture("base_map"), "T_Cloth01_D")
            self.assertEqual(spec.find_texture("normal_map"), "T_Cloth01_N")
            self.assertEqual(spec.find_texture("matcap"), "T_MC_premake25_D")

            # A stale pre-fix WuWa .spmat.json sidecar must still re-derive correct roles.
            with open(Path(td) / "MI_WuWaStale.spmat.json", "w", encoding="utf-8") as handle:
                json.dump({
                    "formatVersion": 1, "name": "MI_WuWaStale", "master": "generic",
                    "blendMode": "opaque", "twoSided": False,
                    "textures": {
                        "maintex": "T_Cloth01_D", "typemask": "T_Cloth01_FTM",
                        "normal_roughness_metallic": "T_Cloth01_N",
                        "second_rgb": "T_DefaultColorWhite_D", "d": "T_3XingStar_D",
                    },
                    "roles": {"base_map": "T_3XingStar_D"},
                    "scalars": {}, "vectors": {}, "ancestors": ["M_CharV2_Com", "MI_WuWaStale"],
                }, handle)
            stale = sp.load_sp_material_spec("MI_WuWaStale", [td])
            self.assertIsNotNone(stale)
            self.assertEqual(stale.master, "wuwa")
            self.assertEqual(stale.find_texture("base_map"), "T_Cloth01_D")
            self.assertEqual(stale.find_texture("normal_map"), "T_Cloth01_N")

    def test_pure_module_does_not_import_bpy(self):
        self.assertNotIn("bpy", sys.modules)


if __name__ == "__main__":
    unittest.main()
