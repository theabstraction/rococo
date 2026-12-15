// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#include <rococo.types.h>

#define _CRT_NONSTDC_NO_WARNINGS

#ifdef ROCOCO_WIDECHAR_IS_CHAR_16_T
#include "rococo.char16.inl"
#endif

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <ctype.h>
#include <rococo.functional.h>
#include <rococo.debugging.h>

#ifdef _WIN32
# include <malloc.h>
#else 
# include <alloca.h>
# define strtok_s strtok_r
#endif

#include <vector>
#include <rococo.io.h>


#include <rococo.strings.h>
#include <rococo.reflector.h>

#ifdef __APPLE__
# define _stricmp strcasecmp
#endif

using namespace Rococo;
using namespace Rococo::Strings;

#ifndef ROCOCO_API
# define ROCOCO_API __declspec(dllexport)
#endif

namespace Rococo
{
	ROCOCO_API bool DoesModifiedFilenameMatchResourceName(cstr modifiedFilename, cstr resourceName)
	{
		cstr p = modifiedFilename;
		cstr q = resourceName + 1;

		while (*p != 0)
		{
			if (*p != *q)
			{
				if (*p == '\\' && *q == '/')
				{
					// ok
				}
				else
				{
					return false;
				}
			}

			p++;
			q++;
		}

		return *q == 0;
	}
}

namespace StringsAnon
{
	class ExpandingBuffer : public IExpandingBuffer
	{
		std::vector<uint8> internalBuffer;
	public:
		ExpandingBuffer(size_t capacity) : internalBuffer(capacity)
		{
		}

		virtual ~ExpandingBuffer()
		{

		}

		const uint8* GetData() const override
		{
			if (internalBuffer.capacity() == 0) return nullptr;
			else return &internalBuffer[0];
		}

		uint8* GetData() override
		{
			if (internalBuffer.capacity() == 0) return nullptr;
			else return &internalBuffer[0];
		}

		size_t Length() const override
		{
			return internalBuffer.size();
		}

		void Resize(size_t length) override
		{
			internalBuffer.resize(length);
		}

		void Free() override
		{
			delete this;
		}
	};

	struct DynamicStringBuilder : StringBuilder, public IDynamicStringBuilder
	{
		std::vector<char> internalBuffer;

		DynamicStringBuilder(size_t initCapacity)
		{
			internalBuffer.resize(initCapacity);
			Clear();
		}

		virtual ~DynamicStringBuilder()
		{

		}

		StringBuilder& Builder() override
		{
			return *this;
		}

		StringBuilder& AppendFormat(const char* format, ...) override
		{
			size_t startSize = internalBuffer.size()-1;

			internalBuffer.pop_back(); // Get rid of the zero

			bool isDone = false;

			for (size_t sublen = 256; sublen <= 128_megabytes; sublen *= 2)
			{
				internalBuffer.resize(startSize + sublen);

				va_list args;
				va_start(args, format);
				int nChars = SafeVFormat(internalBuffer.data() + startSize, sublen, format, args);
				va_end(args);

				if (nChars < 0 || nChars >= (sublen - 1))
				{
					// overflow, so retry
					continue;
				}
				else
				{
					internalBuffer.resize(startSize + nChars);
					internalBuffer.push_back(0);
					isDone = true;
					break;
				}
			}

			if (!isDone)
			{
				Throw(0, "Cannot append formatted string. It was in excess of 128 megabytes");
			}

			return *this;
		}

		StringBuilder& operator << (cstr text) override
		{
			size_t len = strlen(text);
			size_t containerLen = internalBuffer.size();

			internalBuffer.resize(containerLen + len);
			memcpy(internalBuffer.data() + containerLen - 1, text, len);
			internalBuffer[containerLen + len - 1] = 0;

			return *this;
		}

		ROCOCO_API StringBuilder& operator << (fstring text)
		{
			size_t len = text.length;
			size_t containerLen = internalBuffer.size();

			internalBuffer.resize(containerLen + len);
			memcpy(internalBuffer.data() + containerLen - 1, text, len);
			internalBuffer[containerLen + len - 1] = 0;

			return *this;
		}

		ROCOCO_API StringBuilder& operator << (const HString& text)
		{
			return *this << (fstring)text;
		}

		StringBuilder& AppendChar(char c) override
		{
			char data[2];
			data[0] = c;
			data[1] = 0;
			return *this << data;
		}

		StringBuilder& operator << (int32 value) override
		{
			return AppendFormat("%d", value);
		}

		StringBuilder& operator << (uint32 value) override
		{
			return AppendFormat("%u", value);
		}

		StringBuilder& operator << (int64 value) override
		{
			return AppendFormat("%lld", value);
		}

		StringBuilder& operator << (uint64 value)  override
		{
			return AppendFormat("%llu", value);
		}

		StringBuilder& operator << (float value) override
		{
			return AppendFormat("%f", value);
		}

		StringBuilder& operator << (double value)  override
		{
			return AppendFormat("%lf", value);
		}

		fstring operator * () const override
		{
			if (internalBuffer.size() >= 0x80000000LL) Throw(0, "DynamicStringBuilder: Cannot convert to fstring. Buffer too large ");
			return fstring{ internalBuffer.data(), Length() };
		}

		void Clear() override
		{
			internalBuffer.resize(0);
			internalBuffer.push_back(0);
		}

		int32 Length() const override
		{
			return (int32)(internalBuffer.size()-1);
		}

		void Undo(int nChars) override
		{
			if (nChars == 0)
			{
				return;
			}

			if (nChars > 0)
			{
				Throw(0, __FUNCTION__ " requires a negative argument");
			}

			if (nChars + (int) internalBuffer.size() < 1)
			{
				Throw(0, __FUNCTION__ " undo length >= internal buffer length");
			}

			internalBuffer.resize((int) internalBuffer.size() + nChars);
			internalBuffer[internalBuffer.size()-1] = 0;
		}

		void Free() override
		{
			delete this;
		}
	};
}

namespace Rococo::Strings
{
	char ToHex(int32 c)
	{
		static const char* const digits = "0123456789ABCDEF";
		return digits[c & 0xF];
	}

	ROCOCO_API void AppendAsciiCode(StringBuilder& sb, char c)
	{
		char buf[3] = { 0,0,0 };
		uint8 uc = (uint8)c;
		buf[0] = ToHex(uc >> 4);
		buf[1] = ToHex(uc);
		sb << buf;
	}

	ROCOCO_API void AppendEscapedSexyString(StringBuilder& sb, cstr text)
	{
		for (const char* s = text; *s != 0; s++)
		{
			char c = *s;
			switch (c)
			{
			case '\a': sb << "&a"; break;
			case '\b': sb << "&b"; break;
			case '\f': sb << "&f"; break;
			case '\r': sb << "&r"; break;
			case '\n': sb << "&n"; break;
			case '\t': sb << "&t"; break;
			case '&': sb << "&&"; break;
			case '"': sb << "&\""; break;
			default:
				if ((uint8)c < 32 || (uint8)c > 126)
				{
					sb << "&x";
					AppendAsciiCode(sb, c);
				}
				else
				{
					char buf[2] = { c,0 };
					sb << buf;
				}
				break;
			}
		}
	}

#ifndef _WIN32

	void Format(OUT HString& target, cstr format, ...)
	{
		thread_local std::vector<char> buffer;

		if (buffer.size() < 64)
		{
			buffer.resize(64);
		}

		va_list args;
		va_start(args, format);

		for (;;)
		{
			va_list argsCopy;
			va_copy(argsCopy, args);
			int count = vsnprintf(buffer.data(), buffer.size(), format, argsCopy);
			va_end(argsCopy);

			if (count < 0)
			{
				va_end(args);
				Throw(0, "vsnprintf failed");
			}

			if ((size_t)count < buffer.size())
			{
				target = buffer.data();
				va_end(args);
				return;
			}

			// Truncated. count is the exact length required, excluding the terminating nul
			buffer.resize((size_t)count + 1);
		}
	}
#else
	void Format(OUT HString& target, cstr format, ...)
	{
		thread_local std::vector<char> buffer;

		if (buffer.size() == 0)
		{
			buffer.resize(64);
		}

		va_list args;
		va_start(args, format);
		
		for (;;)
		{
			// vsnprintf_s consumes the va_list, so give each attempt its own copy
			va_list argsCopy;
			va_copy(argsCopy, args);
			_set_errno(0);
			int count = vsnprintf_s(buffer.data(), buffer.size(), _TRUNCATE, format, argsCopy);
			va_end(argsCopy);

			if (count == -1)
			{
				int err;
				_get_errno(&err);
				if (err != 0)
				{
					char errBuf[256];
					strerror_s(errBuf, err);
					va_end(args);
					Throw(0, "%s returned an error code %d. %s", __ROCOCO_FUNCTION__, err, errBuf);
				}
				else // Truncated, so double the buffer size and try again
				{
					buffer.resize(buffer.size() * 2ULL);
				}
			}
			else
			{
				// No truncation
				target = buffer.data();
				va_end(args);
				return;
			}
		}
	}
#endif
	ROCOCO_API int32 MakePath(U8FilePath& combinedPath, cstr rootPath, cstr subdirectory)
	{
		auto len = strlen(rootPath);
		if (len > 0)
		{
			if (rootPath[len - 1] != IO::GetFileSeparator())
			{
				return SecureFormat(combinedPath.buf, "%s%s%s", rootPath, IO::GetFileSeparatorString(), subdirectory);
			}
			else
			{
				return SecureFormat(combinedPath.buf, "%s%s", rootPath, subdirectory);
			} 
		}
		else
		{
			return SecureFormat(combinedPath.buf, "%s%s", IO::GetFileSeparatorString(), subdirectory);
		}
	}

	ROCOCO_API int32 Format(U8FilePath& path, cstr format, ...)
	{
		va_list args;
		va_start(args, format);
		int count = SafeVFormat(path.buf, path.CAPACITY, format, args);
		va_end(args);
		if (count == -1)
		{
			Throw(0, "%s failed. Buffer length exceeded. Format String: %s", __ROCOCO_FUNCTION__, format);
		}
		return count;
	}

	ROCOCO_API int32 Format(WideFilePath& path, crwstr format, ...)
	{
		va_list args;
		va_start(args, format);
		int count = SafeVFormat(path.buf, path.CAPACITY, format, args);
		va_end(args);
		if (count == -1)
		{
			Throw(0, "%s failed. Buffer length exceeded. Format String: %ls", __ROCOCO_FUNCTION__, format);
		}
		return count;
	}

	ROCOCO_API cstr FindSubstring(cr_substring bigText, const fstring& searchTerm)
	{
		if (bigText.Length() < searchTerm.length)
		{
			return nullptr;
		}

		cstr end = bigText.finish - searchTerm.length;

		for (cstr s = bigText.start; s <= end; s++)
		{
			if (memcmp(s, searchTerm, searchTerm.length) == 0)
			{
				return s;
			}
		}

		return nullptr;
	}

	ROCOCO_API cstr FindSubstring(cr_substring bigText, cr_substring searchTerm)
	{
		if (bigText.Length() < searchTerm.Length())
		{
			return nullptr;
		}

		cstr end = bigText.finish - searchTerm.Length();

		for (cstr s = bigText.start; s <= end; s++)
		{
			if (memcmp(s, searchTerm.start, searchTerm.Length()) == 0)
			{
				return s;
			}
		}

		return nullptr;
	}

	ROCOCO_API int ForEachOccurence(cr_substring text, cr_substring searchTerm, Rococo::Function<void(cr_substring match)> lambda)
	{
		int count = 0;

		if (!searchTerm)
		{
			// An empty term matches everywhere without advancing, so it has no occurences
			return 0;
		}

		Substring specimen = text;
		for (;;)
		{
			cstr nextOccurence = FindSubstring(specimen, searchTerm);
			if (!nextOccurence)
			{
				break;
			}

			count++;

			Substring result{ nextOccurence, nextOccurence + searchTerm.Length() };
			lambda(result);

			specimen = { result.finish, specimen.finish };
		}

		return count;
	}

	ROCOCO_API cstr FindSubstring(cstr bigText, cstr searchTerm)
	{
		return strstr(bigText, searchTerm);
	}

#ifdef ROCOCO_WIDECHAR_IS_WCHAR_T
	ROCOCO_API crwstr FindSubstring(const wchar_t* bigText, crwstr searchTerm)
	{
		return wcsstr(bigText, searchTerm);
	}
#endif

	ROCOCO_API cstr ForwardFind(char c, cr_substring text)
	{
		if (text.empty()) return nullptr;

		for (cstr p = text.start; p != text.finish; p++)
		{
			if (*p == c)
			{
				return p;
			}
		}

		return nullptr;
	}

	ROCOCO_API bool IsCapital(char c)
	{
		return c >= 'A' && c <= 'Z';
	}

	ROCOCO_API bool IsLowerCase(char c)
	{
		return c >= 'a' && c <= 'z';
	}

	ROCOCO_API bool IsAlphabetical(char c)
	{
		return IsCapital(c) || IsLowerCase(c);
	}

	ROCOCO_API bool IsNumeric(char c)
	{
		return c >= '0' && c <= '9';
	}

	ROCOCO_API bool IsAlphaNumeric(char c)
	{
		return IsAlphabetical(c) || IsNumeric(c);
	}

	ROCOCO_API bool IsAlphaNumeric(cr_substring s)
	{
		for (auto c : s)
		{
			if (!IsAlphaNumeric(c))
			{
				return false;
			}
		}

		return true;
	}

	ROCOCO_API int32 HashArg(int32 x)
	{
		struct ANON
		{
			static int robert_jenkins_32bit_hash(int32 key)
			{
				key = ~key + (key << 15); // key = (key << 15) - key - 1;
				key = key ^ (key >> 12);
				key = key + (key << 2);
				key = key ^ (key >> 4);
				key = key * 2057; // key = (key + (key << 3)) + (key << 11);
				key = key ^ (key >> 16);
				return key;
			}
		};

		return ANON::robert_jenkins_32bit_hash(x);
	}

	ROCOCO_API int32 HashArg(int64 x)
	{
		struct ANON
		{
			static int robert_jenkins_64bit_hash(int64 key)
			{
				key = (~key) + (key << 18); // key = (key << 18) - key - 1;
				key = key ^ (key >> 31);
				key = key * 21; // key = (key + (key << 2)) + (key << 4);
				key = key ^ (key >> 11);
				key = key + (key << 6);
				key = key ^ (key >> 22);
				return (int)key;
			}
		};

		return ANON::robert_jenkins_64bit_hash(x);
	}

	ROCOCO_API size_t HashArg(cstr s)
	{
		struct ANON
		{
			static size_t jenkins_one_at_a_time_hash(cstr s, size_t len)
			{
				size_t hash, i;
				for (hash = i = 0; i < len; ++i)
				{
					hash += s[i];
					hash += (hash << 10);
					hash ^= (hash >> 6);
				}
				hash += (hash << 3);
				hash ^= (hash >> 11);
				hash += (hash << 15);
				return hash;
			}
		};

		if (s == nullptr) return (size_t) -1LL;
		return ANON::jenkins_one_at_a_time_hash(s, StringLength(s));
	}

	ROCOCO_API int32 HashArg(cstr s, int64 length)
	{
		struct ANON
		{
			static int jenkins_one_at_a_time_hash(cstr s, int64 len)
			{
				int32 hash = 0;
				for (int64 i = 0; i < len; ++i)
				{
					hash += s[i];
					hash += (hash << 10);
					hash ^= (hash >> 6);
				}
				hash += (hash << 3);
				hash ^= (hash >> 11);
				hash += (hash << 15);
				return hash;
			}
		};

		if (s == nullptr) return -1LL;
		return ANON::jenkins_one_at_a_time_hash(s, length);
	}

	ROCOCO_API void Populate(cr_substring item, IStringPopulator& populator)
	{
		if (!item) return;

		auto len = Length(item);

		// Short items are copied to the stack, long items to the heap, so that the stack size does not depend on the input
		char stackbuffer[256];
		std::vector<char> heapbuffer;
		char* buffer = stackbuffer;
		if (len >= sizeof stackbuffer)
		{
			heapbuffer.resize(len + 1);
			buffer = heapbuffer.data();
		}

		memcpy(buffer, item.start, len);
		buffer[len] = 0;

		populator.Populate(buffer);
	}

	ROCOCO_API cstr ReverseFind(char c, cr_substring token)
	{
		if (!token) return nullptr;

		for (cstr p = token.finish - 1; p >= token.start; p--)
		{
			if (*p == c)
			{
				return p;
			}
		}

		return nullptr;
	}

	ROCOCO_API cstr FindChar(cstr token, char c)
	{
		for (cstr p = token; *p != 0; p++)
		{
			if (*p == c)
			{
				return p;
			}
		}

		return nullptr;
	}

	ROCOCO_API cstr SkipBlankspace(cr_substring token)
	{
		for (cstr p = token.start; p != token.finish; p++)
		{
			if (*p > 32)
			{
				return p;
			}
		}

		return token.finish;
	}

	ROCOCO_API cstr SkipNotBlankspace(cr_substring token)
	{
		for (cstr p = token.start; p != token.finish; p++)
		{
			if (*p <= 32)
			{
				return p;
			}
		}

		return token.finish;
	}

	ROCOCO_API Substring RightOfFirstChar(char c, cr_substring token)
	{
		if (token)
		{
			for (cstr p = token.start; p < token.finish; ++p)
			{
				if (*p == c)
				{
					return Substring{ p + 1, token.finish };
				}
			}
		}

		return Substring::Null();
	}

	ROCOCO_API void Substring::CopyWithTruncate(char* buffer, size_t capacity) const
	{
		if (!buffer || capacity == 0)
		{
			return;
		}

		if (empty())
		{
			*buffer = 0;
			return;
		}

		size_t len = Length();
		size_t writeLength = min(len, capacity - 1);
		memcpy(buffer, start, writeLength);
		buffer[writeLength] = 0;
	}

	ROCOCO_API Substring Substring::ToSubstring(cstr text)
	{
		return text ? Substring{ text, strlen(text) + text } : Substring::Null();
	}

	// N.B sexy script language string length is int32 with max 2^31-1 chars
	ROCOCO_API int32 StringLength(const char* s)
	{
		enum { MAX_INT32 = 0x7FFFFFFF };
		size_t l = strlen(s);
		if (l > MAX_INT32)
		{
			Throw(0, "The string length exceeded INT_MAX characters");
		}

		return (int32)l;
	}

	ROCOCO_API int WriteToStandardOutput(const char* format, ...)
	{
		va_list args;
		va_start(args, format);

#ifdef _WIN32
		int result = vprintf_s(format, args);
#else
		int result = vprintf(format, args);
#endif
		va_end(args);
		return result;
	}

#ifdef _WIN32
	ROCOCO_API void CopyString(char* dest, size_t capacity, const char* source)
	{
		strcpy_s(dest, capacity, source);
	}

	ROCOCO_API void CopyString(char* dest, size_t capacity, const char* source, size_t nChars)
	{
		strncpy_s(dest, capacity, source, nChars);
	}
#else
	ROCOCO_API void CopyString(char* dest, size_t capacity, const char* source)
	{
		strncpy(dest, source, capacity);
	}
#endif

#ifdef _WIN32
	ROCOCO_API void StringCat(char* buf, const char* source, int maxChars)
	{
		strcat_s(buf, maxChars, source);
	}

	ROCOCO_API void StringCat(wchar_t* buf, crwstr source, int maxChars)
	{
		wcscat_s(buf, maxChars, source);
	}
#else
	ROCOCO_API void StringCat(char* buf, const char* source, int maxChars)
	{
		strncat(buf, source, maxChars);
	}
#endif

	ROCOCO_API void Assign(U8FilePath& dest, const char* src)
	{
		Format(dest, "%s", src);
	}

	ROCOCO_API void Assign(U8FilePath& dest, crwstr wideSrc)
	{
		Format(dest, "%ls", wideSrc);
	}

	ROCOCO_API void Assign(WideFilePath& dest, const char* src)
	{
		Format(dest, _RW_TEXT("%hs"), src);
	}

	ROCOCO_API void Assign(U32FilePath& dest, const char32_t* wideSrc)
	{
		if (wideSrc == nullptr) wideSrc = U"<null>";

		auto* end = dest.buf + U32FilePath::CAPACITY;

		char32_t* target = dest.buf;
		for (const char32_t* src = wideSrc; *src != 0; ++src, ++target)
		{
			if (target == end)
			{
				goto error;
			}

			*target = *src;
		}

		if (target == end)
		{
			goto error;
		}

		*target = 0;
		return;
	error:
		Throw(0, "Failed to assign UTF-32 string - truncation. UTF-32 is used internally for path directories. Since truncation of  paths is a security problem the function must throw an exception");
	}

	ROCOCO_API size_t rlen(cstr s)
	{
		return strlen(s);
	}

	ROCOCO_API int SafeFormat(char* buffer, size_t capacity, const char* format, ...)
	{
		va_list args;
		va_start(args, format);
		int count = SafeVFormat(buffer, capacity, format, args);
		va_end(args);
		return count;
	}

	ROCOCO_API int SafeFormat(ROCOCO_WIDECHAR* buffer, size_t capacity, crwstr format, ...)
	{
		va_list args;
		va_start(args, format);
		int count = SafeVFormat(buffer, capacity, format, args);
		va_end(args);
		return count;
	}

	ROCOCO_API int SecureFormat(char* buffer, size_t capacity, const char* format, ...)
	{
		va_list args;
		va_start(args, format);
		int count = SafeVFormat(buffer, capacity, format, args);
		va_end(args);
		if (count == -1)
		{
			Throw(0, "SecureFormat failed. Buffer length exceeded. Format String: %s", format);
		}
		return count;
	}

	ROCOCO_API int SecureFormat(ROCOCO_WIDECHAR* buffer, size_t capacity, crwstr format, ...)
	{
		va_list args;
		va_start(args, format);
		int count = SafeVFormat(buffer, capacity, format, args);
		va_end(args);
		if (count == -1)
		{
			Throw(0, "SecureFormat failed. Buffer length exceeded. Format String: %ls", format);
		}
		return count;
	}

	ROCOCO_API int StrCmpN(cstr a, cstr b, size_t len)
	{
		return strncmp(a, b, len);
	}

	ROCOCO_API void SplitString(const char* text, size_t length, IStringPopulator& onSubString, cstr delimiter)
	{
		if (length == 0) length = rlen(text);
		// Heap copy, so that the stack size does not depend on the input. Only length chars are read, text[length] need not exist
		std::vector<char> copy(length + 1);
		char* buf = copy.data();
		memcpy(buf, text, length);
		buf[length] = 0;

		char* next_token = nullptr;
		char* token = strtok_s(buf, delimiter, &next_token);
		while (token != nullptr)
		{
			onSubString.Populate(token);
			token = strtok_s(nullptr, delimiter, &next_token);
		}
	}

	ROCOCO_API size_t CountSubStrings(cstr text, size_t length, cstr delimiter)
	{
		struct : IStringPopulator
		{
			size_t count;
			void Populate(cstr text) override
			{
				UNUSED(text);
				count++;
			}
		} cb;

		cb.count = 0;
		SplitString(text, length, cb, delimiter);
		return cb.count;
	}

	ROCOCO_API uint32 FastHash(cstr text)
	{
		if (text == nullptr) return 0;

		uint32 hash = 5381;

		while (true)
		{
			int c = *text;
			if (c == 0) break;
			hash = ((hash << 5) + hash) + c;
			text++;
		}

		return hash;
	}

	ROCOCO_API cstr GetFinalNull(cstr s)
	{
		cstr p = s;
		while (*p++ != 0);
		return p - 1;
	}

	ROCOCO_API crwstr GetFinalNull(crwstr s)
	{
		crwstr p = s;
		while (*p++ != 0);
		return p - 1;
	}

	ROCOCO_API cstr GetRightSubstringAfter(cstr s, char c)
	{
		cstr p = GetFinalNull(s);
		for (cstr q = p; q >= s; --q)
		{
			if (*q == c)
			{
				return q;
			}
		}

		return nullptr;
	}

	ROCOCO_API crwstr GetRightSubstringAfter(crwstr s, wchar_t c)
	{
		crwstr p = GetFinalNull(s);
		for (crwstr q = p; q >= s; --q)
		{
			if (*q == c)
			{
				return q;
			}
		}

		return nullptr;
	}

	// Returns a pointer to the final dot of the filename, or nullptr if the filename has no dot. Dots in directory names are ignored
	ROCOCO_API cstr GetFileExtension(cstr s)
	{
		for (cstr q = GetFinalNull(s); q > s; )
		{
			--q;

			if (*q == '/' || *q == '\\')
			{
				return nullptr;
			}

			if (*q == '.')
			{
				return q;
			}
		}

		return nullptr;
	}

	ROCOCO_API crwstr GetFileExtension(crwstr s)
	{
		for (crwstr q = GetFinalNull(s); q > s; )
		{
			--q;

			if (*q == L'/' || *q == L'\\')
			{
				return nullptr;
			}

			if (*q == L'.')
			{
				return q;
			}
		}

		return nullptr;
	}

	ROCOCO_API bool Eq(const char* a, const char* b)
	{
		return strcmp(a, b) == 0;
	}

	ROCOCO_API bool StartsWith(cstr bigString, cstr prefix)
	{
		return strncmp(bigString, prefix, strlen(prefix)) == 0;
	}

	ROCOCO_API bool EndsWith(cstr bigString, cstr suffix)
	{
		size_t len = strlen(suffix);
		size_t lenBig = strlen(bigString);
		if (len > lenBig)
		{
			return false;
		}
		const char* t = bigString + lenBig - len;
		return Eq(suffix, t);
	}

	ROCOCO_API bool EndsWith(fstring bigString, cstr suffix)
	{
		size_t len = strlen(suffix);
		size_t lenBig = bigString.length;
		if (len > lenBig)
		{
			return false;
		}
		const char* t = bigString + lenBig - len;
		return Eq(suffix, t);
	}

	ROCOCO_API bool EndsWithI(cstr bigString, cstr suffix)
	{
		size_t len = strlen(suffix);
		size_t lenBig = strlen(bigString);
		if (len > lenBig)
		{
			return false;
		}
		const char* t = bigString + lenBig - len;

#ifdef _WIN32
		return _strcmpi(suffix, t) == 0;
#else
		return strcasecmp(suffix, t) == 0;
#endif
	}

	ROCOCO_API StackStringBuilder::StackStringBuilder(char* _buffer, size_t _capacity) :
		buffer(_buffer), capacity(_capacity), length(0)
	{
		buffer[0] = 0;
	}

	ROCOCO_API StackStringBuilder::StackStringBuilder(char* _buffer, size_t _capacity, CursorState type) :
		buffer(_buffer), capacity(_capacity)
	{
		UNUSED(type);
		size_t ulen = strlen(buffer);
		if (ulen > 0x000000007FFFFFFF)
		{
			Throw(0, "Maximum string length exceeded");
		}
		length = (int32)ulen;
		if (length >= capacity)
		{
			length = (int32)(capacity - 1);
			buffer[capacity - 1] = 0;
		}
	}

	ROCOCO_API int32 StackStringBuilder::Length() const
	{
		return length;
	}

	ROCOCO_API StringBuilder& StackStringBuilder::AppendFormat(const char* format, ...)
	{
		size_t ulen = (size_t)length;
		if (ulen == capacity) return *this;

		va_list args;
		va_start(args, format);
		int charsCopied = SafeVFormat(buffer + ulen, capacity - ulen, format, args);
		va_end(args);
		if (charsCopied > 0)
		{
			length += charsCopied;
			if ((size_t)length > capacity)
			{
				if (Rococo::OS::IsDebugging())
				{
					// vsnprintf_s appears buggy
					Rococo::OS::TripDebugger();
				}
				Throw(0, "_vsnprintf_s appears to be bugged");
			}
		}
		else if (charsCopied < 0)
		{
			length = (int32)(capacity - 1);
			buffer[length] = 0;
		}

		return *this;
	}

	ROCOCO_API StringBuilder& StackStringBuilder::operator << (cstr text)
	{
		return AppendFormat("%s", text);
	}

	ROCOCO_API StringBuilder& StackStringBuilder::operator << (fstring text)
	{
		return AppendFormat("%s", text.buffer);
	}

	ROCOCO_API StringBuilder& StackStringBuilder::operator << (const HString& text)
	{
		return AppendFormat("%s", text.c_str());
	}

	ROCOCO_API StringBuilder& StackStringBuilder::AppendChar(char c)
	{
		return AppendFormat("%c", c);
	}

	ROCOCO_API StringBuilder& StackStringBuilder::operator << (int32 value)
	{
		return AppendFormat("%d", value);
	}

	ROCOCO_API StringBuilder& StackStringBuilder::operator << (uint32 value)
	{
		return AppendFormat("%u", value);
	}

	ROCOCO_API StringBuilder& StackStringBuilder::operator << (int64 value)
	{
		return AppendFormat("%lld", value);
	}

	ROCOCO_API StringBuilder& StackStringBuilder::operator << (uint64 value)
	{
		return AppendFormat("%llu", value);
	}

	ROCOCO_API StringBuilder& StackStringBuilder::operator << (float value)
	{
		return AppendFormat("%f", value);
	}

	ROCOCO_API StringBuilder& StackStringBuilder::operator << (double value)
	{
		return AppendFormat("%lf", value);
	}

	ROCOCO_API void StackStringBuilder::Clear()
	{
		buffer[0] = 0;
		length = 0;
	}

	ROCOCO_API void StackStringBuilder::Undo(int nChars)
	{
		if (nChars == 0)
		{
			return;
		}

		if (nChars > 0)
		{
			Throw(0, __FUNCTION__ " requires a negative argument");
		}

		if (nChars + length < 0)
		{
			Throw(0, __FUNCTION__ " undo length > string length");
		}

		length += nChars;
		buffer[length] = 0;
	}

	ROCOCO_API bool IsFQNamespace(cr_substring s)
	{
		if (s.empty())
		{
			return false;
		}

		if (s.start == nullptr)
		{
			return false;
		}

		if (s.Length() > MAX_FQ_NAME_LEN)
		{
			return false;
		}

		enum State
		{
			State_ExpectingSubspace,
			State_InSupspace,
		} state = State_ExpectingSubspace;

		for (auto* p = s.start; p != s.finish; p++)
		{
			if (state == State_ExpectingSubspace)
			{
				if ((*p >= 'A' && *p <= 'Z'))
				{
					// Dandy
					state = State_InSupspace;
				}
				else
				{
					return false;
				}
			}
			else // Insubspace
			{
				if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9'))
				{
					// Dandy
				}
				else if (*p == '.')
				{
					state = State_ExpectingSubspace;
				}
				else
				{
					return false;
				}
			}
		}

		if (state == State_ExpectingSubspace)
		{
			return false;
		}

		return true;
	}

	ROCOCO_API void ValidateFQNamespace(cstr fqName)
	{
		if (fqName == nullptr)
		{
			Throw(0, "Error validating fully qualified namespace - nul");
		}

		if (*fqName == 0)
		{
			Throw(0, "Error validating fully qualified namespace - blank");
		}

		if (rlen(fqName) > MAX_FQ_NAME_LEN)
		{
			Throw(0, "Error validating fully qualified namespace - exceeded maximum of %d chars", MAX_FQ_NAME_LEN);
		}

		enum State
		{
			State_ExpectingSubspace,
			State_InSupspace,
		} state = State_ExpectingSubspace;

		for (auto* p = fqName; *p != 0; p++)
		{
			if (state == State_ExpectingSubspace)
			{
				if ((*p >= 'A' && *p <= 'Z'))
				{
					// Dandy
					state = State_InSupspace;
				}
				else
				{
					size_t pos = p - fqName;
					Throw(0, "Error validating fully qualified name at pos %llu - Capital letters A-Z only", pos);
				}
			}
			else // Insubspace
			{
				if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9'))
				{
					// Dandy
				}
				else if (*p == '.')
				{
					state = State_ExpectingSubspace;
				}
				else
				{
					size_t pos = p - fqName;
					Throw(0, "Error validating fully qualified name - Characters must be in range 0-9 or a-z or A-Z at pos %llu. Use '.' to separate subspaces", pos);
				}
			}
		}

		if (state == State_ExpectingSubspace)
		{
			Throw(0, "Error validating fully qualified name - name must not terminate on a period '.'");
		}
	}

	ROCOCO_API void ValidateFQNameIdentifier(cstr fqName)
	{
		if (fqName == nullptr)
		{
			Throw(0, "Error validating fully qualified name - nul");
		}

		if (*fqName == 0)
		{
			Throw(0, "Error validating fully qualified name - blank");
		}

		if (rlen(fqName) > MAX_FQ_NAME_LEN)
		{
			Throw(0, "Error validating fully qualified name - exceeded maximum of %d chars", MAX_FQ_NAME_LEN);
		}

		enum State
		{
			State_ExpectingSubspace,
			State_InSupspace,
		} state = State_ExpectingSubspace;

		for (auto* p = fqName; *p != 0; p++)
		{
			if (state == State_ExpectingSubspace)
			{
				if ((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9'))
				{
					// Dandy
					state = State_InSupspace;
				}
				else
				{
					Throw(0, "Error validating fully qualified name - Characters must be in range 0-9 or a-z");
				}
			}
			else // Insubspace
			{
				if ((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9'))
				{
					// Dandy
				}
				else if (*p == '.')
				{
					state = State_ExpectingSubspace;
				}
				else
				{
					Throw(0, "Error validating fully qualified name - Characters must be in range 0-9 or a-z. Use '.' to separate subspaces");
				}
			}
		}

		if (state == State_ExpectingSubspace)
		{
			Throw(0, "Error validating fully qualified name - name must not terminate on a period '.'");
		}
	}

#ifndef _WIN32
# define _stricmp strcasecmp
# define _strnicmp strncasecmp
#endif

	ROCOCO_API int32 Compare(cstr a, cstr b) { return strcmp(a, b); }
	ROCOCO_API int32 CompareI(cstr a, cstr b) { return _stricmp(a, b); }
	ROCOCO_API int32 CompareI(cstr a, cstr b, size_t count) { return _strnicmp(a, b, count); }
	ROCOCO_API int32 Compare(cstr a, cstr b, size_t count) { return strncmp(a, b, count); }

#ifdef _WIN32
	ROCOCO_API int32 Compare(crwstr a, crwstr b) { return wcscmp(a, b); }
	ROCOCO_API int32 CompareI(crwstr a, crwstr b) { return _wcsicmp(a, b); }
	ROCOCO_API int32 CompareI(crwstr a, crwstr b, size_t count) { return _wcsnicmp(a, b, count); }
	ROCOCO_API int32 Compare(crwstr a, crwstr b, size_t count) { return wcsncmp(a, b, count); }
#endif

	ROCOCO_API const char* GetSubString(const char* s, const char* subString) { return strstr(s, subString); }

	ROCOCO_API IDynamicStringBuilder* CreateDynamicStringBuilder(size_t initialCapacity)
	{
		return new StringsAnon::DynamicStringBuilder(initialCapacity);
	}
} // Rococo

#ifdef _WIN32
#include "xxhash.hpp"

namespace Rococo::Strings
{
	ROCOCO_API uint64 XXHash64Arg(const void* buffer, size_t nBytesLength)
	{
		xxh::hash_t<64> hash = xxh::xxhash<64>(buffer, nBytesLength);
		return hash;
	}
}
#endif

namespace Rococo::Strings
{
	// This is very slow algorithm that requires deep stack recursion for even modest sized strings
	ROCOCO_API int LevenshteinDistance(cstr source, cstr target)
	{
		int lenSrc = StringLength(source);
		int lenTarget = StringLength(target);

		if (lenSrc == 0) { return lenTarget; }
		if (lenTarget == 0) { return lenSrc; }

		int distance = toupper(source[lenSrc - 1]) == toupper(target[lenTarget - 1]) ? 0 : 1;

		// Heap copies, the recursion depth is already lenSrc + lenTarget frames, so the frames should not grow with the input too
		std::vector<char> sourcePrefixBuffer(lenSrc);
		std::vector<char> targetPrefixBuffer(lenTarget);
		char* sourcePrefix = sourcePrefixBuffer.data();
		char* targetPrefix = targetPrefixBuffer.data();

		memcpy(sourcePrefix, source, lenSrc - 1);
		memcpy(targetPrefix, target, lenTarget - 1);
		sourcePrefix[lenSrc - 1] = 0;
		targetPrefix[lenTarget - 1] = 0;

		return min(min(LevenshteinDistance(sourcePrefix, target) + 1,
			LevenshteinDistance(source, targetPrefix)) + 1,
			LevenshteinDistance(sourcePrefix, targetPrefix) + distance);
	}

	ROCOCO_API void ReplaceChar(char* buffer, size_t capacity, char target, char replacement)
	{
		for (char* c = buffer; c < buffer + capacity; c++)
		{
			if (*c == 0) return;

			if (*c == target)
			{
				*c = replacement;
			}
		}
	}

	ROCOCO_API bool StartsWith(cr_substring token, const fstring& prefix)
	{
		size_t len = token.finish - token.start;
		return prefix.length <= len && strncmp(prefix, token.start, prefix.length) == 0;
	}

	ROCOCO_API bool StartsWith(cstr token, cr_substring prefix)
	{
		size_t len = Length(prefix);
		return strncmp(token, prefix.start, len) == 0;
	}

	ROCOCO_API ptrdiff_t Length(cr_substring token)
	{
		return token.finish - token.start;
	}

	ROCOCO_API bool Substring::TryCopyWithoutTruncate(char* outputBuffer, size_t sizeofOutputBuffer) const
	{
		if (Length() >= (ptrdiff_t)sizeofOutputBuffer)
		{
			return false;
		}

		char* writePtr = outputBuffer;
		cstr readPtr = start;
		while (readPtr < finish)
		{
			*writePtr++ = *readPtr++;
		}

		*writePtr = 0;

		return true;
	}

	ROCOCO_API bool Eq(cr_substring b, cstr a)
	{
		cstr p = a;
		cstr q = b.start;
		for (; q != b.finish; ++q, ++p)
		{
			if (*p != *q) return false;
			if (*p == 0) return false;
		}

		return *p == 0;
	}

	ROCOCO_API bool Eq(const fstring& a, cr_substring b)
	{
		if (a.length != Length(b))
		{
			return false;
		}

		cstr p = a.buffer;
		cstr q = b.start;
		for (; q != b.finish; ++q, ++p)
		{
			if (*p != *q) return false;
		}

		return true;
	}

	ROCOCO_API bool Eq(cr_substring a, const fstring& b)
	{
		return Eq(b, a);
	}

	ROCOCO_API bool IsEmpty(cr_substring token)
	{
		return token.start == token.finish;
	}

	ROCOCO_API bool Eq(cr_substring a, cr_substring b)
	{
		auto lenA = Length(a);
		auto lenB = Length(b);

		if (lenA != lenB)
		{
			return false;
		}

		cstr p = a.start;
		cstr q = b.start;
		for (; p < a.finish; p++, q++)
		{
			if (*p != *q)
			{
				return false;
			}
		}

		return true;
	}
}

namespace Rococo::Reflection
{
	ROCOCO_API void ReflectStackFormat(Reflection::IReflectionVisitor& v, cstr name, const char* format, ...)
	{
		char text[1024];
		va_list args;
		va_start(args, format);
		SafeVFormat(text, sizeof(text), format, args);
		va_end(args);

		auto readOnly = Reflection::ReflectionMetaData::ReadOnly();
		v.Reflect(name, text, readOnly);
	}

	void EnterSection(Reflection::IReflectionVisitor& v, const char* format, ...)
	{
		char text[256];
		va_list args;
		va_start(args, format);
		SafeVFormat(text, sizeof(text), format, args);
		va_end(args);

		v.EnterSection(text);
	}

	void EnterElement(Reflection::IReflectionVisitor& v, const char* format, ...)
	{
		char text[256];
		va_list args;
		va_start(args, format);
		SafeVFormat(text, sizeof(text), format, args);
		va_end(args);

		v.EnterElement(text);
	}
}

namespace Rococo::Sex::Inference
{
	ROCOCO_API bool IsNotTokenChar(char c)
	{
		return !IsAlphaNumeric(c) && c != '.' && c != '#';
	}

	ROCOCO_API bool IsSexyKeyword(cr_substring candidate)
	{
		size_t len = Length(candidate);

		static std::vector<fstring> keywords
		{
			"method"_fstring, "function"_fstring, "class"_fstring, "struct"_fstring
		};

		for (auto keyword : keywords)
		{
			if (StartsWith(candidate, keyword))
			{
				if (len > keyword.length && IsNotTokenChar(candidate.start[keyword.length]))
				{
					// We found a keyword, but we do not need to parse it
					return true;
				}
			}
		}

		return false;
	}

	ROCOCO_API cstr GetFirstNonTokenPointer(cr_substring s)
	{
		if (!s) return nullptr;

		for (cstr p = s.start; p < s.finish; ++p)
		{
			if (!IsNotTokenChar(*p))
			{
				return p;
			}
		}

		return s.finish;
	}

	ROCOCO_API cstr GetFirstNonTokenPointerFromRight(cr_substring doc, cstr startPosition)
	{
		if (!startPosition || !doc) return nullptr;

		for (cstr p = startPosition - 1; p >= doc.start; p--)
		{
			if (IsNotTokenChar(*p))
			{
				return p;
			}
		}

		return nullptr;
	}

	ROCOCO_API cstr GetFirstNonTypeCharPointer(cr_substring s)
	{
		bool inDot = false;

		for (cstr p = s.start; p < s.finish; ++p)
		{
			if (!inDot)
			{
				if (*p == '.')
				{
					inDot = true;
					continue;
				}
			}

			if (IsAlphaNumeric(*p) || *p == '#')
			{
				if (inDot)
				{
					inDot = false;
				}

				continue;
			}

			return p;
		}

		return s.finish;
	}

	ROCOCO_API Substring GetFirstTokenFromLeft(cr_substring s)
	{
		return s ? Substring{ s.start, GetFirstNonTypeCharPointer(s) } : Substring::Null();
	}
} // Rococo::Strings

namespace Rococo
{
	ROCOCO_API fstring to_fstring(cstr const msg)
	{
		size_t len = rlen(msg);
		if (len >= (uint64) Limits::FSTRING_LENGTH_LIMIT)
		{
			Throw(0, "String too long to convert to fstring");
		}
		return{ msg, (int)len };
	}

	ROCOCO_API IExpandingBuffer* CreateExpandingBuffer(size_t initialCapacity)
	{
		return new StringsAnon::ExpandingBuffer(initialCapacity);
	}

	ROCOCO_API bool operator == (const fstring& a, const fstring& b)
	{
		return a.length == b.length && Strings::StrCmpN(a.buffer, b.buffer, a.length) == 0;
	}
} // Rococo

namespace Rococo::Strings::CLI
{
	ROCOCO_API cstr FindCommandLinePrefix(cstr commandLine, const fstring& prefix)
	{
		if (commandLine == nullptr || prefix.buffer == nullptr || prefix.length <= 0)
		{
			return nullptr;
		}

		for (cstr p = commandLine; *p != 0; )
		{
			cstr hit = strstr(p, prefix);
			if (hit == nullptr)
			{
				return nullptr;
			}

			if (hit == commandLine || isspace((unsigned char) hit[-1]) || hit[-1] == '"')
			{
				return hit;
			}

			p = hit + 1;
		}

		return nullptr;
	}

	ROCOCO_API void GetCommandLineArgument(const fstring& prefix, cstr commandLine, char* buffer, size_t capacity, cstr defaultString)
	{
		cstr directive = FindCommandLinePrefix(commandLine, prefix);
		if (directive == nullptr)
		{
			CopyString(buffer, capacity, defaultString);
			return;
		}

		bool isQuoted = directive[prefix.length] == '\"';

		Substring arg;
		if (isQuoted)
		{
			arg.start = directive + prefix.length + 1;
			cstr p = arg.start;
			for (;;)
			{
				if (*p == 0 || *p == '\"')
				{
					arg.finish = p;
					break;
				}

				p++;
			}
		}
		else
		{
			arg.start = directive + prefix.length;
			cstr p;
			for (p = arg.start; *p != 0 && !isblank((unsigned char) *p); p++)
			{
			}
			arg.finish = p; // finish is exclusive: stop at the blank, do not take it into the value
		}

		if (arg)
		{
			arg.CopyWithTruncate(buffer, capacity);
		}
		else
		{
			CopyString(buffer, capacity, defaultString);
		}
	}
}

namespace Rococo::Strings
{
	ROCOCO_API char32_t ReadUTF8CodePoint(const char*& p, const char* end)
	{
		const char32_t REPLACEMENT_CHARACTER = 0xFFFD;

		if (p >= end)
		{
			return REPLACEMENT_CHARACTER;
		}

		const uint8 lead = (uint8)*p;

		if (lead < 0x80)
		{
			p++;
			return lead;
		}

		int nContinuationBytes;
		char32_t codePoint;
		char32_t minCodePoint;

		if ((lead & 0xE0) == 0xC0)
		{
			nContinuationBytes = 1;
			codePoint = lead & 0x1F;
			minCodePoint = 0x80;
		}
		else if ((lead & 0xF0) == 0xE0)
		{
			nContinuationBytes = 2;
			codePoint = lead & 0x0F;
			minCodePoint = 0x800;
		}
		else if ((lead & 0xF8) == 0xF0)
		{
			nContinuationBytes = 3;
			codePoint = lead & 0x07;
			minCodePoint = 0x10000;
		}
		else
		{
			// A continuation byte without a lead byte, or a byte that never appears in UTF-8
			p++;
			return REPLACEMENT_CHARACTER;
		}

		if (end - p <= nContinuationBytes)
		{
			p++;
			return REPLACEMENT_CHARACTER;
		}

		for (int i = 1; i <= nContinuationBytes; i++)
		{
			const uint8 next = (uint8)p[i];
			if ((next & 0xC0) != 0x80)
			{
				p++;
				return REPLACEMENT_CHARACTER;
			}

			codePoint = (codePoint << 6) | (next & 0x3F);
		}

		if (codePoint < minCodePoint || codePoint > 0x10FFFF || (codePoint >= 0xD800 && codePoint <= 0xDFFF))
		{
			p++;
			return REPLACEMENT_CHARACTER;
		}

		p += 1 + nContinuationBytes;
		return codePoint;
	}

	// Counts the code points in text[0, byteOffset), as ReadUTF8CodePoint decodes them. If byteOffset is inside a code point, that code point is not counted and boundary receives the offset of its start
	static int32 CountUTF8CodePoints(const char* text, int32 length, int32 byteOffset, int32& boundary)
	{
		const char* p = text;
		const char* end = text + length;
		const char* target = text + byteOffset;
		int32 count = 0;

		while (p < end)
		{
			const char* start = p;
			ReadUTF8CodePoint(p, end);
			if (p > target)
			{
				boundary = (int32)(start - text);
				return count;
			}
			count++;
		}

		boundary = length;
		return count;
	}

	ROCOCO_API int32 AlignUTF8Offset(const char* text, int32 length, int32 byteOffset)
	{
		if (text == nullptr || length <= 0 || byteOffset <= 0)
		{
			return 0;
		}

		if (byteOffset >= length)
		{
			return length;
		}

		int32 boundary = 0;
		CountUTF8CodePoints(text, length, byteOffset, boundary);
		return boundary;
	}

	ROCOCO_API int32 MoveUTF8Offset(const char* text, int32 length, int32 byteOffset, int32 codePointDelta)
	{
		if (text == nullptr || length <= 0)
		{
			return 0;
		}

		byteOffset = byteOffset < 0 ? 0 : (byteOffset > length ? length : byteOffset);

		int32 boundary = 0;
		int32 index = CountUTF8CodePoints(text, length, byteOffset, boundary);

		// Work in 64 bits, so that a huge delta, as home and end use, cannot overflow
		int64 targetIndex = (int64)index + (int64)codePointDelta;
		if (targetIndex <= 0)
		{
			return 0;
		}

		const char* p = text;
		const char* end = text + length;
		for (int64 i = 0; i < targetIndex && p < end; i++)
		{
			ReadUTF8CodePoint(p, end);
		}

		return (int32)(p - text);
	}

	ROCOCO_API int32 EncodeUTF8(char32_t codePoint, char output[4])
	{
		if (codePoint > 0x10FFFF || (codePoint >= 0xD800 && codePoint <= 0xDFFF))
		{
			codePoint = 0xFFFD;
		}

		if (codePoint < 0x80)
		{
			output[0] = (char)codePoint;
			return 1;
		}

		if (codePoint < 0x800)
		{
			output[0] = (char)(0xC0 | (codePoint >> 6));
			output[1] = (char)(0x80 | (codePoint & 0x3F));
			return 2;
		}

		if (codePoint < 0x10000)
		{
			output[0] = (char)(0xE0 | (codePoint >> 12));
			output[1] = (char)(0x80 | ((codePoint >> 6) & 0x3F));
			output[2] = (char)(0x80 | (codePoint & 0x3F));
			return 3;
		}

		output[0] = (char)(0xF0 | (codePoint >> 18));
		output[1] = (char)(0x80 | ((codePoint >> 12) & 0x3F));
		output[2] = (char)(0x80 | ((codePoint >> 6) & 0x3F));
		output[3] = (char)(0x80 | (codePoint & 0x3F));
		return 4;
	}

	ROCOCO_API char32_t ReadUTF16CodePoint(const wchar_t*& p, const wchar_t* end)
	{
		const char32_t REPLACEMENT_CHARACTER = 0xFFFD;

		if (p >= end)
		{
			return REPLACEMENT_CHARACTER;
		}

		const char32_t unit = (char32_t)(uint16)*p;
		if (unit < 0xD800 || unit > 0xDFFF)
		{
			p++;
			return unit;
		}

		if (unit <= 0xDBFF && end - p >= 2)
		{
			const char32_t low = (char32_t)(uint16)p[1];
			if (low >= 0xDC00 && low <= 0xDFFF)
			{
				p += 2;
				return 0x10000 + ((unit - 0xD800) << 10) + (low - 0xDC00);
			}
		}

		// A low surrogate without a high surrogate, or a high surrogate without a low one
		p++;
		return REPLACEMENT_CHARACTER;
	}

	ROCOCO_API int32 UTF8ToUTF16(const char* text, int32 length, wchar_t* output, int32 capacity)
	{
		if (text == nullptr || length <= 0)
		{
			return 0;
		}

		if (output == nullptr || capacity < 0)
		{
			capacity = 0;
		}

		int32 nUnits = 0;

		const char* end = text + length;
		for (const char* p = text; p < end; )
		{
			char32_t codePoint = ReadUTF8CodePoint(p, end);
			if (codePoint >= 0x10000)
			{
				char32_t v = codePoint - 0x10000;
				if (nUnits + 1 < capacity)
				{
					output[nUnits] = (wchar_t)(0xD800 + (v >> 10));
					output[nUnits + 1] = (wchar_t)(0xDC00 + (v & 0x3FF));
				}
				nUnits += 2;
			}
			else
			{
				if (nUnits < capacity)
				{
					output[nUnits] = (wchar_t)codePoint;
				}
				nUnits++;
			}
		}

		return nUnits;
	}

	ROCOCO_API char32_t SingleUTF16CodePoint(const wchar_t* units, int32 count)
	{
		if (units == nullptr || count <= 0 || count > 2)
		{
			return 0;
		}

		const wchar_t* p = units;
		const wchar_t* end = units + count;
		char32_t codePoint = ReadUTF16CodePoint(p, end);

		// A lone surrogate decodes as U+FFFD, which is not what the key produced
		bool isReplacement = codePoint == 0xFFFD && (uint16)units[0] != 0xFFFD;
		return (p == end && !isReplacement) ? codePoint : 0;
	}
}
