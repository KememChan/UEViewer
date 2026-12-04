#include "Core.h"
#include "UEFormatWriter.h"

#include <zlib.h>

namespace UEFormat
{

void FWriter::WriteBytes(const void* bytes, int count)
{
	if (count < 0)
		appError("UEFormat writer: negative byte count %d", count);
	if (!bytes && count > 0)
		appError("UEFormat writer: null source with %d bytes", count);

	size_t endPos = 0;
	if (!CheckedAddSize((size_t)Data.Num(), (size_t)count, endPos) || endPos > MAX_ALLOCATION_SIZE)
		appError("UEFormat writer: buffer overflow (%d + %d)", Data.Num(), count);

	int offset = Data.AddUninitialized(count);
	if (count > 0)
		memcpy(Data.GetData() + offset, bytes, count);
}

void FWriter::WriteU8(uint8 value)
{
	WriteBytes(&value, 1);
}

void FWriter::WriteU16(uint16 value)
{
	WriteBytes(&value, 2);
}

void FWriter::WriteU32(uint32 value)
{
	WriteBytes(&value, 4);
}

void FWriter::WriteI32(int32 value)
{
	WriteBytes(&value, 4);
}

void FWriter::WriteF32(float value)
{
	WriteBytes(&value, 4);
}

void FWriter::WriteBool(bool value)
{
	WriteU8(value ? 1 : 0);
}

void FWriter::WriteString(const char* value)
{
	if (!value) value = "";
	int len = (int)strlen(value);
	if (len < 0 || len >= MAX_ALLOCATION_SIZE)
		appError("UEFormat writer: string is too long");
	WriteI32(len);
	WriteBytes(value, len);
}

void FWriter::WriteVector(const CVec3& value)
{
	WriteF32(value.v[0]);
	WriteF32(value.v[1]);
	WriteF32(value.v[2]);
}

void FWriter::WriteQuat(const CQuat& value)
{
	WriteF32(value.X);
	WriteF32(value.Y);
	WriteF32(value.Z);
	WriteF32(value.W);
}

void FAttributeSet::Write(FWriter& out) const
{
	out.WriteI32(Attributes.Num());
	for (const FAttribute& attr : Attributes)
	{
		out.WriteString(*attr.Name);
		out.WriteI32(attr.Data.Num());
		out.WriteBytes(attr.Data.GetData(), attr.Data.Num());
	}
}

// zlib is built with NO_GZIP in this project, so write the gzip wrapper
// manually around a raw deflate stream.
bool CompressGzip(const TArray<byte>& source, TArray<byte>& result)
{
	result.Empty();

	z_stream stream;
	memset(&stream, 0, sizeof(stream));
	if (deflateInit2(&stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK)
		return false;

	uLong bound = deflateBound(&stream, source.Num());
	byte* buffer = (byte*)appMallocNoInit((int)bound);
	byte dummy = 0;
	stream.next_in = source.Num() ? (Bytef*)source.GetData() : &dummy;
	stream.avail_in = source.Num();
	stream.next_out = buffer;
	stream.avail_out = (uInt)bound;

	int ret = deflate(&stream, Z_FINISH);
	if (ret != Z_STREAM_END)
	{
		deflateEnd(&stream);
		appFree(buffer);
		return false;
	}

	int compressedSize = (int)stream.total_out;
	deflateEnd(&stream);

	// 10-byte gzip header + raw deflate data + CRC32 + ISIZE.
	static const byte Header[10] = { 0x1F, 0x8B, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03 };
	result.AddUninitialized(10 + compressedSize + 8);
	memcpy(result.GetData(), Header, 10);
	memcpy(result.GetData() + 10, buffer, compressedSize);
	appFree(buffer);

	uLong crc = crc32(0, source.Num() ? (const Bytef*)source.GetData() : Z_NULL, source.Num());
	uint32 crc32v = (uint32)crc;
	uint32 isize = (uint32)source.Num();
	memcpy(result.GetData() + 10 + compressedSize, &crc32v, 4);
	memcpy(result.GetData() + 10 + compressedSize + 4, &isize, 4);
	return true;
}

bool DecompressGzip(const byte* source, int sourceSize, TArray<byte>& result)
{
	result.Empty();
	if (!source || sourceSize < 18)
		return false;
	if (source[0] != 0x1F || source[1] != 0x8B || source[2] != 0x08)
		return false;

	z_stream stream;
	memset(&stream, 0, sizeof(stream));
	if (inflateInit2(&stream, -15) != Z_OK)
		return false;

	// The reader only needs the basic gzip header written by CompressGzip.
	// FModel/.NET headers without optional fields use the same 10-byte prefix.
	stream.next_in = (Bytef*)source + 10;
	stream.avail_in = (uInt)(sourceSize - 10);

	byte chunk[16384];
	bool ok = false;
	for (;;)
	{
		stream.next_out = chunk;
		stream.avail_out = sizeof(chunk);
		int ret = inflate(&stream, Z_NO_FLUSH);
		if (ret != Z_OK && ret != Z_STREAM_END)
			break;

		int produced = (int)(sizeof(chunk) - stream.avail_out);
		if (produced > 0)
		{
			if ((int64)result.Num() + produced >= MAX_ALLOCATION_SIZE)
				break;
			int offset = result.AddUninitialized(produced);
			memcpy(result.GetData() + offset, chunk, produced);
		}

		if (ret == Z_STREAM_END)
		{
			ok = true;
			break;
		}
	}

	inflateEnd(&stream);
	if (!ok)
		result.Empty();
	return ok;
}

} // namespace UEFormat
