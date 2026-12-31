// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The live-physics shirt of a doll dresser, moved from the animatrix's Cloth mode (animatrix.cloth.stage.cpp): the doll placed in the world, the shirt drafted to her,
// simulated every frame by the cloth physics of rococo.apparel, and drawn from the draw corners rococo.apparel gives. Also works out which LOD 0 body triangles
// the shirt as drafted covers, so the doll dresser can hide them

#include "rococo.apparel.rendering.internal.h"
#include <rococo.apparel.materials.h>
#include <rococo.apparel.profile.h>
#include <rococo.apparel.shirt.h>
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
#include <math.h>

using namespace Rococo;
using namespace Rococo::Apparel;

namespace
{
	constexpr float SHIRT_PARTICLE_RADIUS = 0.008f;
	constexpr float MAX_FRAME_SECONDS = 0.1f;

	// Copies the finished draw corners rococo.apparel gives into the mesh builder, filling in the texture ids of textureSource for a material that keeps its textures
	struct MeshBuilderDrawSink final : IApparelDrawSink
	{
		Graphics::IMeshBuilder& mb;
		const Graphics::MaterialVertexData& textureSource;

		MeshBuilderDrawSink(Graphics::IMeshBuilder& _mb, const Graphics::MaterialVertexData& _textureSource) : mb(_mb), textureSource(_textureSource) {}

		void AddTriangle(const GarmentDrawCorner& a, const GarmentDrawCorner& b, const GarmentDrawCorner& c) override
		{
			mb.AddTriangle(ToVertex(a), ToVertex(b), ToVertex(c));
		}

		Graphics::ObjectVertex ToVertex(const GarmentDrawCorner& c) const
		{
			Graphics::ObjectVertex v;
			v.position = c.position;
			v.normal = c.normal;
			v.uv = c.uv;
			v.material = textureSource;
			v.material.colour = c.material.colour;
			v.material.gloss = c.material.gloss;
			if (!c.material.keepsTextures)
			{
				v.material.txColourId = Graphics::TextureSliceId(-1);
				v.material.txNormalId = Graphics::TextureSliceId(-1);
			}
			return v;
		}
	};

	cstr WeavePixelShaderPath(EShirtWeave weave)
	{
		switch (weave)
		{
		case EShirtWeave::Twill:       return "!shaders/compiled/g.weave.twill.ps";
		case EShirtWeave::Herringbone: return "!shaders/compiled/g.weave.herringbone.ps";
		case EShirtWeave::Basket:      return "!shaders/compiled/g.weave.basket.ps";
		default:                       return "!shaders/compiled/g.weave.ps";
		}
	}

	bool IsShaderAvailable(Platform& platform, cstr path)
	{
		try
		{
			platform.graphics.renderer.Shaders().CreatePixelShader(path);
			return true;
		}
		catch (IException&)
		{
			return false;
		}
	}

	GarmentMaterial ToGarmentMaterial(const Graphics::MaterialVertexData& m)
	{
		GarmentMaterial g;
		g.colour = m.colour;
		g.gloss = m.gloss;
		g.keepsTextures = m.txColourId != Graphics::TextureSliceId(-1);
		return g;
	}

	// The doll as tailoring sees it: its capsules, and the way it faces. As BindDollTailoring in rococo.apparel, which is not exported
	class DollTailoring final : public Tailor::ITailoringBody
	{
	public:
		std::vector<Tailor::TailorCapsule> capsules;
		Vec3 forward{ 1, 0, 0 };
		Vec3 up{ 0, 0, 1 };

		int32 BodyCapsuleCount() const override { return (int32)capsules.size(); }

		Tailor::TailorCapsule GetBodyCapsule(int32 index) const override
		{
			return index >= 0 && index < (int32)capsules.size() ? capsules[(size_t)index] : Tailor::TailorCapsule();
		}

		void GetBodyFrame(Vec3& outForward, Vec3& outUp) const override
		{
			outForward = forward;
			outUp = up;
		}
	};

	Tailor::ETailorBodyPart ToTailorPart(Dolls::Weapons::EBodyPart part)
	{
		switch (part)
		{
		case Dolls::Weapons::EBodyPart::Pelvis: return Tailor::ETailorBodyPart::Pelvis;
		case Dolls::Weapons::EBodyPart::Torso: return Tailor::ETailorBodyPart::Torso;
		case Dolls::Weapons::EBodyPart::Head: return Tailor::ETailorBodyPart::Head;
		case Dolls::Weapons::EBodyPart::UpperArm: return Tailor::ETailorBodyPart::UpperArm;
		case Dolls::Weapons::EBodyPart::Forearm: return Tailor::ETailorBodyPart::Forearm;
		case Dolls::Weapons::EBodyPart::Thigh: return Tailor::ETailorBodyPart::Thigh;
		case Dolls::Weapons::EBodyPart::Shin: return Tailor::ETailorBodyPart::Shin;
		default: return Tailor::ETailorBodyPart::Other;
		}
	}

	int32 FindBoneByName(const Dolls::Geometry::ISubModel& subModel, cstr name)
	{
		if (!name || !*name) return -1;
		auto bones = subModel.GetBoneArray();
		for (size_t i = 0; i < bones.nElements; i++)
		{
			cstr boneName = bones.data[i].boneName;
			if (boneName && Strings::EqI(boneName, name)) return (int32)i;
		}
		return -1;
	}

	class DressedClothShirt final : public IDressedClothShirt
	{
		Platform& platform;
		AutoFree<IClothShirtGeometry> geometry = CreateClothShirtGeometry();
		Components::ROID entityId;
		ID_SYS_MESH meshId;
		bool hasMesh = false;
		float simulationMs = 0; // Of the last Advance: the physics
		float meshMs = 0;       // Of the last Advance: the normals and the vertex update
		bool isCreated = false;
		bool hasDoll = false;
		HString meshName;
		Matrix4x4 dollModel = Matrix4x4::Identity();   // Where the doll was placed with SetDoll, as given to the cloth geometry
		Graphics::MaterialVertexData shirtMaterial;
		ShirtSettings settings;
		std::vector<uint8> coveredBodyTriangles;

		Vec3 wind{ 0, 0, 0 };
		bool isWindOn = false;
		float gustiness = 0.5f;
		float bendStiffness = 0.35f;
		float damping = 0.3f;

		// The material of the Cloth mode's shirt: the weave shader's flat colour when the plain weave shader is there, as the Cloth mode decides it,
		// else the wool texture, else a flat colour
		void LoadMaterial()
		{
			shirtMaterial = Graphics::MaterialVertexData();
			if (IsShaderAvailable(platform, WeavePixelShaderPath(EShirtWeave::Plain)))
			{
				GarmentMaterial g = ShirtBaseMaterial(true, false);
				shirtMaterial.colour = g.colour;
				shirtMaterial.gloss = g.gloss;
				shirtMaterial.txColourId = Graphics::TextureSliceId(-1);
				shirtMaterial.txNormalId = Graphics::TextureSliceId(-1);
				return;
			}
			try
			{
				auto& materials = platform.graphics.renderer.Materials();
				Graphics::MaterialId id = materials.GetMaterialId("fabric.wool");
				if (!materials.IsDefined(id))
				{
					materials.LoadMaterialTextureFile("!textures/hv/materials/hi-rez/fabric.sexml");
					materials.CommitMaterials();
					id = materials.GetMaterialId("fabric.wool");
				}
				if (materials.IsDefined(id))
				{
					Graphics::MaterialVertexData textured;
					textured.txColourId = materials.GetMaterialColourTextureIndex(id);
					textured.txNormalId = materials.GetMaterialNormalTextureIndex(id);
					GarmentMaterial g = ShirtBaseMaterial(false, true);
					shirtMaterial = textured;
					shirtMaterial.colour = g.colour;
					shirtMaterial.gloss = g.gloss;
					return;
				}
			}
			catch (IException&)
			{
				// Without the cooked assets the shirt is a flat colour
			}
			GarmentMaterial g = ShirtBaseMaterial(false, false);
			shirtMaterial.colour = g.colour;
			shirtMaterial.gloss = g.gloss;
			shirtMaterial.txColourId = Graphics::TextureSliceId(-1);
			shirtMaterial.txNormalId = Graphics::TextureSliceId(-1);
		}

		void ApplyWeaveShader()
		{
			// As the Cloth mode: the shirt's weave, or plain when that weave's shader is not there, if the plain weave shader is there
			if (!IsShaderAvailable(platform, WeavePixelShaderPath(EShirtWeave::Plain))) return;
			cstr path = IsShaderAvailable(platform, WeavePixelShaderPath(settings.weave)) ? WeavePixelShaderPath(settings.weave) : WeavePixelShaderPath(EShirtWeave::Plain);
			platform.graphics.meshes.SetSpecialAmbientShader(to_fstring(meshName.c_str()), "!shaders/compiled/object.vs"_fstring, to_fstring(path), false);
		}

		void BuildMesh()
		{
			ApparelProfileScope profileScope1(EApparelProfileSlot::LiveShirtBuildMesh);
			geometry->UpdateDrawArrays();
			auto& mb = platform.graphics.meshes;
			Graphics::MaterialVertexData shirtBase = shirtMaterial;
			shirtBase.gloss = clamp(settings.gloss, 0.0f, 1.0f);
			mb.Begin(to_fstring(meshName.c_str()));
			MeshBuilderDrawSink sink(mb, shirtBase);
			geometry->WriteSolidDrawCorners(ToGarmentMaterial(shirtBase), settings, sink);
			mb.End(true, false);
			mb.SetShadowCasting(to_fstring(meshName.c_str()), true);
			AABB bounds;
			hasMesh = mb.TryGetByName(meshName.c_str(), meshId, bounds);
			if (!hasMesh)
			{
				Throw(0, "The cloth shirt mesh %s was not kept by the mesh builder", meshName.c_str());
			}
			ApplyWeaveShader();
		}

		void UpdateDrawing()
		{
			if (!hasMesh) return;
			geometry->UpdateDrawnArrays(false);
			const Vec3* positions = nullptr;
			const Vec3* normals = nullptr;
			int32 count = 0;
			geometry->GetSolidDraw(positions, normals, count);
			if (count > 0 && positions && normals)
			{
				platform.graphics.renderer.Meshes().UpdateDynamicPositionsAndNormals(meshId, positions, normals, (uint32)count);
			}
		}

		// Marks the LOD 0 body triangles the shirt as drafted covers, as the skinned shirt's ComputeBodyCoverage does, but with the drafted cloth shirt.
		// The cloth shirt is in the world where the doll was placed, so the body and its capsules are taken into the world through the same model matrix.
		// The body triangles are the LOD 0 triangles of the body sub model, section by section, the order BuildCoveredBodySkin uses. The cloth collider mesh is not used
		void ComputeBodyCoverage(Platform& platform, const DollDresserBinding& binding)
		{
			UNUSED(platform);
			coveredBodyTriangles.clear();

			auto skeleton = Components::API::ForISkeletonComponent::Get(binding.bodyId);
			auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
			auto* pose = skeleton ? skeleton->DollPose() : nullptr;
			if (!subModel || !pose || subModel->GetLODCount() <= 0) return;

			int32 particleCount = geometry->ParticleCount();
			int32 triangleCount = geometry->TriangleCount();
			auto* particles = geometry->Particles();
			auto* triangles = geometry->Triangles();
			if (particleCount <= 0 || triangleCount <= 0 || !particles || !triangles) return;

			std::vector<Vec3> clothPositions((size_t)particleCount);
			for (int32 i = 0; i < particleCount; i++) clothPositions[(size_t)i] = particles[i].position;

			const DollDescription& doll = *binding.doll;
			DollTailoring body;
			auto bones = subModel->GetBoneArray();
			for (int32 i = 0; i < doll.capsuleCount && i < Dolls::Weapons::MAX_BODY_CAPSULES; i++)
			{
				auto& c = doll.capsules[i];
				int32 from = FindBoneByName(*subModel, c.from.c_str());
				int32 to = FindBoneByName(*subModel, c.to.c_str());
				if (from < 0 || to < 0)
				{
					Throw(0, "The cloth shirt coverage of the body %s: (BodyCapsule (Name %s) ...): her skeleton has no bone %s. Correct the capsule's bones in the doll file", subModel->Name(), c.name.c_str(), from < 0 ? c.from.c_str() : c.to.c_str());
				}
				Vec3 fromOffset{ 0, 0, 0 };
				Vec3 toOffset{ 0, 0, 0 };
				TransformDirection(dollModel, c.fromOffset, fromOffset);
				TransformDirection(dollModel, c.toOffset, toOffset);
				Tailor::TailorCapsule capsule;
				capsule.a = (dollModel * pose->GetBindWorld(from)).GetPosition() + fromOffset;
				capsule.b = (dollModel * pose->GetBindWorld(to)).GetPosition() + toOffset;
				capsule.radius = c.radius;
				capsule.part = ToTailorPart(c.part);
				body.capsules.push_back(capsule);
			}
			Vec3 forward{ 1, 0, 0 };
			TransformDirection(dollModel, doll.modelForward, forward);
			body.forward = LengthSq(forward) > 0.0001f ? Normalize(forward) : Vec3{ 1, 0, 0 };
			body.up = Vec3{ 0, 0, 1 };

			auto& lod = subModel->Lod(0);
			auto vertices = lod.GetVertexArray();
			std::vector<Vec3> bodyVerts;
			bodyVerts.reserve(vertices.nElements);
			for (size_t i = 0; i < vertices.nElements; i++) bodyVerts.push_back(TransformPosition(dollModel, vertices.data[i].position));
			std::vector<Maths::Triangulation::IndexTriangle> bodyTris;
			for (int32 s = 0; s < lod.GetSectionCount(); s++)
			{
				auto sectionTris = lod.GetSection(s).GetTriangleArray();
				for (size_t t = 0; t < sectionTris.nElements; t++)
				{
					const auto& tri = sectionTris.data[t];
					Maths::Triangulation::IndexTriangle it;
					it.a = tri.A;
					it.b = tri.B;
					it.c = tri.C;
					bodyTris.push_back(it);
				}
			}
			if (bodyTris.empty()) return;

			AutoFree<Tailor::ITailorSupervisor> tailor = Tailor::CreateTailor();
			Tailor::TailorMeasurements measurements;
			std::vector<uint32> regions(bodyTris.size(), Tailor::BodyRegionMask::Any);
			if (tailor->TryMeasure(body, measurements))
			{
				Tailor::ClassifyBodyTrianglesByRegion(body, measurements, bodyVerts.data(), (int32)bodyVerts.size(), bodyTris.data(), (int32)bodyTris.size(), regions.data());
			}
			coveredBodyTriangles.assign(bodyTris.size(), 0);
			Tailor::ComputeCoveredBodyTriangles(clothPositions.data(), (int32)clothPositions.size(), triangles, triangleCount,
				bodyVerts.data(), (int32)bodyVerts.size(), bodyTris.data(), (int32)bodyTris.size(), regions.data(), 0.020f, coveredBodyTriangles.data());
		}

	public:
		DressedClothShirt(Platform& _platform) : platform(_platform)
		{
			geometry->SetGPUSolver(platform.graphics.renderer.GPUClothSolver());
		}

		void SetDoll(const DollDresserBinding& binding, const Matrix4x4& model) override
		{
			DollApparelSource input;
			std::vector<const Dolls::Geometry::ISubModel*> appendageModels;
			GatherDollApparelInput(binding, appendageModels, input);
			dollModel = model;
			geometry->SetDoll(input, model);
			hasDoll = true;
		}

		void ClearDoll() override
		{
			Destroy();
			geometry->ClearDoll();
			hasDoll = false;
		}

		bool IsCreated() const override { return isCreated && hasMesh && (bool)entityId; }
		Components::ROID EntityId() const override { return IsCreated() ? entityId : Components::ROID(); }
		IClothShirtGeometry* Geometry() override { return geometry; }

		void InspectGeometry(Rococo::Function<void(const IClothShirtGeometry&)> lambda) const override
		{
			if (geometry) lambda(*geometry);
		}

		void RefreshWireDraw() override
		{
			if (IsCreated()) geometry->UpdateDrawnArrays(true);
		}

		const uint8* CoveredBodyTriangles(OUT int32& count) const override
		{
			if (!IsCreated() || coveredBodyTriangles.empty())
			{
				count = 0;
				return nullptr;
			}
			count = (int32)coveredBodyTriangles.size();
			return coveredBodyTriangles.data();
		}

		void Destroy() override
		{
			if (entityId && platform.world.ECS.IsActive(entityId)) platform.world.ECS.Deprecate(entityId);
			entityId = Components::ROID();
			meshId = ID_SYS_MESH();
			hasMesh = false;
			isCreated = false;
			if (geometry) geometry->Clear();
			coveredBodyTriangles.clear();
		}

		void Create(const DollDresserBinding& binding, const ShirtSettings& shirtSettings) override
		{
			ApparelProfileScope profileScope2(EApparelProfileSlot::LiveShirtGenerate);
			Destroy();
			if (!hasDoll)
			{
				Throw(0, "The cloth shirt of %s cannot be made: the doll has not been placed. Give the doll dresser the placement of the doll with SetPlacement", binding.owner);
			}
			if (!geometry->HasMeasurements())
			{
				Throw(0, "The cloth shirt of %s cannot be made: the doll file of %s has no Torso capsule to measure. Add a (BodyCapsule ...) of part Torso to the doll file", binding.owner, binding.doll->path.c_str());
			}
			HString name;
			Strings::Format(name, "%s.cloth.shirt", binding.owner);
			meshName = name;
			settings = shirtSettings;

			try
			{
				{
					ApparelProfileScope profileScope3(EApparelProfileSlot::LiveShirtBuildShape);
					geometry->Build(shirtSettings);
				}

				// The coverage is taken from the shirt as drafted, before any Advance and before the trousers layer it
				ComputeBodyCoverage(platform, binding);

				LoadMaterial();
				BuildMesh();

				// The cloth shirt is in the world, on an identity matrix, as the Cloth mode draws it
				entityId = platform.world.ECS.NewROID();
				auto shirtBody = Components::API::ForIBodyComponent::Add(entityId);
				shirtBody->SetModelMatrix(Matrix4x4::Identity());
				shirtBody->SetScale(Vec3{ 1, 1, 1 });
				shirtBody->SetMeshByName(to_fstring(meshName.c_str()));

				ApplyWind();

				Tailor::ClothPhysicsSettings t;
				t.particleRadius = SHIRT_PARTICLE_RADIUS;
				t.bendStiffness = bendStiffness;
				t.damping = damping;
				t.arealDensity = 0.15f; // A cotton jersey
				geometry->SetPhysicsSettings(t);

				isCreated = true;
				UpdateDrawing();
			}
			catch (IException&)
			{
				Destroy();
				throw;
			}
		}

		void ApplyWind()
		{
			Maths::Physics::GustingWind g;
			float horizontal = sqrtf(wind.x * wind.x + wind.y * wind.y);
			// The gusting wind of the cloth is horizontal: a speed and a yaw. A vertical part of the wind cannot be carried, so the speed is the horizontal speed
			g.speed = horizontal;
			g.yaw = Radians{ horizontal > 0.0f ? atan2f(wind.y, wind.x) : 0.0f };
			g.gustiness = gustiness;
			geometry->SetWind(g, isWindOn);
		}

		void SetWind(cr_vec3 _wind, bool _isWindOn, float _gustiness) override
		{
			wind = _wind;
			isWindOn = _isWindOn;
			gustiness = clamp(_gustiness, 0.0f, 1.0f);
			if (geometry) ApplyWind();
		}

		void SetPaintedTriangles(const TriangleColourOverride* overrides, int32 count) override
		{
			if (geometry) geometry->SetPaintedTriangles(overrides, count);
			if (IsCreated()) RebuildMeshes();
		}

		void SetAppearance(const ShirtSettings& appearance) override
		{
			ApparelProfileScope profileScope4(EApparelProfileSlot::LiveShirtGenerate);
			bool weaveChanged = settings.weave != appearance.weave;
			settings = appearance;
			if (!IsCreated()) return;
			// The mesh is made again with the new colours and gloss, and the physics carries on
			BuildMesh();
			if (auto body = Components::API::ForIBodyComponent::Get(entityId)) body->SetMeshByName(to_fstring(meshName.c_str()));
			if (weaveChanged) ApplyWeaveShader();
			UpdateDrawing();
		}

		void SetPhysics(float _bendStiffness, float _damping) override
		{
			bendStiffness = _bendStiffness;
			damping = _damping;
			Tailor::ClothPhysicsSettings t;
			t.particleRadius = SHIRT_PARTICLE_RADIUS;
			t.bendStiffness = bendStiffness;
			t.damping = damping;
			t.arealDensity = 0.15f; // A cotton jersey
			geometry->SetPhysicsSettings(t);
		}

		void ResetSimulation() override
		{
			if (!IsCreated()) return;
			geometry->Reset();
			geometry->UpdateNormals();
			UpdateDrawing();
		}

		void Advance(float dt) override
		{
			simulationMs = 0;
			meshMs = 0;
			if (!IsCreated()) return;
			ApparelProfileScope profileScope5(EApparelProfileSlot::LiveShirt);
			float frameDt = clamp(dt, 0.0f, MAX_FRAME_SECONDS);
			Time::ticks start = Time::TickCount();
			{
				ApparelProfileScope profileScope6(EApparelProfileSlot::LiveShirtSimulate);
				geometry->Advance(frameDt);
			}
			Time::ticks simulated = Time::TickCount();
			{
				ApparelProfileScope profileScope7(EApparelProfileSlot::LiveShirtMesh);
				geometry->UpdateNormals();
				UpdateDrawing();
			}
			Time::ticks meshed = Time::TickCount();
			simulationMs = (float)Time::ToMilliseconds(simulated - start);
			meshMs = (float)Time::ToMilliseconds(meshed - simulated);
		}

		float SimulationMs() const override { return simulationMs; }
		float MeshMs() const override { return meshMs; }

		void RebuildMeshes() override
		{
			if (!IsCreated()) return;
			BuildMesh();
			if (auto body = Components::API::ForIBodyComponent::Get(entityId)) body->SetMeshByName(to_fstring(meshName.c_str()));
			UpdateDrawing();
		}

		void LiftWorld(float lift) override
		{
			if (!entityId) return;
			auto body = Components::API::ForIBodyComponent::Get(entityId);
			if (body) body->SetModelMatrix(Matrix4x4::Translate(Vec3{ 0, 0, lift }));
		}

		void Free() override
		{
			Destroy();
			delete this;
		}
	};
}

namespace Rococo::Apparel
{
	IDressedClothShirt* CreateDressedClothShirt(Platform& platform) { return new DressedClothShirt(platform); }
}
