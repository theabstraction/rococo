// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The debug draws of the skinned shirt that rococo.apparel.rendering makes for the animatrix stages (Locomotion, Weapons, etc.): the skin links, the diagnostic overlay and the snapshot.
// It keeps the skin link debug draw shared with the Cloth mode, and the weave shader paths shared by the shirts.
#include "animatrix.impl.h"
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <3D/rococo.material-builder.h>
#include <rococo.strings.h>
#include <rococo.tailor.h>
#include <rococo.dolls.skinning.h>
#include <components/rococo.ecs.h>
#include <components/rococo.components.body.h>
#include <components/rococo.components.skeleton.h>
#include <vector>
#include <algorithm>

namespace Rococo::Animatrix
{
	// ---- Skin link debug draw, shared by the skinned shirt and the shirt of the Cloth mode ----

	namespace SkinLinks
	{
	constexpr float LINK_RADIUS = 0.0012f;
	constexpr float LINK_END_RADIUS = 0.003f;   // The ball at the body end of a link
	// Which links are suspect, and the colours of the shafts and heads, are the work of rococo.apparel (Apparel::IsSuspectSkinLink, SkinLinkColour and SkinLinkHeadColour)

	void SetRodMaterial(Graphics::IRodTesselator& rod, RGBAb colour)
	{
		auto material = Graphics::MaterialVertexData::Untextured(colour, 0.1f);
		rod.SetMaterialBottom(material);
		rod.SetMaterialMiddle(material);
		rod.SetMaterialTop(material);
	}

	void EmitRod(Graphics::IRodTesselator& rod, Graphics::IMeshBuilder& mb, cr_m4x4 frame)
	{
		rod.TransformVertices(frame);
		Graphics::VertexTriangle t;
		while (rod.PopNextTriangle(t))
		{
			mb.AddTriangleEx(t);
		}
	}

	void AddLinkRod(Graphics::IRodTesselator& rod, Graphics::IMeshBuilder& mb, cr_vec3 a, cr_vec3 b, RGBAb colour)
	{
		Matrix4x4 frame = Matrix4x4::Identity();
		float length = 0;
		if (!Maths::TryGetFrameAlong(a, b, 0.0005f, frame, length)) return;
		rod.Clear();
		rod.UseSmoothNormals();
		rod.SetTubeCaps(false, false);
		SetRodMaterial(rod, colour);
		rod.SetOrigin(Vec3{ 0, 0, 0 });
		rod.AddTube(Metres{ length }, Metres{ LINK_RADIUS }, Metres{ LINK_RADIUS }, 4);
		EmitRod(rod, mb, frame);
	}

	void AddLinkBall(Graphics::IRodTesselator& rod, Graphics::IMeshBuilder& mb, cr_vec3 centre, RGBAb colour)
	{
		rod.Clear();
		rod.UseSmoothNormals();
		SetRodMaterial(rod, colour);
		rod.SetOrigin(Vec3{ 0, 0, -LINK_END_RADIUS });
		rod.AddSphere(Metres{ LINK_END_RADIUS }, 4, 5); // AddSphere throws unless nRings >= 4 and nDivs >= 3
		EmitRod(rod, mb, Matrix4x4::Translate(centre));
	}

	// Builds (or rebuilds) the mesh of rods and balls of the links, named meshName, into entityId, which is made if it is not active.
	// clothPositions are the cloth particles as drawn now, bodyPositions the body vertices as posed now, both in the same space
	void BuildMesh(
		Platform& platform,
		cstr meshName,
		ESkinLinkDebug linkDebugMode,
		const Tailor::SkinTransferDebugLink* debugLinks,
		int32 linkCount,
		const Vec3* clothPositions,
		int32 clothCount,
		const Vec3* bodyPositions,
		int32 bodyCount,
		const Maths::Triangulation::IndexTriangle* bodyTriangles,
		int32 bodyTriangleCount,
		Components::ROID& debugEntityId)
	{
		auto& rod = platform.tesselators.rod;
		auto& mb = platform.graphics.meshes;
		mb.Begin(to_fstring(meshName));
		int32 drawn = 0;
		size_t n = (size_t)min(max(linkCount, 0), max(clothCount, 0));
		for (size_t i = 0; linkDebugMode != ESkinLinkDebug::Off && i < n; i++)
		{
			const auto& link = debugLinks[i];
			if (link.bodyTriangleIndex == 0xFFFFFFFFu)
			{
				// Unmatched: there is no body point, so mark the cloth vertex with a black head and no shaft
				if (linkDebugMode == ESkinLinkDebug::SeamsAndSuspects && !link.isSeam && !Apparel::IsSuspectSkinLink(link)) continue;
				AddLinkBall(rod, mb, clothPositions[i], Apparel::SkinLinkUnmatchedHeadColour());
				drawn++;
				continue;
			}
			if (link.bodyTriangleIndex >= (uint32)max(bodyTriangleCount, 0)) continue;
			if (linkDebugMode == ESkinLinkDebug::SeamsAndSuspects && !link.isSeam && !Apparel::IsSuspectSkinLink(link)) continue;

			const auto& tri = bodyTriangles[link.bodyTriangleIndex];
			if (tri.a < 0 || tri.a >= bodyCount || tri.b < 0 || tri.b >= bodyCount || tri.c < 0 || tri.c >= bodyCount) continue;
			Vec3 bodyPoint = bodyPositions[(size_t)tri.a] * link.bodyBarycentric.x + bodyPositions[(size_t)tri.b] * link.bodyBarycentric.y + bodyPositions[(size_t)tri.c] * link.bodyBarycentric.z;
			RGBAb colour = Apparel::SkinLinkColour(link);
			AddLinkRod(rod, mb, clothPositions[i], bodyPoint, colour);
			AddLinkBall(rod, mb, bodyPoint, Apparel::SkinLinkHeadColour(link));
			drawn++;
		}
		rod.Clear();

		if (drawn == 0)
		{
			// A mesh needs triangles: a token sliver far under the floor
			Graphics::ObjectVertex v[3];
			for (int32 k = 0; k < 3; k++)
			{
				v[k].position = Vec3{ 0.001f * (float)k, 0, -100.0f };
				v[k].normal = Vec3{ 0, 0, 1 };
				v[k].uv = Vec2{ 0, 0 };
				v[k].material = Graphics::MaterialVertexData::Untextured(Apparel::SkinLinkOtherColour(), 0.1f);
			}
			mb.AddTriangle(v[0], v[1], v[2]);
		}

		mb.End(true, false);
		mb.SetShadowCasting(to_fstring(meshName), false);

		if (!debugEntityId || !platform.world.ECS.IsActive(debugEntityId))
		{
			debugEntityId = platform.world.ECS.NewROID();
			auto debugBody = Components::API::ForIBodyComponent::Add(debugEntityId);
			debugBody->SetModelMatrix(Matrix4x4::Identity());
			debugBody->SetScale(Vec3{ 1, 1, 1 });
			debugBody->SetMeshByName(to_fstring(meshName));
		}
	}

		void DestroyMesh(Platform& platform, Components::ROID& debugEntityId)
		{
			if (debugEntityId && platform.world.ECS.IsActive(debugEntityId))
			{
				platform.world.ECS.Deprecate(debugEntityId);
			}
			debugEntityId = Components::ROID();
		}
	}



	namespace ShirtWeave
	{
		cstr PixelShaderPath(EShirtWeave weave)
		{
			switch (weave)
			{
			case EShirtWeave::Twill:       return "!shaders/compiled/g.weave.twill.ps";
			case EShirtWeave::Herringbone: return "!shaders/compiled/g.weave.herringbone.ps";
			case EShirtWeave::Basket:      return "!shaders/compiled/g.weave.basket.ps";
			default:                       return "!shaders/compiled/g.weave.ps";
			}
		}

		bool IsShaderAvailable(Platform& platform, EShirtWeave weave)
		{
			try
			{
				platform.graphics.renderer.Shaders().CreatePixelShader(PixelShaderPath(weave));
				return true;
			}
			catch (IException&)
			{
				return false;
			}
		}
	}

	// The debug draws of the skinned shirt that the doll dresser of rococo.apparel.rendering owns: the skin links, the diagnostic overlay and the snapshot
	class SkinnedShirtDebug final : public ISkinnedShirtDebug
	{
		Apparel::IDollDresser* dresser = nullptr;
		ESkinLinkDebug linkDebugMode = ESkinLinkDebug::Off;
		Components::ROID debugEntityId;
		bool isDiagOverlay = false;
		Components::ROID diagOverlayEntityId;

		HString linkMesh; // <prefix>.shirt.skinlinks, with the stage's own prefix
		HString diagMesh; // <prefix>.shirt.diag

		bool IsShirtCreated() const
		{
			return dresser && (bool)dresser->ShirtEntityId();
		}

	public:
		SkinnedShirtDebug(cstr meshPrefix)
		{
			if (meshPrefix == nullptr || *meshPrefix == 0)
			{
				Throw(0, "CreateSkinnedShirtDebug: no mesh prefix was given. Give the stage's own prefix, such as animatrix.stage or animatrix.weapons");
			}
			Strings::Format(linkMesh, "%s.shirt.skinlinks", meshPrefix);
			Strings::Format(diagMesh, "%s.shirt.diag", meshPrefix);
		}

		void SetDollDresser(Apparel::IDollDresser* _dresser) override
		{
			dresser = _dresser;
		}

		void SetLinkDebugMode(ESkinLinkDebug mode) override
		{
			linkDebugMode = mode;
			if (linkDebugMode == ESkinLinkDebug::Off && IsShirtCreated())
			{
				auto shirtBody = Components::API::ForIBodyComponent::Get(dresser->ShirtEntityId());
				if (shirtBody) shirtBody->SetTransparency(0.0f);
			}
		}

		ESkinLinkDebug LinkDebugMode() const override { return linkDebugMode; }

		Components::ROID LinkDebugEntityId() const override
		{
			return linkDebugMode != ESkinLinkDebug::Off && IsShirtCreated() ? debugEntityId : Components::ROID();
		}

		void SetDiagOverlay(bool isOn) override
		{
			isDiagOverlay = isOn;
		}

		bool IsDiagOverlay() const override { return isDiagOverlay; }

		Components::ROID DiagOverlayEntityId() const override
		{
			return isDiagOverlay && IsShirtCreated() ? diagOverlayEntityId : Components::ROID();
		}

		void Update(Platform& platform, Components::ROID bodyId, const ShirtSettings& settings) override
		{
			UNUSED(settings);
			if (!IsShirtCreated())
			{
				// No shirt: the debug draws of the last shirt go
				SkinLinks::DestroyMesh(platform, debugEntityId);
				ShirtDiag::DestroyOverlayMesh(platform, diagOverlayEntityId);
				return;
			}
			if (!bodyId)
			{
				Throw(0, "ISkinnedShirtDebug::Update: the shirt is created, but no body entity was given to draw its debug draws from");
			}

			auto dollBody = Components::API::ForIBodyComponent::Get(bodyId);
			auto shirtBody = Components::API::ForIBodyComponent::Get(dresser->ShirtEntityId());
			if (shirtBody) shirtBody->SetTransparency(linkDebugMode != ESkinLinkDebug::Off ? SkinLinks::SHIRT_LINK_TRANSPARENCY : 0.0f);

			if (linkDebugMode != ESkinLinkDebug::Off || isDiagOverlay)
			{
				dresser->UpdateSkinnedShirtSkinLinks();
			}

			struct Inspector final : Apparel::ISkinnedShirtInspector
			{
				SkinnedShirtDebug& self;
				Platform& platform;
				Components::ROID bodyId;
				Inspector(SkinnedShirtDebug& _self, Platform& _platform, Components::ROID _bodyId) : self(_self), platform(_platform), bodyId(_bodyId) {}

				void OnSkinnedShirt(const Apparel::ISkinnedShirtGeometry& geometry) override
				{
					auto dollBody = Components::API::ForIBodyComponent::Get(bodyId);
					auto links = geometry.GetSkinLinkData();
					if (self.linkDebugMode != ESkinLinkDebug::Off && links.linkCount > 0)
					{
						SkinLinks::BuildMesh(platform, self.linkMesh.c_str(), self.linkDebugMode, links.links, links.linkCount, links.clothPositions, links.clothCount, links.bodyPositions, links.bodyCount, links.bodyTriangles, links.bodyTriangleCount, self.debugEntityId);
						auto debugBody = Components::API::ForIBodyComponent::Get(self.debugEntityId);
						if (debugBody)
						{
							debugBody->SetModelMatrix(dollBody ? dollBody->Model() : Matrix4x4::Identity());
							debugBody->SetScale(dollBody ? dollBody->Scale() : Vec3{ 1, 1, 1 });
						}
					}
					if (self.isDiagOverlay)
					{
						ShirtDiag::BuildSkinnedShirtOverlayMesh(platform, self.diagMesh.c_str(), geometry, self.diagOverlayEntityId);
						auto diagBody = Components::API::ForIBodyComponent::Get(self.diagOverlayEntityId);
						if (diagBody)
						{
							diagBody->SetModelMatrix(dollBody ? dollBody->Model() : Matrix4x4::Identity());
							diagBody->SetScale(dollBody ? dollBody->Scale() : Vec3{ 1, 1, 1 });
						}
					}
					else if (self.diagOverlayEntityId)
					{
						ShirtDiag::DestroyOverlayMesh(platform, self.diagOverlayEntityId);
					}
				}
			} inspector{ *this, platform, bodyId };

			if (!dresser->InspectSkinnedShirt(inspector))
			{
				SkinLinks::DestroyMesh(platform, debugEntityId);
				ShirtDiag::DestroyOverlayMesh(platform, diagOverlayEntityId);
			}
		}

		void Destroy(Platform& platform) override
		{
			SkinLinks::DestroyMesh(platform, debugEntityId);
			ShirtDiag::DestroyOverlayMesh(platform, diagOverlayEntityId);
		}

		bool DumpSnapshot(cstr dollName, const ShirtSettings& settings, OUT char* outPath, size_t outPathCapacity, OUT char* outError, size_t outErrorCapacity) const override
		{
			if (!IsShirtCreated())
			{
				if (outError && outErrorCapacity > 0) Strings::SafeFormat(outError, outErrorCapacity, "runner shirt is not active");
				return false;
			}
			struct SnapshotInspector final : Apparel::ISkinnedShirtInspector
			{
				const ShirtSettings& settings;
				int32 linkDebugMode;
				cstr dollName;
				char* outPath;
				size_t outPathCapacity;
				char* outError;
				size_t outErrorCapacity;
				bool ok = false;
				SnapshotInspector(const ShirtSettings& _settings, int32 _linkDebugMode, cstr _dollName, char* _outPath, size_t _outPathCapacity, char* _outError, size_t _outErrorCapacity)
					: settings(_settings), linkDebugMode(_linkDebugMode), dollName(_dollName), outPath(_outPath), outPathCapacity(_outPathCapacity), outError(_outError), outErrorCapacity(_outErrorCapacity) {}

				void OnSkinnedShirt(const Apparel::ISkinnedShirtGeometry& geometry) override
				{
					ok = ShirtDiag::WriteSkinnedShirtSnapshot(geometry, settings, linkDebugMode, dollName, outPath, outPathCapacity, outError, outErrorCapacity);
				}
			} inspector{ settings, (int32)linkDebugMode, dollName, outPath, outPathCapacity, outError, outErrorCapacity };

			if (!dresser->InspectSkinnedShirt(inspector))
			{
				if (outError && outErrorCapacity > 0) Strings::SafeFormat(outError, outErrorCapacity, "runner shirt is not active");
				return false;
			}
			return inspector.ok;
		}

		void Free() override
		{
			delete this;
		}
	};

	ISkinnedShirtDebug* CreateSkinnedShirtDebug(cstr meshPrefix)
	{
		return new SkinnedShirtDebug(meshPrefix);
	}
}
