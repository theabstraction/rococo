#include <rococo.binaries.h>
#include <vector>
#include <math.h>
#include <string.h>
#include <limits>

namespace Rococo::IO
{
	static_assert(sizeof(float) == 4 && std::numeric_limits<float>::is_iec559, "The cache stores 32-bit IEEE floats");
	static_assert(sizeof(int32) == 4, "The cache stores 32-bit integers");

	namespace Impl
	{
		struct BinaryCacheWriter final : IBinaryCacheWriterSupervisor
		{
			std::vector<uint8> bytes;

			void Free() override
			{
				delete this;
			}

			size_t Size() const override { return bytes.size(); }
			const uint8* Data() const override { return bytes.data(); }

			void Raw(const void* src, size_t nBytes) override
			{
				const uint8* p = (const uint8*)src;
				bytes.insert(bytes.end(), p, p + nBytes);
			}

			void U8(uint8 v) override { bytes.push_back(v); }
			void U16(uint16 v) override { Raw(&v, sizeof v); }
			void U32(uint32 v) override { Raw(&v, sizeof v); }
			void I32(int32 v) override { Raw(&v, sizeof v); }
			void U64(uint64 v) override { Raw(&v, sizeof v); }
			void F32(float v) override { Raw(&v, sizeof v); }
			void Floats(const float* v, size_t count) override { Raw(v, count * sizeof(float)); }
			void I32s(const int32* v, size_t count) override { Raw(v, count * sizeof(int32)); }

			void Count(size_t n) override
			{
				if (n > 0xFFFFFFFFull) Throw(0, "Cannot cache: too many elements");
				U32((uint32)n);
			}

			void Name(cstr s, size_t maxNameLength) override
			{
				size_t len = s ? strlen(s) : 0;
				if (len == 0 || len > maxNameLength) Throw(0, "Cannot cache: name length %llu not in 1 to %llu", (unsigned long long)len, maxNameLength);
				U16((uint16)len);
				Raw(s, len);
			}

			void Patch64(size_t offset, uint64 v) override
			{
				// Written so that offset + 8 cannot wrap
				if (bytes.size() < sizeof v || offset > bytes.size() - sizeof v) Throw(0, "Cache writer patch out of range");
				memcpy(bytes.data() + offset, &v, sizeof v);
			}
		};

		struct BinaryCacheReader final : IBinaryCacheReaderSupervisor
		{
			const uint8* cursor;
			size_t remaining;
			std::vector<char> scratch;

			BinaryCacheReader(const uint8* data, size_t length) : cursor(data), remaining(length) {}

			void Free() override
			{
				delete this;
			}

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

			size_t Remaining() const override { return remaining; }

			uint8 U8() override { return Pod<uint8>(); }
			uint16 U16() override { return Pod<uint16>(); }
			uint32 U32() override { return Pod<uint32>(); }
			int32 I32() override { return Pod<int32>(); }
			uint64 U64() override { return Pod<uint64>(); }

			float F32() override
			{
				float v = Pod<float>();
				if (!isfinite(v)) Throw(0, "Binary cache contained a NaN or infinity");
				return v;
			}

			void Floats(float* out, size_t count) override
			{
				// The count is compared to the bytes remaining by division, so that count * 4 cannot wrap
				if (count > remaining / sizeof(float)) Throw(0, "Binary cache truncated");

				const uint8* src = Take(count * sizeof(float));

				for (size_t i = 0; i < count; i++)
				{
					float v;
					memcpy(&v, src + i * sizeof(float), sizeof(float));
					if (!isfinite(v)) Throw(0, "Binary cache contained a NaN or infinity");
					out[i] = v;
				}
			}

			void I32s(int32* out, size_t count) override
			{
				// The count is compared to the bytes remaining by division, so that count * 4 cannot wrap
				if (count > remaining / sizeof(int32)) Throw(0, "Binary cache truncated");

				memcpy(out, Take(count * sizeof(int32)), count * sizeof(int32));
			}

			void Bytes(uint8* out, size_t count) override
			{
				memcpy(out, Take(count), count);
			}

			uint32 Count(size_t minBytesPerElement, cstr what) override
			{
				uint32 n = U32();
				if (minBytesPerElement == 0 || n > remaining / minBytesPerElement)
				{
					Throw(0, "Binary cache: %s %u exceeds the data available", what, n);
				}
				return n;
			}

			cstr Name() override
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

			void ExpectEnd() const override
			{
				if (remaining != 0) Throw(0, "Binary cache has %llu unexpected trailing bytes", (unsigned long long)remaining);
			}
		};

	} // Impl

	IBinaryCacheReaderSupervisor* CreateBinaryCacheReader(const uint8* data, size_t length)
	{
		return new Impl::BinaryCacheReader(data, length);
	}

	IBinaryCacheWriterSupervisor* CreateBinaryCacheWriter()
	{
		return new Impl::BinaryCacheWriter();
	}
}