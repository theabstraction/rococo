// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The Cloth mode of the animatrix: a scene of its own, apart from the track and the Weapons mode. A gallows without a rope, a pole stood on a cross of timbers and a beam from near its top,
// with a square of cloth anchored along the top of the beam, blown by a gusting wind. The physics is the cloth of Maths::Physics in rococo.maths: Verlet particles held by structural, shear and
// bend links, the air on each triangle by its normal, so the cloth billows and flutters, and capsules for the pole, beam and brace that it wraps round and rests on with friction.
// The cloth's mesh is made once, front and back faces, and its positions and normals are rewritten each frame through IMeshes::UpdateDynamicPositionsAndNormals
#include "animatrix.h"
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <3D/rococo.material-builder.h>
#include <rococo.strings.h>
#include <rococo.time.h>
#include <components/rococo.ecs.h>
#include <components/rococo.components.body.h>
#include <vector>
#include <math.h>

using namespace Rococo;
using namespace Rococo::Strings;
using namespace Rococo::Graphics;
using namespace Rococo::Components;
using namespace Rococo::Animatrix;
using namespace Rococo::Maths::Physics;

namespace
{
	cstr const FLOOR_MESH = "animatrix.cloth.floor";
	cstr const GALLOWS_MESH = "animatrix.cloth.gallows";
	cstr const CLOTH_MESH = "animatrix.cloth.cloth";
	cstr const CLOTH_MATERIAL_FILE = "!textures/hv/materials/hi-rez/fabric.sexml"; // In assets-cooked, which -assets: stands in for
	cstr const CLOTH_MATERIAL_NAME = "fabric.wool";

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
	constexpr float AREAL_DENSITY = 0.25f;     // kg/m^2, a light wool
	constexpr float ANCHOR_DEGREES = 100.0f;   // Where round the beam the anchored row is, from +x towards +z
	constexpr float CONTACT_FRICTION = 0.5f;
	constexpr float MAX_PARTICLE_SPEED = 20.0f;
	constexpr int32 SUBSTEPS_PER_STEP = 8;
	constexpr float STEP_SECONDS = 1.0f / 60.0f;
	constexpr int32 MAX_STEPS_PER_FRAME = 4;   // A slow frame drops time rather than spiralling
	constexpr int32 STRUCTURAL_PASSES = 3;
	constexpr float WIND_RAMP_SECONDS = 1.5f;  // The wind rises from calm after a reset, so the cloth is not snapped
	constexpr float FACE_OFFSET = 0.0008f;     // Metres each face is lifted along its own normal, so front and back never fight for the same depth

	const Vec3 CAMERA_TARGET{ 0.0f, 0.0f, 1.65f };
	constexpr float CAMERA_DISTANCE = 4.2f;
	constexpr float DRAG_DEGREES_PER_PIXEL = 0.3f;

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

	class ClothStage final : public IClothStage
	{
		Platform& platform;
		StageLighting lighting;
		Degrees fov{ 45.0f };
		bool isActive = false;

		ROID floorId;
		ROID gallowsId;
		ROID clothId;
		ID_SYS_MESH clothMeshId;
		bool hasClothMesh = false;

		// The material of the cloth, loaded into the material array once
		bool isMaterialTried = false;
		bool isTextured = false;
		MaterialVertexData clothMaterial = MaterialVertexData::Untextured(CANVAS_COLOUR, 0.05f);
		HString materialText;

		// The physics
		std::vector<PhysicsParticle> particles;
		std::vector<ParticleLink> structural;
		std::vector<ParticleLink> shear;
		std::vector<ParticleLink> bend;
		std::vector<ParticleTriangle> triangles;
		std::vector<Vec3> winds;
		std::vector<Vec3> normals;
		ParticleCapsule capsules[3];
		int32 capsuleCount = 0;
		AerodynamicSettings air;
		GustingWind wind;
		bool isWindOn = true;
		float bendStiffness = 0.35f;
		float damping = 0.3f;
		float simTime = 0;
		float sinceReset = 0;
		float accumulator = 0;
		int32 substepsThisFrame = 0;
		float simulationMs = 0;
		float meshMs = 0;

		// The vertices of the cloth's mesh, front faces then back faces, three corners a triangle
		std::vector<Vec3> meshPositions;
		std::vector<Vec3> meshNormals;

		// The orbit camera
		Degrees viewYaw{ 25.0f };
		Degrees viewPitch{ 12.0f };
		float viewZoom = 1.0f;
		Vec3 cameraEye{ 0, 0, 0 };
	public:
		ClothStage(Platform& _platform) : platform(_platform)
		{
			wind.speed = 3.0f;
			wind.yaw = (0_degrees).ToRadians();
			wind.gustiness = 0.5f;
		}

		void Free() override
		{
			delete this;
		}

		void Build(const AnimatrixConfig& config) override
		{
			lighting = config.lighting;
			fov = config.stage.cameraFov;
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

		void DestroyEntities()
		{
			Deprecate(floorId);
			Deprecate(gallowsId);
			Deprecate(clothId);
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

		// The two faces of each triangle of the cloth, front then back. Rococo winds a triangle so that Cross(b - a, c - a) points against its normal. A grid triangle (a, b, c) has the
		// normal Cross(b - a, c - a), so its front is (a, c, b) with that normal, and its back (a, b, c) with the opposite
		void WriteClothVertices()
		{
			int32 nTriangles = (int32)triangles.size();
			for (int32 t = 0; t < nTriangles; t++)
			{
				auto& tri = triangles[t];
				const int32 front[3] = { tri.a, tri.c, tri.b };
				const int32 back[3] = { tri.a, tri.b, tri.c };
				for (int32 k = 0; k < 3; k++)
				{
					Vec3 n = normals[front[k]];
					meshPositions[3 * t + k] = particles[front[k]].position + n * FACE_OFFSET;
					meshNormals[3 * t + k] = n;

					Vec3 nb = normals[back[k]];
					meshPositions[3 * (nTriangles + t) + k] = particles[back[k]].position - nb * FACE_OFFSET;
					meshNormals[3 * (nTriangles + t) + k] = -nb;
				}
			}
		}

		Vec2 ClothUV(int32 index) const
		{
			int32 column = index % COLUMNS;
			int32 row = index / COLUMNS;
			return Vec2{ column / (float)(COLUMNS - 1), row / (float)(ROWS - 1) };
		}

		void BuildClothMesh()
		{
			GetParticleTriangleNormals(particles.data(), PARTICLES, triangles.data(), (int32)triangles.size(), normals.data(), Vec3{ 1, 0, 0 });
			WriteClothVertices();

			auto& mb = platform.graphics.meshes;
			mb.Begin(to_fstring(CLOTH_MESH));
			int32 nTriangles = (int32)triangles.size();
			for (int32 side = 0; side < 2; side++)
			{
				for (int32 t = 0; t < nTriangles; t++)
				{
					auto& tri = triangles[t];
					const int32 front[3] = { tri.a, tri.c, tri.b };
					const int32 back[3] = { tri.a, tri.b, tri.c };
					const int32* corners = side == 0 ? front : back;
					ObjectVertex v[3];
					for (int32 k = 0; k < 3; k++)
					{
						int32 slot = 3 * (side * nTriangles + t) + k;
						v[k].position = meshPositions[slot];
						v[k].normal = meshNormals[slot];
						v[k].uv = ClothUV(corners[k]);
						v[k].material = clothMaterial;
					}
					mb.AddTriangle(v[0], v[1], v[2]);
				}
			}
			mb.End(true, false);
			mb.SetShadowCasting(to_fstring(CLOTH_MESH), true);

			AABB bounds;
			hasClothMesh = mb.TryGetByName(CLOTH_MESH, clothMeshId, bounds);
		}

		// ---- The physics ----

		// Lays the cloth over the beam and down its +x side, at rest: the anchored row a little over to -x on the top of the beam, round the beam to its +x side, then straight down
		void HangCloth()
		{
			particles.resize(PARTICLES);
			float spacing = CLOTH_SIZE / (float)(COLUMNS - 1);
			float reach = BEAM_RADIUS + PARTICLE_RADIUS;
			Radians anchor = Degrees{ ANCHOR_DEGREES }.ToRadians();
			float arc = anchor.radians * reach;
			float mass = AREAL_DENSITY * CLOTH_SIZE * CLOTH_SIZE / (float)PARTICLES;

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
					auto& p = particles[row * COLUMNS + column];
					p.position = Vec3{ at.x, CLOTH_Y0 + column * spacing, at.z };
					p.previous = p.position;
					p.radius = PARTICLE_RADIUS;
					p.floorPush = 0;
					p.inverseMass = row == 0 ? 0.0f : 1.0f / mass; // The anchored edge
				}
			}

			structural.resize(GetParticleGridLinkCount(COLUMNS, ROWS, EParticleGridLinks::Structural));
			shear.resize(GetParticleGridLinkCount(COLUMNS, ROWS, EParticleGridLinks::Shear));
			bend.resize(GetParticleGridLinkCount(COLUMNS, ROWS, EParticleGridLinks::Bend));
			structural.resize(MakeParticleGridLinks(particles.data(), COLUMNS, ROWS, EParticleGridLinks::Structural, structural.data(), (int32)structural.size()));
			shear.resize(MakeParticleGridLinks(particles.data(), COLUMNS, ROWS, EParticleGridLinks::Shear, shear.data(), (int32)shear.size()));
			bend.resize(MakeParticleGridLinks(particles.data(), COLUMNS, ROWS, EParticleGridLinks::Bend, bend.data(), (int32)bend.size()));

			triangles.resize(2 * (COLUMNS - 1) * (ROWS - 1));
			triangles.resize(MakeParticleGridTriangles(COLUMNS, ROWS, triangles.data(), (int32)triangles.size()));

			winds.resize(PARTICLES);
			normals.resize(PARTICLES);
			meshPositions.resize(6 * triangles.size());
			meshNormals.resize(6 * triangles.size());

			sinceReset = 0;
			accumulator = 0;
		}

		void Substep(float h)
		{
			simTime += h;
			sinceReset += h;

			PhysicsParticle* p = particles.data();
			IntegrateParticles(p, PARTICLES, Vec3{ 0, 0, -9.81f }, h);

			if (isWindOn && wind.speed > 0)
			{
				float ramp = clamp(sinceReset / WIND_RAMP_SECONDS, 0.0f, 1.0f);
				ramp = ramp * ramp * (3.0f - 2.0f * ramp);
				for (int32 i = 0; i < PARTICLES; i++)
				{
					winds[i] = GetGustingWindVelocity(wind, p[i].position, simTime) * ramp;
				}
			}
			else
			{
				for (auto& w : winds) w = Vec3{ 0, 0, 0 };
			}
			// Still air drags the cloth too, so it is applied with or without the wind
			ApplyParticleTriangleWind(p, PARTICLES, triangles.data(), (int32)triangles.size(), winds.data(), air, h);

			for (int32 pass = 0; pass < STRUCTURAL_PASSES; pass++)
			{
				SolveParticleLinks(p, PARTICLES, structural.data(), (int32)structural.size());
				SolveParticleLinks(p, PARTICLES, shear.data(), (int32)shear.size());
			}
			SolveParticleLinksSoft(p, PARTICLES, bend.data(), (int32)bend.size(), bendStiffness);
			SolveParticleCapsules(p, PARTICLES, capsules, capsuleCount, CONTACT_FRICTION);
			SolveParticleFloor(p, PARTICLES, 0.0f);

			DampParticleMotion(p, PARTICLES, 0.0f, damping, h);
			ClampParticleSpeeds(p, PARTICLES, MAX_PARTICLE_SPEED, h);
		}

		void Simulate(float dt)
		{
			substepsThisFrame = 0;
			accumulator = min(accumulator + dt, MAX_STEPS_PER_FRAME * STEP_SECONDS);
			float h = STEP_SECONDS / (float)SUBSTEPS_PER_STEP;
			while (accumulator >= STEP_SECONDS)
			{
				accumulator -= STEP_SECONDS;
				for (int32 s = 0; s < SUBSTEPS_PER_STEP; s++)
				{
					Substep(h);
					substepsThisFrame++;
				}
			}

			// A cloth that has blown up is hung again rather than drawn as NaNs
			for (auto& q : particles)
			{
				if (!isfinite(q.position.x) || !isfinite(q.position.y) || !isfinite(q.position.z))
				{
					HangCloth();
					break;
				}
			}
		}

		void UpdateClothMesh()
		{
			if (!hasClothMesh) return;
			GetParticleTriangleNormals(particles.data(), PARTICLES, triangles.data(), (int32)triangles.size(), normals.data(), Vec3{ 1, 0, 0 });
			WriteClothVertices();
			platform.graphics.renderer.Meshes().UpdateDynamicPositionsAndNormals(clothMeshId, meshPositions.data(), meshNormals.data(), (uint32)meshPositions.size());
		}

		// ---- The scene ----

		void RebuildSceneList()
		{
			auto& sb = platform.graphics.scene.Builder();
			sb.Clear();
			if (floorId) sb.AddStatics(floorId);
			if (gallowsId) sb.AddStatics(gallowsId);
			if (clothId) sb.AddDynamicObject(clothId);
		}

		Vec3 PlaceLight(Degrees azimuthFromCamera, Degrees elevationAboveHorizon, float radius) const
		{
			Vec3 toEye = cameraEye - CAMERA_TARGET;
			Radians relative = azimuthFromCamera.ToRadians();
			Radians azimuth{ atan2f(toEye.y, toEye.x) + relative.radians };
			Radians elevation = elevationAboveHorizon.ToRadians();
			return CAMERA_TARGET + Vec3{ radius * Cos(elevation) * Cos(azimuth), radius * Cos(elevation) * Sin(azimuth), radius * Sin(elevation) };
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
			key.direction = CAMERA_TARGET - key.position;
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
				spec.direction = CAMERA_TARGET - spec.position;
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
		void UpdateCamera()
		{
			Radians yaw = viewYaw.ToRadians();
			Radians pitch = viewPitch.ToRadians();
			float d = CAMERA_DISTANCE * viewZoom;
			cameraEye = CAMERA_TARGET + Vec3{ d * Cos(pitch) * Cos(yaw), d * Cos(pitch) * Sin(yaw), d * Sin(pitch) };

			Vec3 forward = NormalizeOr(CAMERA_TARGET - cameraEye, Vec3{ 1, 0, 0 });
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
			BuildClothMesh();

			floorId = CreateBody(FLOOR_MESH);
			gallowsId = CreateBody(GALLOWS_MESH);
			clothId = CreateBody(CLOTH_MESH);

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
			Simulate(frameDt);
			Time::ticks simulated = Time::TickCount();
			UpdateClothMesh();
			Time::ticks meshed = Time::TickCount();
			simulationMs = (float)Time::ToMilliseconds(simulated - start);
			meshMs = (float)Time::ToMilliseconds(meshed - simulated);

			UpdateCamera();
			UpdateLights();
		}

		void ResetCloth() override
		{
			if (particles.empty()) return;
			HangCloth();
			UpdateClothMesh();
		}

		void SetWindOn(bool isOn) override
		{
			isWindOn = isOn;
		}

		void SetWindSpeed(float metresPerSecond) override
		{
			wind.speed = clamp(metresPerSecond, 0.0f, 15.0f);
		}

		void SetWindYaw(Degrees yaw) override
		{
			wind.yaw = Degrees{ clamp(yaw.degrees, -180.0f, 180.0f) }.ToRadians();
		}

		void SetGustiness(float value) override
		{
			wind.gustiness = clamp(value, 0.0f, 1.0f);
		}

		void SetBendStiffness(float value) override
		{
			bendStiffness = clamp(value, 0.0f, 1.0f);
		}

		void SetDamping(float perSecond) override
		{
			damping = clamp(perSecond, 0.0f, 2.0f);
		}

		void DragView(int32 dx, int32 dy) override
		{
			RotateViewBy(Degrees{ DRAG_DEGREES_PER_PIXEL * dx });
			viewPitch = Degrees{ clamp(viewPitch.degrees + DRAG_DEGREES_PER_PIXEL * dy, -10.0f, 80.0f) };
			if (isActive) UpdateCamera();
		}

		void ZoomBy(int32 clicks) override
		{
			viewZoom = clamp(viewZoom * powf(0.9f, (float)clicks), 0.25f, 4.0f);
			if (isActive) UpdateCamera();
		}

		void RotateViewBy(Degrees turn) override
		{
			viewYaw = Maths::WrapToFullTurn(Degrees{ viewYaw.degrees + turn.degrees });
			if (isActive) UpdateCamera();
		}

		void ResetView() override
		{
			viewYaw = 25_degrees;
			viewPitch = 12_degrees;
			viewZoom = 1.0f;
			if (isActive) UpdateCamera();
		}

		void GetTelemetry(ClothTelemetry& t) const override
		{
			t = ClothTelemetry();
			t.isActive = isActive;
			t.isTextured = isTextured;
			t.material = materialText.length() > 0 ? materialText.c_str() : CLOTH_MATERIAL_FILE;
			t.particles = (int32)particles.size();
			t.links = (int32)(structural.size() + shear.size() + bend.size());
			t.triangles = hasClothMesh ? 2 * (int32)triangles.size() : 0;
			t.substeps = substepsThisFrame;
			t.windSpeed = wind.speed;
			t.windYaw = Degrees(wind.yaw);
			t.gustiness = wind.gustiness;
			t.bendStiffness = bendStiffness;
			t.damping = damping;
			t.isWindOn = isWindOn;
			t.simulationMs = simulationMs;
			t.meshMs = meshMs;

			if (particles.empty()) return;

			float h = STEP_SECONDS / (float)SUBSTEPS_PER_STEP;
			t.maxSpeed = GetMaxParticleSpeed(particles.data(), (int32)particles.size(), h);
			float mass = AREAL_DENSITY * CLOTH_SIZE * CLOTH_SIZE / (float)PARTICLES;
			float energy = 0;
			for (auto& p : particles)
			{
				if (p.inverseMass <= 0) continue;
				energy += 0.5f * mass * LengthSq(GetParticleVelocity(p, h));
			}
			t.kineticEnergy = energy;

			float stretch = 0;
			for (auto& link : structural)
			{
				if (link.length <= 0) continue;
				stretch = max(stretch, Length(particles[link.b].position - particles[link.a].position) / link.length - 1.0f);
			}
			t.maxStretch = stretch;

			Vec3 middle = particles[PARTICLES / 2].position;
			t.gustNow = isWindOn ? Length(GetGustingWindVelocity(wind, middle, simTime)) * clamp(sinceReset / WIND_RAMP_SECONDS, 0.0f, 1.0f) : 0.0f;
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
