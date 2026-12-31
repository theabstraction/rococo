// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Tailoring diagnostic helpers for rococo.animatrix: the renderer and file side of the shirt diagnostics.
// Which seam edges, pins and bad triangles the overlay draws, in what colours, and the SEXML of the snapshot, are the work of rococo.apparel (rococo.apparel.diagnostics.cpp).
//   - WriteSnapshot: dumps the posed body collider, the settled/skinned shirt (grouped by panel) and the diagnostic report as one SEXML file (animatrix.cloth.dump.sexml)
//   - BuildOverlayMesh: draws colour-coded seam edges, pinned vertex crosses, and bright red penetrating/inverted triangles
#include "animatrix.impl.h"
#include <rococo.apparel.shirt.h>
#include <rococo.apparel.diagnostics.h>
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <rococo.sexml.h>
#include <rococo.strings.h>
#include <rococo.io.h>
#include <components/rococo.ecs.h>
#include <components/rococo.components.body.h>
#include <stdlib.h>

using namespace Rococo;
using namespace Rococo::Strings;
using namespace Rococo::Sex::SEXML;
using namespace Rococo::Tailor;
using namespace Rococo::Maths::Physics;
using namespace Rococo::Maths::Triangulation;

namespace Rococo::Animatrix::ShirtDiag
{
	namespace
	{
		void SetRodColour(Graphics::IRodTesselator& rod, RGBAb colour)
		{
			auto mat = Graphics::MaterialVertexData::Untextured(colour, 0.1f);
			rod.SetMaterialBottom(mat);
			rod.SetMaterialMiddle(mat);
			rod.SetMaterialTop(mat);
		}

		void AddDiagRod(Graphics::IRodTesselator& rod, Graphics::IMeshBuilder& mb, cr_vec3 a, cr_vec3 b, float radius, RGBAb colour)
		{
			Matrix4x4 frame = Matrix4x4::Identity();
			float len = 0.0f;
			if (!Maths::TryGetFrameAlong(a, b, 0.0005f, frame, len)) return;
			rod.Clear();
			rod.UseSmoothNormals();
			rod.SetTubeCaps(false, false);
			SetRodColour(rod, colour);
			rod.SetOrigin(Vec3{ 0, 0, 0 });
			rod.AddTube(Metres{ len }, Metres{ radius }, Metres{ radius }, 4);
			rod.TransformVertices(frame);
			Graphics::VertexTriangle t;
			while (rod.PopNextTriangle(t))
			{
				mb.AddTriangleEx(t);
			}
		}

		void AddHighlightedTriangle(Graphics::IMeshBuilder& mb, cr_vec3 a, cr_vec3 b, cr_vec3 c, float offset, RGBAb colour)
		{
			Vec3 crossN = Cross(b - a, c - a);
			float len = Length(crossN);
			Vec3 n = len > 1.0e-10f ? crossN * (1.0f / len) : Vec3{ 0, 0, 1 };
			Vec3 off = n * offset;
			auto mat = Graphics::MaterialVertexData::Untextured(colour, 0.05f);

			Graphics::ObjectVertex vf[3];
			vf[0].position = a + off; vf[0].normal = n; vf[0].uv = Vec2{ 0, 0 }; vf[0].material = mat;
			vf[1].position = b + off; vf[1].normal = n; vf[1].uv = Vec2{ 1, 0 }; vf[1].material = mat;
			vf[2].position = c + off; vf[2].normal = n; vf[2].uv = Vec2{ 0, 1 }; vf[2].material = mat;
			mb.AddTriangle(vf[0], vf[1], vf[2]);

			Vec3 negN = n * -1.0f;
			Graphics::ObjectVertex vb[3];
			vb[0].position = a - off; vb[0].normal = negN; vb[0].uv = Vec2{ 0, 0 }; vb[0].material = mat;
			vb[1].position = c - off; vb[1].normal = negN; vb[1].uv = Vec2{ 0, 1 }; vb[1].material = mat;
			vb[2].position = b - off; vb[2].normal = negN; vb[2].uv = Vec2{ 1, 0 }; vb[2].material = mat;
			mb.AddTriangle(vb[0], vb[1], vb[2]);
		}

		// Draws the overlay of rococo.apparel on the rod tesselator and the mesh builder
		struct OverlaySink final : Apparel::IShirtOverlaySink
		{
			Graphics::IRodTesselator& rod;
			Graphics::IMeshBuilder& mb;
			OverlaySink(Graphics::IRodTesselator& rod, Graphics::IMeshBuilder& mb) : rod(rod), mb(mb) {}

			void AddRod(cr_vec3 a, cr_vec3 b, float radius, RGBAb colour) override
			{
				AddDiagRod(rod, mb, a, b, radius, colour);
			}

			void AddOffsetTriangle(cr_vec3 a, cr_vec3 b, cr_vec3 c, float offset, RGBAb colour) override
			{
				AddHighlightedTriangle(mb, a, b, c, offset, colour);
			}
		};

		// Writes the snapshot SEXML of rococo.apparel to the SEXML builder
		struct SnapshotWriter final : Apparel::IShirtSnapshotWriter
		{
			ISEXMLBuilder& b;
			SnapshotWriter(ISEXMLBuilder& b) : b(b) {}

			void AddDirective(cstr name) override { b.AddDirective(name); }
			void CloseDirective() override { b.CloseDirective(); }
			void AddAtomicAttribute(cstr name, int32 value) override { b.AddAtomicAttribute(name, value); }
			void AddAtomicAttribute(cstr name, bool value) override { b.AddAtomicAttribute(name, value); }
			void AddAtomicAttribute(cstr name, float value) override { b.AddAtomicAttribute(name, value); }
			void AddStringLiteral(cstr name, cstr value) override { b.AddStringLiteral(name, value); }
			void AddVec3(cstr name, double x, double y, double z) override { b.AddVec3(name, x, y, z); }
		};
	}

	bool WriteSnapshot(
		const SnapshotParams& params,
		OUT char* outPath,
		size_t outPathCapacity,
		OUT char* outError,
		size_t outErrorCapacity)
	{
		if (outPath && outPathCapacity > 0) outPath[0] = 0;
		if (outError && outErrorCapacity > 0) outError[0] = 0;

		if (params.clothPositions == nullptr || params.particleCount <= 0 || params.clothTriangles == nullptr || params.triangleCount <= 0)
		{
			if (outError && outErrorCapacity > 0) SafeFormat(outError, outErrorCapacity, "no active shirt mesh to dump");
			return false;
		}

		cstr dumpDir = "animatrix_shirt_dump";
		try
		{
			U8FilePath dumpFolder;
			Assign(dumpFolder, dumpDir);
			IO::CreateDirectoryFolder(dumpFolder);
		}
		catch (IException& ex)
		{
			if (outError && outErrorCapacity > 0) SafeFormat(outError, outErrorCapacity, "%s", ex.Message());
			return false;
		}

		char fullDir[512] = { 0 };
		if (_fullpath(fullDir, dumpDir, sizeof fullDir) == nullptr)
		{
			SafeFormat(fullDir, "%s", dumpDir);
		}

		char sexmlPath[600] = { 0 };
		SafeFormat(sexmlPath, "%s\\animatrix.cloth.dump.sexml", fullDir);

		AutoFree<IDynamicStringBuilder> dsb = CreateDynamicStringBuilder(64_kilobytes);
		AutoFree<ISEXMLBuilder> b = CreateSEXMLBuilder(dsb->Builder(), false);
		SnapshotWriter writer(*b);
		Apparel::ShirtSnapshotParams sp;
		sp.modeName = params.modeName;
		sp.dollName = params.dollName;
		sp.shirtSettings = params.shirtSettings;
		sp.clothStiffness = params.clothStiffness;
		sp.clothDamping = params.clothDamping;
		sp.isWindOn = params.isWindOn;
		sp.isShirtWindOn = params.isShirtWindOn;
		sp.skinLinkDebug = params.skinLinkDebug;
		sp.bodyForward = params.bodyForward;
		sp.bodyUp = params.bodyUp;
		sp.capsules = params.capsules;
		sp.capsuleCount = params.capsuleCount;
		sp.clothPositions = params.clothPositions;
		sp.prevClothPositions = params.prevClothPositions;
		sp.particleCount = params.particleCount;
		sp.clothTriangles = params.clothTriangles;
		sp.triangleCount = params.triangleCount;
		sp.pinnedFlags = params.pinnedFlags;
		sp.trianglePanels = params.trianglePanels;
		sp.seamEdges = params.seamEdges;
		sp.seamEdgeCount = params.seamEdgeCount;
		sp.bodyVertices = params.bodyVertices;
		sp.bodyVertexCount = params.bodyVertexCount;
		sp.bodyTriangles = params.bodyTriangles;
		sp.bodyTriangleCount = params.bodyTriangleCount;
		Apparel::ShirtSnapshotResult result;
		Apparel::WriteShirtSnapshot(sp, writer, OUT result);

		b->ValidateClosed();

		try
		{
			fstring text = *dsb->Builder();
			IO::SaveBinaryFile(sexmlPath, (const uint8*)text.buffer, (size_t)text.length);
		}
		catch (IException& ex)
		{
			if (outError && outErrorCapacity > 0) SafeFormat(outError, outErrorCapacity, "%s", ex.Message());
			return false;
		}

		if (outPath && outPathCapacity > 0)
		{
			SafeFormat(outPath, outPathCapacity, "%s (inside %d, inv %d, maxPen %.1f mm)",
				sexmlPath, result.insideParticleCount, result.invertedTriangleCount, result.maxPenetrationDepth * 1000.0f);
		}
		return true;
	}

	void BuildOverlayMesh(
		Platform& platform,
		cstr meshName,
		const Vec3* clothPositions,
		int32 particleCount,
		const ParticleTriangle* clothTriangles,
		int32 triangleCount,
		const uint8* pinnedFlags,
		const int32* trianglePanels,
		const ShirtSeamEdge* seamEdges,
		int32 seamEdgeCount,
		const Vec3* bodyVertices,
		int32 bodyVertexCount,
		const IndexTriangle* bodyTriangles,
		int32 bodyTriangleCount,
		Components::ROID& overlayEntityId)
	{
		auto& rod = platform.tesselators.rod;
		auto& mb = platform.graphics.meshes;
		mb.Begin(to_fstring(meshName));

		OverlaySink sink(rod, mb);
		int32 drawn = Apparel::DrawShirtOverlay(
			sink,
			clothPositions,
			particleCount,
			clothTriangles,
			triangleCount,
			pinnedFlags,
			trianglePanels,
			seamEdges,
			seamEdgeCount,
			bodyVertices,
			bodyVertexCount,
			bodyTriangles,
			bodyTriangleCount);

		rod.Clear();

		if (drawn == 0)
		{
			Graphics::ObjectVertex v[3];
			for (int32 k = 0; k < 3; k++)
			{
				v[k].position = Vec3{ 0.001f * (float)k, 0, -100.0f };
				v[k].normal = Vec3{ 0, 0, 1 };
				v[k].uv = Vec2{ 0, 0 };
				v[k].material = Graphics::MaterialVertexData::Untextured(Apparel::ShirtOverlayPinColour(), 0.1f);
			}
			mb.AddTriangle(v[0], v[1], v[2]);
		}

		mb.End(true, false);
		mb.SetShadowCasting(to_fstring(meshName), false);

		if (!overlayEntityId || !platform.world.ECS.IsActive(overlayEntityId))
		{
			overlayEntityId = platform.world.ECS.NewROID();
			auto overlayBody = Components::API::ForIBodyComponent::Add(overlayEntityId);
			overlayBody->SetModelMatrix(Matrix4x4::Identity());
			overlayBody->SetScale(Vec3{ 1, 1, 1 });
			overlayBody->SetMeshByName(to_fstring(meshName));
		}
	}

	void DestroyOverlayMesh(Platform& platform, Components::ROID& overlayEntityId)
	{
		if (overlayEntityId && platform.world.ECS.IsActive(overlayEntityId))
		{
			platform.world.ECS.Deprecate(overlayEntityId);
		}
		overlayEntityId = Components::ROID();
	}


	bool WriteSkinnedShirtSnapshot(
		const Apparel::ISkinnedShirtGeometry& shirt,
		const ShirtSettings& settings,
		int32 skinLinkDebug,
		cstr dollName,
		OUT char* outPath,
		size_t outPathCapacity,
		OUT char* outError,
		size_t outErrorCapacity)
	{
		Apparel::ShirtCloth cloth;
		if (!shirt.GetClothData(OUT cloth))
		{
			if (outError && outErrorCapacity > 0) Strings::SafeFormat(outError, outErrorCapacity, "runner shirt is not active");
			return false;
		}
		auto links = shirt.GetSkinLinkData();
		SnapshotParams sp;
		sp.modeName = "skinned";
		sp.dollName = dollName ? dollName : "";
		sp.shirtSettings = settings;
		sp.clothStiffness = 0.35f;
		sp.clothDamping = 0.45f;
		sp.skinLinkDebug = skinLinkDebug;
		sp.bodyForward = cloth.bodyForward;
		sp.bodyUp = cloth.bodyUp;
		sp.capsules = cloth.capsules;
		sp.capsuleCount = cloth.capsuleCount;
		sp.clothPositions = cloth.particles;
		sp.particleCount = cloth.particleCount;
		sp.clothTriangles = cloth.triangles;
		sp.triangleCount = cloth.triangleCount;
		sp.pinnedFlags = cloth.pinnedFlags;
		sp.trianglePanels = cloth.trianglePanels;
		sp.seamEdges = cloth.seamEdges;
		sp.seamEdgeCount = cloth.seamEdgeCount;
		sp.bodyVertices = links.bodyPositions;
		sp.bodyVertexCount = links.bodyCount;
		sp.bodyTriangles = links.bodyTriangles;
		sp.bodyTriangleCount = links.bodyTriangleCount;
		return WriteSnapshot(sp, outPath, outPathCapacity, outError, outErrorCapacity);
	}

	void BuildSkinnedShirtOverlayMesh(Platform& platform, cstr meshName, const Apparel::ISkinnedShirtGeometry& shirt, Components::ROID& overlayEntityId)
	{
		Apparel::ShirtCloth cloth;
		shirt.GetClothData(OUT cloth);
		auto links = shirt.GetSkinLinkData();
		BuildOverlayMesh(
			platform, meshName,
			links.clothPositions, links.clothCount,
			cloth.triangles, cloth.triangleCount,
			cloth.pinnedFlags, cloth.trianglePanels,
			cloth.seamEdges, cloth.seamEdgeCount,
			links.bodyPositions, links.bodyCount,
			links.bodyTriangles, links.bodyTriangleCount,
			overlayEntityId);
	}
}
