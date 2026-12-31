// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The textures, materials, shaders and meshes of the null renderer. They keep names, spans and vertex counts so that queries give what was created, but own no GPU resources
#include "null.renderer.internal.h"
#include <rococo.functional.h>
#include <rococo.io.h>
#include <rococo.strings.h>
#include <rococo.hashtable.h>
#include <rococo.imaging.h>
#include <rococo.sexml.h>
#include <rococo.textures.h>
#include <RAL/RAL.h>
#include <vector>
#include <string.h>

using namespace Rococo;
using namespace Rococo::Strings;
using namespace Rococo::Graphics;
using namespace Rococo::Graphics::NullRenderer;

namespace
{
	enum class ETextureKind
	{
		Loaded, DepthTarget, RenderTarget, AlphaArray, VolatileBitmap, CubeTexture, Skybox
	};

	cstr ToString(ETextureKind kind)
	{
		switch (kind)
		{
		case ETextureKind::Loaded: return "texture";
		case ETextureKind::DepthTarget: return "depth target";
		case ETextureKind::RenderTarget: return "render target";
		case ETextureKind::AlphaArray: return "alpha texture array";
		case ETextureKind::VolatileBitmap: return "volatile bitmap";
		case ETextureKind::CubeTexture: return "cube texture";
		case ETextureKind::Skybox: return "skybox";
		default: return "?";
		}
	}

	struct TextureRecord
	{
		HString name;
		Vec2i span;
		TextureFormat format;
		ETextureKind kind;
	};

	struct NullRenderTarget : RAL::IRenderTargetSupervisor
	{
		HString name;
		Vec2i span{ 0,0 };

		RAL::ISysRenderTarget& SysRenderTarget() override
		{
			Throw(0, "The null renderer's render target %s has no system render target", name.c_str());
		}

		RAL::ISysShaderView& SysShaderView() override
		{
			Throw(0, "The null renderer's render target %s has no shader view", name.c_str());
		}

		void MatchSpan(Vec2i newSpan) override
		{
			span = newSpan;
		}

		void Free() override
		{
			delete this;
		}
	};

	struct NullMipMappedTextureArray : Textures::IMipMappedTextureArraySupervisor
	{
		uint32 span;
		uint32 numberOfElements;
		uint32 numberOfMipLevels;

		NullMipMappedTextureArray(uint32 _span, uint32 _numberOfElements) : span(_span), numberOfElements(_numberOfElements)
		{
			numberOfMipLevels = 1;
			for (uint32 s = _span; s > 1; s >>= 1)
			{
				numberOfMipLevels++;
			}
		}

		uint32 TexelSpan() const override { return span; }
		uint32 NumberOfElements() const override { return numberOfElements; }
		uint32 NumberOfMipLevels() const override { return numberOfMipLevels; }
		bool ReadSubImage(uint32, uint32, uint32, uint8*) override { return false; }
		void WriteSubImage(uint32, uint32, const RGBAb*, const GuiRect&) override {}
		void WriteSubImage(uint32, uint32, const uint8*, const GuiRect&) override {}
		void GenerateMipMappedSubLevels(uint32, uint32) override {}
		void Free() override { delete this; }
	};

	struct NullTextureManager : INullTextureManagerSupervisor, ICubeTextures
	{
		NullRendererContext& context;
		std::vector<TextureRecord> textures; // ID_TEXTURE(i + 1) is textures[i]
		std::vector<TextureRecord> cubes; // ID_CUBE_TEXTURE(i + 1) is cubes[i]
		std::vector<TextureRecord> volatileBitmaps; // ID_VOLATILE_BITMAP(i) is volatileBitmaps[i]
		stringmap<size_t> nameToTextureIndex;
		AutoFree<IExpandingBuffer> fileBuffer;

		NullTextureManager(NullRendererContext& _context) : context(_context), fileBuffer(CreateExpandingBuffer(64_kilobytes))
		{
		}

		ID_TEXTURE AddTexture(cstr name, Vec2i span, TextureFormat format, ETextureKind kind)
		{
			textures.push_back(TextureRecord{ name ? name : "", span, format, kind });
			ID_TEXTURE id(textures.size());
			if (name && *name) nameToTextureIndex[name] = textures.size() - 1;
			context.counters.texturesCreated++;
			context.log.Log("%s '%s' %d x %d -> ID_TEXTURE %llu", ToString(kind), name ? name : "", span.x, span.y, (uint64)id.value);
			return id;
		}

		const TextureRecord* FindRecord(ID_TEXTURE id) const
		{
			if (id.value == 0 || id.value > textures.size()) return nullptr;
			return &textures[id.value - 1];
		}

		void AssignToPS(uint32, ID_TEXTURE) override {}
		void AssignMaterialsToPS() override {}
		void SetRenderTarget(ID_TEXTURE, ID_TEXTURE) override {}
		void SetRenderTarget(RAL::IGBuffers&, ID_TEXTURE) override {}

		ID_TEXTURE CreateDepthTarget(cstr targetName, int32 width, int32 height) override
		{
			return AddTexture(targetName, { width, height }, TextureFormat::F_32_BIT_FLOAT, ETextureKind::DepthTarget);
		}

		void ResizeDepthTarget(ID_TEXTURE id, int32 width, int32 height) override
		{
			if (id.value == 0 || id.value > textures.size() || textures[id.value - 1].kind != ETextureKind::DepthTarget)
			{
				Throw(0, "%s: %llu was not a depth target", __ROCOCO_FUNCTION__, (uint64)id.value);
			}
			textures[id.value - 1].span = { width, height };
		}

		ID_TEXTURE CreateRenderTarget(cstr renderTargetName, int32 width, int32 height, TextureFormat format) override
		{
			return AddTexture(renderTargetName, { width, height }, format, ETextureKind::RenderTarget);
		}

		RAL::IRenderTargetSupervisor* CreateDynamicTarget(cstr name)
		{
			auto* target = new NullRenderTarget();
			target->name = name ? name : "";
			context.counters.texturesCreated++;
			context.log.Log("dynamic render target '%s'", target->name.c_str());
			return target;
		}

		RAL::IRenderTargetSupervisor* CreateDynamicRenderTarget(cstr name) override { return CreateDynamicTarget(name); }
		RAL::IRenderTargetSupervisor* CreateDynamicDepthTarget(cstr name) override { return CreateDynamicTarget(name); }
		RAL::IRenderTargetSupervisor* CreateDynamicNormalTarget(cstr name) override { return CreateDynamicTarget(name); }
		RAL::IRenderTargetSupervisor* CreateDynamicVec4Target(cstr name) override { return CreateDynamicTarget(name); }
		RAL::IRenderTargetSupervisor* CreateDynamicHalfVec4Target(cstr name) override { return CreateDynamicTarget(name); }
		RAL::IRenderTargetSupervisor* CreateDynamicHalfFloatTarget(cstr name) override { return CreateDynamicTarget(name); }

		ID_VOLATILE_BITMAP CreateVolatileBitmap(cstr pingPath) override
		{
			// As the DX11 renderer does, the image must exist, but the null renderer does not decode it
			fileBuffer->Resize(0);
			context.installation.LoadResource(pingPath, *fileBuffer, 64_megabytes);
			volatileBitmaps.push_back(TextureRecord{ pingPath, {0,0}, TextureFormat::F_RGBA_32_BIT, ETextureKind::VolatileBitmap });
			context.counters.texturesCreated++;
			context.log.Log("volatile bitmap '%s'", pingPath);
			return ID_VOLATILE_BITMAP(volatileBitmaps.size() - 1);
		}

		void Free() override
		{
			delete this;
		}

		ID_TEXTURE LoadAlphaTextureArray(cstr uniqueName, Vec2i span, int32 nElements, ITextureLoadEnumerator& enumerator) override
		{
			auto i = nameToTextureIndex.find(uniqueName);
			if (i != nameToTextureIndex.end())
			{
				return ID_TEXTURE(i->second + 1);
			}

			struct : IEventCallback<TextureLoadData>
			{
				int32 count = 0;
				void OnEvent(TextureLoadData&) override
				{
					count++;
				}
			} counter;

			enumerator.ForEachElement(counter, false);

			if (counter.count > nElements)
			{
				Throw(0, "%s: %s has %d elements, more than the %d given", __ROCOCO_FUNCTION__, uniqueName, counter.count, nElements);
			}

			return AddTexture(uniqueName, span, TextureFormat::F_8_BIT_UINT, ETextureKind::AlphaArray);
		}

		ID_TEXTURE FindTexture(cstr name) const override
		{
			auto i = nameToTextureIndex.find(name);
			return i != nameToTextureIndex.end() ? ID_TEXTURE(i->second + 1) : ID_TEXTURE::Invalid();
		}

		ID_TEXTURE LoadDDSTexture(cstr pingPath) override
		{
			ID_TEXTURE existing = FindTexture(pingPath);
			if (existing)
			{
				return existing;
			}

			// Read the header, so that a missing or bad file throws as it does with the DX11 renderer, and the texture gets the span of the file
			fileBuffer->Resize(0);
			context.installation.LoadResource(pingPath, *fileBuffer, 512_megabytes);
			const uint8* data = fileBuffer->GetData();
			if (fileBuffer->Length() < 128 || memcmp(data, "DDS ", 4) != 0)
			{
				Throw(0, "%s: %s is not a DDS file", __ROCOCO_FUNCTION__, pingPath);
			}

			uint32 height, width;
			memcpy(&height, data + 12, sizeof(height));
			memcpy(&width, data + 16, sizeof(width));
			return AddTexture(pingPath, { (int32)width, (int32)height }, TextureFormat::F_UNKNOWN, ETextureKind::Loaded);
		}

		ID_TEXTURE CreateRGBATexture(cstr name, uint32 width, uint32 height, uint32 mipCount, bool sRGB, const RGBAb* const* mipPixels) override
		{
			UNUSED(mipCount);
			UNUSED(sRGB);
			UNUSED(mipPixels);
			return AddTexture(name ? name : "rgba", { (int32)width, (int32)height }, TextureFormat::F_RGBA_32_BIT, ETextureKind::Loaded);
		}

		void UpdateRGBATexture(ID_TEXTURE id, uint32 mipCount, const RGBAb* const* mipPixels) override
		{
			UNUSED(id);
			UNUSED(mipCount);
			UNUSED(mipPixels);
		}

		ID_TEXTURE CreateRG8Texture(cstr name, uint32 width, uint32 height, uint32 mipCount, const uint8* const* mipPixels) override
		{
			UNUSED(mipCount);
			UNUSED(mipPixels);
			return AddTexture(name ? name : "rg8", { (int32)width, (int32)height }, TextureFormat::F_UNKNOWN, ETextureKind::Loaded);
		}

		void UpdateRG8Texture(ID_TEXTURE id, uint32 mipCount, const uint8* const* mipPixels) override
		{
			UNUSED(id);
			UNUSED(mipCount);
			UNUSED(mipPixels);
		}

		ID_TEXTURE CreateComputeTexture(cstr name, uint32 width, uint32 height, TextureFormat format, bool withMips) override
		{
			UNUSED(withMips);
			return AddTexture(name ? name : "compute", { (int32)width, (int32)height }, format, ETextureKind::Loaded);
		}

		bool DispatchComputeToTextures(cstr shaderPingPath, const void* constantData, uint32 constantBytes, const ID_TEXTURE* outTextures, uint32 outTextureCount, uint32 groupsX, uint32 groupsY, uint32 groupsZ) override
		{
			UNUSED(shaderPingPath);
			UNUSED(constantData);
			UNUSED(constantBytes);
			UNUSED(outTextures);
			UNUSED(outTextureCount);
			UNUSED(groupsX);
			UNUSED(groupsY);
			UNUSED(groupsZ);
			return true;
		}

		void GenerateTextureMips(ID_TEXTURE id) override
		{
			UNUSED(id);
		}

		void ReleaseTexture(ID_TEXTURE id) override
		{
			UNUSED(id);
		}

		ICubeTextures& CubeTextures() override
		{
			return *this;
		}

		CubeRenderTarget CreateCubeRenderTarget(cstr name, int32 faceSpan, bool hasMips) override
		{
			if (faceSpan < 1 || faceSpan > 4096)
			{
				Throw(0, "%s(%s): faceSpan %d. It must be 1 to 4096", __ROCOCO_FUNCTION__, name, faceSpan);
			}

			CubeRenderTarget target;
			target.faceSpan = faceSpan;
			target.hasMips = hasMips;

			for (int i = 0; i < 6; i++)
			{
				char faceName[260];
				SafeFormat(faceName, "%s.face%d", name, i);
				target.faces[i] = AddTexture(faceName, { faceSpan, faceSpan }, TextureFormat::F_UNKNOWN, ETextureKind::RenderTarget);
			}

			char depthName[260];
			SafeFormat(depthName, "%s.depth", name);
			target.depth = AddTexture(depthName, { faceSpan, faceSpan }, TextureFormat::F_32_BIT_FLOAT, ETextureKind::DepthTarget);

			cubes.push_back(TextureRecord{ name, { faceSpan, faceSpan }, TextureFormat::F_UNKNOWN, ETextureKind::CubeTexture });
			context.counters.texturesCreated++;
			target.cube = ID_CUBE_TEXTURE(cubes.size());
			context.log.Log("cube render target '%s' %d x %d%s -> ID_CUBE_TEXTURE %llu", name, faceSpan, faceSpan, hasMips ? " with mips" : "", (uint64)target.cube.value);
			return target;
		}

		void ReleaseCubeRenderTarget(const CubeRenderTarget& target) override
		{
			context.log.Log("cube render target ID_CUBE_TEXTURE %llu released", (uint64)target.cube.value);
		}

		void GenerateCubeMips(const CubeRenderTarget& target) override
		{
			if (!target.hasMips || target.cube.value == 0 || target.cube.value > cubes.size())
			{
				Throw(0, "%s: the cube is not a cube render target with mips", __ROCOCO_FUNCTION__);
			}
		}

		ID_CUBE_TEXTURE CreateCubeTexture(cstr path, cstr extension) override
		{
			char name[260];
			SafeFormat(name, "%s*%s", path, extension);
			for (size_t i = 0; i < cubes.size(); i++)
			{
				if (Eq(cubes[i].name, name)) return ID_CUBE_TEXTURE(i + 1);
			}
			cubes.push_back(TextureRecord{ name, {0,0}, TextureFormat::F_RGBA_32_BIT, ETextureKind::CubeTexture });
			context.counters.texturesCreated++;
			context.log.Log("cube texture '%s' -> ID_CUBE_TEXTURE %llu", name, (uint64)cubes.size());
			return ID_CUBE_TEXTURE(cubes.size());
		}

		ID_CUBE_TEXTURE CreateSkyboxCubeIdFromMaterialArrayIndices(int32 XMaxFace, int32 XMinFace, int32 YMaxFace, int32 YMinFace, int32 ZMaxFace, int32 ZMinFace) override
		{
			char name[128];
			SafeFormat(name, "skybox %d %d %d %d %d %d", XMaxFace, XMinFace, YMaxFace, YMinFace, ZMaxFace, ZMinFace);
			cubes.push_back(TextureRecord{ name, {0,0}, TextureFormat::F_RGBA_32_BIT, ETextureKind::Skybox });
			context.counters.texturesCreated++;
			context.log.Log("%s -> ID_CUBE_TEXTURE %llu", name, (uint64)cubes.size());
			return ID_CUBE_TEXTURE(cubes.size());
		}

		void SetGenericTextureArray(ID_TEXTURE) override {}

		ID_TEXTURE RegisterGenericTextureArray(cstr, Textures::IMipMappedTextureArray&) override { return ID_TEXTURE(); }

		void WriteRGBATextureArrayTopLevel(Textures::IMipMappedTextureArray&, uint32, const RGBAb*) override {}

		void UnregisterGenericTextureArray(ID_TEXTURE) override {}
		void ShowTextureVenue(IMathsVisitor&) override {}

		int64 Size() const override
		{
			return (int64)textures.size();
		}

		size_t TextureCount() const override
		{
			return textures.size() + cubes.size() + volatileBitmaps.size();
		}

		ID_VOLATILE_BITMAP SetVolatileBitmapPixels(cstr name, Vec2i span) override
		{
			for (size_t i = 0; i < volatileBitmaps.size(); i++)
			{
				if (Eq(volatileBitmaps[i].name.c_str(), name))
				{
					volatileBitmaps[i].span = span;
					return ID_VOLATILE_BITMAP(i);
				}
			}

			volatileBitmaps.push_back(TextureRecord{ name, span, TextureFormat::F_RGBA_32_BIT, ETextureKind::VolatileBitmap });
			context.counters.texturesCreated++;
			context.log.Log("volatile bitmap '%s' from pixels, %d x %d", name, span.x, span.y);
			return ID_VOLATILE_BITMAP(volatileBitmaps.size() - 1);
		}

		bool TryGetTextureDesc(TextureDesc& desc, ID_TEXTURE id) const override
		{
			auto* t = FindRecord(id);
			if (!t) return false;
			desc.width = (uint32)t->span.x;
			desc.height = (uint32)t->span.y;
			desc.format = t->format;
			return true;
		}

		Vec2i GetRenderTargetSpan(ID_TEXTURE id) const override
		{
			auto* t = FindRecord(id);
			return t ? t->span : Vec2i{ 0,0 };
		}

		Vec2i GetTextureSpan(ID_TEXTURE id) const override
		{
			auto* t = FindRecord(id);
			return t ? t->span : Vec2i{ 0,0 };
		}

		void CompressJPeg(const RGBAb* data, Vec2i span, cstr filename, int quality) const override
		{
			Imaging::CompressJPeg(data, span, filename, quality);
		}

		void CompressTiff(const RGBAb* data, Vec2i span, cstr filename) const override
		{
			Imaging::CompressTiff(data, span, filename);
		}

		bool DecompressJPeg(Imaging::IImageLoadEvents& loadEvents, const unsigned char* sourceBuffer, size_t dataLengthBytes) const override
		{
			return Imaging::DecompressJPeg(loadEvents, sourceBuffer, dataLengthBytes);
		}

		bool DecompressTiff(Imaging::IImageLoadEvents& loadEvents, const unsigned char* sourceBuffer, size_t dataLengthBytes) const override
		{
			return Imaging::DecompressTiff(loadEvents, sourceBuffer, dataLengthBytes);
		}

		Textures::IMipMappedTextureArraySupervisor* DefineRGBATextureArray(uint32 numberOfElements, uint32 span, TextureArrayCreationFlags) override
		{
			context.counters.texturesCreated++;
			context.log.Log("RGBA texture array %u x %u x %u", span, span, numberOfElements);
			return new NullMipMappedTextureArray(span, numberOfElements);
		}
	};

	struct NullMaterials : INullMaterialsSupervisor
	{
		NullRendererContext& context;
		std::vector<HString> names; // MaterialId(i + 1) is names[i], as in the DX11 renderer
		std::vector<bool> isFromMaterialFile; // isFromMaterialFile[i] is true when names[i] came from a (Material (Name ...)) directive, rather than a GetMaterialId lookup
		stringmap<int> nameToId;
		AutoFree<IExpandingBuffer> fileBuffer;

		NullMaterials(NullRendererContext& _context) : context(_context), fileBuffer(CreateExpandingBuffer(4_kilobytes))
		{
		}

		void GetMaterialArrayMetrics(MaterialArrayMetrics& metrics) const override
		{
			metrics.NumberOfElements = (int32)names.size();
			metrics.Width = names.empty() ? 0 : 1024;
		}

		TextureSliceId GetMaterialColourTextureIndex(MaterialId id) const override
		{
			return TextureSliceId(id.ToInt() - 1);
		}

		TextureSliceId GetMaterialNormalTextureIndex(MaterialId id) const override
		{
			return TextureSliceId(id.ToInt() - 1);
		}

		// Unlike the DX11 renderer, which only knows the materials of the material files, the null renderer defines a material for any name it is asked for,
		// so that scripts that refer to materials by name run on without the material files and their textures
		MaterialId GetMaterialId(cstr name) const override
		{
			if (name == nullptr || *name == 0)
			{
				return MaterialId(-1);
			}

			U8FilePath expandedPath;
			if (name[0] == '#')
			{
				if (!context.installation.TryExpandMacro(name, expandedPath))
				{
					return MaterialId(-1);
				}
				name = expandedPath;
			}

			auto i = nameToId.find(name);
			if (i != nameToId.end())
			{
				return MaterialId(i->second);
			}

			auto* This = const_cast<NullMaterials*>(this);
			return MaterialId(This->DefineMaterial(name, false));
		}

		int DefineMaterial(cstr name, bool isFromFile)
		{
			names.push_back(name);
			isFromMaterialFile.push_back(isFromFile);
			int id = (int)names.size();
			nameToId[name] = id;
			context.counters.materialsDefined++;
			context.log.Log("material '%s' -> MaterialId %d", name, id);
			return id;
		}

		cstr GetMaterialTextureName(MaterialId id) const override
		{
			size_t index = (size_t)(id.ToInt() - 1);
			return index < names.size() ? names[index].c_str() : nullptr;
		}

		bool IsDefined(MaterialId id) const override
		{
			size_t index = (size_t)(id.ToInt() - 1);
			return index < names.size();
		}

		void LoadMaterialTextureFile(cstr pingPath) override
		{
			fileBuffer->Resize(0);
			context.installation.LoadResource(pingPath, *fileBuffer, 1_megabytes);
			if (fileBuffer->Length() == 0)
			{
				Throw(0, "Empty file: %s", pingPath);
			}
			context.counters.materialFilesLoaded++;
			context.log.Log("material file '%s'", pingPath);

			// As with DX11, each (Material (Name <category.name>) ...) directive defines a material. The maps and colours are not loaded
			cstr text = (cstr)fileBuffer->GetData();
			OS::ParseSXMLFromString(pingPath, text, [this, pingPath](const Sex::SEXML::ISEXMLDirectiveList& topLevelDirectives)
				{
					for (size_t index = 0; index < topLevelDirectives.NumberOfDirectives(); ++index)
					{
						auto& directive = topLevelDirectives[index];
						if (Eq(directive.FQName(), "Material"))
						{
							AddMaterialFromDirective(directive, pingPath);
						}
					}
				}
			);
		}

		void AddMaterialFromDirective(const Sex::SEXML::ISEXMLDirective& directive, cstr pingPath)
		{
			cstr name = Sex::SEXML::AsString(directive["Name"]).c_str();
			if (strchr(name, '.') == nullptr)
			{
				Throw(0, "%s: material %s: name must have a period character as in marble.rough", pingPath, name);
			}

			auto i = nameToId.find(name);
			if (i != nameToId.end())
			{
				if (isFromMaterialFile[i->second - 1])
				{
					Throw(0, "%s: duplicate material name '%s'", pingPath, name);
				}

				// A script asked for the name before the file defined it, so the file keeps the id it was given
				isFromMaterialFile[i->second - 1] = true;
				return;
			}

			DefineMaterial(name, true);
		}

		void ForEachMaterial(Rococo::Function<void(MaterialId id)> lambda) override
		{
			for (size_t i = 0; i < names.size(); i++)
			{
				lambda(MaterialId((int)(i + 1)));
			}
		}

		void ClearMaterials() override
		{
			names.clear();
			isFromMaterialFile.clear();
			nameToId.clear();
		}

		void CommitMaterials() override
		{
		}

		void Free() override
		{
			delete this;
		}
	};

	struct NullShaders : INullShadersSupervisor
	{
		NullRendererContext& context;
		std::vector<HString> paths; // Every shader id is an index into this. Vertex, pixel and geometry shaders share the index space
		stringmap<size_t> pathToIndex;

		NullShaders(NullRendererContext& _context) : context(_context)
		{
		}

		size_t GetIndex(cstr kind, cstr pingPath)
		{
			if (pingPath == nullptr || *pingPath == 0)
			{
				Throw(0, "%s: blank ping path for a %s", __ROCOCO_FUNCTION__, kind);
			}

			auto i = pathToIndex.find(pingPath);
			if (i != pathToIndex.end())
			{
				return i->second;
			}

			paths.push_back(pingPath);
			size_t index = paths.size() - 1;
			pathToIndex[pingPath] = index;
			context.counters.shadersCreated++;
			context.log.Log("%s '%s' -> %llu", kind, pingPath, (uint64)index);
			return index;
		}

		ID_GEOMETRY_SHADER CreateGeometryShader(cstr pingPath) override
		{
			return ID_GEOMETRY_SHADER(GetIndex("geometry shader", pingPath));
		}

		ID_VERTEX_SHADER CreateVertexShader(cstr pingPath, const VertexElement* elements) override
		{
			if (elements == nullptr)
			{
				Throw(0, "%s: %s - null vertex elements", __ROCOCO_FUNCTION__, pingPath);
			}
			return ID_VERTEX_SHADER(GetIndex("vertex shader", pingPath));
		}

		ID_VERTEX_SHADER CreateObjectVertexShader(cstr pingPath) override
		{
			return ID_VERTEX_SHADER(GetIndex("object vertex shader", pingPath));
		}

		ID_VERTEX_SHADER CreateParticleVertexShader(cstr pingPath) override
		{
			return ID_VERTEX_SHADER(GetIndex("particle vertex shader", pingPath));
		}

		ID_PIXEL_SHADER CreatePixelShader(cstr pingPath) override
		{
			return ID_PIXEL_SHADER(GetIndex("pixel shader", pingPath));
		}

		void ShowVenue(IMathsVisitor&) override {}
		void UpdatePixelShader(cstr) override {}
		void UpdateVertexShader(cstr) override {}

		bool UseGeometryShader(ID_GEOMETRY_SHADER gid) override
		{
			context.counters.shaderBinds++;
			return !gid || gid.value < paths.size();
		}

		bool UseShaders(ID_VERTEX_SHADER vid, ID_PIXEL_SHADER pid) override
		{
			context.counters.shaderBinds++;
			return vid.value < paths.size() && pid.value < paths.size();
		}

		bool IsShader(ID_VERTEX_SHADER id) const override
		{
			return id.value < paths.size();
		}

		void Free() override
		{
			delete this;
		}
	};

	struct NullMesh
	{
		RAL::RALMeshBuffer buffer;
		std::vector<RAL::RALMeshSection> sections;
		bool isSkinned = false;
		bool isSky = false;
		bool isLive = false;
	};

	struct NullMeshes : INullMeshesSupervisor
	{
		NullRendererContext& context;
		std::vector<NullMesh> meshes; // ID_SYS_MESH(i) is meshes[i]. Deleted meshes keep their slot, so ids are never reused

		NullMeshes(NullRendererContext& _context) : context(_context)
		{
		}

		NullMesh& GetMesh(ID_SYS_MESH id, cstr function)
		{
			if (id.value >= meshes.size() || !meshes[id.value].isLive)
			{
				Throw(0, "%s: no mesh with id %llu", function, (uint64)id.value);
			}
			return meshes[id.value];
		}

		ID_SYS_MESH AddMesh(uint32 nVertices, bool isSkinned, bool isSky)
		{
			NullMesh m;
			m.buffer = RAL::RALMeshBuffer{};
			m.buffer.numberOfVertices = nVertices;
			m.buffer.topology = RAL::PrimitiveTopology::TRIANGLELIST;
			m.isSkinned = isSkinned;
			m.isSky = isSky;
			m.isLive = true;
			meshes.push_back(m);
			context.counters.meshesCreated++;
			context.counters.meshesLive++;
			context.log.Log("%s mesh of %u vertices -> ID_SYS_MESH %llu", isSky ? "sky" : (isSkinned ? "skinned" : "triangle"), nVertices, (uint64)(meshes.size() - 1));
			return ID_SYS_MESH(meshes.size() - 1);
		}

		void ClearMeshes() override
		{
			for (auto& m : meshes)
			{
				if (m.isLive)
				{
					m.isLive = false;
					context.counters.meshesDeleted++;
					context.counters.meshesLive--;
				}
			}
		}

		ID_SYS_MESH CreateSkyMesh(const SkyVertex* vertices, uint32 nVertices) override
		{
			if (vertices == nullptr && nVertices > 0) Throw(0, "%s: null vertices", __ROCOCO_FUNCTION__);
			return AddMesh(nVertices, false, true);
		}

		ID_SYS_MESH CreateTriangleMesh(const ObjectVertex* vertices, uint32 nVertices, const BoneWeights* weights) override
		{
			if (vertices == nullptr && nVertices > 0) Throw(0, "%s: null vertices", __ROCOCO_FUNCTION__);
			return AddMesh(nVertices, weights != nullptr, false);
		}

		void DeleteMesh(ID_SYS_MESH id) override
		{
			if (id.value < meshes.size() && meshes[id.value].isLive)
			{
				meshes[id.value].isLive = false;
				meshes[id.value].sections.clear();
				context.counters.meshesDeleted++;
				context.counters.meshesLive--;
			}
		}

		void GetMeshDesc(char desc[256], ID_SYS_MESH id) override
		{
			if (id.value < meshes.size() && meshes[id.value].isLive)
			{
				auto& m = meshes[id.value];
				SafeFormat(desc, 256, "%s mesh, %u vertices, %u sections", m.isSky ? "Sky" : (m.isSkinned ? "Skinned" : "Triangle"), m.buffer.numberOfVertices, m.buffer.numberOfSections);
			}
			else
			{
				SafeFormat(desc, 256, "No mesh %llu", (uint64)id.value);
			}
		}

		void SetShadowCasting(ID_SYS_MESH id, boolean32 isActive) override
		{
			GetMesh(id, __ROCOCO_FUNCTION__).buffer.disableShadowCasting = !isActive;
		}

		void ShowVenue(IMathsVisitor&) override {}

		void UpdateMesh(ID_SYS_MESH id, const ObjectVertex* vertices, uint32 nVertices, const BoneWeights* weights) override
		{
			auto& m = GetMesh(id, __ROCOCO_FUNCTION__);
			if (vertices == nullptr && nVertices > 0) Throw(0, "%s: null vertices", __ROCOCO_FUNCTION__);
			m.buffer.numberOfVertices = nVertices;
			m.isSkinned = weights != nullptr;
			m.sections.clear();
			m.buffer.sections = nullptr;
			m.buffer.numberOfSections = 0;
			context.counters.meshesUpdated++;
		}

		void UpdateDynamicPositionsAndNormals(ID_SYS_MESH id, const Vec3* positions, const Vec3* normals, uint32 nVertices) override
		{
			auto& m = GetMesh(id, __ROCOCO_FUNCTION__);
			if (positions == nullptr || normals == nullptr || nVertices == 0 || nVertices != m.buffer.numberOfVertices)
			{
				Throw(0, "%s: %u vertices given for a mesh of %u", __ROCOCO_FUNCTION__, nVertices, m.buffer.numberOfVertices);
			}
			context.counters.meshesUpdated++;
		}

		// The null renderer has no GPU, so Phong samples and control points are only checked against the mesh and counted
		void SetPhongSamples(ID_SYS_MESH id, const PhongSampleVertex* samples, uint32 nVertices) override
		{
			GetMesh(id, __ROCOCO_FUNCTION__);
			if (samples == nullptr && nVertices > 0)
			{
				Throw(0, "%s: samples was null for %u vertices", __ROCOCO_FUNCTION__, nVertices);
			}
			context.counters.meshesUpdated++;
		}

		void UpdatePhongControlPoints(ID_SYS_MESH id, const PhongControlPoint* controlPoints, uint32 nControlPoints) override
		{
			GetMesh(id, __ROCOCO_FUNCTION__);
			if (controlPoints == nullptr && nControlPoints > 0)
			{
				Throw(0, "%s: controlPoints was null for %u control points", __ROCOCO_FUNCTION__, nControlPoints);
			}
			context.counters.meshesUpdated++;
		}

		RAL::RALMeshBuffer& GetBuffer(ID_SYS_MESH id) override
		{
			return GetMesh(id, __ROCOCO_FUNCTION__).buffer;
		}

		void SetMeshSections(ID_SYS_MESH id, const RAL::RALMeshSection* sections, uint32 nSections) override
		{
			auto& m = GetMesh(id, __ROCOCO_FUNCTION__);

			if (nSections > 0 && sections == nullptr)
			{
				Throw(0, "%s: %u sections were specified, but the section array was null", __ROCOCO_FUNCTION__, nSections);
			}

			for (uint32 i = 0; i < nSections; i++)
			{
				auto& s = sections[i];
				if ((s.firstVertex % 3) != 0 || (s.vertexCount % 3) != 0 || (uint64)s.firstVertex + (uint64)s.vertexCount > (uint64)m.buffer.numberOfVertices)
				{
					Throw(0, "%s: section %u, %u vertices from vertex %u, is not a whole number of triangles within the %u vertices of the mesh", __ROCOCO_FUNCTION__, i, s.vertexCount, s.firstVertex, m.buffer.numberOfVertices);
				}
			}

			m.sections.assign(sections, sections + nSections);
			m.buffer.sections = m.sections.empty() ? nullptr : m.sections.data();
			m.buffer.numberOfSections = nSections;
		}

		bool IsMesh(ID_SYS_MESH id) const override
		{
			return id.value < meshes.size() && meshes[id.value].isLive;
		}

		void Free() override
		{
			delete this;
		}
	};
}

namespace Rococo::Graphics::NullRenderer
{
	INullTextureManagerSupervisor* CreateNullTextureManager(NullRendererContext& context)
	{
		return new NullTextureManager(context);
	}

	INullMaterialsSupervisor* CreateNullMaterials(NullRendererContext& context)
	{
		return new NullMaterials(context);
	}

	INullShadersSupervisor* CreateNullShaders(NullRendererContext& context)
	{
		return new NullShaders(context);
	}

	INullMeshesSupervisor* CreateNullMeshes(NullRendererContext& context)
	{
		return new NullMeshes(context);
	}
}
