#include "Core.h"

#include "UnCore.h"
#include "UnObject.h"
#include "UnrealMaterial/UnMaterial.h"

#include "UnrealMaterial/UnMaterial2.h"
#include "UnrealMaterial/UnMaterial3.h"
#include "UnrealMaterial/SilverPalaceMaterial.h"

#if RENDERING

#include "GlWindow.h"

#include "Shaders.h"

#define MAX_IMG_SIZE			4096
#define BAD_TEXTURE				((GLuint) -2)	// the texture object has permanent error, don't try to upload it again

static UTexture *DefaultUTexture = NULL;
static GLuint GetDefaultTexNum();


//#define SHOW_SHADER_PARAMS	1
//#define PROFILE				1				// profile everything
//#define DEBUG_UPLOAD			1				// debug texture uploads
//#define DEBUG_MIPS			1				// use to debug decompression of lower mip levels, especially for XBox360


#if DEBUG_UPLOAD
// profiling
#define PROFILE_UPLOAD(...)		__VA_ARGS__
#define PROFILE_SHADER(...)		__VA_ARGS__
#else
// no profiling
#define PROFILE_UPLOAD(...)
#define PROFILE_SHADER(...)
#endif

#if MAX_DEBUG
#define SHOW_SHADER_PARAMS 1
bool GShowShaderParams = false;
#endif

/*-----------------------------------------------------------------------------
	Mipmapping and resampling
-----------------------------------------------------------------------------*/

//?? move to CoreGL

static void ResampleTexture(unsigned* in, int inwidth, int inheight, unsigned* out, int outwidth, int outheight)
{
	int		i;
	unsigned p1[MAX_IMG_SIZE], p2[MAX_IMG_SIZE];

	unsigned fracstep = (inwidth << 16) / outwidth;
	unsigned frac = fracstep >> 2;
	for (i = 0; i < outwidth; i++)
	{
		p1[i] = 4 * (frac >> 16);
		frac += fracstep;
	}
	frac = 3 * (fracstep >> 2);
	for (i = 0; i < outwidth; i++)
	{
		p2[i] = 4 * (frac >> 16);
		frac += fracstep;
	}

	float f, f1, f2;
	f = (float)inheight / outheight;
	for (i = 0, f1 = 0.25f * f, f2 = 0.75f * f; i < outheight; i++, out += outwidth, f1 += f, f2 += f)
	{
		unsigned *inrow  = in + inwidth * appFloor(f1);
		unsigned *inrow2 = in + inwidth * appFloor(f2);
		for (int j = 0; j < outwidth; j++)
		{
			int		n, r, g, b, a;
			byte	*pix;

			n = r = g = b = a = 0;
#define PROCESS_PIXEL(row,col)	\
	pix = (byte *)row + col[j];		\
	if (pix[3])	\
	{			\
		n++;	\
		r += *pix++; g += *pix++; b += *pix++; a += *pix;	\
	}
			PROCESS_PIXEL(inrow,  p1);
			PROCESS_PIXEL(inrow,  p2);
			PROCESS_PIXEL(inrow2, p1);
			PROCESS_PIXEL(inrow2, p2);
#undef PROCESS_PIXEL

			switch (n)		// NOTE: generic version ("x /= n") is 50% slower
			{
			// case 1 - divide by 1 - do nothing
			case 2: r >>= 1; g >>= 1; b >>= 1; a >>= 1; break;
			case 3: r /= 3;  g /= 3;  b /= 3;  a /= 3;  break;
			case 4: r >>= 2; g >>= 2; b >>= 2; a >>= 2; break;
			case 0: r = g = b = 0; break;
			}

			((byte *)(out+j))[0] = r;
			((byte *)(out+j))[1] = g;
			((byte *)(out+j))[2] = b;
			((byte *)(out+j))[3] = a;
		}
	}
}


static void MipMap(byte* in, int width, int height)
{
	width *= 4;		// sizeof(rgba)
	height >>= 1;
	byte *out = in;
	for (int i = 0; i < height; i++, in += width)
	{
		for (int j = 0; j < width; j += 8, out += 4, in += 8)
		{
			int		r, g, b, a, am, n;

			r = g = b = a = am = n = 0;
//!! should perform removing of alpha-channel when IMAGE_NOALPHA specified
//!! should perform removing (making black) color channel when alpha==0 (NOT ALWAYS?)
//!!  - should analyze shader, and it will not use blending with alpha (or no blending at all)
//!!    then remove alpha channel (require to process shader's *map commands after all other commands, this
//!!    can be done with delaying [map|animmap|clampmap|animclampmap] lines and executing after all)
#if 0
#define PROCESS_PIXEL(idx)	\
	if (in[idx+3])	\
	{	\
		n++;	\
		r += in[idx]; g += in[idx+1]; b += in[idx+2]; a += in[idx+3];	\
		am = max(am, in[idx+3]);	\
	}
#else
#define PROCESS_PIXEL(idx)	\
	{	\
		n++;	\
		r += in[idx]; g += in[idx+1]; b += in[idx+2]; a += in[idx+3];	\
		am = max(am, in[idx+3]);	\
	}
#endif
			PROCESS_PIXEL(0);
			PROCESS_PIXEL(4);
			PROCESS_PIXEL(width);
			PROCESS_PIXEL(width+4);
#undef PROCESS_PIXEL
			//!! NOTE: currently, always n==4 here
			switch (n)
			{
			// case 1 - divide by 1 - do nothing
			case 2:
				r >>= 1; g >>= 1; b >>= 1; a >>= 1;
				break;
			case 3:
				r /= 3; g /= 3; b /= 3; a /= 3;
				break;
			case 4:
				r >>= 2; g >>= 2; b >>= 2; a >>= 2;
				break;
			case 0:
				r = g = b = 0;
				break;
			}
			out[0] = r; out[1] = g; out[2] = b;
			// generate alpha-channel for mipmaps (don't let it be transparent)
			// dest alpha = (MAX(a[0]..a[3]) + AVG(a[0]..a[3])) / 2
			// if alpha = 255 or 0 (for all 4 points) -- it will holds its value
			out[3] = (am + a) / 2;
		}
	}
}


/*-----------------------------------------------------------------------------
	Uploading textures
-----------------------------------------------------------------------------*/

//?? move to CoreGL

static void GetImageDimensions(int width, int height, int* scaledWidth, int* scaledHeight)
{
	int sw, sh;
	for (sw = 1; sw < width;  sw <<= 1) ;
	for (sh = 1; sh < height; sh <<= 1) ;

	// scale down only when new image dimension is larger than 64 and
	// larger than 4/3 of original image dimension
	if (sw > 64 && sw > (width * 4 / 3))  sw >>= 1;
	if (sh > 64 && sh > (height * 4 / 3)) sh >>= 1;

	while (sw > MAX_IMG_SIZE) sw >>= 1;
	while (sh > MAX_IMG_SIZE) sh >>= 1;

	if (sw < 1) sw = 1;
	if (sh < 1) sh = 1;

	*scaledWidth  = sw;
	*scaledHeight = sh;
}

#if DEBUG_UPLOAD
#define DBG(msg, ...)		appPrintf("TexUp: " msg "\n", __VA_ARGS__);
#else
#define DBG(...)
#endif

// Decompress and upload a texture. Returns false when decompression failed.
static bool UploadTex(UUnrealMaterial* Tex, GLenum target, CTextureData& TexData, bool doMipmap, int slice = -1)
{
	guard(UploadTex);

	byte *pic = TexData.Decompress(0, slice);
	if (!pic)
	{
		// some internal decompression error, message should be already printed to log
		return false;
	}

	const CMipMap& Mip0 = TexData.Mips[0];

	/*----- Calculate internal dimensions of the new texture --------*/
	int scaledWidth = Mip0.USize;
	int scaledHeight = Mip0.VSize;
	bool isPowerOfTwo = (scaledWidth & (scaledWidth-1) == 0) && (scaledHeight & (scaledHeight-1) == 0);

	if ((!GL_SUPPORT(QGL_2_0) && !isPowerOfTwo) || (scaledWidth > MAX_IMG_SIZE) || (scaledHeight > MAX_IMG_SIZE))
	{
		GetImageDimensions(Mip0.USize, Mip0.VSize, &scaledWidth, &scaledHeight);
	}

	if (!isPowerOfTwo && TexData.Mips.Num() < 2)
	{
		// MipMap() function won't work correctly with np2 textures
		doMipmap = false;
	}

	bool floatTexture = PixelFormatInfo[TexData.Format].Float != 0;
	if (floatTexture)
	{
		// ResampleTexture will not work with floating point data
		scaledWidth = Mip0.USize;
		scaledHeight = Mip0.VSize;
	}

	// Resample texture if desired
	// Copy or resample texture to new buffer (we will generate mipmaps there later)
	if (Mip0.USize != scaledWidth || Mip0.VSize != scaledHeight)
	{
		byte *scaledPic = new byte [scaledWidth * scaledHeight * 4];
		DBG("resample %dx%d to %dx%d", Mip0.USize, Mip0.VSize, scaledWidth, scaledHeight);
		ResampleTexture((unsigned*)pic, Mip0.USize, Mip0.VSize, (unsigned*)scaledPic, scaledWidth, scaledHeight);
		// replace 'pic' with resampled texture data
		delete[] pic;
		pic = scaledPic;
	}

	/*------------- Determine texture format to upload --------------*/
	GLenum format;
	int alpha = 1; //?? image->alphaType;
	format = (alpha ? 4 : 3);
	if (floatTexture)
	{
		doMipmap = false;
		format = GL_RGBA32F_ARB;
	}

	/*------------------ Upload the image ---------------------------*/
	// First mipmap
	DBG("up_uncomp %X (%s, %d mips): %d %d (%d)", target, Tex->Name, TexData.Mips.Num(), Mip0.USize, Mip0.VSize, TexData.Mips.Num());
	glTexImage2D(target, 0, format, scaledWidth, scaledHeight, 0, GL_RGBA, floatTexture ? GL_FLOAT : GL_UNSIGNED_BYTE, pic);

	// Upload or build other mipmaps
	if (doMipmap && TexData.Mips.Num() > 1 && GL_SUPPORT(QGL_1_2)) // GL 1.2 is required for GL_TEXTURE_MAX_LEVEL
	{
		guard(UploadMips);
		DBG("upload mips %s", Tex->Name);
		// use provided mipmaps; assume all have power-of-2 dimensions
		glTexParameteri(target, GL_TEXTURE_MAX_LEVEL, TexData.Mips.Num() - 1);
		for (int mipLevel = 1; mipLevel < TexData.Mips.Num(); mipLevel++)
		{
			const CMipMap& Mip = TexData.Mips[mipLevel];
			byte* pic = TexData.Decompress(mipLevel, slice);

#if DEBUG_MIPS
			// colorize mip levels
			static const FVector cc[] = { {1,1,0}, {0,1,1}, {1,0,1}, {1,0,0}, {0,1,0}, {0,0,1} };
			byte* d = pic;
			FVector v = cc[min(mipLevel-1, 5)];
			for (int i = 0; i < Mip.USize * Mip.VSize; i++, d += 4)
			{
				float r = d[0], g = d[1], b = d[2];
				float c = (r + g + b) / 3.0f;
				d[0] = byte(c * v.X);
				d[1] = byte(c * v.Y);
				d[2] = byte(c * v.Z);
			}
#endif // DEBUG_MIPS

			assert(pic);
			DBG("   mip %d x %d (%X)", Mip.USize, Mip.VSize, Mip.DataSize);
			glTexImage2D(target, mipLevel, format, Mip.USize, Mip.VSize, 0, GL_RGBA, GL_UNSIGNED_BYTE, pic);
			delete pic;
		}
		unguard;
	}
	else if (doMipmap)
	{
		guard(BuildMips);
		// build mipmaps
		DBG("build mips %s", Tex->Name);
		int mipLevel = 0;
		while (scaledWidth > 1 || scaledHeight > 1)
		{
			MipMap(pic, scaledWidth, scaledHeight);
			mipLevel++;
			scaledWidth  >>= 1;
			scaledHeight >>= 1;
			if (scaledWidth < 1)  scaledWidth  = 1;
			if (scaledHeight < 1) scaledHeight = 1;
			glTexImage2D(target, mipLevel, format, scaledWidth, scaledHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE, pic);
		}
		unguard;
	}
	else
	{
		glTexParameteri(target, GL_TEXTURE_MAX_LEVEL, 0);
	}

#if DEBUG_MIPS
	// blur textures to display lower mips
	glTexEnvf(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, 3.0f);
#endif

	delete[] pic;
	return true;

	unguard;
}


// Try to upload a compressed texture. Returns false when not uploaded (due to hardware restrictions etc).
static bool UploadCompressedTex(UUnrealMaterial* Tex, GLenum target, GLenum target2, CTextureData& TexData, bool doMipmap, int slice = -1)
{
	guard(UploadCompressedTex);

#if DEBUG_MIPS
	return false; // always decompress
#endif

	Tex->NormalUnpackExpr = NULL;

	// verify GL capabilities
	if (!GL_SUPPORT(QGL_1_4))
		return false;		// cannot automatically generate mipmaps
	// at this point we have Open GL 1.4+

	const CMipMap& Mip0 = TexData.Mips[0];

	//?? support some other formats too
	// TPF_V8U8 = GL_RG8_SNORM (GL3.1)
	// TPF_G8   = GL_LUMINANCE
	// Notes:
	// - most formats are uploaded with glTexImage2D(), not with glCompressedTexImage2D()
	// - formats has different extension requirements (not QGL_EXT_TEXTURE_COMPRESSION_S3TC)

	GLenum format0 = 4, format1 = GL_RGBA, format2 = 0;
	if (TexData.Format == TPF_BGRA8)
	{
		// GL 1.2 - avoid byte swapping, upload texture "as is"
		//?? support other uncompressed formats, like A1, G8 etc
		format1 = GL_BGRA;
		format2 = GL_UNSIGNED_BYTE;
	}
	else if (TexData.Format == TPF_RGBA4)
	{
		format2 = GL_UNSIGNED_SHORT_4_4_4_4;
	}
	else if (TexData.Format == TPF_FLOAT_RGBA && GL_SUPPORT(QGL_ARB_HALF_FLOAT_PIXEL))
	{
		format0 = GL_RGBA16F_ARB;
		format2 = GL_HALF_FLOAT_ARB;
	}

	// Allow slices. We're supporting only 6 slices.
	int dataSize = Mip0.DataSize;
	const byte* dataPtr = Mip0.CompressedData;
	if (slice >= 0)
	{
		dataSize /= 6;
		dataPtr += dataSize * slice;
	}

	if (format1 && format2)
	{
		glTexImage2D(target, 0, format0, Mip0.USize, Mip0.VSize, 0, format1, format2, dataPtr);
		//!! support uploading mipmaps here
		if (doMipmap)
			glGenerateMipmapEXT(target);
		return true;
	}

	GLenum format;
	switch (TexData.Format)
	{
	case TPF_DXT1:
		if (!GL_SUPPORT(QGL_EXT_TEXTURE_COMPRESSION_S3TC)) return false;
		format = GL_COMPRESSED_RGBA_S3TC_DXT1_EXT;
		break;
	case TPF_DXT3:
		if (!GL_SUPPORT(QGL_EXT_TEXTURE_COMPRESSION_S3TC)) return false;
		format = GL_COMPRESSED_RGBA_S3TC_DXT3_EXT;
		break;
	case TPF_DXT5:
		if (!GL_SUPPORT(QGL_EXT_TEXTURE_COMPRESSION_S3TC)) return false;
		format = GL_COMPRESSED_RGBA_S3TC_DXT5_EXT;
		break;
//	case TPF_V8U8:
//		if (!GL_SUPPORT(QGL_3_1)) return false;
//		format = GL_RG8_SNORM;
//		break;
	case TPF_BC4:
		if (!GL_SUPPORT(QGL_ARB_TEXTURE_COMPRESSION_RGTC)) return false;
		format = GL_COMPRESSED_RED_RGTC1;
		break;
	case TPF_BC5:
		if (!GL_SUPPORT(QGL_ARB_TEXTURE_COMPRESSION_RGTC)) return false;
		format = GL_COMPRESSED_RG_RGTC2;
		Tex->NormalUnpackExpr = "normal.z = sqrt(max(1.0 - normal.x * normal.x - normal.y * normal.y, 0.0));";
		break;
	case TPF_BC6H:
		if (!GL_SUPPORT(QGL_ARB_TEXTURE_COMPRESSION_BPTC)) return false;
		format = GL_COMPRESSED_RGB_BPTC_UNSIGNED_FLOAT_ARB;
		break;
	case TPF_BC7:
		if (!GL_SUPPORT(QGL_ARB_TEXTURE_COMPRESSION_BPTC)) return false;
		format = GL_COMPRESSED_RGBA_BPTC_UNORM_ARB;
		break;
	default:
		return false;
	}

	if (doMipmap && (TexData.Mips.Num() == 1))
	{
		// don't generate mipmaps for small compressed images
		const CMipMap& Mip = TexData.Mips[0];
		if (Mip.USize < 32 || Mip.VSize < 32)
			doMipmap = false;
	}

	if (!doMipmap)
	{
		// no mipmaps required
		DBG("up (%s, %d no-mips): %d %d (%d) (%s) (0x%X)", Tex->Name, TexData.Mips.Num(), Mip0.USize, Mip0.VSize, TexData.Mips.Num(), TexData.OriginalFormatName, Mip0.DataSize);
		glCompressedTexImage2D(target, 0, format, Mip0.USize, Mip0.VSize, 0, dataSize, dataPtr);
		glTexParameteri(target2, GL_TEXTURE_MAX_LEVEL, 0);	// GL 1.2
	}
	else if (TexData.Mips.Num() > 1 && GL_SUPPORT(QGL_1_2)) // GL 1.2 is required for GL_TEXTURE_MAX_LEVEL
	{
		guard(UploadMips);
		// has mipmaps
		DBG("up (%s, %d mips): %d %d (%d) (%s) (0x%X)", Tex->Name, TexData.Mips.Num(), Mip0.USize, Mip0.VSize, TexData.Mips.Num(), TexData.OriginalFormatName, Mip0.DataSize);
		glTexParameteri(target2, GL_TEXTURE_MAX_LEVEL, TexData.Mips.Num() - 1);
		for (int mipLevel = 0; mipLevel < TexData.Mips.Num(); mipLevel++)
		{
			const CMipMap& Mip = TexData.Mips[mipLevel];
			// Slices
			dataSize = Mip.DataSize;
			dataPtr = Mip.CompressedData;
			if (slice >= 0)
			{
				dataSize /= 6;
				dataPtr += dataSize * slice;
			}
			// Upload
			glCompressedTexImage2D(target, mipLevel, format, Mip.USize, Mip.VSize, 0, dataSize, dataPtr);
			GLenum error = glGetError();
			DBG("   mip %d x %d (%X)", Mip.USize, Mip.VSize, Mip.DataSize);
			if (error != 0)
			{
				appPrintf("Failed to upload mip %d of texture %s in format 0x%04X: error 0x%X\n", mipLevel, Tex->Name, format, error);
				if (mipLevel > 0)
				{
					// Recover from error: when failed to upload lower mip levels, make it still working with previous mips
					glTexParameteri(target2, GL_TEXTURE_MAX_LEVEL, mipLevel - 1);	// GL 1.2
				}
				DBG("%d x %d (%X)", Mip.USize, Mip.VSize, Mip.DataSize);
				break;
			}
		}
		unguard;
	}
	else if (GL_SUPPORT(QGL_EXT_FRAMEBUFFER_OBJECT))
	{
		// code below generates mipmaps using GL 3.0 or GL_EXT_framebuffer_object
		DBG("up+build_mips (%s): %d %d (%d) (%s) (%d)", Tex->Name, Mip0.USize, Mip0.VSize, TexData.Mips.Num(), TexData.OriginalFormatName, Mip0.DataSize);
		glCompressedTexImage2D(target, 0, format, Mip0.USize, Mip0.VSize, 0, dataSize, dataPtr);
		if (target2 != GL_TEXTURE_CUBE_MAP_ARB)
		{
			glGenerateMipmapEXT(target2);
		}
	}
	else
	{
		// GL 1.4 - set GL_GENERATE_MIPMAP before uploading
		DBG("up+build_mips (%s): old code", Tex->Name);
		glTexParameteri(target2, GL_GENERATE_MIPMAP, GL_TRUE);
		glCompressedTexImage2D(target, 0, format, Mip0.USize, Mip0.VSize, 0, dataSize, dataPtr);
	}

	GLenum error = glGetError();
	if (error)
	{
		appPrintf("Failed to upload texture %s in format 0x%04X, error 0x%04X\n", Tex->Name, format, error);
		return false;
	}

	return true;

	unguard;
}


static int Upload2D(UUnrealMaterial *Tex, bool doMipmap, bool clampS, bool clampT)
{
	guard(Upload2D);

	CTextureData TexData;
	PROFILE_UPLOAD(appResetProfiler());
	if (!Tex->GetTextureData(TexData))
	{
		appPrintf("WARNING: %s %s has no valid mipmaps\n", Tex->GetClassName(), Tex->Name);
		return BAD_TEXTURE;
	}

	bool floatTexture = PixelFormatInfo[TexData.Format].Float != 0;
	if (floatTexture)
	{
		doMipmap = false;
	}

	GLuint TexNum;
	glGenTextures(1, &TexNum);
	glBindTexture(GL_TEXTURE_2D, TexNum);

	if (!UploadCompressedTex(Tex, GL_TEXTURE_2D, GL_TEXTURE_2D, TexData, doMipmap))
	{
		// upload uncompressed
		if (!UploadTex(Tex, GL_TEXTURE_2D, TexData, doMipmap))
		{
			glDeleteTextures(1, &TexNum);
			return BAD_TEXTURE;
		}
	}

	bool isDefault = (Tex->Package == NULL) && (Tex->Name == "Default");

	// setup min/max filter
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, doMipmap ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);	// trilinear filter
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, isDefault ? GL_NEAREST : GL_LINEAR);

	// setup wrap flags
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, clampS ? GL_CLAMP : GL_REPEAT);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, clampT ? GL_CLAMP : GL_REPEAT);

	PROFILE_UPLOAD(appPrintf("Uploaded %s (%dx%d)\n", Tex->Name, TexData.Mips[0].USize, TexData.Mips[0].VSize); appPrintProfiler("..."));
	return TexNum;

	unguardf("%s'%s'", Tex->GetClassName(), Tex->Name);
}


static bool UploadCubeSide(UUnrealMaterial *Tex, int side, bool useSlices = false)
{
	guard(UploadCubeSide);

	CTextureData TexData;
	if (!Tex->GetTextureData(TexData))
	{
		appPrintf("WARNING: %s %s has no valid mipmaps\n", Tex->GetClassName(), Tex->Name);
		return false;
	}

#if 0
	byte *pic2 = pic;
	for (int i = 0; i < USize * VSize; i++)
	{
		*pic2++ = (side & 1) * 255;
		*pic2++ = (side & 2) * 255;
		*pic2++ = (side & 4) * 255;
		*pic2++ = 255;
	}
#endif

	int slice = useSlices ? side : -1;

	// Automatic mipmap generation doesn't work with cubemaps, so allow mipmaps only for
	// explicitly provided data.
	// https://www.opengl.org/sdk/docs/man/html/glGenerateMipmap.xhtml
	bool doMipmap = TexData.Mips.Num() > 1;

	GLenum target = GL_TEXTURE_CUBE_MAP_POSITIVE_X_ARB + side;
	if (!UploadCompressedTex(Tex, target, GL_TEXTURE_CUBE_MAP_ARB, TexData, doMipmap, slice))
	{
		// upload uncompressed
		if (!UploadTex(Tex, target, TexData, doMipmap, slice))
		{
			// some internal decompression error, message should be already displayed
			return false;
		}
	}

	if (side == 5)
	{
		// the last one

		// setup min/max filter
		glTexParameteri(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_MIN_FILTER, doMipmap ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);	// trilinear filter
		glTexParameteri(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

		// setup wrap flags
		glTexParameteri(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_CUBE_MAP_ARB, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glGenerateMipmapEXT(GL_TEXTURE_CUBE_MAP_ARB);
		GL_ResetError();	// previous function could fail for some reasons
	}

	return true;

	unguard;
}

#undef DBG

/*-----------------------------------------------------------------------------
	Unreal materials support
-----------------------------------------------------------------------------*/

static CVec3 GetHDRIKeyDirection()
{
	float Yaw = GLightYaw * (M_PI / 180.0f);
	float Pitch = GLightPitch * (M_PI / 180.0f);
	CVec3 Dir;
	Dir.Set(cosf(Pitch) * cosf(Yaw), cosf(Pitch) * sinf(Yaw), sinf(Pitch));
	return Dir;
}

const CShader &GL_UseGenericShader(GenericShaderType type)
{
	guard(GL_UseGenericShader);

	assert(type >= 0 && type < GS_Count);

	static CShader shaders[GS_Count];
	static const char* defines[GS_Count] =
	{
		NULL,							// GS_Textured
		"#define TEXTURING 0",			// GS_White
		"#define NORMALMAP 1"			// GS_NormalMap
	};

	CShader &Sh = shaders[type];
	if (!Sh.IsValid()) Sh.Make(Generic_ush, defines[type]);
	Sh.Use();
	Sh.SetUniform("useLighting", glIsEnabled(GL_LIGHTING));
	Sh.SetUniform("eyeLocation", viewOrigin);
	Sh.SetUniform("lightingMode", GLightingMode);
	Sh.SetUniform("lightIntensity", GLightIntensity);
	Sh.SetUniform("hdriKeyDir", GetHDRIKeyDirection());
	return Sh;

	unguardf("type=%d", type);
}


#if SHOW_SHADER_PARAMS
#define DBG(...)	if (GShowShaderParams) { DrawTextLeft(__VA_ARGS__); }
#else
#define DBG(...)
#endif

// -----------------------------------------------------------------------------
// Silver Palace material shader support
// -----------------------------------------------------------------------------

#ifndef GL_MAX_TEXTURE_IMAGE_UNITS
#define GL_MAX_TEXTURE_IMAGE_UNITS 0x8872
#endif

static int GSPMaxTexImageUnits = -1;
static unsigned GSPTimeBase = 0;
static unsigned GWuWaTimeBase = 0;

static float SPGetScalar(const FSPMaterialSpec* Spec, const char* Name, float Default)
{
	float Value;
	if (Spec && Spec->GetScalar(Name, Value)) return Value;
	return Default;
}

static FLinearColor SPGetVector(const FSPMaterialSpec* Spec, const char* Name, float R, float G, float B, float A)
{
	FLinearColor Value;
	Value.Set(R, G, B, A);
	if (Spec) Spec->GetVector(Name, Value);
	return Value;
}

static bool SPHasVector(const FSPMaterialSpec* Spec, const char* Name)
{
	FLinearColor Value;
	return Spec && Spec->GetVector(Name, Value);
}

static CVec4 SPVec4(const FLinearColor& C)
{
	CVec4 V;
	V.Set(C.R, C.G, C.B, C.A);
	return V;
}

static CVec4 SPVec4(float X, float Y, float Z, float W)
{
	CVec4 V;
	V.Set(X, Y, Z, W);
	return V;
}

static void SPAddDefine(char* Buf, int BufSize, const char* Name)
{
	appStrcatn(Buf, BufSize, "#define ");
	appStrcatn(Buf, BufSize, Name);
	appStrcatn(Buf, BufSize, " 1\n");
}

static int SPGetMaxTextureImageUnits()
{
	if (GSPMaxTexImageUnits < 0)
	{
		GLint Value = 0;
		glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &Value);
		if (Value < 1) Value = 8;
		GSPMaxTexImageUnits = (int)Value;
	}
	return GSPMaxTexImageUnits;
}

enum ESPFallbackKind
{
	SPFB_White = 0,
	SPFB_Black,
	SPFB_FlatNormal,
	SPFB_NeutralMRA,
	SPFB_Gray,
	SPFB_Count
};

static GLuint GSPFallbackTex[SPFB_Count];

static GLuint SPGetFallbackTexture(int Kind)
{
	if (!GSPFallbackTex[Kind])
	{
		static const byte Colors[SPFB_Count][4] =
		{
			{ 255, 255, 255, 255 },
			{ 0, 0, 0, 255 },
			{ 128, 128, 255, 255 },
			{ 0, 140, 255, 255 },
			{ 128, 128, 128, 255 },
		};
		GLuint Id = 0;
		glGenTextures(1, &Id);
		glBindTexture(GL_TEXTURE_2D, Id);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, Colors[Kind]);
		GSPFallbackTex[Kind] = Id;
	}
	return GSPFallbackTex[Kind];
}

struct FSPTexturePlan
{
	int Unit[(int)ESPTextureRole::Count];
	FSPTexturePlan()
	{
		for (int i = 0; i < (int)ESPTextureRole::Count; i++) Unit[i] = -1;
	}
};

static void SPPlanFixedRole(FSPTexturePlan& Plan, const FSPMaterialSpec* Spec, ESPTextureRole Role, int Unit, int MaxUnits)
{
	if (Unit < 0 || Unit >= MaxUnits) return;
	const FSPTextureBinding* Binding = Spec->FindBinding(Role);
	if (!Binding || !Binding->Texture) return;
	Plan.Unit[(int)Role] = Unit;
}

static void SPPlanOptionalRole(FSPTexturePlan& Plan, const FSPMaterialSpec* Spec, ESPTextureRole Role, int& NextUnit, int MaxUnits)
{
	if (Plan.Unit[(int)Role] >= 0) return;
	if (NextUnit >= MaxUnits) return;
	const FSPTextureBinding* Binding = Spec->FindBinding(Role);
	if (!Binding || !Binding->Texture) return;
	Plan.Unit[(int)Role] = NextUnit++;
}

static void SPBindRoleTexture(const FSPTexturePlan& Plan, const FSPMaterialSpec* Spec, ESPTextureRole Role, int FallbackKind)
{
	int Unit = Plan.Unit[(int)Role];
	if (Unit < 0) return;
	glActiveTexture(GL_TEXTURE0 + Unit);
	bool Bound = false;
	const FSPTextureBinding* Binding = Spec->FindBinding(Role);
	if (Binding && Binding->Texture)
	{
		// Bind() uploads and caches the GL texture; mirrors the legacy material path.
		Bound = const_cast<UUnrealMaterial*>(Binding->Texture)->Bind();
	}
	if (!Bound)
	{
		glEnable(GL_TEXTURE_2D);
		glDisable(GL_TEXTURE_CUBE_MAP_ARB);
		glBindTexture(GL_TEXTURE_2D, SPGetFallbackTexture(FallbackKind));
	}
}

static bool GL_TryMakeShader(CShader& shader, const char* src, const char* defines, const char* label = "Silver Palace")
{
	TRY {
		shader.Make(src, defines, NULL);
	} CATCH {
		shader.ReleaseOnFailure();
#if DO_GUARD
		appPrintf("%s shader compile error: %s\n", label, GError.History);
		GError.History[0] = 0;
		GError.IsSwError = false;
		GError.IsErrorLogged = false;
#endif
		return false;
	}
	// CShader::IsValid() only becomes true after the first Use(), which touches
	// the object timestamp. A successful Make is enough to continue here.
	return true;
}

static bool GL_SilverPalaceShader(CShader& shader, CMaterialParams& Params)
{
	guard(GL_SilverPalaceShader);

	const FSPMaterialSpec* Spec = Params.SP;
	if (!Spec || Spec->ShaderFailed) return false;

	int MaxUnits = SPGetMaxTextureImageUnits();
	FSPTexturePlan Plan;
	// Existing units 0..7 are reserved for legacy roles; base/normal/MRA come first.
	SPPlanFixedRole(Plan, Spec, ESPTextureRole::BaseMap, 0, MaxUnits);
	SPPlanFixedRole(Plan, Spec, ESPTextureRole::NormalMap, 1, MaxUnits);
	SPPlanFixedRole(Plan, Spec, ESPTextureRole::MraMap, 2, MaxUnits);

	int NextUnit = 8;
	static const ESPTextureRole DefaultRoles[] =
	{
		ESPTextureRole::LightingBlendMask, ESPTextureRole::AnisotropyMask,
		ESPTextureRole::WetMask, ESPTextureRole::DripsTex, ESPTextureRole::RainDrop,
		ESPTextureRole::EmissiveFireMask, ESPTextureRole::DistortionMap,
		ESPTextureRole::GlitterMask, ESPTextureRole::GlitterTexture,
		ESPTextureRole::HairGradient, ESPTextureRole::HairMask, ESPTextureRole::CrownLight,
		ESPTextureRole::JitterNormal, ESPTextureRole::HairShadowNoise,
		ESPTextureRole::Matcap, ESPTextureRole::FaceLine,
	};
	static const ESPTextureRole HairRoles[] =
	{
		ESPTextureRole::HairGradient, ESPTextureRole::HairMask, ESPTextureRole::CrownLight,
		ESPTextureRole::JitterNormal, ESPTextureRole::HairShadowNoise,
		ESPTextureRole::EmissiveFireMask, ESPTextureRole::DistortionMap,
		ESPTextureRole::WetMask, ESPTextureRole::DripsTex, ESPTextureRole::RainDrop,
		ESPTextureRole::LightingBlendMask, ESPTextureRole::AnisotropyMask,
		ESPTextureRole::GlitterMask, ESPTextureRole::GlitterTexture,
		ESPTextureRole::Matcap, ESPTextureRole::FaceLine,
	};
	static const ESPTextureRole EyeRoles[] =
	{
		ESPTextureRole::Matcap, ESPTextureRole::FaceLine,
		ESPTextureRole::GlitterMask, ESPTextureRole::GlitterTexture,
		ESPTextureRole::WetMask, ESPTextureRole::DripsTex, ESPTextureRole::RainDrop,
		ESPTextureRole::EmissiveFireMask, ESPTextureRole::DistortionMap,
		ESPTextureRole::HairGradient, ESPTextureRole::HairMask, ESPTextureRole::CrownLight,
		ESPTextureRole::JitterNormal, ESPTextureRole::HairShadowNoise,
		ESPTextureRole::LightingBlendMask, ESPTextureRole::AnisotropyMask,
	};
	static const ESPTextureRole ReactorRoles[] =
	{
		ESPTextureRole::ReactorCentralTex, ESPTextureRole::ReactorRefractionMap,
		ESPTextureRole::ReactorFlowColor, ESPTextureRole::ReactorFlowMask,
		ESPTextureRole::BaseMap, ESPTextureRole::NormalMap, ESPTextureRole::MraMap,
	};
	const ESPTextureRole* RoleOrder = DefaultRoles;
	int RoleCount = ARRAY_COUNT(DefaultRoles);
	if (Spec->MasterKind == ESPMasterKind::NewHair || Spec->MasterKind == ESPMasterKind::HairFire)
	{
		RoleOrder = HairRoles;
		RoleCount = ARRAY_COUNT(HairRoles);
	}
	else if (Spec->MasterKind == ESPMasterKind::Reactor)
	{
		RoleOrder = ReactorRoles;
		RoleCount = ARRAY_COUNT(ReactorRoles);
	}
	else if (Spec->MasterKind == ESPMasterKind::Face || Spec->MasterKind == ESPMasterKind::Eye ||
		Spec->MasterKind == ESPMasterKind::EyeMatcap || Spec->MasterKind == ESPMasterKind::EyeLens ||
		Spec->MasterKind == ESPMasterKind::IrisRing || Spec->MasterKind == ESPMasterKind::CrystalShoes)
	{
		RoleOrder = EyeRoles;
		RoleCount = ARRAY_COUNT(EyeRoles);
	}
	for (int i = 0; i < RoleCount; i++)
	{
		SPPlanOptionalRole(Plan, Spec, RoleOrder[i], NextUnit, MaxUnits);
	}

#define SP_UNIT(role) (Plan.Unit[(int)ESPTextureRole::role])
	bool HasBase = SP_UNIT(BaseMap) >= 0;
	bool HasNormal = SP_UNIT(NormalMap) >= 0;
	bool HasMra = SP_UNIT(MraMap) >= 0;
	bool HasLB = SP_UNIT(LightingBlendMask) >= 0;
	bool HasAniso = SP_UNIT(AnisotropyMask) >= 0;
	bool HasWetMask = SP_UNIT(WetMask) >= 0;
	bool HasDrips = SP_UNIT(DripsTex) >= 0;
	bool HasRain = SP_UNIT(RainDrop) >= 0;
	bool HasFireMask = SP_UNIT(EmissiveFireMask) >= 0;
	bool HasDistortion = SP_UNIT(DistortionMap) >= 0;
	bool HasGlitterMask = SP_UNIT(GlitterMask) >= 0;
	bool HasGlitterTex = SP_UNIT(GlitterTexture) >= 0;
	bool HasHairGrad = SP_UNIT(HairGradient) >= 0;
	bool HasHairMask = SP_UNIT(HairMask) >= 0;
	bool HasCrown = SP_UNIT(CrownLight) >= 0;
	bool HasJitter = SP_UNIT(JitterNormal) >= 0;
	bool HasHairShadow = SP_UNIT(HairShadowNoise) >= 0;
	bool HasMatcap = SP_UNIT(Matcap) >= 0;
	bool HasFace = SP_UNIT(FaceLine) >= 0;
	bool HasReactorCentral = SP_UNIT(ReactorCentralTex) >= 0;
	bool HasReactorRefraction = SP_UNIT(ReactorRefractionMap) >= 0;
	bool HasReactorFlowColor = SP_UNIT(ReactorFlowColor) >= 0;
	bool HasReactorFlowMask = SP_UNIT(ReactorFlowMask) >= 0;
#undef SP_UNIT

	bool HasWetAny = HasWetMask || HasDrips || HasRain;
	bool HasFire = HasFireMask || Spec->MasterKind == ESPMasterKind::HairFire;
	bool HasGlitter = HasGlitterMask || HasGlitterTex || Spec->MasterKind == ESPMasterKind::CrystalShoes;
	bool HasHair = Spec->MasterKind == ESPMasterKind::NewHair || Spec->MasterKind == ESPMasterKind::HairFire ||
		HasHairGrad || HasHairMask || HasCrown || HasJitter || HasHairShadow;
	bool HasToon = HasLB || Spec->MasterKind == ESPMasterKind::CharacterPBR || Spec->MasterKind == ESPMasterKind::Skin ||
		SPHasVector(Spec, "Color Offset in Light") || SPHasVector(Spec, "Color Offset in Shade") ||
		SPHasVector(Spec, "DividingLine Color");

	SPBindRoleTexture(Plan, Spec, ESPTextureRole::BaseMap, SPFB_White);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::NormalMap, SPFB_FlatNormal);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::MraMap, SPFB_NeutralMRA);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::LightingBlendMask, SPFB_White);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::AnisotropyMask, SPFB_White);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::WetMask, SPFB_Black);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::DripsTex, SPFB_Black);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::RainDrop, SPFB_Black);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::EmissiveFireMask, SPFB_Black);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::DistortionMap, SPFB_Gray);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::GlitterMask, SPFB_Black);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::GlitterTexture, SPFB_Black);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::HairGradient, SPFB_White);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::HairMask, SPFB_White);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::CrownLight, SPFB_Black);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::JitterNormal, SPFB_FlatNormal);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::HairShadowNoise, SPFB_White);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::Matcap, SPFB_Black);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::FaceLine, SPFB_Black);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::ReactorCentralTex, SPFB_Gray);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::ReactorRefractionMap, SPFB_Gray);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::ReactorFlowColor, SPFB_Gray);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::ReactorFlowMask, SPFB_Black);
	glActiveTexture(GL_TEXTURE0);

	if (!shader.IsValid())
	{
		char defines[2048];
		defines[0] = 0;
		switch (Spec->MasterKind)
		{
		case ESPMasterKind::Generic: SPAddDefine(ARRAY_ARG(defines), "SP_MASTER_GENERIC"); break;
		case ESPMasterKind::Reactor: SPAddDefine(ARRAY_ARG(defines), "SP_MASTER_REACTOR"); break;
		case ESPMasterKind::CharacterPBR: SPAddDefine(ARRAY_ARG(defines), "SP_MASTER_CHARACTER_PBR"); break;
		case ESPMasterKind::Skin: SPAddDefine(ARRAY_ARG(defines), "SP_MASTER_SKIN"); break;
		case ESPMasterKind::NewHair: SPAddDefine(ARRAY_ARG(defines), "SP_MASTER_NEW_HAIR"); break;
		case ESPMasterKind::Face: SPAddDefine(ARRAY_ARG(defines), "SP_MASTER_FACE"); break;
		case ESPMasterKind::Eye: SPAddDefine(ARRAY_ARG(defines), "SP_MASTER_EYE"); break;
		case ESPMasterKind::EyeMatcap: SPAddDefine(ARRAY_ARG(defines), "SP_MASTER_EYE_MATCAP"); break;
		case ESPMasterKind::EyeLens: SPAddDefine(ARRAY_ARG(defines), "SP_MASTER_EYE_LENS"); break;
		case ESPMasterKind::IrisRing: SPAddDefine(ARRAY_ARG(defines), "SP_MASTER_IRIS_RING"); break;
		case ESPMasterKind::CrystalShoes: SPAddDefine(ARRAY_ARG(defines), "SP_MASTER_CRYSTAL_SHOES"); break;
		case ESPMasterKind::HairFire: SPAddDefine(ARRAY_ARG(defines), "SP_MASTER_HAIR_FIRE"); break;
		default: break;
		}
#define SP_DEFINE(cond, name) if (cond) SPAddDefine(ARRAY_ARG(defines), name)
		SP_DEFINE(HasBase, "SP_HAS_BASE");
		SP_DEFINE(HasNormal, "SP_HAS_NORMAL");
		SP_DEFINE(HasMra, "SP_HAS_MRA");
		SP_DEFINE(HasLB, "SP_HAS_LB");
		SP_DEFINE(HasToon, "SP_HAS_TOON");
		SP_DEFINE(HasAniso, "SP_HAS_ANISO");
		SP_DEFINE(HasWetMask, "SP_HAS_WETMASK");
		SP_DEFINE(HasDrips, "SP_HAS_DRIPS");
		SP_DEFINE(HasRain, "SP_HAS_RAIN");
		SP_DEFINE(HasWetAny, "SP_HAS_WET");
		SP_DEFINE(HasFire, "SP_HAS_FIRE");
		SP_DEFINE(HasFireMask, "SP_HAS_FIREMASK");
		SP_DEFINE(HasDistortion, "SP_HAS_DISTORTION");
		SP_DEFINE(HasGlitter, "SP_HAS_GLITTER");
		SP_DEFINE(HasGlitterMask, "SP_HAS_GLITTERMASK");
		SP_DEFINE(HasGlitterTex, "SP_HAS_GLITTERTEX");
		SP_DEFINE(HasHair, "SP_HAS_HAIR");
		SP_DEFINE(HasHairGrad, "SP_HAS_HAIRGRAD");
		SP_DEFINE(HasHairMask, "SP_HAS_HAIRMASK");
		SP_DEFINE(HasCrown, "SP_HAS_CROWN");
		SP_DEFINE(HasJitter, "SP_HAS_JITTER");
		SP_DEFINE(HasHairShadow, "SP_HAS_HAIRSHADOW");
		SP_DEFINE(HasMatcap, "SP_HAS_MATCAP");
		SP_DEFINE(HasFace, "SP_HAS_FACE");
		SP_DEFINE(HasReactorCentral, "SP_HAS_REACTOR_CENTRAL");
		SP_DEFINE(HasReactorRefraction, "SP_HAS_REACTOR_REFRACTION");
		SP_DEFINE(HasReactorFlowColor, "SP_HAS_REACTOR_FLOW_COLOR");
		SP_DEFINE(HasReactorFlowMask, "SP_HAS_REACTOR_FLOW_MASK");
		SP_DEFINE(Spec->bTwoSided, "SP_TWO_SIDED");
#undef SP_DEFINE
		if (!GL_TryMakeShader(shader, SilverPalace_ush, defines))
		{
			Spec->ShaderFailed = true;
			appPrintf("WARNING: Silver Palace shader failed for %s, falling back to legacy shader\n", *Spec->Name);
			return false;
		}
	}

	shader.Use();
	shader.SetUniform("lightingMode", GLightingMode);
	shader.SetUniform("lightIntensity", GLightIntensity);
	shader.SetUniform("hdriKeyDir", GetHDRIKeyDirection());

	if (GSPTimeBase == 0) GSPTimeBase = appMilliseconds();
	float Time = (float)(unsigned)(appMilliseconds() - GSPTimeBase) * 0.001f;
	shader.SetUniform("spTime", Time);

	int Unit;
#define SP_SET_SAMPLER(role, name) if ((Unit = Plan.Unit[(int)ESPTextureRole::role]) >= 0) shader.SetUniform(name, Unit)
	SP_SET_SAMPLER(BaseMap, "spBaseTex");
	SP_SET_SAMPLER(NormalMap, "spNormalTex");
	SP_SET_SAMPLER(MraMap, "spMraTex");
	SP_SET_SAMPLER(LightingBlendMask, "spLBTex");
	SP_SET_SAMPLER(EmissiveFireMask, "spFireTex");
	SP_SET_SAMPLER(DistortionMap, "spDistortTex");
	SP_SET_SAMPLER(WetMask, "spWetTex");
	SP_SET_SAMPLER(DripsTex, "spDripsTex");
	SP_SET_SAMPLER(RainDrop, "spRainTex");
	SP_SET_SAMPLER(AnisotropyMask, "spAnisoTex");
	SP_SET_SAMPLER(GlitterMask, "spGlitterMaskTex");
	SP_SET_SAMPLER(GlitterTexture, "spGlitterTex");
	SP_SET_SAMPLER(HairGradient, "spHairGradTex");
	SP_SET_SAMPLER(HairMask, "spHairMaskTex");
	SP_SET_SAMPLER(CrownLight, "spCrownTex");
	SP_SET_SAMPLER(JitterNormal, "spJitterTex");
	SP_SET_SAMPLER(HairShadowNoise, "spHairShadowTex");
	SP_SET_SAMPLER(Matcap, "spMatcapTex");
	SP_SET_SAMPLER(FaceLine, "spFaceLineTex");
	SP_SET_SAMPLER(ReactorCentralTex, "spReactorCentralTex");
	SP_SET_SAMPLER(ReactorRefractionMap, "spReactorRefractionTex");
	SP_SET_SAMPLER(ReactorFlowColor, "spReactorFlowColorTex");
	SP_SET_SAMPLER(ReactorFlowMask, "spReactorFlowMaskTex");
#undef SP_SET_SAMPLER

	float Metallic = 0.0f;
	float Roughness = 0.55f;
	float AO = 1.0f;
	Spec->GetScalar("Metallic", Metallic);
	Spec->GetScalar("Roughness", Roughness);
	if (!Spec->GetScalar("Ambient Occlusion", AO)) Spec->GetScalar("AO", AO);
	float Specular = SPGetScalar(Spec, "Specular", 0.2f);
	shader.SetUniform("spPbrFallback", SPVec4(Metallic, Roughness, AO, Specular * 5.0f));

	shader.SetUniform("spColorOffsetLight", SPVec4(SPGetVector(Spec, "Color Offset in Light", 1.0f, 1.0f, 1.0f, 1.0f)));
	shader.SetUniform("spColorOffsetShade", SPVec4(SPGetVector(Spec, "Color Offset in Shade", 1.0f, 1.0f, 1.0f, 1.0f)));
	// Absent toon/Fresnel vectors mean the feature is disabled. Do not inject
	// warm fallback colors into materials (e.g. Munin) that never define them.
	shader.SetUniform("spDividingLineColor", SPVec4(SPGetVector(Spec, "DividingLine Color", 0.0f, 0.0f, 0.0f, 1.0f)));
	shader.SetUniform("spDividingParams", SPVec4(
		SPGetScalar(Spec, "DividingLine Offset", 0.5f),
		SPGetScalar(Spec, "DividingLine Width Hard", 0.265f),
		SPGetScalar(Spec, "DividingLine Light Offset", 0.65f),
		SPGetScalar(Spec, "DividingLine Shade Offset", 0.4f)));
	shader.SetUniform("spFresnelLightColor", SPVec4(SPGetVector(Spec, "Fresnel In Light Color", 0.0f, 0.0f, 0.0f, 1.0f)));
	shader.SetUniform("spFresnelShadeColor", SPVec4(SPGetVector(Spec, "Fresnel In Shade Color", 0.0f, 0.0f, 0.0f, 1.0f)));
	shader.SetUniform("spFresnelParams", SPVec4(
		SPGetScalar(Spec, "Fresnel Light Strength", 0.55f),
		SPGetScalar(Spec, "Fresnel Shade Strength", 0.6f),
		SPGetScalar(Spec, "Fresnel In Light Width", 0.5f),
		SPGetScalar(Spec, "Fresnel In Shade Width", 0.6f)));
	shader.SetUniform("spFresnelSmooth", SPVec4(
		SPGetScalar(Spec, "Fresnel In Light Smooth", 0.4f),
		SPGetScalar(Spec, "Fresnel In Shade Smooth", 0.3f),
		SPGetScalar(Spec, "Fresnel Normal Strength", 1.5f),
		0.0f));

	FLinearColor FireColor1 = SPGetVector(Spec, "Fire Color 1", 0.191202f, 0.038204f, 0.004391f, 1.0f);
	FLinearColor FireColor2 = SPGetVector(Spec, "Fire Color 2", 0.822786f, 0.130136f, 0.014444f, 1.0f);
	FLinearColor FireColor3 = SPGetVector(Spec, "Fire Color 3", 8.0f, 1.5f, 0.0f, 0.0f);
	if (Spec->MasterKind == ESPMasterKind::HairFire)
	{
		FLinearColor Tmp;
		if (!Spec->GetVector("Fire Color 1", Tmp)) FireColor1 = SPGetVector(Spec, "GradientBottomColor", 2.0f, 0.4f, 0.0f, 1.0f);
		if (!Spec->GetVector("Fire Color 2", Tmp)) FireColor2 = SPGetVector(Spec, "GradientTopColor", 5.0f, 3.48254f, 0.056198f, 1.0f);
		if (!Spec->GetVector("Fire Color 3", Tmp)) FireColor3 = SPGetVector(Spec, "HighFire", 6.0f, 3.14062f, 0.28125f, 1.0f);
	}
	shader.SetUniform("spFireColor1", SPVec4(FireColor1));
	shader.SetUniform("spFireColor2", SPVec4(FireColor2));
	shader.SetUniform("spFireColor3", SPVec4(FireColor3));
	shader.SetUniform("spFireTileSpeed", SPVec4(SPGetVector(Spec, "Fire_TillingRG_SpeedBA", 6.0f, 4.0f, 0.1f, 0.1f)));
	shader.SetUniform("spDistortTileSpeed", SPVec4(SPGetVector(Spec, "DistortionMap_TillingRG_SpeedBA", 4.0f, 2.0f, 0.06f, 0.15f)));
	float FireStrengthLight = SPGetScalar(Spec, "Fire Strength in Light", 1.0f);
	float FireStrengthShade = SPGetScalar(Spec, "Fire Strength in Shade", 1.0f);
	if (Spec->MasterKind == ESPMasterKind::HairFire && !Spec->GetScalar("Fire Strength in Light", FireStrengthLight) &&
		!Spec->GetScalar("Fire Strength in Shade", FireStrengthShade))
	{
		float HairFire = SPGetScalar(Spec, "Fire", 0.03f);
		FireStrengthLight = HairFire;
		FireStrengthShade = HairFire;
	}
	shader.SetUniform("spFireStrength", SPVec4(
		FireStrengthLight,
		FireStrengthShade,
		SPGetScalar(Spec, "Fire_Emissive", 1.0f),
		SPGetScalar(Spec, "Fire Tranform Speed", 0.1f)));
	shader.SetUniform("spDistortStrength", SPVec4(
		SPGetScalar(Spec, "Distortion X Strength", 0.1f),
		SPGetScalar(Spec, "Distortion Y Strength", 0.5f), 0.0f, 0.0f));

	shader.SetUniform("spWetParams", SPVec4(
		SPGetScalar(Spec, "Wet Roughness", 0.6f),
		SPGetScalar(Spec, "Drop Scale", 0.12f),
		SPGetScalar(Spec, "Drop Distortion", 0.0f),
		SPGetScalar(Spec, "Drop Random Mask", 0.5f)));
	shader.SetUniform("spDropTile", SPVec4(SPGetVector(Spec, "Drop Tilling&Offset", 1.0f, 1.0f, 0.0f, 0.0f)));
	shader.SetUniform("spDripsTile", SPVec4(SPGetVector(Spec, "Drips Tilling&Offset", 1.0f, 1.0f, 0.0f, 0.0f)));
	shader.SetUniform("spTrailSize", SPVec4(SPGetVector(Spec, "Trail Size", 1.0f, 1.0f, 0.0f, 0.0f)));

	shader.SetUniform("spGlitterParams", SPVec4(
		SPGetScalar(Spec, "Glitter Strength", 5.0f),
		SPGetScalar(Spec, "Glitter Highlight Strength", 10.0f),
		SPGetScalar(Spec, "Glitter1 Scale", 0.25f),
		SPGetScalar(Spec, "Glitter1 Smooth", 0.15f)));
	shader.SetUniform("spGlitterAnim", SPVec4(
		SPGetScalar(Spec, "Glitter1 Speed", 0.25f),
		SPGetScalar(Spec, "Glitter1 Seed", 10.0f),
		SPGetScalar(Spec, "Glitter1 Camera Speed", 0.25f),
		SPGetScalar(Spec, "Glitter Fade Starting Point", 2.0f)));
	shader.SetUniform("spGlitterTile", SPVec4(SPGetVector(Spec, "Glitter1 Tilling&Offset", 150.0f, 150.0f, 0.0f, 0.0f)));
	shader.SetUniform("spGlitterColor", SPVec4(SPGetVector(Spec, "Glitter Color1", 1.0f, 0.6f, 0.2f, 1.0f)));

	shader.SetUniform("spAnisoParams", SPVec4(
		SPGetScalar(Spec, "Aniso Roughness", 0.75f),
		SPGetScalar(Spec, "Aniso Dirction", -0.5f),
		SPGetScalar(Spec, "Aniso Roughness2", 0.6f),
		SPGetScalar(Spec, "Aniso Dirction2", 0.4f)));
	shader.SetUniform("spAnisoParams2", SPVec4(
		SPGetScalar(Spec, "AnisotropyHighLight02 Intensity", 1.5f),
		SPGetScalar(Spec, "AnisotropyHighLight02 Offset", 0.05f),
		SPGetScalar(Spec, "Aniso BaseColor Blend", 0.5f),
		SPGetScalar(Spec, "Aniso Nomral Map Strength", 5.0f)));
	shader.SetUniform("spAnisoColor1", SPVec4(SPGetVector(Spec, "AnisotropyHighLight01 Color", 1.0f, 0.837125f, 0.762163f, 1.0f)));
	shader.SetUniform("spAnisoColor2", SPVec4(SPGetVector(Spec, "AnisotropyHighLight02 Color", 0.904661f, 0.714404f, 0.683699f, 1.0f)));

	shader.SetUniform("spHairParams", SPVec4(
		SPGetScalar(Spec, "Is Hair", Spec->MasterKind == ESPMasterKind::NewHair || Spec->MasterKind == ESPMasterKind::HairFire ? 1.0f : 0.0f),
		SPGetScalar(Spec, "GradientAlpha", 0.75f),
		SPGetScalar(Spec, "GradientMul", 1.5f),
		SPGetScalar(Spec, "GradientPow", 0.5f)));
	shader.SetUniform("spHairGradientTop", SPVec4(SPGetVector(Spec, "GradientTopColor", 5.0f, 3.48254f, 0.056198f, 1.0f)));
	shader.SetUniform("spHairGradientBottom", SPVec4(SPGetVector(Spec, "GradientBottomColor", 2.0f, 0.4f, 0.0f, 1.0f)));
	shader.SetUniform("spHairInsideColor", SPVec4(SPGetVector(Spec, "InsideColor", 1.0f, 0.630099f, 0.260197f, 1.0f)));
	shader.SetUniform("spHighFire", SPVec4(SPGetVector(Spec, "HighFire", 6.0f, 3.14062f, 0.28125f, 1.0f)));
	shader.SetUniform("spMiddleFire", SPVec4(SPGetVector(Spec, "MiddleFire", 5.0f, 2.1875f, 0.78125f, 1.0f)));

	shader.SetUniform("spMatcapParams", SPVec4(
		SPGetScalar(Spec, "Matcap Intensity", 0.8f),
		SPGetScalar(Spec, "Matcap Base2 Ratio", 0.45f),
		SPGetScalar(Spec, "Matcap NormalMap Distortion", 0.8f),
		SPGetScalar(Spec, "Matcap Shadow Intensity", 0.5f)));
	shader.SetUniform("spRimShadow", SPVec4(
		SPGetScalar(Spec, "RimLight Width", 0.0f),
		SPGetScalar(Spec, "Shadow Intensity", 0.8f),
		SPGetScalar(Spec, "Shadow Specular Intensity", 0.5f),
		SPGetScalar(Spec, "OpacityStrength", 1.0f)));
	shader.SetUniform("spFaceParams", SPVec4(
		SPGetScalar(Spec, "OffsetShadow CenterFade Intensity", 0.1f),
		SPGetScalar(Spec, "OffsetShadow CenterFade Range", 0.2728f),
		SPGetScalar(Spec, "OffsetShadow CenterFade Smooth", 0.5f),
		SPGetScalar(Spec, "OffsetShadow Vertically Offset(Hair Only)", 0.003f)));

	FLinearColor Emissive;
	Emissive.Set(0.0f, 0.0f, 0.0f, 0.0f);
	if (Spec->GetVector("Emissive Color", Emissive) || Spec->GetVector("Emissive", Emissive))
		Emissive.A = 1.0f;
	shader.SetUniform("spEmissiveColor", SPVec4(Emissive));

	// GeneralReactor / FlowLight energy material (e.g. Munin Body01_C).
	FLinearColor ReactorBase = SPGetVector(Spec, "Base Color", 0.0f, 0.0f, 0.0f, 1.0f);
	FLinearColor ReactorEdge = SPGetVector(Spec, "Edge Color Tint", 0.0f, 0.0f, 0.0f, 1.0f);
	FLinearColor ReactorCenter = SPGetVector(Spec, "Center Color Tint", 0.37f, 0.33f, 1.0f, 1.0f);
	FLinearColor ReactorFlowTint;
	if (!Spec->GetVector("FlowLightColor", ReactorFlowTint))
		ReactorFlowTint = ReactorCenter;
	FLinearColor ReactorTile = SPGetVector(Spec, "Central Tex Tilling and Offset", 0.0f, 0.0f, 0.5f, 0.5f);
	float ReactorIntensity = SPGetScalar(Spec, "Central Tex Total Intensity", 3.0f);
	float ReactorRefraction = SPGetScalar(Spec, "Refraction Strength", 1.0f);
	shader.SetUniform("spReactorBaseColor", SPVec4(ReactorBase));
	shader.SetUniform("spReactorEdgeColor", SPVec4(ReactorEdge));
	shader.SetUniform("spReactorCenterColor", SPVec4(ReactorCenter));
	shader.SetUniform("spReactorFlowTint", SPVec4(ReactorFlowTint));
	shader.SetUniform("spReactorCentralTile", SPVec4(ReactorTile));
	shader.SetUniform("spReactorParams", SPVec4(
		ReactorIntensity, ReactorRefraction, max(ReactorIntensity * 0.5f, 0.5f), 1.0f));

	return true;

	unguard;
}

// -----------------------------------------------------------------------------
// Wuthering Waves material shader support
// -----------------------------------------------------------------------------

static bool WuWaGetSwitch(const FSPMaterialSpec* Spec, const char* Name, bool Default)
{
	bool Value;
	if (Spec && Spec->GetSwitch(Name, Value)) return Value;
	return Default;
}

static bool GL_WuWaShader(CShader& shader, CMaterialParams& Params)
{
	guard(GL_WuWaShader);

	const FSPMaterialSpec* Spec = Params.SP;
	if (!Spec || Spec->ShaderFailed) return false;

	EWuWaFamily Family = Spec->WuWaFamily;
	if (Family == EWuWaFamily::Unknown) Family = WuWaClassifyFamily(*Spec);
	// Effect materials mirror the Blender effect graph: no normal map, PBR, ramp,
	// matcap, hair or face features; only base color, FxMap emission and scrolling.
	bool bEffect = (Family == EWuWaFamily::Effect);

	int MaxUnits = SPGetMaxTextureImageUnits();
	FSPTexturePlan Plan;
	SPPlanFixedRole(Plan, Spec, ESPTextureRole::BaseMap, 0, MaxUnits);
	if (!bEffect)
		SPPlanFixedRole(Plan, Spec, ESPTextureRole::NormalMap, 1, MaxUnits);

	int NextUnit = bEffect ? 1 : 2;
	static const ESPTextureRole EffectRoles[] =
	{
		ESPTextureRole::FxMap, ESPTextureRole::DetailMap, ESPTextureRole::NoiseMask,
	};
	static const ESPTextureRole OptionalRoles[] =
	{
		ESPTextureRole::Ramp, ESPTextureRole::RegionId, ESPTextureRole::TypeMask,
		ESPTextureRole::SignalMask, ESPTextureRole::Matcap, ESPTextureRole::HairUv,
		ESPTextureRole::EyeEm, ESPTextureRole::EyeHighlight, ESPTextureRole::FxMap,
		ESPTextureRole::SecondMap, ESPTextureRole::NoiseMask, ESPTextureRole::DetailMap,
		ESPTextureRole::DissolveMap,
	};
	const ESPTextureRole* Roles = bEffect ? EffectRoles : OptionalRoles;
	int RoleCount = bEffect ? ARRAY_COUNT(EffectRoles) : ARRAY_COUNT(OptionalRoles);
	for (int i = 0; i < RoleCount; i++)
	{
		if (NextUnit >= MaxUnits) break;
		SPPlanOptionalRole(Plan, Spec, Roles[i], NextUnit, MaxUnits);
	}

#define WUWA_UNIT(role) (Plan.Unit[(int)ESPTextureRole::role])
	bool HasBase = WUWA_UNIT(BaseMap) >= 0;
	bool HasNormal = WUWA_UNIT(NormalMap) >= 0;
	bool HasRamp = WUWA_UNIT(Ramp) >= 0;
	bool HasRegion = WUWA_UNIT(RegionId) >= 0;
	bool HasTypeMask = WUWA_UNIT(TypeMask) >= 0;
	bool HasSignal = WUWA_UNIT(SignalMask) >= 0;
	bool HasMatcap = WUWA_UNIT(Matcap) >= 0;
	bool HasHairUv = WUWA_UNIT(HairUv) >= 0;
	bool HasEyeEm = WUWA_UNIT(EyeEm) >= 0;
	bool HasEyeHi = WUWA_UNIT(EyeHighlight) >= 0;
	bool HasFx = WUWA_UNIT(FxMap) >= 0;
	bool HasSecond = WUWA_UNIT(SecondMap) >= 0;
	bool HasNoise = WUWA_UNIT(NoiseMask) >= 0;
	bool HasDetail = WUWA_UNIT(DetailMap) >= 0;
	bool HasDissolve = WUWA_UNIT(DissolveMap) >= 0;
#undef WUWA_UNIT

	SPBindRoleTexture(Plan, Spec, ESPTextureRole::BaseMap, SPFB_White);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::NormalMap, SPFB_FlatNormal);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::Ramp, SPFB_Gray);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::RegionId, SPFB_White);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::TypeMask, SPFB_White);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::SignalMask, SPFB_White);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::Matcap, SPFB_Black);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::HairUv, SPFB_Gray);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::EyeEm, SPFB_Black);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::EyeHighlight, SPFB_Black);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::FxMap, SPFB_Black);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::SecondMap, SPFB_White);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::NoiseMask, SPFB_White);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::DetailMap, SPFB_Gray);
	SPBindRoleTexture(Plan, Spec, ESPTextureRole::DissolveMap, SPFB_White);
	glActiveTexture(GL_TEXTURE0);

	bool bMasked = Spec->bIsMasked || Spec->BlendMode == BLEND_Masked;
	bool bTranslucent = !bMasked && Spec->BlendMode != BLEND_Opaque;
	bool bUsePBR = WuWaGetSwitch(Spec, "UsePBR", false);
	bool bRamp = WuWaGetSwitch(Spec, "UseRampColor", true);
	bool bMatcap = WuWaGetSwitch(Spec, "UseMatCap", true);
	bool bTypeMask = WuWaGetSwitch(Spec, "UseTypeMask", false);
	bool bUseSDFShadow = WuWaGetSwitch(Spec, "UseSDFShadow", false);
	// Shared formula gating: hair features for hair family, or role fallback only
	// for a genuine non-placeholder HairUv + _HM/HairMask (never Face/other
	// non-hair families with inherited root defaults such as SDF SignalMask).
	// Face features use face family or SignalMask + UseSDFShadow.
	bool bHairFeatures = WuWaHairFeaturesEnabled(*Spec, Family, HasHairUv, HasSignal);
	bool bFaceFeatures = !bEffect && (Family == EWuWaFamily::Face || (HasSignal && bUseSDFShadow));

	FLinearColor Emissive;
	Emissive.Set(0.0f, 0.0f, 0.0f, 0.0f);
	bool HasEmissive = Spec->GetVector("EmissiveColor", Emissive);
	if (!HasEmissive) HasEmissive = Spec->GetVector("Emissive", Emissive);
	if (HasEmissive) Emissive.A = 1.0f;

	if (!shader.IsValid())
	{
		char defines[4096];
		defines[0] = 0;
#define WUWA_DEFINE(cond, name) if (cond) SPAddDefine(ARRAY_ARG(defines), name)
		WUWA_DEFINE(HasBase, "WUWA_HAS_BASE");
		WUWA_DEFINE(HasNormal, "WUWA_HAS_NORMAL");
		WUWA_DEFINE(HasNormal && bUsePBR, "WUWA_HAS_PBR");
		WUWA_DEFINE(HasRamp, "WUWA_HAS_RAMP");
		WUWA_DEFINE(HasRegion, "WUWA_HAS_REGION");
		WUWA_DEFINE(HasTypeMask, "WUWA_HAS_TYPEMASK");
		WUWA_DEFINE(HasSignal, "WUWA_HAS_SIGNAL");
		WUWA_DEFINE(HasHairUv, "WUWA_HAS_HAIRUV");
		WUWA_DEFINE(HasEyeEm, "WUWA_HAS_EYEEM");
		WUWA_DEFINE(HasEyeHi, "WUWA_HAS_EYEHI");
		WUWA_DEFINE(HasMatcap, "WUWA_HAS_MATCAP");
		WUWA_DEFINE(HasFx, "WUWA_HAS_FX");
		WUWA_DEFINE(HasSecond, "WUWA_HAS_SECOND");
		WUWA_DEFINE(HasNoise, "WUWA_HAS_NOISE");
		WUWA_DEFINE(HasDetail, "WUWA_HAS_DETAIL");
		WUWA_DEFINE(HasDissolve, "WUWA_HAS_DISSOLVE");
		WUWA_DEFINE(Family == EWuWaFamily::Body, "WUWA_IS_BODY");
		WUWA_DEFINE(Family == EWuWaFamily::Hair, "WUWA_IS_HAIR");
		WUWA_DEFINE(Family == EWuWaFamily::Face, "WUWA_IS_FACE");
		WUWA_DEFINE(Family == EWuWaFamily::Eye, "WUWA_IS_EYE");
		WUWA_DEFINE(bHairFeatures, "WUWA_HAIR_FEATURES");
		WUWA_DEFINE(bFaceFeatures, "WUWA_FACE_FEATURES");
		WUWA_DEFINE(Family == EWuWaFamily::Effect, "WUWA_IS_EFFECT");
		WUWA_DEFINE(Family == EWuWaFamily::Outline, "WUWA_IS_OUTLINE");
		WUWA_DEFINE(Family == EWuWaFamily::Stencil, "WUWA_IS_STENCIL");
		WUWA_DEFINE(bMasked, "WUWA_MASKED");
		WUWA_DEFINE(bTranslucent, "WUWA_TRANSLUCENT");
		WUWA_DEFINE(Spec->bTwoSided, "WUWA_TWO_SIDED");
		WUWA_DEFINE(bRamp, "WUWA_USE_RAMP_COLOR");
		WUWA_DEFINE(bMatcap, "WUWA_USE_MATCAP");
		WUWA_DEFINE(bTypeMask, "WUWA_USE_TYPEMASK");
		WUWA_DEFINE(HasEmissive, "WUWA_HAS_EMISSIVE");
#undef WUWA_DEFINE
		if (!GL_TryMakeShader(shader, WuWa_ush, defines, "WuWa"))
		{
			Spec->ShaderFailed = true;
			appPrintf("WARNING: WuWa shader failed for %s, falling back to legacy shader\n", *Spec->Name);
			return false;
		}
	}

	shader.Use();
	shader.SetUniform("lightingMode", GLightingMode);
	shader.SetUniform("lightIntensity", GLightIntensity);
	shader.SetUniform("hdriKeyDir", GetHDRIKeyDirection());
	shader.SetUniform("wuwaLightDir", GetHDRIKeyDirection());

	if (GWuWaTimeBase == 0) GWuWaTimeBase = appMilliseconds();
	float Time = (float)(unsigned)(appMilliseconds() - GWuWaTimeBase) * 0.001f;
	shader.SetUniform("wuwaTime", Time);

	int Unit;
#define WUWA_SET_SAMPLER(role, name) if ((Unit = Plan.Unit[(int)ESPTextureRole::role]) >= 0) shader.SetUniform(name, Unit)
	WUWA_SET_SAMPLER(BaseMap, "wuwaBaseTex");
	WUWA_SET_SAMPLER(NormalMap, "wuwaNormalTex");
	WUWA_SET_SAMPLER(Ramp, "wuwaRampTex");
	WUWA_SET_SAMPLER(RegionId, "wuwaRegionIdTex");
	WUWA_SET_SAMPLER(TypeMask, "wuwaTypeMaskTex");
	WUWA_SET_SAMPLER(SignalMask, "wuwaSignalTex");
	WUWA_SET_SAMPLER(HairUv, "wuwaHairUvTex");
	WUWA_SET_SAMPLER(EyeEm, "wuwaEyeEmTex");
	WUWA_SET_SAMPLER(EyeHighlight, "wuwaEyeHiTex");
	WUWA_SET_SAMPLER(Matcap, "wuwaMatcapTex");
	WUWA_SET_SAMPLER(SecondMap, "wuwaSecondTex");
	WUWA_SET_SAMPLER(NoiseMask, "wuwaNoiseTex");
	WUWA_SET_SAMPLER(FxMap, "wuwaFxTex");
	WUWA_SET_SAMPLER(DetailMap, "wuwaDetailTex");
	WUWA_SET_SAMPLER(DissolveMap, "wuwaDissolveTex");
#undef WUWA_SET_SAMPLER

	float Clip = Spec->OpacityMaskClipValue;
	if (Clip < 0.0f) Clip = 0.0f;
	if (Clip > 1.0f) Clip = 1.0f;
	// WuWa _D alpha content is often ~0.4 (with 0 in UV padding). Clipping at the
	// nominal 0.333 threshold makes bilinear/mipmap edge samples transparent and
	// erodes garment/collar edges. Keep only a near-zero cutoff so real padding
	// stays hidden without clipping opaque texels.
	if (Clip > 0.02f) Clip = 0.02f;
	shader.SetUniform("wuwaClip", Clip);

	float Opacity;
	if (!Spec->GetScalar("OpacityIntensity", Opacity))
		Opacity = SPGetScalar(Spec, "OpacityStrength", 1.0f);
	shader.SetUniform("wuwaOpacity", Opacity);

	shader.SetUniform("wuwaPbrRate", SPGetScalar(Spec, "PBRRateIntensity", 1.0f));
	shader.SetUniform("wuwaSpecularColor", SPVec4(SPGetVector(Spec, "PBRSpecularColor", 1.0f, 1.0f, 1.0f, 1.0f)));

	float Metallic = 0.0f;
	float Roughness = 0.55f;
	float AO = 1.0f;
	Spec->GetScalar("Metallic", Metallic);
	Spec->GetScalar("Roughness", Roughness);
	if (!Spec->GetScalar("Ambient Occlusion", AO)) Spec->GetScalar("AO", AO);
	float Specular = SPGetScalar(Spec, "Specular", 0.2f);
	if (bEffect)
	{
		// Blender effect graphs leave Principled Metallic/Roughness/AO at defaults.
		Metallic = 0.0f;
		Roughness = 0.5f;
		AO = 1.0f;
	}
	shader.SetUniform("wuwaPbrFallback", SPVec4(Metallic, Roughness, AO, Specular * 5.0f));

	shader.SetUniform("wuwaRampInt", SPGetScalar(Spec, "RampInt", 0.3f));
	shader.SetUniform("wuwaRampIndex", SPGetScalar(Spec, "RampIndex", 0.0f));
	float RampIds[4] = { -999.0f, -999.0f, -999.0f, -999.0f };
	float RampId4 = -999.0f;
	for (int i = 0; i < 5; i++)
	{
		char Name[32];
		appSprintf(ARRAY_ARG(Name), "%d_RampID", i);
		float Value;
		if (Spec->GetScalar(Name, Value))
		{
			if (i < 4) RampIds[i] = Value;
			else RampId4 = Value;
		}
	}
	shader.SetUniform("wuwaRampIds", SPVec4(RampIds[0], RampIds[1], RampIds[2], RampIds[3]));
	shader.SetUniform("wuwaRampId4", RampId4);

	shader.SetUniform("wuwaMatcapColor", SPVec4(SPGetVector(Spec, "MatcapColor", 1.0f, 1.0f, 1.0f, 1.0f)));
	shader.SetUniform("wuwaMatcapParams", SPVec4(
		SPGetScalar(Spec, "NonMetallicMatCapInt", 0.0f),
		SPGetScalar(Spec, "MetalMatCapInt", 0.0f), 0.0f, 0.0f));

	shader.SetUniform("wuwaBaseColorTint", SPVec4(SPGetVector(Spec, "BaseColorTint", 1.0f, 1.0f, 1.0f, 1.0f)));
	FLinearColor BaseFallback;
	if (bEffect)
	{
		// Effect base fallback order: EmissiveColor -> Emissive alias -> BaseColor -> neutral 0.8.
		if (!Spec->GetVector("EmissiveColor", BaseFallback) &&
			!Spec->GetVector("Emissive", BaseFallback))
		{
			if (!Spec->GetVector("BaseColor", BaseFallback))
				BaseFallback.Set(0.8f, 0.8f, 0.8f, 1.0f);
		}
	}
	else if (!Spec->GetVector("BaseColorTint", BaseFallback))
	{
		if (!Spec->GetVector("BaseColor", BaseFallback))
			BaseFallback.Set(0.8f, 0.8f, 0.8f, 1.0f);
	}
	shader.SetUniform("wuwaBaseFallback", SPVec4(BaseFallback));

	shader.SetUniform("wuwaShadowWidth", SPGetScalar(Spec, "ShadowWidth", 0.5f));
	shader.SetUniform("wuwaShadowProcess", SPGetScalar(Spec, "ShadowProcess", 0.5f));
	shader.SetUniform("wuwaEmissiveColor", SPVec4(Emissive));

	// Secondary family features (hair, face, eye, effects).
	shader.SetUniform("wuwaSdfSmoothness", SPGetScalar(Spec, "SDFSmoothness", 0.001f));
	shader.SetUniform("wuwaSdfColor", SPVec4(SPGetVector(Spec, "SDFColor", 0.0f, 0.0f, 0.0f, 1.0f)));
	shader.SetUniform("wuwaExtraShadowColor", SPVec4(SPGetVector(Spec, "ExtraShadowColor", 0.4f, 0.4f, 0.4f, 1.0f)));
	FLinearColor EmissionColor;
	EmissionColor.Set(0.0f, 0.0f, 0.0f, 0.0f);
	if (Spec->GetVector("EmissionColor", EmissionColor)) EmissionColor.A = 1.0f;
	shader.SetUniform("wuwaEmissionColor", SPVec4(EmissionColor));
	shader.SetUniform("wuwaLightEmissive", SPGetScalar(Spec, "LightEmissiveInt", 1.0f));
	shader.SetUniform("wuwaEmissiveStrength", SPGetScalar(Spec, "EmissiveStrength", 1.0f));
	shader.SetUniform("wuwaTimeScale", SPVec4(
		SPGetScalar(Spec, "timeScaleR", 0.0f),
		SPGetScalar(Spec, "timeScaleG", 0.0f), 0.0f, 0.0f));
	float HairGradient;
	if (!Spec->GetScalar("UseHairColorGradient", HairGradient))
		HairGradient = WuWaGetSwitch(Spec, "UseHairColorGradient", false) ? 1.0f : 0.0f;
	shader.SetUniform("wuwaHairGradient", HairGradient);

	return true;

	unguard;
}

void GL_NormalmapShader(CShader &shader, CMaterialParams &Params)
{
	guard(GL_NormalmapShader);

	if (Params.SP)
	{
		if (Params.SP->MasterKind == ESPMasterKind::Wuwa)
		{
			if (GL_WuWaShader(shader, Params)) return;
			Params.SP->ShaderFailed = true;
		}
		else if (GL_SilverPalaceShader(shader, Params)) return;
	}

	const char *subst[10];
	char  defines[512];
	defines[0] = 0;

	enum
	{
		I_Diffuse = 0,
		I_Normal,
		I_Specular,
		I_SpecularPower,
		I_Opacity,
		I_Emissive,
		I_Cube,
		I_Mask,
	};

	static const char *maskChannel[] =
	{
		"0.0",									// TC_NONE - bad, should not be used
		"texture2D(maskTex, TexCoord).r",		// TC_R
		"texture2D(maskTex, TexCoord).g",		// TC_G
		"texture2D(maskTex, TexCoord).b",		// TC_B
		"texture2D(maskTex, TexCoord).a",		// TC_A
		"(1.0-texture2D(maskTex, TexCoord).a)",	// TC_MA
	};

#define ADD_DEFINE(name)	appStrcatn(ARRAY_ARG(defines), "#define " name "\n")

	// diffuse
	glActiveTexture(GL_TEXTURE0);	// used for BindDefaultMaterial() too
	bool bHasDiffuse = false;
	if (Params.Diffuse && Params.Diffuse->Bind())
	{
		bHasDiffuse = true;
		DBG("Diffuse  : %s", Params.Diffuse->Name);
		ADD_DEFINE("DIFFUSE 1");
	}
	else if (!Params.Cube)
	{
		if (!DefaultUTexture) GetDefaultTexNum();
		DefaultUTexture->Bind();
		ADD_DEFINE("DIFFUSE 1");
	}

	// normal
	const char* normalUnpackExpr = "";
	if (Params.Normal)	//!! reimplement ! plus, check for correct normalmap texture (VTC texture compression etc ...)
	{
		DBG("Normal   : %s", Params.Normal->Name);
		glActiveTexture(GL_TEXTURE0 + I_Normal);
		if (!Params.Normal->Bind())
			Params.Normal = NULL;
		else
			normalUnpackExpr = Params.Normal->NormalUnpackExpr ? Params.Normal->NormalUnpackExpr : "";
	}

	// specular
	const char *specularExpr = "vec3(0.0)"; //?? vec3(specular)
	if (Params.Specular)
	{
		DBG("Specular : %s", Params.Specular->Name);
		glActiveTexture(GL_TEXTURE0 + I_Specular);
		if (Params.Specular->Bind())
			specularExpr = va("texture2D(specTex, TexCoord).%s * vec3(specular) * 1.5", !Params.SpecularFromAlpha ? "rgb" : "a");
	}
	else if (Params.SpecPower)
	{
		//todo: refactor at shader level, make a special function for PBR material, so no multiple texture2D will be used
		// No specular color, but has specular power - use diffuse or white color (e.g. happens with UE4)
		glActiveTexture(GL_TEXTURE0 + I_SpecularPower);
		if (bHasDiffuse && Params.PBRMaterial && Params.SpecPower->Bind())
		{
			// Ideally should analyze metalness: when metallic=1, reflect environment (white) color. When
			// metallic=0, reflect material's diffuse color.
			specularExpr = "(GetMaterialDiffuseColor(TexCoord).rgb * texture2D(spPowTex, TexCoord).r * 0.08 + vec3(0.04))";
		}
		else
		{
			specularExpr = "vec3(0.04)";
		}
	}
	// specular power
	const char *specPowerExpr = "gl_FrontMaterial.shininess";
	if (Params.SpecPower)
	{
		DBG("SpecPower: %s", Params.SpecPower->Name);
		glActiveTexture(GL_TEXTURE0 + I_SpecularPower);
		if (Params.SpecPower->Bind())
		{
			if (!Params.PBRMaterial)
				specPowerExpr = "texture2D(spPowTex, TexCoord).g * 100.0 + 5.0";
			else
				specPowerExpr = "(2.0 / pow(texture2D(spPowTex, TexCoord).r, 4.0) - 2.0) * gl_FrontMaterial.shininess / 10.0";
		}
	}

	// opacity mask
	const char *opacityExpr = "1.0";
	if (Params.Opacity)
	{
		DBG("Opacity  : %s", Params.Opacity->Name);
		glActiveTexture(GL_TEXTURE0 + I_Opacity);
		if (Params.Opacity->Bind())
			opacityExpr = va("texture2D(opacTex, TexCoord).%s", !Params.OpacityFromAlpha ? "r" : "a");
	}
#if UNREAL4
	else if (Params.Diffuse && Params.OpacityFromAlpha)
	{
		// In UE4+, diffuse/albedo texture alpha is used for roughness, metallic, cavity, or layer masks,
		// never opacity unless explicitly designated by OpacityFromAlpha.
		DBG("Opacity from diffuse");
		opacityExpr = va("texture2D(diffTex, TexCoord).a");
	}
	else
	{
		// No opacity texture: disable OpenGL alpha test so opaque meshes with BLEND_Masked parent
		// materials are not clipped by arbitrary texture alpha channels.
		glDisable(GL_ALPHA_TEST);
	}
#else
	else if (Params.Diffuse)
	{
		DBG("Opacity from diffuse");
		opacityExpr = va("texture2D(diffTex, TexCoord).a");
	}
#endif

	// emission
	const char *emissExpr = "vec3(0.0)";
	if (Params.Emissive)
	{
		DBG("Emissive : %s", Params.Emissive->Name);
		glActiveTexture(GL_TEXTURE0 + I_Emissive);
		if (Params.Emissive->Bind())
		{
			ADD_DEFINE("EMISSIVE 1");
			emissExpr = va("vec3(%g,%g,%g) * texture2D(emisTex, TexCoord).g * 2.0",
				Params.EmissiveColor.R, Params.EmissiveColor.G, Params.EmissiveColor.B
			);
		}
	}

	// cubemap
	const char *cubeExpr = "vec3(0.0)";
	const char *cubeMaskExpr = "1.0";
	if (Params.Cube)
	{
		DBG("Cubemap  : %s", Params.Cube->Name);
		glActiveTexture(GL_TEXTURE0 + I_Cube);
		if (Params.Cube->Bind())
		{
			ADD_DEFINE("CUBE 1");
			if (Params.Emissive)
			{
				// use emissive as cubemap mask
				cubeMaskExpr = "texture2D(emisTex, TexCoord).g";
				emissExpr = "vec3(0.0)";
			}
			else
			{
				cubeExpr = "textureCube(cubeTex, TexCoord).rgb";
			}
		}
	}

	// mask
	if (Params.Mask)
	{
		DBG("Mask     : %s", Params.Mask->Name);
		glActiveTexture(GL_TEXTURE0 + I_Mask);
		if (Params.Mask->Bind())
		{
			// channels
			if (Params.EmissiveChannel)
			{
				emissExpr = va("vec3(%g,%g,%g) * %s * 2.0",
					Params.EmissiveColor.R, Params.EmissiveColor.G, Params.EmissiveColor.B,
					maskChannel[Params.EmissiveChannel]
				);
				ADD_DEFINE("EMISSIVE 1");
			}
			if (Params.SpecularMaskChannel)
				specularExpr  = va("vec3(%s)", maskChannel[Params.SpecularMaskChannel]);
			if (Params.SpecularPowerChannel)
				specPowerExpr = va("%s * 100.0 + 5.0", maskChannel[Params.SpecularPowerChannel]);
			if (Params.CubemapMaskChannel)
				cubeMaskExpr = maskChannel[Params.CubemapMaskChannel];
		}
	}

	//!! NOTE: Specular and SpecPower are scaled by const to improve visual; should be scaled by parameters from material
	subst[0] = Params.Normal ? "texture2D(normTex, TexCoord).rgb * 2.0 - 1.0" : "vec3(0.0, 0.0, 1.0)";
	subst[1] = specularExpr;
	subst[2] = specPowerExpr;
	subst[3] = opacityExpr;
	subst[4] = emissExpr;
	subst[5] = cubeExpr;
	subst[6] = cubeMaskExpr;
	subst[7] = normalUnpackExpr;
	// finalize paramerers and make shader
	subst[8] = NULL;

	if (Params.bUseMobileSpecular)
	{
		static const char* mobileSpecExpr[] = {				// EMobileSpecularMask values
			"vec3(1.0)",									// MSM_Constant
			"texture2D(diffTex, TexCoord).rgb * 2.0",		// MSM_Luminance
			"texture2D(diffTex, TexCoord).r * vec3(2.0)",	// MSM_DiffuseRed
			"texture2D(diffTex, TexCoord).g * vec3(2.0)",	// MSM_DiffuseGreen
			"texture2D(diffTex, TexCoord).b * vec3(2.0)",	// MSM_DiffuseBlue
			"texture2D(diffTex, TexCoord).a * vec3(2.0)",	// MSM_DiffuseAlpha
			"texture2D(opacTex, TexCoord).rgb * 2.0",		// MSM_MaskTextureRGB
			"texture2D(opacTex, TexCoord).r * vec3(2.0)",	// MSM_MaskTextureRed
			"texture2D(opacTex, TexCoord).g * vec3(2.0)",	// MSM_MaskTextureGreen
			"texture2D(opacTex, TexCoord).b * vec3(2.0)",	// MSM_MaskTextureBlue
			"texture2D(opacTex, TexCoord).a * vec3(2.0)",	// MSM_MaskTextureAlpha
		};
		// TODO: check presence of textures used in a shader (diffTex and opacTex)
		subst[1] = mobileSpecExpr[Params.MobileSpecularMask];
		subst[2] = va("%f * 1.0", Params.MobileSpecularPower);	//??
	}

	glActiveTexture(GL_TEXTURE0);

	//?? should check IsValid before preparing params above (they're needed only once)
	//?? (but this will not allow SHOW_SHADER_PARAMS to work)
	if (!shader.IsValid())
	{
		PROFILE_SHADER(appResetProfiler());
		shader.Make(Normal_ush, defines, subst);
		PROFILE_SHADER(appPrintf("Compiled shader\n"); appPrintProfiler());
	}
	shader.Use();

	shader.SetUniform("diffTex",  I_Diffuse);
	shader.SetUniform("normTex",  I_Normal);
	shader.SetUniform("specTex",  I_Specular);
	shader.SetUniform("spPowTex", I_SpecularPower);
	shader.SetUniform("opacTex",  I_Opacity);
	shader.SetUniform("emisTex",  I_Emissive);
	shader.SetUniform("cubeTex",  I_Cube);
	shader.SetUniform("maskTex",  I_Mask);
	shader.SetUniform("lightingMode", GLightingMode);
	shader.SetUniform("lightIntensity", GLightIntensity);
	shader.SetUniform("hdriKeyDir", GetHDRIKeyDirection());

	unguard;
}


void UUnrealMaterial::Lock()
{
	LockCount++;

//	appPrintf("Lock(%d) %s\n", LockCount, Name);

	if (!IsTexture() && LockCount == 1)
	{
		// material
		TArray<UUnrealMaterial*> Textures;
		AppendReferencedTextures(Textures);
		for (int i = 0; i < Textures.Num(); i++)
			Textures[i]->Lock();
	}
}

void UUnrealMaterial::Unlock()
{
	assert(LockCount > 0);
//	appPrintf("Unlock(%d) %s\n", LockCount-1, Name);
	if (--LockCount > 0) return;


	if (IsTexture())
	{
		Release();
	}
	else
	{
		// material
		TArray<UUnrealMaterial*> Textures;
		AppendReferencedTextures(Textures);
		for (int i = 0; i < Textures.Num(); i++)
			Textures[i]->Unlock();
	}
}

void UUnrealMaterial::Release()
{
	guard(UUnrealMaterial::Release);
#if USE_GLSL
	GLShader.Release();
#endif
	DrawTimestamp = 0;
	unguard;
}


void UUnrealMaterial::SetMaterial()
{
	guard(UUnrealMaterial::SetMaterial);

	SetupGL();

	CMaterialParams Params;
	GetParams(Params);

	if (Params.IsNull() && Params.SP == NULL)
	{
		BindDefaultMaterial();
		return;
	}

#if USE_GLSL
	if (GUseGLSL)
	{
		if (Params.Diffuse == this)
		{
			// simple texture
			if (Params.Diffuse->Bind())
				GL_UseGenericShader(GS_Textured);
			else
				BindDefaultMaterial();
		}
		else
		{
			DBG(S_BLUE"---- %s %s ----", GetClassName(), Name);
			GL_NormalmapShader(GLShader, Params);
		}
	}
	else
#endif // USE_GLSL
	{
		if (!Params.Diffuse || !Params.Diffuse->Bind())
			BindDefaultMaterial();
	}

	unguardf("%s", Name);
}


void UUnrealMaterial::AppendReferencedTextures(TArray<UUnrealMaterial*>& OutTextures, bool onlyRendered) const
{
	guard(UUnrealMaterial::AppendReferencedTextures);

	CMaterialParams Params;
	GetParams(Params);
	Params.AppendAllTextures(OutTextures);

	unguard;
}


void UUnrealMaterial::SetupGL()
{
	glDisable(GL_BLEND);
	glDisable(GL_ALPHA_TEST);
}


void UMaterialWithPolyFlags::SetupGL()
{
	Super::SetupGL();
	if (Material) Material->SetupGL();

	// twosided material
	if (PolyFlags & PF_TwoSided)
		glDisable(GL_CULL_FACE);

	// handle blending
	if (PolyFlags & PF_Translucent)
	{
		glEnable(GL_BLEND);
		glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_COLOR);
	}
	else if (PolyFlags & PF_Modulated)
	{
		glEnable(GL_BLEND);
		glBlendFunc(GL_DST_COLOR, GL_SRC_COLOR);
	}
	else if (PolyFlags & (PF_Masked/*|PF_TwoSided*/))
	{
		glEnable(GL_BLEND);
		glEnable(GL_ALPHA_TEST);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		glAlphaFunc(GL_GREATER, 0.1f);
	}
}


static TArray<UMaterialWithPolyFlags*> WrappedMaterials;

UUnrealMaterial *UMaterialWithPolyFlags::Create(UUnrealMaterial *OriginalMaterial, unsigned PolyFlags)
{
	if (PolyFlags == 0) return OriginalMaterial;	// no wrapping required
	// find for the same material with the same flags wrapped before
	for (int i = 0; i < WrappedMaterials.Num(); i++)
	{
		UMaterialWithPolyFlags *WM = WrappedMaterials[i];
		if (WM->Material == OriginalMaterial && WM->PolyFlags == PolyFlags)
			return WM;
	}
	// material is not wrapped yet, so wrap it
	UMaterialWithPolyFlags *WM = new UMaterialWithPolyFlags;
	WM->Name      = (OriginalMaterial) ? OriginalMaterial->Name : "None";
	WM->Material  = OriginalMaterial;
	WM->PolyFlags = PolyFlags;
	WrappedMaterials.Add(WM);
//	appNotify("WRAP: %s %X", OriginalMaterial ? OriginalMaterial->Name : "NULL", PolyFlags);
	return WM;
}


static GLuint GetDefaultTexNum()
{
	if (!DefaultUTexture)
	{
		// allocate material
		DefaultUTexture = new UTexture;
		DefaultUTexture->bTwoSided = true;
		DefaultUTexture->Mips.AddDefaulted();
		DefaultUTexture->Format = TEXF_RGBA8;
		DefaultUTexture->Package = NULL;
		DefaultUTexture->Name = "Default";

#if 0
		// create 1st mipmap
#define TEX_SIZE	64
		FMipmap &Mip = DefaultUTexture->Mips[0];
		Mip.USize = Mip.VSize = TEX_SIZE;
		Mip.DataArray.AddUninitialized(TEX_SIZE*TEX_SIZE*4);
		byte *pic = &Mip.DataArray[0];
		for (int x = 0; x < TEX_SIZE; x++)
		{
			for (int y = 0; y < TEX_SIZE; y++)
			{
				static const byte colors[4][4] =
				{
//					{192,64,64,255}, {32,32,192,255}, {32,239,32,255}, {32,192,192,255}				// BGRA; most colorful
#define N 96		// saturation level; 0 = greyscale, 255-64-16 = max color (64 is max greyscale, 16 for nested checkerboards)
					{64+N,64,64,255}, {48,48,48+N,255}, {48,48+N,48,255}, {64,64+N/2,64+N/2,255}	// BGRA; colorized
#undef N
//					{64,64,64,255}, {48,48,48,255}, {48,48,48,255}, {64,64,64,255}					// BGRA; greyscale
				};
				byte *p = pic + y * TEX_SIZE * 4 + x * 4;
				int i1 = x < TEX_SIZE / 2;
				int i2 = y < TEX_SIZE / 2;
				const byte *c = colors[i1 * 2 + i2];	// top checkerboard level
				int corr = ((x ^ y) & 4) ? 4 : -4;		// nested checkerboard
//				corr += ((x ^ y) & 8) ? 12 : -12;		// one more nested checkerboard level
				p[0] = c[0] + corr;
				p[1] = c[1] + corr;
				p[2] = c[2] + corr;
				p[3] = c[3];
			}
		}
#undef TEX_SIZE
#else
		// create 1st mipmap
#define TEX_SIZE	512
		FMipmap &Mip = DefaultUTexture->Mips[0];
		Mip.USize = Mip.VSize = TEX_SIZE;
		Mip.DataArray.AddUninitialized(TEX_SIZE*TEX_SIZE*4);
		byte *pic = &Mip.DataArray[0];
		for (int x = 0; x < TEX_SIZE; x++)
		{
			for (int y = 0; y < TEX_SIZE; y++)
			{
				static const byte colors[12][3] =
				{
					// colors: bright, mid, dark
					// red:
					{ 254,100,66 }, { 203,80,53 }, { 128,50,33 },
					// green:
					{ 139,159,66 }, { 125,143,59 }, { 84,96,40 },
					// blue:
					{ 184,203,207 }, { 147,162,166 }, { 98,108,110 },
					// white:
					{ 249,244,229 }, { 224,219,206 }, { 132,129,121 }
				};
				byte *p = pic + y * TEX_SIZE * 4 + x * 4;
				const int partSize = TEX_SIZE/4;
				int x1 = x / partSize;
				int y1 = y / partSize;
				int x2 = x % partSize;
				int y2 = y % partSize;
				int x3 = x2 / (partSize/2);
				int y3 = y2 / (partSize/2);

				// Dark grid
				int colorIndex;
				if (x2 == 0 || x2 == partSize-1 || y2 == 0 || y2 == partSize-1)
				{
					colorIndex = -1; // black
				}
				else if (x % (partSize/4) == 0 || y % (partSize/4) == 0)
				{
					colorIndex = 2; // middle grid, dark color
				}
				else
				{
					colorIndex = (x3 + y3) & 1;
				}

				byte r, b, g;
				if (colorIndex < 0)
				{
					// Black border
					r = g = b = 0;
				}
				else
				{
					colorIndex = ((x1 + y1) & 3) * 3 + colorIndex;
					r = colors[colorIndex][0];
					g = colors[colorIndex][1];
					b = colors[colorIndex][2];
				}

				p[0] = b;
				p[1] = g;
				p[2] = r;
				p[3] = 255;
			}
		}
#undef TEX_SIZE
#endif
	}
	DefaultUTexture->Upload();
	return DefaultUTexture->TexNum;
}

void BindDefaultMaterial(bool White)
{
	guard(BindDefaultMaterial);

	glDepthMask(GL_TRUE);		//?? place into other places too

	if (GL_SUPPORT(QGL_1_3))
	{
		// disable all texture units except 0
		int numTexUnits = 1;
		glGetIntegerv(GL_MAX_TEXTURE_UNITS, &numTexUnits);
		for (int i = 1; i < numTexUnits; i++)
		{
			glActiveTexture(GL_TEXTURE0 + i);
			glDisable(GL_TEXTURE_2D);
			glDisable(GL_TEXTURE_CUBE_MAP_ARB);
		}
		glActiveTexture(GL_TEXTURE0);
	}

#if USE_GLSL
	if (GUseGLSL) GL_UseGenericShader(White ? GS_White : GS_Textured);
#endif

	if (White)
	{
		glDisable(GL_TEXTURE_2D);
		glDisable(GL_TEXTURE_CUBE_MAP_ARB);
		return;
	}

	// bind texture
	if (!DefaultUTexture) GetDefaultTexNum(); // create default texture
	DefaultUTexture->Bind();

	unguard;
}


void UTexture::SetupGL()
{
	guard(UTexture::SetupGL);

	glEnable(GL_TEXTURE_2D);
	glDisable(GL_TEXTURE_CUBE_MAP_ARB);

	glEnable(GL_DEPTH_TEST);
	// bTwoSided
	if (bTwoSided || IsTextureCube())
	{
		glDisable(GL_CULL_FACE);
	}
	else
	{
		glEnable(GL_CULL_FACE);
		glCullFace(GL_BACK);
	}
	// alpha-test
	if (bMasked || (bAlphaTexture && Format == TEXF_DXT1))	// masked or 1-bit alpha
	{
		glEnable(GL_ALPHA_TEST);
		glAlphaFunc(GL_GREATER, 0.8f);
	}
	else if (bAlphaTexture)
	{
		glEnable(GL_ALPHA_TEST);
		glAlphaFunc(GL_GREATER, 0.1f);
	}
	// blending
	// partially taken from UT/OpenGLDrv
	if (bAlphaTexture || bMasked)
	{
		glEnable(GL_BLEND);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	}
	else
	{
		glDisable(GL_ALPHA_TEST);
		glDisable(GL_BLEND);
	}

	unguard;
}

bool UTexture::Upload()
{
	if (TexNum == BAD_TEXTURE) return false;
	if (!GL_TouchObject(DrawTimestamp))
		TexNum = Upload2D(this, true, UClampMode == TC_Clamp, VClampMode == TC_Clamp);
	return (TexNum != BAD_TEXTURE);
}

bool UTexture::Bind()
{
	guard(UTexture::Bind);

	glEnable(GL_TEXTURE_2D);
	glDisable(GL_TEXTURE_CUBE_MAP_ARB);

	if (!Upload())
	{
		glDisable(GL_TEXTURE_2D);
		return false;
	}

	// bind texture
	glBindTexture(GL_TEXTURE_2D, TexNum);
	return true;

	unguard;
}


void UTexture::GetParams(CMaterialParams &Params) const
{
	Params.Diffuse = (UUnrealMaterial*)this;
}


bool UTexture::IsTranslucent() const
{
	return bAlphaTexture || bMasked;
}


void UTexture::Release()
{
	guard(UTexture::Release);
	if (GL_IsValidObject(TexNum, DrawTimestamp))
		glDeleteTextures(1, &TexNum);
	Super::Release();
	unguard;
}


bool UCubemap::Upload()
{
	for (int side = 0; side < 6; side++)
	{
		if (Faces[side] == NULL)
			return false; // one of faces is missing
	}

	if (TexNum == BAD_TEXTURE) return false;
	if (GL_TouchObject(DrawTimestamp)) return true;

	// upload all cube sides
	glGenTextures(1, &TexNum);
	glBindTexture(GL_TEXTURE_CUBE_MAP_ARB, TexNum);
	for (int side = 0; side < 6; side++)
	{
		UTexture *Tex = Faces[side];
		bool success = UploadCubeSide(Tex, side);
		// release bulk data immediately
		//!! better - use Lock (when uploaded)/Unlock (when destroyed/released) for referenced textures
		Tex->ReleaseTextureData();

		if (!success)
		{
			glDeleteTextures(1, &TexNum);
			TexNum = BAD_TEXTURE;
			break;
		}
	}
	return (TexNum != BAD_TEXTURE);
}

bool UCubemap::Bind()
{
	guard(UCubemap::Bind);

	bool isBad = false;
	for (int side = 0; side < 6; side++)
	{
		if (Faces[side] == NULL)
		{
			isBad = true;
			break;
		}
	}

	if (!GUseGLSL || isBad)
	{
		BindDefaultMaterial();
		return false;
	}

	glEnable(GL_TEXTURE_CUBE_MAP_ARB);

	if (!Upload())
	{
		glDisable(GL_TEXTURE_CUBE_MAP_ARB);
		return false;
	}

	// bind texture
	glBindTexture(GL_TEXTURE_CUBE_MAP_ARB, TexNum);
	return true;

	unguard;
}


void UCubemap::GetParams(CMaterialParams &Params) const
{
	Params.Cube = (UUnrealMaterial*)this;
}


void UCubemap::Release()
{
	guard(UCubemap::Release);
	if (GL_IsValidObject(TexNum, DrawTimestamp))
		glDeleteTextures(1, &TexNum);
	Super::Release();
	unguard;
}


void UModifier::SetupGL()
{
	guard(UModifier::SetupGL);
	if (Material) Material->SetupGL();
	unguard;
}

void UModifier::GetParams(CMaterialParams &Params) const
{
	guard(UModifier::GetParams);
	if (Material)
		Material->GetParams(Params);
	unguard;
}


void UFinalBlend::SetupGL()
{
	guard(UFinalBlend::SetupGL);

	glEnable(GL_DEPTH_TEST);
	// override material settings
	// TwoSided
	if (TwoSided)
	{
		glDisable(GL_CULL_FACE);
	}
	else
	{
		glEnable(GL_CULL_FACE);
		glCullFace(GL_BACK);
	}
	// AlphaTest
	if (AlphaTest)
	{
		glEnable(GL_ALPHA_TEST);
		glAlphaFunc(GL_GREATER, AlphaRef / 255.0f);
	}
	else
	{
		glDisable(GL_ALPHA_TEST);
	}
	// FrameBufferBlending
	if (FrameBufferBlending == FB_Overwrite)
		glDisable(GL_BLEND);
	else
		glEnable(GL_BLEND);
	switch (FrameBufferBlending)
	{
//	case FB_Overwrite:
//		glBlendFunc(GL_ONE, GL_ZERO);				// src
//		break;
	case FB_Modulate:
		glBlendFunc(GL_DST_COLOR, GL_SRC_COLOR);	// src*dst*2
		break;
	case FB_AlphaBlend:
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		break;
	case FB_AlphaModulate_MightNotFogCorrectly:
		//!!
		break;
	case FB_Translucent:
		glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_COLOR);
		break;
	case FB_Darken:
		glBlendFunc(GL_ZERO, GL_ONE_MINUS_SRC_COLOR); // dst - src
		break;
	case FB_Brighten:
		glBlendFunc(GL_SRC_ALPHA, GL_ONE);			// src*srcA + dst
		break;
	case FB_Invisible:
		glBlendFunc(GL_ZERO, GL_ONE);				// dst
		break;
	}
	//!! ZWrite, ZTest

	unguard;
}


bool UFinalBlend::IsTranslucent() const
{
	return (FrameBufferBlending != FB_Overwrite) || AlphaTest;
}


void UShader::SetupGL()
{
	guard(UShader::SetupGL);

	glEnable(GL_DEPTH_TEST);
	// TwoSided
	if (TwoSided)
		glDisable(GL_CULL_FACE);
	else
	{
		glEnable(GL_CULL_FACE);
		glCullFace(GL_BACK);
	}
	//?? glEnable(GL_ALPHA_TEST) only when Opacity is set ?
	glDisable(GL_ALPHA_TEST);

	// blending
	if (OutputBlending == OB_Normal && !Opacity)
		glDisable(GL_BLEND);
	else
		glEnable(GL_BLEND);
	switch (OutputBlending)
	{
	case OB_Normal:
		if (Opacity) glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		break;
	case OB_Masked:
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		glAlphaFunc(GL_GREATER, 0.0f);
		glEnable(GL_ALPHA_TEST);
		break;
	case OB_Modulate:
		glBlendFunc(GL_DST_COLOR, GL_SRC_COLOR);	// src*dst*2
		break;
	case OB_Translucent:
		glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_COLOR);
		break;
	case OB_Invisible:
		glBlendFunc(GL_ZERO, GL_ONE);				// dst
		break;
	case OB_Brighten:
		glBlendFunc(GL_SRC_ALPHA, GL_ONE);			// src*srcA + dst
		break;
	case OB_Darken:
		glBlendFunc(GL_ZERO, GL_ONE_MINUS_SRC_COLOR); // dst - src
		break;
	}

	unguard;
}


void UShader::GetParams(CMaterialParams &Params) const
{
	guard(UShader::GetParams);

	if (Diffuse)
	{
		Diffuse->GetParams(Params);
	}
#if BIOSHOCK
	if (NormalMap)
	{
		if ((UShader*)this == NormalMap) return;	// recurse; Bioshock has such data ...
		CMaterialParams Params2;
		NormalMap->GetParams(Params2);
		Params.Normal = Params2.Diffuse;
	}
#endif
	if (SpecularityMask)
	{
		CMaterialParams Params2;
		SpecularityMask->GetParams(Params2);
		Params.Specular          = Params2.Diffuse;
		Params.SpecularFromAlpha = true;
	}
	if (Opacity)
	{
		CMaterialParams Params2;
		Opacity->GetParams(Params2);
		Params.Opacity          = Params2.Diffuse;
		Params.OpacityFromAlpha = true;
	}

	unguardf("%s", Name);
}


bool UShader::IsTranslucent() const
{
	return (OutputBlending != OB_Normal);
}



#if BIOSHOCK

//?? NOTE: Bioshock EFrameBufferBlending is used for UShader and UFinalBlend, plus it has different values
// based on UShader and UFinalBlend Bind()
void UFacingShader::SetupGL()
{
	guard(UFacingShader::SetupGL);

	glEnable(GL_DEPTH_TEST);
	// TwoSided
	if (TwoSided)
		glDisable(GL_CULL_FACE);
	else
	{
		glEnable(GL_CULL_FACE);
		glCullFace(GL_BACK);
	}
	// part of UFinalBlend::SetupGL()
	switch (OutputBlending)
	{
//	case FB_Overwrite:
//		glBlendFunc(GL_ONE, GL_ZERO);				// src
//		break;
	case FB_Modulate:
		glBlendFunc(GL_DST_COLOR, GL_SRC_COLOR);	// src*dst*2
		break;
	case FB_AlphaBlend:
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		break;
	case FB_AlphaModulate_MightNotFogCorrectly:
		//!!
		break;
	case FB_Translucent:
		glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_COLOR);
		break;
	case FB_Darken:
		glBlendFunc(GL_ZERO, GL_ONE_MINUS_SRC_COLOR); // dst - src
		break;
	case FB_Brighten:
		glBlendFunc(GL_SRC_ALPHA, GL_ONE);			// src*srcA + dst
		break;
	case FB_Invisible:
		glBlendFunc(GL_ZERO, GL_ONE);				// dst
		break;
	}

	unguard;
}


void UFacingShader::GetParams(CMaterialParams &Params) const
{
	guard(UFacingShader::GetParams);

	if (FacingDiffuse)
	{
		CMaterialParams Params2;
		FacingDiffuse->GetParams(Params2);
		Params.Diffuse = Params2.Diffuse;
	}
	if (NormalMap)
	{
		CMaterialParams Params2;
		NormalMap->GetParams(Params2);
		Params.Normal = Params2.Diffuse;
	}
	if (FacingSpecularColorMap)
	{
		CMaterialParams Params2;
		FacingSpecularColorMap->GetParams(Params2);
		Params.Specular = Params2.Diffuse;
	}
	if (FacingEmissive)
	{
		CMaterialParams Params2;
		FacingEmissive->GetParams(Params2);
		Params.Emissive = Params2.Diffuse;
	}

	unguard;
}


bool UFacingShader::IsTranslucent() const
{
	return (OutputBlending != FB_Overwrite);
}

#endif // BIOSHOCK


#if SPLINTER_CELL

void UUnreal3Material::SetupGL()
{
	guard(UUnreal3Material::SetupGL);

	glEnable(GL_DEPTH_TEST);
	// TwoSided
	if (bDoubleSided)
		glDisable(GL_CULL_FACE);
	else
	{
		glEnable(GL_CULL_FACE);
		glCullFace(GL_BACK);
	}
	// part of UFinalBlend::SetupGL()
	if (BlendingMode == U3BM_OPAQUE)
		glDisable(GL_BLEND);
	else
		glEnable(GL_BLEND);
	switch (BlendingMode)
	{
//	case U3BM_OPAQUE:
//		glBlendFunc(GL_ONE, GL_ZERO);				// src
//		break;
	case U3BM_TRANSLUCENT:
	case U3BM_TRANSLUCENT_NO_DISTORTION:
		glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_COLOR);
		break;
	case U3BM_ADDITIVE:
		glBlendFunc(GL_ONE, GL_ONE);				// src + dst
		break;
	case U3BM_MASKED:
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);	// src*srcA + dst*(1-srcA)
		break;
	}

	if (BlendingMode == U3BM_MASKED)
	{
		glAlphaFunc(GL_GREATER, 0.0f);
		glEnable(GL_ALPHA_TEST);
	}
	else
	{
		glDisable(GL_ALPHA_TEST);
	}

	unguard;
}


void UUnreal3Material::GetParams(CMaterialParams &Params) const
{
	guard(UUnreal3Material::GetParams);

	for (int i = 0; i < ARRAY_COUNT(Textures); i++)
	{
		UTexture *Tex = Textures[i];
		if (!Tex) continue;
		const char *Name = Tex->Name;
		int len = strlen(Name);
		if (!stricmp(Name + len - 2, "_d"))
			Params.Diffuse = Tex;
		else if (!stricmp(Name + len - 2, "_n"))
			Params.Normal = Tex;
		else if (!stricmp(Name + len - 2, "_m"))
			Params.Mask = Tex;
//		else
//			appPrintf("Tex: %s\n", Name);
	}
	Params.SpecularMaskChannel = TC_G;

	unguard;
}


bool UUnreal3Material::IsTranslucent() const
{
	return (BlendingMode != U3BM_OPAQUE);
}


void USCX_basic_material::SetupGL()
{
	guard(USCX_basic_material::SetupGL);

	glEnable(GL_DEPTH_TEST);
	glEnable(GL_CULL_FACE);
	glCullFace(GL_BACK);
	glDisable(GL_BLEND);
	glDisable(GL_ALPHA_TEST);

	unguard;
}


void USCX_basic_material::GetParams(CMaterialParams &Params) const
{
	guard(USCX_basic_material::GetParams);

	Params.Diffuse = Base;
	Params.Normal  = Normal;
	Params.Mask    = SpecularMask;		// Params.Specular, but single channel
	Params.Cube    = Environment;

	switch (SpecularSource)
	{
	case SpecSrc_SRed:
		Params.SpecularMaskChannel = TC_R;
		break;
	case SpecSrc_SGreen:
		Params.SpecularMaskChannel = TC_G;
		break;
	case SpecSrc_SBlue:
		Params.SpecularMaskChannel = TC_B;
		break;
	case SpecSrc_NAlpha:
		Params.SpecularMaskChannel = TC_MA;	//?? TC_A ?
		break;
	}

	unguard;
}


bool USCX_basic_material::IsTranslucent() const
{
	return false;
}


#endif // SPLINTER_CELL


void UCombiner::GetParams(CMaterialParams &Params) const
{
	guard(UCombiner::GetParams);

	CMaterialParams Params2;

	switch (CombineOperation)
	{
	case CO_Use_Color_From_Material1:
		if (Material1) Material1->GetParams(Params2);
		break;
	case CO_Use_Color_From_Material2:
		if (Material2) Material2->GetParams(Params2);
		break;
	case CO_Multiply:
	case CO_Add:
	case CO_Subtract:
	case CO_AlphaBlend_With_Mask:
	case CO_Add_With_Mask_Modulation:
		if (Material1 && Material2)
		{
			if (Material2->IsA("TexEnvMap"))
			{
				// special case: Material1 is a UTexEnvMap
				Material1->GetParams(Params2);
				Params.Specular = Params2.Diffuse;
				Params.SpecularFromAlpha = true;
			}
			else if (Material1->IsA("TexEnvMap"))
			{
				// special case: Material1 is a UTexEnvMap
				Material2->GetParams(Params2);
				Params.Specular = Params2.Diffuse;
				Params.SpecularFromAlpha = true;
			}
			else
			{
				// no specular; heuristic: usually Material2 contains more significant texture
				Material2->GetParams(Params2);
				if (!Params2.Diffuse) Material1->GetParams(Params2);	// fallback
			}
		}
		else if (Material1)
			Material1->GetParams(Params2);
		else if (Material2)
			Material2->GetParams(Params2);
		break;
	case CO_Use_Color_From_Mask:
		if (Mask) Mask->GetParams(Params2);
		break;
	}
	Params.Diffuse = Params2.Diffuse;

	// cannot implement masking right now: UE3 uses color, but UE2 - alpha
/*	switch (AlphaOperation)
	{
	case AO_Use_Mask:
	case AO_Multiply:
	case AO_Add:
	case AO_Use_Alpha_From_Material1:
	case AO_Use_Alpha_From_Material2:
	} */

	unguard;
}


#if UNREAL3


void UMaterialInterface::GetParams(CMaterialParams &Params) const
{
#if SUPPORT_IPHONE
	//?? these parameters are common for UMaterial3 and UMaterialInstanceConstant (UMaterialInterface)
	if (FlattenedTexture)		Params.Diffuse = FlattenedTexture;
	if (MobileBaseTexture)		Params.Diffuse = MobileBaseTexture;
	if (MobileNormalTexture)	Params.Normal  = MobileNormalTexture;
	if (MobileMaskTexture)		Params.Opacity = MobileMaskTexture;
	Params.bUseMobileSpecular  = bUseMobileSpecular;
	Params.MobileSpecularPower = MobileSpecularPower;
	Params.MobileSpecularMask  = MobileSpecularMask;
#endif // SUPPORT_IPHONE
}

static void SetupUE3BlendMode(EBlendMode BlendMode)
{
	glDepthMask(BlendMode == BLEND_Translucent ? GL_FALSE : GL_TRUE); // may be, BLEND_Masked too

	if (BlendMode == BLEND_Opaque || BlendMode == BLEND_Masked)
		glDisable(GL_BLEND);
	else
	{
		glEnable(GL_BLEND);
		switch (BlendMode)
		{
//		case BLEND_Masked:
//			glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);	//?? should use opacity channel; has lighting
//			break;
		case BLEND_Translucent:
//			glBlendFunc(GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR);	//?? should use opacity channel; no lighting
			glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);	//?? should use opacity channel; no lighting
			break;
		case BLEND_Additive:
			glBlendFunc(GL_ONE, GL_ONE);
			break;
		case BLEND_Modulate:
			glBlendFunc(GL_DST_COLOR, GL_ZERO);
			break;
		default:
			glDisable(GL_BLEND);
			DrawTextLeft("Unknown BlendMode %d", BlendMode);
		}
	}
}

static void ApplySPMaterialState(const UUnrealMaterial* Mat)
{
	const FSPMaterialSpec* Spec = SPResolveMaterial(Mat);
	if (!Spec) return;

	glDisable(GL_ALPHA_TEST);
	glDisable(GL_BLEND);
	if (Spec->bTwoSided)
		glDisable(GL_CULL_FACE);
	else
	{
		glEnable(GL_CULL_FACE);
		glCullFace(GL_BACK);
	}
	if (Spec->bIsMasked || Spec->BlendMode == BLEND_Masked)
	{
		glEnable(GL_BLEND);
		glAlphaFunc(GL_GREATER, Spec->OpacityMaskClipValue);
		glEnable(GL_ALPHA_TEST);
	}
	SetupUE3BlendMode(Spec->BlendMode);
}


//!! NOTE: when using this function sharing of shader between MaterialInstanceConstant's is impossible
//!! (shader may differs because of different texture sets - some available, some - not)

void UMaterial3::SetupGL()
{
	guard(UMaterial3::SetupGL);

	glDisable(GL_ALPHA_TEST);
	glDisable(GL_BLEND);

	// TwoSided
	if (TwoSided)
		glDisable(GL_CULL_FACE);
	else
	{
		glEnable(GL_CULL_FACE);
		glCullFace(GL_BACK);
	}
	// depth test
	if (bDisableDepthTest)
		glDisable(GL_DEPTH_TEST);
	else
		glEnable(GL_DEPTH_TEST);
	// alpha mask
	if (bIsMasked || BlendMode == BLEND_Masked)
	{
		glEnable(GL_BLEND);
//		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		glAlphaFunc(GL_GREATER, OpacityMaskClipValue);
		glEnable(GL_ALPHA_TEST);
	}

	SetupUE3BlendMode(BlendMode);
	ApplySPMaterialState(this);

	unguard;
}


bool UMaterial3::IsTranslucent() const
{
	return BlendMode != BLEND_Opaque;
}


void UMaterial3::GetParams(CMaterialParams &Params) const
{
	guard(UMaterial3::GetParams);

	Super::GetParams(Params);

	int DiffWeight = 0, NormWeight = 0, SpecWeight = 0, SpecPowWeight = 0, OpWeight = 0, EmWeight = 0, CubeWeight = 0;
#define DIFFUSE(check,weight)			\
	if (weight > DiffWeight && check)	\
	{									\
	/*	DrawTextLeft("D: %d > %d = %s", weight, DiffWeight, Tex->Name); */ \
		Params.Diffuse = Tex;			\
		DiffWeight = weight;			\
	}
#define NORMAL(check,weight)			\
	if (weight > NormWeight && check)	\
	{									\
	/*	DrawTextLeft("N: %d > %d = %s", weight, NormWeight, Tex->Name); */ \
		Params.Normal = Tex;			\
		NormWeight = weight;			\
	}
#define SPECULAR(check,weight)			\
	if (weight > SpecWeight && check)	\
	{									\
	/*	DrawTextLeft("S: %d > %d = %s", weight, SpecWeight, Tex->Name); */ \
		Params.Specular = Tex;			\
		SpecWeight = weight;			\
	}
#define SPECPOW(check,weight)			\
	if (weight > SpecPowWeight && check)\
	{									\
	/*	DrawTextLeft("SP: %d > %d = %s", weight, SpecPowWeight, Tex->Name); */ \
		Params.SpecPower = Tex;			\
		SpecPowWeight = weight;			\
	}
#define OPACITY(check,weight)			\
	if (weight > OpWeight && check)		\
	{									\
	/*	DrawTextLeft("O: %d > %d = %s", weight, OpWeight, Tex->Name); */ \
		Params.Opacity = Tex;			\
		OpWeight = weight;				\
	}
#define EMISSIVE(check,weight)			\
	if (weight > EmWeight && check)		\
	{									\
	/*	DrawTextLeft("E: %d > %d = %s", weight, EmWeight, Tex->Name); */ \
		Params.Emissive = Tex;			\
		EmWeight = weight;				\
	}
#define CUBEMAP(check,weight)			\
	if (weight > CubeWeight && check)	\
	{									\
	/*	DrawTextLeft("CUB: %d > %d = %s", weight, CubeWeight, Tex->Name); */ \
		Params.Cube = Tex;				\
		CubeWeight = weight;			\
	}
#define BAKEDMASK(check,weight)			\
	if (weight > MaskWeight && check)	\
	{									\
	/*	DrawTextLeft("MASK: %d > %d = %s", weight, MaskWeight, Tex->Name); */ \
		Params.Mask = Tex;				\
		MaskWeight = weight;			\
	}
#define EMISSIVE_COLOR(check,weight)	\
	if (weight > EmcWeight && check)	\
	{									\
	/*	DrawTextLeft("EC: %d > %d = %g %g %g", weight, EmcWeight, FCOLOR_ARG(Color)); */ \
		Params.EmissiveColor = Color;	\
		EmcWeight = weight;				\
	}

	int ArGame = GetGame();

	for (int i = 0; i < ReferencedTextures.Num(); i++)
	{
		UTexture3 *Tex = ReferencedTextures[i];
		if (!Tex) continue;
		// Prepare the texture name in lower case, so parameter checks will be faster
		// (no "stricmp" or "appStristr" calls). Warning: all strcmp operations should use
		// a lowercase string for comparison.
		char Name[256];
		appStrncpylwr(Name, Tex->Name, ARRAY_COUNT(Name));
		int len = strlen(Name);
		//!! - separate code (common for UMaterial3 + UMaterialInstanceConstant)
		//!! - may implement with tables + macros
		//!! - catch normalmap, specular and emissive textures
		if (strstr(Name, "noise")) continue;
		if (strstr(Name, "detail")) continue;
		if (strstr(Name, "id_tex") || strstr(Name, "_id")) continue;
		if (strstr(Name, "blend")) continue;
		if (strstr(Name, "flow")) continue;
		if (strstr(Name, "ramp")) continue;
		if (strstr(Name, "lut")) continue;
		if (strstr(Name, "_het") || strstr(Name, "_ftm") || strstr(Name, "_rgid") || strstr(Name, "_hm") || strstr(Name, "_hn")) continue;
		if (len > 3 && (!strcmp(Name + len - 3, "_fx") || strstr(Name, "_fx_"))) continue;

		DIFFUSE(strstr(Name, "basecol") || strstr(Name, "base_col"), 100);
		DIFFUSE(strstr(Name, "diff") && !strstr(Name, "default"), 100);
		DIFFUSE(strstr(Name, "albedo"), 100);
		NORMAL (strstr(Name, "norm") && !strstr(Name, "default"), 100);
		DIFFUSE(!strcmp(Name + len - 2, "_d"), 90);
		DIFFUSE(strstr(Name, "_d_"), 85);
		DIFFUSE(!strcmp(Name + len - 4, "_tex"), 25);
		DIFFUSE(strstr(Name, "_tex"), 15);
		DIFFUSE(strstr(Name, "default"), 2);
		OPACITY(strstr(Name, "_om"), 20);
//		CUBEMAP(strstr(Name, "cubemap"), 100); -- bad
#if 0
		if (!strcmp(Name + len - 3, "_di"))		// The Last Remnant ...
			Diffuse = Tex;
		if (!strnicmp(Name + len - 4, "_di", 3))	// The Last Remnant ...
			Diffuse = Tex;
		if (strstr(Name, "_diffuse"))
			Diffuse = Tex;
#endif
		DIFFUSE (strstr(Name, "_di"), 20);
//		DIFFUSE (strstr(Name, "_ma"), 8 );		// The Last Remnant; low priority
		DIFFUSE (strstr(Name, "_d" ), 11);
		DIFFUSE (strstr(Name, "albedo"), 19);
		DIFFUSE (!strcmp(Name + len - 2, "_c"), 10);
		DIFFUSE (!strcmp(Name + len - 3, "_cm"), 12);
		NORMAL  (!strcmp(Name + len - 2, "_n"), 90);
		NORMAL  (!strcmp(Name + len - 3, "_nm"), 90);
		NORMAL  (strstr(Name, "_n_"), 85);
		NORMAL  (strstr(Name, "_n"), 9);
#if BULLETSTORM
		if (ArGame == GAME_Bulletstorm)
		{
			DIFFUSE (strstr(Name, "_c"), 12);
			NORMAL(strstr(Name, "_ts"), 5);
			SPECULAR(strstr(Name, "_s"), 5);
		}
#endif // BULLETSTORM
		SPECULAR(!strcmp(Name + len - 2, "_s"), 20);
		SPECULAR(strstr(Name, "_s_"), 15);
		SPECPOW (!strcmp(Name + len - 3, "_sp"), 20);
		SPECPOW (!strcmp(Name + len - 3, "_sm"), 20);
		SPECPOW (strstr(Name, "_sp"), 9);
		EMISSIVE(!strcmp(Name + len - 2, "_e"), 20);
		EMISSIVE(!strcmp(Name + len - 3, "_em"), 21);
		OPACITY (!strcmp(Name + len - 2, "_a"), 20);
		if (bIsMasked)
		{
			OPACITY (!strcmp(Name + len - 5, "_mask"), 2);
		}
		// Magna Catra 2
		DIFFUSE (!strncmp(Name, "df_", 3), 20);
		SPECULAR(!strncmp(Name, "sp_", 3), 20);
//		OPACITY (!strncmp(Name, "op_", 3), 20);
		NORMAL  (!strncmp(Name, "no_", 3), 20);

		NORMAL  (strstr(Name, "norm"), 80);
		EMISSIVE(strstr(Name, "emis"), 80);
		SPECULAR(strstr(Name, "specular"), 80);
		OPACITY (strstr(Name, "opac"),  80);
		OPACITY (strstr(Name, "alpha"), 100);

		DIFFUSE(i == 0, 1);							// 1st texture as lowest weight
//		CUBEMAP(Tex->IsTextureCube(), 1);			// any cubemap
	}
	// do not allow normal map became a diffuse
	if ( (Params.Diffuse == Params.Normal && DiffWeight < NormWeight) ||
		 (Params.Diffuse && Params.Diffuse->IsTextureCube()) )
		Params.Diffuse = NULL;

#if UNREAL4
	if (ArGame >= GAME_UE4_BASE)
	{
		Params.PBRMaterial = true;
		if (Params.Specular)
		{
			// PRB material, no specular color
			Params.SpecPower = Params.Specular;
			Params.Specular = NULL;
		}
	}
#endif // UNREA:4
	Params.SP = SPResolveMaterial(this);

	unguard;
}

void UMaterial3::AppendReferencedTextures(TArray<UUnrealMaterial*>& OutTextures, bool onlyRendered) const
{
	guard(UMaterial3::AppendReferencedTextures);
	if (onlyRendered)
	{
		// default implementation does that
		Super::AppendReferencedTextures(OutTextures, onlyRendered);
	}
	else
	{
		for (int i = 0; i < ReferencedTextures.Num(); i++)
		{
			if (ReferencedTextures[i])
				OutTextures.AddUnique(ReferencedTextures[i]);
		}
	}
	unguard;
}

void UTexture2D::SetupGL()
{
	guard(UTexture2D::SetupGL);

	glEnable(GL_TEXTURE_2D);

	if (!IsTextureCube())
	{
		glDisable(GL_TEXTURE_CUBE_MAP_ARB);
		glEnable(GL_CULL_FACE);
	}
	else
	{
		glEnable(GL_TEXTURE_CUBE_MAP_ARB);
		glDisable(GL_CULL_FACE);
	}

	glEnable(GL_DEPTH_TEST);

	unguard;
}

bool UTexture2D::Upload()
{
	if (TexNum == BAD_TEXTURE) return false;
	if (!GL_TouchObject(DrawTimestamp))
        TexNum = Upload2D(this, Mips.Num() == 0 || Mips.Num() > 1, AddressX == TA_Clamp, AddressY == TA_Clamp);
	return (TexNum != BAD_TEXTURE);
}

bool UTexture2D::Bind()
{
	guard(UTexture2D::Bind);

	glEnable(GL_TEXTURE_2D);
	glDisable(GL_TEXTURE_CUBE_MAP_ARB);

	if (!Upload())
	{
		glDisable(GL_TEXTURE_2D);
		return false;
	}

	// bind texture
	glBindTexture(GL_TEXTURE_2D, TexNum);
	return true;

	unguard;
}


void UTexture2D::GetParams(CMaterialParams &Params) const
{
	Params.Diffuse = (UUnrealMaterial*)this;
}


void UTexture2D::Release()
{
	guard(UTexture2D::Release);
	if (GL_IsValidObject(TexNum, DrawTimestamp))
		glDeleteTextures(1, &TexNum);
	ReleaseTextureData();
	Super::Release();
	unguard;
}

bool UTextureCube3::Upload()
{
	if (!FacePosX || !FacePosY || !FacePosZ || !FaceNegX || !FaceNegY || !FaceNegZ)
		return false; // one of faces is missing

	if (TexNum == BAD_TEXTURE) return false;
	if (GL_TouchObject(DrawTimestamp)) return true;

	// upload all cube sides
	glGenTextures(1, &TexNum);
	glBindTexture(GL_TEXTURE_CUBE_MAP_ARB, TexNum);
	for (int side = 0; side < 6; side++)
	{
		//?? can validate USize/VSize to be identical for all sides, plus - the same for "doMipmap" value
		UTexture2D *Tex = NULL;
		switch (side)
		{
		case 0:
			Tex = FacePosX;
			break;
		case 1:
			Tex = FaceNegX;
			break;
		case 2:
			Tex = FacePosY;
			break;
		case 3:
			Tex = FaceNegY;
			break;
		case 4:
			Tex = FacePosZ;
			break;
		case 5:
			Tex = FaceNegZ;
			break;
		}

		bool success = UploadCubeSide(Tex, side);
		// release bulk data immediately
		//!! better - use Lock (when uploaded)/Unlock (when destroyed/released) for referenced textures
		Tex->ReleaseTextureData();

		if (!success)
		{
			glDeleteTextures(1, &TexNum);
			TexNum = BAD_TEXTURE;
			break;
		}
	}
	return (TexNum != BAD_TEXTURE);
}

bool UTextureCube3::Bind()
{
	guard(UTextureCube3::Bind);

	if (!GUseGLSL || !FacePosX || !FacePosY || !FacePosZ || !FaceNegX || !FaceNegY || !FaceNegZ)
	{
		BindDefaultMaterial();
		return false;
	}

	glEnable(GL_TEXTURE_CUBE_MAP_ARB);

	if (!Upload())
	{
		glDisable(GL_TEXTURE_CUBE_MAP_ARB);
		return false;
	}

	// bind texture
	glBindTexture(GL_TEXTURE_CUBE_MAP_ARB, TexNum);
	return true;

	unguard;
}


void UTextureCube3::GetParams(CMaterialParams &Params) const
{
	Params.Cube = (UUnrealMaterial*)this;
}


void UTextureCube3::Release()
{
	guard(UTextureCube3::Release);
	if (GL_IsValidObject(TexNum, DrawTimestamp))
		glDeleteTextures(1, &TexNum);
	Super::Release();
	unguard;
}


#if UNREAL4


bool UTextureCube4::Upload()
{
	if (NumSlices != 6)
		return Super::Upload(); // use as Texture2D

	if (TexNum == BAD_TEXTURE) return false;
	if (GL_TouchObject(DrawTimestamp)) return true;

	// upload all cube sides
	glGenTextures(1, &TexNum);
	glBindTexture(GL_TEXTURE_CUBE_MAP_ARB, TexNum);
	for (int side = 0; side < 6; side++)
	{
		bool success = UploadCubeSide(this, side, true);
		// release bulk data immediately

		if (!success)
		{
			glDeleteTextures(1, &TexNum);
			TexNum = BAD_TEXTURE;
			break;
		}
	}

	ReleaseTextureData();

	return (TexNum != BAD_TEXTURE);
}

bool UTextureCube4::Bind()
{
	guard(UTextureCube4::Bind);

	if (NumSlices != 6) // probably source texture
		return Super::Bind();

	glEnable(GL_TEXTURE_CUBE_MAP_ARB);

	if (!Upload())
	{
		glDisable(GL_TEXTURE_CUBE_MAP_ARB);
		return false;
	}

	// bind texture
	glBindTexture(GL_TEXTURE_CUBE_MAP_ARB, TexNum);
	return true;

	unguard;
}


void UTextureCube4::GetParams(CMaterialParams &Params) const
{
	if (NumSlices != 6) return; // can't show this as cubemap
	Params.Cube = (UUnrealMaterial*)this;
}


void UTextureCube4::Release()
{
	guard(UTextureCube4::Release);
	if (GL_IsValidObject(TexNum, DrawTimestamp))
		glDeleteTextures(1, &TexNum);
	Super::Release();
	unguard;
}

#endif // UNREAL4

void UMaterialInstanceConstant::SetupGL()
{
	// redirect to Parent until UMaterial3
	if (Parent && Parent != this) Parent->SetupGL();

#if UNREAL4
	if (BasePropertyOverrides.bOverride_TwoSided)
	{
		if (BasePropertyOverrides.TwoSided)
			glDisable(GL_CULL_FACE);
		else
		{
			glEnable(GL_CULL_FACE);
			glCullFace(GL_BACK);
		}
	}
	if (BasePropertyOverrides.bOverride_BlendMode)
	{
		SetupUE3BlendMode(BasePropertyOverrides.BlendMode);
	}
#endif // UNREAL4
	ApplySPMaterialState(this);
}


void UMaterialInstanceConstant::GetParams(CMaterialParams &Params) const
{
	guard(UMaterialInstanceConstant::GetParams);

	// get params from linked UMaterial3
	if (Parent && Parent != this) Parent->GetParams(Params);

	Super::GetParams(Params);
	CMaterialParams ParemtParams = Params;

	// get local parameters
	int DiffWeight = 0, NormWeight = 0, SpecWeight = 0, SpecPowWeight = 0, OpWeight = 0, EmWeight = 0, EmcWeight = 0, CubeWeight = 0, MaskWeight = 0;

	if (TextureParameterValues.Num())
		Params.Opacity = NULL;			// it's better to disable opacity mask from parent material

	int ArGame = GetGame();

	int i;
	for (i = 0; i < TextureParameterValues.Num(); i++)
	{
		const FTextureParameterValue &P = TextureParameterValues[i];
		// Prepare the texture name in lower case, so parameter checks will be faster
		char Name[256];
		appStrncpylwr(Name, P.GetName(), ARRAY_COUNT(Name));
		UTexture3  *Tex  = P.ParameterValue;
		if (!Tex) continue;

		char TexName[256];
		appStrncpylwr(TexName, Tex->Name, ARRAY_COUNT(TexName));
		int texLen = strlen(TexName);

		if (strstr(Name, "detail")) continue;	// details normal etc
		if (strstr(Name, "gradient")) continue; // emissive gradient etc
		if (strstr(Name, "noise")) continue;
		if (strstr(Name, "id_tex") || !strcmp(Name, "id") || strstr(Name, "_id")) continue; // ID color mask texture
		if (strstr(Name, "blend")) continue;	// blend masks (e.g. Heart_ColorBlend, LayerBlend)
		if (strstr(Name, "flow")) continue;		// flow maps / flow light
		if (strstr(Name, "ramp")) continue;		// toon ramp textures
		if (strstr(Name, "matcap")) continue;	// matcap reflections
		if (strstr(Name, "lut")) continue;		// LUT tables

		DIFFUSE (strstr(Name, "basecol") || strstr(Name, "base_col"), 100);
		DIFFUSE (strstr(Name, "maintex") || strstr(Name, "main_tex"), 100);
		DIFFUSE (strstr(Name, "dif") && !strstr(Name, "default"), 100);
		DIFFUSE (strstr(Name, "albedo"), 100);
		DIFFUSE (strstr(Name, "basemap") || strstr(Name, "base_map"), 90);
		DIFFUSE (strstr(Name, "color") && !strstr(Name, "mask") && !strstr(Name, "blend") && !strstr(Name, "tint") && !strstr(Name, "shadow"), 80);

		// Check texture object name as well
		DIFFUSE (!strstr(Name, "mask") && !strstr(Name, "blend") && (
			(texLen > 2 && !strcmp(TexName + texLen - 2, "_d")) ||
			(texLen > 5 && !strcmp(TexName + texLen - 5, "_diff")) ||
			(texLen > 7 && !strcmp(TexName + texLen - 7, "_albedo"))
		), 95);
		DIFFUSE (!strstr(Name, "mask") && !strstr(Name, "blend") && strstr(TexName, "_d_"), 85);

		NORMAL  (strstr(Name, "norm") && !strstr(Name, "fx") && !strstr(Name, "flow"), 100);
		NORMAL  (!strstr(Name, "fx") && !strstr(Name, "flow") && (
			(texLen > 2 && !strcmp(TexName + texLen - 2, "_n")) ||
			(texLen > 3 && !strcmp(TexName + texLen - 3, "_nm"))
		), 95);

		SPECPOW (strstr(Name, "specpow"), 100);
		SPECULAR(strstr(Name, "spec"), 100);
		SPECULAR(texLen > 2 && !strcmp(TexName + texLen - 2, "_s"), 90);

		EMISSIVE(strstr(Name, "emiss"), 100);
		EMISSIVE((texLen > 2 && !strcmp(TexName + texLen - 2, "_e")) || (texLen > 3 && !strcmp(TexName + texLen - 3, "_em")), 90);

		CUBEMAP (strstr(Name, "cube"), 100);
		CUBEMAP (strstr(Name, "refl"), 90);
		OPACITY (strstr(Name, "opac"), 90);
		OPACITY (strstr(Name, "trans") && !strstr(Name, "transm"), 80);
		OPACITY (strstr(Name, "opacity"), 100);
		OPACITY (strstr(Name, "alpha") && !strstr(Name, "flow"), 100);
//??		OPACITY (strstr(Name, "mask"), 100);
//??		Params.OpacityFromAlpha = true;
#if TRON
		if (ArGame == GAME_Tron)
		{
			SPECPOW(strstr(Name, "sppw"), 100);
			EMISSIVE(strstr(Name, "emss"), 100);
			BAKEDMASK(strstr(Name, "mask"), 100);
		}
#endif // TRON
#if BATMAN
		if (ArGame == GAME_Batman2)
		{
			BAKEDMASK(!strcmp(Name, "material_attributes"), 100);
			EMISSIVE (strstr(Name, "reflection_mask"), 100);
		}
#endif // BATMAN
#if BLADENSOUL
		if (ArGame == GAME_BladeNSoul)
		{
			BAKEDMASK(!strcmp(Name, "body_mask_rgb"), 100);
		}
#endif // BLADENSOUL
#if DISHONORED
		if (ArGame == GAME_Dishonored)
		{
			CUBEMAP (strstr(Name, "cubemap_tex"), 100);
			EMISSIVE(strstr(Name, "cubemap_mask"), 100);
		}
#endif // DISHONORED
	}
#if UNREAL4
	if (ArGame >= GAME_UE4_BASE)
	{
		// PBR material, no specular color
		Params.PBRMaterial = true;
		if (Params.Specular)
		{
			Params.SpecPower = Params.Specular;
			Params.Specular = NULL;
		}
		if (ParemtParams.Diffuse != Params.Diffuse)
		{
			// Reset properties inherited from parent template if diffuse has been changed locally
			if (ParemtParams.Emissive == Params.Emissive)
				Params.Emissive = NULL;
			if (ParemtParams.Normal == Params.Normal)
				Params.Normal = NULL;
			if (ParemtParams.SpecPower == Params.SpecPower)
				Params.SpecPower = NULL;
			if (ParemtParams.Specular == Params.Specular)
				Params.Specular = NULL;
			if (ParemtParams.Cube == Params.Cube)
				Params.Cube = NULL;
		}
	}
#endif // UNREAL4
	for (i = 0; i < VectorParameterValues.Num(); i++)
	{
		const FVectorParameterValue &P = VectorParameterValues[i];
		const char *Name = P.GetName();
		const FLinearColor &Color = P.ParameterValue;
		EMISSIVE_COLOR(strstr(Name, "emissive"), 100);
#if TRON
		if (ArGame == GAME_Tron)
		{
			EMISSIVE_COLOR(strstr(Name, "pipingcolour"), 90);
		}
#endif
	}

#if TRON
	if (ArGame == GAME_Tron)
	{
		if (Params.Mask && Params.SpecPower && Params.Emissive)
			Params.Mask = NULL;		// some different meaning for this texture
		if (Params.Mask)
		{
			Params.EmissiveChannel      = TC_MA;
			Params.SpecularMaskChannel  = TC_G;
			Params.SpecularPowerChannel = TC_B;
			Params.CubemapMaskChannel   = TC_R;
		}
	}
#endif // TRON

#if BATMAN
	if (ArGame == GAME_Batman2)
	{
		if (Params.Mask)
		{
			Params.SpecularMaskChannel  = TC_R;
			Params.SpecularPowerChannel = TC_G;
			// TC_B = skin mask
		}
	}
#endif // BATMAN

#if BLADENSOUL
	if (ArGame == GAME_BladeNSoul)
	{
		if (Params.Mask)
		{
			Params.CubemapMaskChannel   = TC_B;
			Params.SpecularPowerChannel = TC_G;
			// TC_R = skin
		}
	}
#endif // BLADENSOUL

	// try to get diffuse texture when nothing found
	if (!Params.Diffuse && TextureParameterValues.Num() == 1)
		Params.Diffuse = TextureParameterValues[0].ParameterValue;

	Params.SP = SPResolveMaterial(this);
	unguard;
}

void UMaterialInstanceConstant::AppendReferencedTextures(TArray<UUnrealMaterial*>& OutTextures, bool onlyRendered) const
{
	guard(UMaterialInstanceConstant::AppendReferencedTextures);
	if (onlyRendered)
	{
		// default implementation does that
		Super::AppendReferencedTextures(OutTextures, onlyRendered);
	}
	else
	{
		for (int i = 0; i < TextureParameterValues.Num(); i++)
		{
			if (TextureParameterValues[i].ParameterValue)
				OutTextures.AddUnique(TextureParameterValues[i].ParameterValue);
		}
		if (Parent && Parent != this) Parent->AppendReferencedTextures(OutTextures, onlyRendered);
	}
	unguard;
}

#endif // UNREAL3


#endif // RENDERING
