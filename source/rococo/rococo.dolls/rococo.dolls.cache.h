#pragma once

// Private to rococo.dolls. The binary cache of .doll.s and .anim.s files.
//
// A cache file is the sibling of its source: models/MarySue.doll.s is cached in models/MarySue.doll.bin, and models/DiscoDance.anim.s in models/DiscoDance.anim.bin.
//
// Layout. All values are in the byte order of the machine that wrote them, which the header guards. There is no padding.
//   Header, 40 bytes
//     u32 magic          DOLL_MAGIC or ANIM_MAGIC
//     u32 byteOrder      BYTE_ORDER_MARK, 0x01020304 as written by the machine
//     u32 formatVersion  FORMAT_VERSION
//     u32 layoutGuard    LayoutGuard(), the sizes of the in-memory structs the file is derived from, so that changing them invalidates old files
//     u64 sourceLength   the length of the source file the binary was made from
//     u64 sourceTime     the last write time of that source file, in FILETIME units
//     u64 payloadLength  the number of bytes after the header. The file length is exactly 40 + payloadLength
//   Payload. See the doll and the animation writers. Every array is preceded by a u32 count, every name by a u16 length. Names are 1 or more bytes with no embedded zeros.
// The reader validates the header, then every count, index and range as it goes. A count is accepted only if the remaining bytes could hold that many of the smallest possible element,
// computed by division so that it cannot overflow, so memory allocated is bounded by the length of the file.

#include <rococo.types.h>
#include <rococo.dolls.h>
#include <rococo.io.h>
#include <vector>
#include <math.h>
#include <wchar.h>
#include <string.h>
#include <limits>

namespace Rococo::Dolls::Cache
{
	static_assert(sizeof(float) == 4 && std::numeric_limits<float>::is_iec559, "The cache stores 32-bit IEEE floats");
	static_assert(sizeof(int32) == 4, "The cache stores 32-bit integers");

	enum : uint32
	{
		DOLL_MAGIC = 0x424C4452, // 'R' 'D' 'L' 'B' in a little endian file
		ANIM_MAGIC = 0x4D4E4152, // 'R' 'A' 'N' 'M' in a little endian file
		BYTE_ORDER_MARK = 0x01020304,
		FORMAT_VERSION = 1,
		HEADER_SIZE = 40,
		MAX_NAME_LENGTH = 0xFFFF
	};

	// Changing any of these structs changes the guard, so a binary made before the change is not used after it
	inline uint32 LayoutGuard()
	{
		return ((uint32)sizeof(Geometry::Vertex) << 16) | ((uint32)sizeof(Geometry::Bone) << 8) | (uint32)sizeof(Animation::Frame);
	}

	class ByteWriter
	{
		std::vector<uint8> bytes;
	public:
		size_t Size() const { return bytes.size(); }
		const uint8* Data() const { return bytes.data(); }

		void Raw(const void* src, size_t nBytes)
		{
			const uint8* p = (const uint8*)src;
			bytes.insert(bytes.end(), p, p + nBytes);
		}

		void U8(uint8 v) { bytes.push_back(v); }
		void U16(uint16 v) { Raw(&v, sizeof v); }
		void U32(uint32 v) { Raw(&v, sizeof v); }
		void I32(int32 v) { Raw(&v, sizeof v); }
		void U64(uint64 v) { Raw(&v, sizeof v); }
		void F32(float v) { Raw(&v, sizeof v); }
		void Floats(const float* v, size_t count) { Raw(v, count * sizeof(float)); }

		void Count(size_t n)
		{
			if (n > 0xFFFFFFFFull) Throw(0, "Cannot cache: too many elements");
			U32((uint32)n);
		}

		void Name(cstr s)
		{
			size_t len = s ? strlen(s) : 0;
			if (len == 0 || len > MAX_NAME_LENGTH) Throw(0, "Cannot cache: name length %llu not in 1 to %u", (unsigned long long)len, (uint32)MAX_NAME_LENGTH);
			U16((uint16)len);
			Raw(s, len);
		}

		void Patch64(size_t offset, uint64 v)
		{
			if (offset + sizeof v > bytes.size()) Throw(0, "Cache writer patch out of range");
			memcpy(bytes.data() + offset, &v, sizeof v);
		}
	};

	// Reads from a block of memory without ever reading beyond it. Every failure throws an IException
	class ByteReader
	{
		const uint8* cursor;
		size_t remaining;
		std::vector<char> scratch;

		const uint8* Take(size_t n)
		{
			if (n > remaining) Throw(0, "Binary cache truncated");
			const uint8* p = cursor;
			cursor += n;
			remaining -= n;
			return p;
		}

		template<class T> T Pod()
		{
			T v;
			memcpy(&v, Take(sizeof(T)), sizeof(T));
			return v;
		}
	public:
		ByteReader(const uint8* data, size_t length) : cursor(data), remaining(length) {}

		size_t Remaining() const { return remaining; }

		uint8 U8() { return Pod<uint8>(); }
		uint16 U16() { return Pod<uint16>(); }
		uint32 U32() { return Pod<uint32>(); }
		int32 I32() { return Pod<int32>(); }
		uint64 U64() { return Pod<uint64>(); }

		// Reads a float. NaN and infinity are rejected, as the s-expression loaders reject them
		float F32()
		{
			float v = Pod<float>();
			if (!isfinite(v)) Throw(0, "Binary cache contained a NaN or infinity");
			return v;
		}

		void Floats(float* out, size_t count)
		{
			for (size_t i = 0; i < count; i++) out[i] = F32();
		}

		// Reads an element count. The count is accepted only if the bytes remaining could hold that many elements of minBytesPerElement or more
		uint32 Count(size_t minBytesPerElement, cstr what)
		{
			uint32 n = U32();
			if (minBytesPerElement == 0 || n > remaining / minBytesPerElement)
			{
				Throw(0, "Binary cache: %s %u exceeds the data available", what, n);
			}
			return n;
		}

		// Returns a nul terminated copy of the name, valid until the next call to Name
		cstr Name()
		{
			size_t len = U16();
			if (len == 0) Throw(0, "Binary cache: blank name");
			const uint8* p = Take(len);
			if (memchr(p, 0, len) != nullptr) Throw(0, "Binary cache: name contained a zero byte");
			scratch.resize(len + 1);
			memcpy(scratch.data(), p, len);
			scratch[len] = 0;
			return scratch.data();
		}

		void ExpectEnd() const
		{
			if (remaining != 0) Throw(0, "Binary cache has %llu unexpected trailing bytes", (unsigned long long)remaining);
		}
	};

	struct AssetKind
	{
		uint32 magic;
		const wchar_t* sourceSuffix; // the end of the sys path of the source, including the dot, in lower case, such as L".doll.s"
	};

	// The part of a loader that varies with the asset
	ROCOCO_INTERFACE IAssetCodec
	{
		// Builds the asset from the s-expression text. Throws if the text is bad
		virtual void ParseText(fstring s_expression) = 0;

		// Builds the asset from a validated payload. Throws if the payload is bad, after which Discard is called
		virtual void ReadBinary(ByteReader& payload) = 0;

		// Writes the payload for the asset that ParseText built. May throw if the asset cannot be cached
		virtual void WriteBinary(ByteWriter& payload) = 0;

		// Releases whatever ReadBinary or ParseText built
		virtual void Discard() = 0;
	};

	// Gets the asset for the ping path into the codec, from the binary if it is current, otherwise from the source, rewriting the binary.
	// Throws only if the source cannot be loaded and parsed, and never because of a bad or unwritable binary.
	CacheOutcome AcquireAsset(cstr pingPath, IO::IInstallation& installation, int64 maxSourceLength, const AssetKind& kind, IExpandingBuffer& buffer, IAssetCodec& codec);

	// Header functions, exposed so that the cache logic can be tested without a file system
	void WriteHeader(ByteWriter& w, uint32 magic);
	void FinishHeader(ByteWriter& w, const IO::FileStamp& source);

	// Validates the header against the magic, the current source stamp and the file length, and returns a reader of the payload
	ByteReader OpenPayload(const uint8* file, size_t fileLength, uint32 magic, const IO::FileStamp& source);

	// Returns true if the source path ends with the suffix, ignoring case, and builds the paths of the binary and its temporary file
	bool TryBuildBinaryPaths(crwstr sourceSysPath, const wchar_t* sourceSuffix, WideFilePath& binaryPath, WideFilePath& tempPath);
}
