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

    def test_wuwa_roles_and_family(self):
        self.assertEqual(sp.WUWA_FAMILY_UNKNOWN, "unknown")
        self.assertEqual(sp.WUWA_FAMILY_GENERIC, "generic")
        self.assertEqual(sp.WUWA_FAMILY_BODY, "body")
        self.assertEqual(sp.WUWA_FAMILY_HAIR, "hair")
        self.assertEqual(sp.WUWA_FAMILY_FACE, "face")
        self.assertEqual(sp.WUWA_FAMILY_EYE, "eye")
        self.assertEqual(sp.WUWA_FAMILY_OUTLINE, "outline")
        self.assertEqual(sp.WUWA_FAMILY_STENCIL, "stencil")
        self.assertEqual(sp.WUWA_FAMILY_WEAPON, "weapon")
        self.assertEqual(sp.WUWA_FAMILY_EFFECT, "effect")
        self.assertEqual(sp.ROLE_TYPE_MASK, "type_mask")
        self.assertEqual(sp.ROLE_REGION_ID, "region_id")
        self.assertEqual(sp.ROLE_RAMP, "ramp")
        self.assertEqual(sp.ROLE_SIGNAL_MASK, "signal_mask")
        self.assertEqual(sp.ROLE_HAIR_UV, "hair_uv")
        self.assertEqual(sp.ROLE_EYE_EM, "eye_em")
        self.assertEqual(sp.ROLE_EYE_HIGHLIGHT, "eye_highlight")
        self.assertEqual(sp.ROLE_SECOND_MAP, "second_map")
        self.assertEqual(sp.ROLE_NOISE_MASK, "noise_mask")
        self.assertEqual(sp.ROLE_FX_MAP, "fx_map")
        self.assertEqual(sp.ROLE_DETAIL_MAP, "detail_map")
        self.assertEqual(sp.ROLE_DISSOLVE_MAP, "dissolve_map")

        cases = [
            ("MainTex", "T_X_D", "base_map"),
            ("Normal_Roughness_Metallic", "T_X_N", "normal_map"),
            ("TypeMask", "T_X_FTM", "type_mask"),
            ("RegionIDTex", "T_X_RGID", "region_id"),
            ("Ramp", "T_Skin", "ramp"),
            ("MatCapTex", "T_MC", "matcap"),
            ("MaskTex", "T_Face_SDF", "signal_mask"),
            ("HairUVMap", "T_Hair_HN", "hair_uv"),
            ("EM", "T_Eye_EM", "eye_em"),
            ("HeightLightMap", "T_Eye_EG", "eye_highlight"),
            ("Second_RGB", "T_Second_D", "second_map"),
            ("R_Noise_A_Mask", "T_Mask", "noise_mask"),
            ("Down01_FX", "T_Down01_FX", "fx_map"),
            ("DetailTex", "T_Detail", "detail_map"),
            ("DissolveTex", "T_Dissolve", "dissolve_map"),
            ("?Mobile?TypeMask", "T_X_FTM", "type_mask"),
            ("?Mobile?EM", "T_Eye", "eye_em"),
            ("Mask Tex", "T_Face", "signal_mask"),
            ("Height Light Map", "T_Eye", "eye_highlight"),
            ("Hair UV Map", "T_Hair", "hair_uv"),
            ("R Noise A Mask", "T_Mask", "noise_mask"),
            ("Aux", "T_X_D", "base_map"),
            ("Aux", "T_X_N", "normal_map"),
            ("Aux", "T_X_RGID", "region_id"),
            ("Aux", "T_X_FTM", "type_mask"),
            ("Aux", "T_X_SDF", "signal_mask"),
            ("Aux", "T_X_HM", "signal_mask"),
            ("Aux", "T_X_HN", "hair_uv"),
            ("Aux", "T_X_EM", "eye_em"),
            ("Aux", "T_X_EG", "eye_highlight"),
            ("UnknownAux", "T_X", "none"),
        ]
        for param, tex, expected in cases:
            with self.subTest(param=param, tex=tex):
                self.assertEqual(sp.classify_wuwa_texture_role(param, tex), expected)

        textures = {
            "MainTex": "T_Body_D",
            "Normal_Roughness_Metallic": "T_Body_N",
            "TypeMask": "T_Body_FTM",
            "RegionIDTex": "T_Body_RGID",
            "Ramp": "T_Ramp",
            "MatCapTex": "T_MC",
            "MaskTex": "T_Face_SDF",
            "HairUVMap": "T_Hair_HN",
            "EM": "T_Eye_EM",
            "HeightLightMap": "T_Eye_EG",
            "Second_RGB": "T_Second_D",
            "R_Noise_A_Mask": "T_Mask",
            "Down01_FX": "T_Down01_FX",
            "DetailTex": "T_Detail",
            "DissolveTex": "T_Dissolve",
        }
        roles = sp.derive_wuwa_roles(textures)
        expected = {
            "base_map": "T_Body_D",
            "normal_map": "T_Body_N",
            "type_mask": "T_Body_FTM",
            "region_id": "T_Body_RGID",
            "ramp": "T_Ramp",
            "matcap": "T_MC",
            "signal_mask": "T_Face_SDF",
            "hair_uv": "T_Hair_HN",
            "eye_em": "T_Eye_EM",
            "eye_highlight": "T_Eye_EG",
            "second_map": "T_Second_D",
            "noise_mask": "T_Mask",
            "fx_map": "T_Down01_FX",
            "detail_map": "T_Detail",
            "dissolve_map": "T_Dissolve",
        }
        self.assertEqual(set(roles.keys()), set(expected.keys()))
        for role, name in expected.items():
            self.assertEqual(roles[role], name)

        # Mobile entries do not override desktop entries; later equal entries win.
        preferred = sp.derive_wuwa_roles({
            "MainTex": "T_Desktop_D",
            "?Mobile?MainTex": "T_Mobile_D",
            "TypeMask": "T_First_FTM",
            "FTM": "T_Leaf_FTM",
        })
        self.assertEqual(preferred["base_map"], "T_Desktop_D")
        self.assertEqual(preferred["type_mask"], "T_Leaf_FTM")
        # Explicit parameter names beat later texture-suffix guesses (root-default _D textures).
        later_suffix = sp.derive_wuwa_roles({
            "MainTex": "T_Body_D",
            "d": "T_Last_D",
        })
        self.assertEqual(later_suffix["base_map"], "T_Body_D")
        # Root-default lookalike params must not steal explicit MainTex/Ramp roles.
        root_collisions = sp.derive_wuwa_roles({
            "MainTexSwitchMap": "T_DefaultColorMainSwitchTex_D",
            "HairRamp": "T_RemapColor_V01",
            "MainTex": "T_Body_D",
            "Ramp": "T_Skin",
        })
        self.assertEqual(root_collisions["base_map"], "T_Body_D")
        self.assertEqual(root_collisions["ramp"], "T_Skin")
        signal_priority = sp.derive_wuwa_roles({
            "sdf": "T_X_SDF",
            "MaskTex": "T_Hair_HM",
        })
        self.assertEqual(signal_priority["signal_mask"], "T_Hair_HM")

        # Default spec constructor stays compatible with existing callers.
        plain = sp.SPMaterialSpec()
        self.assertFalse(plain.is_wuwa)
        self.assertEqual(plain.wuwa_family, "unknown")
        self.assertFalse(plain.get_switch("UsePBR"))
        self.assertTrue(plain.get_switch("UsePBR", True))

        generic = sp.SPMaterialSpec(name="MI_Generic", master="wuwa", ancestors=["M_Generic_Test"])
        sp.finalize_wuwa_spec(generic)
        self.assertEqual(generic.master, "wuwa")
        self.assertTrue(generic.is_wuwa)
        self.assertEqual(generic.wuwa_family, "generic")
        body = sp.SPMaterialSpec(name="MI_Body", master="wuwa", ancestors=["M_CharV2_Com"])
        sp.finalize_wuwa_spec(body)
        self.assertEqual(body.wuwa_family, "body")
        hair = sp.SPMaterialSpec(
            name="MI_Hair", master="wuwa", ancestors=["M_CharV2_Com"],
            textures={"HairUVMap": "T_Hair_HN"},
        )
        sp.finalize_wuwa_spec(hair)
        self.assertEqual(hair.wuwa_family, "hair")
        self.assertTrue(hair.has_role("hair_uv"))
        hair_recipe = sp.build_wuwa_feature_recipe(hair)
        self.assertTrue(hair_recipe["hair"])
        self.assertTrue(hair_recipe["hair_features"])
        # Root-default hair params/roles alone must not classify body/face as hair.
        root_body = sp.SPMaterialSpec(
            name="MI_Cloth", master="wuwa",
            ancestors=["M_CharV2_Com", "MI_CharV2_Body"],
            textures={
                "MainTex": "T_Cloth_D",
                "HairUVMap": "T_DefaultColorWhite_Linear_D",
                "HairRamp": "T_RemapColor_V01",
            },
            scalars={"UseHairColorGradient": 0.5, "0_HairMaskChannel": 0.0},
            switches={"UseUVGradient": True},
        )
        sp.finalize_wuwa_spec(root_body)
        self.assertEqual(root_body.wuwa_family, "body")
        self.assertTrue(root_body.has_role("hair_uv"))
        root_body_recipe = sp.build_wuwa_feature_recipe(root_body)
        self.assertFalse(root_body_recipe["hair"])
        self.assertFalse(root_body_recipe["hair_features"])
        root_face = sp.SPMaterialSpec(
            name="MI_CustomSkin", master="wuwa",
            ancestors=["M_CharV2_Com", "MI_CharV2_Face"],
            textures={
                "HairUVMap": "T_DefaultColorWhite_Linear_D",
                "HairRamp": "T_RemapColor_V01",
                "MaskTex": "T_Face_SDF",
            },
            scalars={"UseHairColorGradient": 0.5, "0_HairMaskChannel": 0.0},
            switches={"UseSDFShadow": True},
        )
        sp.finalize_wuwa_spec(root_face)
        self.assertEqual(root_face.wuwa_family, "face")
        root_face_recipe = sp.build_wuwa_feature_recipe(root_face)
        self.assertFalse(root_face_recipe["hair"])
        self.assertFalse(root_face_recipe["hair_features"])
        # Face with a real HairUVMap + face SDF still never gets hair features.
        face_hair_uv = sp.SPMaterialSpec(
            name="MI_CustomFaceAlt", master="wuwa",
            ancestors=["M_CharV2_Com", "MI_CharV2_Face"],
            textures={
                "HairUVMap": "T_Hair_HN",
                "MaskTex": "T_Face_SDF",
            },
            switches={"UseSDFShadow": True},
        )
        sp.finalize_wuwa_spec(face_hair_uv)
        self.assertEqual(face_hair_uv.wuwa_family, "face")
        self.assertFalse(sp.build_wuwa_feature_recipe(face_hair_uv)["hair_features"])
        # Genuine body role-pair fallback (real HN + _HM) still enables hair.
        body_hair_roles = sp.SPMaterialSpec(
            name="MI_BodyFlow", master="wuwa",
            ancestors=["M_CharV2_Com", "MI_CharV2_Body"],
            textures={
                "HairUVMap": "T_Hair_HN",
                "MaskTex": "T_Hair_HM",
            },
        )
        sp.finalize_wuwa_spec(body_hair_roles)
        self.assertEqual(body_hair_roles.wuwa_family, "body")
        body_hair_recipe = sp.build_wuwa_feature_recipe(body_hair_roles)
        self.assertFalse(body_hair_recipe["hair"])
        self.assertTrue(body_hair_recipe["hair_features"])
        # Face SDF SignalMask never counts as a hair mask for a body fallback.
        body_face_sdf = sp.SPMaterialSpec(
            name="MI_BodySdf", master="wuwa",
            ancestors=["M_CharV2_Com", "MI_CharV2_Body"],
            textures={
                "HairUVMap": "T_Hair_HN",
                "MaskTex": "T_Face_SDF",
            },
        )
        sp.finalize_wuwa_spec(body_face_sdf)
        self.assertFalse(sp.build_wuwa_feature_recipe(body_face_sdf)["hair_features"])
        bangs = sp.SPMaterialSpec(name="MI_Bangs", master="wuwa", ancestors=["M_CharV2_Com"])
        sp.finalize_wuwa_spec(bangs)
        self.assertEqual(bangs.wuwa_family, "hair")
        bangs_recipe = sp.build_wuwa_feature_recipe(bangs)
        self.assertTrue(bangs_recipe["hair"])
        self.assertTrue(bangs_recipe["hair_features"])
        for switch_name in ("UseHairHighlight", "UseHairVCGradient"):
            with self.subTest(switch=switch_name):
                hair_switch = sp.SPMaterialSpec(
                    name="MI_CustomPart", master="wuwa",
                    ancestors=["M_CharV2_Com", "MI_CharV2_Body"],
                    switches={switch_name: True},
                )
                sp.finalize_wuwa_spec(hair_switch)
                self.assertEqual(hair_switch.wuwa_family, "hair")
        skin_ramp_body = sp.SPMaterialSpec(
            name="MI_DownWithSkinRamp", master="wuwa",
            ancestors=["M_CharV2_Com", "MI_CharV2_Body"],
            switches={"UseOnlySkinRampColor": True},
        )
        sp.finalize_wuwa_spec(skin_ramp_body)
        self.assertEqual(skin_ramp_body.wuwa_family, "body")

    def test_wuwa_root_defaults_switches_and_props_chain(self):
        with tempfile.TemporaryDirectory() as td:
            (Path(td) / "M_CharV2_Com.props.txt").write_text("""CollectedScalarParameters[0] =
{
    Value=0.3 Name=RampInt
}
CollectedVectorParameters[0] =
{
    {R=1,G=1,B=1,A=1} Name=BaseColorTint
}
CollectedTextureParameters[0] =
{
    Texture=Texture2D'/Game/T/T_Root_D.T_Root_D' Name=MainTex
}
StaticSwitchParameters[0] =
{
    Value=true ParameterInfo={Name=UseRampColor} bOverride=true
}
""", encoding="utf-8")
            (Path(td) / "MI_CharV2_Body.props.txt").write_text("""Parent = Material3'/Game/M_CharV2_Com.M_CharV2_Com'
StaticSwitchParameters[0] =
{
    ParameterInfo = { Name=UsePBR }
    Value = true
    bOverride = true
}
StaticSwitchParameters[1] =
{
    ParameterInfo = { Name=UseDefaultOverride }
    Value = true
}
""", encoding="utf-8")
            (Path(td) / "MI_TestCloth.props.txt").write_text("""Parent = MaterialInstanceConstant'/Game/MI_CharV2_Body.MI_CharV2_Body'
BlendMode = BLEND_Masked (1)
TwoSided = true
OpacityMaskClipValue = 0.3
ScalarParameterValues[1] =
{
    ScalarParameterValues[0] =
    {
        ParameterInfo = { Name=RampInt }
        ParameterValue = 0.7
        ParameterName = None
    }
}
TextureParameterValues[8] =
{
    TextureParameterValues[0] =
    {
        ParameterInfo = { Name=MainTex }
        ParameterValue = Texture2D'/Game/Aki/Cloth/T_TestCloth_D.T_TestCloth_D'
        ParameterName = None
    }
    TextureParameterValues[1] =
    {
        ParameterInfo = { Name=TypeMask }
        ParameterValue = Texture2D'/Game/Aki/Cloth/T_TestCloth_FTM.T_TestCloth_FTM'
        ParameterName = None
    }
    TextureParameterValues[2] =
    {
        ParameterInfo = { Name=RegionIDTex }
        ParameterValue = Texture2D'/Game/Aki/Cloth/T_TestCloth_RGID.T_TestCloth_RGID'
        ParameterName = None
    }
    TextureParameterValues[3] =
    {
        ParameterInfo = { Name=Normal_Roughness_Metallic }
        ParameterValue = Texture2D'/Game/Aki/Cloth/T_TestCloth_N.T_TestCloth_N'
        ParameterName = None
    }
    TextureParameterValues[4] =
    {
        ParameterInfo = { Name=Ramp }
        ParameterValue = Texture2D'/Game/Aki/Cloth/T_Skin.T_Skin'
        ParameterName = None
    }
    TextureParameterValues[5] =
    {
        ParameterInfo = { Name=MatCapTex }
        ParameterValue = Texture2D'/Game/Aki/Cloth/T_MC.T_MC'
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
}
StaticSwitchParameters[0] =
{
    ParameterInfo = { Name=UseHairHighlight }
    Value = true
    bOverride = false
}
""", encoding="utf-8")

            parent = sp.load_sp_material_spec("MI_CharV2_Body", [td])
            self.assertIsNotNone(parent)
            self.assertEqual(parent.master, "wuwa")
            self.assertTrue(parent.is_wuwa)
            self.assertEqual(parent.wuwa_family, "body")
            self.assertAlmostEqual(parent.get_scalar("RampInt"), 0.3)
            self.assertEqual(parent.get_vector("BaseColorTint"), (1.0, 1.0, 1.0, 1.0))
            self.assertEqual(parent.find_texture("base_map"), "T_Root_D")
            self.assertTrue(parent.get_switch("UseRampColor"))
            self.assertTrue(parent.get_switch("UsePBR"))
            self.assertFalse(parent.get_switch("UseDefaultOverride"))
            self.assertNotIn("usedefaultoverride", parent.switches)

            spec = sp.load_sp_material_spec("MI_TestCloth", [td])
            self.assertIsNotNone(spec)
            self.assertEqual(spec.master, "wuwa")
            self.assertTrue(spec.is_wuwa)
            self.assertEqual(spec.wuwa_family, "body")
            self.assertTrue(spec.get_switch("UseRampColor"))
            self.assertTrue(spec.get_switch("UsePBR"))
            self.assertFalse(spec.get_switch("usedefaultoverride"))
            self.assertFalse(spec.get_switch("UseHairHighlight"))
            self.assertFalse(spec.get_switch("MissingSwitch"))
            self.assertTrue(spec.get_switch("MissingSwitch", True))
            self.assertAlmostEqual(spec.get_scalar("RampInt"), 0.7)
            self.assertEqual(spec.get_vector("BaseColorTint"), (1.0, 1.0, 1.0, 1.0))
            self.assertEqual(spec.blend_mode, "masked")
            self.assertTrue(spec.is_masked)
            self.assertTrue(spec.two_sided)
            self.assertAlmostEqual(spec.opacity_mask_clip, 0.3)
            expected_roles = {
                "base_map": "T_TestCloth_D",
                "normal_map": "T_TestCloth_N",
                "type_mask": "T_TestCloth_FTM",
                "region_id": "T_TestCloth_RGID",
                "ramp": "T_Skin",
                "matcap": "T_MC",
                "noise_mask": "T_DefaultMaskGreen_M",
                "second_map": "T_DefaultColorWhite_D",
            }
            for role, name in expected_roles.items():
                with self.subTest(role=role):
                    self.assertEqual(spec.find_texture(role), name)
            self.assertEqual(set(spec.roles.keys()), set(expected_roles.keys()))

    def test_wuwa_realistic_root_hair_defaults(self):
        with tempfile.TemporaryDirectory() as td:
            (Path(td) / "M_CharV2_Com.props.txt").write_text("""BlendMode = BLEND_Opaque (0)
CollectedScalarParameters[0] =
{
    Value=0.5 Name=UseHairColorGradient
}
CollectedScalarParameters[1] =
{
    Value=0 Name=0_HairMaskChannel
}
CollectedTextureParameters[0] =
{
    Texture=Texture2D'/Game/T/T_DefaultColorWhite_Linear_D.T_DefaultColorWhite_Linear_D' Name=HairUVMap
}
CollectedTextureParameters[1] =
{
    Texture=Texture2D'/Game/T/T_RemapColor_V01.T_RemapColor_V01' Name=HairRamp
}
StaticSwitchParameters[0] =
{
    ParameterInfo = { Name=UseHairHighlight }
    Value = true
    bOverride = true
}
""", encoding="utf-8")
            (Path(td) / "MI_CharV2_Body.props.txt").write_text(
                "Parent = Material3'/Game/M_CharV2_Com.M_CharV2_Com'\n",
                encoding="utf-8",
            )
            (Path(td) / "MI_CharV2_Face.props.txt").write_text(
                "Parent = Material3'/Game/M_CharV2_Com.M_CharV2_Com'\n",
                encoding="utf-8",
            )
            (Path(td) / "MI_ClothProps.props.txt").write_text("""Parent = MaterialInstanceConstant'/Game/MI_CharV2_Body.MI_CharV2_Body'
TextureParameterValues[2] =
{
    TextureParameterValues[0] =
    {
        ParameterInfo = { Name=MainTex }
        ParameterValue = Texture2D'/Game/T/T_ClothProps_D.T_ClothProps_D'
        ParameterName = None
    }
    TextureParameterValues[1] =
    {
        ParameterInfo = { Name=TypeMask }
        ParameterValue = Texture2D'/Game/T/T_ClothProps_FTM.T_ClothProps_FTM'
        ParameterName = None
    }
}
StaticSwitchParameters[0] =
{
    ParameterInfo = { Name=UseUVGradient }
    Value = true
    bOverride = true
}
""", encoding="utf-8")
            (Path(td) / "MI_CustomFaceProps.props.txt").write_text("""Parent = MaterialInstanceConstant'/Game/MI_CharV2_Face.MI_CharV2_Face'
TextureParameterValues[1] =
{
    TextureParameterValues[0] =
    {
        ParameterInfo = { Name=MaskTex }
        ParameterValue = Texture2D'/Game/T/T_Face_SDF.T_Face_SDF'
        ParameterName = None
    }
}
StaticSwitchParameters[0] =
{
    ParameterInfo = { Name=UseSDFShadow }
    Value = true
    bOverride = true
}
""", encoding="utf-8")
            (Path(td) / "MI_BangsProps.props.txt").write_text(
                "Parent = MaterialInstanceConstant'/Game/MI_CharV2_Body.MI_CharV2_Body'\n",
                encoding="utf-8",
            )
            (Path(td) / "MI_CustomVCSwitch.props.txt").write_text("""Parent = MaterialInstanceConstant'/Game/MI_CharV2_Body.MI_CharV2_Body'
StaticSwitchParameters[0] =
{
    ParameterInfo = { Name=UseHairVCGradient }
    Value = true
    bOverride = true
}
""", encoding="utf-8")
            (Path(td) / "MI_CustomHighlightOverride.props.txt").write_text("""Parent = MaterialInstanceConstant'/Game/MI_CharV2_Body.MI_CharV2_Body'
StaticSwitchParameters[0] =
{
    ParameterInfo = { Name=UseHairHighlight }
    Value = true
    bOverride = true
}
""", encoding="utf-8")
            (Path(td) / "MI_DownProps.props.txt").write_text("""Parent = MaterialInstanceConstant'/Game/MI_CharV2_Body.MI_CharV2_Body'
StaticSwitchParameters[0] =
{
    ParameterInfo = { Name=UseOnlySkinRampColor }
    Value = true
    bOverride = true
}
""", encoding="utf-8")

            cloth = sp.load_sp_material_spec("MI_ClothProps", [td])
            self.assertIsNotNone(cloth)
            self.assertEqual(cloth.master, "wuwa")
            self.assertEqual(cloth.wuwa_family, "body")
            self.assertTrue(cloth.has_role("hair_uv"))
            self.assertTrue(cloth.get_switch("UseHairHighlight"))
            self.assertEqual(cloth.get_scalar("UseHairColorGradient"), 0.5)
            self.assertEqual(cloth.get_scalar("0_HairMaskChannel"), 0.0)
            cloth_recipe = sp.build_wuwa_feature_recipe(cloth)
            self.assertFalse(cloth_recipe["hair"])
            self.assertFalse(cloth_recipe["hair_features"])

            face = sp.load_sp_material_spec("MI_CustomFaceProps", [td])
            self.assertIsNotNone(face)
            self.assertEqual(face.master, "wuwa")
            self.assertEqual(face.wuwa_family, "face")
            self.assertEqual(face.find_texture("signal_mask"), "T_Face_SDF")
            face_recipe = sp.build_wuwa_feature_recipe(face)
            self.assertFalse(face_recipe["hair"])
            self.assertFalse(face_recipe["hair_features"])

            bangs = sp.load_sp_material_spec("MI_BangsProps", [td])
            self.assertEqual(bangs.wuwa_family, "hair")

            vc_switch = sp.load_sp_material_spec("MI_CustomVCSwitch", [td])
            self.assertEqual(vc_switch.wuwa_family, "hair")

            highlight_override = sp.load_sp_material_spec(
                "MI_CustomHighlightOverride", [td]
            )
            self.assertEqual(highlight_override.wuwa_family, "hair")

            down = sp.load_sp_material_spec("MI_DownProps", [td])
            self.assertEqual(down.wuwa_family, "body")

    def test_wuwa_families_and_parameter_only(self):
        with tempfile.TemporaryDirectory() as td:
            def write_root(name):
                (Path(td) / (name + ".props.txt")).write_text(
                    "BlendMode = BLEND_Opaque (0)\n", encoding="utf-8"
                )

            def write_leaf(name, parent, body=""):
                text = "Parent = Material3'/Game/%s.%s'\n%s" % (parent, parent, body)
                (Path(td) / (name + ".props.txt")).write_text(text, encoding="utf-8")

            write_root("M_CharV2_Com")
            write_leaf("MI_HairProps", "M_CharV2_Com", """TextureParameterValues[2] =
{
    TextureParameterValues[0] =
    {
        ParameterInfo = { Name=HairUVMap }
        ParameterValue = Texture2D'/Game/T/T_Hair_HN.T_Hair_HN'
        ParameterName = None
    }
    TextureParameterValues[1] =
    {
        ParameterInfo = { Name=MaskTex }
        ParameterValue = Texture2D'/Game/T/T_Hair_HM.T_Hair_HM'
        ParameterName = None
    }
}
""")
            hair = sp.load_sp_material_spec("MI_HairProps", [td])
            self.assertIsNotNone(hair)
            self.assertEqual(hair.master, "wuwa")
            self.assertEqual(hair.wuwa_family, "hair")
            self.assertEqual(hair.find_texture("hair_uv"), "T_Hair_HN")
            self.assertEqual(hair.find_texture("signal_mask"), "T_Hair_HM")

            write_leaf("MI_FaceSwitch", "M_CharV2_Com", """StaticSwitchParameters[0] =
{
    ParameterInfo = { Name=UseFaceRamp }
    Value = true
    bOverride = true
}
""")
            face = sp.load_sp_material_spec("MI_FaceSwitch", [td])
            self.assertIsNotNone(face)
            self.assertEqual(face.master, "wuwa")
            self.assertEqual(face.wuwa_family, "face")
            self.assertTrue(face.get_switch("UseFaceRamp"))

            write_leaf("MI_FaceSdf", "M_CharV2_Com", """TextureParameterValues[1] =
{
    TextureParameterValues[0] =
    {
        ParameterInfo = { Name=MaskTex }
        ParameterValue = Texture2D'/Game/T/T_Face_SDF.T_Face_SDF'
        ParameterName = None
    }
}
""")
            face_sdf = sp.load_sp_material_spec("MI_FaceSdf", [td])
            self.assertIsNotNone(face_sdf)
            self.assertEqual(face_sdf.master, "wuwa")
            self.assertEqual(face_sdf.wuwa_family, "face")
            self.assertEqual(face_sdf.find_texture("signal_mask"), "T_Face_SDF")

            write_root("M_Char_Eye")
            write_leaf("MI_EyeProps", "M_Char_Eye", """TextureParameterValues[2] =
{
    TextureParameterValues[0] =
    {
        ParameterInfo = { Name=EM }
        ParameterValue = Texture2D'/Game/T/T_Eye_EM.T_Eye_EM'
        ParameterName = None
    }
    TextureParameterValues[1] =
    {
        ParameterInfo = { Name=HeightLightMap }
        ParameterValue = Texture2D'/Game/T/T_Eye_EG.T_Eye_EG'
        ParameterName = None
    }
}
""")
            eye = sp.load_sp_material_spec("MI_EyeProps", [td])
            self.assertIsNotNone(eye)
            self.assertEqual(eye.master, "wuwa")
            self.assertEqual(eye.wuwa_family, "eye")
            self.assertEqual(eye.find_texture("eye_em"), "T_Eye_EM")
            self.assertEqual(eye.find_texture("eye_highlight"), "T_Eye_EG")

            write_root("M_CharacterOutline")
            write_leaf("MI_OutlineProps", "M_CharacterOutline")
            outline = sp.load_sp_material_spec("MI_OutlineProps", [td])
            self.assertIsNotNone(outline)
            self.assertEqual(outline.master, "wuwa")
            self.assertEqual(outline.wuwa_family, "outline")

            write_root("M_WriteStencil")
            write_leaf("MI_StencilProps", "M_WriteStencil")
            stencil = sp.load_sp_material_spec("MI_StencilProps", [td])
            self.assertIsNotNone(stencil)
            self.assertEqual(stencil.master, "wuwa")
            self.assertEqual(stencil.wuwa_family, "stencil")

            write_root("M_Weapon_Test")
            write_leaf("MI_WeaponProps", "M_Weapon_Test", """TextureParameterValues[3] =
{
    TextureParameterValues[0] =
    {
        ParameterInfo = { Name=MainTex }
        ParameterValue = Texture2D'/Game/T/T_Weapon_D.T_Weapon_D'
        ParameterName = None
    }
    TextureParameterValues[1] =
    {
        ParameterInfo = { Name=Normal_Roughness_Metallic }
        ParameterValue = Texture2D'/Game/T/T_Weapon_N.T_Weapon_N'
        ParameterName = None
    }
    TextureParameterValues[2] =
    {
        ParameterInfo = { Name=MatCapTex }
        ParameterValue = Texture2D'/Game/T/T_Weapon_MC.T_Weapon_MC'
        ParameterName = None
    }
}
""")
            weapon = sp.load_sp_material_spec("MI_WeaponProps", [td])
            self.assertIsNotNone(weapon)
            self.assertEqual(weapon.master, "wuwa")
            self.assertEqual(weapon.wuwa_family, "weapon")
            self.assertEqual(weapon.find_texture("matcap"), "T_Weapon_MC")

            write_root("M_Effect_Test")
            write_leaf("MI_EffectFxProps", "M_Effect_Test", """TextureParameterValues[2] =
{
    TextureParameterValues[0] =
    {
        ParameterInfo = { Name=MainTex }
        ParameterValue = Texture2D'/Game/T/T_Effect_D.T_Effect_D'
        ParameterName = None
    }
    TextureParameterValues[1] =
    {
        ParameterInfo = { Name=FxMap }
        ParameterValue = Texture2D'/Game/T/T_Effect_FX.T_Effect_FX'
        ParameterName = None
    }
}
""")
            effect = sp.load_sp_material_spec("MI_EffectFxProps", [td])
            self.assertIsNotNone(effect)
            self.assertEqual(effect.master, "wuwa")
            self.assertEqual(effect.wuwa_family, "effect")
            self.assertEqual(effect.find_texture("fx_map"), "T_Effect_FX")
            recipe = sp.build_wuwa_feature_recipe(effect)
            self.assertTrue(recipe["effect"])
            self.assertTrue(recipe["fx_map"])

            write_root("M_Effect_Translucent")
            write_leaf("MI_EffectBlendProps", "M_Effect_Translucent", """BlendMode = BLEND_Translucent (2)
TextureParameterValues[1] =
{
    TextureParameterValues[0] =
    {
        ParameterInfo = { Name=MainTex }
        ParameterValue = Texture2D'/Game/T/T_Effect_D.T_Effect_D'
        ParameterName = None
    }
}
""")
            effect_blend = sp.load_sp_material_spec("MI_EffectBlendProps", [td])
            self.assertIsNotNone(effect_blend)
            self.assertEqual(effect_blend.master, "wuwa")
            self.assertEqual(effect_blend.wuwa_family, "effect")
            self.assertTrue(sp.build_wuwa_feature_recipe(effect_blend)["translucent"])

            write_leaf("MI_ParameterOnlyProps", "M_CharV2_Com", """ScalarParameterValues[1] =
{
    ScalarParameterValues[0] =
    {
        ParameterInfo = { Name=RampInt }
        ParameterValue = 0.5
        ParameterName = None
    }
}
""")
            param_only = sp.load_sp_material_spec("MI_ParameterOnlyProps", [td])
            self.assertIsNotNone(param_only)
            self.assertEqual(param_only.master, "wuwa")
            self.assertTrue(param_only.is_wuwa)
            self.assertEqual(param_only.wuwa_family, "body")
            self.assertEqual(dict(param_only.roles), {})
            recipe = sp.build_wuwa_feature_recipe(param_only)
            for key in (
                "base_map", "normal_map", "ramp", "region_id", "type_mask",
                "signal_mask", "hair_uv", "eye_em", "eye_highlight", "matcap",
                "second_map", "noise_mask", "fx_map", "detail_map", "dissolve_map",
                "masked", "translucent", "two_sided", "hair", "face", "eye",
                "effect", "outline", "stencil",
            ):
                self.assertIs(recipe[key], False)
            self.assertTrue(recipe["pbr"])

    def test_wuwa_json_v2_stale_and_recipe(self):
        with tempfile.TemporaryDirectory() as td:
            v2_path = Path(td) / "MI_WuWaJsonEye.spmat.json"
            v2_path.write_text(json.dumps({
                "formatVersion": 2,
                "name": "MI_WuWaJsonEye",
                "className": "MaterialInstanceConstant",
                "parentPath": "/Game/M_Char_Eye",
                "master": "wuwa",
                "wuwaFamily": "eye",
                "blendMode": "masked",
                "twoSided": True,
                "isMasked": True,
                "opacityMaskClipValue": 0.33,
                "ancestors": ["M_Char_Eye", "MI_WuWaJsonEye"],
                "textures": {
                    "MainTex": "T_Eye_D",
                    "Normal_Roughness_Metallic": "T_Eye_N",
                    "TypeMask": "T_Eye_FTM",
                    "Ramp": "T_Eye_Ramp",
                    "EM": "T_Eye_EM",
                    "HeightLightMap": "T_Eye_EG",
                    "MatCapTex": "T_Eye_MC",
                },
                "roles": {"base_map": "T_Wrong"},
                "scalars": {"LightEmissiveInt": 1.5},
                "vectors": {"BaseColorTint": [1.0, 1.0, 1.0, 1.0]},
                "switches": {"UseRampColor": False, "UsePBR": True},
            }), encoding="utf-8")
            spec = sp.parse_spmat_json(str(v2_path))
            self.assertEqual(spec.master, "wuwa")
            self.assertTrue(spec.is_wuwa)
            self.assertEqual(spec.format_version, 2)
            self.assertEqual(spec.wuwa_family, "eye")
            self.assertEqual(spec.find_texture("base_map"), "T_Eye_D")
            self.assertEqual(spec.find_texture("normal_map"), "T_Eye_N")
            self.assertEqual(spec.find_texture("type_mask"), "T_Eye_FTM")
            self.assertEqual(spec.find_texture("ramp"), "T_Eye_Ramp")
            self.assertEqual(spec.find_texture("eye_em"), "T_Eye_EM")
            self.assertEqual(spec.find_texture("eye_highlight"), "T_Eye_EG")
            self.assertEqual(spec.find_texture("matcap"), "T_Eye_MC")
            self.assertFalse(spec.get_switch("UseRampColor"))
            self.assertTrue(spec.get_switch("UsePBR"))
            self.assertFalse(spec.get_switch("Missing"))
            self.assertTrue(spec.get_switch("Missing", True))
            self.assertAlmostEqual(spec.get_scalar("LightEmissiveInt"), 1.5)
            recipe = sp.build_wuwa_feature_recipe(spec)
            for key in (
                "base_map", "normal_map", "ramp", "region_id", "type_mask",
                "signal_mask", "hair_uv", "eye_em", "eye_highlight", "matcap",
                "second_map", "noise_mask", "fx_map", "detail_map", "dissolve_map",
                "pbr", "masked", "translucent", "two_sided", "hair", "face", "eye",
                "effect", "outline", "stencil",
            ):
                self.assertIn(key, recipe)
                self.assertIsInstance(recipe[key], bool)
            self.assertTrue(recipe["base_map"])
            self.assertTrue(recipe["normal_map"])
            self.assertTrue(recipe["ramp"])
            self.assertTrue(recipe["type_mask"])
            self.assertTrue(recipe["eye_em"])
            self.assertTrue(recipe["eye_highlight"])
            self.assertTrue(recipe["matcap"])
            self.assertTrue(recipe["pbr"])
            self.assertTrue(recipe["masked"])
            self.assertTrue(recipe["two_sided"])
            self.assertTrue(recipe["eye"])
            self.assertFalse(recipe["translucent"])
            self.assertFalse(recipe["hair"])
            self.assertFalse(recipe["face"])
            self.assertFalse(recipe["effect"])
            self.assertFalse(recipe["outline"])
            self.assertFalse(recipe["stencil"])
            self.assertFalse(recipe["signal_mask"])
            self.assertFalse(recipe["fx_map"])

            # Stale format-1 sidecar must be ignored when a .props.txt exists.
            (Path(td) / "M_CharV2_Com.props.txt").write_text("""CollectedScalarParameters[0] =
{
    Value=0.3 Name=RampInt
}
CollectedTextureParameters[0] =
{
    Texture=Texture2D'/Game/T/T_Root_D.T_T_Root_D' Name=MainTex
}
StaticSwitchParameters[0] =
{
    Value=true ParameterInfo={Name=UseRampColor} bOverride=true
}
""", encoding="utf-8")
            (Path(td) / "MI_StaleWuWa.props.txt").write_text("""Parent = Material3'/Game/M_CharV2_Com.M_CharV2_Com'
ScalarParameterValues[1] =
{
    ScalarParameterValues[0] =
    {
        ParameterInfo = { Name=RampInt }
        ParameterValue = 0.8
        ParameterName = None
    }
}
TextureParameterValues[3] =
{
    TextureParameterValues[0] =
    {
        ParameterInfo = { Name=MainTex }
        ParameterValue = Texture2D'/Game/T/T_Props_D.T_Props_D'
        ParameterName = None
    }
    TextureParameterValues[1] =
    {
        ParameterInfo = { Name=TypeMask }
        ParameterValue = Texture2D'/Game/T/T_Props_FTM.T_Props_FTM'
        ParameterName = None
    }
    TextureParameterValues[2] =
    {
        ParameterInfo = { Name=Ramp }
        ParameterValue = Texture2D'/Game/T/T_Props_Ramp.T_Props_Ramp'
        ParameterName = None
    }
}
""", encoding="utf-8")
            (Path(td) / "MI_StaleWuWa.spmat.json").write_text(json.dumps({
                "formatVersion": 1,
                "name": "MI_StaleWuWa",
                "master": "wuwa",
                "wuwaFamily": "body",
                "blendMode": "translucent",
                "twoSided": True,
                "isMasked": False,
                "ancestors": ["M_CharV2_Com", "MI_StaleWuWa"],
                "textures": {"MainTex": "T_Old_D"},
                "roles": {"base_map": "T_Old_D"},
                "scalars": {"RampInt": 0.1},
                "vectors": {},
                "switches": {"UseOldSwitch": True},
            }), encoding="utf-8")
            stale = sp.load_sp_material_spec("MI_StaleWuWa", [td])
            self.assertIsNotNone(stale)
            self.assertEqual(stale.master, "wuwa")
            self.assertEqual(stale.wuwa_family, "body")
            self.assertEqual(stale.find_texture("base_map"), "T_Props_D")
            self.assertEqual(stale.find_texture("type_mask"), "T_Props_FTM")
            self.assertEqual(stale.find_texture("ramp"), "T_Props_Ramp")
            self.assertAlmostEqual(stale.get_scalar("RampInt"), 0.8)
            self.assertTrue(stale.get_switch("UseRampColor"))
            self.assertFalse(stale.get_switch("UseOldSwitch"))
            self.assertEqual(stale.blend_mode, "opaque")
            self.assertFalse(stale.two_sided)

            # Without props, stale JSON still loads and re-derives WuWa roles/family.
            (Path(td) / "MI_StaleJsonOnly.spmat.json").write_text(json.dumps({
                "formatVersion": 1,
                "name": "MI_StaleJsonOnly",
                "master": "wuwa",
                "wuwaFamily": "generic",
                "ancestors": ["M_CharV2_Com", "MI_StaleJsonOnly"],
                "textures": {
                    "MainTex": "T_Only_D",
                    "TypeMask": "T_Only_FTM",
                },
                "roles": {"base_map": "T_Old_D"},
                "scalars": {},
                "vectors": {},
                "switches": {"UsePBR": True},
            }), encoding="utf-8")
            stale_json = sp.load_sp_material_spec("MI_StaleJsonOnly", [td])
            self.assertIsNotNone(stale_json)
            self.assertEqual(stale_json.master, "wuwa")
            self.assertEqual(stale_json.wuwa_family, "body")
            self.assertEqual(stale_json.find_texture("base_map"), "T_Only_D")
            self.assertEqual(stale_json.find_texture("type_mask"), "T_Only_FTM")
            self.assertTrue(stale_json.get_switch("UsePBR"))

            # If stale sidecar is skipped for props but props chain is unrecognized,
            # the parsed JSON sidecar is retained as fallback.
            (Path(td) / "M_UnknownRoot.props.txt").write_text(
                "BlendMode = BLEND_Opaque (0)\n", encoding="utf-8"
            )
            (Path(td) / "MI_StalePropsFail.props.txt").write_text("""Parent = Material3'/Game/M_UnknownRoot.M_UnknownRoot'
ScalarParameterValues[1] =
{
    ScalarParameterValues[0] =
    {
        ParameterInfo = { Name=UnusedScalar }
        ParameterValue = 1.0
        ParameterName = None
    }
}
""", encoding="utf-8")
            (Path(td) / "MI_StalePropsFail.spmat.json").write_text(json.dumps({
                "formatVersion": 1,
                "name": "MI_StalePropsFail",
                "master": "wuwa",
                "wuwaFamily": "body",
                "ancestors": ["M_CharV2_Com", "MI_StalePropsFail"],
                "textures": {
                    "MainTex": "T_JsonFallback_D",
                    "TypeMask": "T_JsonFallback_FTM",
                },
                "roles": {"base_map": "T_Old_D"},
                "scalars": {},
                "vectors": {},
                "switches": {"UsePBR": True},
            }), encoding="utf-8")
            fallback = sp.load_sp_material_spec("MI_StalePropsFail", [td])
            self.assertIsNotNone(fallback)
            self.assertEqual(fallback.master, "wuwa")
            self.assertEqual(fallback.wuwa_family, "body")
            self.assertEqual(fallback.find_texture("base_map"), "T_JsonFallback_D")
            self.assertEqual(fallback.find_texture("type_mask"), "T_JsonFallback_FTM")
            self.assertTrue(fallback.get_switch("UsePBR"))

            # Parameter-only JSON with no textures is still recognized.
            (Path(td) / "MI_WuWaParamOnly.spmat.json").write_text(json.dumps({
                "formatVersion": 2,
                "name": "MI_WuWaParamOnly",
                "master": "wuwa",
                "wuwaFamily": "body",
                "blendMode": "opaque",
                "twoSided": False,
                "isMasked": False,
                "ancestors": ["M_CharV2_Com", "MI_WuWaParamOnly"],
                "textures": {},
                "roles": {},
                "scalars": {"RampInt": 0.5},
                "vectors": {"BaseColorTint": [1.0, 1.0, 1.0, 1.0]},
                "switches": {"UsePBR": True},
            }), encoding="utf-8")
            param_only = sp.load_sp_material_spec("MI_WuWaParamOnly", [td])
            self.assertIsNotNone(param_only)
            self.assertTrue(param_only.is_wuwa)
            self.assertEqual(param_only.master, "wuwa")
            self.assertEqual(param_only.wuwa_family, "body")
            self.assertEqual(dict(param_only.roles), {})
            self.assertTrue(param_only.get_switch("UsePBR"))
            self.assertAlmostEqual(param_only.get_scalar("RampInt"), 0.5)
            recipe = sp.build_wuwa_feature_recipe(param_only)
            for key in (
                "base_map", "normal_map", "ramp", "region_id", "type_mask",
                "signal_mask", "hair_uv", "eye_em", "eye_highlight", "matcap",
                "second_map", "noise_mask", "fx_map", "detail_map", "dissolve_map",
                "masked", "translucent", "two_sided", "hair", "face", "eye",
                "effect", "outline", "stencil",
            ):
                self.assertIs(recipe[key], False)
            self.assertTrue(recipe["pbr"])

    def test_wuwa_json_v2_family_trust(self):
        with tempfile.TemporaryDirectory() as td:
            path = Path(td) / "MI_BodyFlowTextures.spmat.json"

            def parse_payload(payload):
                path.write_text(json.dumps(payload), encoding="utf-8")
                return sp.parse_spmat_json(str(path))

            payload = {
                "formatVersion": 2,
                "name": "MI_BodyFlowTextures",
                "master": "wuwa",
                "wuwaFamily": "body",
                "blendMode": "opaque",
                "twoSided": False,
                "isMasked": False,
                "ancestors": ["M_CharV2_Com", "MI_BodyFlowTextures"],
                "textures": {
                    "MainTex": "T_Body_D",
                    "MaskTex": "T_Hair_HM",
                    "HairUVMap": "T_Hair_HN",
                },
                "roles": {"base_map": "T_Stale"},
                "scalars": {},
                "vectors": {},
                "switches": {"UseHairHighlight": True},
            }
            spec = parse_payload(payload)
            # Valid non-unknown v2 wuwaFamily is trusted even when hair-like
            # textures/switches would locally reclassify it as hair; roles are
            # still re-derived from current textures.
            self.assertEqual(spec.master, "wuwa")
            self.assertEqual(spec.wuwa_family, "body")
            self.assertEqual(spec.find_texture("base_map"), "T_Body_D")
            self.assertEqual(spec.find_texture("signal_mask"), "T_Hair_HM")
            self.assertEqual(spec.find_texture("hair_uv"), "T_Hair_HN")
            recipe = sp.build_wuwa_feature_recipe(spec)
            self.assertFalse(recipe["hair"])
            self.assertTrue(recipe["hair_features"])

            # Format-1 sidecars are reclassified from textures/switches.
            old = dict(payload)
            old["formatVersion"] = 1
            stale = parse_payload(old)
            self.assertEqual(stale.wuwa_family, "hair")
            self.assertTrue(sp.build_wuwa_feature_recipe(stale)["hair"])

            # Unknown/invalid v2 family values also fall back to reclassification.
            for bad_family in ("unknown", "bogus", ""):
                with self.subTest(bad_family=bad_family):
                    bad = dict(payload)
                    bad["wuwaFamily"] = bad_family
                    rederived = parse_payload(bad)
                    self.assertEqual(rederived.wuwa_family, "hair")
                    self.assertTrue(rederived.has_role("hair_uv"))

    def test_wuwa_sp_and_legacy_non_regression(self):
        with tempfile.TemporaryDirectory() as td:
            (Path(td) / "M_CharacterPBR.props.txt").write_text(
                "BlendMode = BLEND_Masked (1)\n", encoding="utf-8"
            )
            (Path(td) / "MI_SP_GenericTextureNames.props.txt").write_text("""Parent = Material3'/Game/M_CharacterPBR.M_CharacterPBR'
TextureParameterValues[4] =
{
    TextureParameterValues[0] =
    {
        ParameterInfo = { Name=MainTex }
        ParameterValue = Texture2D'/Game/T/T_SP_Base_D.T_SP_Base_D'
        ParameterName = None
    }
    TextureParameterValues[1] =
    {
        ParameterInfo = { Name=MaskTex }
        ParameterValue = Texture2D'/Game/T/T_SP_Mask.T_SP_Mask'
        ParameterName = None
    }
    TextureParameterValues[2] =
    {
        ParameterInfo = { Name=Ramp }
        ParameterValue = Texture2D'/Game/T/T_SP_Ramp.T_SP_Ramp'
        ParameterName = None
    }
    TextureParameterValues[3] =
    {
        ParameterInfo = { Name=DetailNormal }
        ParameterValue = Texture2D'/Game/T/T_SP_Detail_N.T_SP_Detail_N'
        ParameterName = None
    }
}
""", encoding="utf-8")
            sp_spec = sp.load_sp_material_spec("MI_SP_GenericTextureNames", [td])
            self.assertIsNotNone(sp_spec)
            self.assertEqual(sp_spec.master, "character_pbr")
            self.assertNotEqual(sp_spec.master, "wuwa")
            self.assertFalse(sp_spec.is_wuwa)
            self.assertEqual(sp_spec.wuwa_family, "unknown")
            self.assertEqual(dict(sp_spec.switches), {})
            self.assertEqual(sp_spec.find_texture("base_map"), "T_SP_Base_D")
            self.assertEqual(sp_spec.find_texture("normal_map"), "T_SP_Detail_N")
            self.assertFalse(set(sp_spec.roles.keys()) & {
                "type_mask", "region_id", "ramp", "signal_mask", "hair_uv",
                "eye_em", "eye_highlight", "second_map", "noise_mask",
                "fx_map", "detail_map", "dissolve_map",
            })

            (Path(td) / "M_Effect_Legacy.props.txt").write_text(
                "BlendMode = BLEND_Opaque (0)\n", encoding="utf-8"
            )
            (Path(td) / "MI_Effect_Legacy.props.txt").write_text("""Parent = Material3'/Game/M_Effect_Legacy.M_Effect_Legacy'
ScalarParameterValues[1] =
{
    ScalarParameterValues[0] =
    {
        ParameterInfo = { Name=CustomScalar }
        ParameterValue = 1.0
        ParameterName = None
    }
}
TextureParameterValues[1] =
{
    TextureParameterValues[0] =
    {
        ParameterInfo = { Name=CustomTex }
        ParameterValue = Texture2D'/Game/T/T_Noise.T_Noise'
        ParameterName = None
    }
}
""", encoding="utf-8")
            self.assertIsNone(sp.load_sp_material_spec("MI_Effect_Legacy", [td]))
            self.assertFalse(sp.is_wuwa_material_textures({
                "MainTex": "T_Legacy_D",
                "MaskTex": "T_Legacy_Mask",
                "Ramp": "T_Legacy_Ramp",
                "DetailNormal": "T_Legacy_Detail_N",
                "DissolveTex": "T_Legacy_Dissolve",
            }))
            self.assertTrue(sp.is_wuwa_material_textures({"TypeMask": "T_Generic_FTM"}))

    def test_sp_root_collected_and_static_switches_ignored(self):
        with tempfile.TemporaryDirectory() as td:
            (Path(td) / "M_CharacterPBR.props.txt").write_text("""BlendMode = BLEND_Opaque (0)
CollectedScalarParameters[0] =
{
    Value=0.9 Name=RootCollectedScalar
}
CollectedVectorParameters[0] =
{
    {R=0.1,G=0.2,B=0.3,A=1} Name=RootCollectedVector
}
CollectedTextureParameters[0] =
{
    Texture=Texture2D'/Game/T/T_RootCollected_D.T_RootCollected_D' Name=RootCollectedTex
}
StaticSwitchParameters[0] =
{
    ParameterInfo = { Name=UsePBR }
    Value = true
    bOverride = true
}
""", encoding="utf-8")
            (Path(td) / "MI_SP_Collected.props.txt").write_text("""Parent = Material3'/Game/M_CharacterPBR.M_CharacterPBR'
TextureParameterValues[2] =
{
    TextureParameterValues[0] =
    {
        ParameterInfo = { Name=BaseMap }
        ParameterValue = Texture2D'/Game/T/T_Child_D.T_Child_D'
        ParameterName = None
    }
    TextureParameterValues[1] =
    {
        ParameterInfo = { Name=MRA Map }
        ParameterValue = Texture2D'/Game/T/T_Child_MRA.T_Child_MRA'
        ParameterName = None
    }
}
""", encoding="utf-8")
            root_spec = sp.load_sp_material_spec("M_CharacterPBR", [td])
            self.assertIsNotNone(root_spec)
            self.assertEqual(root_spec.master, "character_pbr")
            self.assertFalse(root_spec.is_wuwa)
            self.assertIsNone(root_spec.get_scalar("RootCollectedScalar"))
            self.assertIsNone(root_spec.get_vector("RootCollectedVector"))
            self.assertNotIn("rootcollectedtex", root_spec.textures)
            self.assertEqual(dict(root_spec.switches), {})

            spec = sp.load_sp_material_spec("MI_SP_Collected", [td])
            self.assertIsNotNone(spec)
            self.assertEqual(spec.master, "character_pbr")
            self.assertFalse(spec.is_wuwa)
            self.assertEqual(spec.wuwa_family, "unknown")
            self.assertIsNone(spec.get_scalar("RootCollectedScalar"))
            self.assertIsNone(spec.get_vector("RootCollectedVector"))
            self.assertNotIn("rootcollectedtex", spec.textures)
            self.assertEqual(dict(spec.switches), {})
            self.assertFalse(spec.get_switch("UsePBR"))
            self.assertEqual(spec.find_texture("base_map"), "T_Child_D")
            self.assertEqual(spec.find_texture("mra_map"), "T_Child_MRA")
            self.assertEqual(dict(spec.roles), {
                "base_map": "T_Child_D",
                "mra_map": "T_Child_MRA",
            })

    def test_pure_module_does_not_import_bpy(self):
        self.assertNotIn("bpy", sys.modules)


if __name__ == "__main__":
    unittest.main()
