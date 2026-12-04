#include "Core.h"
#include "UnCore.h"
#include "UEFormatWriter.h"

#include <string.h>

#include "TestHarness.h"

using namespace UEFormat;

static void CheckBytes(const TArray<byte>& Data, const byte* Expected, int Count)
{
	CHECK_INT(Data.Num(), Count);
	if (Data.Num() >= Count)
		CHECK(memcmp(Data.GetData(), Expected, Count) == 0);
}

void TestUEFormatWriter()
{
	// Little-endian primitives and strings.
	{
		FWriter Ar;
		Ar.WriteU8(0x12);
		Ar.WriteU16(0x3456);
		Ar.WriteU32(0x789ABCDE);
		Ar.WriteI32(-123456);
		Ar.WriteF32(1.5f);
		Ar.WriteString("ABC");
		byte Expected[] = {
			0x12,
			0x56, 0x34,
			0xDE, 0xBC, 0x9A, 0x78,
			0xC0, 0x1D, 0xFE, 0xFF,
			0x00, 0x00, 0xC0, 0x3F,
			0x03, 0x00, 0x00, 0x00, 'A', 'B', 'C'
		};
		CheckBytes(Ar.GetData(), Expected, sizeof(Expected));
	}

	// Attribute set layout: count, FString name, byte size, payload.
	{
		FWriter Payload;
		Payload.WriteU32(0xAABBCCDD);
		FAttributeSet Set;
		Set.Add("TEST", Payload);

		FWriter Out;
		Set.Write(Out);

		FMemReader Reader(Out.GetData().GetData(), Out.Num());
		int32 Count = 0;
		Reader << Count;
		CHECK_INT(Count, 1);

		int32 NameLen = 0;
		Reader << NameLen;
		CHECK_INT(NameLen, 4);
		char Name[8] = { 0 };
		Reader.Serialize(Name, NameLen);
		CHECK_STR(Name, "TEST");

		int32 Size = 0;
		Reader << Size;
		CHECK_INT(Size, 4);
		CHECK_INT(Reader.GetStopper(), Out.Num());

		uint32 Value = 0;
		Reader << Value;
		CHECK_INT(Value, 0xAABBCCDD);
	}

	// GZIP round-trip, including an empty payload.
	{
		TArray<byte> Source;
		for (int i = 0; i < 4096; i++)
			Source.Add((byte)(i * 17 + 3));

		TArray<byte> Compressed, Restored;
		CHECK(CompressGzip(Source, Compressed));
		CHECK(Compressed.Num() > 0);
		CHECK(DecompressGzip(Compressed.GetData(), Compressed.Num(), Restored));
		CHECK_INT(Restored.Num(), Source.Num());
		CHECK(memcmp(Restored.GetData(), Source.GetData(), Source.Num()) == 0);

		TArray<byte> Empty, EmptyCompressed, EmptyRestored;
		CHECK(CompressGzip(Empty, EmptyCompressed));
		CHECK(DecompressGzip(EmptyCompressed.GetData(), EmptyCompressed.Num(), EmptyRestored));
		CHECK_INT(EmptyRestored.Num(), 0);
	}

	// Nested attribute sets.
	{
		FAttributeSet Inner;
		FWriter InnerData;
		InnerData.WriteString("inner");
		Inner.Add("INNER", InnerData);

		FWriter InnerBytes;
		Inner.Write(InnerBytes);

		FAttributeSet Outer;
		Outer.Add("OUTER", InnerBytes);

		FWriter OuterBytes;
		Outer.Write(OuterBytes);
		CHECK(OuterBytes.Num() > InnerBytes.Num());
	}
}
