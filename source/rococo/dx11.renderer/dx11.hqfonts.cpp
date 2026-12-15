#include "dx11.renderer.h"
#include <rococo.fonts.hq.h>
#include <rococo.imaging.h>
#include <rococo.strings.h>
#include <vector>
#include <array>
#include <algorithm>
#include <math.h>

using namespace Rococo;
using namespace Rococo::Strings;
using namespace Rococo::Graphics;
using namespace Rococo::Graphics::Fonts;

namespace ANON
{
	using namespace Rococo::DX11;

	struct HQTextBuilder : IHQTextBuilder
	{
		Fonts::IArrayFont& font;
		const Fonts::ArrayFontMetrics& metrics;
		RGBAb colour{ 255,255,255,255 };
		Vec2 span;
		GuiRectf nextRect;
		GuiRectf clipRect;
		bool evaluateSpanOnly = false;
		IDX11FontRenderer* renderer = nullptr;

		HQTextBuilder(Fonts::IArrayFont& _font, const GuiRectf& _clipRect) :
			font(_font),
			metrics(_font.Metrics()),
			span{ (float)metrics.imgWidth, (float)metrics.imgHeight },
			nextRect{ 0, 0, span.x, span.y },
			clipRect(_clipRect)
		{
		}

		const Fonts::ArrayFontMetrics& Metrics() const override
		{
			return metrics;
		}

		void SetColour(RGBAb _colour) override
		{
			colour = _colour;
		}

		void SetCursor(Vec2 pos) override
		{
			Vec2 floorPos{ floorf(pos.x), floorf(pos.y) };
			nextRect = { floorPos.x, floorPos.y - span.y, span.x, floorPos.y };
		}

		void Write(char c, GuiRectf* outputBounds) override
		{
			Write((char32_t)(unsigned char)c, outputBounds);
		}

		void Write(wchar_t c, GuiRectf* outputBounds) override
		{
			Write((char32_t)c, outputBounds);
		}

		static void ClipOutputRectAgainstClipRect(const GuiRectf& clipRect, GuiRectf& Rprimed, const GuiRectf& R, GuiRectf& tPrimed)
		{
			Rprimed = R;
			tPrimed = { 0,0,1.0f,1.0f };

			// Each clipped edge moves its texture coordinate by the same fraction of the glyph, so the glyph is cropped rather than squashed into the clipped rect
			if (Rprimed.left < clipRect.left)
			{
				Rprimed.left = clipRect.left;
				tPrimed.left = (Rprimed.left - R.left) / Width(R);
			}

			if (Rprimed.top < clipRect.top)
			{
				Rprimed.top = clipRect.top;
				tPrimed.top = (Rprimed.top - R.top) / Height(R);
			}

			if (Rprimed.right > clipRect.right)
			{
				Rprimed.right = clipRect.right;
				tPrimed.right = (Rprimed.right - R.left) / Width(R);
			}

			if (Rprimed.bottom > clipRect.bottom)
			{
				Rprimed.bottom = clipRect.bottom;
				tPrimed.bottom = (Rprimed.bottom - R.top) / Height(R);
			}
		}

		void Write(char32_t c, GuiRectf* outputBounds) override
		{
			const Fonts::ArrayGlyph& g = font[c];

			float i = (float)g.Index;

			auto& R = nextRect;

			R.right = R.left + span.x;

			bool isFullyClipped = R.right <= clipRect.left || R.left >= clipRect.right || R.top >= clipRect.bottom || R.bottom <= clipRect.top;
			
			if (!evaluateSpanOnly && colour.alpha > 0 && !isFullyClipped)
			{
				GuiRectf Rprimed;
				GuiRectf Tprimed;
				ClipOutputRectAgainstClipRect(clipRect, Rprimed, R, Tprimed);

				SpriteVertexData ithTexture{ 0, i, 0, 0 };

				GuiQuad q
				{
					/*
					struct GuiVertex
					{
						Vec2 pos;
						BaseVertexData vd; // 3 floats
						SpriteVertexData sd; // 4 floats
						RGBAb colour;
					};
					*/

					{ TopLeft(Rprimed),     {TopLeft(Tprimed),     0}, ithTexture, colour},
					{ TopRight(Rprimed),    {TopRight(Tprimed),    0}, ithTexture, colour},
					{ BottomLeft(Rprimed),  {BottomLeft(Tprimed),  0}, ithTexture, colour},
					{ BottomRight(Rprimed), {BottomRight(Tprimed), 0}, ithTexture, colour},
				};

				GuiTriangle A{ q.topLeft, q.topRight, q.bottomRight };
				GuiTriangle B{ q.bottomRight, q.bottomLeft, q.topLeft };
				renderer->AddTriangle(&A.a);
				renderer->AddTriangle(&B.a);
			}

			if (outputBounds != nullptr)
			{
				R.right = R.left + g.B + g.C;
				*outputBounds = R;
			}

			R.left += g.A + g.B + g.C;
		}
	}; // struct HQBuilder
}// ANON

namespace Rococo::DX11
{
	struct OSFont
	{
		Fonts::IArrayFontSupervisor* arrayFont;
		Fonts::FontSpec spec;
		HString fontFamily;
		IDX11BitmapArray* array;
	};

	// Windows font face names are case insensitive, and a null name means the default face, as it does for an empty name
	static bool AreFontNamesEquivalent(cstr a, cstr b)
	{
		return EqI(a ? a : "", b ? b : "");
	}

	bool operator == (const Fonts::FontSpec& a, const Fonts::FontSpec& b)
	{
		return
			AreFontNamesEquivalent(a.fontName, b.fontName) &&
			a.height == b.height &&
			a.italic == b.italic &&
			a.weight == b.weight;
	}

	// Scales a font height, which may be negative to select by character height, rounding to the nearest pixel
	static int32 ScaleFontHeight(int32 height, float zoomLevel)
	{
		float scaledHeight = (float)height * zoomLevel;
		return (int32)(scaledHeight < 0 ? scaledHeight - 0.5f : scaledHeight + 0.5f);
	}

	// Creates a copy of the font at the zoom level, with the extra glyphs, if any, added to its glyph set
	DX11::OSFont DuplicateScaled(DX11::OSFont& font, float zoomLevel, ID3D11Device& device, ID3D11DeviceContext& activeDC, const std::vector<char32_t>* extraGlyphs = nullptr)
	{
		struct ANON : IEventCallback<const GlyphDesc>, IArrayFontSet
		{
			std::vector<char32_t> newGlyphs;

			void OnEvent(const GlyphDesc& src) override
			{
				newGlyphs.push_back(src.charCode);
			}

			void Populate(IFontGlyphBuilder& builder)
			{
				// Copy every glyph of the source font, not just ASCII 32 to 127, so a zoom keeps the extra characters an application added, including those beyond the Basic Multilingual Plane
				for (char32_t g : newGlyphs)
				{
					builder.AddCodePoint(g);
				}
			}
		} glyphBuilder;

		font.arrayFont->ForEachGlyph(glyphBuilder);

		if (extraGlyphs)
		{
			glyphBuilder.newGlyphs.insert(glyphBuilder.newGlyphs.end(), extraGlyphs->begin(), extraGlyphs->end());
		}

		FontSpec newSpec = font.spec;
		newSpec.height = ScaleFontHeight(font.spec.height, zoomLevel);
		AutoFree<IArrayFontSupervisor> newFont = CreateOSFont(glyphBuilder, newSpec);

		char arrayName[128];
		SafeFormat(arrayName, "HQ font %s height %d", font.spec.fontName ? font.spec.fontName : "default", newSpec.height);
		AutoFree<IDX11BitmapArray> new_array2D = CreateDX11BitmapArray(device, activeDC, false, arrayName);
		OSFont osFont{ newFont, font.spec, font.spec.fontName, new_array2D };
		
		struct : IEventCallback<const Fonts::GlyphDesc>
		{
			OSFont* font;
			size_t index = 0;
			void OnEvent(const Fonts::GlyphDesc& gd) override
			{
				struct : Imaging::IImagePopulator<GRAYSCALE>
				{
					size_t index;
					OSFont* font;
					void OnImage(const GRAYSCALE* pixels, int32 width, int32 height) override
					{
						font->array->WriteSubImage(index, pixels, { width, height });
					}
				} addImageToTextureArray;
				addImageToTextureArray.font = font;
				addImageToTextureArray.index = index++;
				font->arrayFont->GenerateImage(gd.charCode, addImageToTextureArray);
			}
		} addGlyphToTextureArray;

		addGlyphToTextureArray.font = &osFont;

		new_array2D->ResetWidth(newFont->Metrics().imgWidth, newFont->Metrics().imgHeight);
		new_array2D->Resize(newFont->NumberOfGlyphs());
		newFont->ForEachGlyph(addGlyphToTextureArray);

		return DX11::OSFont{ newFont.Detach(), font.spec, font.spec.fontName, new_array2D.Detach() };
	}

	struct DX11HQFontFonts: IDX11HQFontResource
	{
		ID3D11Device& device;
		std::vector<OSFont> osFonts;
		IDX11FontRenderer& renderer;
		ID3D11DeviceContext* activeDC = nullptr;

		std::array<ID_FONT, 10> sysFonts =
		{
			ID_FONT::Invalid(),
			ID_FONT::Invalid(),
			ID_FONT::Invalid(),
			ID_FONT::Invalid(),
			ID_FONT::Invalid(),
			ID_FONT::Invalid(),
			ID_FONT::Invalid(),
			ID_FONT::Invalid(),
			ID_FONT::Invalid(),
			ID_FONT::Invalid()
		};

		enum { ID_FONT_OSFONT_OFFSET = 400 };

		DX11HQFontFonts(IDX11FontRenderer& _renderer, ID3D11Device& _device, ID3D11DeviceContext& dc) : renderer(_renderer), device(_device), activeDC(&dc)
		{
		}

		ID_FONT NormalizeFontId(ID_FONT id) const
		{
			if (id.value < 0)
			{
				auto defautlSysId = sysFonts[0];
				return defautlSysId;
			}

			if (id.value >= 0 && id.value < (int)sysFonts.size())
			{
				return sysFonts[id.value];
			}
			else
			{
				return id;
			}
		}

		ID_FONT CreateSysFont(Fonts::IArrayFontSet& glyphs, const Fonts::FontSpec& spec)
		{
			if (spec.sysFontId < 0 || spec.sysFontId >= (int)sysFonts.size())
			{
				Throw(0, "Cannot create system font. sysFontId >= %llu", sysFonts.size());
			}

			if (sysFonts[spec.sysFontId])
			{
				Throw(0, "SysFont(%s) %d already defined", spec.fontName, spec.sysFontId);
			}

			FontSpec osSpec = spec;
			osSpec.sysFontId = -1;

			auto id = sysFonts[spec.sysFontId] = CreateOSFont(glyphs, osSpec);

			return id;
		}

		ID_FONT CreateOSFont(Fonts::IArrayFontSet& glyphs, const Fonts::FontSpec& spec) override
		{
			if (spec.sysFontId >= 0)
			{
				return CreateSysFont(glyphs, spec);
			}

			int i = 0;
			for (auto& osFont : osFonts)
			{
				if (osFont.spec == spec)
				{
					return ID_FONT{ i + ID_FONT_OSFONT_OFFSET };
				}

				i++;
			}

			// The cache keeps the unscaled spec, but the glyphs are rendered at the current zoom level, as SetZoomLevel does for the fonts that already exist
			FontSpec scaledSpec = spec;
			scaledSpec.height = ScaleFontHeight(spec.height, zoomLevel);

			Fonts::IArrayFontSupervisor* new_Font = Fonts::CreateOSFont(glyphs, scaledSpec);
			char arrayName[128];
			SafeFormat(arrayName, "HQ font %s height %d", spec.fontName ? spec.fontName : "default", scaledSpec.height);
			IDX11BitmapArray* new_array2D = CreateDX11BitmapArray(device, *activeDC, false, arrayName);
			OSFont osFont{ new_Font, spec, spec.fontName, new_array2D };
			osFont.spec.fontName = osFont.fontFamily;
			osFonts.push_back(osFont); // osFonts manages lifetime, so we can release our references

			struct : IEventCallback<const Fonts::GlyphDesc>
			{
				OSFont* font;
				size_t index = 0;
				void OnEvent(const Fonts::GlyphDesc& gd) override
				{
					struct : Imaging::IImagePopulator<GRAYSCALE>
					{
						size_t index;
						OSFont* font;
						void OnImage(const GRAYSCALE* pixels, int32 width, int32 height) override
						{
							font->array->WriteSubImage(index, pixels, { width, height });
						}
					} addImageToTextureArray;
					addImageToTextureArray.font = font;
					addImageToTextureArray.index = index++;
					font->arrayFont->GenerateImage(gd.charCode, addImageToTextureArray);
				}
			} addGlyphToTextureArray;

			addGlyphToTextureArray.font = &osFont;

			auto& font = *osFont.arrayFont;
			osFont.array->ResetWidth(font.Metrics().imgWidth, font.Metrics().imgHeight);
			osFont.array->Resize(font.NumberOfGlyphs());
			osFont.arrayFont->ForEachGlyph(addGlyphToTextureArray);

			return ID_FONT{ i + ID_FONT_OSFONT_OFFSET };
		}

		// A texture array has at most D3D11_REQ_TEXTURE2D_ARRAY_AXIS_DIMENSION (2048) slices, and each glyph takes one
		static constexpr int32 MAX_GLYPHS_PER_FONT = 2048;

		std::vector<char32_t> missingGlyphs;

		void EnsureGlyphs(ID_FONT rawId, const fstring& text) override
		{
			if (text.buffer == nullptr || text.length <= 0 || activeDC == nullptr)
			{
				return;
			}

			ID_FONT id = NormalizeFontId(rawId);
			int32 index = id.value - ID_FONT_OSFONT_OFFSET;
			if (index < 0 || index >= (int32)osFonts.size())
			{
				return;
			}

			auto& osFont = osFonts[(size_t)index];

			int32 room = MAX_GLYPHS_PER_FONT - osFont.arrayFont->NumberOfGlyphs();
			if (room <= 0)
			{
				// The font is full, so the code points it lacks keep the default glyph
				return;
			}

			missingGlyphs.clear();

			const char* end = text.buffer + text.length;
			for (const char* p = text.buffer; p < end; )
			{
				char32_t codePoint = ReadUTF8CodePoint(p, end);

				// Control characters have no glyph to show
				if (codePoint < 0x20 || (codePoint >= 0x7F && codePoint <= 0x9F))
				{
					continue;
				}

				if (osFont.arrayFont->HasGlyph(codePoint) || std::find(missingGlyphs.begin(), missingGlyphs.end(), codePoint) != missingGlyphs.end())
				{
					continue;
				}

				if ((int32)missingGlyphs.size() >= room)
				{
					break;
				}

				missingGlyphs.push_back(codePoint);
			}

			if (missingGlyphs.empty())
			{
				return;
			}

			// Rebuild the font at the current zoom with the new glyphs. The font id and the cached spec are unchanged, so every user of the font sees the new glyphs
			DX11::OSFont replacement = DuplicateScaled(osFont, zoomLevel, device, *activeDC, &missingGlyphs);
			osFont.array->Free();
			osFont.arrayFont->Free();
			osFont.array = replacement.array;
			osFont.arrayFont = replacement.arrayFont;
		}

		Vec2i EvalSpan(ID_FONT rawId, const fstring& text) const override
		{
			ID_FONT id = NormalizeFontId(rawId);
			int32 index = id.value - ID_FONT_OSFONT_OFFSET;
			if (index < 0 || index >= (int32)osFonts.size())
			{
				return { 0,0 }; // See interface definition for comments
			}

			auto& osFont = osFonts[index];
			auto& font = *osFont.arrayFont;

			auto& metrics = font.Metrics();
			UNUSED(metrics);

			GuiRectf clipRect{ -1e37f, -1e37f, 1e37f, 1e37f };
			ANON::HQTextBuilder builder(font, clipRect);

			builder.evaluateSpanOnly = true;
			builder.renderer = nullptr;

			struct : IHQTextJob
			{
				Vec2 span { 0, 0 };
				cstr text = nullptr;
				int32 length = 0;
				Vec2 startPos{ 0,0 };
				GuiRectf lastRect = { 0,0,0,0 };

				void Render(IHQTextBuilder& builder) override
				{
					builder.SetCursor(startPos);

					// The text is UTF-8 and need not be null terminated, so decode code points up to its length
					const char* end = text + length;
					for (const char* p = text; p < end; )
					{
						char32_t codePoint = ReadUTF8CodePoint(p, end);
						builder.Write(codePoint, &lastRect);
						span.x = max(lastRect.right, span.x);
						span.y = max(-lastRect.top, span.y);
					}
				}
			} job;

			job.text = text.buffer;
			job.length = text.buffer ? text.length : 0;

			job.Render(builder);

			return Quantize({ job.span });
		}

		virtual ~DX11HQFontFonts()
		{
			for (auto& osFont : osFonts)
			{
				osFont.arrayFont->Free();
				osFont.array->Free();
			}
		}

		void Free() override
		{
			delete this;
		}

		const Fonts::ArrayFontMetrics& GetFontMetrics(ID_FONT rawId) const override
		{
			ID_FONT idFont = NormalizeFontId(rawId);

			int32 index = idFont.value - ID_FONT_OSFONT_OFFSET;
			if (index < 0 || index >= (int32)osFonts.size())
			{
				Throw(0, "DX11Renderer.GetFontMetrics - ID_FONT parameter did not specify a HQ font");
			}

			return osFonts[index].arrayFont->Metrics();
		}

		void RenderHQText(ID_FONT rawId, IHQTextJob& job, IGuiRenderContext::EMode mode, ID3D11DeviceContext& dc, const GuiRect& clipRect) override
		{
			ID_FONT id = NormalizeFontId(rawId);

			int32 index = id.value - ID_FONT_OSFONT_OFFSET;
			if (index < 0 || index >= (int32)osFonts.size())
			{
				Throw(0, "DX11Renderer.RenderHQTest - ID_FONT parameter did not specify a HQ font");
			}

			auto& osFont = osFonts[index];
			auto& font = *osFont.arrayFont;

			ANON::HQTextBuilder builder(font, Dequantize(clipRect));

			builder.evaluateSpanOnly = mode == IGuiRenderContext::EVALUATE_SPAN_ONLY;
			builder.renderer = &renderer;

			if (mode == IGuiRenderContext::RENDER)
			{
				renderer.FlushLayer();
			}

			job.Render(builder);

			if (mode == IGuiRenderContext::RENDER)
			{
				ID3D11ShaderResourceView* gtaViews[1] = { osFont.array->View() };
				dc.PSSetShaderResources(TXUNIT_GENERIC_TXARRAY, 1, gtaViews);
				renderer.ApplyHQFontsShader();
				renderer.FlushLayer();
				renderer.ApplyGuiShader();
			}
		}

		float zoomLevel = 1.0f;

		static constexpr float MIN_ZOOM_LEVEL = 0.25f;
		static constexpr float MAX_ZOOM_LEVEL = 16.0f;

		void SetZoomLevel(float zoomLevel) override
		{
			// A zero, negative or NaN zoom would create empty or inverted fonts, and a huge zoom huge glyph bitmaps for every font
			if (!(zoomLevel >= MIN_ZOOM_LEVEL))
			{
				zoomLevel = MIN_ZOOM_LEVEL;
			}
			else if (zoomLevel > MAX_ZOOM_LEVEL)
			{
				zoomLevel = MAX_ZOOM_LEVEL;
			}

			if (this->zoomLevel != zoomLevel && activeDC)
			{
				this->zoomLevel = zoomLevel;

				for (auto& font : osFonts)
				{
					DX11::OSFont replacement = DuplicateScaled(font, zoomLevel, device, *activeDC);
					font.array->Free();
					font.arrayFont->Free();
					font.array = replacement.array;
					font.arrayFont = replacement.arrayFont;
				}
			}
		}

		ID_FONT FindBestSmallerFont(ID_FONT idRawFont) const override
		{
			if (osFonts.empty())
			{
				return ID_FONT::Invalid();
			}

			ID_FONT idFont = NormalizeFontId(idRawFont);

			int32 index = idFont.value - ID_FONT_OSFONT_OFFSET;
			if (index < 0 || index >= (int32)osFonts.size())
			{
				return ID_FONT::Invalid();
			}

			auto srcFontMetrics = osFonts[index].arrayFont->Metrics();
			int32 fontHeight = srcFontMetrics.height;

			int bestIndex = -1;
			int bestHeight = 0;

			// Search for the next smaller font with the same family
			for (size_t i = 0; i < osFonts.size(); i++)
			{
				auto& metrics = osFonts[i].arrayFont->Metrics();
				if (i != index && EqI(osFonts[i].spec.fontName, osFonts[index].spec.fontName))
				{
					if (metrics.height < fontHeight && metrics.height > bestHeight)
					{
						bestHeight = metrics.height;
						bestIndex = (int) i;
					}
				}
			}

			return bestIndex == -1 ? ID_FONT::Invalid() : ID_FONT{ (int) (ID_FONT_OSFONT_OFFSET + bestIndex) };
		}

		ID_FONT FindSmallestFont() const override
		{
			if (osFonts.empty())
			{
				return ID_FONT::Invalid();
			}

			size_t bestIndex = 0;
			size_t smallestHeight = osFonts[0].spec.height;

			for (size_t i = 1; i < osFonts.size(); i++)
			{
				if (osFonts[i].spec.height < smallestHeight)
				{
					smallestHeight = osFonts[i].spec.height;
					bestIndex = i;
				}
			}

			return ID_FONT((int) (ID_FONT_OSFONT_OFFSET + bestIndex));
		}
	};

	IDX11HQFontResource* CreateDX11HQFonts(IDX11FontRenderer& renderer, ID3D11Device& device, ID3D11DeviceContext& dc)
	{
		return new DX11HQFontFonts(renderer, device, dc);
	}
}