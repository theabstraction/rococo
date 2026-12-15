// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The GUI side of the null renderer: the GUI render context, the bitmap font of !font1.csv, the sprite builder and the HQ fonts.
// The fonts are real: the bitmap font is parsed from its CSV and the HQ fonts are made by GDI through Fonts::CreateOSFont, so text spans,
// and the layouts that depend on them, are those of the DX11 renderer. Only the glyph images and the GPU textures are not made
#include "null.renderer.internal.h"
#include <rococo.io.h>
#include <rococo.strings.h>
#include <rococo.fonts.h>
#include <rococo.fonts.hq.h>
#include <rococo.textures.h>
#include <rococo.maths.h>
#include <rococo.maths.i32.h>
#include <vector>
#include <algorithm>
#include <math.h>

using namespace Rococo;
using namespace Rococo::Strings;
using namespace Rococo::Graphics;
using namespace Rococo::Graphics::Fonts;
using namespace Rococo::Graphics::NullRenderer;

namespace
{
	// Measures the glyphs of the bitmap font without drawing them, as the DX11 GUI's SpanEvaluator does
	struct SpanEvaluator : IGlyphRenderer
	{
		GuiRectf renderZone{ 10000, 10000, -10000, -10000 };

		void DrawGlyph(cr_vec2, cr_vec2, cr_vec2 p0, cr_vec2 p1, FontColour) override
		{
			ExpandZoneToContain(renderZone, p0);
			ExpandZoneToContain(renderZone, p1);
		}
	};

	// Counts the glyphs of the bitmap font, which the DX11 GUI draws as two triangles each
	struct GlyphCounter : IGlyphRenderer
	{
		NullRendererCounters& counters;

		GlyphCounter(NullRendererCounters& _counters) : counters(_counters) {}

		void DrawGlyph(cr_vec2, cr_vec2, cr_vec2, cr_vec2, FontColour) override
		{
			counters.guiTriangles += 2;
		}
	};

	// The texture array of the sprites, as the bitmap array builder sees it. It keeps the span and the count but no texels
	struct NullBitmapArray : Textures::IBitmapArray
	{
		int32 width = 0;
		int32 height = 0;
		size_t count = 0;

		void AddTexture() override { count++; }
		void Clear() override { count = 0; }
		void ResetWidth(int32 newWidth) override { width = newWidth; height = newWidth; }
		void ResetWidth(int32 newWidth, int32 newHeight) override { width = newWidth; height = newHeight; }
		void WriteSubImage(size_t, const RGBAb*, const GuiRect&) override {}
		void WriteSubImage(size_t, const uint8*, Vec2i) override {}
		void WriteSubImage(size_t, Vec2i, IDDSTextureSupervisor*) override {}
		int32 MaxWidth() const override { return 4096; } // As the DX11 bitmap array
		size_t TextureCount() const override { return count; }
	};

	// Gives the bitmap array builder the compressed image files, which it decodes to find the sprite spans
	struct CompressedResourceLoader : Textures::ICompressedResourceLoader
	{
		IO::IInstallation& installation;
		AutoFree<IExpandingBuffer> buffer;

		CompressedResourceLoader(IO::IInstallation& _installation) : installation(_installation), buffer(CreateExpandingBuffer(256_kilobytes))
		{
		}

		void Load(cstr pingPath, IEventCallback<Textures::CompressedTextureBuffer>& onLoad) override
		{
			Textures::StandardLoadFromCompressedTextureBuffer(pingPath, onLoad, installation, *buffer);
		}
	};

	// Wraps the sprite builder, to count the calls
	struct CountingSpriteBuilder : Textures::IBitmapArrayBuilder
	{
		Textures::IBitmapArrayBuilder& inner;
		NullRendererCounters& counters;

		CountingSpriteBuilder(Textures::IBitmapArrayBuilder& _inner, NullRendererCounters& _counters) : inner(_inner), counters(_counters) {}

		void AddBitmap(cstr name) override
		{
			counters.spritesAdded++;
			inner.AddBitmap(name);
		}

		Textures::ISprite* FindBitmap(cstr name) const override
		{
			return inner.FindBitmap(name);
		}

		Textures::ISprite* FindBitmapById(IdSprite spriteId) const override
		{
			return inner.FindBitmapById(spriteId);
		}

		void BuildBitmaps(int32 minWidth, IEventCallback<Textures::BitmapUpdate>* onUpdate) override
		{
			counters.spriteBuilds++;
			inner.BuildBitmaps(minWidth, onUpdate);
		}

		void Clear() override
		{
			inner.Clear();
		}

		void Free()
		{
			delete this;
		}
	};

	struct HQTextBuilder : IHQTextBuilder
	{
		IArrayFont& font;
		const ArrayFontMetrics& metrics;
		Vec2 span;
		GuiRectf nextRect;
		GuiRectf clipRect;
		RGBAb colour{ 255,255,255,255 };
		bool evaluateSpanOnly = true;
		NullRendererCounters* counters = nullptr;

		HQTextBuilder(IArrayFont& _font, const GuiRectf& _clipRect) :
			font(_font),
			metrics(_font.Metrics()),
			span{ (float)metrics.imgWidth, (float)metrics.imgHeight },
			nextRect{ 0, 0, span.x, span.y },
			clipRect(_clipRect)
		{
		}

		const ArrayFontMetrics& Metrics() const override
		{
			return metrics;
		}

		void SetColour(RGBAb newColour) override
		{
			colour = newColour;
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

		// The same layout as the DX11 HQ text builder, without the quads
		void Write(char32_t c, GuiRectf* outputBounds) override
		{
			const ArrayGlyph& g = font[c];

			auto& R = nextRect;
			R.right = R.left + span.x;

			bool isFullyClipped = R.right <= clipRect.left || R.left >= clipRect.right || R.top >= clipRect.bottom || R.bottom <= clipRect.top;

			if (!evaluateSpanOnly && colour.alpha > 0 && !isFullyClipped && counters)
			{
				counters->guiTriangles += 2;
			}

			if (outputBounds != nullptr)
			{
				R.right = R.left + g.B + g.C;
				*outputBounds = R;
			}

			R.left += g.A + g.B + g.C;
		}
	};

	bool AreFontNamesEquivalent(cstr a, cstr b)
	{
		return EqI(a ? a : "", b ? b : "");
	}

	bool AreSpecsEqual(const FontSpec& a, const FontSpec& b)
	{
		return AreFontNamesEquivalent(a.fontName, b.fontName) && a.height == b.height && a.italic == b.italic && a.weight == b.weight;
	}

	int32 ScaleFontHeight(int32 height, float zoomLevel)
	{
		float scaledHeight = (float)height * zoomLevel;
		return (int32)(scaledHeight < 0 ? scaledHeight - 0.5f : scaledHeight + 0.5f);
	}

	struct OSFont
	{
		IArrayFontSupervisor* arrayFont;
		FontSpec spec;
		HString fontFamily;
	};

	struct GlyphList : IArrayFontSet, IEventCallback<const GlyphDesc>
	{
		std::vector<char32_t> glyphs;

		void OnEvent(const GlyphDesc& g) override
		{
			glyphs.push_back(g.charCode);
		}

		void Populate(IFontGlyphBuilder& builder) override
		{
			for (char32_t g : glyphs)
			{
				builder.AddCodePoint(g);
			}
		}
	};

	// The HQ fonts of the null renderer. The id scheme, the system font slots, the zoom and the font search are those of the DX11 HQ fonts
	struct NullHQFonts : IHQFontResource
	{
		NullRendererContext& context;
		std::vector<OSFont> osFonts;
		ID_FONT sysFonts[10];
		float zoomLevel = 1.0f;

		enum { ID_FONT_OSFONT_OFFSET = 400, MAX_GLYPHS_PER_FONT = 2048 };

		NullHQFonts(NullRendererContext& _context) : context(_context)
		{
		}

		~NullHQFonts()
		{
			for (auto& f : osFonts)
			{
				f.arrayFont->Free();
			}
		}

		ID_FONT NormalizeFontId(ID_FONT id) const
		{
			if (id.value < 0) return sysFonts[0];
			if (id.value < (int32)(sizeof(sysFonts) / sizeof(sysFonts[0]))) return sysFonts[id.value];
			return id;
		}

		OSFont* FindFont(ID_FONT rawId)
		{
			int32 index = NormalizeFontId(rawId).value - ID_FONT_OSFONT_OFFSET;
			return (index >= 0 && index < (int32)osFonts.size()) ? &osFonts[(size_t)index] : nullptr;
		}

		const OSFont* FindFont(ID_FONT rawId) const
		{
			return const_cast<NullHQFonts*>(this)->FindFont(rawId);
		}

		ID_FONT CreateOSFont(IArrayFontSet& glyphs, const FontSpec& spec) override
		{
			if (spec.sysFontId >= 0)
			{
				if (spec.sysFontId >= (int32)(sizeof(sysFonts) / sizeof(sysFonts[0])))
				{
					Throw(0, "Cannot create system font. sysFontId >= %llu", (uint64)(sizeof(sysFonts) / sizeof(sysFonts[0])));
				}

				if (sysFonts[spec.sysFontId])
				{
					Throw(0, "SysFont(%s) %d already defined", spec.fontName, spec.sysFontId);
				}

				FontSpec osSpec = spec;
				osSpec.sysFontId = -1;
				sysFonts[spec.sysFontId] = CreateOSFont(glyphs, osSpec);
				return sysFonts[spec.sysFontId];
			}

			for (size_t i = 0; i < osFonts.size(); i++)
			{
				if (AreSpecsEqual(osFonts[i].spec, spec))
				{
					return ID_FONT{ (int32)i + ID_FONT_OSFONT_OFFSET };
				}
			}

			FontSpec scaledSpec = spec;
			scaledSpec.height = ScaleFontHeight(spec.height, zoomLevel);

			OSFont osFont{ Fonts::CreateOSFont(glyphs, scaledSpec), spec, spec.fontName };
			osFont.spec.fontName = osFont.fontFamily;
			osFonts.push_back(osFont);
			context.counters.osFontsCreated++;
			context.log.Log("OS font '%s' height %d -> ID_FONT %d", spec.fontName ? spec.fontName : "", spec.height, (int32)osFonts.size() - 1 + ID_FONT_OSFONT_OFFSET);
			return ID_FONT{ (int32)osFonts.size() - 1 + ID_FONT_OSFONT_OFFSET };
		}

		void Rebuild(OSFont& font, const std::vector<char32_t>* extraGlyphs)
		{
			GlyphList list;
			font.arrayFont->ForEachGlyph(list);
			if (extraGlyphs)
			{
				list.glyphs.insert(list.glyphs.end(), extraGlyphs->begin(), extraGlyphs->end());
			}
			FontSpec newSpec = font.spec;
			newSpec.height = ScaleFontHeight(font.spec.height, zoomLevel);
			IArrayFontSupervisor* replacement = Fonts::CreateOSFont(list, newSpec);
			font.arrayFont->Free();
			font.arrayFont = replacement;
		}

		Vec2i EvalSpan(ID_FONT rawId, const fstring& text) const override
		{
			context.counters.hqTextSpanEvaluations++;

			auto* osFont = FindFont(rawId);
			if (!osFont)
			{
				return { 0,0 };
			}

			GuiRectf clipRect{ -1e37f, -1e37f, 1e37f, 1e37f };
			HQTextBuilder builder(*osFont->arrayFont, clipRect);

			Vec2 span{ 0,0 };
			GuiRectf lastRect{ 0,0,0,0 };
			builder.SetCursor({ 0,0 });
			const char* end = text.buffer + (text.buffer ? text.length : 0);
			for (const char* p = text.buffer; p < end; )
			{
				char32_t codePoint = ReadUTF8CodePoint(p, end);
				builder.Write(codePoint, &lastRect);
				span.x = max(lastRect.right, span.x);
				span.y = max(-lastRect.top, span.y);
			}

			return Quantize(span);
		}

		void EnsureGlyphs(ID_FONT rawId, const fstring& text) override
		{
			auto* osFont = FindFont(rawId);
			if (!osFont || text.buffer == nullptr || text.length <= 0)
			{
				return;
			}

			int32 room = MAX_GLYPHS_PER_FONT - osFont->arrayFont->NumberOfGlyphs();

			std::vector<char32_t> missing;
			const char* end = text.buffer + text.length;
			for (const char* p = text.buffer; p < end && (int32)missing.size() < room; )
			{
				char32_t codePoint = ReadUTF8CodePoint(p, end);
				if (codePoint < 0x20 || (codePoint >= 0x7F && codePoint <= 0x9F)) continue;
				if (osFont->arrayFont->HasGlyph(codePoint) || std::find(missing.begin(), missing.end(), codePoint) != missing.end()) continue;
				missing.push_back(codePoint);
			}

			if (!missing.empty())
			{
				Rebuild(*osFont, &missing);
			}
		}

		const ArrayFontMetrics& GetFontMetrics(ID_FONT rawId) const override
		{
			auto* osFont = FindFont(rawId);
			if (!osFont)
			{
				Throw(0, "NullRenderer.GetFontMetrics - ID_FONT parameter did not specify a HQ font");
			}
			return osFont->arrayFont->Metrics();
		}

		ID_FONT FindBestSmallerFont(ID_FONT rawId) const override
		{
			auto* src = FindFont(rawId);
			if (!src)
			{
				return ID_FONT::Invalid();
			}

			int32 fontHeight = src->arrayFont->Metrics().height;
			int32 bestIndex = -1;
			int32 bestHeight = 0;

			for (size_t i = 0; i < osFonts.size(); i++)
			{
				int32 h = osFonts[i].arrayFont->Metrics().height;
				if (&osFonts[i] != src && EqI(osFonts[i].spec.fontName, src->spec.fontName) && h < fontHeight && h > bestHeight)
				{
					bestHeight = h;
					bestIndex = (int32)i;
				}
			}

			return bestIndex < 0 ? ID_FONT::Invalid() : ID_FONT{ bestIndex + ID_FONT_OSFONT_OFFSET };
		}

		ID_FONT FindSmallestFont() const override
		{
			if (osFonts.empty())
			{
				return ID_FONT::Invalid();
			}

			size_t bestIndex = 0;
			for (size_t i = 1; i < osFonts.size(); i++)
			{
				if (osFonts[i].spec.height < osFonts[bestIndex].spec.height)
				{
					bestIndex = i;
				}
			}

			return ID_FONT{ (int32)bestIndex + ID_FONT_OSFONT_OFFSET };
		}

		void SetZoomLevel(float newZoomLevel) override
		{
			if (!(newZoomLevel >= 0.25f)) newZoomLevel = 0.25f;
			else if (newZoomLevel > 16.0f) newZoomLevel = 16.0f;

			if (zoomLevel != newZoomLevel)
			{
				zoomLevel = newZoomLevel;
				for (auto& f : osFonts)
				{
					Rebuild(f, nullptr);
				}
			}
		}

		void RenderHQText(ID_FONT rawId, IHQTextJob& job, IGuiRenderContext::EMode mode, const GuiRect& clipRect)
		{
			auto* osFont = FindFont(rawId);
			if (!osFont)
			{
				Throw(0, "NullRenderer.RenderHQText - ID_FONT parameter did not specify a HQ font");
			}

			HQTextBuilder builder(*osFont->arrayFont, Dequantize(clipRect));
			builder.evaluateSpanOnly = mode == IGuiRenderContext::EVALUATE_SPAN_ONLY;
			builder.counters = &context.counters;

			if (mode == IGuiRenderContext::RENDER)
			{
				context.counters.hqTextRenders++;
			}
			else
			{
				context.counters.hqTextSpanEvaluations++;
			}

			job.Render(builder);
		}
	};

	struct NullGui : INullGuiSupervisor, IGuiResources
	{
		NullRendererContext& context;
		IRendererMetrics& metrics;
		ITextureManager& textures;
		IMaterials& materials;

		AutoFree<IFontSupervisor> fonts;
		NullBitmapArray spriteArray;
		CompressedResourceLoader loader;
		AutoFree<Textures::IBitmapArrayBuilderSupervisor> spriteArrayBuilder;
		AutoFree<CountingSpriteBuilder> countingSpriteBuilder;
		NullHQFonts hqFonts;
		Vec2i lastSpan{ 1,1 };

		struct Cursor
		{
			Textures::ISprite* sprite = nullptr;
			Vec2i hotspotOffset{ 0,0 };
			EWindowCursor sysCursor = EWindowCursor_Default;
		} cursor;

		enum { GUI_BUFFER_VERTEX_CAPACITY = 3 * 512 }; // As in the DX11 GUI, which limits custom meshes to this many vertices

		NullGui(NullRendererContext& _context, IRendererMetrics& _metrics, ITextureManager& _textures, IMaterials& _materials) :
			context(_context), metrics(_metrics), textures(_textures), materials(_materials), loader(_context.installation), hqFonts(_context)
		{
			cstr csvName = "!font1.csv";
			AutoFree<IExpandingBuffer> csv = CreateExpandingBuffer(64_kilobytes);
			context.installation.LoadResource(csvName, *csv, 4_megabytes);
			fonts = LoadFontCSV(csvName, (const char*)csv->GetData(), csv->Length());

			spriteArrayBuilder = Textures::CreateBitmapArrayBuilder(loader, spriteArray);
			countingSpriteBuilder = new CountingSpriteBuilder(*spriteArrayBuilder, context.counters);
		}

		IGuiResources& GuiResources() override
		{
			return *this;
		}

		void RenderGui(IScene2D& scene, const GuiMetrics& guiMetrics) override
		{
			if (guiMetrics.screenSpan.x == 0 || guiMetrics.screenSpan.y == 0) return;

			if (lastSpan != guiMetrics.screenSpan)
			{
				lastSpan = guiMetrics.screenSpan;
				context.counters.guiResizes++;
				scene.OnGuiResize(lastSpan);
			}

			context.counters.guiRenders++;
			scene.RenderGui(*this);
		}

		void Free() override
		{
			delete this;
		}

		// IGuiRenderContext

		void AddTriangle(const GuiVertex triangle[3]) override
		{
			UNUSED(triangle);
			context.counters.guiTriangles++;
		}

		void DrawCustomTexturedMesh(const GuiRect& absRect, ID_TEXTURE id, cstr pixelShader, const GuiVertex* vertices, size_t nCount) override
		{
			UNUSED(absRect);
			UNUSED(id);
			UNUSED(pixelShader);
			UNUSED(vertices);
			if (nCount > GUI_BUFFER_VERTEX_CAPACITY) Throw(0, "%s - too many triangles. Max vertices: %d", __ROCOCO_FUNCTION__, GUI_BUFFER_VERTEX_CAPACITY);
			context.counters.guiCustomMeshes++;
			context.counters.guiTriangles += nCount / 3;
		}

		void FlushLayer() override
		{
		}

		Vec2i EvalSpan(const Vec2i& pos, IDrawTextJob& job, const GuiRect* clipRect) override
		{
			context.counters.textSpanEvaluations++;

			char stackBuffer[128];
			SpanEvaluator spanEvaluator;
			IGlyphRenderPipeline* pipeline = CreateGlyphRenderPipeline(stackBuffer, sizeof(stackBuffer), spanEvaluator);

			GuiRectf qrect(-10000.0f, -10000.0f, 10000.0f, 10000.0f);
			if (clipRect != nullptr)
			{
				qrect = Dequantize(*clipRect);
			}

			RouteDrawTextBasic(pos, job, *fonts, *pipeline, qrect);

			Vec2i span = Quantize(Span(spanEvaluator.renderZone));
			if (span.x < 0) span.x = 0;
			if (span.y < 0) span.y = 0;
			return span;
		}

		Textures::ISprite* FindSprite(IdSprite id) const override
		{
			return spriteArrayBuilder->FindBitmapById(id);
		}

		void RenderText(const Vec2i& pos, IDrawTextJob& job, const GuiRect* clipRect) override
		{
			context.counters.textRenders++;

			char stackBuffer[128];
			GlyphCounter glyphCounter(context.counters);
			IGlyphRenderPipeline* pipeline = CreateGlyphRenderPipeline(stackBuffer, sizeof(stackBuffer), glyphCounter);

			GuiRectf qrect(-10000.0f, -10000.0f, 10000.0f, 10000.0f);
			if (clipRect != nullptr)
			{
				qrect = Dequantize(*clipRect);
			}

			RouteDrawTextBasic(pos, job, *fonts, *pipeline, qrect);
		}

		void SetGuiShader(cstr) override {}
		void SetNormalBitmapRendering() override {}
		void SetVolatileBitmapRendering(ID_VOLATILE_BITMAP) override {}
		void SetScissorRect(const GuiRect&) override {}
		void ClearScissorRect() override {}

		GuiScale GetGuiScale() const override
		{
			float fontWidth = clamp(fonts->TextureSpan().x, 1.0f, 1000000.0f);
			float spriteWidth = clamp((float)spriteArray.width, 1.0f, 1000000.0f);
			return GuiScale{ 1.0f / lastSpan.x, 1.0f / lastSpan.y, 1.0f / fontWidth, 1.0f / spriteWidth };
		}

		void RenderHQText(ID_FONT id, IHQTextJob& job, EMode mode, const GuiRect& clipRect) override
		{
			hqFonts.RenderHQText(id, job, mode, clipRect);
		}

		IMaterials& Materials() override
		{
			return materials;
		}

		IGuiResources& Resources() override
		{
			return *this;
		}

		IRendererMetrics& Renderer() override
		{
			return metrics;
		}

		// IGuiResources

		const ArrayFontMetrics& GetFontMetrics(ID_FONT idFont) const override
		{
			return hqFonts.GetFontMetrics(idFont);
		}

		Textures::IBitmapArrayBuilder& SpriteBuilder() override
		{
			return *countingSpriteBuilder;
		}

		IFont& FontMetrics() override
		{
			return *fonts;
		}

		IHQFontResource& HQFontsResources() override
		{
			return hqFonts;
		}

		void SetCursorBitmap(IdSprite spriteId, Vec2i hotspotOffset) override
		{
			cursor.sprite = spriteArrayBuilder->FindBitmapById(spriteId);
			cursor.hotspotOffset = hotspotOffset;
		}

		void SetSysCursor(EWindowCursor id) override
		{
			cursor.sysCursor = id;
		}

		ITextureManager& Textures() override
		{
			return textures;
		}
	};
}

namespace Rococo::Graphics::NullRenderer
{
	INullGuiSupervisor* CreateNullGui(NullRendererContext& context, IRendererMetrics& metrics, ITextureManager& textures, IMaterials& materials)
	{
		return new NullGui(context, metrics, textures, materials);
	}
}
