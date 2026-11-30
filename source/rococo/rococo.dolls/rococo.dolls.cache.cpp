#include "rococo.dolls.cache.h"
#include <rococo.os.h>
#include <rococo.strings.h>
#include <rococo.binaries.h>

// The binary cache of the s-expression assets. See rococo.dolls.cache.h for the file layout.
//
// A binary is used only if
//   1. it is not older than its source, and
//   2. its header records the length and write time that the source has now.
// The second rule is for the case where an older source file replaces a newer one (a copy that preserves times, a revert in version control), which can leave the binary newer than a source that it was not made from.
// The source is stamped before it is read, so if the source changes after that, the binary records the earlier stamp and is rejected the next time.

using namespace Rococo::IO;

namespace Rococo::Dolls::Cache
{
	static void Require(bool condition, cstr message)
	{
		if (!condition) Throw(0, "Binary cache: %s", message);
	}

	uint32 LayoutGuard()
	{
		return ((uint32)sizeof(Geometry::Vertex) << 16) | ((uint32)sizeof(Geometry::Bone) << 8) | (uint32)sizeof(Animation::Frame);
	}

	void WriteHeader(IBinaryCacheWriter& w, uint32 magic)
	{
		w.U32(magic);
		w.U32(BYTE_ORDER_MARK);
		w.U32(FORMAT_VERSION);
		w.U32(LayoutGuard());
		w.U64(0); // source length, patched by FinishHeader
		w.U64(0); // source time, patched by FinishHeader
		w.U64(0); // payload length, patched by FinishHeader
	}

	void FinishHeader(IBinaryCacheWriter& w, const IO::FileStamp& source)
	{
		w.Patch64(16, source.length);
		w.Patch64(24, source.writeTime);
		w.Patch64(32, (uint64)(w.Size() - HEADER_SIZE));
	}

	IBinaryCacheReaderSupervisor* OpenPayload(const uint8* file, size_t fileLength, uint32 magic, const IO::FileStamp& source)
	{
		Require(fileLength >= HEADER_SIZE, "file shorter than a header");

		AutoFree<IBinaryCacheReaderSupervisor> header(CreateBinaryCacheReader(file, HEADER_SIZE));
		Require(header->U32() == magic, "wrong magic number");
		Require(header->U32() == BYTE_ORDER_MARK, "wrong byte order");
		Require(header->U32() == FORMAT_VERSION, "wrong format version");
		Require(header->U32() == LayoutGuard(), "built for different data structures");
		Require(header->U64() == source.length, "source length has changed");
		Require(header->U64() == source.writeTime, "source write time has changed");

		uint64 payloadLength = header->U64();
		Require(payloadLength == (uint64)fileLength - HEADER_SIZE, "payload length does not match the file length");

		return CreateBinaryCacheReader(file + HEADER_SIZE, fileLength - HEADER_SIZE);
	}

	bool TryBuildBinaryPaths(crwstr sourceSysPath, const wchar_t* sourceSuffix, WideFilePath& binaryPath, WideFilePath& tempPath)
	{
		if (sourceSysPath == nullptr) return false;

		size_t len = wcslen(sourceSysPath);
		size_t suffixLen = wcslen(sourceSuffix);

		if (len <= suffixLen) return false;

		for (size_t i = 0; i < suffixLen; i++)
		{
			wchar_t a = sourceSysPath[len - suffixLen + i];
			wchar_t b = sourceSuffix[i];
			if (a >= L'A' && a <= L'Z') a = a - L'A' + L'a';
			if (a != b) return false;
		}

		// The binary replaces the final character of the suffix, the 's', with "bin", and the temporary file is the binary with ".tmp" appended
		const wchar_t* binExt = L"bin";
		const wchar_t* tmpExt = L".tmp";
		size_t binLen = len - 1 + 3;
		size_t tmpLen = binLen + 4;

		if (tmpLen + 1 > WideFilePath::CAPACITY) return false;

		memcpy(binaryPath.buf, sourceSysPath, (len - 1) * sizeof(wchar_t));
		memcpy(binaryPath.buf + len - 1, binExt, 4 * sizeof(wchar_t)); // includes the nul terminator

		memcpy(tempPath.buf, binaryPath.buf, binLen * sizeof(wchar_t));
		memcpy(tempPath.buf + binLen, tmpExt, 5 * sizeof(wchar_t)); // includes the nul terminator
		return true;
	}

	static bool TryReadCurrentBinary(IO::IInstallation& installation, const WideFilePath& binaryPath, const IO::FileStamp& sourceStamp, int64 maxLength, const AssetKind& kind, IExpandingBuffer& buffer, IAssetCodec& codec)
	{
		try
		{
			IO::FileStamp binaryStamp;
			if (!IO::TryGetFileStamp(binaryPath, binaryStamp))
			{
				return false; // missing, or not a file
			}

			if (binaryStamp.writeTime < sourceStamp.writeTime)
			{
				return false; // stale
			}

			if (binaryStamp.length < HEADER_SIZE || binaryStamp.length > (uint64)maxLength)
			{
				return false;
			}

			installation.OS().LoadAbsolute(binaryPath, buffer, maxLength);

			// The file may have changed between the stamp and the read, so the length that was read is validated, not the length that was stamped
			AutoFree<IBinaryCacheReaderSupervisor> payload(OpenPayload((const uint8*)buffer.GetData(), (size_t)buffer.Length(), kind.magic, sourceStamp));
			codec.ReadBinary(*payload);
			payload->ExpectEnd();
			return true;
		}
		catch (IException&)
		{
			// Anything wrong with the binary means that it is as good as missing. We have the source to fall back on.
			codec.Discard();
			return false;
		}
	}

	static bool TryWriteBinary(const WideFilePath& binaryPath, const WideFilePath& tempPath, const IO::FileStamp& sourceStamp, const AssetKind& kind, IAssetCodec& codec)
	{
		bool tempMayExist = false;

		try
		{
			AutoFree<IBinaryCacheWriterSupervisor> writer(CreateBinaryCacheWriter());
			WriteHeader(*writer, kind.magic);
			codec.WriteBinary(*writer);
			FinishHeader(*writer, sourceStamp);

			// Write beside the target, then replace the target in one step, so that a reader never sees a partly written file
			tempMayExist = true;
			IO::SaveBinaryFile(tempPath, writer->Data(), writer->Size());

			if (IO::TryReplaceFile(tempPath, binaryPath))
			{
				return true;
			}
		}
		catch (IException&)
		{
			// The folder may be read only, the disk full, or another process may be writing the same file. The load does not fail.
		}

		if (tempMayExist)
		{
			IO::TryDeleteFile(tempPath);
		}

		return false;
	}

	CacheOutcome AcquireAsset(cstr pingPath, IO::IInstallation& installation, int64 maxSourceLength, const AssetKind& kind, IExpandingBuffer& buffer, IAssetCodec& codec)
	{
		WideFilePath sourcePath;
		WideFilePath binaryPath;
		WideFilePath tempPath;
		IO::FileStamp sourceStamp = { 0, 0 };
		bool canCache = false;

		try
		{
			installation.ConvertPingPathToSysPath(pingPath, sourcePath);
			canCache = TryBuildBinaryPaths(sourcePath, kind.sourceSuffix, binaryPath, tempPath) && IO::TryGetFileStamp(sourcePath, sourceStamp);
		}
		catch (IException&)
		{
			canCache = false;
		}

		if (canCache && TryReadCurrentBinary(installation, binaryPath, sourceStamp, maxSourceLength, kind, buffer, codec))
		{
			return CacheOutcome::LoadedBinary;
		}

		installation.LoadResource(pingPath, buffer, maxSourceLength);
		codec.ParseText(fstring{ (cstr)buffer.GetData(), (int32)buffer.Length() });

		if (canCache && TryWriteBinary(binaryPath, tempPath, sourceStamp, kind, codec))
		{
			return CacheOutcome::BuiltBinary;
		}

		return CacheOutcome::TextOnly;
	}
}
