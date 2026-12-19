#include "Core.h"
#include "UnCore.h"
#include "UE4Version.h"
#include "UnObject.h"
#include "UnMaterial.h"
#include "UnMaterial3.h"
#include "UnMaterialExpression.h"
#include "UnrealPackage/UnPackage.h"


//#define DEBUG_TEX		1

#if DEBUG_TEX
#define DBG(...)			appPrintf(__VA_ARGS__);
#else
#define DBG(...)
#endif



/*-----------------------------------------------------------------------------
	UTexture/UTexture2D (Unreal engine 4)
-----------------------------------------------------------------------------*/

#if UNREAL4

static bool GSerializeMipData = true;

void FTexture2DMipMap::Serialize4(FArchive &Ar, FTexture2DMipMap& Mip)
{
	guard(FTexture2DMipMap::Serialize4);

	bool cooked = false;
	if (Ar.Game >= GAME_UE5_BASE)
	{
		// UE5: cooked state is not serialized; it is implied by package filter-editor-only flag
		const UnPackage* Pkg = Ar.CastTo<UnPackage>();
		if (!Pkg && UObject::GLoadingObj) Pkg = UObject::GLoadingObj->Package;
		cooked = Pkg ? ((Pkg->Summary.PackageFlags & PKG_FilterEditorOnly) != 0) : true;
	}
	else if (Ar.ArVer >= VER_UE4_TEXTURE_SOURCE_ART_REFACTOR)
	{
		Ar << cooked;
	}

	//?? Can all 'Mip.Data.Skip(Ar)' here, but ensure any mip types will be loaded by LoadBulkTexture().
	//?? Calling Skip() will eliminate extra seeks when interleaving reading of FTexture2DMipMap and
	//?? bulk data which located in the same uasset, but at different position.
	//?? To see the problem (performance problem): load data from pak, modify FPakFile, add logging of
	//?? Seek() and decompression calls. You'll see that loading of big bulk data chinks is interleaved
	//?? with reading 4-byte ints at different locations.
	if (GSerializeMipData)
		Mip.Data.Serialize(Ar);

#if BORDERLANDS3
	if (Ar.Game == GAME_Borderlands3)
	{
		uint16 SizeX, SizeY, SizeZ;
		Ar << SizeX << SizeY << SizeZ;
		Mip.SizeX = SizeX;
		Mip.SizeY = SizeY;
		goto after_mip_size;
	}
#endif // BORDERLANDS3

	Ar << Mip.SizeX << Mip.SizeY;
	if (Ar.Game >= GAME_UE4(20))
	{
		int32 SizeZ;
		Ar << SizeZ;
	}

after_mip_size:
	if (Ar.ArVer >= VER_UE4_TEXTURE_DERIVED_DATA2 && !cooked)
	{
		if (Ar.Game >= GAME_UE5_BASE)
		{
			if (Ar.Game >= GAME_UE4(26))
			{
				byte FileRegionType = 0;
				Ar << FileRegionType;
			}
			int32 bPagedToDerivedData = 0;
			Ar << bPagedToDerivedData;
		}
		else
		{
			FString DerivedDataKey;
			Ar << DerivedDataKey;
		}
	}
#if 0
	// Oculus demos ("Henry") can have extra int here
	int tmp;
	Ar << tmp;
#endif

	unguard;
}


struct FTexturePlatformData
{
	int32		SizeX;
	int32		SizeY;
	int32		NumSlices;				// 1 for simple texture, 6 for cubemap - 6 textures are joined into one
	FString		PixelFormat;
	TArray<FTexture2DMipMap> Mips;

	friend FArchive& operator<<(FArchive& Ar, FTexturePlatformData& D)
	{
		// see TextureDerivedData.cpp, SerializePlatformData()
		guard(FTexturePlatformData<<);
		if (Ar.Game >= GAME_UE5_BASE)
		{
			if (Ar.Game >= GAME_UE5(2))
			{
				byte bUsingDerivedData = 0;
				Ar << bUsingDerivedData;
				if (bUsingDerivedData)
					appError("FTexturePlatformData: derived data is not supported");
				byte Placeholder[15];
				Ar.Serialize(Placeholder, 15);
			}
			else
			{
				const UnPackage* Pkg = Ar.CastTo<UnPackage>();
				if (!Pkg && UObject::GLoadingObj) Pkg = UObject::GLoadingObj->Package;
				if (Pkg && (Pkg->Summary.PackageFlags & PKG_FilterEditorOnly))
				{
					byte Placeholder[16];
					Ar.Serialize(Placeholder, 16);
				}
			}
			int32 SizeX = 0, SizeY = 0;
			uint32 PackedData = 0;
			Ar << SizeX << SizeY << PackedData;
			D.SizeX = SizeX;
			D.SizeY = SizeY;
			D.NumSlices = (int32)(PackedData & 0x3fffffff);
			Ar << D.PixelFormat;
			if (PackedData & (1u << 30))
			{
				uint32 ExtData = 0, NumMipsInTail = 0;
				Ar << ExtData << NumMipsInTail;
			}
			if (PackedData & (1u << 29))
			{
				// FSharedImage CPU copy
				int32 CopyX = 0, CopyY = 0, CopyZ = 0;
				byte CopyFormat = 0, GammaSpace = 0;
				int64 DataLen = 0;
				Ar << CopyX << CopyY << CopyZ << CopyFormat << GammaSpace << DataLen;
				if (DataLen < 0 || DataLen > (int64)Ar.GetFileSize64())
					appError("FTexturePlatformData: bad CPU copy size %lld", DataLen);
				if (DataLen) Ar.Seek64(Ar.Tell64() + DataLen);
			}
			int32 FirstMip = 0;
			Ar << FirstMip;
			int32 MipCount = 0;
			Ar << MipCount;
			if (MipCount < 0 || MipCount > 64)
				appError("FTexturePlatformData: bad mip count %d", MipCount);
			D.Mips.Empty(MipCount);
			for (int32 i = 0; i < MipCount; i++)
			{
				FTexture2DMipMap* Mip = new (D.Mips) FTexture2DMipMap;
				FTexture2DMipMap::Serialize4(Ar, *Mip);
			}
			bool bIsVirtual = false;
			Ar << bIsVirtual;
			if (bIsVirtual)
				appError("VirtualTextures are not supported");
			if (D.Mips.Num() > 0)
			{
				D.SizeX = D.Mips[0].SizeX;
				D.SizeY = D.Mips[0].SizeY;
			}
			return Ar;
		}
		Ar << D.SizeX << D.SizeY << D.NumSlices;
		bool bHasOptData = (D.NumSlices & (1 << 30)) != 0;
		D.NumSlices &= 0x3fffffff; // 2 higher bits are BitMask_CubeMap and BitMask_HasOptData since UE4.24

#if GEARS4
		if (Ar.Game == GAME_Gears4)
		{
			FName PixelFormatName;
			Ar << PixelFormatName;
			D.PixelFormat = *PixelFormatName;
			goto after_pixel_format;
		}
#endif // GEARS4
		Ar << D.PixelFormat;

	after_pixel_format:
		if (bHasOptData)
		{
			uint32 ExtData, NumMipsInTail;
			Ar << ExtData << NumMipsInTail;
		}

		int32 FirstMip;
		Ar << FirstMip;					// only for cooked, but we don't read FTexturePlatformData for non-cooked textures
		DBG("   SizeX=%d SizeY=%d NumSlices=%d PixelFormat=%s FirstMip=%d\n", D.SizeX, D.SizeY, D.NumSlices, *D.PixelFormat, FirstMip);
		D.Mips.Serialize2<FTexture2DMipMap::Serialize4>(Ar);

		if (Ar.Game >= GAME_UE4(23))
		{
			bool bIsVirtual;
			Ar << bIsVirtual;
			if (bIsVirtual)
			{
				// Virtual textures are not unpacked, skip remaining platform data to SkipOffset
				return Ar;
			}
		}

		return Ar;
		unguard;
	}
};

void UTexture3::Serialize4(FArchive& Ar)
{
	guard(UTexture3::Serialize4);
	Super::Serialize(Ar);				// UObject

	FStripDataFlags StripFlags(Ar);

	// For version prior to VER_UE4_TEXTURE_SOURCE_ART_REFACTOR, UTexture::Serialize will do exactly the same
	// serialization action, but it will perform some extra processing of format and compression settings.
	// Cooked packages are not affected by this code.

	if (!StripFlags.IsEditorDataStripped())
	{
		SourceArt.Serialize(Ar);
	}
	unguard;
}


void UTexture2D::Serialize4(FArchive& Ar)
{
	guard(UTexture2D::Serialize4);

#if JEDI
	if (Ar.Game == GAME_Jedi && !stricmp(Name, "UnchangedPRT"))
	{
		// This texture is only the object which has oodle decompression error, skip it
		DROP_REMAINING_DATA(Ar);
		return;
	}
#endif // JEDI

	Super::Serialize4(Ar);

	FStripDataFlags StripFlags(Ar);		// note: these flags are used for pre-VER_UE4_TEXTURE_SOURCE_ART_REFACTOR versions

	bool bCooked = false;
	if (Ar.ArVer >= VER_UE4_ADD_COOKED_TO_TEXTURE2D) Ar << bCooked;

	if (Ar.ArVer < VER_UE4_TEXTURE_SOURCE_ART_REFACTOR)
	{
		appNotify("Untested code: UTexture2D::LegacySerialize");
		// This code lives in UTexture2D::LegacySerialize(). It relies on some deprecated properties, and modern
		// code UE4 can't read cooked packages prepared with pre-VER_UE4_TEXTURE_SOURCE_ART_REFACTOR version of
		// the engine. So, it's not possible to know what should happen there unless we'll get some working game
		// which uses old UE4 version.bDisableDerivedDataCache_DEPRECATED in UE4 serialized as property, when set
		// to true - has serialization of TArray<FTexture2DMipMap>. We suppose here that it's 'false'.
		FGuid TextureFileCacheGuid_DEPRECATED;
		Ar << TextureFileCacheGuid_DEPRECATED;
	}

	// Formats are added in UE4 in Source/Developer/<Platform>TargetPlatform/Private/<Platform>TargetPlatform.h,
	// in TTargetPlatformBase::GetTextureFormats(). Formats are chosen depending on platform settings (for example,
	// for Android) or depending on UTexture::CompressionSettings. Windows, Linux and Mac platform uses the same
	// texture format (see FTargetPlatformBase::GetDefaultTextureFormatName()). Other platforms uses different formats,
	// but all of them (except Android) uses single texture format per object.

	if (bCooked)
	{
		bool bSerializeMipData = true;
		if (Ar.Game >= GAME_UE5(3))
		{
			// UE5.3+: bool controls whether FByteBulkData is serialized for mip data
			Ar << bSerializeMipData;
		}
#if WUTHERING_WAVES
		if (Ar.Game == GAME_WutheringWaves)
		{
			int savePos = Ar.Tell();
			int32 dX = 0, dY = 0, dZ = 0;
			Ar << dX << dY << dZ;
			Ar.Seek(savePos);
			if (dX > 0 && dY == 0 && dZ > 0)
			{
				bSerializeMipData = true;
			}
			else
			{
				int32 bMipDataInt = 0;
				Ar << bMipDataInt;
				bSerializeMipData = (bMipDataInt != 0);
			}
		}
#endif
		GSerializeMipData = bSerializeMipData;

		FName PixelFormatEnum;
		Ar << PixelFormatEnum;
		while (stricmp(PixelFormatEnum, "None") != 0)
		{
			DBG("  PixelFormat: %s\n", *PixelFormatEnum);
			int64 SkipOffset;
			if (Ar.Game >= GAME_UE5_BASE)
			{
				int SavePos = Ar.Tell();
				int64 RelOffset = 0;
				Ar << RelOffset;
				SkipOffset = (int64)SavePos + RelOffset;
			}
			else if (Ar.Game >= GAME_UE4(20))
			{
				Ar << SkipOffset;
			}
			else
			{
				int32 SkipOffset32;
				Ar << SkipOffset32;
				SkipOffset = SkipOffset32;
			}
#if WUTHERING_WAVES
			if (Ar.Game == GAME_WutheringWaves)
			{
				SkipOffset = Ar.Tell() + SkipOffset;
			}
#endif

			EPixelFormat PixelFormat = (EPixelFormat)NameToEnum("EPixelFormat", PixelFormatEnum);

			if (Format == PF_Unknown)
			{
				//?? check whether we can support this pixel format
//				appPrintf("Loading data for format %s ...\n", PixelFormatEnum.Str);
				// the texture was not loaded yet
				FTexturePlatformData Data;
				Ar << Data;
			#if SEAOFTHIEVES
				if (Ar.Game == GAME_SeaOfThieves) Ar.Seek(Ar.Tell() + 4);
			#endif
				if (Ar.Tell() != SkipOffset)
				{
					Ar.Seek(SkipOffset);
				}
				// copy data to UTexture2D
				Exchange(Mips, Data.Mips);		// swap arrays to avoid copying
				SizeX = Data.SizeX;
				SizeY = Data.SizeY;
				Format = PixelFormat;
				NumSlices = Data.NumSlices;
			}
			else
			{
				appPrintf("Skipping data for format %s\n", PixelFormatEnum.Str);
				Ar.Seek(SkipOffset);
			}
			if (Ar.IsStopper() || (Ar.GetStopper() != 0 && Ar.Tell() >= Ar.GetStopper()))
				break;
			// read next format name
			Ar << PixelFormatEnum;
		}

#if WUTHERING_WAVES
		if (Ar.Game == GAME_WutheringWaves && !bSerializeMipData)
		{
			const UnPackage* Pkg = Ar.CastTo<UnPackage>();
			if (!Pkg && UObject::GLoadingObj) Pkg = UObject::GLoadingObj->Package;
			if (Pkg)
			{
				for (int e = 0; e < Pkg->Summary.ExportCount; e++)
				{
					const FObjectExport& exp = Pkg->GetExport(e);
					if (!strcmp(Pkg->GetObjectName(exp.ClassIndex), "OodleTextureStorageProviderFactory"))
					{
						int savePos = Ar.Tell();
						Ar.Seek(exp.SerialOffset);
						// Skip unversioned header and bSerializeGuid (12 bytes)
						byte header[12];
						Ar.Serialize(header, 12);
						FName PFN;
						Ar << PFN;
						while (stricmp(PFN, "None") != 0)
						{
							int64 SkipOff;
							Ar << SkipOff;
							int32 NumMips;
							Ar << NumMips;
							Mips.Empty(NumMips);
							for (int m = 0; m < NumMips; m++)
							{
								FTexture2DMipMap* Mip = new (Mips) FTexture2DMipMap;
								int32 sx, sy, sz;
								Ar << sx << sy << sz;
								Mip->SizeX = sx;
								Mip->SizeY = sy;
								int32 bOodle;
								Ar << bOodle;
								Mip->bIsOodle = bOodle;
								if (bOodle)
								{
									int32 ver = 0;
									Ar << ver << Mip->OodleFlags;
									for (int k = 0; k < 10; k++) Ar << Mip->OodleModes[k];
								}
								Mip->Data.Serialize(Ar);
							}
							Ar << PFN;
						}
						int32 TextureIndex;
						Ar << TextureIndex;
						if (Mips.Num() > 0)
						{
							SizeX = Mips[0].SizeX;
							SizeY = Mips[0].SizeY;
						}
						Ar.Seek(savePos);
						break;
					}
				}
			}
		}
#endif

		GSerializeMipData = true;
	}
	else if (SourceArt.BulkData != NULL)
	{
		guard(UTexture4::LoadSourceData);

		//!! WARNING: this code in theory is common for all UTexture types, but we're working with mips here,
		//!! so it is implemented only for UTexture2D.
		EPixelFormat NewPixelFormat = PF_Unknown;
		int BytesPerPixel = 0;
		const char* FormatName = EnumToName(Source.Format);
		switch (Source.Format)
		{
		case TSF_G8:
			BytesPerPixel = 1;
			NewPixelFormat = PF_G8;
			break;
		case TSF_BGRA8:
		case TSF_RGBA8:
			BytesPerPixel = 4;
			NewPixelFormat = PF_B8G8R8A8;
			break;
		}
		Format = NewPixelFormat;
		SizeX = Source.SizeX;
		SizeY = Source.SizeY;

		appPrintf("... Loading SourceArt: %s, NumMips=%d, Slices=%d, PNGCompressed=%d\n", FormatName, Source.NumMips, Source.NumSlices, Source.bPNGCompressed);

		if (Source.NumSlices == 1 && Source.bPNGCompressed == false && BytesPerPixel > 0)
		{
			// Cubemaps and PNG images are not supported
			int MipSizeX = SizeX;
			int MipSizeY = SizeY;
			int MipOffset = 0;

			Mips.AddDefaulted(Source.NumMips);
			const byte* SourceData = SourceArt.BulkData;
			int SourceDataSize = SourceArt.ElementCount;
//			appPrintf("SourceDataSize = %X\n", SourceDataSize);
			for (int MipIndex = 0; MipIndex < Source.NumMips; MipIndex++, MipSizeX >>= 1, MipSizeY >>= 1)
			{
				// Don't allow Size to go to zero.
				if (MipSizeX == 0) MipSizeX = 1;
				if (MipSizeY == 0) MipSizeY = 1;
				// Copy mip data to UTexture2D.
				FTexture2DMipMap& Mip = Mips[MipIndex];
				Mip.SizeX = MipSizeX;
				Mip.SizeY = MipSizeY;
				int MipDataSize = MipSizeX * MipSizeY * BytesPerPixel;
//				appPrintf("mip %d: %d x %d, %X bytes, offset %X\n", MipIndex, MipSizeX, MipSizeY, MipDataSize, MipOffset);
				assert(MipOffset + MipDataSize <= SourceDataSize);
				Mip.Data.BulkData = (byte*)appMallocNoInit(MipDataSize);
				Mip.Data.ElementCount = MipDataSize;
				memcpy(Mip.Data.BulkData, SourceArt.BulkData + MipOffset, MipDataSize);
				MipOffset += MipDataSize;
			}
		}
		// compresses source art will be loaded in UTexture2D::GetTextureData()

		unguard;
	}

	unguard;
}

void UMaterial3::Serialize4(FArchive& Ar)
{
	guard(UMaterial3::Serialize4);

	if ((Ar.Game >= GAME_UE4(26)) && (Package->Summary.PackageFlags & PKG_UnversionedProperties))
	{
		// TODO: implement unversioned properties for UMaterial
		DROP_REMAINING_DATA(Ar);
		return;
	}

	Super::Serialize(Ar);
	DROP_REMAINING_DATA(Ar);

	unguard;
}

void UMaterial3::PostLoad()
{
	guard(UMaterial3::PostLoad);

	ScanMaterialExpressions();
#if UNREAL4
	// UE4 has complex FMaterialResource format, so avoid reading anything here, but
	// scan package's imports for UTexture objects instead. Here we're attempting to
	// collect data from material expressions, so do the work in PostLoad to ensure
	// all expressions are serialized.
	if (GetGame() >= GAME_UE4_BASE)
		ScanUE4Textures();
#endif

	unguard;
}

void UMaterial3::ScanMaterialExpressions()
{
	guard(UMaterial3::ScanMaterialExpressions)

	// Note: code is common for UE3 and UE4
	//todo: may be move code to UE3 cpp file?
	if (Expressions.Num())
	{
		guard(Expressions);

		for (const UObject* Obj : Expressions)
		{
			if (!Obj) continue;

			if (Obj->IsA("MaterialExpressionTextureSampleParameter"))
			{
				const UMaterialExpressionTextureSampleParameter2D* Expr = static_cast<const UMaterialExpressionTextureSampleParameter2D*>(Obj);
				CTextureParameterValue Param;
				Param.Name = Expr->ParameterName;
				Param.Group = Expr->Group;
				Param.Texture = Expr->Texture;
				CollectedTextureParameters.Add(Param);
			}
			else if (Obj->IsA("MaterialExpressionTextureSample"))
			{
				// This is not a parameter,
				const UMaterialExpressionTextureSample* Expr = static_cast<const UMaterialExpressionTextureSample*>(Obj);
				if (Expr->Texture) ReferencedTextures.AddUnique(Expr->Texture);
			}
			else if (Obj->IsA("MaterialExpressionScalarParameter"))
			{
				const UMaterialExpressionScalarParameter* Expr = static_cast<const UMaterialExpressionScalarParameter*>(Obj);
				CScalarParameterValue Param;
				Param.Name = Expr->ParameterName;
				Param.Group = Expr->Group;
				Param.Value = Expr->DefaultValue;
				CollectedScalarParameters.Add(Param);
			}
			else if (Obj->IsA("MaterialExpressionVectorParameter"))
			{
				const UMaterialExpressionVectorParameter* Expr = static_cast<const UMaterialExpressionVectorParameter*>(Obj);
				CVectorParameterValue Param;
				Param.Name = Expr->ParameterName;
				Param.Group = Expr->Group;
				Param.Value = Expr->DefaultValue;
				CollectedVectorParameters.Add(Param);
			}
		}

		unguard;
	}

	// UE4.25+
	guard(CachedExpressionData);

	const FMaterialCachedParameters& Params = CachedExpressionData.Parameters;
	for (int i = 0; i < Params.TextureValues.Num(); i++)
	{
		CTextureParameterValue Param;
		Param.Name = Params.Entries[(int)EMaterialParameterType::Texture].ParameterInfos[i].Name;
		Param.Texture = Params.TextureValues[i];
		CollectedTextureParameters.Add(Param);
	}
	for (int i = 0; i < Params.ScalarValues.Num(); i++)
	{
		CScalarParameterValue Param;
		Param.Name = Params.Entries[(int)EMaterialParameterType::Scalar].ParameterInfos[i].Name;
		Param.Value = Params.ScalarValues[i];
		CollectedScalarParameters.Add(Param);
	}
	for (int i = 0; i < Params.VectorValues.Num(); i++)
	{
		CVectorParameterValue Param;
		Param.Name = Params.Entries[(int)EMaterialParameterType::Vector].ParameterInfos[i].Name;
		Param.Value = Params.VectorValues[i];
		CollectedVectorParameters.Add(Param);
	}

	unguard;

	unguard;
}

void UMaterial3::ScanUE4Textures()
{
	guard(UMaterial3::ScanUE4Textures);

//	printf("--> %d imports\n", Package->Summary.ImportCount);
	if (ReferencedTextures.Num() == 0)
	{
		// Scan only if parsing of expressions failed
		//!! NOTE: this code will not work when textures are located in the same package - they don't present in import table
		//!! but could be found in export table. That's true for Simplygon-generated materials.
		for (int i = 0; i < Package->Summary.ImportCount; i++)
		{
			const FObjectImport &Imp = Package->GetImport(i);
//			printf("--> import %d (%s)\n", i, *Imp.ClassName);
			// Only load textures
			if (strnicmp(Imp.ClassName, "Texture", 7) == 0)
			{
				UObject* obj = Package->CreateImport(i);
//				if (obj) printf("--> %s (%s)\n", obj->Name, obj->GetClassName());
				if (obj && obj->IsA("Texture3"))
					ReferencedTextures.AddUnique(static_cast<UTexture3*>(obj));
			}
		}
	}

	unguard;
}

#endif // UNREAL4
