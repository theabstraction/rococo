#include "dx11.renderer.h"
#include "rococo.renderer.h"
#include "dx11helpers.inl"
#include "dx11buffers.inl"
#include "rococo.hashtable.h"
#include "rococo.imaging.h"
#include "rococo.io.h"
#include "rococo.sexml.h"
#include "sexy.types.h"

#include "rococo.dds.win32.h"

using namespace Rococo::DX11;
using namespace Rococo::Graphics;
using namespace Rococo::Strings;
using namespace Rococo::Sex::SEXML;

struct TxTableId
{
	enum class Type : int32 { Colour, Normal, Roughness } type;
	int32 span;
	DXGI_FORMAT format;

	static inline uint64_t Mix64(uint64_t x) {           // splitmix64 finaliser
		x ^= x >> 30; x *= 0xbf58476d1ce4e5b9ULL;
		x ^= x >> 27; x *= 0x94d049bb133111ebULL;
		x ^= x >> 31; return x;
	}

	static inline uint64_t Hash3(int32_t a, int32_t b, int32_t c)
	{
		uint64_t h = Mix64((uint32_t)a);
		h = Mix64(h ^ (uint32_t)b);
		h = Mix64(h ^ (uint32_t)c);
		return h;
	}

	bool operator==(const TxTableId& item) const
	{
		return item.type == type && item.span == span && item.format == format;
	}
};

template<> struct std::hash<TxTableId>
{
	size_t operator()(const TxTableId& k) const noexcept
	{
		return (size_t)TxTableId::Hash3((int32)k.type, (int32)k.span, (int32)k.format);
	}
};

struct MaterialTextureSlot
{
	size_t index;
	TxTableId tableId;
	IDX11BitmapArray* textures;
};

struct MaterialDef
{
	// Ping path where material is defined
	HString srcPath;

	// Line number where material is defined
	int srcIndex;

	HString name;
	HString colourMap;
	HString normalMap;
	HString roughnessMap;
	RGBAb diffuse;
	RGBAb emission;

	MaterialTextureSlot colourSlot;
	MaterialTextureSlot normalSlot;

	MaterialTextureSlot& GetSlot(TxTableId::Type type)
	{
		switch (type)
		{
		case TxTableId::Type::Colour:
			return colourSlot;
		case TxTableId::Type::Normal:
			return normalSlot;
		default:
			Throw(0, "Bad slot: %d", (int)type);
		}
	}
};


struct DX11Materials : IDX11MaterialsSupervisor
{
	IO::IInstallation& installation;
	stringmap<MaterialId> nameToMaterialId;
	std::vector<MaterialDef> materialDefs;
	stringmap<int> mapMaterialNameToIndex;
	std::unordered_map<TxTableId, AutoFree<IDX11BitmapArray>> mapTextureTableIdToTextureArray;

	ID3D11Device& device;
	ID3D11DeviceContext& dc;

	AutoFree<IDDSLoaderSupervisor> ddLoader;

	DX11Materials(IO::IInstallation& _installation, ID3D11Device& _device, ID3D11DeviceContext& _dc): device(_device), dc(_dc),
		installation(_installation)
	{
		ddLoader = CreateDDSSystem(installation, 2048);
	}

	virtual ~DX11Materials()
	{
	}

	void Free() override
	{
		delete this;
	}

	cstr GetMaterialTextureName(MaterialId id) const override
	{
		size_t index = (size_t)(id - 1.0f);
		if (index >= materialDefs.size()) return nullptr;
		return materialDefs[index].name.c_str();
	}

	bool IsDefined(MaterialId id) const override
	{
		size_t index = (size_t)(id - 1.0f);
		return index < materialDefs.size();
	}

	void GetMaterialArrayMetrics(MaterialArrayMetrics& metrics) const override
	{
		int sum = 0;
		int maxWidth = 0;
		for (auto& i : mapTextureTableIdToTextureArray)
		{
			sum += (int) i.second->TextureCount();
			maxWidth = max(maxWidth, i.first.span);
		}

		metrics.NumberOfElements = sum;
		metrics.Width = maxWidth;
	}

	TextureSliceId GetMaterialColourTextureIndex(MaterialId id) const override
	{
		if (!IsDefined(id))
		{
			Throw(0, "GetMaterialColourTextureIndex: Undefined material id %d", id.ToInt());
		}

		size_t index = (size_t)(id - 1.0f);
		auto& def = materialDefs[index];
		if (def.colourSlot.textures == nullptr)
		{
			Throw(0, "No colour texture array for material id %d", id.ToInt());
		}
		return TextureSliceId{ (int) def.colourSlot.index };
	}

	TextureSliceId GetMaterialNormalTextureIndex(MaterialId id) const override
	{
		if (!IsDefined(id))
		{
			Throw(0, "GetMaterialNormalTextureIndex: Undefined material id %d", id.ToInt());
		}

		size_t index = (size_t)(id - 1.0f);
		auto& def = materialDefs[index];
		if (def.normalSlot.textures == nullptr)
		{
			Throw(0, "No normal texture array for material id %d", id.ToInt());
		}
		return TextureSliceId{ (int)def.normalSlot.index };
	}

	HString currentSrcPath;

	void AddMaterialFromMaterialDirective(const Rococo::Sex::SEXML::ISEXMLDirective& mat)
	{
		/*
		(Material
			(Name <unique-id>)
			(ColourMap <pingpath>)
			(NormalMap <pingpath>)
			(RoughnessMap <pingpath>)
			(Diffuse 0xRGBA)
			(Emission 0xRGBA)
		)
		*/

		auto& aMatName = mat["Name"];
		cstr name = AsString(aMatName).c_str();

		cstr firstDot = ForwardFind('.', Substring::ToSubstring(name));
		if (!firstDot)
		{
			Throw(mat.S(), "Material %s: name must have a period character as in marble.rough", name);
		}
		
		auto& aColourMap = mat["ColourMap"];
		cstr colourMap = AsString(aColourMap).c_str();

		auto& aNormalMap = mat["NormalMap"];
		cstr normalMap = AsString(aNormalMap).c_str();

		auto& aRoughness = mat["RoughnessMap"];
		cstr roughnessMap = AsString(aRoughness).c_str();

		auto& aDiffuse = mat["Diffuse"];
		RGBAb diffuse = AsAtomicRGBA(aDiffuse);

		auto& aEmission = mat["Emission"];
		RGBAb emission = AsAtomicRGBA(aEmission);

		auto i = mapMaterialNameToIndex.insert(name, 0);
		if (!i.second)
		{
			int index = i.first->second - 1;
			if (index < 0 || index >= (int)materialDefs.size())
			{
				Throw(mat.S(), "Duplicate material name '%s'", name);
			}

			const auto& original = materialDefs[index];
			
			// Already exists
			Throw(mat.S(), "Duplicate material name '%s'. Original defined in %s line %d", name, original.srcPath.c_str(), original.srcIndex);
		}

		materialDefs.emplace_back(MaterialDef{ currentSrcPath, mat.S().Start().y + 1, name, colourMap, normalMap, roughnessMap, diffuse, emission});

		i.first->second = (int) materialDefs.size();
	}

	AutoFree<IExpandingBuffer> matBufferFile = CreateExpandingBuffer(32_kilobytes);

	void ClearMaterials() override
	{
		materialDefs.clear();
		mapMaterialNameToIndex.clear();
		mapTextureTableIdToTextureArray.clear();
	}

	using GenericCallbackFunction = Rococo::Function<void(IDDSTextureSupervisor* textureSupervisor)>;
	using ColourCallbackFunction = Rococo::Function<void(const Vec2i& span, const RGBAb* data)>;
	using AlphaCallbackFunction = Rococo::Function<void(const Vec2i& span, const uint8* data)>;

	struct ImageLoader : Imaging::IImageLoadEvents
	{
		HString err;

		AlphaCallbackFunction onAlpha;
		ColourCallbackFunction onRGBAb;

		void OnError(const char* message) override
		{
			err = message;
		}

		void OnRGBAImage(const Vec2i& span, const RGBAb* data) override
		{
			onRGBAb.Invoke(span, data);
		}

		void OnAlphaImage(const Vec2i& span, const uint8* data) override
		{
			onAlpha.Invoke(span, data);
		}
	};

	void DecompressImageFile(const IExpandingBuffer& buffer, cstr pingPath, ColourCallbackFunction onColour, AlphaCallbackFunction onAlpha, GenericCallbackFunction onGeneric)
	{
		ImageLoader loader;
		loader.onRGBAb = onColour;
		loader.onAlpha = onAlpha;

		cstr ext = GetFileExtension(pingPath);

		if (EqI(ext, ".jpg") || EqI(ext, ".jpeg"))
		{
			Imaging::DecompressJPeg(loader, buffer.GetData(), buffer.Length());
			if (loader.err.length() > 0)
			{
				Throw(0, "Bad file %s for %s", loader.err.c_str(), pingPath);
			}
		}
		else if (EqI(ext, ".tif") || EqI(ext, ".tiff"))
		{
			Imaging::DecompressTiff(loader, buffer.GetData(), buffer.Length());
			if (loader.err.length() > 0)
			{
				Throw(0, "Bad file %s for %s", loader.err.c_str(), pingPath);
			}
		}
		else if (EqI(ext, ".dds"))
		{
			DDSContext context { device, dc, D3D11_USAGE_IMMUTABLE,	D3D11_BIND_SHADER_RESOURCE,	0, 0};
			AutoFree<IDDSTextureSupervisor> tx = ddLoader->Load(pingPath, context);

			if (onGeneric.IsBound())
			{
				onGeneric(tx);
			}
		}
		else
		{
			Throw(0, "Bad file extension %s for %s", ext, pingPath);
		}
	}

	void ForEachMaterial(Rococo::Function<void(MaterialId id)> lambda) override
	{
		for (size_t i = 0; i < materialDefs.size(); ++i)
		{
			lambda(MaterialId{ (int) i + 1 });
		}
	}

	void LoadMaterialTextureFile(cstr pingPath) override
	{
		matBufferFile->Resize(0);
		installation.LoadResource(pingPath, *matBufferFile, 1_megabytes);

		if (matBufferFile->Length() == 0)
		{
			Throw(0, "Empty file: %s", pingPath);
		}

		cstr s = (cstr)matBufferFile->GetData();

		currentSrcPath = pingPath;

		OS::ParseSXMLFromString(pingPath, s, [this](const Rococo::Sex::SEXML::ISEXMLDirectiveList& topLevelDirectives) 
			{
				for (size_t index = 0; index < topLevelDirectives.NumberOfDirectives(); ++index)
				{
					auto& dir = topLevelDirectives[index];
					if (Eq(dir.FQName(), "Material"))
					{
						// Add all the material entries to materialDefs and mapMaterialNameToIndex
						this->AddMaterialFromMaterialDirective(dir);
					}
				}
			}
		);
	}

	IDX11BitmapArray* GetTextureTable(Vec2i span, TxTableId::Type type, DXGI_FORMAT format, OUT TxTableId& id)
	{
		if (span.x != span.y)
		{
			Throw(0, "Span.x != Span.y (%d vs %d)", span.x, span.y);
		}

		enum { MAX_TEXTURE_SPAN = 2048 };

		if (span.x > MAX_TEXTURE_SPAN)
		{
			Throw(0, "Span.x (%d) > %d", span.x, MAX_TEXTURE_SPAN);
		}

		id.type = type;
		id.span = span.x;
		id.format = format;
		auto i = mapTextureTableIdToTextureArray.insert(std::make_pair(id, AutoFree<IDX11BitmapArray>(nullptr)));
		if (i.second)
		{
			// Fresh insert
			char arrayName[128];
			SafeFormat(arrayName, "Material textures type %d %dx%d format %d", (int)type, span.x, span.y, (int)format);
			i.first->second = CreateDX11BitmapArray(device, dc, true, arrayName);
			i.first->second->ResetWidth(span.x, span.y);
		}

		return i.first->second;
	}

	FORCE_NOT_INLINE void ReserveTextureBuffer(MaterialDef& def, TxTableId::Type type, Vec2i span, DXGI_FORMAT format)
	{
		TxTableId id;
		IDX11BitmapArray* textures = GetTextureTable(span, type, format, OUT id);
		textures->AddTexture();

		MaterialTextureSlot& mts = def.GetSlot(type);
		mts.tableId = id;
		mts.index = textures->TextureCount() - 1;
		mts.textures = textures;
	}

	FORCE_NOT_INLINE void CommitTextureBuffer(MaterialDef& def, TxTableId::Type type, Vec2i span, DXGI_FORMAT format, const void* data)
	{
		TxTableId id;
		IDX11BitmapArray* textures = GetTextureTable(span, type, format, OUT id);

		MaterialTextureSlot& mts = def.GetSlot(type);

		// Commit
		switch (format)
		{
		case DXGI_FORMAT_R8G8B8A8_UNORM:
			textures->WriteSubImage(mts.index, (const RGBAb*)data, GuiRect{ 0,0,span.x, span.y });
			break;
		case DXGI_FORMAT_A8_UNORM:
			textures->WriteSubImage(mts.index, (const uint8*)data, span);
			break;
		default:
			Throw(0, "Bad DXGI format: %d", format);
		}
	}

	// Reads span and format from a loaded DDS texture without QueryInterface, so there is no reference to leak
	static Vec2i GetDDSSpanAndFormat(IDDSTextureSupervisor* tx, cstr pingPath, OUT DXGI_FORMAT& format)
	{
		ID3D11Resource& resource = tx->SysTexture().Resource();

		D3D11_RESOURCE_DIMENSION dimension = D3D11_RESOURCE_DIMENSION_UNKNOWN;
		resource.GetType(&dimension);
		if (dimension != D3D11_RESOURCE_DIMENSION_TEXTURE2D)
		{
			Throw(0, "%s: expecting a 2D texture, but the resource dimension was %d", pingPath, (int)dimension);
		}

		D3D11_TEXTURE2D_DESC desc;
		static_cast<ID3D11Texture2D&>(resource).GetDesc(&desc);

		format = desc.Format;
		return Vec2i{ (int32)desc.Width, (int32)desc.Height };
	}

	FORCE_NOT_INLINE void CommitTextureBuffer(MaterialDef& def, TxTableId::Type type, Vec2i span, DXGI_FORMAT format, IDDSTextureSupervisor* texture)
	{
		TxTableId id;
		IDX11BitmapArray* textures = GetTextureTable(span, type, format, OUT id);

		MaterialTextureSlot& mts = def.GetSlot(type);

		// Commit
		switch (format)
		{
		case DXGI_FORMAT_BC5_UNORM:
		case DXGI_FORMAT_BC7_UNORM:
		case DXGI_FORMAT_BC7_UNORM_SRGB:
			textures->WriteSubImage(mts.index, span, texture);
			break;
		default:
			Throw(0, "Bad DXGI format: %d", format);
		}
	}

	void ReserveTexture(MaterialDef& def, cstr pingPath, TxTableId::Type type)
	{
		if (!*pingPath)
		{
			return;
		}

		installation.LoadResource(pingPath, *matBufferFile, 32_megabytes);

		DecompressImageFile(*matBufferFile, pingPath,
			[this, &def, type](const Vec2i& span, const RGBAb* data)
			{
				UNUSED(data);
				this->ReserveTextureBuffer(def, type, span, DXGI_FORMAT_R8G8B8A8_UNORM);
			},

			[this, &def, type](const Vec2i& span, const uint8* data)
			{
				UNUSED(data);
				this->ReserveTextureBuffer(def, type, span, DXGI_FORMAT_A8_UNORM);
			},

			[this, &def, type, pingPath](IDDSTextureSupervisor* tx)
			{
				DXGI_FORMAT format;
				Vec2i span = GetDDSSpanAndFormat(tx, pingPath, OUT format);
				this->ReserveTextureBuffer(def, type, span, format);
			}
		);
	}

	FORCE_NOT_INLINE void ReserveMaterial(MaterialDef& def)
	{
		cstr colourPingPath = def.colourMap.c_str();
		cstr normalPingPath = def.normalMap.c_str();
		cstr roughnessPath = def.roughnessMap.c_str();
		UNUSED(roughnessPath);

		ReserveTexture(def, colourPingPath, TxTableId::Type::Colour);
		ReserveTexture(def, normalPingPath, TxTableId::Type::Normal);
	}

	void CommitTexture(MaterialDef& def, cstr pingPath, TxTableId::Type type)
	{
		if (!*pingPath)
		{
			return;
		}

		installation.LoadResource(pingPath, *matBufferFile, 32_megabytes);
		DecompressImageFile(*matBufferFile, pingPath,
			[this, &def, type](const Vec2i& span, const RGBAb* data)
			{
				this->CommitTextureBuffer(def, type, span, DXGI_FORMAT_R8G8B8A8_UNORM, data);
			},

			[this, &def, type](const Vec2i& span, const uint8* data)
			{
				this->CommitTextureBuffer(def, type, span, DXGI_FORMAT_A8_UNORM, data);
			},

			[this, &def, type, pingPath](IDDSTextureSupervisor* tx)
			{
				DXGI_FORMAT format;
				Vec2i span = GetDDSSpanAndFormat(tx, pingPath, OUT format);
				this->CommitTextureBuffer(def, type, span, format, tx);
			}
		);
	}

	void CommitMaterial(MaterialDef& def)
	{
		cstr colourPingPath = def.colourMap.c_str();
		cstr normalPingPath = def.normalMap.c_str();
		cstr roughnessPath = def.roughnessMap.c_str();
		UNUSED(roughnessPath);

		CommitTexture(def, colourPingPath, TxTableId::Type::Colour);
		CommitTexture(def, normalPingPath, TxTableId::Type::Normal);
	}

	void CommitMaterials() override
	{
		for (auto& def : materialDefs)
		{
			try
			{
				ReserveMaterial(def);
			}
			catch (IException& ex)
			{
				Throw(ex.ErrorCode(), "Error with material %s defined in %s line %d: %s", def.name.c_str(), def.srcPath.c_str(), def.srcIndex, ex.Message());
			}
		}

		for (auto& def : materialDefs)
		{
			try
			{
				CommitMaterial(def);
			}
			catch (IException& ex)
			{
				Throw(ex.ErrorCode(), "Error with material %s defined in %s line %d: %s", def.name.c_str(), def.srcPath.c_str(), def.srcIndex, ex.Message());
			}
		}

		for (auto& i : mapTextureTableIdToTextureArray)
		{
			IDX11BitmapArray* textures = i.second;
			textures->GenMipMaps();
		}
	}

	MaterialId GetMaterialId(cstr name) const
	{
		if (name[0] == '#')
		{
			// Macro, so expand
			U8FilePath expandedPath;
			if (installation.TryExpandMacro(name, expandedPath))
			{
				return GetMaterialId(expandedPath);
			}
			else
			{
				return MaterialId(-1);
			}
		}

		auto i = mapMaterialNameToIndex.find(name);
		return i != mapMaterialNameToIndex.end() ? MaterialId(i->second) : MaterialId(-1);
	}

	IDX11BitmapArray& GetTextureColourArrayForMaterial(MaterialId id) override
	{
		size_t index = (size_t)(id - 1.0f);
		if (index >= materialDefs.size())
		{
			Throw(0, "Bad material index");
		}

		return *materialDefs[index].colourSlot.textures;
	}

	IDX11BitmapArray& GetTextureNormalArrayForMaterial(MaterialId id) override
	{
		size_t index = (size_t)(id - 1.0f);
		if (index >= materialDefs.size())
		{
			Throw(0, "Bad material index");
		}

		return *materialDefs[index].normalSlot.textures;
	}

	void ShowVenue(IMathsVisitor& visitor)
	{
		int index = 0;
		for (auto& m : this->materialDefs)
		{
			index++;

			char id[64];
			SafeFormat(id, "MatId %u", index);
			visitor.ShowSelectableString("overlay.select.material", id, "  %s", m.name.c_str());
		}
	}
};

namespace Rococo::DX11
{
	IDX11MaterialsSupervisor* CreateMaterials(IO::IInstallation& installation, ID3D11Device& device, ID3D11DeviceContext& dc)
	{
		return new DX11Materials(installation, device, dc);
	}
}