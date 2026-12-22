#include "Core.h"
#include "UnCore.h"
#include "SilverPalaceMaterialSpec.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

FSPMaterialSpec::FSPMaterialSpec()
:	MasterKind(ESPMasterKind::Unknown)
,	BlendMode(BLEND_Opaque)
,	bTwoSided(false)
,	bIsMasked(false)
,	OpacityMaskClipValue(0.333f)
,	ShaderFailed(false)
,	WuWaFamily(EWuWaFamily::Unknown)
{
}

const FSPTextureBinding* FSPMaterialSpec::FindBinding(ESPTextureRole Role) const
{
	for (int i = 0; i < Textures.Num(); i++)
	{
		if (Textures[i].Role == Role) return &Textures[i];
	}
	return NULL;
}

bool FSPMaterialSpec::GetScalar(const char* Name, float& OutValue) const
{
	FString Want = SPNormalizeParameterName(Name);
	for (int pass = 0; pass < 3; pass++)
	{
		FString Alias = Want;
		if (pass == 1) { Alias = "?mobile?"; Alias += Want; }
		else if (pass == 2) { Alias = "mobile "; Alias += Want; }
		for (int i = 0; i < Scalars.Num(); i++)
		{
			FString Candidate = SPNormalizeParameterName(*Scalars[i].Name);
			bool Match = (Candidate == Alias);
			if (Match)
			{
				OutValue = Scalars[i].Value;
				return true;
			}
		}
	}
	return false;
}

bool FSPMaterialSpec::GetVector(const char* Name, FLinearColor& OutValue) const
{
	FString Want = SPNormalizeParameterName(Name);
	for (int pass = 0; pass < 3; pass++)
	{
		FString Alias = Want;
		if (pass == 1) { Alias = "?mobile?"; Alias += Want; }
		else if (pass == 2) { Alias = "mobile "; Alias += Want; }
		for (int i = 0; i < Vectors.Num(); i++)
		{
			FString Candidate = SPNormalizeParameterName(*Vectors[i].Name);
			bool Match = (Candidate == Alias);
			if (Match)
			{
				OutValue = Vectors[i].Value;
				return true;
			}
		}
	}
	return false;
}

bool FSPMaterialSpec::GetSwitch(const char* Name, bool& OutValue) const
{
	FString Want = SPNormalizeParameterName(Name);
	for (int pass = 0; pass < 3; pass++)
	{
		FString Alias = Want;
		if (pass == 1) { Alias = "?mobile?"; Alias += Want; }
		else if (pass == 2) { Alias = "mobile "; Alias += Want; }
		for (int i = 0; i < Switches.Num(); i++)
		{
			FString Candidate = SPNormalizeParameterName(*Switches[i].Name);
			bool Match = (Candidate == Alias);
			if (Match)
			{
				OutValue = Switches[i].Value;
				return true;
			}
		}
	}
	return false;
}

FString SPNormalizeParameterName(const char* Name)
{
	FString Result;
	if (!Name) return Result;
	const char* p = Name;
	while (*p && isspace((unsigned char)*p)) p++;
	// trim trailing
	const char* end = p + strlen(p);
	while (end > p && isspace((unsigned char)end[-1])) end--;
	char Buf[512];
	int n = 0;
	bool lastSpace = false;
	for (const char* q = p; q < end && n < (int)sizeof(Buf) - 1; q++)
	{
		unsigned char c = (unsigned char)*q;
		if (isspace(c))
		{
			if (lastSpace) continue;
			Buf[n++] = ' ';
			lastSpace = true;
		}
		else
		{
			Buf[n++] = (char)tolower(c);
			lastSpace = false;
		}
	}
	Buf[n] = 0;
	Result = Buf;
	return Result;
}

bool SPIsMobileParameterName(const char* Name)
{
	FString N = SPNormalizeParameterName(Name);
	return strstr(*N, "?mobile?") != NULL || strncmp(*N, "mobile ", 7) == 0 || strcmp(*N, "mobile") == 0;
}

static bool SPMasterTokenMatch(const char* Name, const char* Token)
{
	size_t TokenLen = strlen(Token);
	const char* p = Name;
	while ((p = strstr(p, Token)) != NULL)
	{
		// Require a token boundary before the keyword so unrelated names such as
		// "Surface" do not activate Silver Palace classification.
		bool StartOk = (p == Name) || !isalnum((unsigned char)p[-1]);
		const char* After = p + TokenLen;
		// Allow a non-alphanumeric suffix or digits (HairFire2), plus the plural
		// form "EyeLenses" for the lens master.
		bool EndOk = (*After == 0) || !isalnum((unsigned char)*After) || isdigit((unsigned char)*After);
		if (!EndOk && strcmp(Token, "eyelens") == 0 && strcmp(After, "es") == 0)
			EndOk = true;
		if (StartOk && EndOk) return true;
		p++;
	}
	return false;
}

bool SPClassifyMasterName(const char* AncestorName, ESPMasterKind& OutKind)
{
	FString N = SPNormalizeParameterName(AncestorName);
	const char* s = *N;
	struct FMasterRule { const char* Token; ESPMasterKind Kind; };
	static const FMasterRule Rules[] =
	{
		{ "hairfire", ESPMasterKind::HairFire },
		{ "crystalshoes", ESPMasterKind::CrystalShoes },
		{ "crystalshoe", ESPMasterKind::CrystalShoes },
		{ "eyelenses", ESPMasterKind::EyeLens },
		{ "eyelens", ESPMasterKind::EyeLens },
		{ "eyematcap", ESPMasterKind::EyeMatcap },
		{ "irisring", ESPMasterKind::IrisRing },
		{ "eye", ESPMasterKind::Eye },
		{ "newhair", ESPMasterKind::NewHair },
		{ "newreactor", ESPMasterKind::Reactor },
		{ "generalreactor", ESPMasterKind::Reactor },
		{ "characterpbr", ESPMasterKind::CharacterPBR },
		{ "skin", ESPMasterKind::Skin },
		{ "face", ESPMasterKind::Face },
	};
	for (int i = 0; i < (int)(sizeof(Rules) / sizeof(Rules[0])); i++)
	{
		if (SPMasterTokenMatch(s, Rules[i].Token))
		{
			OutKind = Rules[i].Kind;
			return true;
		}
	}
	return false;
}

ESPTextureRole SPClassifyTextureRole(const char* ParameterName, const char* TextureName)
{
	FString P = SPNormalizeParameterName(ParameterName);
	FString T = SPNormalizeParameterName(TextureName);
	const char* p = *P;
	const char* t = *T;
#define HAS(x, sub) (strstr((x), (sub)) != NULL)
	// Secondary/backface variants must not override the primary texture roles.
	if (HAS(p, "backface") || strcmp(p, "normalmap2") == 0 || strcmp(p, "normal map2") == 0 || strcmp(p, "basemap2") == 0 || strcmp(p, "mra map2") == 0) return ESPTextureRole::None;
	// Generic secondary/auxiliary slots must not fall through to the texture-name
	// suffix heuristic and steal BaseMap/NormalMap/etc roles. For example WuWa's
	// "Second_RGB" often points at T_DefaultColorWhite_D; letting the "_D" suffix
	// classify it as BaseMap overrides MainTex.
	if (HAS(p, "second") || HAS(p, "typemask") || HAS(p, "type mask") ||
		HAS(p, "regionid") || HAS(p, "region id") || HAS(p, "ramp") ||
		HAS(p, "rnoise") || HAS(p, "r noise"))
		return ESPTextureRole::None;
	// Fire texture compound (HairFire).
	if (HAS(p, "firetex") || HAS(p, "fire tex") || HAS(p, "fireall") || HAS(p, "fire all")) return ESPTextureRole::EmissiveFireMask;
	// Specific roles first, before generic normal/base aliases.
	if (HAS(p, "hair gradient") || HAS(p, "hairgradient") || HAS(p, "m_gradient") || strcmp(p, "gradient") == 0)
		return ESPTextureRole::HairGradient;
	if (HAS(p, "jitter normal") || HAS(p, "jitternormal")) return ESPTextureRole::JitterNormal;
	if (HAS(p, "hair shadow noise") || HAS(p, "hairshadownoise")) return ESPTextureRole::HairShadowNoise;
	if (HAS(p, "hair mask") || HAS(p, "hairmask")) return ESPTextureRole::HairMask;
	if (HAS(p, "crown light") || HAS(p, "crownlight")) return ESPTextureRole::CrownLight;
	if (HAS(p, "face line") || HAS(p, "faceline")) return ESPTextureRole::FaceLine;
	if (HAS(p, "matcap")) return ESPTextureRole::Matcap;
	if (HAS(p, "central tex") || HAS(p, "centraltex") || HAS(p, "central texture") || HAS(p, "centraltexture")) return ESPTextureRole::ReactorCentralTex;
	if (HAS(p, "refraction map") || HAS(p, "refractionmap")) return ESPTextureRole::ReactorRefractionMap;
	if (HAS(p, "flowlight") || HAS(p, "flow light"))
	{
		if (HAS(p, "mask")) return ESPTextureRole::ReactorFlowMask;
		if (HAS(p, "color") || HAS(p, "colour")) return ESPTextureRole::ReactorFlowColor;
	}
	if (HAS(p, "flowmap") || HAS(p, "flow map")) return ESPTextureRole::FlowMap;
	if (HAS(p, "distortion") || HAS(p, "lava")) return ESPTextureRole::DistortionMap;
	if (HAS(p, "drips") || HAS(p, "drip")) return ESPTextureRole::DripsTex;
	if (HAS(p, "rain drop") || HAS(p, "raindrop") || HAS(p, "dropmc") || HAS(p, "rainy") || HAS(p, "rain tex") || strcmp(p, "rain") == 0) return ESPTextureRole::RainDrop;
	if (HAS(p, "wet mask") || HAS(p, "wetmask") || HAS(p, "wet")) return ESPTextureRole::WetMask;
	if (HAS(p, "anisotropy") || HAS(p, "aniso")) return ESPTextureRole::AnisotropyMask;
	if (HAS(p, "lighting blend") || HAS(p, "lightingblend") || HAS(p, "lbmask")) return ESPTextureRole::LightingBlendMask;
	if (HAS(p, "mra map") || HAS(p, "skin mask") || HAS(p, "mra") || HAS(p, "skinmask")) return ESPTextureRole::MraMap;
	if (HAS(p, "emissive fire") || HAS(p, "emissivefire") || HAS(p, "emissive mask") || HAS(p, "emissivemask") || HAS(p, "emissive") || HAS(p, "emiss")) return ESPTextureRole::EmissiveFireMask;
	if (HAS(p, "glitter mask") || HAS(p, "glittermask")) return ESPTextureRole::GlitterMask;
	if (HAS(p, "glitter")) return ESPTextureRole::GlitterTexture;
	if (HAS(p, "normal")) return ESPTextureRole::NormalMap;
	if (HAS(p, "basemap") || HAS(p, "base map") || HAS(p, "basecolor") || HAS(p, "base color") || HAS(p, "maintex") || HAS(p, "main tex") || HAS(p, "diffuse") || HAS(p, "albedo") || strcmp(p, "diff") == 0) return ESPTextureRole::BaseMap;
	// Texture-name fallback when parameter names are generic/empty.
	if (HAS(t, "fireall") || HAS(t, "fire_all")) return ESPTextureRole::EmissiveFireMask;
	if (HAS(t, "fire") && HAS(t, "noise")) return ESPTextureRole::DistortionMap;
	if (HAS(t, "gravity")) return ESPTextureRole::ReactorCentralTex;
	if (HAS(t, "reactor") && HAS(t, "flowlight")) return ESPTextureRole::ReactorFlowMask;
	if (HAS(t, "fx_noise_402") || HAS(t, "fx_noise_511")) return ESPTextureRole::ReactorFlowColor;
	if (HAS(t, "hairgradient")) return ESPTextureRole::HairGradient;
	if (HAS(t, "hairmask")) return ESPTextureRole::HairMask;
	if (HAS(t, "crownlight")) return ESPTextureRole::CrownLight;
	if (HAS(t, "jitter")) return ESPTextureRole::JitterNormal;
	if (HAS(t, "hairshadownoise")) return ESPTextureRole::HairShadowNoise;
	if (HAS(t, "faceline")) return ESPTextureRole::FaceLine;
	if (HAS(t, "matcap")) return ESPTextureRole::Matcap;
	if (HAS(t, "lbmask")) return ESPTextureRole::LightingBlendMask;
	if (HAS(t, "anisomask")) return ESPTextureRole::AnisotropyMask;
	if (HAS(t, "wetmask")) return ESPTextureRole::WetMask;
	if (HAS(t, "efmask")) return ESPTextureRole::EmissiveFireMask;
	if (HAS(t, "glittermask")) return ESPTextureRole::GlitterMask;
	if (HAS(t, "glitter")) return ESPTextureRole::GlitterTexture;
	if (HAS(t, "drip")) return ESPTextureRole::DripsTex;
	if (HAS(t, "lava") || HAS(t, "distortion")) return ESPTextureRole::DistortionMap;
	if (HAS(t, "dropmc") || HAS(t, "raindrop")) return ESPTextureRole::RainDrop;
	if (HAS(t, "mra")) return ESPTextureRole::MraMap;
	if (HAS(t, "normal") || (strlen(t) > 2 && strcmp(t + strlen(t) - 2, "_n") == 0)) return ESPTextureRole::NormalMap;
	if (strlen(t) >= 4 && strcmp(t + strlen(t) - 4, "_dif") == 0) return ESPTextureRole::BaseMap;
	if (strlen(t) >= 2 && strcmp(t + strlen(t) - 2, "_d") == 0) return ESPTextureRole::BaseMap;
#undef HAS
	return ESPTextureRole::None;
}

static bool SPIsDistinctiveSignatureRole(ESPTextureRole Role)
{
	switch (Role)
	{
	case ESPTextureRole::MraMap:
	case ESPTextureRole::LightingBlendMask:
	case ESPTextureRole::AnisotropyMask:
	case ESPTextureRole::WetMask:
	case ESPTextureRole::EmissiveFireMask:
	case ESPTextureRole::GlitterMask:
	case ESPTextureRole::GlitterTexture:
	case ESPTextureRole::DistortionMap:
	case ESPTextureRole::DripsTex:
	case ESPTextureRole::SkinMask:
	case ESPTextureRole::HairGradient:
	case ESPTextureRole::HairMask:
	case ESPTextureRole::CrownLight:
	case ESPTextureRole::JitterNormal:
	case ESPTextureRole::HairShadowNoise:
	case ESPTextureRole::FaceLine:
	case ESPTextureRole::Matcap:
	case ESPTextureRole::FlowMap:
	case ESPTextureRole::LavaNoise:
	case ESPTextureRole::RainDrop:
		return true;
	default:
		return false;
	}
}

bool SPIsSilverPalaceSignature(const TArray<FString>& AncestorNames, const TArray<FString>& TextureParamNames, ESPMasterKind& OutKind)
{
	OutKind = ESPMasterKind::Unknown;
	for (int i = 0; i < AncestorNames.Num(); i++)
	{
		ESPMasterKind Kind;
		if (SPClassifyMasterName(*AncestorNames[i], Kind))
		{
			OutKind = Kind;
			return true;
		}
	}
	bool Seen[(int)ESPTextureRole::Count];
	memset(Seen, 0, sizeof(Seen));
	int RoleCount = 0;
	bool HasDistinctive = false;
	for (int i = 0; i < TextureParamNames.Num(); i++)
	{
		ESPTextureRole Role = SPClassifyTextureRole(*TextureParamNames[i], NULL);
		if (Role != ESPTextureRole::None && Role != ESPTextureRole::Count && !Seen[(int)Role])
		{
			Seen[(int)Role] = true;
			RoleCount++;
			if (SPIsDistinctiveSignatureRole(Role)) HasDistinctive = true;
		}
	}
	// BaseMap + NormalMap alone are common in unrelated UE materials; require
	// at least one Silver Palace-distinctive role in addition to two roles total.
	if (RoleCount >= 2 && HasDistinctive)
	{
		OutKind = ESPMasterKind::Generic;
		return true;
	}
	return false;
}

bool SPIsMaskedBlend(EBlendMode Mode)
{
	return Mode == BLEND_Masked;
}

bool SPIsRootReferenceRoleAllowed(ESPMasterKind Master, ESPTextureRole Role)
{
	switch (Master)
	{
	case ESPMasterKind::NewHair:
		return Role == ESPTextureRole::HairGradient || Role == ESPTextureRole::HairMask ||
			Role == ESPTextureRole::CrownLight || Role == ESPTextureRole::JitterNormal ||
			Role == ESPTextureRole::HairShadowNoise;
	case ESPMasterKind::Face:
		return false;
	case ESPMasterKind::Eye:
	case ESPMasterKind::EyeMatcap:
	case ESPMasterKind::EyeLens:
	case ESPMasterKind::IrisRing:
		return Role == ESPTextureRole::Matcap || Role == ESPTextureRole::FaceLine ||
			Role == ESPTextureRole::DripsTex || Role == ESPTextureRole::RainDrop;
	case ESPMasterKind::CrystalShoes:
		return Role == ESPTextureRole::Matcap || Role == ESPTextureRole::GlitterTexture ||
			Role == ESPTextureRole::GlitterMask || Role == ESPTextureRole::DripsTex || Role == ESPTextureRole::RainDrop;
	case ESPMasterKind::HairFire:
		return Role == ESPTextureRole::DistortionMap || Role == ESPTextureRole::EmissiveFireMask;
	default:
		return false;
	}
}

const char* SPMasterKindName(ESPMasterKind Kind)
{
	switch (Kind)
	{
	case ESPMasterKind::Generic: return "generic";
	case ESPMasterKind::Reactor: return "reactor";
	case ESPMasterKind::CharacterPBR: return "character_pbr";
	case ESPMasterKind::Skin: return "skin";
	case ESPMasterKind::NewHair: return "new_hair";
	case ESPMasterKind::Face: return "face";
	case ESPMasterKind::Eye: return "eye";
	case ESPMasterKind::EyeMatcap: return "eye_matcap";
	case ESPMasterKind::EyeLens: return "eye_lens";
	case ESPMasterKind::IrisRing: return "iris_ring";
	case ESPMasterKind::CrystalShoes: return "crystal_shoes";
	case ESPMasterKind::HairFire: return "hair_fire";
	case ESPMasterKind::Wuwa: return "wuwa";
	default: return "unknown";
	}
}

const char* SPTextureRoleName(ESPTextureRole Role)
{
	switch (Role)
	{
	case ESPTextureRole::BaseMap: return "base_map";
	case ESPTextureRole::NormalMap: return "normal_map";
	case ESPTextureRole::MraMap: return "mra_map";
	case ESPTextureRole::LightingBlendMask: return "lighting_blend_mask";
	case ESPTextureRole::AnisotropyMask: return "anisotropy_mask";
	case ESPTextureRole::WetMask: return "wet_mask";
	case ESPTextureRole::EmissiveFireMask: return "emissive_fire_mask";
	case ESPTextureRole::GlitterMask: return "glitter_mask";
	case ESPTextureRole::GlitterTexture: return "glitter_texture";
	case ESPTextureRole::DistortionMap: return "distortion_map";
	case ESPTextureRole::DripsTex: return "drips_tex";
	case ESPTextureRole::SkinMask: return "skin_mask";
	case ESPTextureRole::HairGradient: return "hair_gradient";
	case ESPTextureRole::HairMask: return "hair_mask";
	case ESPTextureRole::CrownLight: return "crown_light";
	case ESPTextureRole::JitterNormal: return "jitter_normal";
	case ESPTextureRole::HairShadowNoise: return "hair_shadow_noise";
	case ESPTextureRole::FaceLine: return "face_line";
	case ESPTextureRole::Matcap: return "matcap";
	case ESPTextureRole::FlowMap: return "flow_map";
	case ESPTextureRole::LavaNoise: return "lava_noise";
	case ESPTextureRole::RainDrop: return "rain_drop";
	case ESPTextureRole::ReactorCentralTex: return "reactor_central_tex";
	case ESPTextureRole::ReactorRefractionMap: return "reactor_refraction_map";
	case ESPTextureRole::ReactorFlowColor: return "reactor_flow_color";
	case ESPTextureRole::ReactorFlowMask: return "reactor_flow_mask";
	case ESPTextureRole::TypeMask: return "type_mask";
	case ESPTextureRole::RegionId: return "region_id";
	case ESPTextureRole::Ramp: return "ramp";
	case ESPTextureRole::SignalMask: return "signal_mask";
	case ESPTextureRole::HairUv: return "hair_uv";
	case ESPTextureRole::EyeEm: return "eye_em";
	case ESPTextureRole::EyeHighlight: return "eye_highlight";
	case ESPTextureRole::SecondMap: return "second_map";
	case ESPTextureRole::NoiseMask: return "noise_mask";
	case ESPTextureRole::FxMap: return "fx_map";
	case ESPTextureRole::DetailMap: return "detail_map";
	case ESPTextureRole::DissolveMap: return "dissolve_map";
	default: return "none";
	}
}

const char* SPBlendModeName(EBlendMode Mode)
{
	switch (Mode)
	{
	case BLEND_Masked: return "masked";
	case BLEND_Translucent: return "translucent";
	case BLEND_Additive: return "additive";
	case BLEND_Modulate: return "modulate";
	case BLEND_AlphaComposite: return "alpha_composite";
	case BLEND_DitheredTranslucent: return "dithered_translucent";
	case BLEND_ModulateAndAdd: return "modulate_and_add";
	case BLEND_SoftMasked: return "soft_masked";
	default: return "opaque";
	}
}

static FString WuWaCompactName(const char* Name)
{
	FString N = SPNormalizeParameterName(Name);
	const char* p = *N;
	// Mobile variants use the same logical parameter name as their desktop
	// counterparts; strip the prefix so signatures and role aliases match both.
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

static bool WuWaEndsWith(const char* Str, const char* Suffix)
{
	if (!Str || !Suffix) return false;
	size_t StrLen = strlen(Str);
	size_t SuffixLen = strlen(Suffix);
	return StrLen >= SuffixLen && strcmp(Str + StrLen - SuffixLen, Suffix) == 0;
}

static bool WuWaHasFxToken(const char* Norm)
{
	if (!Norm) return false;
	if (strstr(Norm, "_fx") != NULL || strstr(Norm, " fx") != NULL) return true;
	const char* p = Norm;
	while (*p)
	{
		while (*p && !isalnum((unsigned char)*p)) p++;
		const char* start = p;
		while (*p && isalnum((unsigned char)*p)) p++;
		if (p - start >= 2 && start[0] == 'f' && start[1] == 'x') return true;
	}
	return false;
}

bool WuWaIsMaterialSignature(const TArray<FString>& AncestorNames, const TArray<FString>& TextureParamNames)
{
	for (int i = 0; i < AncestorNames.Num(); i++)
	{
		FString N = SPNormalizeParameterName(*AncestorNames[i]);
		if (strstr(*N, "charv2") != NULL || strstr(*N, "m_char_eye") != NULL ||
			strstr(*N, "m_characteroutline") != NULL || strstr(*N, "m_writestencil") != NULL)
			return true;
	}
	bool MarkerMainTex = false;
	bool MarkerTypeMask = false;
	bool MarkerRegionId = false;
	bool MarkerNormal = false;
	bool MarkerSecond = false;
	bool MarkerNoise = false;
	bool HasMainSecondary = false;
	for (int i = 0; i < TextureParamNames.Num(); i++)
	{
		FString C = WuWaCompactName(*TextureParamNames[i]);
		const char* c = *C;
		if (strcmp(c, "maintex") == 0) MarkerMainTex = true;
		else if (strcmp(c, "typemask") == 0) MarkerTypeMask = true;
		else if (strcmp(c, "regionidtex") == 0) MarkerRegionId = true;
		else if (strcmp(c, "normalroughnessmetallic") == 0) MarkerNormal = true;
		else if (strcmp(c, "secondrgb") == 0) MarkerSecond = true;
		else if (strcmp(c, "rnoiseamask") == 0) MarkerNoise = true;
		if (strcmp(c, "typemask") == 0 || strcmp(c, "regionidtex") == 0 ||
			strcmp(c, "normalroughnessmetallic") == 0 || strcmp(c, "secondrgb") == 0 ||
			strcmp(c, "rnoiseamask") == 0 || strcmp(c, "ramp") == 0 ||
			strcmp(c, "em") == 0 || strcmp(c, "heightlightmap") == 0 ||
			strcmp(c, "masktex") == 0 || strcmp(c, "hairuvmap") == 0 ||
			strstr(c, "detail") != NULL || strstr(c, "dissolve") != NULL)
			HasMainSecondary = true;
	}
	int MarkerCount = 0;
	if (MarkerMainTex) MarkerCount++;
	if (MarkerTypeMask) MarkerCount++;
	if (MarkerRegionId) MarkerCount++;
	if (MarkerNormal) MarkerCount++;
	if (MarkerSecond) MarkerCount++;
	if (MarkerNoise) MarkerCount++;
	if (MarkerCount >= 2) return true;
	if (MarkerMainTex && HasMainSecondary) return true;
	return false;
}

static ESPTextureRole WuWaClassifyTextureRoleEx(const char* ParameterName, const char* TextureName, bool& OutExplicit)
{
	OutExplicit = false;
	FString P = SPNormalizeParameterName(ParameterName);
	FString T = SPNormalizeParameterName(TextureName);
	FString PC = WuWaCompactName(ParameterName);
	FString TC = WuWaCompactName(TextureName);
	const char* p = *P;
	const char* t = *T;
	const char* pc = *PC;
	const char* tc = *TC;

	if (strcmp(pc, "typemask") == 0 || strcmp(pc, "ftm") == 0 || strcmp(pc, "ftmtex") == 0)
	{ OutExplicit = true; return ESPTextureRole::TypeMask; }
	if (strcmp(pc, "regionidtex") == 0 || strcmp(pc, "regionid") == 0 || strcmp(pc, "rgid") == 0)
	{ OutExplicit = true; return ESPTextureRole::RegionId; }
	if (strcmp(pc, "rnoiseamask") == 0 || strcmp(pc, "noisemask") == 0 || strcmp(pc, "rnoise") == 0)
	{ OutExplicit = true; return ESPTextureRole::NoiseMask; }
	if (strcmp(pc, "hairuvmap") == 0 || strcmp(pc, "hairuv") == 0)
	{ OutExplicit = true; return ESPTextureRole::HairUv; }
	if (strcmp(pc, "heightlightmap") == 0 || strcmp(pc, "heightlight") == 0)
	{ OutExplicit = true; return ESPTextureRole::EyeHighlight; }
	if (strcmp(pc, "secondrgb") == 0 || strcmp(pc, "second") == 0 || strcmp(pc, "secondmap") == 0)
	{ OutExplicit = true; return ESPTextureRole::SecondMap; }
	if (strcmp(pc, "em") == 0 || strcmp(pc, "eyeem") == 0 || strcmp(pc, "emtex") == 0)
	{ OutExplicit = true; return ESPTextureRole::EyeEm; }
	if (strcmp(pc, "matcaptex") == 0 || strcmp(pc, "matcap") == 0)
	{ OutExplicit = true; return ESPTextureRole::Matcap; }
	if (strcmp(pc, "ramp") == 0 || strcmp(pc, "ramptex") == 0)
	{ OutExplicit = true; return ESPTextureRole::Ramp; }
	if (strcmp(pc, "masktex") == 0 || strcmp(pc, "mask") == 0 || strcmp(pc, "hairmask") == 0)
	{ OutExplicit = true; return ESPTextureRole::SignalMask; }
	if (WuWaHasFxToken(p))
	{ OutExplicit = true; return ESPTextureRole::FxMap; }
	if (strstr(p, "dissolve") != NULL || strstr(pc, "dissolve") != NULL)
	{ OutExplicit = true; return ESPTextureRole::DissolveMap; }
	if (strstr(p, "detail") != NULL || strstr(pc, "detail") != NULL)
	{ OutExplicit = true; return ESPTextureRole::DetailMap; }
	if (strcmp(pc, "normalroughnessmetallic") == 0 || strcmp(pc, "normalmap") == 0 ||
		strcmp(pc, "normalmap") == 0 || strcmp(pc, "normal") == 0 || strcmp(pc, "normaltex") == 0)
	{ OutExplicit = true; return ESPTextureRole::NormalMap; }
	if (strcmp(pc, "maintex") == 0 || strcmp(pc, "basemap") == 0 || strcmp(pc, "basecolor") == 0 ||
		strcmp(pc, "diffuse") == 0 || strcmp(pc, "albedo") == 0 || strcmp(pc, "diff") == 0)
	{ OutExplicit = true; return ESPTextureRole::BaseMap; }

	// Texture-name tokens are fallback-only; explicit parameter names win over
	// inherited root defaults whose textures merely end in _D/_N/etc.
	if (WuWaHasFxToken(t)) return ESPTextureRole::FxMap;
	if (strstr(t, "dissolve") != NULL || strstr(tc, "dissolve") != NULL) return ESPTextureRole::DissolveMap;
	if (strstr(t, "detail") != NULL || strstr(tc, "detail") != NULL) return ESPTextureRole::DetailMap;
	if (WuWaEndsWith(t, "_rgid")) return ESPTextureRole::RegionId;
	if (WuWaEndsWith(t, "_ftm")) return ESPTextureRole::TypeMask;
	if (WuWaEndsWith(t, "_sdf")) return ESPTextureRole::SignalMask;
	if (WuWaEndsWith(t, "_hm")) return ESPTextureRole::SignalMask;
	if (WuWaEndsWith(t, "_hn")) return ESPTextureRole::HairUv;
	if (WuWaEndsWith(t, "_em")) return ESPTextureRole::EyeEm;
	if (WuWaEndsWith(t, "_eg")) return ESPTextureRole::EyeHighlight;
	if (WuWaEndsWith(t, "_dif")) return ESPTextureRole::BaseMap;
	if (WuWaEndsWith(t, "_d")) return ESPTextureRole::BaseMap;
	if (WuWaEndsWith(t, "_n")) return ESPTextureRole::NormalMap;
	return ESPTextureRole::None;
}

ESPTextureRole WuWaClassifyTextureRole(const char* ParameterName, const char* TextureName)
{
	bool Explicit = false;
	return WuWaClassifyTextureRoleEx(ParameterName, TextureName, Explicit);
}

void WuWaAssignRoles(FSPMaterialSpec& Spec)
{
	int Best[(int)ESPTextureRole::Count];
	bool BestMobile[(int)ESPTextureRole::Count];
	bool BestExplicit[(int)ESPTextureRole::Count];
	for (int r = 0; r < (int)ESPTextureRole::Count; r++)
	{
		Best[r] = -1;
		BestMobile[r] = false;
		BestExplicit[r] = false;
	}
	for (int i = 0; i < Spec.Textures.Num(); i++)
	{
		FSPTextureBinding& Binding = Spec.Textures[i];
		Binding.Role = ESPTextureRole::None;
		if (Binding.TextureName.IsEmpty()) continue;
		FString TexNorm = SPNormalizeParameterName(*Binding.TextureName);
		if (strcmp(*TexNorm, "none") == 0) continue;
		bool Explicit = false;
		ESPTextureRole Role = WuWaClassifyTextureRoleEx(*Binding.ParameterName, *Binding.TextureName, Explicit);
		if (Role == ESPTextureRole::None || Role == ESPTextureRole::Count) continue;
		int r = (int)Role;
		bool Mobile = SPIsMobileParameterName(*Binding.ParameterName);
		bool Better = (Best[r] < 0) ||
			(Explicit && !BestExplicit[r]) ||
			(Explicit == BestExplicit[r] && (!Mobile || BestMobile[r]));
		if (Better)
		{
			Best[r] = i;
			BestMobile[r] = Mobile;
			BestExplicit[r] = Explicit;
		}
	}
	for (int r = 1; r < (int)ESPTextureRole::Count; r++)
	{
		if (Best[r] >= 0) Spec.Textures[Best[r]].Role = (ESPTextureRole)r;
	}
}

static bool WuWaNormContains(const FString& Value, const char* Token)
{
	FString N = SPNormalizeParameterName(*Value);
	return strstr(*N, Token) != NULL;
}

static bool WuWaAnyLabelContains(const TArray<FString>& Labels, const char* Token)
{
	for (int i = 0; i < Labels.Num(); i++)
	{
		if (WuWaNormContains(Labels[i], Token)) return true;
	}
	return false;
}

static bool WuWaHasEffectToken(const char* Norm)
{
	return strstr(Norm, "effect") != NULL || strstr(Norm, "m_fx") != NULL ||
		strstr(Norm, "_fx") != NULL || strstr(Norm, "distort") != NULL ||
		strstr(Norm, "dissolve") != NULL;
}

EWuWaFamily WuWaClassifyFamily(const FSPMaterialSpec& Spec)
{
	TArray<FString> Labels;
	Labels.Add(Spec.Name);
	for (int i = 0; i < Spec.AncestorNames.Num(); i++) Labels.Add(Spec.AncestorNames[i]);

	for (int i = 0; i < Labels.Num(); i++)
	{
		FString N = SPNormalizeParameterName(*Labels[i]);
		const char* s = *N;
		if (strstr(s, "writestencil") != NULL) return EWuWaFamily::Stencil;
		if (strstr(s, "characteroutline") != NULL || strstr(s, "hairol_default") != NULL) return EWuWaFamily::Outline;
		if (strstr(s, "char_eye") != NULL) return EWuWaFamily::Eye;
	}

	if (WuWaAnyLabelContains(Labels, "weapon")) return EWuWaFamily::Weapon;

	// Hair evidence must be explicit on the material/chain, not inherited from
	// shared root defaults (M_CharV2_Com carries default HairUVMap/HairRamp/
	// UseHairColorGradient/HairMaskChannel parameters for every character part).
	// Use labels/ancestors plus active hair-specific switches such as
	// UseHairHighlight / UseHairVCGradient; ignore generic switches like
	// UseUVGradient which body/face also enable.
	bool bHair = WuWaAnyLabelContains(Labels, "hair") || WuWaAnyLabelContains(Labels, "bangs");
	if (!bHair)
	{
		for (int i = 0; i < Spec.Switches.Num(); i++)
		{
			if (!Spec.Switches[i].Value) continue;
			FString SwitchName = SPNormalizeParameterName(*Spec.Switches[i].Name);
			if (WuWaNormContains(SwitchName, "hair") || WuWaNormContains(SwitchName, "bangs"))
			{
				bHair = true;
				break;
			}
		}
	}

	bool bFace = false;
	bool bSwitchValue = false;
	bool bBodyChain = WuWaAnyLabelContains(Labels, "charv2_body");
	if (Spec.GetSwitch("UseSDFShadow", bSwitchValue) && bSwitchValue) bFace = true;
	if (Spec.GetSwitch("UseFaceRamp", bSwitchValue) && bSwitchValue) bFace = true;
	// UseOnlySkinRampColor is also enabled on body subtree parts (e.g. Up/Down);
	// it is only face evidence outside an explicit charv2 body chain.
	if (!bBodyChain && Spec.GetSwitch("UseOnlySkinRampColor", bSwitchValue) && bSwitchValue) bFace = true;
	if (!bFace && WuWaAnyLabelContains(Labels, "face")) bFace = true;
	bool bHasEyeToken = WuWaAnyLabelContains(Labels, "eye");
	if (!bHasEyeToken)
	{
		for (int i = 0; i < Spec.Textures.Num(); i++)
		{
			if (WuWaNormContains(Spec.Textures[i].ParameterName, "eye") ||
				WuWaNormContains(Spec.Textures[i].TextureName, "eye"))
			{
				bHasEyeToken = true;
				break;
			}
		}
	}
	if (!bFace && !bHasEyeToken)
	{
		const FSPTextureBinding* Signal = Spec.FindBinding(ESPTextureRole::SignalMask);
		if (Signal && WuWaNormContains(Signal->TextureName, "_sdf")) bFace = true;
	}

	bool bEffectToken = false;
	for (int i = 0; i < Labels.Num(); i++)
	{
		FString N = SPNormalizeParameterName(*Labels[i]);
		if (WuWaHasEffectToken(*N)) { bEffectToken = true; break; }
	}
	if (!bEffectToken)
	{
		for (int i = 0; i < Spec.Textures.Num(); i++)
		{
			FString PN = SPNormalizeParameterName(*Spec.Textures[i].ParameterName);
			FString TN = SPNormalizeParameterName(*Spec.Textures[i].TextureName);
			if (WuWaHasEffectToken(*PN) || WuWaHasEffectToken(*TN)) { bEffectToken = true; break; }
		}
	}
	bool bEffectRole = (Spec.FindBinding(ESPTextureRole::FxMap) != NULL) || (Spec.FindBinding(ESPTextureRole::DissolveMap) != NULL);

	bool bCharacter = false;
	for (int i = 0; i < Labels.Num(); i++)
	{
		FString N = SPNormalizeParameterName(*Labels[i]);
		if (strstr(*N, "charv2") != NULL || strstr(*N, "m_char_") != NULL ||
			strstr(*N, "character") != NULL || strstr(*N, "wuwa_char") != NULL)
		{
			bCharacter = true;
			break;
		}
	}

	if (!bCharacter)
	{
		if (bEffectToken || bEffectRole || Spec.BlendMode != BLEND_Opaque)
			return EWuWaFamily::Effect;
		if (bHair) return EWuWaFamily::Hair;
		if (bFace) return EWuWaFamily::Face;
		return EWuWaFamily::Generic;
	}
	if (bHair) return EWuWaFamily::Hair;
	if (bFace) return EWuWaFamily::Face;
	return EWuWaFamily::Body;
}

static bool WuWaNormEndsWith(const FString& Value, const char* Suffix)
{
	const char* s = *Value;
	size_t len = strlen(s);
	size_t suffixLen = strlen(Suffix);
	return len >= suffixLen && strcmp(s + len - suffixLen, Suffix) == 0;
}

// A genuine hair mask is an _HM texture (or a HairMask parameter), never a
// face/eye _SDF atlas and never a shared default/placeholder texture.
static bool WuWaIsGenuineHairMaskBinding(const FSPTextureBinding* Binding)
{
	if (!Binding) return false;
	FString P = SPNormalizeParameterName(*Binding->ParameterName);
	FString T = SPNormalizeParameterName(*Binding->TextureName);
	const char* p = *P;
	const char* t = *T;
	if (!t[0] || strcmp(t, "none") == 0) return false;
	if (strstr(t, "default") != NULL || strstr(t, "placeholder") != NULL) return false;
	if (strstr(t, "sdf") != NULL || strstr(p, "sdf") != NULL) return false;
	bool bTextureHM = WuWaNormEndsWith(T, "_hm");
	bool bHairParam = strstr(p, "hairmask") != NULL ||
		(strstr(p, "hair") != NULL && strstr(p, "mask") != NULL);
	bool bHairTexture = strstr(t, "hair") != NULL &&
		(bTextureHM || strstr(t, "mask") != NULL);
	return bTextureHM || bHairParam || bHairTexture;
}

// Root M_CharV2_Com defaults bind HairUVMap to a shared placeholder texture for
// every character part; only a real non-placeholder binding counts as hair UV.
static bool WuWaIsGenuineHairUvBinding(const FSPTextureBinding* Binding)
{
	if (!Binding) return false;
	FString P = SPNormalizeParameterName(*Binding->ParameterName);
	FString T = SPNormalizeParameterName(*Binding->TextureName);
	const char* p = *P;
	const char* t = *T;
	if (!t[0] || strcmp(t, "none") == 0) return false;
	if (strstr(t, "default") != NULL || strstr(t, "placeholder") != NULL) return false;
	return WuWaNormEndsWith(T, "_hn") || strstr(t, "hair") != NULL ||
		strstr(p, "hairuv") != NULL;
}

bool WuWaHairFeaturesEnabled(const FSPMaterialSpec& Spec, EWuWaFamily Family, bool HasHairUv, bool HasSignal)
{
	if (Family == EWuWaFamily::Hair) return true;
	// Never apply hair shading to face/eye/outline/stencil/effect/weapon
	// families, even when inherited root defaults provide HairUv + SignalMask.
	if (Family != EWuWaFamily::Body && Family != EWuWaFamily::Generic &&
		Family != EWuWaFamily::Unknown)
		return false;
	if (!HasHairUv || !HasSignal) return false;
	const FSPTextureBinding* Signal = Spec.FindBinding(ESPTextureRole::SignalMask);
	const FSPTextureBinding* HairUv = Spec.FindBinding(ESPTextureRole::HairUv);
	if (!WuWaIsGenuineHairMaskBinding(Signal)) return false;
	if (!WuWaIsGenuineHairUvBinding(HairUv)) return false;
	return true;
}

const char* WuWaFamilyName(EWuWaFamily Family)
{
	switch (Family)
	{
	case EWuWaFamily::Generic: return "generic";
	case EWuWaFamily::Body: return "body";
	case EWuWaFamily::Hair: return "hair";
	case EWuWaFamily::Face: return "face";
	case EWuWaFamily::Eye: return "eye";
	case EWuWaFamily::Outline: return "outline";
	case EWuWaFamily::Stencil: return "stencil";
	case EWuWaFamily::Weapon: return "weapon";
	case EWuWaFamily::Effect: return "effect";
	default: return "unknown";
	}
}

static void SPAppendJsonString(FString& Out, const char* Str)
{
	Out += "\"";
	if (Str)
	{
		for (const char* p = Str; *p; p++)
		{
			unsigned char c = (unsigned char)*p;
			switch (c)
			{
			case '\"': Out += "\\\""; break;
			case '\\': Out += "\\\\"; break;
			case '\b': Out += "\\b"; break;
			case '\f': Out += "\\f"; break;
			case '\n': Out += "\\n"; break;
			case '\r': Out += "\\r"; break;
			case '\t': Out += "\\t"; break;
			default:
				if (c < 0x20)
				{
					char Buf[8];
					appSprintf(ARRAY_ARG(Buf), "\\u%04x", c);
					Out += Buf;
				}
				else
				{
					char Buf[2] = { (char)c, 0 };
					Out += Buf;
				}
				break;
			}
		}
	}
	Out += "\"";
}

void SPWriteMaterialJson(const FSPMaterialSpec& Spec, const char* ClassName, const char* ParentPath, FString& OutJson)
{
	OutJson = "";
	char Buf[128];
	bool IsWuwa = (Spec.MasterKind == ESPMasterKind::Wuwa);
	OutJson += IsWuwa ? "{\"formatVersion\":2,\"name\":" : "{\"formatVersion\":1,\"name\":";
	SPAppendJsonString(OutJson, *Spec.Name);
	OutJson += ",\"className\":";
	SPAppendJsonString(OutJson, ClassName ? ClassName : "");
	OutJson += ",\"parentPath\":";
	SPAppendJsonString(OutJson, ParentPath ? ParentPath : "");
	OutJson += ",\"master\":";
	SPAppendJsonString(OutJson, SPMasterKindName(Spec.MasterKind));
	if (IsWuwa)
	{
		OutJson += ",\"wuwaFamily\":";
		EWuWaFamily Family = Spec.WuWaFamily;
		if (Family == EWuWaFamily::Unknown) Family = WuWaClassifyFamily(Spec);
		SPAppendJsonString(OutJson, WuWaFamilyName(Family));
	}
	OutJson += ",\"blendMode\":";
	SPAppendJsonString(OutJson, SPBlendModeName(Spec.BlendMode));
	OutJson += ",\"twoSided\":";
	OutJson += Spec.bTwoSided ? "true" : "false";
	OutJson += ",\"isMasked\":";
	OutJson += Spec.bIsMasked ? "true" : "false";
	appSprintf(ARRAY_ARG(Buf), ",\"opacityMaskClipValue\":%g", Spec.OpacityMaskClipValue);
	OutJson += Buf;
	OutJson += ",\"ancestors\":[";
	for (int i = 0; i < Spec.AncestorNames.Num(); i++)
	{
		if (i) OutJson += ",";
		SPAppendJsonString(OutJson, *Spec.AncestorNames[i]);
	}
	OutJson += "],\"textures\":{";
	for (int i = 0; i < Spec.Textures.Num(); i++)
	{
		if (i) OutJson += ",";
		SPAppendJsonString(OutJson, *Spec.Textures[i].ParameterName);
		OutJson += ":";
		SPAppendJsonString(OutJson, *Spec.Textures[i].TextureName);
	}
	OutJson += "},\"roles\":{";
	bool FirstRole = true;
	for (int r = 1; r < (int)ESPTextureRole::Count; r++)
	{
		const FSPTextureBinding* B = Spec.FindBinding((ESPTextureRole)r);
		if (!B) continue;
		if (!FirstRole) OutJson += ",";
		FirstRole = false;
		SPAppendJsonString(OutJson, SPTextureRoleName((ESPTextureRole)r));
		OutJson += ":";
		SPAppendJsonString(OutJson, *B->TextureName);
	}
	OutJson += "},\"scalars\":{";
	for (int i = 0; i < Spec.Scalars.Num(); i++)
	{
		if (i) OutJson += ",";
		SPAppendJsonString(OutJson, *Spec.Scalars[i].Name);
		appSprintf(ARRAY_ARG(Buf), ":%g", Spec.Scalars[i].Value);
		OutJson += Buf;
	}
	OutJson += "},\"vectors\":{";
	for (int i = 0; i < Spec.Vectors.Num(); i++)
	{
		if (i) OutJson += ",";
		SPAppendJsonString(OutJson, *Spec.Vectors[i].Name);
		appSprintf(ARRAY_ARG(Buf), ":[%g,%g,%g,%g]",
			Spec.Vectors[i].Value.R, Spec.Vectors[i].Value.G, Spec.Vectors[i].Value.B, Spec.Vectors[i].Value.A);
		OutJson += Buf;
	}
	OutJson += "}";
	if (IsWuwa)
	{
		OutJson += ",\"switches\":{";
		bool FirstSwitch = true;
		for (int i = 0; i < Spec.Switches.Num(); i++)
		{
			FString Name = SPNormalizeParameterName(*Spec.Switches[i].Name);
			if (Name.IsEmpty()) continue;
			if (!FirstSwitch) OutJson += ",";
			FirstSwitch = false;
			SPAppendJsonString(OutJson, *Name);
			OutJson += Spec.Switches[i].Value ? ":true" : ":false";
		}
		OutJson += "}";
	}
	OutJson += "}";
}
