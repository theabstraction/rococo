#define NOMINMAX

#include <rococo.api.h>
#include <rococo.strings.h>
#include <unordered_map>
#include <vector>
#include <stdlib.h>
#include <rococo.os.win32.global-ns.h>
#include <rococo.window.h>
#include <rococo.fonts.hq.h>
#include <rococo.imaging.h>

using namespace Rococo;
using namespace Rococo::Strings;
using namespace Rococo::Windows;
using namespace Rococo::Graphics::Fonts;

#pragma pack(push,1)
struct BGRAb
{
	uint8 blue = 0;
	uint8 green = 0;
	uint8 red = 0;
	uint8 alpha = 0;
};
#pragma pack(pop)

template<class T> struct AutoGDI
{
	T handle = nullptr;
	operator T() { return handle; }

	operator bool() const { return handle != nullptr; }

	AutoGDI& operator = (T _handle)
	{
		this->handle = _handle;
		return *this;
	}

	~AutoGDI()
	{
		if (handle)
		{
			DeleteObject((HGDIOBJ)handle);
		}
	}
};

struct AutoDC
{
	HDC handle = nullptr;
	operator HDC() { return handle; }

	operator bool() const { return handle != nullptr; }

	~AutoDC()
	{
		if (handle)
		{
			ReleaseDC(nullptr, handle);
		}
	}
};

// A memory DC from CreateCompatibleDC, which is freed with DeleteDC rather than DeleteObject or ReleaseDC
struct AutoMemDC
{
	HDC handle = nullptr;
	operator HDC() { return handle; }

	operator bool() const { return handle != nullptr; }

	~AutoMemDC()
	{
		if (handle)
		{
			DeleteDC(handle);
		}
	}
};

static bool IsValidCodePoint(char32_t codePoint)
{
	return codePoint <= 0x10FFFF && (codePoint < 0xD800 || codePoint > 0xDFFF);
}

// Writes the UTF-16 units of a valid code point, a surrogate pair beyond the Basic Multilingual Plane, and returns the number of units
static int ToUTF16(char32_t codePoint, wchar_t units[2])
{
	if (codePoint < 0x10000)
	{
		units[0] = (wchar_t)codePoint;
		return 1;
	}

	char32_t v = codePoint - 0x10000;
	units[0] = (wchar_t)(0xD800 + (v >> 10));
	units[1] = (wchar_t)(0xDC00 + (v & 0x3FF));
	return 2;
}

struct FontGlyphs : IFontGlyphBuilder
{
	std::unordered_map<char32_t, ArrayGlyph> codes;

	void ForEachGlyph(IEventCallback<const GlyphDesc>& cb)
	{
		for (auto& i : codes)
		{
			cb.OnEvent(GlyphDesc(i.second, i.first));
		}
	}

	void AddGlyph(unsigned char code) override
	{
		codes[code] = ArrayGlyph{ 0,0,0 };
	}

	void AddGlyph(wchar_t code) override
	{
		codes[code] = ArrayGlyph{ 0,0,0 };
	}

	void AddCodePoint(char32_t codePoint) override
	{
		if (IsValidCodePoint(codePoint))
		{
			codes[codePoint] = ArrayGlyph{ 0,0,0,0 };
		}
	}

	int32 ComputeMaxABCWidth(HDC hDC, bool isFixedWidth)
	{
		int32 width = 0;

		int32 enumerationIndex = 0;
		for (auto& it : codes)
		{
			ABC abc;

			char32_t i = it.first;
			if (i > 0xFFFF)
			{
				// The width functions take single UTF-16 units, so a code point beyond the Basic Multilingual Plane is measured as its surrogate pair, with no overhang
				wchar_t units[2];
				int nUnits = ToUTF16(i, units);
				SIZE span{ 0, 0 };
				if (!GetTextExtentPoint32W(hDC, units, nUnits, &span))
				{
					span.cx = 0;
				}

				it.second.A = 0;
				it.second.B = span.cx;
				it.second.C = 0;

				width = max(width, (int32)span.cx);
			}
			else if (isFixedWidth)
			{
				INT charWidth = 0;
				if (!GetCharWidth32W(hDC, (UINT)i, (UINT)i, &charWidth))
				{
					// No width for the glyph, so it advances nothing rather than using an uninitialized width
					charWidth = 0;
				}

				it.second.A = 0;
				it.second.B = charWidth;
				it.second.C = 0;

				width = max(width, charWidth);
			}
			else if (GetCharABCWidthsW(hDC, (UINT)i, (UINT)i, &abc))
			{
				int a = abc.abcA;
				uint32 b = abc.abcB;
				int c = abc.abcC;

				it.second.A = a;
				it.second.B = b;
				it.second.C = c;

				int totalWidth = b;
				width = max(width, totalWidth);
			}
			else
			{
				// GetCharABCWidthsW fails for fonts that are not TrueType and for some code points. Fall back to the advance width, and failing that a zero width glyph, rather than leaving the metrics unset
				INT charWidth = 0;
				if (!GetCharWidth32W(hDC, (UINT)i, (UINT)i, &charWidth))
				{
					charWidth = 0;
				}

				it.second.A = 0;
				it.second.B = charWidth;
				it.second.C = 0;

				width = max(width, (int32)charWidth);
			}

			it.second.Index = enumerationIndex++;
		}

		return width;
	}
};

struct WindowsArrayFont : IArrayFontSupervisor
{
	AutoGDI<HFONT> hFont;
	AutoDC hdcDesktop;
	AutoMemDC hMemDC;
	HFONT hOldFont = nullptr;
	HGDIOBJ hOldBitmap = nullptr;
	FontGlyphs glyphs;
	ArrayFontMetrics metrics;
	AutoGDI<HBITMAP> hBitmap;
	std::vector<BGRAb> pixels;
	std::vector<uint8> grayscale;
	AutoGDI<HBRUSH> hEraserBrush;

	int width = 0;

	enum { DEFAULT_CHAR = L'?' };

	WindowsArrayFont(IArrayFontSet& glyphSet, const FontSpec& spec) :
		hdcDesktop{ GetDC(nullptr) },
		hMemDC{ CreateCompatibleDC(hdcDesktop) }
	{
		LOGFONTA logFont = { 0 };

		if (spec.fontName && *spec.fontName != 0)
		{
			CopyString(logFont.lfFaceName, sizeof(logFont.lfFaceName), spec.fontName);
		}
		else
		{
			CopyString(logFont.lfFaceName, sizeof(logFont.lfFaceName), "Courier New");
		}

		logFont.lfItalic = (BYTE) spec.italic;
		logFont.lfWeight = spec.weight;

		if (!hMemDC)
		{
			Throw(GetLastError(), "CreateCompatibleDC returned NULL");
		}

		SetMapMode(hMemDC, MM_TEXT);

		//int32 DOTSY = GetDeviceCaps(hMemDC, LOGPIXELSY);
		//logFont.lfHeight = (int32) abs((spec.height / (double) DOTSY) * 72.0);

		logFont.lfHeight = spec.height;

		hFont = CreateFontIndirectA(&logFont);

		hOldFont = (HFONT)SelectObject(hMemDC, hFont);

		TEXTMETRICA tm;
		GetTextMetricsA(hMemDC, &tm);

		// If the TMPF_FIXED_PITCH flag is 0 then width is fixed: blame Microsoft.
		bool isFixedPitch = !HasFlag(TMPF_FIXED_PITCH, tm.tmPitchAndFamily);

		bool isTrueType = HasFlag(TMPF_TRUETYPE, tm.tmPitchAndFamily);

		glyphSet.Populate(glyphs);

		auto i = glyphs.codes.find('?');
		if (i == glyphs.codes.end())
		{
			glyphs.AddGlyph((wchar_t) DEFAULT_CHAR);
		}

		metrics.ascent = tm.tmAscent;
		metrics.descent = tm.tmDescent;
		metrics.height = tm.tmHeight;
		metrics.imgWidth = 0;
		metrics.imgHeight = tm.tmHeight;
		metrics.internalLeading = tm.tmInternalLeading;
		metrics.italic = tm.tmItalic;
		metrics.weight = tm.tmWeight;
		metrics.imgWidth = width = glyphs.ComputeMaxABCWidth(hMemDC, isFixedPitch || !isTrueType);
		hBitmap = CreateCompatibleBitmap(hdcDesktop, width, metrics.height);
		if (hBitmap == nullptr)
		{
			Throw(GetLastError(), "%s CreateCompatibleBitmap failed.", __ROCOCO_FUNCTION__);
		}

		pixels.resize(width* metrics.height);
		grayscale.resize(width* metrics.height);

		// Keep the original bitmap in the member, so GenerateImage can deselect our bitmap before GetDIBits, and the destructor can restore it
		hOldBitmap = SelectObject(hMemDC, hBitmap);

		RECT rect = { 0, 0, width, metrics.height };

		hEraserBrush = CreateSolidBrush(RGB(0, 0, 0));

		SetTextColor(hMemDC, RGB(255, 255, 255));
		SetBkColor(hMemDC, RGB(0, 0, 0));
	}

	~WindowsArrayFont()
	{
		if (hOldBitmap) SelectObject(hMemDC, hOldBitmap);
		if (hOldFont) SelectObject(hMemDC, hOldFont);
	}

	void Free() override
	{
		delete this;
	}

	int32 ComputeMaxABCWidth(bool isFixedPitch)
	{
		return glyphs.ComputeMaxABCWidth(hMemDC, isFixedPitch);
	}

	int32 NumberOfGlyphs() const override
	{
		return (int32) glyphs.codes.size();
	}

	const ArrayGlyph& operator[](unsigned char ascii) override
	{
		return this->operator[]((char32_t)ascii);
	}

	const ArrayGlyph& operator[](wchar_t unicode) override
	{
		return this->operator[]((char32_t)(uint32)unicode);
	}

	bool HasGlyph(char32_t codePoint) const override
	{
		return glyphs.codes.find(codePoint) != glyphs.codes.end();
	}

	const ArrayGlyph& operator[](char32_t unicode) override
	{
		auto i = glyphs.codes.find((uint32)unicode);
		if (i == glyphs.codes.end())
		{
			i = glyphs.codes.find(DEFAULT_CHAR);
		}

		return i->second;
	}

	void ForEachGlyph(IEventCallback<const GlyphDesc>& cb) override
	{
		glyphs.ForEachGlyph(cb);
	}

	const ArrayFontMetrics& Metrics() const override
	{
		return metrics;
	}

	void GenerateImage(const char32_t charCode, Imaging::IImagePopulator<GRAYSCALE>& populator) override
	{
		wchar_t text[2] = { 0,0 };
		// A code point beyond the Basic Multilingual Plane is drawn from its surrogate pair. Anything that is not a code point draws the default character
		int nUnits = 1;
		if (IsValidCodePoint(charCode))
		{
			nUnits = ToUTF16(charCode, text);
		}
		else
		{
			text[0] = (wchar_t)DEFAULT_CHAR;
		}

		RECT rect{ 0, 0, width, metrics.height };

		FillRect(hMemDC, &rect, hEraserBrush);

		// SelectObject(hMemDC, GetStockObject(WHITE_PEN));

		// Note that if our font has an ABC metric, then DrawTextW will skew the character by the A offset, so we need to compensate for that when we store the glyph

		int A = 0;

		auto itGlyph = glyphs.codes.find(charCode);
		if (itGlyph != glyphs.codes.end())
		{
			A = itGlyph->second.A;
		}

		if (A < 0)
		{
			// The text would normally be rendered -A pixels from the left side
			rect.left += -A;
		}

		DrawTextW(hMemDC, text, nUnits, &rect, DT_BOTTOM | DT_LEFT | DT_NOCLIP | DT_SINGLELINE | DT_NOPREFIX);

		BITMAPINFO info = { 0 };
		info.bmiHeader.biSize = sizeof(info.bmiHeader);
		info.bmiHeader.biPlanes = 1;
		info.bmiHeader.biBitCount = 32;
		info.bmiHeader.biCompression = BI_RGB;
		info.bmiHeader.biWidth = width;
		info.bmiHeader.biHeight = metrics.height;

		SelectObject(hMemDC, hOldBitmap);

		GetDIBits(hMemDC, hBitmap, 0, 0, NULL, &info, DIB_RGB_COLORS);
		GetDIBits(hMemDC, hBitmap, 0, metrics.height, pixels.data(), &info, DIB_RGB_COLORS);

		SelectObject(hMemDC, hBitmap);

		for (int j = 0; j < metrics.height; j++)
		{
			for (int i = 0; i < width; i++)
			{
				const BGRAb& rgb = pixels[i + j * width];
				int32 sum = rgb.red + rgb.green + rgb.blue;
				grayscale[i + (metrics.height - j - 1) * width] = (uint8)(sum / 3);
			}
		}

		populator.OnImage(grayscale.data(), width, metrics.height);
	}
};


namespace Rococo::Graphics
{
	namespace Fonts
	{
		IArrayFontSupervisor* CreateOSFont(IArrayFontSet& glyphSet, const FontSpec& spec)
		{
			return new WindowsArrayFont(glyphSet, spec);
		}
	}
}