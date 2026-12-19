#ifndef __UEFORMAT_WRITER_H__
#define __UEFORMAT_WRITER_H__

#include "Core.h"
#include "Math3D.h"
#include "UnCore.h"

/*
	Small UEFormat (https://github.com/h4lfheart/UEFormat) binary writer.
	All values are little-endian. Strings are UTF-8 with an int32 byte length.
*/
namespace UEFormat
{

class FWriter
{
public:
	FWriter()
	{
		Data.Empty();
	}

	void Clear()
	{
		Data.Empty();
	}

	void WriteBytes(const void* bytes, int count);
	void WriteU8(uint8 value);
	void WriteU16(uint16 value);
	void WriteU32(uint32 value);
	void WriteI32(int32 value);
	void WriteF32(float value);
	void WriteBool(bool value);
	void WriteString(const char* value);
	void WriteVector(const CVec3& value);
	void WriteQuat(const CQuat& value);

	const TArray<byte>& GetData() const
	{
		return Data;
	}

	int Num() const
	{
		return Data.Num();
	}

protected:
	TArray<byte> Data;
};

class FAttributeSet
{
public:
	struct FAttribute
	{
		FString Name;
		TArray<byte> Data;
	};

	void Clear()
	{
		Attributes.Empty();
	}

	int Num() const
	{
		return Attributes.Num();
	}

	void Add(const char* name, const TArray<byte>& data)
	{
		FAttribute* attr = new (Attributes) FAttribute;
		attr->Name = name;
		CopyArray(attr->Data, data);
	}

	void Add(const char* name, const FWriter& writer)
	{
		Add(name, writer.GetData());
	}

	void Write(FWriter& out) const;

protected:
	TArray<FAttribute> Attributes;
};

// GZIP helpers used by the .uemodel writer and by tests.
bool CompressGzip(const TArray<byte>& source, TArray<byte>& result);
bool DecompressGzip(const byte* source, int sourceSize, TArray<byte>& result);

// UEFormat version written by this implementation.
enum
{
	UEMODEL_VERSION = 10,
};

// Attribute names.
#define UEFORMAT_ATTR_LODS			"LODS"
#define UEFORMAT_ATTR_SKELETON		"SKELETON"
#define UEFORMAT_ATTR_COLLISION		"COLLISION"
#define UEFORMAT_ATTR_VERTICES		"VERTICES"
#define UEFORMAT_ATTR_NORMALS		"NORMALS"
#define UEFORMAT_ATTR_TANGENTS		"TANGENTS"
#define UEFORMAT_ATTR_TEXCOORDS		"TEXCOORDS"
#define UEFORMAT_ATTR_INDICES		"INDICES"
#define UEFORMAT_ATTR_VERTEXCOLORS	"VERTEXCOLORS"
#define UEFORMAT_ATTR_MATERIALS		"MATERIALS"
#define UEFORMAT_ATTR_WEIGHTS		"WEIGHTS"
#define UEFORMAT_ATTR_MORPHTARGETS	"MORPHTARGETS"
#define UEFORMAT_ATTR_METADATA		"METADATA"
#define UEFORMAT_ATTR_BONES			"BONES"
#define UEFORMAT_ATTR_SOCKETS		"SOCKETS"
#define UEFORMAT_ATTR_VIRTUALBONES	"VIRTUALBONES"

} // namespace UEFormat

#endif // __UEFORMAT_WRITER_H__
