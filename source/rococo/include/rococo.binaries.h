#pragma once

#include <rococo.types.h>

namespace Rococo::IO
{
	ROCOCO_INTERFACE IBinaryCacheReader
	{
		// The number of bytes that have not been read
		[[nodiscard]] virtual size_t Remaining() const = 0;

		[[nodiscard]] virtual uint8 U8() = 0;
		[[nodiscard]] virtual uint16 U16() = 0;
		[[nodiscard]] virtual uint32 U32() = 0;
		[[nodiscard]] virtual int32 I32() = 0;
		[[nodiscard]] virtual uint64 U64() = 0;

		// Reads a float. NaN and infinity are rejected, as the s-expression loaders reject them
		[[nodiscard]] virtual float F32() = 0;

		// Reads count floats into out, which must have room for them. Each is checked as F32 does. The contents of out are unspecified if this throws
		virtual void Floats(float* out, size_t count) = 0;

		// Reads count int32 values into out, which must have room for them. The contents of out are unspecified if this throws
		virtual void I32s(int32* out, size_t count) = 0;

		// Reads count bytes into out, which must have room for them. The contents of out are unspecified if this throws
		virtual void Bytes(uint8* out, size_t count) = 0;

		// Reads an element count. The count is accepted only if the bytes remaining could hold that many elements of minBytesPerElement or more
		[[nodiscard]] virtual uint32 Count(size_t minBytesPerElement, cstr what) = 0;

		// Reads a name of 1 or more bytes with no zeros. Returns a nul terminated copy, valid until the next call to Name
		[[nodiscard]] virtual cstr Name() = 0;

		// Throws if any bytes remain
		virtual void ExpectEnd() const = 0;
	};

	ROCOCO_INTERFACE IBinaryCacheReaderSupervisor : IBinaryCacheReader
	{
		virtual void Free() = 0;
	};

	// Creates a reader of the data. The reader does not copy the data, so the data must outlive the reader
	[[nodiscard]] ROCOCO_API IBinaryCacheReaderSupervisor* CreateBinaryCacheReader(const uint8* data, size_t length);

	// Accumulates bytes in memory. Failures throw an IException
	ROCOCO_INTERFACE IBinaryCacheWriter
	{
		[[nodiscard]] virtual size_t Size() const = 0;

		// The bytes written so far. The pointer is invalidated by the next write
		[[nodiscard]] virtual const uint8* Data() const = 0;

		virtual void Raw(const void* src, size_t nBytes) = 0;
		virtual void U8(uint8 v) = 0;
		virtual void U16(uint16 v) = 0;
		virtual void U32(uint32 v) = 0;
		virtual void I32(int32 v) = 0;
		virtual void U64(uint64 v) = 0;
		virtual void F32(float v) = 0;
		virtual void Floats(const float* v, size_t count) = 0;
		virtual void I32s(const int32* v, size_t count) = 0;

		// Writes an element count. Throws if it does not fit in 32 bits
		virtual void Count(size_t n) = 0;

		// Writes a name. Throws if it is blank or too long
		virtual void Name(cstr s, size_t maxNameLength) = 0;

		// Overwrites 8 bytes that were already written. Throws if they were not
		virtual void Patch64(size_t offset, uint64 v) = 0;
	};

	ROCOCO_INTERFACE IBinaryCacheWriterSupervisor : IBinaryCacheWriter
	{
		virtual void Free() = 0;
	};

	[[nodiscard]] ROCOCO_API IBinaryCacheWriterSupervisor* CreateBinaryCacheWriter();
}