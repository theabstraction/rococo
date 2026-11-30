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
//   Payload. See the doll and the animation writers, which write through IBinaryCacheWriter and are read back by IBinaryCacheReader (rococo.dolls.h, implemented in rococo.dolls.binary.cpp). Every array is preceded by a u32 count, every name by a u16 length. Names are 1 or more bytes with no embedded zeros.
// The reader validates the header, then every count, index and range as it goes. A count is accepted only if the remaining bytes could hold that many of the smallest possible element,
// computed by division so that it cannot overflow, so memory allocated is bounded by the length of the file.

#include <rococo.types.h>
#include <rococo.dolls.h>
#include <rococo.binaries.h>
#include <rococo.io.h>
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
	};

	// Changing any of the structs that the format is derived from changes the guard, so a binary made before the change is not used after it
	[[nodiscard]] uint32 LayoutGuard();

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
		virtual void ReadBinary(IO::IBinaryCacheReader& payload) = 0;

		// Writes the payload for the asset that ParseText built. May throw if the asset cannot be cached
		virtual void WriteBinary(IO::IBinaryCacheWriter& payload) = 0;

		// Releases whatever ReadBinary or ParseText built
		virtual void Discard() = 0;
	};

	// Gets the asset for the ping path into the codec, from the binary if it is current, otherwise from the source, rewriting the binary.
	// Throws only if the source cannot be loaded and parsed, and never because of a bad or unwritable binary.
	CacheOutcome AcquireAsset(cstr pingPath, IO::IInstallation& installation, int64 maxSourceLength, const AssetKind& kind, IExpandingBuffer& buffer, IAssetCodec& codec);

	// Header functions, exposed so that the cache logic can be tested without a file system
	void WriteHeader(IO::IBinaryCacheWriter& w, uint32 magic);
	void FinishHeader(IO::IBinaryCacheWriter& w, const IO::FileStamp& source);

	// Validates the header against the magic, the current source stamp and the file length, and returns a reader of the payload, which the caller frees. Throws if the header is not valid
	[[nodiscard]] IO::IBinaryCacheReaderSupervisor* OpenPayload(const uint8* file, size_t fileLength, uint32 magic, const IO::FileStamp& source);

	// Returns true if the source path ends with the suffix, ignoring case, and builds the paths of the binary and its temporary file
	bool TryBuildBinaryPaths(crwstr sourceSysPath, const wchar_t* sourceSuffix, WideFilePath& binaryPath, WideFilePath& tempPath);
}
