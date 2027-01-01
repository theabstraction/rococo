// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The Cloth mode of the animatrix: a scene of its own, apart from the track and the Weapons mode. A gallows without a rope, a pole stood on a cross of timbers and a beam from near its top,
// with a square of cloth anchored along the top of the beam, blown by a gusting wind; beside it, at a toggle, the doll of the config in her bind pose, and at another a T-shirt tailored to her.
// The physics of both cloths is IClothPhysics of rococo.tailor, over the stateless cloth functions of Maths::Physics: Verlet particles held by links, the air on each triangle, and capsules
// that the cloth wraps round and rests on; the shirt also keeps off her body mesh, a LOD of it in the world, through IClothPhysics::SetColliderMesh. The shirt is drafted by ITailor from her body capsules, the (BodyCapsule ...) of the doll file, seen through ITailoringBody, and cut and sewn by
// MPlat's IClothTesselator. Each cloth's mesh is made once, front and back faces, and its positions and normals rewritten each frame through IMeshes::UpdateDynamicPositionsAndNormals.
// The wireframe toggle draws the cloths only as a thin ribbon along each edge of their triangles, both faces, in place of their solid meshes; everything else stays solid
#include "animatrix.h"
#include "animatrix.impl.h"
#include <rococo.apparel.rendering.h>
#include <rococo.apparel.materials.h>
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <3D/rococo.material-builder.h>
#include <rococo.strings.h>
#include <rococo.time.h>
#include <rococo.tailor.h>
#include <rococo.dolls.skinning.h>
#include <components/rococo.ecs.h>
#include <components/rococo.components.body.h>
#include <components/rococo.components.skeleton.h>
#include <vector>
#include <unordered_set>
#include <unordered_map>
#include <math.h>

using namespace Rococo;
using namespace Rococo::Strings;
using namespace Rococo::Graphics;
using namespace Rococo::Components;
using namespace Rococo::Animatrix;
using namespace Rococo::Maths::Physics;
using namespace Rococo::Tailor;
using namespace Rococo::Dolls;

namespace
{
	cstr const FLOOR_MESH = "animatrix.cloth.floor";
	cstr const GALLOWS_MESH = "animatrix.cloth.gallows";
	cstr const CLOTH_MESH = "animatrix.cloth.cloth";
	cstr const CLOTH_WIRE_MESH = "animatrix.cloth.cloth.wire";
	cstr const SHIRT_WIRE_MESH = "animatrix.cloth.shirt.wire";
	cstr const SHIRT_LINK_MESH = "animatrix.cloth.shirt.skinlinks";
	cstr const CLOTH_MATERIAL_FILE = "!textures/hv/materials/hi-rez/fabric.sexml"; // In assets-cooked, which -assets: stands in for
	cstr const CLOTH_MATERIAL_NAME = "fabric.wool";
	cstr const WEAVE_PIXEL_SHADER = "!shaders/compiled/g.weave.ps"; // gbuffer/g.weave.ps.hlsl: the procedural plain weave, no fabric texture

	// True if the weave shader is compiled and can be loaded. If it is not, the shirt keeps the fabric.wool material
	bool IsWeaveShaderAvailable(Platform& platform)
	{
		try
		{
			platform.graphics.renderer.Shaders().CreatePixelShader(WEAVE_PIXEL_SHADER);
			return true;
		}
		catch (IException&)
		{
			return false;
		}
	}

	// The gallows, world space, z up. The beam runs along y, the cloth hangs from it across x
	constexpr float POLE_Y = -0.95f;
	constexpr float POLE_RADIUS = 0.055f;
	constexpr float POLE_HEIGHT = 2.6f;
	constexpr float BEAM_Z = 2.45f;
	constexpr float BEAM_RADIUS = 0.04f;
	constexpr float BEAM_END_Y = 0.95f;
	constexpr float BRACE_RADIUS = 0.03f;
	constexpr float FOOT_RADIUS = 0.045f;
	constexpr float FOOT_LENGTH = 0.55f;
	constexpr float FLOOR_SIZE = 6.0f;

	// The cloth: a square of COLUMNS x ROWS particles, CLOTH_SIZE on a side, its first row anchored along the top of the beam, a little over to -x, so it lies over the beam and hangs down its +x side
	constexpr int32 COLUMNS = 25;
	constexpr int32 ROWS = 25;
	constexpr int32 PARTICLES = COLUMNS * ROWS;
	constexpr float CLOTH_SIZE = 1.2f;
	constexpr float CLOTH_Y0 = -0.4f;          // The end of the anchored edge nearer the pole, clear of the brace
	constexpr float PARTICLE_RADIUS = 0.012f;  // The thickness the beam and the floor keep the cloth off by
	constexpr float ANCHOR_DEGREES = 100.0f;   // Where round the beam the anchored row is, from +x towards +z
	constexpr float FACE_OFFSET = 0.0008f;     // Metres each face is lifted along its own normal, so front and back never fight for the same depth

	// The doll stands beside the gallows, past the end of the beam, facing +x, the way the camera starts
	const Vec3 DOLL_POSITION{ 0.15f, 1.85f, 0.0f };
	constexpr float SHIRT_PARTICLE_RADIUS = 0.008f;

	// The wireframe: a ribbon of this width along each edge, lifted off the cloth so it is seen from both sides
	constexpr float WIRE_HALF_WIDTH = 0.0016f;
	constexpr float WIRE_OFFSET = 0.0015f;
	const RGBAb WIRE_COLOUR(255, 214, 120, 255);

	const Vec3 CAMERA_TARGET{ 0.0f, 0.0f, 1.65f };
	const Vec3 CAMERA_TARGET_WITH_DOLL{ 0.1f, 0.85f, 1.45f };
	constexpr float CAMERA_DISTANCE = 4.2f;
	constexpr float CAMERA_DISTANCE_WITH_DOLL = 4.6f;
	constexpr float FREE_LOOK_DEGREES_PER_PIXEL = 0.12f;
	constexpr float FREE_CAMERA_WHEEL_METRES = 0.5f;        // The wheel moves the camera this far along its view for each click
	constexpr float FREE_CAMERA_PITCH_LIMIT_DEGREES = 89.0f; // The camera looks up or down to within a degree of straight up or down

	const RGBAb FLOOR_LIGHT(150, 145, 135, 255);
	const RGBAb FLOOR_DARK(105, 100, 95, 255);
	const RGBAb WOOD_COLOUR(110, 74, 42, 255);
	const RGBAb DARK_WOOD_COLOUR(80, 52, 30, 255);
	const RGBAb CANVAS_COLOUR(196, 172, 128, 255);

	void AddFloorQuad(IMeshBuilder& mb, float x0, float y0, float x1, float y1, RGBAb colour)
	{
		auto vertex = [colour](float x, float y, float u, float v)
		{
			ObjectVertex ov;
			ov.position = Vec3{ x, y, 0 };
			ov.normal = Vec3{ 0, 0, 1 };
			ov.uv = Vec2{ u, v };
			ov.material = MaterialVertexData::Untextured(colour, 0.1f);
			return ov;
		};

		auto a = vertex(x0, y0, 0, 0);
		auto b = vertex(x1, y0, 1, 0);
		auto c = vertex(x1, y1, 1, 1);
		auto d = vertex(x0, y1, 0, 1);

		// Rococo winds triangles so that Cross(b - a, c - a) points against the normal
		mb.AddTriangle(a, c, b);
		mb.AddTriangle(a, d, c);
	}

	// A cloth drawn from its IClothPhysics: a mesh of front and back faces with UVs of its own at each corner, and its wireframe, a ribbon along each edge, both faces

	// The renderer material of a garment material. One that keeps its textures takes the texture ids of the fabric in texturedBase
	MaterialVertexData ToRendererMaterial(const Apparel::GarmentMaterial& g, const MaterialVertexData& texturedBase)
	{
		MaterialVertexData m = texturedBase;
		m.colour = g.colour;
		m.gloss = g.gloss;
		if (!g.keepsTextures)
		{
			m.txColourId = TextureSliceId(-1);
			m.txNormalId = TextureSliceId(-1);
		}
		return m;
	}

	struct ClothDrawing
	{
		cstr meshName = "";
		cstr wireName = "";
		std::vector<int32> corners;      // Particles, three a triangle, the front faces' corners then the back faces'
		std::vector<Vec2> uvs;           // Of the corners
		std::vector<Vec3> positions;     // Of the corners, as drawn
		std::vector<Vec3> normals;
		std::vector<int32> edges;        // Pairs of particles, each edge of the triangles once
		std::vector<Vec3> wirePositions; // Twelve a edge: the front ribbon's two triangles, then the back's
		std::vector<Vec3> wireNormals;
		ID_SYS_MESH meshId;
		ID_SYS_MESH wireId;
		bool hasMesh = false;
		bool hasWire = false;
		ROID solidId;
		ROID wireBodyId;

		// The front of a triangle (a, b, c) of the physics, whose normal is Cross(b - a, c - a), is (a, c, b) in Rococo's winding, its back (a, b, c). uvOf gives the UV of each of its corners
		template<class UV_OF> void Prepare(const IClothPhysics& physics, UV_OF uvOf)
		{
			int32 nTriangles = physics.TriangleCount();
			auto* triangles = physics.Triangles();
			corners.resize(6 * (size_t)nTriangles);
			uvs.resize(6 * (size_t)nTriangles);
			std::unordered_set<uint64> seen;
			edges.clear();
			for (int32 t = 0; t < nTriangles; t++)
			{
				auto& tri = triangles[t];
				const int32 front[3] = { tri.a, tri.c, tri.b };
				const int32 frontCorner[3] = { 0, 2, 1 };
				const int32 back[3] = { tri.a, tri.b, tri.c };
				for (int32 k = 0; k < 3; k++)
				{
					corners[3 * t + k] = front[k];
					uvs[3 * t + k] = uvOf(t, frontCorner[k]);
					corners[3 * (nTriangles + t) + k] = back[k];
					uvs[3 * (nTriangles + t) + k] = uvOf(t, k);
				}

				for (int32 k = 0; k < 3; k++)
				{
					int32 u = back[k];
					int32 v = back[(k + 1) % 3];
					uint64 key = u < v ? (((uint64)(uint32)u << 32) | (uint32)v) : (((uint64)(uint32)v << 32) | (uint32)u);
					if (seen.insert(key).second)
					{
						edges.push_back(u);
						edges.push_back(v);
					}
				}
			}
			positions.resize(corners.size());
			normals.resize(corners.size());
			size_t nEdges = edges.size() / 2;
			wirePositions.resize(12 * nEdges);
			wireNormals.resize(12 * nEdges);
		}

		void WriteSolid(const IClothPhysics& physics)
		{
			auto* p = physics.Particles();
			auto* n = physics.Normals();
			size_t half = corners.size() / 2;
			for (size_t i = 0; i < corners.size(); i++)
			{
				int32 c = corners[i];
				bool isFront = i < half;
				Vec3 normal = isFront ? n[c] : -n[c];
				positions[i] = p[c].position + normal * FACE_OFFSET;
				normals[i] = normal;
			}
		}

		// A ribbon along each edge, in the plane of the cloth there, its front lifted along the mean normal and its back below. Rococo winds a triangle so Cross(b - a, c - a) is against its normal
		void WriteWire(const IClothPhysics& physics)
		{
			auto* p = physics.Particles();
			auto* n = physics.Normals();
			size_t nEdges = edges.size() / 2;
			for (size_t e = 0; e < nEdges; e++)
			{
				int32 u = edges[2 * e];
				int32 v = edges[2 * e + 1];
				Vec3 pu = p[u].position;
				Vec3 pv = p[v].position;
				Vec3 normal = NormalizeOr(n[u] + n[v], Vec3{ 0, 0, 1 });
				Vec3 side = NormalizeOr(Cross(pv - pu, normal), Vec3{ 0, 0, 1 }) * WIRE_HALF_WIDTH;

				Vec3* out = &wirePositions[12 * e];
				Vec3* outNormals = &wireNormals[12 * e];
				for (int32 face = 0; face < 2; face++)
				{
					Vec3 lift = normal * (face == 0 ? WIRE_OFFSET : -WIRE_OFFSET);
					Vec3 a = pu - side + lift;
					Vec3 b = pu + side + lift;
					Vec3 c = pv + side + lift;
					Vec3 d = pv - side + lift;
					Vec3 facing = face == 0 ? normal : -normal;
					const Vec3 front[6] = { a, c, b, a, d, c };
					const Vec3 back[6] = { a, b, c, a, c, d };
					for (int32 k = 0; k < 6; k++)
					{
						out[6 * face + k] = face == 0 ? front[k] : back[k];
						outNormals[6 * face + k] = facing;
					}
				}
			}
		}

		void Build(Platform& platform, const IClothPhysics& physics, const MaterialVertexData& material)
		{
			WriteSolid(physics);
			WriteWire(physics);
			auto& mb = platform.graphics.meshes;

			mb.Begin(to_fstring(meshName));
			for (size_t i = 0; i + 2 < positions.size(); i += 3)
			{
				ObjectVertex v[3];
				for (int32 k = 0; k < 3; k++)
				{
					v[k].position = positions[i + k];
					v[k].normal = normals[i + k];
					v[k].uv = uvs[i + k];
					v[k].material = material;
				}
				mb.AddTriangle(v[0], v[1], v[2]);
			}
			mb.End(true, false);
			mb.SetShadowCasting(to_fstring(meshName), true);
			AABB bounds;
			hasMesh = mb.TryGetByName(meshName, meshId, bounds);

			auto wireMaterial = MaterialVertexData::Untextured(WIRE_COLOUR, 0.0f);
			mb.Begin(to_fstring(wireName));
			for (size_t i = 0; i + 2 < wirePositions.size(); i += 3)
			{
				ObjectVertex v[3];
				for (int32 k = 0; k < 3; k++)
				{
					v[k].position = wirePositions[i + k];
					v[k].normal = wireNormals[i + k];
					v[k].uv = Vec2{ 0, 0 };
					v[k].material = wireMaterial;
				}
				mb.AddTriangle(v[0], v[1], v[2]);
			}
			mb.End(true, false);
			mb.SetShadowCasting(to_fstring(wireName), false);
			hasWire = mb.TryGetByName(wireName, wireId, bounds);
		}

		// Only the mesh that shows is rewritten
		void Update(Platform& platform, const IClothPhysics& physics, bool isWireframe)
		{
			auto& meshes = platform.graphics.renderer.Meshes();
			if (isWireframe)
			{
				if (!hasWire) return;
				WriteWire(physics);
				meshes.UpdateDynamicPositionsAndNormals(wireId, wirePositions.data(), wireNormals.data(), (uint32)wirePositions.size());
			}
			else
			{
				if (!hasMesh) return;
				WriteSolid(physics);
				meshes.UpdateDynamicPositionsAndNormals(meshId, positions.data(), normals.data(), (uint32)positions.size());
			}
		}

		int32 DrawnTriangles(bool isWireframe) const
		{
			return isWireframe ? (int32)(wirePositions.size() / 3) : (int32)(corners.size() / 3);
		}
	};

	class ClothStage final : public IClothStage
	{
		Platform& platform;
		StageLighting lighting;
		DollSettings doll;
		Degrees fov{ 45.0f };
		bool isActive = false;

		ROID floorId;
		ROID gallowsId;

		// The material of the cloths, loaded into the material array once
		bool isMaterialTried = false;
		bool isTextured = false;
		MaterialVertexData clothMaterial = MaterialVertexData::Untextured(CANVAS_COLOUR, 0.05f);
		float clothGloss = 0.05f;   // The gloss of the hanging cloth, chosen in the Clothing panel or by (Clothing (ClothGloss ...))
		MaterialVertexData shirtMaterial = ToRendererMaterial(Apparel::ShirtBaseMaterial(false, false), MaterialVertexData());
		ShirtSettings shirtSettings;             // The tailored shirt's fit and sleeve colour
		// The doll dresser of rococo.apparel.rendering makes, simulates and layers the garments, lifts the doll onto her soles and hides the body triangles the garments cover.
		// The stage keeps the debug draws of the garments: the shirt's wireframe, skin links, diagnostic overlay, snapshots and telemetry, and the trousers' skin links
		// The doll dresser component of the body entity of the doll now standing on the stage, which owns the dresser, and the dresser itself, or nullptr while there is no doll.
		// The Ref is kept while the doll stands, so that the component, and its dresser, is freed when the stage releases it after the body entity is deprecated
		Components::Ref<Components::IDollDresserComponent> dresserComponent;
		Apparel::IDollDresser* dresser = nullptr;
		bool dresserBodyGiven = false; // The doll dresser component has been added to the body of the doll now standing on the stage, and given the doll
		Matrix4x4 dollPlacement = Matrix4x4::Identity(); // Where CreateDoll put the doll, before the sole lift
		bool dresserFailed = false; // The last update of the doll dresser failed, and shirtText says why
		bool showTrousers = false;
		AutoFree<ISkinnedTrousersDebug> trousers = CreateSkinnedTrousersDebug("animatrix.cloth");
		AutoFree<IArmourRig> armour;
		AutoFree<IButtonRig> buttons;
		ArmourSettings armourSettings;
		bool showSoles = false;
		ShoeSettings solesSettings;
		TrousersSettings trousersSettings;
		bool showTights = false;
		TightsSettings tightsSettings;
		bool showBodywear = false;
		BodywearSettings bodywearSettings;
		int32 trouserSkinLinkDebug = 0; // ESkinLinkDebug of the trousers' skin link debug draw
		HString materialText;

		// The physics, rococo.tailor's
		AutoFree<IClothPhysicsSupervisor> flag;
		// The doll as tailoring sees her, her body mesh and her live-physics shirt, in the world, owned by the doll dresser and read through the doll dresser's InspectClothShirt for the debug draws
		ClothDrawing flagDrawing;
		ClothDrawing shirtDrawing;
		ParticleCapsule capsules[3];
		int32 capsuleCount = 0;
		GustingWind wind;
		bool isWindOn = true;
		bool isShirtWindOn = false;
		float bendStiffness = 0.35f;
		float damping = 0.3f;
		int32 substepsThisFrame = 0;
		float simulationMs = 0;
		float meshMs = 0;
		float shirtSimulationMs = 0;
		float shirtMeshMs = 0;
		bool isWireframe = false;

		// The doll and her shirt
		bool isDollShown = false;
		bool isShirtOn = false;
		bool hasDoll = false;
		bool hasShirt = false;
		ROID dollBodyId;
		ROID dollAppendageIds[MAX_DOLL_APPENDAGES];
		int32 dollAppendageCount = 0;
		HString dollText;
		HString shirtText;

		// The skin link debug draw of her shirt: the regions of her body triangles and of the shirt's particles, and the links of the last draw
		int32 skinLinkDebug = 0; // ESkinLinkDebug: 0 off, 1 all links, 2 seams and suspect links
		std::vector<Tailor::SkinTransferDebugLink> debugLinks;
		std::vector<Vec3> shirtParticlePositions;
		Components::ROID linkDebugId;
		bool isLinkDebugInScene = false;
		bool isDiagOverlay = false;
		Components::ROID diagOverlayId;
		bool isDiagOverlayInScene = false;
		std::vector<Vec3> shirtPrevPositions;

		// The free camera: where it is, and where it looks, as the yaw of its view anticlockwise from the world's x axis seen from above and the pitch of its view up from level.
		// Nothing it does turns it towards a target. cameraTarget is only where the lights are aimed, the middle of the scene
		Degrees viewYaw{ 0.0f };
		Degrees viewPitch{ 0.0f };
		Vec3 cameraEye{ 0, 0, 0 };
		Vec3 cameraTarget = CAMERA_TARGET;
		bool isViewPlaced = false; // The free camera starts where the old orbit view was, once
	public:
		ClothStage(Platform& _platform) : platform(_platform)
		{
			wind.speed = 3.0f;
			wind.yaw = (0_degrees).ToRadians();
			wind.gustiness = 0.5f;
			flag = CreateClothPhysics();
			flag->SetGPUSolver(platform.graphics.renderer.GPUClothSolver());
			flagDrawing.meshName = CLOTH_MESH;
			flagDrawing.wireName = CLOTH_WIRE_MESH;
			shirtDrawing.wireName = SHIRT_WIRE_MESH;
			ApplySettings();
		}

		~ClothStage()
		{
			// The doll and its doll dresser component go while the platform, and its ECS, are still there
			DestroyEntities();
		}

		void Free() override
		{
			delete this;
		}

		void Build(const AnimatrixConfig& config) override
		{
			lighting = config.lighting;
			fov = config.stage.cameraFov;
			doll = config.doll;
			if (isActive) SetLights();
		}

		// ---- Entities ----

		ROID CreateBody(cstr meshName)
		{
			ROID id = platform.world.ECS.NewROID();
			auto body = API::ForIBodyComponent::Add(id);
			body->SetModelMatrix(Matrix4x4::Identity());
			body->SetScale(Vec3{ 1, 1, 1 });
			body->SetMeshByName(to_fstring(meshName));
			return id;
		}

		void Deprecate(ROID& id)
		{
			if (id && platform.world.ECS.IsActive(id))
			{
				platform.world.ECS.Deprecate(id);
			}
			id = ROID();
		}

		void DestroyDoll()
		{
			Deprecate(dollBodyId);
			for (int32 i = 0; i < dollAppendageCount; i++) Deprecate(dollAppendageIds[i]);
			dollAppendageCount = 0;
			hasDoll = false;
			// The body entity is deprecated, so releasing the Ref frees its doll dresser component now: the dresser puts the body's own mesh back and takes its garment entities away
			ReleaseDresserComponent();
		}

		void DestroyEntities()
		{
			Deprecate(floorId);
			Deprecate(gallowsId);
			Deprecate(flagDrawing.solidId);
			Deprecate(flagDrawing.wireBodyId);
			Deprecate(shirtDrawing.wireBodyId);
			SkinLinks::DestroyMesh(platform, linkDebugId);
			isLinkDebugInScene = false;
			ShirtDiag::DestroyOverlayMesh(platform, diagOverlayId);
			isDiagOverlayInScene = false;
			trousers->Destroy(platform);
			if (armour) armour->Destroy();
			if (buttons) buttons->Destroy();
			ReleaseDollDresser();
			DestroyDoll();
			hasShirt = false;
		}

		// ---- The material ----

		// The wool of the HV materials, from the cooked assets. Without -assets:, or if the file is not there, the cloth is a flat canvas colour
		void EnsureMaterial()
		{
			if (isMaterialTried) return;
			isMaterialTried = true;
			try
			{
				auto& materials = platform.graphics.renderer.Materials();
				MaterialId id = materials.GetMaterialId(CLOTH_MATERIAL_NAME);
				if (!materials.IsDefined(id))
				{
					materials.LoadMaterialTextureFile(CLOTH_MATERIAL_FILE);
					materials.CommitMaterials();
					id = materials.GetMaterialId(CLOTH_MATERIAL_NAME);
				}

				if (materials.IsDefined(id))
				{
					clothMaterial.colour = RGBAb(255, 255, 255, 255); // Alpha 255: all texture
					clothMaterial.txColourId = materials.GetMaterialColourTextureIndex(id);
					clothMaterial.txNormalId = materials.GetMaterialNormalTextureIndex(id);
					clothMaterial.gloss = 0.05f;
					shirtMaterial = clothMaterial;
					isTextured = true;
					materialText = CLOTH_MATERIAL_FILE;
				}
				else
				{
					materialText = "flat: fabric.wool is not in the material file";
				}
			}
			catch (IException& ex)
			{
				char text[256];
				SafeFormat(text, "flat: %s. Start with -assets:<assets-cooked>", ex.Message());
				materialText = text;
			}

			// The shirt is drawn with the procedural weave shader, dyed with its vertex colours, rather than with the fabric.wool texture. The flag keeps the texture
			if (IsWeaveShaderAvailable(platform))
			{
				shirtMaterial = ToRendererMaterial(Apparel::ShirtBaseMaterial(true, false), MaterialVertexData());
			}
		}

		// ---- Meshes ----

		void EmitRod(IRodTesselator& rod, IMeshBuilder& mb, cr_m4x4 frame)
		{
			rod.TransformVertices(frame);
			VertexTriangle t;
			while (rod.PopNextTriangle(t))
			{
				mb.AddTriangleEx(t);
			}
		}

		void SetRodMaterial(IRodTesselator& rod, RGBAb colour, float gloss)
		{
			auto material = MaterialVertexData::Untextured(colour, gloss);
			rod.SetMaterialBottom(material);
			rod.SetMaterialMiddle(material);
			rod.SetMaterialTop(material);
		}

		void AddTube(IRodTesselator& rod, IMeshBuilder& mb, cr_vec3 a, cr_vec3 b, float radius, RGBAb colour, int32 sides)
		{
			Matrix4x4 frame = Matrix4x4::Identity();
			float length = 0;
			if (!Maths::TryGetFrameAlong(a, b, 0.0005f, frame, length)) return;
			rod.Clear();
			rod.UseSmoothNormals();
			rod.SetTubeCaps(true, true);
			SetRodMaterial(rod, colour, 0.15f);
			rod.SetOrigin(Vec3{ 0, 0, 0 });
			rod.AddTube(Metres{ length }, Metres{ radius }, Metres{ radius }, sides);
			EmitRod(rod, mb, frame);
		}

		void AddBall(IRodTesselator& rod, IMeshBuilder& mb, cr_vec3 centre, float radius, RGBAb colour)
		{
			rod.Clear();
			rod.UseSmoothNormals();
			SetRodMaterial(rod, colour, 0.15f);
			rod.SetOrigin(Vec3{ 0, 0, -radius });
			rod.AddSphere(Metres{ radius }, 8, 10);
			EmitRod(rod, mb, Matrix4x4::Translate(centre));
		}

		void BuildFloorMesh()
		{
			auto& mb = platform.graphics.meshes;
			mb.Begin(to_fstring(FLOOR_MESH));
			int32 tiles = 8;
			float tile = FLOOR_SIZE / (float)tiles;
			float x0 = -0.5f * FLOOR_SIZE;
			for (int32 j = 0; j < tiles; j++)
			{
				for (int32 i = 0; i < tiles; i++)
				{
					float x = x0 + i * tile;
					float y = x0 + j * tile;
					AddFloorQuad(mb, x, y, x + tile, y + tile, ((i + j) & 1) ? FLOOR_DARK : FLOOR_LIGHT);
				}
			}
			mb.End(true, false);
			mb.SetShadowCasting(to_fstring(FLOOR_MESH), false);
		}

		// The pole on a cross of feet, the beam from near its top along +y, a brace between them and a knob on the end of the beam. Their capsules are what the cloth collides with
		void BuildGallowsMesh()
		{
			auto& mb = platform.graphics.meshes;
			auto& rod = platform.tesselators.rod;
			mb.Begin(to_fstring(GALLOWS_MESH));

			Vec3 foot{ 0, POLE_Y, 0 };
			Vec3 top{ 0, POLE_Y, POLE_HEIGHT };
			AddTube(rod, mb, foot, top, POLE_RADIUS, WOOD_COLOUR, 16);
			AddTube(rod, mb, foot + Vec3{ -FOOT_LENGTH, 0, FOOT_RADIUS }, foot + Vec3{ FOOT_LENGTH, 0, FOOT_RADIUS }, FOOT_RADIUS, DARK_WOOD_COLOUR, 12);
			AddTube(rod, mb, foot + Vec3{ 0, -FOOT_LENGTH, FOOT_RADIUS }, foot + Vec3{ 0, FOOT_LENGTH, FOOT_RADIUS }, FOOT_RADIUS, DARK_WOOD_COLOUR, 12);

			Vec3 beamStart{ 0, POLE_Y - POLE_RADIUS, BEAM_Z };
			Vec3 beamEnd{ 0, BEAM_END_Y, BEAM_Z };
			AddTube(rod, mb, beamStart, beamEnd, BEAM_RADIUS, WOOD_COLOUR, 20);
			AddBall(rod, mb, beamEnd, BEAM_RADIUS * 1.25f, DARK_WOOD_COLOUR);

			Vec3 braceLow{ 0, POLE_Y, BEAM_Z - 0.45f };
			Vec3 braceHigh{ 0, POLE_Y + 0.45f, BEAM_Z };
			AddTube(rod, mb, braceLow, braceHigh, BRACE_RADIUS, DARK_WOOD_COLOUR, 12);

			rod.Clear();
			mb.End(true, false);
			mb.SetShadowCasting(to_fstring(GALLOWS_MESH), true);

			capsuleCount = 0;
			capsules[capsuleCount++] = ParticleCapsule{ foot, top, POLE_RADIUS };
			capsules[capsuleCount++] = ParticleCapsule{ beamStart, beamEnd, BEAM_RADIUS };
			capsules[capsuleCount++] = ParticleCapsule{ braceLow, braceHigh, BRACE_RADIUS };
		}

		// ---- The physics ----

		void ApplySettings()
		{
			ClothPhysicsSettings s;
			s.particleRadius = PARTICLE_RADIUS;
			s.bendStiffness = bendStiffness;
			s.damping = damping;
			flag->SetSettings(s);

			flag->SetWind(wind, isWindOn);

			// The shirt's physics, through the doll dresser: the bend and damping, and the wind, which blows on the shirt only while both wind toggles are on.
			// While there is no doll, and so no doll dresser, they are kept, and given to the dresser when its component is added to the doll's body
			if (!dresser) return;
			dresser->SetClothStiffnessAndDamping(bendStiffness, damping);
			Vec3 shirtWind{ wind.speed * cosf(wind.yaw.radians), wind.speed * sinf(wind.yaw.radians), 0 };
			dresser->SetWind(shirtWind, isWindOn && isShirtWindOn, wind.gustiness);
		}

		// Lays the cloth over the beam and down its +x side, at rest: the anchored row a little over to -x on the top of the beam, round the beam to its +x side, then straight down
		void HangCloth()
		{
			std::vector<Vec3> positions(PARTICLES);
			std::vector<char> pinned(PARTICLES, 0);
			float spacing = CLOTH_SIZE / (float)(COLUMNS - 1);
			float reach = BEAM_RADIUS + PARTICLE_RADIUS;
			Radians anchor = Degrees{ ANCHOR_DEGREES }.ToRadians();
			float arc = anchor.radians * reach;

			for (int32 row = 0; row < ROWS; row++)
			{
				float s = row * spacing;
				Vec3 at{ 0, 0, 0 };
				if (s <= arc)
				{
					float angle = anchor.radians - s / reach;
					at = Vec3{ reach * cosf(angle), 0, BEAM_Z + reach * sinf(angle) };
				}
				else
				{
					at = Vec3{ reach, 0, BEAM_Z - (s - arc) };
				}

				for (int32 column = 0; column < COLUMNS; column++)
				{
					positions[row * COLUMNS + column] = Vec3{ at.x, CLOTH_Y0 + column * spacing, at.z };
					pinned[row * COLUMNS + column] = row == 0 ? 1 : 0; // The anchored edge
				}
			}

			flag->LoadGrid(positions.data(), reinterpret_cast<const bool*>(pinned.data()), COLUMNS, ROWS);
			flag->SetColliders(capsules, capsuleCount);
		}

		void BuildFlagMesh()
		{
			flagDrawing.Prepare(*flag, [this](int32 t, int32 corner)
			{
				auto& tri = flag->Triangles()[t];
				int32 index = corner == 0 ? tri.a : corner == 1 ? tri.b : tri.c;
				int32 column = index % COLUMNS;
				int32 row = index / COLUMNS;
				return Vec2{ column / (float)(COLUMNS - 1), row / (float)(ROWS - 1) };
			});
			flag->UpdateNormals();
			MaterialVertexData flagMaterial = clothMaterial;
			flagMaterial.gloss = clamp(clothGloss, 0.0f, 1.0f);
			flagDrawing.Build(platform, *flag, flagMaterial);
		}

		// ---- The doll ----

		// Her bodies in her bind pose, and her body capsules in the world, from the (BodyCapsule ...) of the doll file. The bones are the file's: the C++ knows none
		void CreateDoll()
		{
			DestroyDoll();
			if (doll.path.length() == 0)
			{
				dollText = "no doll in the config";
				return;
			}

			auto& dolls = platform.world.dollHouse;
			try
			{
				IdDollModel modelId = dolls.LoadDoll(to_fstring(doll.path));
				Matrix4x4 model = Maths::GetHeadingMatrix(doll.modelForward, Degrees{ 0 }, DOLL_POSITION);

				HString meshName;
				{
					HStringPopulator populator(meshName);
					dolls.AppendDollSkinnedMeshName(populator, modelId, to_fstring(doll.body), 0);
				}
				dollBodyId = CreateBody(meshName);
				auto bodyComponent = API::ForIBodyComponent::Get(dollBodyId);
				if (bodyComponent) bodyComponent->SetModelMatrix(model);
				dolls.BindSkinnedBody(dollBodyId, modelId, to_fstring(doll.body));

				auto skeleton = API::ForISkeletonComponent::Get(dollBodyId);
				auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
				auto* pose = skeleton ? skeleton->DollPose() : nullptr;
				if (!subModel || !pose) Throw(0, "The body %s has no skeleton", doll.body.c_str());
				skeleton->MarkPaletteStale();

				for (int32 i = 0; i < doll.appendageCount && i < MAX_DOLL_APPENDAGES; i++)
				{
					auto subModelName = to_fstring(doll.appendages[i]);
					meshName = "";
					{
						HStringPopulator populator(meshName);
						dolls.AppendDollSkinnedMeshName(populator, modelId, subModelName, 0);
					}
					ROID id = CreateBody(meshName);
					auto appendage = API::ForIBodyComponent::Get(id);
					if (appendage) appendage->SetModelMatrix(model);
					dolls.BindSkinnedBody(id, modelId, subModelName);
					auto appendageSkeleton = API::ForISkeletonComponent::Get(id);
					if (appendageSkeleton) appendageSkeleton->MarkPaletteStale();
					dollAppendageIds[dollAppendageCount++] = id;
				}

				hasDoll = true;

				dollPlacement = model;

				// The capsules are the doll dresser's now, so the rest of dollText is written by GiveDollToDresser, once the doll dresser has them
				dollText = doll.path;
			}
			catch (IException& ex)
			{
				char text[512];
				SafeFormat(text, "doll: %s", ex.Message());
				dollText = text;
				DestroyDoll();
				if (!isHotReloadingDoll) Throw(ex.ErrorCode(), "Cloth stage %s", text);
			}
		}

		// Makes the shirt's wire mesh, the thin ribbons along the edges of the shirt's triangles, from the wire draw of the doll dresser's shirt
		void BuildShirtWireMesh()
		{
			if (!hasShirt) return;
			InspectCloth([&](const Apparel::IClothShirtGeometry& clothShirt)
			{
				auto& mb = platform.graphics.meshes;
				const Vec3* wirePositions = nullptr;
				const Vec3* wireNormals = nullptr;
				int32 wireCount = 0;
				clothShirt.GetWireDraw(wirePositions, wireNormals, wireCount);
				auto wireMaterial = MaterialVertexData::Untextured(WIRE_COLOUR, 0.0f);
				mb.Begin(to_fstring(shirtDrawing.wireName));
				for (int32 i = 0; i + 2 < wireCount; i += 3)
				{
					ObjectVertex v[3];
					for (int32 k = 0; k < 3; k++)
					{
						v[k].position = wirePositions[i + k];
						v[k].normal = wireNormals[i + k];
						v[k].uv = Vec2{ 0, 0 };
						v[k].material = wireMaterial;
					}
					mb.AddTriangle(v[0], v[1], v[2]);
				}
				mb.End(true, false);
				mb.SetShadowCasting(to_fstring(shirtDrawing.wireName), false);
				AABB bounds;
				shirtDrawing.hasWire = mb.TryGetByName(shirtDrawing.wireName, shirtDrawing.wireId, bounds);
				if (shirtDrawing.hasWire)
				{
					if (!shirtDrawing.wireBodyId) shirtDrawing.wireBodyId = CreateBody(SHIRT_WIRE_MESH);
					else if (auto body = API::ForIBodyComponent::Get(shirtDrawing.wireBodyId)) body->SetMeshByName(to_fstring(SHIRT_WIRE_MESH));
				}
			});
		}

		// Only the shirt's wire mesh is rewritten here, while the wireframe shows: the solid shirt is the doll dresser's, which rewrites it itself
		void UpdateShirtDrawing()
		{
			if (!isWireframe || !dresserBodyGiven || !shirtDrawing.hasWire) return;
			dresser->RefreshClothShirtWireDraw();
			InspectCloth([&](const Apparel::IClothShirtGeometry& clothShirt)
			{
				const Vec3* positions = nullptr;
				const Vec3* normals = nullptr;
				int32 count = 0;
				clothShirt.GetWireDraw(positions, normals, count);
				if (count > 0 && positions && normals)
				{
					platform.graphics.renderer.Meshes().UpdateDynamicPositionsAndNormals(shirtDrawing.wireId, positions, normals, (uint32)count);
				}
			});
		}

		// ---- The doll dresser of rococo.apparel.rendering ----

		bool InspectCloth(Rococo::Function<void(const Apparel::IClothShirtGeometry&)> lambda) const
		{
			return dresserBodyGiven && dresser->InspectClothShirt(lambda);
		}

		Apparel::Outfit CurrentOutfit() const
		{
			return MakeDressedOutfit(shirtSettings, trousersSettings, solesSettings, tightsSettings, bodywearSettings, isShirtOn, showTrousers, showSoles, showTights, showBodywear, Apparel::EShirtKind::Cloth);
		}

		// Creates the doll if there is none, and gives it to the doll dresser if it has not been given yet
		void EnsureDollDresser()
		{
			if (!hasDoll) CreateDoll();
			if (hasDoll && !dresserBodyGiven) GiveDollToDresser();
		}

		// Adds the doll dresser component to the body entity of the doll now standing on the stage, after CreateDoll, and gives its dresser the doll, the appendage entities,
		// where CreateDoll put her, and the shirt's physics and wind as they are now.
		// The previous doll's body entity was deprecated by DestroyDoll, and its dresser component released, before the doll was made again
		void GiveDollToDresser()
		{
			if (!hasDoll || !dollBodyId) return;
			dresserComponent = Components::API::ForIDollDresserComponent::Add(dollBodyId);
			if (!dresserComponent)
			{
				Throw(0, "The Cloth stage: the doll dresser component could not be added to the body entity #%llX of the doll. Add it to an active body entity, after the doll dresser component table is linked with LinkDollDresserComponents", (unsigned long long) dollBodyId.Value());
			}
			dresser = &dresserComponent->Dresser();
			trousers->SetDollDresser(dresser);

			Apparel::DollDescription description;
			ToDollDescription(doll, OUT description);
			dresser->SetDollDescription(description);
			dresser->SetAppendages(dollAppendageIds, dollAppendageCount);
			dresser->SetPlacement(dollPlacement);
			dresserBodyGiven = true;
			dresserFailed = false;
			ApplySettings();
			UpdateDresser();
			RebuildArmour();

			InspectCloth([&](const Apparel::IClothShirtGeometry& clothShirt)
			{
				char text[256];
				SafeFormat(text, "%s, %d body capsules%s", doll.path.c_str(), clothShirt.BodyCapsuleCount(), clothShirt.HasMeasurements() ? "" : " (no Torso capsule: no shirt)");
				dollText = text;
			});
		}

		// The doll dresser takes its garments away and puts the body's own mesh back while the body is still there
		void ReleaseDollDresser()
		{
			if (!dresser)
			{
				dresserBodyGiven = false;
				return;
			}
			if (dollBodyId && platform.world.ECS.IsActive(dollBodyId) && dresserBodyGiven)
			{
				Apparel::Outfit none;
				none.shirtKind = Apparel::EShirtKind::Cloth;
				try
				{
					dresser->SetOutfit(none);
					platform.graphics.scene.AdvanceAnimations(Seconds{ 0.0f });
				}
				catch (IException&)
				{
				}
			}
			dresserBodyGiven = false;
		}

		// Forgets the doll dresser component of the doll, after its body entity is deprecated, which frees the component and its dresser
		void ReleaseDresserComponent()
		{
			trousers->SetDollDresser(nullptr);
			dresser = nullptr;
			dresserComponent.Release();
			dresserBodyGiven = false;
		}

		bool IsShirtCreated() const { return dresserBodyGiven && (bool)dresser->ShirtEntityId(); }

		// Puts the shirt on afresh, so it drapes again: the doll dresser makes it again at the next update
		void CreateShirt()
		{
			hasShirt = false;
			Deprecate(shirtDrawing.wireBodyId);
			shirtDrawing.hasWire = false;
			SkinLinks::DestroyMesh(platform, linkDebugId);
			isLinkDebugInScene = false;
			ShirtDiag::DestroyOverlayMesh(platform, diagOverlayId);
			isDiagOverlayInScene = false;
			shirtPrevPositions.clear();
			if (dresserBodyGiven && IsShirtCreated())
			{
				Apparel::Outfit off = CurrentOutfit();
				off.isShirtShown = false;
				try
				{
					dresser->SetOutfit(off);
					platform.graphics.scene.AdvanceAnimations(Seconds{ 0.0f });
				}
				catch (IException&)
				{
				}
			}
			UpdateDresser();
		}

		// Records what the doll dresser's shirt is, as CreateShirt did, or why there is none
		void DescribeShirt()
		{
			hasShirt = IsShirtCreated();
			if (!hasDoll)
			{
				if (isShirtOn) shirtText = "no doll";
				return;
			}
			if (!isShirtOn) return;
			if (dresserFailed) return;
			if (!hasShirt)
			{
				bool hasMeasurements = true;
				bool inspected = InspectCloth([&](const Apparel::IClothShirtGeometry& clothShirt)
				{
					hasMeasurements = clothShirt.HasMeasurements();
				});
				shirtText = inspected && !hasMeasurements ? "her doll file has no Torso capsule to measure" : "no shirt";
				return;
			}

			InspectCloth([&](const Apparel::IClothShirtGeometry& clothShirt)
			{
				int32 nP = clothShirt.ParticleCount();
				auto* pArr = clothShirt.Particles();
				if (shirtPrevPositions.empty())
				{
					shirtPrevPositions.resize((size_t)max(nP, 0));
					for (int32 pi = 0; pi < nP; pi++)
					{
						shirtPrevPositions[(size_t)pi] = pArr[pi].position;
					}
				}

				ClothPhysicsStats shirtStats;
				clothShirt.GetStats(shirtStats);
				char text[256];
				if (shirtStats.meshTriangles > 0)
				{
					SafeFormat(text, "4 panels, %d particles, %d tris, body mesh %d tris (LOD%d)", clothShirt.ParticleCount(), clothShirt.TriangleCount(), shirtStats.meshTriangles, clothShirt.BodyColliderLod());
				}
				else
				{
					SafeFormat(text, "4 panels, %d particles, %d tris, capsules only", clothShirt.ParticleCount(), clothShirt.TriangleCount());
				}
				shirtText = text;
			});
		}

		// Gives the doll dresser the clothing as it is now, and refreshes it by dt seconds: AdvanceAnimations(dt), through the doll house, updates every doll dresser component,
		// which makes the garments that changed, advances the live-physics shirt,
		// layers the shirt with the trousers, lifts the doll onto her soles and hides the body triangles the garments cover.
		// The debug draws are then drawn for the garments as they are now. A doll file with no Torso capsule cannot have a shirt: that failure is recorded, as CreateShirt recorded it
		void UpdateDresser(float dt = 0.0f)
		{
			if (!hasDoll || !dresserBodyGiven) return;
			bool wasShirt = hasShirt;
			bool wasWire = (bool)shirtDrawing.wireBodyId;
			try
			{
				dresser->SetOutfit(CurrentOutfit());
				platform.graphics.scene.AdvanceAnimations(Seconds{ dt });
				dresserFailed = false;
			}
			catch (IException& ex)
			{
				char text[512];
				SafeFormat(text, "shirt: %s", ex.Message());
				shirtText = text;
				dresserFailed = true;
				// The shirt could not be made, as for a doll file with no Torso capsule. The rest of the outfit is still updated, without the shirt
				if (isShirtOn)
				{
					try
					{
						Apparel::Outfit withoutShirt = CurrentOutfit();
						withoutShirt.isShirtShown = false;
						dresser->SetOutfit(withoutShirt);
						platform.graphics.scene.AdvanceAnimations(Seconds{ dt });
					}
					catch (IException&)
					{
					}
				}
			}
			DescribeShirt();

			if (hasShirt)
			{
				// The layering with the trousers can change the shirt's triangles, so the wire mesh is made again, as the solid mesh is by the doll dresser
				if (isWireframe || !shirtDrawing.wireBodyId) BuildShirtWireMesh();
			}
			else if (shirtDrawing.wireBodyId)
			{
				Deprecate(shirtDrawing.wireBodyId);
				shirtDrawing.hasWire = false;
			}

			trousers->Update(platform, dollBodyId);
			if (armour) armour->Update(dollBodyId);
			const Components::ROID previousButtons = buttons ? buttons->EntityId() : Components::ROID();
			RebuildButtons();
			if (buttons) buttons->Update(dollBodyId);
			const Components::ROID currentButtons = buttons ? buttons->EntityId() : Components::ROID();
			if (isActive && previousButtons != currentButtons) RebuildSceneList();
			FollowDollModel(dollBodyId, trousers->LinkDebugEntityId());
			// The shirt's wireframe and debug draws are in world space on identity matrices, as her body was before the lift, so they are raised by the lift
			float lift = dresser->SoleLift();
			LiftWorldEntity(shirtDrawing.wireBodyId, lift);
			LiftWorldEntity(linkDebugId, lift);
			LiftWorldEntity(diagOverlayId, lift);

			if (wasShirt != hasShirt || wasWire != (bool)shirtDrawing.wireBodyId)
			{
				if (isActive) RebuildSceneList();
			}
		}

		bool IsLinkDebugWanted() const
		{
			return skinLinkDebug != 0 && isDollShown && hasDoll && isShirtOn && hasShirt;
		}

		// Works out, for the shirt as it is now, which body point each particle takes its skin weights from, as the skinned shirt does for its bind pose,
		// and draws the links. The body weights play no part in where a link goes, so they are left at their defaults
		void UpdateLinkDebug()
		{
			float transparency = skinLinkDebug != 0 && isShirtOn && hasShirt ? SkinLinks::SHIRT_LINK_TRANSPARENCY : 0.0f;
			for (ROID id : { dresserBodyGiven ? dresser->ShirtEntityId() : ROID(), shirtDrawing.wireBodyId })
			{
				auto shirtBody = API::ForIBodyComponent::Get(id);
				if (shirtBody) shirtBody->SetTransparency(transparency);
			}

			bool built = false;
			if (!InspectCloth([&](const Apparel::IClothShirtGeometry& clothShirt)
			{
				int32 bodyTriangleCount = 0;
				const auto* bodyTriangles = clothShirt.BodyColliderTriangles(bodyTriangleCount);
				if (!IsLinkDebugWanted() || bodyTriangleCount == 0)
				{
					return;
				}

				int32 n = clothShirt.ParticleCount();
				auto* particles = clothShirt.Particles();
				shirtParticlePositions.resize((size_t)n);
				for (int32 i = 0; i < n; i++) shirtParticlePositions[(size_t)i] = particles[i].position;

				int32 bodyVertexCount = 0;
				const Vec3* bodyVertices = clothShirt.BodyColliderVertices(bodyVertexCount);
				int32 shirtRegionCount = 0;
				const uint32* shirtRegions = clothShirt.ShirtParticleRegions(shirtRegionCount);
				int32 bodyRegionCount = 0;
				const uint32* bodyRegions = clothShirt.BodyTriangleRegions(bodyRegionCount);
				std::vector<Tailor::GarmentSkinWeights> bodyWeights((size_t)bodyVertexCount);
				std::vector<Tailor::GarmentSkinWeights> clothWeights((size_t)n);
				debugLinks.assign((size_t)n, Tailor::SkinTransferDebugLink());
				Tailor::SkinWeightTransferParams transferSettings;
				bool haveRegions = shirtRegionCount == n && bodyRegionCount == bodyTriangleCount;
				Tailor::TransferSkinWeights(
					shirtParticlePositions.data(), n, clothShirt.Triangles(), clothShirt.TriangleCount(),
					bodyVertices, bodyWeights.data(), bodyVertexCount,
					bodyTriangles, bodyTriangleCount,
					transferSettings, clothWeights.data(),
					haveRegions ? shirtRegions : nullptr,
					haveRegions ? bodyRegions : nullptr,
					debugLinks.data());

				SkinLinks::BuildMesh(platform, SHIRT_LINK_MESH, (ESkinLinkDebug)skinLinkDebug, debugLinks.data(), (int32)debugLinks.size(),
					shirtParticlePositions.data(), n, bodyVertices, bodyVertexCount,
					bodyTriangles, bodyTriangleCount, linkDebugId);
				built = true;
			}) || !built)
			{
				if (isLinkDebugInScene) { isLinkDebugInScene = false; RebuildSceneList(); }
				return;
			}

			bool want = (bool)linkDebugId;
			if (want != isLinkDebugInScene)
			{
				isLinkDebugInScene = want;
				RebuildSceneList();
			}
		}

		// ---- The scene ----

		void RebuildSceneList()
		{
			auto& sb = platform.graphics.scene.Builder();
			sb.Clear();
			if (floorId) sb.AddStatics(floorId);
			if (gallowsId) sb.AddStatics(gallowsId);
			ROID flagBody = isWireframe ? flagDrawing.wireBodyId : flagDrawing.solidId;
			if (flagBody) sb.AddDynamicObject(flagBody);
			if (isDollShown && hasDoll)
			{
				if (dollBodyId) sb.AddDynamicObject(dollBodyId);
				for (int32 i = 0; i < dollAppendageCount; i++) sb.AddDynamicObject(dollAppendageIds[i]);
				// The garments the doll dresser shows: the shirt, the trousers and the soles
				if (dresserBodyGiven)
				{
					// As the stage added them before: the shirt and GPU-skinned garments (tights, bodywear, sabatons) as dynamic objects, unskinned trousers and soles as statics.
					// While the wireframe shows, the shirt is left out: the stage draws its wireframe mesh of the shirt instead
					Components::ROID shirtId = dresser->ShirtEntityId();
					Components::ROID solesId = dresser->IsSolesGpuSkinned() ? dresser->SolesEntityId() : Components::ROID();
					Components::ROID tightsId = dresser->TightsEntityId();
					Components::ROID bodywearId = dresser->BodywearEntityId();
					const Apparel::IDollDresser* bodywearDresser = dresser;
					bool skipShirt = isWireframe;
					dresser->ForEachGarment([&sb, shirtId, solesId, tightsId, bodywearId, bodywearDresser, skipShirt](Components::ROID garmentId)
					{
						if (!garmentId) return;
						if (shirtId && garmentId == shirtId)
						{
							if (!skipShirt) sb.AddDynamicObject(garmentId);
						}
						else if ((solesId && garmentId == solesId) || (tightsId && garmentId == tightsId) || (bodywearId && bodywearDresser->IsBodywearEntity(garmentId)))
						{
							sb.AddDynamicObject(garmentId);
						}
						else sb.AddStatics(garmentId);
					});
				}
				if (showTrousers && trousers->LinkDebugEntityId())
				{
					sb.AddDynamicObject(trousers->LinkDebugEntityId());
				}
				if (armour && (armour->EntityId() || armour->MailEntityId()))
				{
					if (armour->EntityId()) sb.AddDynamicObject(armour->EntityId());
					if (armour->MailEntityId())
					{
						sb.AddDynamicObject(armour->MailEntityId());
					}
				}
				if (buttons && buttons->EntityId())
				{
					sb.AddDynamicObject(buttons->EntityId());
				}
				if (isShirtOn && hasShirt && isWireframe && shirtDrawing.wireBodyId)
				{
					sb.AddDynamicObject(shirtDrawing.wireBodyId);
				}
			}
			if (linkDebugId && IsLinkDebugWanted()) sb.AddDynamicObject(linkDebugId);
			if (diagOverlayId && IsDiagOverlayWanted()) sb.AddDynamicObject(diagOverlayId);
		}

		bool IsDiagOverlayWanted() const
		{
			return isDiagOverlay && isDollShown && hasDoll && isShirtOn && hasShirt;
		}

		void UpdateDiagOverlay()
		{
			if (!IsDiagOverlayWanted())
			{
				if (diagOverlayId)
				{
					ShirtDiag::DestroyOverlayMesh(platform, diagOverlayId);
					if (isDiagOverlayInScene)
					{
						isDiagOverlayInScene = false;
						RebuildSceneList();
					}
				}
				return;
			}

			if (!InspectCloth([&](const Apparel::IClothShirtGeometry& clothShirt)
			{
				int32 n = clothShirt.ParticleCount();
				auto* particles = clothShirt.Particles();
				shirtParticlePositions.resize((size_t)n);
				for (int32 i = 0; i < n; i++) shirtParticlePositions[(size_t)i] = particles[i].position;

				int32 pinnedCount = 0, panelCount = 0, seamCount = 0, bodyVertexCount = 0, bodyTriangleCount = 0;
				ShirtDiag::BuildOverlayMesh(
					platform, "animatrix.cloth.shirt.diag",
					shirtParticlePositions.data(), n,
					clothShirt.Triangles(), clothShirt.TriangleCount(),
					clothShirt.PinnedFlags(pinnedCount), clothShirt.TrianglePanels(panelCount),
					clothShirt.SeamEdges(seamCount), seamCount,
					clothShirt.BodyColliderVertices(bodyVertexCount), bodyVertexCount,
					clothShirt.BodyColliderTriangles(bodyTriangleCount), bodyTriangleCount,
					diagOverlayId);
			})) return;

			bool want = (bool)diagOverlayId;
			if (want != isDiagOverlayInScene)
			{
				isDiagOverlayInScene = want;
				RebuildSceneList();
			}
		}

		Vec3 PlaceLight(Degrees azimuthFromCamera, Degrees elevationAboveHorizon, float radius) const
		{
			Vec3 toEye = cameraEye - cameraTarget;
			Radians relative = azimuthFromCamera.ToRadians();
			Radians azimuth{ atan2f(toEye.y, toEye.x) + relative.radians };
			Radians elevation = elevationAboveHorizon.ToRadians();
			return cameraTarget + Vec3{ radius * Cos(elevation) * Cos(azimuth), radius * Cos(elevation) * Sin(azimuth), radius * Sin(elevation) };
		}

		void ApplyLighting()
		{
			auto& li = lighting;
			auto& rc = platform.graphics.rendererConfig;
			rc.SetExposure(li.exposure);
			rc.SetBloom(0.6f, 1.5f, 0.5f);
			rc.SetSkyLighting(li.skyBrightness, li.ambient, li.reflection);
			rc.SetShadowQuality(li.shadowMapSize, li.shadowFilterRadius, li.shadowNormalOffset);
			rc.SetShadowBias(li.shadowDepthBias, li.shadowSlopeBias, li.shadowBiasClamp);

			auto& sb = platform.graphics.scene.Builder();
			ID_CUBE_TEXTURE cubeId;
			if (li.skyBox.length() > 0)
			{
				try
				{
					cubeId = platform.graphics.materials.CreateCubeTexture(to_fstring(li.skyBox), to_fstring(li.skyBoxExtension));
				}
				catch (IException&)
				{
					// The track's stage reports a bad sky box
				}
			}

			sb.SetSkyBox(cubeId);
			sb.SetEnvironmentMap(cubeId);
		}

		// The key light from the front left of the camera, a fill and a rim, about the cloth, as the other stages light the doll
		void UpdateLights()
		{
			auto& li = lighting;
			auto& sb = platform.graphics.scene.Builder();

			LightSpec key;
			key.position = PlaceLight(li.keyAzimuth, li.keyElevation, 5.0f);
			key.direction = cameraTarget - key.position;
			key.fov = 60_degrees;
			key.diffuse = RGBA(li.keyIntensity, li.keyIntensity * 0.93f, li.keyIntensity * 0.82f, 1.0f);
			key.ambience = RGBA(0.45f, 0.5f, 0.6f, 0.5f);
			key.cutoffAngle = 30_degrees;
			key.cutoffPower = 10.0f;
			key.attenuation = -0.5f;
			key.nearPlane = Metres{ 1.0f };
			key.farPlane = Metres{ 20.0f };
			key.fogConstant = -0.02f;
			key.shadowFudge = 1.0f;

			bool isKeyOn = li.keyIntensity > 0;
			sb.SetLight(key, 0);
			sb.SetLightPriority(0, 100);
			sb.SetLightShadows(0, isKeyOn);
			sb.SetLightEnabled(0, isKeyOn);

			auto spot = [&](int32 slot, Degrees azimuth, Degrees elevation, float radius, RGBA tint, float intensity, int32 priority)
			{
				SpotlightSpec spec;
				spec.position = PlaceLight(azimuth, elevation, radius);
				spec.direction = cameraTarget - spec.position;
				spec.colour = tint;
				spec.intensity = intensity;
				spec.range = 14.0f;
				spec.attenuation = 0.02f;
				spec.innerAngle = 25_degrees;
				spec.outerAngle = 50_degrees;
				spec.priority = priority;
				spec.castsShadows = false;
				sb.SetSpotlight(spec, slot);
				sb.SetLightEnabled(slot, intensity > 0);
			};

			spot(1, Degrees{ -(li.keyAzimuth.degrees + 15.0f) }, 12_degrees, 5.0f, RGBA(0.62f, 0.74f, 1.0f, 1.0f), li.fillIntensity, 50);
			spot(2, Degrees{ -150.0f }, 35_degrees, 4.5f, RGBA(1.0f, 0.95f, 0.9f, 1.0f), li.rimIntensity, 40);
		}

		void SetLights()
		{
			auto& sb = platform.graphics.scene.Builder();
			sb.ClearLights();
			sb.SetClearColour(0.04f, 0.05f, 0.07f, 1.0f);
			ApplyLighting();
			UpdateLights();
		}

		// Camera space: x right, y up, looking down -z. The camera's orientation is the rotation whose columns are those axes in world space
		// The unit direction the free camera looks
		Vec3 ViewForward() const
		{
			return Maths::Kinematics::GetDirectionInFrame(viewYaw.ToRadians(), viewPitch.ToRadians(), Vec3{ 1, 0, 0 }, Vec3{ 0, 0, 1 });
		}

		// Puts the free camera where the orbit view used to start: out from the middle of the scene, looking at it. After that it is Mark's to move
		void PlaceDefaultView()
		{
			bool isDollInView = isDollShown && hasDoll;
			cameraTarget = isDollInView ? CAMERA_TARGET_WITH_DOLL : CAMERA_TARGET;
			Radians yaw = (25_degrees).ToRadians();
			Radians pitch = (12_degrees).ToRadians();
			float d = isDollInView ? CAMERA_DISTANCE_WITH_DOLL : CAMERA_DISTANCE;
			cameraEye = cameraTarget + Vec3{ d * Cos(pitch) * Cos(yaw), d * Cos(pitch) * Sin(yaw), d * Sin(pitch) };
			Radians lookYaw{ 0 };
			Radians lookPitch{ 0 };
			Maths::Kinematics::GetYawPitchInFrame(cameraTarget - cameraEye, Vec3{ 1, 0, 0 }, Vec3{ 0, 0, 1 }, OUT lookYaw, OUT lookPitch);
			viewYaw = Maths::WrapToFullTurn(Degrees(lookYaw));
			viewPitch = Degrees{ clamp(Degrees(lookPitch).degrees, -FREE_CAMERA_PITCH_LIMIT_DEGREES, FREE_CAMERA_PITCH_LIMIT_DEGREES) };
			isViewPlaced = true;
		}

		// Camera space: x right, y up, looking down -z. The camera's orientation is the rotation whose columns are those axes in world space
		void UpdateCamera()
		{
			if (!isViewPlaced) PlaceDefaultView();
			cameraTarget = isDollShown && hasDoll ? CAMERA_TARGET_WITH_DOLL : CAMERA_TARGET;

			Vec3 forward = ViewForward();
			Vec3 right = NormalizeOr(Cross(forward, Vec3{ 0, 0, 1 }), Vec3{ 0, -1, 0 });
			Vec3 up = Cross(right, forward);
			Vec3 back = -forward;

			Matrix4x4 rotation = Matrix4x4::Identity();
			rotation.row0 = Vec4{ right.x, up.x, back.x, 0 };
			rotation.row1 = Vec4{ right.y, up.y, back.y, 0 };
			rotation.row2 = Vec4{ right.z, up.z, back.z, 0 };

			Quat q;
			Matrix4x4::GetRotationQuat(rotation, q);

			auto& camera = platform.graphics.camera;
			camera.SetRHProjection(fov, 0.05f, 500.0f);
			camera.SetPosition(cameraEye);
			camera.SetOrientation(q);
		}

		// ---- IClothStage ----

		void Activate() override
		{
			DestroyEntities();
			isActive = true;
			EnsureMaterial();

			BuildFloorMesh();
			BuildGallowsMesh();
			HangCloth();
			BuildFlagMesh();

			floorId = CreateBody(FLOOR_MESH);
			gallowsId = CreateBody(GALLOWS_MESH);
			flagDrawing.solidId = CreateBody(CLOTH_MESH);
			flagDrawing.wireBodyId = CreateBody(CLOTH_WIRE_MESH);

			if (showTrousers || showSoles || showTights || showBodywear) isDollShown = true;
			if (isDollShown)
			{
				CreateDoll();
				GiveDollToDresser();
			}

			RebuildSceneList();
			UpdateCamera();
			SetLights();
		}

		void Deactivate() override
		{
			DestroyEntities();
			isActive = false;
		}

		bool IsActive() const override
		{
			return isActive;
		}

		void Update(Seconds dt) override
		{
			if (!isActive) return;
			float frameDt = clamp((float)dt, 0.0f, 0.1f);

			Time::ticks start = Time::TickCount();
			substepsThisFrame = flag->Advance(frameDt);
			Time::ticks simulated = Time::TickCount();
			flag->UpdateNormals();
			flagDrawing.Update(platform, *flag, isWireframe);
			Time::ticks meshed = Time::TickCount();
			simulationMs = (float)Time::ToMilliseconds(simulated - start);
			meshMs = (float)Time::ToMilliseconds(meshed - simulated);

			shirtSimulationMs = 0;
			shirtMeshMs = 0;
			if (isDollShown && hasDoll)
			{
				if (isShirtOn && hasShirt)
				{
					InspectCloth([&](const Apparel::IClothShirtGeometry& clothShirt)
					{
						int32 nPrev = clothShirt.ParticleCount();
						auto* pPrev = clothShirt.Particles();
						shirtPrevPositions.resize((size_t)max(nPrev, 0));
						for (int32 pi = 0; pi < nPrev; pi++) shirtPrevPositions[(size_t)pi] = pPrev[pi].position;
					});
				}
				UpdateDresser(frameDt);
				// The doll dresser times the shirt's physics and its normals and vertex update itself, as the stage timed them before
				if (isShirtOn && hasShirt)
				{
					shirtSimulationMs = dresser->ClothShirtSimulationMs();
					shirtMeshMs = dresser->ClothShirtMeshMs();
				}
			}

			UpdateLinkDebug();
			UpdateDiagOverlay();

			UpdateCamera();
			UpdateLights();
		}

		void ResetCloth() override
		{
			flag->Reset();
			flag->UpdateNormals();
			flagDrawing.Update(platform, *flag, isWireframe);
			if (hasShirt)
			{
				dresser->ResetClothShirt();
				UpdateShirtDrawing();
				UpdateLinkDebug();
				UpdateDiagOverlay();
			}
		}

		void SetWindOn(bool isOn) override
		{
			isWindOn = isOn;
			ApplySettings();
		}

		void SetWindSpeed(float metresPerSecond) override
		{
			wind.speed = clamp(metresPerSecond, 0.0f, 15.0f);
			ApplySettings();
		}

		void SetWindYaw(Degrees yaw) override
		{
			wind.yaw = Degrees{ clamp(yaw.degrees, -180.0f, 180.0f) }.ToRadians();
			ApplySettings();
		}

		void SetGustiness(float value) override
		{
			wind.gustiness = clamp(value, 0.0f, 1.0f);
			ApplySettings();
		}

		void SetBendStiffness(float value) override
		{
			bendStiffness = clamp(value, 0.0f, 1.0f);
			ApplySettings();
		}

		void SetDamping(float perSecond) override
		{
			damping = clamp(perSecond, 0.0f, 2.0f);
			ApplySettings();
		}

		void SetTrouserSkinLinkDebug(int32 mode) override
		{
			trouserSkinLinkDebug = clamp(mode, 0, 2);
			trousers->SetLinkDebugMode((ESkinLinkDebug)trouserSkinLinkDebug);
			UpdateDresser();
			RebuildSceneList();
		}

		void SetShowSoles(bool isShown) override
		{
			if (showSoles == isShown) return;
			bool wasWellington = showSoles && solesSettings.upperStyle == Apparel::EShoeUpperStyle::Wellington;
			showSoles = isShown;
			bool isWellington = showSoles && solesSettings.upperStyle == Apparel::EShoeUpperStyle::Wellington;
			if (!isActive) return;
			if (showSoles)
			{
				if (!isDollShown) SetDollShown(true);
				EnsureDollDresser();
			}
			UpdateDresser();
			if (wasWellington != isWellington && armourSettings.mailType != ArmourSettings::EMailType::None) RebuildArmour();
			if (isActive) RebuildSceneList();
		}

		MailFootwearClip MakeMailFootwearClip() const
		{
			MailFootwearClip clip;
			if (showSoles && (solesSettings.upperStyle == Apparel::EShoeUpperStyle::Wellington || solesSettings.upperStyle == Apparel::EShoeUpperStyle::Sabaton))
			{
				clip.clipWellington = true;
				clip.bootHeight = solesSettings.bootHeight;
				clip.heelElevation = solesSettings.heelElevation;
				if (dresser) dresser->GetBootOpenings(OUT clip.bootOpenings[0], OUT clip.bootOpenings[1]);
			}
			return clip;
		}

		void RebuildArmour()
		{
			if (!armour) armour = CreateArmourRig(platform, "animatrix.cloth");
			if (hasDoll && dollBodyId) armour->Build(dollBodyId, dollAppendageIds, dollAppendageCount, doll, armourSettings, true, MakeMailFootwearClip());
			else armour->Destroy();
		}

		void RebuildButtons()
		{
			if (!buttons) buttons = CreateButtonRig(platform, "animatrix.cloth");
			if (hasDoll && dollBodyId)
			{
				ButtonGarment garment;
				garment.showShirt = isShirtOn;
				garment.shirt = shirtSettings;
				garment.showBodywear = showBodywear;
				garment.bodywear = bodywearSettings;
				buttons->Build(dollBodyId, doll, armourSettings, garment);
			}
			else if (buttons) buttons->Destroy();
		}

		void SetArmourSettings(const ArmourSettings& settings) override
		{
			armourSettings = settings;
			if (hasDoll && dollBodyId)
			{
				RebuildArmour();
				RebuildButtons();
				if (isActive) RebuildSceneList();
			}
		}

		void SetClothGloss(float gloss) override
		{
			gloss = clamp(gloss, 0.0f, 1.0f);
			if (fabsf(gloss - clothGloss) < 1.0e-4f) return;
			clothGloss = gloss;
			if (!isActive || !flag) return;
			MaterialVertexData flagMaterial = clothMaterial;
			flagMaterial.gloss = clothGloss;
			flagDrawing.Build(platform, *flag, flagMaterial);
			if (auto body = API::ForIBodyComponent::Get(flagDrawing.solidId)) body->SetMeshByName(to_fstring(CLOTH_MESH));
		}

		float ClothGloss() const override { return clothGloss; }

		void SetSolesSettings(const ShoeSettings& settings) override
		{
			// The doll dresser decides from the settings whether the soles are made again or only given their new appearance
			bool wasWellington = showSoles && solesSettings.upperStyle == Apparel::EShoeUpperStyle::Wellington;
			float oldBootHeight = solesSettings.bootHeight;
			float oldHeelElevation = solesSettings.heelElevation;
			solesSettings = settings;
			bool isWellington = showSoles && solesSettings.upperStyle == Apparel::EShoeUpperStyle::Wellington;
			bool mailClipChanged = (wasWellington != isWellington) ||
				(isWellington && (fabsf(solesSettings.bootHeight - oldBootHeight) > 1.0e-5f || fabsf(solesSettings.heelElevation - oldHeelElevation) > 1.0e-5f));
			UpdateDresser();
			if (mailClipChanged && armourSettings.mailType != ArmourSettings::EMailType::None && hasDoll && dollBodyId) RebuildArmour();
			if (isActive) RebuildSceneList();
		}

		void SetShowTights(bool isShown) override
		{
			if (showTights == isShown) return;
			showTights = isShown;
			if (showTights) isDollShown = true;
			// The cloth stage shares the one scene builder with the other stages: while it is not on show, rebuilding its scene list
			// would clear the scene of the stage that is, and its floor, gallows and doll are gone until it is activated again
			if (!isActive) return;
			UpdateDresser();
			RebuildSceneList();
		}

		void SetTightsSettings(const TightsSettings& settings, bool showIfOff) override
		{
			tightsSettings = settings;
			if (!showTights)
			{
				if (showIfOff) SetShowTights(true);
				return;
			}
			if (!isActive) return; // As SetShowTights: do not rebuild the scene list of another stage
			UpdateDresser();
			RebuildSceneList();
		}

		void SetShowBodywear(bool isShown) override
		{
			if (showBodywear == isShown) return;
			showBodywear = isShown;
			if (showBodywear) isDollShown = true;
			if (!isActive) return;
			UpdateDresser();
			RebuildSceneList();
		}

		void SetBodywearSettings(const BodywearSettings& settings, bool showIfOff) override
		{
			bodywearSettings = settings;
			if (!showBodywear)
			{
				if (showIfOff) SetShowBodywear(true);
				return;
			}
			if (!isActive) return;
			UpdateDresser();
			RebuildSceneList();
		}

		void SetShowTrousers(bool isShown) override
		{
			if (showTrousers == isShown) return;
			showTrousers = isShown;
			if (!isActive) return;
			if (showTrousers)
			{
				if (!isDollShown) SetDollShown(true);
				EnsureDollDresser();
			}
			UpdateDresser();
			RebuildSceneList();
		}

		void SetTrousersSettings(const TrousersSettings& settings, bool showIfOff) override
		{
			bool geometryChanged = settings.length != trousersSettings.length || fabsf(settings.fit - trousersSettings.fit) > 1.0e-4f;
			bool wasCreated = dresserBodyGiven && showTrousers && (bool)dresser->TrousersEntityId();
			trousersSettings = settings;
			if (!showTrousers)
			{
				if (showIfOff) SetShowTrousers(true);
				return;
			}
			if (!isActive) return;
			if (!isDollShown) SetDollShown(true);
			EnsureDollDresser();
			UpdateDresser();
			if (geometryChanged || !wasCreated) RebuildSceneList();
		}

		void SetDollShown(bool isShown) override
		{
			isDollShown = isShown;
			if (!isActive) return;
			if (isDollShown && !hasDoll)
			{
				CreateDoll();
				GiveDollToDresser();
			}
			RebuildSceneList();
			UpdateCamera();
		}

		void SetPaintedTriangles(Apparel::EGarmentPaintTarget target, const Apparel::TriangleColourOverride* overrides, int32 count) override
		{
			if (dresser) dresser->SetPaintedTriangles(target, overrides, count);
		}

		void SetShirtSettings(const ShirtSettings& settings, bool showIfOff) override
		{
			bool geometryChanged =
				fabsf(shirtSettings.fit - settings.fit) > 1.0e-4f ||
				fabsf(shirtSettings.lengthBelowWaist - settings.lengthBelowWaist) > 1.0e-4f ||
				fabsf(shirtSettings.sleeveLength - settings.sleeveLength) > 1.0e-4f ||
				fabsf(shirtSettings.upperArmTaper - settings.upperArmTaper) > 1.0e-4f ||
				fabsf(shirtSettings.wristTaper - settings.wristTaper) > 1.0e-4f ||
				fabsf(shirtSettings.cuffHeight - settings.cuffHeight) > 1.0e-4f ||
				shirtSettings.collar != settings.collar ||
				shirtSettings.front != settings.front ||
				(shirtSettings.boning == EShirtBoning::Princess) != (settings.boning == EShirtBoning::Princess) ||
				!((shirtSettings.boning == EShirtBoning::None && settings.boning == EShirtBoning::None) ||
					(shirtSettings.boning == settings.boning && fabsf(shirtSettings.boningStiffness - settings.boningStiffness) <= 1.0e-3f));
			bool wasCreated = hasShirt;
			shirtSettings = settings;

			if (!isShirtOn)
			{
				if (showIfOff) SetShirtOn(true); // Drafts with the new settings, and shows the doll
				return;
			}
			if (!isActive) return;
			// The doll dresser makes the shirt again only when its shape changed, and otherwise puts the new colours, gloss and weave on the existing shirt, which carries on simulating.
			// A change of the tuck alone is applied by the layering, without making the shirt again
			UpdateDresser();
			if (geometryChanged || !wasCreated) RebuildSceneList();
		}

		void SetShirtOn(bool isOn) override
		{
			isShirtOn = isOn;
			if (!isActive) return;
			if (isShirtOn)
			{
				if (!isDollShown)
				{
					isDollShown = true;
					if (!hasDoll) CreateDoll();
				}
				EnsureDollDresser();
				CreateShirt(); // Put on afresh each time, so it drapes again
			}
			else
			{
				UpdateDresser();
			}
			RebuildSceneList();
			UpdateCamera();
		}

		void SetShirtWindOn(bool isOn) override
		{
			isShirtWindOn = isOn;
			ApplySettings();
		}

		void SetSkinLinkDebug(int32 mode) override
		{
			skinLinkDebug = clamp(mode, 0, 2);
			if (!isActive) return;
			if (skinLinkDebug != 0 && !isShirtOn)
			{
				SetShirtOn(true);
			}
			UpdateDresser(); // The shirt's coverage of the body is left out while the links show, as in the other stages
			UpdateLinkDebug();
		}

		void SetWireframe(bool isOn) override
		{
			isWireframe = isOn;
			if (!isActive) return;
			flagDrawing.Update(platform, *flag, isWireframe);
			if (hasShirt)
			{
				if (isWireframe && !shirtDrawing.wireBodyId) BuildShirtWireMesh();
				UpdateShirtDrawing();
			}
			RebuildSceneList();
		}

		void OnDollMorphed() override
		{
			if (!isActive || !hasDoll || !dollBodyId) return;
			auto& dolls = platform.world.dollHouse;
			IdDollModel modelId = dolls.LoadDoll(to_fstring(doll.path));
			dolls.BindSkinnedBody(dollBodyId, modelId, to_fstring(doll.body));
			if (auto sk = API::ForISkeletonComponent::Get(dollBodyId)) sk->MarkPaletteStale();
			for (int32 i = 0; i < dollAppendageCount && i < doll.appendageCount; i++)
			{
				dolls.BindSkinnedBody(dollAppendageIds[i], modelId, to_fstring(doll.appendages[i]));
				if (auto sk = API::ForISkeletonComponent::Get(dollAppendageIds[i])) sk->MarkPaletteStale();
			}
			if (dresserBodyGiven)
			{
				Apparel::DollDescription description;
				ToDollDescription(doll, OUT description);
				dresser->SetDollDescription(description);
				RebuildArmour();
				UpdateDresser();
				RebuildSceneList();
			}
		}

		void SetDiagOverlay(bool isOn) override
		{
			isDiagOverlay = isOn;
			if (!isActive) return;
			if (isDiagOverlay && !isShirtOn)
			{
				SetShirtOn(true);
			}
			UpdateDiagOverlay();
		}

		bool DumpShirtSnapshot(OUT char* outPath, size_t outPathCapacity, OUT char* outError, size_t outErrorCapacity) const override
		{
			if (!isDollShown || !hasDoll || !isShirtOn || !hasShirt)
			{
				if (outError && outErrorCapacity > 0) SafeFormat(outError, outErrorCapacity, "turn on Shirt before dumping");
				return false;
			}
			bool ok = false;
			if (!InspectCloth([&](const Apparel::IClothShirtGeometry& clothShirt)
			{
				int32 n = clothShirt.ParticleCount();
				auto* particles = clothShirt.Particles();
				std::vector<Vec3> pos((size_t)n);
				for (int32 i = 0; i < n; i++) pos[(size_t)i] = particles[i].position;

				int32 capsuleCount = clothShirt.BodyCapsuleCount();
				const Tailor::TailorCapsule* caps = clothShirt.BodyCapsules();
				Vec3 fwd{ 1, 0, 0 };
				Vec3 upVec{ 0, 0, 1 };
				clothShirt.GetBodyFrame(fwd, upVec);

				ShirtDiag::SnapshotParams sp;
				sp.modeName = "cloth";
				sp.dollName = doll.path.c_str();
				sp.shirtSettings = shirtSettings;
				sp.clothStiffness = bendStiffness;
				sp.clothDamping = damping;
				sp.isWindOn = isWindOn;
				sp.isShirtWindOn = isShirtWindOn;
				sp.skinLinkDebug = skinLinkDebug;
				sp.bodyForward = fwd;
				sp.bodyUp = upVec;
				sp.capsules = caps;
				sp.capsuleCount = capsuleCount;
				sp.clothPositions = pos.data();
				sp.prevClothPositions = (int32)shirtPrevPositions.size() == n ? shirtPrevPositions.data() : nullptr;
				sp.particleCount = n;
				int32 pinnedCount = 0, panelCount = 0, seamCount = 0, bodyVertexCount = 0, bodyTriangleCount = 0;
				sp.clothTriangles = clothShirt.Triangles();
				sp.triangleCount = clothShirt.TriangleCount();
				const uint8* pinnedFlags = clothShirt.PinnedFlags(pinnedCount);
				const int32* trianglePanels = clothShirt.TrianglePanels(panelCount);
				sp.pinnedFlags = pinnedCount == n ? pinnedFlags : nullptr;
				sp.trianglePanels = panelCount == clothShirt.TriangleCount() ? trianglePanels : nullptr;
				sp.seamEdges = clothShirt.SeamEdges(seamCount);
				sp.seamEdgeCount = seamCount;
				sp.bodyVertices = clothShirt.BodyColliderVertices(bodyVertexCount);
				sp.bodyVertexCount = bodyVertexCount;
				sp.bodyTriangles = clothShirt.BodyColliderTriangles(bodyTriangleCount);
				sp.bodyTriangleCount = bodyTriangleCount;
				ok = ShirtDiag::WriteSnapshot(sp, outPath, outPathCapacity, outError, outErrorCapacity);
			}))
			{
				if (outError && outErrorCapacity > 0) SafeFormat(outError, outErrorCapacity, "turn on Shirt before dumping");
				return false;
			}
			return ok;
		}

		// Looks about where the camera is. Dragged to the right, the view turns to the right (the yaw is anticlockwise from +x seen from above, so it decreases)
		void DragView(int32 dx, int32 dy) override
		{
			if (!isViewPlaced) PlaceDefaultView();
			viewYaw = Maths::WrapToFullTurn(Degrees{ viewYaw.degrees - FREE_LOOK_DEGREES_PER_PIXEL * dx });
			viewPitch = Degrees{ clamp(viewPitch.degrees - FREE_LOOK_DEGREES_PER_PIXEL * dy, -FREE_CAMERA_PITCH_LIMIT_DEGREES, FREE_CAMERA_PITCH_LIMIT_DEGREES) };
			if (isActive) UpdateCamera();
		}

		// The wheel moves the camera along its view
		void ZoomBy(int32 clicks) override
		{
			if (!isViewPlaced) PlaceDefaultView();
			cameraEye = cameraEye + ViewForward() * (FREE_CAMERA_WHEEL_METRES * clicks);
			if (isActive) UpdateCamera();
		}

		void RotateViewBy(Degrees turn) override
		{
			if (!isViewPlaced) PlaceDefaultView();
			viewYaw = Maths::WrapToFullTurn(Degrees{ viewYaw.degrees + turn.degrees });
			if (isActive) UpdateCamera();
		}

		// Flies the camera: forward along its view, pitch included, so looking down and going forward goes down; right level; up vertical
		void MoveView(float forward, float right, float up, float metresPerSecond, float realSeconds) override
		{
			if (realSeconds <= 0) return;
			if (!isViewPlaced) PlaceDefaultView();
			Vec3 look = ViewForward();
			Vec3 side = NormalizeOr(Cross(look, Vec3{ 0, 0, 1 }), Vec3{ 0, -1, 0 });
			Vec3 step = look * forward + side * right + Vec3{ 0, 0, up };
			float length = Length(step);
			if (length > 1.0f) step = step / length; // Two keys together move no faster than one
			cameraEye = cameraEye + step * (metresPerSecond * realSeconds);
			if (isActive) UpdateCamera();
		}

		void ResetView() override
		{
			PlaceDefaultView();
			if (isActive) UpdateCamera();
		}

		void GetTelemetry(ClothTelemetry& t) const override
		{
			t = ClothTelemetry();
			t.isActive = isActive;
			t.clothGloss = clothGloss;
			t.isTextured = isTextured;
			t.material = materialText.length() > 0 ? materialText.c_str() : CLOTH_MATERIAL_FILE;
			ClothPhysicsStats stats;
			flag->GetStats(stats);
			t.particles = stats.particles;
			t.links = stats.links;
			t.triangles = flagDrawing.hasMesh ? flagDrawing.DrawnTriangles(isWireframe) : 0;
			t.substeps = substepsThisFrame;
			t.windSpeed = wind.speed;
			t.windYaw = Degrees(wind.yaw);
			t.gustiness = wind.gustiness;
			t.bendStiffness = bendStiffness;
			t.damping = damping;
			t.isWindOn = isWindOn;
			t.simulationMs = simulationMs;
			t.meshMs = meshMs;
			t.maxSpeed = stats.maxSpeed;
			t.kineticEnergy = stats.kineticEnergy;
			t.maxStretch = stats.maxStretch;
			t.gustNow = stats.gustNow;

			t.isDollShown = isDollShown;
			t.isShirtOn = isShirtOn;
			t.isWireframe = isWireframe;
			t.isDiagOverlay = isDiagOverlay;
			t.isShirtWindOn = isShirtWindOn;
			t.hasShirt = hasShirt && isDollShown && isShirtOn;
			t.doll = dollText.length() > 0 ? dollText.c_str() : (isDollShown ? "-" : "hidden");
			t.shirt = shirtText.length() > 0 ? shirtText.c_str() : "off";
			if (t.hasShirt)
			{
				InspectCloth([&](const Apparel::IClothShirtGeometry& clothShirt)
				{
					ClothPhysicsStats shirtStats;
					clothShirt.GetStats(shirtStats);
					t.shirtParticles = shirtStats.particles;
					t.shirtLinks = shirtStats.links;
					t.shirtTriangles = clothShirt.DrawnTriangles(isWireframe);
					t.shirtMaxStretch = shirtStats.maxStretch;
					t.shirtSimulationMs = shirtSimulationMs;
					t.shirtMeshMs = shirtMeshMs;
					t.skinLinkDebug = skinLinkDebug;
				});
			}
		}
	};
}

namespace Rococo::Animatrix
{
	IClothStage* CreateClothStage(Platform& platform)
	{
		return new ClothStage(platform);
	}
}
