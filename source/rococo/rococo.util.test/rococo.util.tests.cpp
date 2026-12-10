// rococo.util tests. Run with no arguments to run every test in order, or with a test name to run just that test.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <rococo.types.h>
#include <rococo.debugging.h>
#include <rococo.os.h>
#include <rococo.strings.h>
#include <rococo.parse.h>
#include <rococo.reflector.h>
#include <rococo.io.h>
#include <rococo.events.h>
#include <rococo.allocators.h>
#include <rococo.functional.h>
#include <rococo.package.h>
#include <sexy.types.h>
#include <rococo.maths.h>
#include <rococo.renderer.types.h>
#include <3D/rococo.mesh.deformers.h>
#include <rococo.renderer.snapshots.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <malloc.h>
#include <new>
#include <limits>
#include <vector>
#include <string>

using namespace Rococo;
using namespace Rococo::Strings;

static void validateEq(cstr a, cstr b, cstr function, int line)
{
	if (a == nullptr && b == nullptr)
	{
		return;
	}

	if (a == nullptr || b == nullptr || !Eq(a, b))
	{
		Throw(0, "\t%s #%d: Validation failure. LHS(%s) != RHS(%s)", function, line, a ? a : "<null>", b ? b : "<null>");
	}
}

#define ValidateEq(a, b) validateEq(a, b, __ROCOCO_FUNCTION__, __LINE__);

// ---------------------------------------------------------------------------------------------------------------------
// Tests for the rococo.util review fixes. Each throws an IException on failure.
// ---------------------------------------------------------------------------------------------------------------------

namespace Rococo::Parse
{
	ROCOCO_API bool IsDecimal(cstr x);
}

namespace Rococo::Windows
{
	ROCOCO_API int32 WheelDeltaToScrollLines(int32 wheelDelta, bool& scrollByPage);
}

#define CHECK(condition) if (!(condition)) Throw(0, "\t%s #%d: Check failed: %s", __ROCOCO_FUNCTION__, __LINE__, #condition);

template<class LAMBDA> bool Throws(LAMBDA lambda)
{
	try
	{
		lambda();
	}
	catch (IException&)
	{
		return true;
	}

	return false;
}

template<class LAMBDA> HString ThrownMessage(LAMBDA lambda)
{
	try
	{
		lambda();
	}
	catch (IException& ex)
	{
		return HString(ex.Message());
	}

	return HString("<nothing thrown>");
}

void EndsWithDoesNotReadBeforeTheString()
{
	// The bytes before the string spell the suffix. Reading before the string would see them and report a match
	char block[] = "ab";
	cstr b = block + 1;
	CHECK(!EndsWith(b, "ab"));
	CHECK(!EndsWithI(b, "AB"));
	CHECK(!EndsWith(fstring{ b, 1 }, "ab"));

	wchar_t wblock[] = L"ab";
	CHECK(!EndsWith(wblock + 1, L"ab"));

	CHECK(EndsWith("image.png", ".png"));
	CHECK(EndsWith("b", "b"));
	CHECK(!EndsWith("a", ".png"));
	CHECK(EndsWith(L"image.png", L".png"));
	CHECK(EndsWithI("IMAGE.PNG", ".png"));
}

void AppendAsciiCodeWritesTwoHexDigits()
{
	char buf[16];
	{
		StackStringBuilder sb(buf, sizeof buf);
		AppendAsciiCode(sb, (char)0x0B);
		ValidateEq(buf, "0B");
	}
	{
		StackStringBuilder sb(buf, sizeof buf);
		AppendAsciiCode(sb, (char)0x7F);
		ValidateEq(buf, "7F");
	}
	{
		StackStringBuilder sb(buf, sizeof buf);
		AppendAsciiCode(sb, (char)(unsigned char)0xE9);
		ValidateEq(buf, "E9");
	}
	{
		StackStringBuilder sb(buf, sizeof buf);
		AppendAsciiCode(sb, (char)0x1A);
		ValidateEq(buf, "1A");
	}
}

void AppendEscapedSexyStringEscapesControlsAmpersandAndQuote()
{
	char buf[64];
	StackStringBuilder sb(buf, sizeof buf);
	AppendEscapedSexyString(sb, "a\x1F" "b\x7F" "c&d\"e\n");
	// The sexy parser reads &x as two hex digits, && as & and &" as "
	ValidateEq(buf, "a&x1Fb&x7Fc&&d&\"e&n");
}

void TryParseDecimalNegativeWithLeadingZeros()
{
	using namespace Rococo::Parse;

	int32 i32 = 0;
	CHECK(TryParseDecimal(i32, "-02147483648") == PARSERESULT_GOOD);
	CHECK(i32 == std::numeric_limits<int32>::min());

	CHECK(TryParseDecimal(i32, "-0002147483649") == PARSERESULT_OVERFLOW);

	int64 i64 = 0;
	CHECK(TryParseDecimal(i64, "-09223372036854775808") == PARSERESULT_GOOD);
	CHECK(i64 == std::numeric_limits<int64>::min());
}

void TryParseDecimalDetectsOverflow()
{
	using namespace Rococo::Parse;

	int32 i32 = 0;
	CHECK(TryParseDecimal(i32, "2147483647") == PARSERESULT_GOOD);
	CHECK(i32 == 2147483647);
	CHECK(TryParseDecimal(i32, "-2147483648") == PARSERESULT_GOOD);
	CHECK(i32 == std::numeric_limits<int32>::min());
	CHECK(TryParseDecimal(i32, "2147483648") == PARSERESULT_OVERFLOW);
	CHECK(TryParseDecimal(i32, "-2147483649") == PARSERESULT_OVERFLOW);
	CHECK(TryParseDecimal(i32, "10000000000") == PARSERESULT_OVERFLOW);
	CHECK(TryParseDecimal(i32, "99999999999999999999") == PARSERESULT_OVERFLOW);
	CHECK(TryParseDecimal(i32, "00000000000000000042") == PARSERESULT_GOOD);
	CHECK(i32 == 42);
	CHECK(TryParseDecimal(i32, "+17") == PARSERESULT_GOOD);
	CHECK(i32 == 17);

	int64 i64 = 0;
	CHECK(TryParseDecimal(i64, "9223372036854775807") == PARSERESULT_GOOD);
	CHECK(i64 == std::numeric_limits<int64>::max());
	CHECK(TryParseDecimal(i64, "-9223372036854775808") == PARSERESULT_GOOD);
	CHECK(i64 == std::numeric_limits<int64>::min());
	CHECK(TryParseDecimal(i64, "9223372036854775808") == PARSERESULT_OVERFLOW);
	CHECK(TryParseDecimal(i64, "100000000000000000000") == PARSERESULT_OVERFLOW);
	CHECK(TryParseDecimal(i64, "-12") == PARSERESULT_GOOD);
	CHECK(i64 == -12);
}

void TryParseDecimalRejectsEmpty()
{
	using namespace Rococo::Parse;

	int32 i32 = 0;
	CHECK(TryParseDecimal(i32, "") == PARSERESULT_BAD_DECIMAL_DIGIT);
	CHECK(TryParseDecimal(i32, "-") == PARSERESULT_BAD_DECIMAL_DIGIT);
	CHECK(TryParseDecimal(i32, "+") == PARSERESULT_BAD_DECIMAL_DIGIT);
	CHECK(TryParseDecimal(i32, "12a") == PARSERESULT_BAD_DECIMAL_DIGIT);

	int64 i64 = 0;
	CHECK(TryParseDecimal(i64, "") == PARSERESULT_BAD_DECIMAL_DIGIT);
	CHECK(TryParseDecimal(i64, "-") == PARSERESULT_BAD_DECIMAL_DIGIT);
}

void IsDecimalRejectsJunk()
{
	using namespace Rococo::Parse;

	CHECK(IsDecimal("1"));
	CHECK(IsDecimal("-1.5"));
	CHECK(IsDecimal("1.5e3"));
	CHECK(IsDecimal("1.5E-3"));
	CHECK(IsDecimal(".5"));
	CHECK(IsDecimal("1."));
	CHECK(!IsDecimal("1.abc"));
	CHECK(!IsDecimal("1.5.5"));
	CHECK(!IsDecimal("1.5x"));
	CHECK(!IsDecimal("-"));
	CHECK(!IsDecimal("+"));
	CHECK(!IsDecimal("."));
	CHECK(!IsDecimal("1e"));
	CHECK(!IsDecimal("1e+"));
	CHECK(!IsDecimal(""));
}

void TryParseFloatDetectsDoubleOverflow()
{
	using namespace Rococo::Parse;

	double d = 0;
	CHECK(TryParseFloat(d, "1e999") == PARSERESULT_OVERFLOW);
	CHECK(TryParseFloat(d, "-1e999") == PARSERESULT_OVERFLOW);

	std::string big = "1";
	big.append(400, '0');
	CHECK(TryParseFloat(d, big.c_str()) == PARSERESULT_OVERFLOW);

	CHECK(TryParseFloat(d, "2.5") == PARSERESULT_GOOD);
	CHECK(d == 2.5);

	float f = 0;
	CHECK(TryParseFloat(f, "1e99") == PARSERESULT_OVERFLOW);
}

void FullRangeFloatAndDoubleIncludeNegatives()
{
	using namespace Rococo::Reflection;

	auto mf = ReflectionMetaData::Default().FullRange(0.0f);
	CHECK(mf.hasMinmax);
	CHECK(mf.min.f32Value == std::numeric_limits<float>::lowest());
	CHECK(mf.max.f32Value == std::numeric_limits<float>::max());

	auto md = ReflectionMetaData::Default().FullRange(0.0);
	CHECK(md.min.f64Value == std::numeric_limits<double>::lowest());
	CHECK(md.max.f64Value == std::numeric_limits<double>::max());
}

void GetFileExtensionIgnoresDotsInDirectories()
{
	CHECK(GetFileExtension("c:\\a.b\\file") == nullptr);
	CHECK(GetFileExtension("c:/a.b/file") == nullptr);
	ValidateEq(GetFileExtension("c:\\a.b\\file.txt"), ".txt");
	ValidateEq(GetFileExtension("file.tar.gz"), ".gz");
	ValidateEq(GetFileExtension(".hidden"), ".hidden");
	CHECK(GetFileExtension("") == nullptr);
	CHECK(GetFileExtension("noext") == nullptr);

	CHECK(GetFileExtension(L"c:\\a.b\\file") == nullptr);
	CHECK(wcscmp(GetFileExtension(L"c:\\a.b\\file.txt"), L".txt") == 0);
}

void TrySwapExtensionWithDotsInDirectories()
{
	U8FilePath path;
	SafeFormat(path.buf, "c:/a.b/file");
	CHECK(IO::TrySwapExtension(path, nullptr, ".x"));
	ValidateEq(path.buf, "c:/a.b/file.x");

	SafeFormat(path.buf, "c:/a.b/file");
	CHECK(!IO::TrySwapExtension(path, ".b", ".x"));
	ValidateEq(path.buf, "c:/a.b/file");

	SafeFormat(path.buf, "c:/a.b/file.png");
	CHECK(IO::TrySwapExtension(path, ".png", ".dds"));
	ValidateEq(path.buf, "c:/a.b/file.dds");
}

void ForEachOccurenceWithEmptyTerm()
{
	cstr text = "abcabc";
	Substring sText{ text, text + 6 };
	Substring sEmpty{ text, text };

	int calls = 0;
	int count = ForEachOccurence(sText, sEmpty, [&calls](cr_substring) { calls++; });
	CHECK(count == 0);
	CHECK(calls == 0);

	cstr term = "bc";
	Substring sTerm{ term, term + 2 };
	count = ForEachOccurence(sText, sTerm, [&calls](cr_substring) { calls++; });
	CHECK(count == 2);
	CHECK(calls == 2);
}

// Scribbles over memory as it is freed, so that reading a freed string is visible
struct ScribblingAllocator : IAllocator
{
	void* Allocate(size_t capacity) override
	{
		return malloc(capacity);
	}

	void FreeData(void* data) override
	{
		if (data)
		{
			// volatile, otherwise the optimizer removes the stores as dead before free
			volatile uint8* bytes = (volatile uint8*)data;
			size_t len = _msize(data);
			for (size_t i = 0; i < len; i++) bytes[i] = 0xDD;
			free(data);
		}
	}

	void* Reallocate(void* ptr, size_t capacity) override
	{
		return realloc(ptr, capacity);
	}

	void AtRelease(FN_AllocatorReleaseFunction) override
	{
	}

	size_t EvaluateHeapSize() override
	{
		return 0;
	}
};

void HStringAssignFromInteriorPointer()
{
	static ScribblingAllocator scribbler;
	SetStringAllocator(&scribbler);

	try
	{
		HString s = "hello world";
		s = s.c_str() + 6;
		ValidateEq(s.c_str(), "world");
		CHECK(s.length() == 5);

		HString t = "same";
		t = t.c_str();
		ValidateEq(t.c_str(), "same");
	}
	catch (...)
	{
		SetStringAllocator(nullptr);
		throw;
	}

	SetStringAllocator(nullptr);
}

// An in-memory carpenter table: one Int32 column and one String column
struct MemoryBinarySource : IO::IBinarySource
{
	std::vector<uint8> bytes;
	size_t readPos = 0;

	void String(cstr s)
	{
		size_t len = strlen(s);
		bytes.push_back((uint8)len);
		bytes.insert(bytes.end(), (const uint8*)s, (const uint8*)s + len);
	}

	template<class T> void Pod(T value)
	{
		bytes.insert(bytes.end(), (const uint8*)&value, (const uint8*)&value + sizeof(T));
	}

	uint32 Read(uint32 capacity, void* pElements) override
	{
		if (readPos + capacity > bytes.size())
		{
			Throw(0, "MemoryBinarySource: read past end");
		}

		memcpy(pElements, bytes.data() + readPos, capacity);
		readPos += capacity;
		return capacity;
	}

	void Free() override
	{
	}
};

void ParseTableRowsReadsStrings()
{
	MemoryBinarySource src;
	src.String("Rococo.Carpenter.BinaryTable");
	src.String("1.0.0.0");
	src.String("[BeginMagic");
	src.Pod<int32>(0x12345678);
	src.Pod<int64>(0x12345678ABCDEF42);
	src.Pod<float>(3.1415926535897931f);
	src.Pod<double>(3.1415926535897931);
	src.String("EndMagic]");
	src.String("Source: test.xlsx");
	src.String("Table: Numbers");
	src.Pod<int32>(2);
	src.String("[BeginColumns:");
	src.Pod<int32>(2);
	src.String("Types");
	src.String("Int32");
	src.String("String");
	src.String("C++Types");
	src.String("int32");
	src.String("HString");
	src.String("Titles");
	src.String("Number");
	src.String("Name");
	src.String("EndColumns]");
	src.String("[BeginRows");
	src.Pod<int32>(0);
	src.Pod<int32>(1);
	src.String("one");
	src.Pod<int32>(1);
	src.Pod<int32>(2);
	src.String("two");
	src.String("EndRows]");

	struct Builder : IO::ITableRowBuilder
	{
		std::string excel, table, titles, rows;

		void OnColumns(int numberOfColumns, const IO::ColumnHeader* headers) override
		{
			for (int i = 0; i < numberOfColumns; i++)
			{
				titles += headers[i].name;
				titles += ";";
			}
		}

		void OnHeaders(const IO::TableRowHeaders& headers) override
		{
			excel = headers.ExcelFile;
			table = headers.TableName;
		}

		void OnRow(IO::ITableRowData& row) override
		{
			int32 n = row.NextInt32();
			fstring s = row.NextTempString();
			char buf[64];
			SafeFormat(buf, "%d=%s;", n, s.buffer);
			rows += buf;
		}
	} builder;

	IO::ParseTableRows(src, builder);

	ValidateEq(builder.excel.c_str(), "test.xlsx");
	ValidateEq(builder.table.c_str(), "Numbers");
	ValidateEq(builder.titles.c_str(), "Number;Name;");
	ValidateEq(builder.rows.c_str(), "1=one;2=two;");
}

struct SmallEvent : Events::EventArgs
{
	int32 a;
	int32 b;
};

void PostCopiesOnlyTheEventSize()
{
	static_assert(sizeof(SmallEvent) == 16);

	// Put the event in the last 16 bytes of a page, followed by a page that cannot be read
	SYSTEM_INFO si;
	GetSystemInfo(&si);
	size_t pageSize = si.dwPageSize;

	uint8* pages = (uint8*)VirtualAlloc(nullptr, 2 * pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
	CHECK(pages != nullptr);
	DWORD oldProtect;
	CHECK(VirtualProtect(pages + pageSize, pageSize, PAGE_NOACCESS, &oldProtect));

	struct Observer : Events::IObserver
	{
		int32 a = 0;
		int32 b = 0;
		int count = 0;

		void OnEvent(Events::Event& ev) override
		{
			auto& se = (SmallEvent&)ev.args;
			a = se.a;
			b = se.b;
			count++;
		}
	} observer;

	try
	{
		AutoFree<Events::IPublisherSupervisor> publisher = Events::CreatePublisher();
		auto id = publisher->CreateEventIdFromVolatileString("test.small-event");
		publisher->Subscribe(&observer, id);

		SmallEvent* ev = new (pages + pageSize - sizeof(SmallEvent)) SmallEvent();
		ev->a = 17;
		ev->b = 42;
		publisher->Post(*ev, id);
		publisher->Deliver();

		CHECK(observer.count == 1);
		CHECK(observer.a == 17);
		CHECK(observer.b == 42);
		publisher->Unsubscribe(&observer);
	}
	catch (...)
	{
		VirtualFree(pages, 0, MEM_RELEASE);
		throw;
	}

	VirtualFree(pages, 0, MEM_RELEASE);
}

// A minimal atomic s-expression with a source, enough for Sex::Throw(...) to build its exception
struct MockSource : Sex::ISourceCode
{
	Vec2i origin{ 1,1 };
	cstr text = "token";

	refcount_t AddRef() override { return 1; }
	refcount_t Release() override { return 1; }
	const Vec2i& Origin() const override { return origin; }
	cstr SourceStart() const override { return text; }
	const int SourceLength() const override { return 5; }
	cstr Name() const override { return "mock.sxy"; }
	const IPackage* Package() const override { return nullptr; }
};

struct MockExpression;

struct MockTree : Sex::ISParserTree
{
	MockSource source;
	Sex::ISExpression* root = nullptr;

	refcount_t AddRef() override { return 1; }
	refcount_t Release() override { return 1; }
	Sex::ISExpression& Root() override { return *root; }
	const Sex::ISExpression& Root() const override { return *root; }
	Sex::ISParser& Parser() override { Throw(0, "MockTree::Parser not implemented"); }
	const Sex::ISourceCode& Source() const override { return source; }
	size_t EnumerateComments(Sex::cr_sex, Rococo::Function<void(cstr item)>) const override { return 0; }
	void Lock(Sex::ISTransformResolver&) override {}
	void Unlock() override {}
};

struct MockExpression : Sex::ISExpression
{
	MockTree tree;

	MockExpression() { tree.root = this; }

	cstr c_str() const override { return "token"; }
	const Vec2i Start() const override { return { 1,1 }; }
	const Vec2i End() const override { return { 6,1 }; }
	Sex::EXPRESSION_TYPE Type() const override { return Sex::EXPRESSION_TYPE_ATOMIC; }
	const sexstring String() const override { return nullptr; }
	const Sex::ISParserTree& Tree() const override { return tree; }
	int NumberOfElements() const override { return 0; }
	const Sex::ISExpression& GetElement(int) const override { Throw(0, "MockExpression has no elements"); }
	int GetIndexOf(const Sex::ISExpression&) const override { return -1; }
	const Sex::ISExpression* Parent() const override { return nullptr; }
	const Sex::ISExpression* GetOriginal() const override { return this; }
	bool operator == (const char* token) const override { return Eq(token, "token"); }
	void Free() override {}
	int TransformationDepth() const override { return 0; }
	Sex::IExpressionTransform& TransformThis(Sex::ISExpressionTransformations&) const override { Throw(0, "MockExpression cannot transform"); }
};

void ThrowSexWithLongMessage()
{
	MockExpression s;

	std::string longText(5000, 'A');
	HString msg = ThrownMessage([&s, &longText]() { Sex::Throw(s, "%s", longText.c_str()); });

	// The message is truncated to fit, but must still begin with the formatted text
	CHECK(StartsWith(msg.c_str(), "AAAAAAAAAA"));
	CHECK(msg.length() > 4000);

	HString shortMsg = ThrownMessage([&s]() { Sex::Throw(s, "short %d", 7); });
	CHECK(StartsWith(shortMsg.c_str(), "short 7"));
	CHECK(strstr(shortMsg.c_str(), "(near token)") != nullptr);
}

void PathFromAsciiRejectsLongPaths()
{
	struct Guarded
	{
		U32FilePath path;
		char32_t guard[1024];
	} g;

	for (auto& c : g.guard) c = U'#';

	std::string longPath(400, 'a');
	CHECK(Throws([&g, &longPath]() { IO::PathFromAscii(longPath.c_str(), g.path); }));
	CHECK(g.guard[0] == U'#');

	std::string okPath(259, 'b');
	IO::PathFromAscii(okPath.c_str(), g.path);
	CHECK(g.path.buf[258] == U'b' && g.path.buf[259] == 0);
}

void PathFromWideRejectsLongPaths()
{
	struct Guarded
	{
		U32FilePath path;
		char32_t guard[1024];
	} g;

	for (auto& c : g.guard) c = U'#';

	std::wstring longPath(400, L'a');
	CHECK(Throws([&g, &longPath]() { IO::PathFromWide(longPath.c_str(), g.path); }));
	CHECK(g.guard[0] == U'#');

	std::wstring okPath(259, L'b');
	IO::PathFromWide(okPath.c_str(), g.path);
	CHECK(g.path.buf[258] == U'b' && g.path.buf[259] == 0);
}

void AlignedFreeAcceptsNull()
{
	Memory::rococo_aligned_free(nullptr);

	void* p = Memory::rococo_aligned_malloc(16, 100);
	CHECK(p != nullptr);
	CHECK(((uintptr_t)p & 15) == 0);
	Memory::rococo_aligned_free(p);
}

void WideFormatOverflowThrows()
{
	std::wstring longText(400, L'w');
	WideFilePath path;
	CHECK(Throws([&path, &longText]() { Format(path, L"%ls", longText.c_str()); }));

	wchar_t small[8];
	int result = SafeFormat(small, L"%ls", L"0123456789");
	CHECK(result < 0);

	CHECK(SafeFormat(small, L"%ls", L"0123") == 4);
	CHECK(wcscmp(small, L"0123") == 0);
}

// A file in the temp directory, deleted when the test ends
struct TempFile
{
	wchar_t path[MAX_PATH];

	TempFile(cstr name, size_t length)
	{
		wchar_t dir[MAX_PATH];
		GetTempPathW(MAX_PATH, dir);
		SafeFormat(path, L"%lsrococo.util.test.%hs", dir, name);

		std::vector<char> data(length, 'x');
		IO::SaveBinaryFile(path, (const uint8*)data.data(), data.size());
	}

	~TempFile()
	{
		DeleteFileW(path);
	}
};

void LoadAsciiTextFileTooLargeThrows()
{
	TempFile file("too-large.txt", 100);

	char buffer[16];
	HString msg = ThrownMessage([&buffer, &file]() { IO::LoadAsciiTextFile(buffer, sizeof buffer, file.path); });
	CHECK(strstr(msg.c_str(), "too large") != nullptr);
	CHECK(strstr(msg.c_str(), "rococo.util.test.too-large.txt") != nullptr);
	CHECK(strstr(msg.c_str(), "16") != nullptr);
}

void LoadBinaryFileTooLargeThrows()
{
	TempFile file("too-large.bin", 100);

	struct Loader : IO::IBinaryFileLoader
	{
		std::vector<uint8> data;
		uint8* LockWriter(size_t length) override { data.resize(length); return data.data(); }
		void Unlock() override {}
	} loader;

	HString msg = ThrownMessage([&loader, &file]() { IO::LoadBinaryFile(loader, file.path, 10); });
	CHECK(strstr(msg.c_str(), "too large") != nullptr);
	CHECK(strstr(msg.c_str(), "rococo.util.test.too-large.bin") != nullptr);

	IO::LoadBinaryFile(loader, file.path, 1000);
	CHECK(loader.data.size() == 100);
}

void EnsureUserDocumentFolderRejectsPercent()
{
	HString msg = ThrownMessage([]() { IO::EnsureUserDocumentFolderExists(L"rococo-util-test%bad"); });
	CHECK(strstr(msg.c_str(), "illegal character '%'") != nullptr);
}

void InstallationMacroWithoutSlashThrows()
{
	wchar_t dir[MAX_PATH];
	GetTempPathW(MAX_PATH, dir);

	AutoFree<IO::IOSSupervisor> os = IO::GetIOS();
	AutoFree<IO::IInstallationSupervisor> installation = IO::CreateInstallationDirect(dir, *os);

	HString msg = ThrownMessage([&installation]() { installation->Macro("#mymacro", "!no/slash"); });
	CHECK(strstr(msg.c_str(), "!no/slash") != nullptr);
	CHECK(strstr(msg.c_str(), "did not end with slash") != nullptr);
}

void WheelDeltaInPageScrollMode()
{
	UINT oldLines = 3;
	SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &oldLines, 0);

	// Not persisted (fWinIni = 0) and restored below
	CHECK(SystemParametersInfoW(SPI_SETWHEELSCROLLLINES, WHEEL_PAGESCROLL, nullptr, 0));

	bool byPage = false;
	int32 up = Rococo::Windows::WheelDeltaToScrollLines(120, byPage);
	bool upByPage = byPage;
	int32 down = Rococo::Windows::WheelDeltaToScrollLines(-240, byPage);
	bool downByPage = byPage;

	SystemParametersInfoW(SPI_SETWHEELSCROLLLINES, oldLines, nullptr, 0);

	CHECK(upByPage && downByPage);
	CHECK(up == 1);
	CHECK(down == -2);

	CHECK(SystemParametersInfoW(SPI_SETWHEELSCROLLLINES, 3, nullptr, 0));
	int32 lines = Rococo::Windows::WheelDeltaToScrollLines(120, byPage);
	SystemParametersInfoW(SPI_SETWHEELSCROLLLINES, oldLines, nullptr, 0);
	CHECK(!byPage);
	CHECK(lines == 3);
}

void SecureHashOfHalfAGigabyte()
{
	// 2^29 bytes is 2^32 bits, the first length whose bit count does not fit in 32 bits
	std::vector<char> zeros(size_t(1) << 29, 0);

	SecureHashInfo info;
	GetSecureHashInfo(info, zeros.data(), zeros.size());
	// head -c 536870912 /dev/zero | sha256sum
	ValidateEq(info.hash, "9acca8e8c22201155389f65abbf6bc9723edc7384ead80503839f49dcc56d767");

	SecureHashInfo abc;
	GetSecureHashInfo(abc, "abc", 3);
	ValidateEq(abc.hash, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

struct NamedTest
{
	cstr name;
	void (*fn)();
};

// The Rococo.Package v1.0.0.0 layout: a text header that lists each file and its length, then each file followed by a null and a new line
struct TempPackage
{
	wchar_t path[MAX_PATH];

	TempPackage(cstr name, const char* const* files, size_t nFiles)
	{
		wchar_t dir[MAX_PATH];
		GetTempPathW(MAX_PATH, dir);
		SafeFormat(path, L"%lsrococo.util.test.%hs", dir, name);

		std::string fileList;
		for (size_t i = 0; i < nFiles; i++)
		{
			fileList += files[i];
			fileList += "\t1\n";
		}
		fileList += "\n";

		char fileCount[16];
		SafeFormat(fileCount, "%llu", (unsigned long long) nFiles);

		std::string afterLength = "\nStringFormat:UTF8\nByteOrder:AGEM\nFiles:";
		afterLength += fileCount;
		afterLength += "\n\n";
		afterLength += fileList;

		const char* version = "Rococo.Package:v1.0.0.0\nHeaderLength:";
		size_t headerLength = strlen(version) + 8 + afterLength.size();

		char headerLengthField[16];
		SafeFormat(headerLengthField, "%8llu", (unsigned long long) headerLength);

		std::string data = version;
		data += headerLengthField;
		data += afterLength;

		for (size_t i = 0; i < nFiles; i++)
		{
			data += 'x';
			data += '\0';
			data += '\n';
		}

		IO::SaveBinaryFile(path, (const uint8*)data.data(), data.size());
	}

	~TempPackage()
	{
		DeleteFileW(path);
	}
};

struct DirectoryList : Strings::IStringPopulator
{
	std::vector<std::string> dirs;

	void Populate(cstr dir) override
	{
		dirs.push_back(dir);
	}
};

// Several files in one directory must give one entry in the directory cache. The map's key equality has to compare the text, not the addresses of the keys
void PackageDirectoryCacheListsEachSubdirectoryOnce()
{
	const char* files[] = { "Dir/a.sxy", "Dir/b.sxy", "Dir/Sub/c.sxy", "Dir/Sub/d.sxy", "Top.sxy" };
	TempPackage file("dirs.sxyz", files, sizeof(files) / sizeof(files[0]));

	AutoFree<IPackageSupervisor> package = OpenZipPackage(file.path, "dirs");

	CHECK(package->BuildDirectoryCache("") == 1);
	DirectoryList root;
	package->ForEachDirInCache(root);
	CHECK(root.dirs.size() == 1);
	CHECK(root.dirs[0] == "Dir/");

	CHECK(package->BuildDirectoryCache("Dir/") == 1);
	DirectoryList dir;
	package->ForEachDirInCache(dir);
	CHECK(dir.dirs.size() == 1);
	CHECK(dir.dirs[0] == "Dir/Sub/");

	CHECK(package->BuildDirectoryCache("Dir/Sub/") == 0);
}

// ---------------------------------------------------------------------------------------------------------------------
// Command line arguments and trailing directory slashes
// ---------------------------------------------------------------------------------------------------------------------

static HString CommandLineArg(const fstring& prefix, cstr commandLine)
{
	char buffer[260];
	CLI::GetCommandLineArgument(prefix, commandLine, buffer, sizeof buffer, "<default>");
	return HString(buffer);
}

void GetCommandLineArgumentStopsAtTheBlank()
{
	// An unquoted value ends before the blank. It used to include the blank, so '-assets:Z:\a -level:x' gave 'Z:\a ' with a trailing space.
	HString assets = CommandLineArg("-assets:"_fstring, "-null-renderer -assets:Z:\\a\\b\\ -level:!x");
	ValidateEq(assets.c_str(), "Z:\\a\\b\\");

	HString level = CommandLineArg("-level:"_fstring, "-null-renderer -assets:Z:\\a\\b\\ -level:!x");
	ValidateEq(level.c_str(), "!x");

	HString onlyArg = CommandLineArg("-assets:"_fstring, "-assets:Z:\\a");
	ValidateEq(onlyArg.c_str(), "Z:\\a");
}

void GetCommandLineArgumentStopsAtATab()
{
	HString value = CommandLineArg("-a:"_fstring, "-a:foo\t-b:1");
	ValidateEq(value.c_str(), "foo");
}

void GetCommandLineArgumentQuotedValueKeepsBlanks()
{
	HString value = CommandLineArg("-assets:"_fstring, "-assets:\"C:\\a b\\c\" -x:1");
	ValidateEq(value.c_str(), "C:\\a b\\c");
}

void GetCommandLineArgumentEmptyValueGivesDefault()
{
	// An empty value used to come back as the single blank that followed the prefix
	HString blankThenArg = CommandLineArg("-assets:"_fstring, "-assets: -x:1");
	ValidateEq(blankThenArg.c_str(), "<default>");

	HString atEnd = CommandLineArg("-assets:"_fstring, "-x:1 -assets:");
	ValidateEq(atEnd.c_str(), "<default>");

	HString quotedEmpty = CommandLineArg("-assets:"_fstring, "-assets:\"\" -x:1");
	ValidateEq(quotedEmpty.c_str(), "<default>");
}

void GetCommandLineArgumentMissingGivesDefault()
{
	HString value = CommandLineArg("-assets:"_fstring, "-null-renderer -frames:30");
	ValidateEq(value.c_str(), "<default>");
}

void GetCommandLineArgumentTruncatesToCapacity()
{
	char buffer[8];
	memset(buffer, 'X', sizeof buffer);
	CLI::GetCommandLineArgument("-a:"_fstring, "-a:abcdef -b:1", buffer, 4, "<default>");
	CHECK(buffer[0] == 'a' && buffer[1] == 'b' && buffer[2] == 'c' && buffer[3] == 0);
	CHECK(buffer[4] == 'X' && buffer[5] == 'X' && buffer[6] == 'X' && buffer[7] == 'X');
}

template<class CHAR> void CopyText(CHAR* dst, size_t capacity, const CHAR* src)
{
	size_t i = 0;
	for (; src[i] != 0 && i + 1 < capacity; i++)
	{
		dst[i] = src[i];
	}
	dst[i] = 0;
}

void EndDirectoryWithSlashKeepsTheSlashStyleOfThePath()
{
	// Wide. Backslash paths used to get a '/' appended: 'Z:\a\b' became 'Z:\a\b/'
	wchar_t w[260];

	CopyText(w, 260, L"Z:\\a\\b");
	IO::EndDirectoryWithSlash(w, 260);
	CHECK(wcscmp(w, L"Z:\\a\\b\\") == 0);

	CopyText(w, 260, L"Z:/a/b");
	IO::EndDirectoryWithSlash(w, 260);
	CHECK(wcscmp(w, L"Z:/a/b/") == 0);

	// A path with no separator at all keeps the old '/'
	CopyText(w, 260, L"textures");
	IO::EndDirectoryWithSlash(w, 260);
	CHECK(wcscmp(w, L"textures/") == 0);

	// A mixed path follows its last separator
	CopyText(w, 260, L"Z:\\a/b");
	IO::EndDirectoryWithSlash(w, 260);
	CHECK(wcscmp(w, L"Z:\\a/b/") == 0);

	CopyText(w, 260, L"Z:/a\\b");
	IO::EndDirectoryWithSlash(w, 260);
	CHECK(wcscmp(w, L"Z:/a\\b\\") == 0);

	// The narrow overload had the same bug
	char n[260];

	CopyText(n, 260, "Z:\\a\\b");
	IO::EndDirectoryWithSlash(n, 260);
	CHECK(strcmp(n, "Z:\\a\\b\\") == 0);

	CopyText(n, 260, "Z:/a/b");
	IO::EndDirectoryWithSlash(n, 260);
	CHECK(strcmp(n, "Z:/a/b/") == 0);

	CopyText(n, 260, "textures");
	IO::EndDirectoryWithSlash(n, 260);
	CHECK(strcmp(n, "textures/") == 0);

	CopyText(n, 260, "Z:\\a/b");
	IO::EndDirectoryWithSlash(n, 260);
	CHECK(strcmp(n, "Z:\\a/b/") == 0);
}

void EndDirectoryWithSlashLeavesSlashedPathsAlone()
{
	wchar_t w[260];

	CopyText(w, 260, L"Z:\\a\\b\\");
	IO::EndDirectoryWithSlash(w, 260);
	CHECK(wcscmp(w, L"Z:\\a\\b\\") == 0);

	CopyText(w, 260, L"Z:/a/b/");
	IO::EndDirectoryWithSlash(w, 260);
	CHECK(wcscmp(w, L"Z:/a/b/") == 0);

	char n[260];

	CopyText(n, 260, "Z:\\a\\b\\");
	IO::EndDirectoryWithSlash(n, 260);
	CHECK(strcmp(n, "Z:\\a\\b\\") == 0);

	CopyText(n, 260, "Z:/a/b/");
	IO::EndDirectoryWithSlash(n, 260);
	CHECK(strcmp(n, "Z:/a/b/") == 0);
}

void EndDirectoryWithSlashRejectsNullEmptyAndFullBuffers()
{
	CHECK(Throws([]() { IO::EndDirectoryWithSlash((wchar_t*)nullptr, 10); }));
	CHECK(Throws([]() { IO::EndDirectoryWithSlash((char*)nullptr, 10); }));

	wchar_t w[16];
	w[0] = 0;
	CHECK(Throws([&w]() { IO::EndDirectoryWithSlash(w, 16); }));

	char n[16];
	n[0] = 0;
	CHECK(Throws([&n]() { IO::EndDirectoryWithSlash(n, 16); }));

	// 'abc' + slash + nul needs 5 elements
	CopyText(w, 16, L"abc");
	CHECK(Throws([&w]() { IO::EndDirectoryWithSlash(w, 4); }));
	IO::EndDirectoryWithSlash(w, 5);
	CHECK(wcscmp(w, L"abc/") == 0);

	CopyText(n, 16, "abc");
	CHECK(Throws([&n]() { IO::EndDirectoryWithSlash(n, 4); }));
	IO::EndDirectoryWithSlash(n, 5);
	CHECK(strcmp(n, "abc/") == 0);
}

static void CheckAssetDirectoryRoundTrips(bool forwardSlashes, bool trailingSlash)
{
	wchar_t tempDir[MAX_PATH];
	DWORD nTemp = GetTempPathW(MAX_PATH, tempDir);
	CHECK(nTemp > 0 && nTemp < MAX_PATH);

	// The asset directory must be outside the content directory, or the content directory claims the path first
	wchar_t contentDir[MAX_PATH];
	swprintf(contentDir, MAX_PATH, L"%lsrococo-util-test-content", tempDir);
	CHECK(CreateDirectoryW(contentDir, nullptr) || GetLastError() == ERROR_ALREADY_EXISTS);

	// CreateInstallationDirect demands the content directory ends with a backslash
	wchar_t contentDirWithSlash[MAX_PATH];
	swprintf(contentDirWithSlash, MAX_PATH, L"%ls\\", contentDir);

	wchar_t assetDir[MAX_PATH];
	swprintf(assetDir, MAX_PATH, L"%lsrococo-util-test-assets", tempDir);
	CHECK(CreateDirectoryW(assetDir, nullptr) || GetLastError() == ERROR_ALREADY_EXISTS);

	// The directory is the one the caller typed: no trailing slash, in the style they typed it
	wchar_t typed[MAX_PATH];
	swprintf(typed, MAX_PATH, L"%ls%ls", assetDir, trailingSlash ? L"\\" : L"");
	if (forwardSlashes)
	{
		for (wchar_t* s = typed; *s != 0; ++s)
		{
			if (*s == L'\\') *s = L'/';
		}
	}

	AutoFree<IO::IOSSupervisor> os = IO::GetIOS();
	AutoFree<IO::IInstallationSupervisor> installation = IO::CreateInstallationDirect(contentDirWithSlash, *os);
	installation->AddAssetDirectoryOverride(typed, "!textures/hv/materials/");

	WideFilePath sysPath;
	installation->ConvertPingPathToSysPath("!textures/hv/materials/hi-rez/metal.sexml", sysPath);

	// The system path of an asset is a system path, so it starts with the asset directory in the system form (all backslashes on Windows)
	CHECK(wcsstr(sysPath, L"/") == nullptr);
	CHECK(wcsstr(sysPath, L"rococo-util-test-assets\\textures\\hv\\materials\\hi-rez\\metal.sexml") != nullptr);

	// ...and so converts back to the ping path. It used to throw 'did not begin with a known content or asset folder'
	U8FilePath pingPath;
	installation->ConvertSysPathToPingPath(sysPath, pingPath);
	ValidateEq(pingPath, "!textures/hv/materials/hi-rez/metal.sexml");

	CHECK(RemoveDirectoryW(assetDir));
	CHECK(RemoveDirectoryW(contentDir));
}

void AssetDirectoryOverrideWithoutTrailingSlashRoundTrips()
{
	CheckAssetDirectoryRoundTrips(false, false);
}

void AssetDirectoryOverrideWithForwardSlashesAndNoTrailingSlashRoundTrips()
{
	CheckAssetDirectoryRoundTrips(true, false);
}

void AssetDirectoryOverrideWithForwardSlashesAndTrailingSlashRoundTrips()
{
	CheckAssetDirectoryRoundTrips(true, true);
}

void AssetDirectoryOverrideWithTrailingBackslashRoundTrips()
{
	CheckAssetDirectoryRoundTrips(false, true);
}

// ---------------------------------------------------------------------------------------------------------------------
// Tests for the mesh deformers (3D/rococo.mesh.deformers.h in rococo.maths), which IMeshBuilder's BendVertices, TaperVertices, TwistVertices and TransformVertices apply.
// The normal checks deform a small triangle lying in the tangent plane of each test vertex and compare the deformed vertex normal with the normal of the deformed triangle.
// ---------------------------------------------------------------------------------------------------------------------

using namespace Rococo::Graphics;

static bool Near(float a, float b, float tolerance)
{
	return fabsf(a - b) <= tolerance;
}

static ObjectVertex MakeVertex(float x, float y, float z, float nx, float ny, float nz)
{
	ObjectVertex v{};
	v.position = Vec3{ x, y, z };
	v.normal = Normalize(Vec3{ nx, ny, nz });
	return v;
}

// Deforms the vertex and a tiny triangle in its tangent plane, and checks that the deformed normal is the normal of the deformed tangent plane
template<class DEFORM> static void CheckNormalFollowsSurface(const ObjectVertex& v0, DEFORM deform)
{
	Vec3 n = v0.normal;
	Vec3 helper = fabsf(n.x) < 0.9f ? Vec3{ 1, 0, 0 } : Vec3{ 0, 1, 0 };
	Vec3 t1 = Normalize(Cross(n, helper));
	Vec3 t2 = Cross(n, t1);

	const float h = 1.0e-3f;
	ObjectVertex tri[3] = { v0, v0, v0 };
	tri[1].position = v0.position + t1 * h;
	tri[2].position = v0.position + t2 * h;
	deform(tri, 3);

	Vec3 surfaceNormal = Normalize(Cross(tri[1].position - tri[0].position, tri[2].position - tri[0].position));
	float d = Dot(surfaceNormal, tri[0].normal);
	if (d < 0.999f)
	{
		Throw(0, "\t%s: the deformed normal (%g %g %g) was not the surface normal (%g %g %g): dot %g", __ROCOCO_FUNCTION__, tri[0].normal.x, tri[0].normal.y, tri[0].normal.z, surfaceNormal.x, surfaceNormal.y, surfaceNormal.z, d);
	}
}

static const ObjectVertex s_deformerSamples[] =
{
	MakeVertex(0.02f, 0.01f, 0.1f, 1, 0, 0),
	MakeVertex(0.03f, -0.004f, 0.4f, 0.3f, 0.5f, 0.8f),
	MakeVertex(-0.05f, 0.02f, 0.65f, -0.7f, 0.2f, 0.4f),
	MakeVertex(0.01f, 0.03f, 0.9f, 0, 1, 0.2f),
	MakeVertex(0.2f, -0.1f, 1.3f, 0.1f, -0.3f, -0.9f),
};

void BendFollowsTheArcAndKeepsLengths()
{
	Deformers::BendSpec spec{ 0.1f, 0.2f, 0.8f, 1.5f };
	float k = spec.curvature;

	float x, z, c, s;
	Deformers::BendPoint(spec, 0.03f, 0.25f, x, z, c, s);
	CHECK(Near(x, 0.03f, 1.0e-6f) && Near(z, 0.25f, 1.0e-6f) && c == 1.0f && s == 0.0f); // before the arc nothing moves

	// The end of the arc: the axis has turned through k * arcLength, and is on the circle of radius 1/k about (1/k, z0 + bendStart)
	float arcLength = spec.bendEnd - spec.bendStart;
	Deformers::BendPoint(spec, 0, spec.z0 + spec.bendEnd, x, z, c, s);
	float theta = k * arcLength;
	CHECK(Near(c, cosf(theta), 1.0e-5f) && Near(s, sinf(theta), 1.0e-5f));
	float dx = x - 1.0f / k;
	float dz = z - (spec.z0 + spec.bendStart);
	CHECK(Near(sqrtf(dx * dx + dz * dz), 1.0f / k, 1.0e-4f));

	// Beyond the arc the axis runs on straight along the final tangent (sin theta, cos theta), keeping lengths
	float x2, z2;
	Deformers::BendPoint(spec, 0, spec.z0 + spec.bendEnd + 0.3f, x2, z2, c, s);
	CHECK(Near(x2 - x, 0.3f * sinf(theta), 1.0e-4f) && Near(z2 - z, 0.3f * cosf(theta), 1.0e-4f));

	// Lengths along the axis are kept within the arc: sum the chords of a fine subdivision
	float length = 0;
	float px = 0, pz = spec.z0;
	for (int i = 1; i <= 1000; i++)
	{
		float zi = spec.z0 + 1.0f * i / 1000.0f;
		float xi, zo;
		Deformers::BendPoint(spec, 0, zi, xi, zo, c, s);
		length += sqrtf((xi - px) * (xi - px) + (zo - pz) * (zo - pz));
		px = xi; pz = zo;
	}
	CHECK(Near(length, 1.0f, 1.0e-3f));

	// A curvature below 1.0e-6 is no bend, and a negative curvature bends towards -x
	Deformers::BendSpec flat{ 0, 0, 1, 1.0e-7f };
	Deformers::BendPoint(flat, 0.1f, 0.5f, x, z, c, s);
	CHECK(x == 0.1f && z == 0.5f);
	Deformers::BendSpec negative{ 0, 0, 1, -1.0f };
	Deformers::BendPoint(negative, 0, 1.0f, x, z, c, s);
	CHECK(x < -0.1f);
}

void BendTakesTheNormalsWithTheSurface()
{
	for (float k : { 1.5f, -2.0f, 0.04f })
	{
		Deformers::BendSpec spec{ 0.1f, 0.2f, 0.8f, k };
		for (auto& v : s_deformerSamples)
		{
			CheckNormalFollowsSurface(v, [&spec](ObjectVertex* vertices, size_t n) { Deformers::Bend(vertices, n, spec); });
		}
	}

	ObjectVertex v = s_deformerSamples[0];
	Deformers::BendSpec bad{ 0, 0.5f, 0.2f, 1.0f };
	CHECK(Throws([&v, &bad]() { Deformers::Bend(&v, 1, bad); }));
}

void TaperScalesAcrossTheAxis()
{
	ObjectVertex v[3] = { MakeVertex(1, 1, -1, 0, 0, 1), MakeVertex(1, 1, 0.5f, 0, 0, 1), MakeVertex(1, 1, 3, 0, 0, 1) };
	Deformers::Taper(v, 3, 0, 1, 1.0f, 0.5f);
	CHECK(Near(v[0].position.x, 1.0f, 1.0e-6f) && Near(v[1].position.x, 0.75f, 1.0e-6f) && Near(v[2].position.y, 0.5f, 1.0e-6f));
	CHECK(Near(v[1].position.z, 0.5f, 1.0e-6f));

	for (float s1 : { 0.5f, 2.0f, -0.5f })
	{
		for (auto& sample : s_deformerSamples)
		{
			CheckNormalFollowsSurface(sample, [s1](ObjectVertex* vertices, size_t n) { Deformers::Taper(vertices, n, 0.0f, 1.0f, 1.0f, s1); });
		}
	}

	CHECK(Throws([&v]() { Deformers::Taper(v, 3, 1, 1, 1, 1); }));
}

void TwistTurnsAboutTheAxis()
{
	const float pi = 3.14159265f;
	ObjectVertex v[2] = { MakeVertex(1, 0, 1, 1, 0, 0), MakeVertex(1, 0, 0.5f, 1, 0, 0) };
	Deformers::Twist(v, 2, 0, 1, 0, 0.5f * pi);
	CHECK(Near(v[0].position.x, 0, 1.0e-5f) && Near(v[0].position.y, 1, 1.0e-5f));
	CHECK(Near(v[1].position.x, cosf(0.25f * pi), 1.0e-5f) && Near(v[1].position.y, sinf(0.25f * pi), 1.0e-5f));

	for (auto& sample : s_deformerSamples)
	{
		CheckNormalFollowsSurface(sample, [pi](ObjectVertex* vertices, size_t n) { Deformers::Twist(vertices, n, 0.0f, 1.0f, -0.3f, 2.0f * pi); });
	}

	CHECK(Throws([&v]() { Deformers::Twist(v, 2, 0, -1, 0, 1); }));
}

void TransformTrianglesMovesNormalsAndKeepsTheWinding()
{
	Matrix4x4 shear =
	{
		{ 2.0f, 0.5f, 0.0f, 1.0f },
		{ 0.0f, 1.0f, 0.3f, 2.0f },
		{ 0.1f, 0.0f, 0.5f, 3.0f },
		{ 0.0f, 0.0f, 0.0f, 1.0f }
	};

	Matrix4x4 mirror =
	{
		{ -1.0f, 0.0f, 0.0f, 0.0f },
		{ 0.0f, 1.0f, 0.0f, 0.0f },
		{ 0.0f, 0.0f, 1.0f, 0.0f },
		{ 0.0f, 0.0f, 0.0f, 1.0f }
	};

	for (auto& sample : s_deformerSamples)
	{
		CheckNormalFollowsSurface(sample, [&shear](ObjectVertex* vertices, size_t n) { Deformers::TransformTriangles(vertices, n, shear); });
	}

	// A triangle wound so that its face normal is its vertex normal keeps that agreement when mirrored
	ObjectVertex t[3] = { MakeVertex(0, 0, 0, 0, 0, 1), MakeVertex(1, 0, 0, 0, 0, 1), MakeVertex(0, 1, 0, 0, 0, 1) };
	Deformers::TransformTriangles(t, 3, mirror);
	Vec3 face = Cross(t[1].position - t[0].position, t[2].position - t[0].position);
	CHECK(Dot(face, t[0].normal) > 0);
	CHECK(Near(t[2].position.x, -1.0f, 1.0e-6f)); // the second and third vertices were swapped

	Matrix4x4 singular = Matrix4x4::Identity();
	singular.row2.z = 0;
	CHECK(Throws([&t, &singular]() { Deformers::TransformTriangles(t, 3, singular); }));
	CHECK(Throws([&t]() { Deformers::TransformTriangles(t, 2, Matrix4x4::Identity()); }));
}

// The rod tesselator's tube side: the normal is the outward unit normal of the cone frustum, perpendicular to the slant, for tubes that narrow, widen or keep their radius
void TubeSideNormalsAreOutwardUnitFrustumNormals()
{
	struct Case { float length, r0, r1; };
	const Case cases[] = { { 0.5f, 0.04f, 0.02f }, { 0.5f, 0.02f, 0.04f }, { 0.01f, 0.18f, 0.24f }, { 2.0f, 0.3f, 0.3f }, { 0.3f, 0.1f, 0.0f }, { -0.4f, 0.05f, 0.02f } };

	for (auto& k : cases)
	{
		for (int i = 0; i < 12; i++)
		{
			float theta = 0.5236f * (float)i + 0.1f;
			float s = sinf(theta), c = cosf(theta);
			Vec3 n = Rods::FrustumSideNormal(s, c, k.length, k.r0, k.r1);

			float len = sqrtf(n.x * n.x + n.y * n.y + n.z * n.z);
			CHECK(fabsf(len - 1.0f) < 1.0e-5f);

			// outward: along the radial direction
			CHECK(n.x * c + n.y * s > 0);

			// perpendicular to the slant from the bottom rim to the top rim
			Vec3 slant{ (k.r1 - k.r0) * c, (k.r1 - k.r0) * s, k.length };
			CHECK(fabsf(n.x * slant.x + n.y * slant.y + n.z * slant.z) < 1.0e-5f);

			// the analytic normal (cos, sin, (r0 - r1) / length), normalized
			float az = (k.r0 - k.r1) / k.length;
			float al = sqrtf(1.0f + az * az);
			CHECK(fabsf(n.x - c / al) < 1.0e-5f);
			CHECK(fabsf(n.y - s / al) < 1.0e-5f);
			CHECK(fabsf(n.z - az / al) < 1.0e-5f);
		}
	}

	// A tube that narrows upwards faces up, one that widens faces down, and an untapered one is radial: (cos, sin, 0) as before the fix
	CHECK(Rods::FrustumSideNormal(0, 1, 0.5f, 0.04f, 0.02f).z > 0);
	CHECK(Rods::FrustumSideNormal(0, 1, 0.5f, 0.02f, 0.04f).z < 0);
	Vec3 straight = Rods::FrustumSideNormal(0.6f, 0.8f, 1.0f, 0.1f, 0.1f);
	CHECK(fabsf(straight.x - 0.8f) < 1.0e-6f && fabsf(straight.y - 0.6f) < 1.0e-6f && straight.z == 0);

	// A zero length tube is a flat ring: it faces up if the bottom is wider, and is radial if the radii match
	CHECK(fabsf(Rods::FrustumSideNormal(0, 1, 0, 0.2f, 0.1f).z - 1.0f) < 1.0e-6f);
	CHECK(fabsf(Rods::FrustumSideNormal(0, 1, 0, 0.1f, 0.1f).x - 1.0f) < 1.0e-6f);
}

static int CountDiscTriangles(const std::vector<VertexTriangle>& tris, float normalZ)
{
	int count = 0;
	for (auto& t : tris)
	{
		if (t.a.normal.z == normalZ && t.b.normal.z == normalZ && t.c.normal.z == normalZ) count++;
	}
	return count;
}

// The rod tesselator's tube: triangle counts with and without the end discs, the discs only where asked for, every normal unit length, and the winding of the rod tesselator
// (Cross(b - a, c - a) points into the solid, against the normals)
void TubeTrianglesCapsAndCounts()
{
	MaterialVertexData mat{};
	Vec3 bottom{ 1, 2, 3 };
	Vec3 top{ 1, 2, 3.5f };

	for (int caps = 0; caps < 4; caps++)
	{
		Rods::TubeSpec spec{ 0.5f, 0.04f, 0.02f, 8, (caps & 1) == 0, (caps & 2) == 0, 1.0f };
		size_t expected = 16 + (spec.bottomCap ? 8 : 0) + (spec.topCap ? 8 : 0);
		CHECK(Rods::TubeTriangleCount(spec) == expected);

		std::vector<VertexTriangle> tris(expected);
		size_t written = Rods::AddTubeTriangles(spec, mat, bottom, top, tris.data(), tris.size());
		CHECK(written == expected);

		CHECK(CountDiscTriangles(tris, -1.0f) == (spec.bottomCap ? 8 : 0));
		CHECK(CountDiscTriangles(tris, 1.0f) == (spec.topCap ? 8 : 0));

		for (auto& t : tris)
		{
			const ObjectVertex* v[3] = { &t.a, &t.b, &t.c };
			Vec3 sum{ 0,0,0 };
			for (auto* p : v)
			{
				float len = sqrtf(p->normal.x * p->normal.x + p->normal.y * p->normal.y + p->normal.z * p->normal.z);
				CHECK(fabsf(len - 1.0f) < 1.0e-5f);
				CHECK(p->position.z >= bottom.z - 1.0e-6f && p->position.z <= top.z + 1.0e-6f);
				sum = sum + p->normal;
			}

			Vec3 g = Cross(t.b.position - t.a.position, t.c.position - t.a.position);
			CHECK(Dot(g, sum) < 0);
		}
	}

	// The default of the rod tesselator is both discs, as before SetTubeCaps
	Rods::TubeSpec defaults{ 1.0f, 0.1f, 0.1f, 3, true, true, 1.0f };
	CHECK(Rods::TubeTriangleCount(defaults) == 12);

	Rods::TubeSpec tooFew{ 1.0f, 0.1f, 0.1f, 2, true, true, 1.0f };
	CHECK(Throws([&tooFew]() { (void) Rods::TubeTriangleCount(tooFew); }));
	std::vector<VertexTriangle> small(5);
	CHECK(Throws([&defaults, &mat, &bottom, &top, &small]() { Rods::AddTubeTriangles(defaults, mat, bottom, top, small.data(), small.size()); }));
}

// The render target snapshot decoder, see rococo.renderer.snapshots.h

void SnapshotHalfToFloatDecodesNormalsSubnormalsAndSpecials()
{
	using namespace Rococo::Graphics::Snapshots;
	CHECK(HalfToFloat(0x3C00) == 1.0f);
	CHECK(HalfToFloat(0xC000) == -2.0f);
	CHECK(HalfToFloat(0x7BFF) == 65504.0f);
	CHECK(HalfToFloat(0x3555) > 0.333f && HalfToFloat(0x3555) < 0.334f);
	CHECK(HalfToFloat(0x0001) == ldexpf(1.0f, -24));
	CHECK(HalfToFloat(0x8001) == -ldexpf(1.0f, -24));
	CHECK(HalfToFloat(0x0000) == 0.0f);
	CHECK(signbit(HalfToFloat(0x8000)));
	CHECK(isinf(HalfToFloat(0x7C00)) && HalfToFloat(0x7C00) > 0);
	CHECK(isinf(HalfToFloat(0xFC00)) && HalfToFloat(0xFC00) < 0);
	CHECK(isnan(HalfToFloat(0x7E00)));
}

void SnapshotFitSpanKeepsTheAspectAndNeverEnlarges()
{
	using namespace Rococo::Graphics::Snapshots;
	Vec2i a = FitSpan({ 1920, 1080 }, { 256, 256 });
	CHECK(a.x == 256 && a.y == 144);
	Vec2i b = FitSpan({ 100, 50 }, { 400, 400 });
	CHECK(b.x == 100 && b.y == 50);
	Vec2i c = FitSpan({ 2048, 2048 }, { 320, 180 });
	CHECK(c.x == 180 && c.y == 180);
	Vec2i d = FitSpan({ 4000, 1 }, { 100, 100 });
	CHECK(d.x == 100 && d.y == 1);
	CHECK(Throws([]() { auto s = FitSpan({ 0, 10 }, { 10, 10 }); UNUSED(s); }));
	CHECK(Throws([]() { auto s = FitSpan({ 10, 10 }, { 10, -1 }); UNUSED(s); }));
}

void SnapshotChooseViewSuitsTheFormatAndName()
{
	using namespace Rococo::Graphics;
	using namespace Rococo::Graphics::Snapshots;
	CHECK(ChooseView(ESnapshotTexelFormat::RGBA8_UNorm, "G.ColourBuffer") == ESnapshotView::Colour);
	CHECK(ChooseView(ESnapshotTexelFormat::R32_Float, "G.DepthBuffer") == ESnapshotView::Range);
	CHECK(ChooseView(ESnapshotTexelFormat::RGBA16_SNorm, "G.NormalBuffer") == ESnapshotView::Normal);
	CHECK(ChooseView(ESnapshotTexelFormat::RGBA16_Float, "G.HDR") == ESnapshotView::HDR);
	CHECK(ChooseView(ESnapshotTexelFormat::RGBA16_Float, "G.AmbientOcclusion.Blurred") == ESnapshotView::AlphaRange);
	CHECK(ChooseView(ESnapshotTexelFormat::RGBA32_Float, "G.PositionBuffer") == ESnapshotView::ChannelRange);
	CHECK(ChooseView(ESnapshotTexelFormat::D24_UNorm_S8_UInt, nullptr) == ESnapshotView::Range);
	CHECK(BytesPerTexel(ESnapshotTexelFormat::RGBA32_Float) == 16);
	CHECK(BytesPerTexel(ESnapshotTexelFormat::Unknown) == 0);
}

void SnapshotDecodeRangeMapsDepthToGreyAndShowsNaNInMagenta()
{
	using namespace Rococo::Graphics;
	using namespace Rococo::Graphics::Snapshots;

	float depth[4] = { 1.0f, 2.0f, nanf(""), 3.0f };
	SnapshotSource source;
	source.texels = (const uint8*)depth;
	source.rowPitch = sizeof depth;
	source.span = { 4, 1 };
	source.format = ESnapshotTexelFormat::R32_Float;

	RGBAb out[4];
	auto result = Decode(source, ESnapshotView::Auto, "G.DepthBuffer", out, { 4, 1 });
	CHECK(result.view == ESnapshotView::Range);
	CHECK(result.minValue == 1.0f && result.maxValue == 3.0f);
	CHECK(result.nonFiniteCount == 1);
	CHECK(out[0].red == 0 && out[0].green == 0 && out[0].blue == 0 && out[0].alpha == 255);
	CHECK(out[1].red == 128 && out[1].green == 128);
	CHECK(out[2].red == 255 && out[2].green == 0 && out[2].blue == 255);
	CHECK(out[3].red == 255 && out[3].blue == 255 && out[3].green == 255);

	// A flat target has no range, so it shows mid grey rather than dividing by zero
	float flat[2] = { 5.0f, 5.0f };
	source.texels = (const uint8*)flat;
	source.rowPitch = sizeof flat;
	source.span = { 2, 1 };
	auto flatResult = Decode(source, ESnapshotView::Range, nullptr, out, { 2, 1 });
	CHECK(flatResult.minValue == 5.0f && flatResult.maxValue == 5.0f);
	CHECK(out[0].red == 128 && out[1].red == 128);

	// The G-buffer depth target is RG32F, the linear depth then the occlusion of the material's ORM map. Range shows the depth alone
	float depthAndOcclusion[6] = { 1.0f, 0.75f, 2.0f, 0.0f, 3.0f, 1.0f };
	source.texels = (const uint8*)depthAndOcclusion;
	source.rowPitch = sizeof depthAndOcclusion;
	source.span = { 3, 1 };
	source.format = ESnapshotTexelFormat::RG32_Float;
	CHECK(BytesPerTexel(ESnapshotTexelFormat::RG32_Float) == 8);
	auto rgResult = Decode(source, ESnapshotView::Auto, "G.DepthBuffer", out, { 3, 1 });
	CHECK(rgResult.view == ESnapshotView::Range);
	CHECK(rgResult.minValue == 1.0f && rgResult.maxValue == 3.0f);
	CHECK(out[0].red == 0 && out[1].red == 128 && out[2].red == 255);
}

void SnapshotDecodeNormalsHDRAndAlphaRange()
{
	using namespace Rococo::Graphics;
	using namespace Rococo::Graphics::Snapshots;

	int16 normal[4] = { 32767, -32767, 0, 32767 };
	SnapshotSource source;
	source.texels = (const uint8*)normal;
	source.rowPitch = sizeof normal;
	source.span = { 1, 1 };
	source.format = ESnapshotTexelFormat::RGBA16_SNorm;

	RGBAb out[2];
	auto n = Decode(source, ESnapshotView::Auto, "G.NormalBuffer", out, { 1, 1 });
	CHECK(n.view == ESnapshotView::Normal);
	CHECK(out[0].red == 255 && out[0].green == 0 && out[0].blue == 128);

	// 1.0 tonemaps to 0.5, which gamma corrects to 0.7297, or 186 of 255. 0 stays black
	uint16 hdr[8] = { 0x3C00, 0x0000, 0x3C00, 0x3C00,   0x0000, 0x0000, 0x0000, 0x0000 };
	source.texels = (const uint8*)hdr;
	source.rowPitch = sizeof hdr;
	source.span = { 2, 1 };
	source.format = ESnapshotTexelFormat::RGBA16_Float;
	auto h = Decode(source, ESnapshotView::Auto, "G.HDR", out, { 2, 1 });
	CHECK(h.view == ESnapshotView::HDR);
	CHECK(out[0].red == 186 && out[0].green == 0 && out[0].blue == 186);
	CHECK(out[1].red == 0 && out[1].green == 0 && out[1].blue == 0);

	// The AO targets keep the visibility in the fourth channel: 1 in the first texel, 0 in the second
	auto a = Decode(source, ESnapshotView::Auto, "G.AmbientOcclusion", out, { 2, 1 });
	CHECK(a.view == ESnapshotView::AlphaRange);
	CHECK(a.minValue == 0.0f && a.maxValue == 1.0f);
	CHECK(out[0].red == 255 && out[1].red == 0);
}

void SnapshotDecodeSamplesTheNearestTexelAndRespectsThePitch()
{
	using namespace Rococo::Graphics;
	using namespace Rococo::Graphics::Snapshots;

	// Two rows of four BGRA texels, with four bytes of padding at the end of each row. The texel in row y, column x has blue 10x + y
	uint8 texels[2][20] = {};
	for (int y = 0; y < 2; y++)
	{
		for (int x = 0; x < 4; x++)
		{
			texels[y][4 * x + 0] = (uint8)(10 * x + y);
			texels[y][4 * x + 1] = 7;
			texels[y][4 * x + 2] = 200;
			texels[y][4 * x + 3] = 0;
		}
		texels[y][16] = 0xEE;
	}

	SnapshotSource source;
	source.texels = &texels[0][0];
	source.rowPitch = 20;
	source.span = { 4, 2 };
	source.format = ESnapshotTexelFormat::BGRA8_UNorm;

	// Halving each axis samples columns 1 and 3 of row 1
	RGBAb out[2];
	auto result = Decode(source, ESnapshotView::Auto, nullptr, out, { 2, 1 });
	CHECK(result.view == ESnapshotView::Colour);
	CHECK(out[0].blue == 11 && out[0].red == 200 && out[0].green == 7 && out[0].alpha == 255);
	CHECK(out[1].blue == 31);

	uint32 first = Checksum(out, 2);
	out[1].blue = 32;
	CHECK(Checksum(out, 2) != first);

	source.rowPitch = 15;
	CHECK(Throws([&source, &out]() { Decode(source, ESnapshotView::Colour, nullptr, out, { 2, 1 }); }));
	source.rowPitch = 20;
	source.format = ESnapshotTexelFormat::Unknown;
	CHECK(Throws([&source, &out]() { Decode(source, ESnapshotView::Colour, nullptr, out, { 2, 1 }); }));
	source.format = ESnapshotTexelFormat::BGRA8_UNorm;
	CHECK(Throws([&source, &out]() { Decode(source, ESnapshotView::Colour, nullptr, out, { 0, 1 }); }));
	CHECK(Throws([&source, &out]() { Decode(source, (ESnapshotView)99, nullptr, out, { 2, 1 }); }));
}

#define NAMED_TEST(f) { #f, f }

// Run order: newest tests first
static const NamedTest s_tests[] =
{
	NAMED_TEST(TubeSideNormalsAreOutwardUnitFrustumNormals),
	NAMED_TEST(TubeTrianglesCapsAndCounts),
	NAMED_TEST(SnapshotHalfToFloatDecodesNormalsSubnormalsAndSpecials),
	NAMED_TEST(SnapshotFitSpanKeepsTheAspectAndNeverEnlarges),
	NAMED_TEST(SnapshotChooseViewSuitsTheFormatAndName),
	NAMED_TEST(SnapshotDecodeRangeMapsDepthToGreyAndShowsNaNInMagenta),
	NAMED_TEST(SnapshotDecodeNormalsHDRAndAlphaRange),
	NAMED_TEST(SnapshotDecodeSamplesTheNearestTexelAndRespectsThePitch),
	NAMED_TEST(BendFollowsTheArcAndKeepsLengths),
	NAMED_TEST(BendTakesTheNormalsWithTheSurface),
	NAMED_TEST(TaperScalesAcrossTheAxis),
	NAMED_TEST(TwistTurnsAboutTheAxis),
	NAMED_TEST(TransformTrianglesMovesNormalsAndKeepsTheWinding),
	NAMED_TEST(GetCommandLineArgumentStopsAtTheBlank),
	NAMED_TEST(GetCommandLineArgumentStopsAtATab),
	NAMED_TEST(GetCommandLineArgumentQuotedValueKeepsBlanks),
	NAMED_TEST(GetCommandLineArgumentEmptyValueGivesDefault),
	NAMED_TEST(GetCommandLineArgumentMissingGivesDefault),
	NAMED_TEST(GetCommandLineArgumentTruncatesToCapacity),
	NAMED_TEST(EndDirectoryWithSlashKeepsTheSlashStyleOfThePath),
	NAMED_TEST(EndDirectoryWithSlashLeavesSlashedPathsAlone),
	NAMED_TEST(EndDirectoryWithSlashRejectsNullEmptyAndFullBuffers),
	NAMED_TEST(AssetDirectoryOverrideWithoutTrailingSlashRoundTrips),
	NAMED_TEST(AssetDirectoryOverrideWithForwardSlashesAndNoTrailingSlashRoundTrips),
	NAMED_TEST(AssetDirectoryOverrideWithForwardSlashesAndTrailingSlashRoundTrips),
	NAMED_TEST(AssetDirectoryOverrideWithTrailingBackslashRoundTrips),
	NAMED_TEST(PackageDirectoryCacheListsEachSubdirectoryOnce),
	NAMED_TEST(EndsWithDoesNotReadBeforeTheString),
	NAMED_TEST(AppendAsciiCodeWritesTwoHexDigits),
	NAMED_TEST(AppendEscapedSexyStringEscapesControlsAmpersandAndQuote),
	NAMED_TEST(TryParseDecimalNegativeWithLeadingZeros),
	NAMED_TEST(TryParseDecimalDetectsOverflow),
	NAMED_TEST(TryParseDecimalRejectsEmpty),
	NAMED_TEST(IsDecimalRejectsJunk),
	NAMED_TEST(TryParseFloatDetectsDoubleOverflow),
	NAMED_TEST(FullRangeFloatAndDoubleIncludeNegatives),
	NAMED_TEST(GetFileExtensionIgnoresDotsInDirectories),
	NAMED_TEST(TrySwapExtensionWithDotsInDirectories),
	NAMED_TEST(ForEachOccurenceWithEmptyTerm),
	NAMED_TEST(HStringAssignFromInteriorPointer),
	NAMED_TEST(ParseTableRowsReadsStrings),
	NAMED_TEST(PostCopiesOnlyTheEventSize),
	NAMED_TEST(ThrowSexWithLongMessage),
	NAMED_TEST(PathFromAsciiRejectsLongPaths),
	NAMED_TEST(PathFromWideRejectsLongPaths),
	NAMED_TEST(AlignedFreeAcceptsNull),
	NAMED_TEST(WideFormatOverflowThrows),
	NAMED_TEST(LoadAsciiTextFileTooLargeThrows),
	NAMED_TEST(LoadBinaryFileTooLargeThrows),
	NAMED_TEST(EnsureUserDocumentFolderRejectsPercent),
	NAMED_TEST(InstallationMacroWithoutSlashThrows),
	NAMED_TEST(WheelDeltaInPageScrollMode),
//	NAMED_TEST(SecureHashOfHalfAGigabyte), -> this takes a while, so only uncomment when SHA implementation changes
};

// Returns the number of failed tests, or -1 if a named test does not exist
static int RunTests(cstr only)
{
	int failures = 0;
	bool found = false;

	for (auto& t : s_tests)
	{
		if (only && !Eq(only, t.name))
		{
			continue;
		}

		found = true;

		printf("%s...", t.name);
		fflush(stdout);

		try
		{
			t.fn();
			printf("completed\n");
		}
		catch (IException& ex)
		{
			printf("FAILED\n%s\n", ex.Message());
			failures++;
		}

		fflush(stdout);
	}

	if (only && !found)
	{
		printf("No test named %s\n", only);
		return -1;
	}

	printf("%d test(s) failed\n", failures);
	return failures;
}

int main(int argc, char* argv[])
{
	return RunTests(argc > 1 ? argv[1] : nullptr);
}
