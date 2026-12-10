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
	enum class Type : int32 { Colour, Normal, Orm } type;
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

	// The ORM map: R = ambient occlusion, G = roughness, B = metallic, all linear (glTF packing). Either the (OrmMap <pingpath>) of the material,
	// or, when the material has no OrmMap, the colour map's ping path with _orm before its extension, used only if that file exists. Empty for none
	HString ormMap;

	// True if ormMap was derived from the colour map rather than given by (OrmMap ...), so that a missing file means no ORM map, not an error
	bool isOrmMapOptional;

	MaterialTextureSlot ormSlot;

	MaterialTextureSlot& GetSlot(TxTableId::Type type)
	{
		switch (type)
		{
		case TxTableId::Type::Colour:
			return colourSlot;
		case TxTableId::Type::Normal:
			return normalSlot;
		case TxTableId::Type::Orm:
			return ormSlot;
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

	// The texture array that holds the ORM maps of the materials, null if no material has one. See BuildOrmLookup
	IDX11BitmapArray* ormArray = nullptr;

	// The lookup from colour slice to ORM slice + 1 (0 for a material without an ORM map), and its view, which the pixel shaders read as tx_materialOrmSlots
	AutoRelease<ID3D11Buffer> ormLookupBuffer;
	AutoRelease<ID3D11ShaderResourceView> ormLookupView;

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
			if (i.first.type == TxTableId::Type::Orm)
			{
				// The metrics are those of the colour and normal arrays, as they were before ORM maps
				continue;
			}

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
			(OrmMap <pingpath>) - optional. Without it, the colour map's ping path with _orm before the extension is used if that file exists. (OrmMap "") means none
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

		auto& def = materialDefs.emplace_back(MaterialDef{ currentSrcPath, mat.S().Start().y + 1, name, colourMap, normalMap, roughnessMap, diffuse, emission});

		const ISEXMLAttribute* aOrmMap = mat.FindAttributeByName("OrmMap");
		if (aOrmMap)
		{
			def.ormMap = AsString(aOrmMap->Value()).c_str();
			def.isOrmMapOptional = false;
		}
		else
		{
			MakeOrmPathFromColourPath(colourMap, def.ormMap);
			def.isOrmMapOptional = true;
		}

		i.first->second = (int) materialDefs.size();
	}

	// "!a/b/stone1.dds" gives "!a/b/stone1_orm.dds", as the normal map of a cooked texture is stone1_n.dds. An empty colour path gives an empty ORM path
	static void MakeOrmPathFromColourPath(cstr colourPath, OUT HString& ormPath)
	{
		ormPath = "";

		if (colourPath == nullptr || *colourPath == 0)
		{
			return;
		}

		cstr ext = GetFileExtension(colourPath);
		size_t stemLength = (ext && *ext) ? (size_t)(ext - colourPath) : strlen(colourPath);

		U8FilePath path;
		if (stemLength + 4 /* _orm */ + strlen(ext ? ext : "") >= sizeof(path.buf))
		{
			Throw(0, "%s: colour map path too long to derive an ORM map path: %s", __ROCOCO_FUNCTION__, colourPath);
		}

		Format(path, "%.*s_orm%s", (int)stemLength, colourPath, ext ? ext : "");
		ormPath = path.buf;
	}

	AutoFree<IExpandingBuffer> matBufferFile = CreateExpandingBuffer(32_kilobytes);

	void ClearMaterials() override
	{
		ormLookupView = nullptr;
		ormLookupBuffer = nullptr;
		ormArray = nullptr;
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

	// Returns false, reserving nothing, if [isOptional] and the file does not exist
	bool ReserveTexture(MaterialDef& def, cstr pingPath, TxTableId::Type type, bool isOptional = false)
	{
		if (!*pingPath)
		{
			return false;
		}

		if (isOptional)
		{
			if (!installation.TryLoadResource(pingPath, *matBufferFile, 32_megabytes))
			{
				return false;
			}
		}
		else
		{
			installation.LoadResource(pingPath, *matBufferFile, 32_megabytes);
		}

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

		return true;
	}

	static bool IsSRGB(DXGI_FORMAT format)
	{
		switch (format)
		{
		case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
		case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
		case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB:
		case DXGI_FORMAT_BC1_UNORM_SRGB:
		case DXGI_FORMAT_BC2_UNORM_SRGB:
		case DXGI_FORMAT_BC3_UNORM_SRGB:
		case DXGI_FORMAT_BC7_UNORM_SRGB:
			return true;
		default:
			return false;
		}
	}

	// A missing derived ORM map is not an error. A malformed one is: it must be linear and match the span of its colour map, so that one uv addresses both.
	// The DX11 renderer is the interactive renderer (headless runs use the null renderer, which loads no textures), so these errors throw
	void ValidateOrm(const MaterialDef& def) const
	{
		const MaterialTextureSlot& orm = def.ormSlot;
		if (orm.textures == nullptr)
		{
			return;
		}

		if (IsSRGB(orm.tableId.format))
		{
			Throw(0, "ORM map %s has the sRGB format %d. ORM maps are linear data: cook them as data maps (BC7_UNORM, no -srgb)", def.ormMap.c_str(), (int)orm.tableId.format);
		}

		const MaterialTextureSlot& colour = def.colourSlot;
		if (colour.textures == nullptr)
		{
			Throw(0, "ORM map %s has no colour map. The ORM map is found through the colour slice of the material", def.ormMap.c_str());
		}

		if (colour.tableId.span != orm.tableId.span)
		{
			Throw(0, "ORM map %s is %d x %d but its colour map %s is %d x %d. They must have the same span", def.ormMap.c_str(), orm.tableId.span, orm.tableId.span, def.colourMap.c_str(), colour.tableId.span, colour.tableId.span);
		}
	}

	FORCE_NOT_INLINE void ReserveMaterial(MaterialDef& def)
	{
		cstr colourPingPath = def.colourMap.c_str();
		cstr normalPingPath = def.normalMap.c_str();
		cstr roughnessPath = def.roughnessMap.c_str();
		UNUSED(roughnessPath);

		ReserveTexture(def, colourPingPath, TxTableId::Type::Colour);
		ReserveTexture(def, normalPingPath, TxTableId::Type::Normal);

		if (!ReserveTexture(def, def.ormMap.c_str(), TxTableId::Type::Orm, def.isOrmMapOptional))
		{
			// No derived _orm file beside the colour map, which is the usual case, so the material has no ORM map
			def.ormMap = "";
		}

		ValidateOrm(def);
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
		CommitTexture(def, def.ormMap.c_str(), TxTableId::Type::Orm);
	}

	// Finds the one ORM array, which every ORM map must share, and builds the lookup from the colour slices of the bound colour array (that of material 1,
	// see AssignMaterialsToPS) to ORM slice + 1. With no ORM maps nothing is created and the views stay null: the shaders then read slot 0, no ORM map
	void BuildOrmLookup()
	{
		ormLookupView = nullptr;
		ormLookupBuffer = nullptr;
		ormArray = nullptr;

		const MaterialDef* firstOrm = nullptr;
		for (auto& def : materialDefs)
		{
			if (def.ormSlot.textures == nullptr)
			{
				continue;
			}

			if (firstOrm == nullptr)
			{
				firstOrm = &def;
				ormArray = def.ormSlot.textures;
			}
			else if (def.ormSlot.textures != ormArray)
			{
				Throw(0, "ORM map %s (material %s, %d x %d, format %d) differs in span or format from ORM map %s (material %s, %d x %d, format %d). All ORM maps must share one span and format",
					def.ormMap.c_str(), def.name.c_str(), def.ormSlot.tableId.span, def.ormSlot.tableId.span, (int)def.ormSlot.tableId.format,
					firstOrm->ormMap.c_str(), firstOrm->name.c_str(), firstOrm->ormSlot.tableId.span, firstOrm->ormSlot.tableId.span, (int)firstOrm->ormSlot.tableId.format);
			}
		}

		if (ormArray == nullptr || materialDefs.empty())
		{
			return;
		}

		IDX11BitmapArray* boundColours = materialDefs[0].colourSlot.textures;
		if (boundColours == nullptr || boundColours->TextureCount() == 0)
		{
			return;
		}

		size_t nSlices = boundColours->TextureCount();
		std::vector<float> slots(nSlices, 0.0f);

		for (auto& def : materialDefs)
		{
			// A material whose colour map is in another array is not addressed by the colour slices of the bound array, so it has no entry
			if (def.ormSlot.textures != nullptr && def.colourSlot.textures == boundColours && def.colourSlot.index < nSlices)
			{
				slots[def.colourSlot.index] = (float)(def.ormSlot.index + 1);
			}
		}

		D3D11_BUFFER_DESC desc{};
		desc.ByteWidth = (UINT)(sizeof(float) * nSlices);
		desc.Usage = D3D11_USAGE_IMMUTABLE;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

		D3D11_SUBRESOURCE_DATA initial{};
		initial.pSysMem = slots.data();

		VALIDATEDX11(device.CreateBuffer(&desc, &initial, &ormLookupBuffer));

		D3D11_SHADER_RESOURCE_VIEW_DESC viewDesc{};
		viewDesc.Format = DXGI_FORMAT_R32_FLOAT;
		viewDesc.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
		viewDesc.Buffer.FirstElement = 0;
		viewDesc.Buffer.NumElements = (UINT)nSlices;

		VALIDATEDX11(device.CreateShaderResourceView(ormLookupBuffer, &viewDesc, &ormLookupView));
	}

	ID3D11ShaderResourceView* OrmArrayView() override
	{
		return ormArray ? ormArray->View() : nullptr;
	}

	ID3D11ShaderResourceView* OrmLookupView() override
	{
		return ormLookupView.IsNull() ? nullptr : &*ormLookupView;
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

		BuildOrmLookup();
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