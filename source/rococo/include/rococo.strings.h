// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

#ifndef INCLUDED_ROCOCO_STRINGS
# define INCLUDED_ROCOCO_STRINGS
#endif

# include <stdarg.h>

#ifdef __APPLE__
#define _stricmp strcasecmp
#endif

namespace Rococo
{
	[[nodiscard]] ROCOCO_API fstring to_fstring(cstr const msg);
	typedef _ROCOCO_WIDECHAR_ ROCOCO_WIDECHAR;
	typedef const ROCOCO_WIDECHAR* crwstr;
}

namespace Rococo::Strings
{
	ROCOCO_API cstr FindSubstring(cr_substring bigText, cr_substring searchTerm);
	ROCOCO_API cstr FindSubstring(cr_substring bigText, const fstring& searchTerm);
	ROCOCO_API cstr ForwardFind(char c, cr_substring text);
	ROCOCO_API cstr SkipBlankspace(cr_substring token);
	ROCOCO_API cstr SkipNotBlankspace(cr_substring token);

	ROCOCO_API int SecureFormat(char* buffer, size_t capacity, const char* format, ...);
	ROCOCO_API int SecureFormat(ROCOCO_WIDECHAR* buffer, size_t capacity, crwstr format, ...);
	ROCOCO_API int SafeFormat(char* buffer, size_t capacity, const char* format, ...);
	ROCOCO_API int SafeFormat(ROCOCO_WIDECHAR* buffer, size_t capacity, crwstr format, ...);

#ifdef _DEBUG
	// Debug print - send to debug output
	ROCOCO_API int PrintD(const char* format, ...);
#else
	// Debug print - send to debug output. This is release mode, PrintD goes nowhere
	inline int PrintD(const char*, ...) { return 0; }
#endif

	[[nodiscard]] ROCOCO_API uint32 FastHash(cstr text);

	ROCOCO_API int SafeVFormat(char* buffer, size_t capacity, const char* format, va_list args);
	ROCOCO_API int SafeVFormat(ROCOCO_WIDECHAR* buffer, size_t capacity, crwstr format, va_list args);
	ROCOCO_INTERFACE IVarArgStringFormatter
	{
		virtual int PrintFV(const char* format, va_list args) = 0;
	};
	ROCOCO_INTERFACE IColourOutputControl
	{
		virtual void SetOutputColour(RGBAb colour) = 0;
	};
# ifndef _WIN32
	ROCOCO_API int sscanf_s(const char* buffer, const char* format, ...);
# endif

#ifdef USE_VSTUDIO_SAL
	template<size_t CAPACITY, typename... Args>
	inline int SafeFormat(_Out_writes_(CAPACITY) _Null_terminated_ char(&buffer)[CAPACITY], _Printf_format_string_ cstr format, Args... args)
	{
		return SafeFormat(buffer, CAPACITY, format, args...);
	}

	template<size_t CAPACITY, typename... Args>
	inline int SafeFormat(_Out_writes_(CAPACITY) _Null_terminated_ ROCOCO_WIDECHAR(&buffer)[CAPACITY], _Printf_format_string_ crwstr format, Args... args)
	{
		return SafeFormat(buffer, CAPACITY, format, args...);
	}

	template<size_t CAPACITY, typename... Args>
	inline int SecureFormat(_Out_writes_(CAPACITY) _Null_terminated_ char(&buffer)[CAPACITY], _Printf_format_string_ cstr format, Args... args)
	{
		return SecureFormat(buffer, CAPACITY, format, args...);
	}

	template<size_t CAPACITY, typename... Args>
	inline int SecureFormat(_Out_writes_(CAPACITY) _Null_terminated_ ROCOCO_WIDECHAR(&buffer)[CAPACITY], _Printf_format_string_ crwstr format, Args... args)
	{
		return SecureFormat(buffer, CAPACITY, format, args...);
	}
#else
	template<size_t CAPACITY, typename... Args>
	inline int SafeFormat(char(&buffer)[CAPACITY], cstr format, Args... args)
	{
		return SafeFormat(buffer, CAPACITY, format, args...);
	}

	template<size_t CAPACITY, typename... Args>
	inline int SafeFormat(ROCOCO_WIDECHAR(&buffer)[CAPACITY], crwstr format, Args... args)
	{
		return SafeFormat(buffer, CAPACITY, format, args...);
	}

	template<size_t CAPACITY, typename... Args>
	inline int SecureFormat(char(&buffer)[CAPACITY], cstr format, Args... args)
	{
		return SecureFormat(buffer, CAPACITY, format, args...);
	}

	template<size_t CAPACITY, typename... Args>
	inline int SecureFormat(ROCOCO_WIDECHAR(&buffer)[CAPACITY], crwstr format, Args... args)
	{
		return SecureFormat(buffer, CAPACITY, format, args...);
	}
#endif

	struct IStringBuffer
	{
		virtual char* GetBufferStart() = 0;
		virtual size_t Capacity() const = 0;
	};

	ROCOCO_API cstr GetFinalNull(cstr s);
	ROCOCO_API cstr GetRightSubstringAfter(cstr s, char c);
	ROCOCO_API cstr GetFileExtension(cstr s);

	ROCOCO_API crwstr GetFinalNull(crwstr s);
	ROCOCO_API crwstr GetRightSubstringAfter(crwstr s, ROCOCO_WIDECHAR c);
	ROCOCO_API crwstr GetFileExtension(crwstr s);

	// TODO - replace Eq as a function call with Eq as a compiler intrinsic / instruction PcmpIStr
	ROCOCO_API bool Eq(crwstr a, crwstr b);
	ROCOCO_API bool Eq(cstr a, cstr b);
	ROCOCO_API bool Eq(cr_substring a, cstr b);
	inline bool Eq(cstr a, cr_substring b) { return Eq(b, a); }
	ROCOCO_API bool EqI(cstr a, cstr b);
	ROCOCO_API bool EqI(crwstr a, crwstr b);
	ROCOCO_API bool StartsWith(cstr bigString, cstr prefix);
	ROCOCO_API bool EndsWith(cstr bigString, cstr suffix);
	ROCOCO_API bool EndsWith(fstring bigString, cstr suffix);

	// Case insensitive check
	ROCOCO_API bool EndsWithI(cstr bigString, cstr suffix);

	// Decodes the UTF-8 code point at [p], advances [p] past it and returns it. [p] must be before [end]. A malformed, overlong or truncated sequence, or an encoded surrogate, returns U+FFFD and advances [p] by one byte, so a caller always makes progress
	ROCOCO_API char32_t ReadUTF8CodePoint(const char*& p, const char* end);

	// UTF-8 caret helpers. A byte offset is a code point boundary as ReadUTF8CodePoint decodes the text, so each byte of a malformed sequence is a code point of its own
	// Returns the byte offset that is [codePointDelta] code points from the boundary at or before [byteOffset], clamped to [0, length]
	[[nodiscard]] ROCOCO_API int32 MoveUTF8Offset(const char* text, int32 length, int32 byteOffset, int32 codePointDelta);

	// Returns the last code point boundary at or before [byteOffset], clamped to [0, length]. Use it to truncate UTF-8 without splitting a code point
	[[nodiscard]] ROCOCO_API int32 AlignUTF8Offset(const char* text, int32 length, int32 byteOffset);

	// Encodes [codePoint] as UTF-8 and returns the number of bytes written, 1 to 4. A surrogate or a value above 0x10FFFF encodes U+FFFD
	[[nodiscard]] ROCOCO_API int32 EncodeUTF8(char32_t codePoint, char output[4]);

	// Decodes the UTF-16 code point at [p], advances [p] past it and returns it. [p] must be before [end]. A lone surrogate returns U+FFFD and advances [p] by one unit
	ROCOCO_API char32_t ReadUTF16CodePoint(const wchar_t*& p, const wchar_t* end);

	// Returns the code point when [units] holds exactly one, as one UTF-16 unit or a surrogate pair, else 0. Use it for the characters ToUnicodeEx and WM_CHAR produce for a key
	[[nodiscard]] ROCOCO_API char32_t SingleUTF16CodePoint(const wchar_t* units, int32 count);

	// Converts [length] bytes of UTF-8 to UTF-16, with code points above the Basic Multilingual Plane as surrogate pairs and malformed bytes as U+FFFD, as ReadUTF8CodePoint decodes them.
	// Writes at most [capacity] units to [output], which may be null when [capacity] is 0, and returns the number of units the whole conversion needs. Nothing is null terminated.
	// So the UTF-16 index of a UTF-8 caret at a code point boundary is UTF8ToUTF16(text, caret, nullptr, 0)
	[[nodiscard]] ROCOCO_API int32 UTF8ToUTF16(const char* text, int32 length, wchar_t* output, int32 capacity);

	ROCOCO_API bool StartsWith(crwstr bigString, crwstr prefix);

	ROCOCO_API bool StartsWithI(cstr bigString, cstr prefix);
	ROCOCO_API bool StartsWithI(crwstr bigString, crwstr prefix);
	ROCOCO_API bool EndsWith(crwstr bigString, crwstr suffix);

	ROCOCO_API void SetStringAllocator(IAllocator* a);

	struct HStringData
	{
		cstr currentBuffer;
		size_t length;
		size_t refCount;
	};

	// Heap based persistent string. When empty, such as when default constructed, it points to an empty string ""
	class HString
	{
	private:
		HStringData* data;
	public:
		ROCOCO_API HString();
		ROCOCO_API HString(HString&& other) noexcept;
		ROCOCO_API HString(cstr s);
		ROCOCO_API HString(const HString& s);		
		ROCOCO_API HString& operator = (const HString& s);
		ROCOCO_API HString& operator = (cstr s);
		ROCOCO_API ~HString();

		cstr c_str() const
		{
			return data->currentBuffer;
		}

		ROCOCO_API const fstring to_fstring() const;

		operator fstring() const
		{
			return to_fstring();
		}

		operator cstr() const
		{
			return c_str();
		}

		size_t length() const
		{
			return data->length;
		}

		ROCOCO_API size_t ComputeHash() const;
	};

	ROCOCO_API void Format(OUT HString& target, cstr format, ...);

	inline bool operator == (const HString& a, const HString& b)
	{
		return Eq(a, b);
	}

	inline bool operator == (const HString& a, cstr b)
	{
		return Eq(a, b);
	}

	inline bool operator == (cstr a, const HString& b)
	{
		return Eq(a, b);
	}

	inline bool operator != (const HString& a, const HString& b)
	{
		return !(a == b);
	}

	ROCOCO_INTERFACE StringBuilder
	{
#ifdef	USE_VSTUDIO_SAL
		virtual StringBuilder& AppendFormat(_Printf_format_string_ const char* format, ...) = 0;
#else
		virtual StringBuilder& AppendFormat(const char* format, ...) = 0;
#endif
		virtual StringBuilder& operator << (cstr text) = 0;
		virtual StringBuilder& operator << (fstring text) = 0;
		virtual StringBuilder& operator << (const HString& text) = 0;
		virtual StringBuilder& AppendChar(char c) = 0;
		virtual StringBuilder& operator << (int32 value) = 0;
		virtual StringBuilder& operator << (uint32 value) = 0;
		virtual StringBuilder& operator << (int64 value) = 0;
		virtual StringBuilder& operator << (uint64 value) = 0;
		virtual StringBuilder& operator << (float value) = 0;
		virtual StringBuilder& operator << (double value) = 0;
		virtual fstring operator * () const = 0;
		virtual void Clear() = 0;
		virtual int32 Length() const = 0;
		// nChars should be negative, so -1 => reverse one char back, -3 = reverse 3 chars back
		virtual void Undo(int nChars) = 0;

		enum CursorState 
		{
			// Appends to the string in the buffer
			BUILD_EXISTING = 0
		};
	};

	struct HStringPopulator: IStringPopulator
	{
		HString& target;

		HStringPopulator(HString& _target): target(_target)
		{

		}

		void Populate(cstr text) override
		{
			target = text;
		}
	};

	struct IDynamicStringBuilder
	{
		virtual StringBuilder& Builder() = 0;
		virtual void Free() = 0;
	};

	ROCOCO_API IDynamicStringBuilder* CreateDynamicStringBuilder(size_t initialCapacity);

	ROCOCO_API void AppendAsciiCode(StringBuilder& sb, char c);
	ROCOCO_API void AppendEscapedSexyString(StringBuilder& sb, cstr text);

	class StackStringBuilder : public StringBuilder
	{
	private:
		char* buffer;
		size_t capacity;
		int32 length;
	public:
		ROCOCO_API StackStringBuilder(char* _buffer, size_t _capacity);
		ROCOCO_API StackStringBuilder(char* _buffer, size_t _capacity, CursorState type);
		fstring operator * () const override { return fstring{ buffer, length }; }
#ifdef USE_VSTUDIO_SAL
		ROCOCO_API StringBuilder& AppendFormat(_Printf_format_string_ const char* format, ...) override;
#else
		ROCOCO_API StringBuilder& AppendFormat(const char* format, ...) override;
#endif
		ROCOCO_API StringBuilder& operator << (cstr text) override;
		ROCOCO_API StringBuilder& operator << (fstring text) override;
		ROCOCO_API StringBuilder& operator << (const HString& text) override;
		ROCOCO_API StringBuilder& AppendChar(char c) override;
		ROCOCO_API StringBuilder& operator << (int32 value)  override;
		ROCOCO_API StringBuilder& operator << (uint32 value) override;
		ROCOCO_API StringBuilder& operator << (int64 value)  override;
		ROCOCO_API StringBuilder& operator << (uint64 value) override;
		ROCOCO_API StringBuilder& operator << (float value) override;
		ROCOCO_API StringBuilder& operator << (double value) override;
		ROCOCO_API void Clear() override;
		ROCOCO_API int32 Length() const override;
		ROCOCO_API void Undo(int nChars) override;
	};

	// Duplicates the item as a null terminated string on the stack, then invokes the populator with a reference to the string pointer
	ROCOCO_API void Populate(Strings::cr_substring item, IStringPopulator& populator);

	ROCOCO_API Substring RightOfFirstChar(char c, cr_substring token);
	ROCOCO_API cstr ReverseFind(char c, cr_substring token);
	ROCOCO_API cstr FindChar(cstr token, char c);

	ROCOCO_API bool IsCapital(char c);
	ROCOCO_API bool IsLowerCase(char c);
	ROCOCO_API bool IsAlphabetical(char c);
	ROCOCO_API bool IsNumeric(char c);
	ROCOCO_API bool IsAlphaNumeric(char c);
	ROCOCO_API bool IsFQNamespace(cr_substring s);
	ROCOCO_API bool IsAlphaNumeric(cr_substring s);

	ROCOCO_API size_t HashArg(cstr text);
	ROCOCO_API int32 HashArg(cstr s, int64 length);
	ROCOCO_API int32 HashArg(int32 x);
	ROCOCO_API int32 HashArg(int64 x);
	ROCOCO_API uint64 XXHash64Arg(const void* buffer, size_t nBytesLength);

	ROCOCO_API int WriteToStandardOutput(const char* text, ...);
	ROCOCO_API int WriteToStandardOutput(cstr text, ...);

	ROCOCO_API int32 StringLength(const char* s);
	ROCOCO_API int32 StringLength(crwstr s);
	ROCOCO_API void CopyString(char* dest, size_t capacity, const char* source);
	ROCOCO_API void CopyString(char* dest, size_t capacity, const char* source, size_t nChars);

	ROCOCO_API void StringCat(char* buf, cstr source, int maxChars);
	ROCOCO_API void StringCat(ROCOCO_WIDECHAR* buf, crwstr source, int maxChars);

	ROCOCO_API size_t rlen(cstr s);
	ROCOCO_API int StrCmpN(cstr a, cstr b, size_t len);

	ROCOCO_API int32 Compare(cstr a, cstr b);
	ROCOCO_API int32 CompareI(cstr a, cstr b);
	ROCOCO_API int32 CompareI(cstr a, cstr b, size_t count);
	ROCOCO_API int32 Compare(cstr a, cstr b, size_t count);

	ROCOCO_API int32 Compare(crwstr a, crwstr b);
	ROCOCO_API int32 CompareI(crwstr a, crwstr b);
	ROCOCO_API int32 CompareI(crwstr a, crwstr b, size_t count);
	ROCOCO_API int32 Compare(crwstr a, crwstr b, size_t count);

	ROCOCO_API crwstr FindSubstring(crwstr bigString, crwstr subString);
	ROCOCO_API cstr FindSubstring(cstr bigString, cstr subString);

	ROCOCO_API int LevenshteinDistance(cstr source, cstr target);

	ROCOCO_API bool StartsWith(cr_substring token, const fstring& prefix);
	ROCOCO_API bool StartsWith(cstr token, cr_substring prefix);
	ROCOCO_API ptrdiff_t Length(cr_substring token);
	ROCOCO_API bool Eq(const fstring& a, cr_substring b);
	ROCOCO_API bool Eq(cr_substring a, const fstring& b);
	ROCOCO_API bool Eq(cr_substring a, cr_substring b);
	ROCOCO_API bool IsEmpty(cr_substring token);

	ROCOCO_API void ReplaceChar(char* buffer, size_t capacity, char target, char replacement);
	
#ifdef USE_VSTUDIO_SAL
	ROCOCO_API int32 Format(U8FilePath& path, _Printf_format_string_ cstr format, ...);
	ROCOCO_API int32 Format(WideFilePath& path, _Printf_format_string_ crwstr format, ...);
#else
	ROCOCO_API int32 Format(U8FilePath& path, cstr format, ...);
	ROCOCO_API int32 Format(WideFilePath& path, crwstr format, ...);
#endif

	ROCOCO_API int32 MakePath(U8FilePath& combinedPath, cstr rootDirectory, cstr subdirectory);
	ROCOCO_API void Assign(U8FilePath& dest, crwstr wideSrc);
	ROCOCO_API void Assign(U8FilePath& dest, const char* src);
	ROCOCO_API void Assign(WideFilePath& dest, const char* src);
	ROCOCO_API void Assign(U32FilePath& dest, const char32_t* wideSrc);

	ROCOCO_API void ValidateFQNamespace(cstr fqName);
	ROCOCO_API void ValidateFQNameIdentifier(cstr fqName);

	[[nodiscard]] ROCOCO_API uint32 FastHash(cstr text);

	ROCOCO_API void SplitString(cstr text, size_t length, IStringPopulator& onSubString, cstr delimiter);

	ROCOCO_API const char* GetSubString(const char* s, const char* subString);

	struct SecureHashInfo
	{
		bool operator == (const SecureHashInfo& other) const
		{
			return Eq(hash, other.hash);
		}

		char hash[65];
	};

	ROCOCO_API void GetSecureHashInfo(SecureHashInfo& info, const char* buffer, size_t bufferLength);

	template<uint32 capacity>
	struct PopulationBuffer : IStringPopulator
	{
		char data[capacity];
		operator cstr() const { return data; }

		void Populate(cstr text) override
		{
			CopyString(data, capacity, text);
		}
	};

	namespace CLI
	{
		struct CommandLineOption
		{
			fstring prefix;
			fstring helpString;
		};

		struct CommandLineOptionInt32
		{
			CommandLineOption spec;

			// The default value of the command line optin if the command is omitted
			int32 defaultValue;

			// The final minimum clamp value, applied to both the default value and overriden values supplied by the command line
			int32 minValue;

			// The final maximum clamp value, applied to both the default value and overriden values supplied by the command line
			int32 maxValue;
		};

		ROCOCO_API int GetClampedCommandLineOption(const CommandLineOptionInt32& option);

		ROCOCO_API bool HasSwitch(const CommandLineOption& option);

		// Returns the first occurrence of [prefix] that begins at the start of [commandLine], or immediately after whitespace or a quote. Returns nullptr if there is none.
		ROCOCO_API cstr FindCommandLinePrefix(cstr commandLine, const fstring& prefix);

		// Example, if prefix = '-title:' and a command line contains a substring -title:MHOST or -title:"MHOST" then string 'MHOST' will be copied to the buffer, otherwise the [defaultString] is used. Do not supply null for any argument.
		// The prefix is matched only at the start of the command line, or immediately after whitespace or a quote, so that -view: is not found inside -preview:.
		ROCOCO_API void GetCommandLineArgument(const fstring& prefix, cstr commandLine, char* buffer, size_t capacity, cstr defaultString);
	}

	ROCOCO_INTERFACE ICharBuilder
	{
		virtual void Clear() = 0;
		virtual void Resize(size_t nChars) = 0;
		virtual size_t Size() const = 0;
		virtual char* WriteBuffer() = 0;
		virtual cstr c_str() const = 0;
	};
} // Rococo::Strings


#ifdef INCLUDED_ROCOCO_REFLECTOR
# include <rococo.strings.reflection.h>
#endif