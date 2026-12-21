// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Tailoring diagnostic helpers for rococo.animatrix:
//   - WriteSnapshot: dumps the posed body collider, the settled/skinned shirt (grouped by panel) and the diagnostic report as one SEXML file (animatrix.cloth.dump.sexml)
//   - BuildOverlayMesh: draws colour-coded seam edges, pinned vertex crosses, and bright red penetrating/inverted triangles
#include "animatrix.impl.h"
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <rococo.sexml.h>
#include <rococo.strings.h>
#include <rococo.io.h>
#include <components/rococo.ecs.h>
#include <components/rococo.components.body.h>
#include <vector>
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
		constexpr float SEAM_ROD_RADIUS = 0.0018f;
		constexpr float PIN_CROSS_HALF = 0.0065f;
		constexpr float PIN_CROSS_RADIUS = 0.0011f;
		constexpr float BAD_TRI_OFFSET = 0.0012f;

		const RGBAb COLOUR_NECKLINE{ 0, 245, 255, 255 };     // Cyan
		const RGBAb COLOUR_SHOULDER{ 255, 235, 0, 255 };     // Yellow
		const RGBAb COLOUR_ARMHOLE{ 255, 45, 235, 255 };     // Magenta
		const RGBAb COLOUR_SIDE{ 40, 240, 75, 255 };         // Green
		const RGBAb COLOUR_UNDERARM{ 255, 145, 20, 255 };    // Orange
		const RGBAb COLOUR_PIN{ 255, 255, 255, 255 };        // Bright white crosses
		const RGBAb COLOUR_BAD_TRI{ 255, 25, 25, 255 };      // Bright red penetrating/inverted triangles

		cstr BodyPartName(ETailorBodyPart part)
		{
			switch (part)
			{
			case ETailorBodyPart::Pelvis:   return "Pelvis";
			case ETailorBodyPart::Torso:    return "Torso";
			case ETailorBodyPart::Head:     return "Head";
			case ETailorBodyPart::UpperArm: return "UpperArm";
			case ETailorBodyPart::Forearm:  return "Forearm";
			case ETailorBodyPart::Thigh:    return "Thigh";
			case ETailorBodyPart::Shin:     return "Shin";
			default:                        return "Other";
			}
		}

		bool TrySeamColour(EShirtSeamKind kind, OUT RGBAb& colour)
		{
			switch (kind)
			{
			case EShirtSeamKind::Neckline: colour = COLOUR_NECKLINE; return true;
			case EShirtSeamKind::Shoulder: colour = COLOUR_SHOULDER; return true;
			case EShirtSeamKind::Armhole:  colour = COLOUR_ARMHOLE;  return true;
			case EShirtSeamKind::Side:     colour = COLOUR_SIDE;     return true;
			case EShirtSeamKind::Underarm: colour = COLOUR_UNDERARM; return true;
			default: return false;
			}
		}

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

		void AddPinCross(Graphics::IRodTesselator& rod, Graphics::IMeshBuilder& mb, cr_vec3 p)
		{
			AddDiagRod(rod, mb, p - Vec3{ PIN_CROSS_HALF, 0, 0 }, p + Vec3{ PIN_CROSS_HALF, 0, 0 }, PIN_CROSS_RADIUS, COLOUR_PIN);
			AddDiagRod(rod, mb, p - Vec3{ 0, PIN_CROSS_HALF, 0 }, p + Vec3{ 0, PIN_CROSS_HALF, 0 }, PIN_CROSS_RADIUS, COLOUR_PIN);
			AddDiagRod(rod, mb, p - Vec3{ 0, 0, PIN_CROSS_HALF }, p + Vec3{ 0, 0, PIN_CROSS_HALF }, PIN_CROSS_RADIUS, COLOUR_PIN);
		}

		void AddHighlightedTriangle(Graphics::IMeshBuilder& mb, cr_vec3 a, cr_vec3 b, cr_vec3 c, RGBAb colour)
		{
			Vec3 crossN = Cross(b - a, c - a);
			float len = Length(crossN);
			Vec3 n = len > 1.0e-10f ? crossN * (1.0f / len) : Vec3{ 0, 0, 1 };
			Vec3 off = n * BAD_TRI_OFFSET;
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

		void AddMeshVertices(ISEXMLBuilder& b, const Vec3* verts, int32 vertCount)
		{
			b.AddDirective("Vertices");
			for (int32 i = 0; i < vertCount; i++)
			{
				b.AddDirective("Vertex");
				b.AddVec3("P", verts[i].x, verts[i].y, verts[i].z);
				b.CloseDirective();
			}
			b.CloseDirective();
		}

		void AddTriangle(ISEXMLBuilder& b, int32 a, int32 bi, int32 c)
		{
			b.AddDirective("Triangle");
			b.AddAtomicAttribute("A", a);
			b.AddAtomicAttribute("B", bi);
			b.AddAtomicAttribute("C", c);
			b.CloseDirective();
		}

		// Triangle indices are zero based
		void AddBodyMesh(ISEXMLBuilder& b, const Vec3* verts, int32 vertCount, const IndexTriangle* tris, int32 triCount)
		{
			b.AddDirective("BodyMesh");
			AddMeshVertices(b, verts, vertCount);
			b.AddDirective("Triangles");
			for (int32 t = 0; t < triCount; t++)
			{
				AddTriangle(b, tris[t].a, tris[t].b, tris[t].c);
			}
			b.CloseDirective();
			b.CloseDirective();
		}

		void AddShirtMesh(ISEXMLBuilder& b, const Vec3* verts, int32 vertCount, const ParticleTriangle* tris, int32 triCount, const int32* trianglePanels)
		{
			b.AddDirective("ShirtMesh");
			AddMeshVertices(b, verts, vertCount);
			for (int32 panel = 0; panel < 4; panel++)
			{
				b.AddDirective("Panel");
				b.AddStringLiteral("Name", ShirtPanelName((EShirtPanel)panel));
				for (int32 t = 0; t < triCount; t++)
				{
					int32 tp = trianglePanels != nullptr ? trianglePanels[t] : 0;
					if (tp != panel) continue;
					AddTriangle(b, tris[t].a, tris[t].b, tris[t].c);
				}
				b.CloseDirective();
			}
			b.CloseDirective();
		}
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

		// Evaluate full diagnostics
		GarmentDiagSummary summary;
		std::vector<GarmentParticleDiag> pDiags((size_t)params.particleCount);
		std::vector<GarmentTriangleDiag> tDiags((size_t)params.triangleCount);
		EvaluateGarmentDiagnostics(
			params.clothPositions,
			params.particleCount,
			params.clothTriangles,
			params.triangleCount,
			params.bodyVertices,
			params.bodyVertexCount,
			params.bodyTriangles,
			params.bodyTriangleCount,
			params.pinnedFlags,
			params.trianglePanels,
			params.prevClothPositions,
			summary,
			pDiags.data(),
			tDiags.data());

		// Build human-readable SEXML report
		AutoFree<IDynamicStringBuilder> dsb = CreateDynamicStringBuilder(64_kilobytes);
		AutoFree<ISEXMLBuilder> b = CreateSEXMLBuilder(dsb->Builder(), false);

		b->AddDirective("ShirtDiag");
		// Version 2: the body and shirt meshes are stored in this file (BodyMesh and ShirtMesh), not in companion OBJ files
		b->AddAtomicAttribute("Version", 2);
		b->AddStringLiteral("Mode", params.modeName ? params.modeName : "unknown");
		b->AddStringLiteral("Doll", params.dollName ? params.dollName : "");

		b->AddDirective("Settings");
		b->AddAtomicAttribute("Narrowness", params.shirtSettings.narrowness);
		b->AddAtomicAttribute("LengthBelowWaist", params.shirtSettings.lengthBelowWaist);
		b->AddAtomicAttribute("SleeveLength", params.shirtSettings.sleeveLength);
		b->AddAtomicAttribute("UpperArmTaper", params.shirtSettings.upperArmTaper);
		b->AddAtomicAttribute("WristTaper", params.shirtSettings.wristTaper);
		b->AddAtomicAttribute("ClothStiffness", params.clothStiffness);
		b->AddAtomicAttribute("ClothDamping", params.clothDamping);
		b->AddAtomicAttribute("WindOn", params.isWindOn);
		b->AddAtomicAttribute("ShirtWindOn", params.isShirtWindOn);
		b->AddAtomicAttribute("SkinLinkDebug", params.skinLinkDebug);
		b->CloseDirective();

		b->AddDirective("Summary");
		b->AddAtomicAttribute("Particles", summary.particleCount);
		b->AddAtomicAttribute("Triangles", summary.triangleCount);
		b->AddAtomicAttribute("Pinned", summary.pinnedCount);
		b->AddAtomicAttribute("InsideParticles", summary.insideParticleCount);
		b->AddAtomicAttribute("PenetratingTriangles", summary.penetratingTriangleCount);
		b->AddAtomicAttribute("InvertedTriangles", summary.invertedTriangleCount);
		b->AddAtomicAttribute("DegenerateTriangles", summary.degenerateTriangleCount);
		b->AddAtomicAttribute("MaxPenetrationMm", summary.maxPenetrationDepth * 1000.0f);
		b->AddAtomicAttribute("WorstPenetrationParticle", summary.worstPenetrationParticle);
		b->AddVec3("WorstPenetrationPos", summary.worstPenetrationPos.x, summary.worstPenetrationPos.y, summary.worstPenetrationPos.z);
		b->AddAtomicAttribute("HemZ", summary.hemZ);
		b->AddAtomicAttribute("TopZ", summary.topZ);
		b->AddAtomicAttribute("WaistMonotonic", summary.isWaistMonotonic);
		b->AddAtomicAttribute("WaistReversalMm", summary.waistReversalMetres * 1000.0f);
		b->AddAtomicAttribute("LateFrameMaxMotionMm", summary.lateFrameMaxMotion * 1000.0f);
		b->CloseDirective();

		b->AddDirective("BodyFrame");
		b->AddVec3("Forward", params.bodyForward.x, params.bodyForward.y, params.bodyForward.z);
		b->AddVec3("Up", params.bodyUp.x, params.bodyUp.y, params.bodyUp.z);
		b->CloseDirective();

		b->AddDirective("BodyCapsules");
		for (int32 i = 0; i < params.capsuleCount; i++)
		{
			const auto& cap = params.capsules[i];
			b->AddDirective("Capsule");
			b->AddStringLiteral("Part", BodyPartName(cap.part));
			b->AddVec3("A", cap.a.x, cap.a.y, cap.a.z);
			b->AddVec3("B", cap.b.x, cap.b.y, cap.b.z);
			b->AddAtomicAttribute("Radius", cap.radius);
			b->CloseDirective();
		}
		b->CloseDirective();

		b->AddDirective("PinnedParticles");
		if (params.pinnedFlags != nullptr)
		{
			for (int32 i = 0; i < params.particleCount; i++)
			{
				if (!params.pinnedFlags[i]) continue;
				b->AddDirective("Pin");
				b->AddAtomicAttribute("Index", i);
				b->AddVec3("Pos", params.clothPositions[i].x, params.clothPositions[i].y, params.clothPositions[i].z);
				b->CloseDirective();
			}
		}
		b->CloseDirective();

		b->AddDirective("SeamEdges");
		if (params.seamEdges != nullptr)
		{
			for (int32 i = 0; i < params.seamEdgeCount; i++)
			{
				const auto& e = params.seamEdges[i];
				b->AddDirective("Edge");
				b->AddStringLiteral("Kind", ShirtSeamKindName(e.kind));
				b->AddStringLiteral("Panel", ShirtPanelName((EShirtPanel)e.panel));
				b->AddAtomicAttribute("A", e.a);
				b->AddAtomicAttribute("B", e.b);
				b->CloseDirective();
			}
		}
		b->CloseDirective();

		b->AddDirective("PenetratingParticles");
		for (int32 i = 0; i < params.particleCount; i++)
		{
			if (!pDiags[(size_t)i].isInside) continue;
			b->AddDirective("Particle");
			b->AddAtomicAttribute("Index", i);
			b->AddAtomicAttribute("DepthMm", pDiags[(size_t)i].penetrationDepth * 1000.0f);
			b->AddVec3("Pos", params.clothPositions[i].x, params.clothPositions[i].y, params.clothPositions[i].z);
			b->AddAtomicAttribute("Pinned", pDiags[(size_t)i].isPinned != 0);
			b->CloseDirective();
		}
		b->CloseDirective();

		b->AddDirective("InvertedTriangles");
		for (int32 t = 0; t < params.triangleCount; t++)
		{
			if (!tDiags[(size_t)t].isInverted) continue;
			int32 tp = params.trianglePanels != nullptr ? params.trianglePanels[t] : 0;
			const auto& tri = params.clothTriangles[t];
			b->AddDirective("Triangle");
			b->AddAtomicAttribute("Index", t);
			b->AddStringLiteral("Panel", ShirtPanelName((EShirtPanel)tp));
			b->AddAtomicAttribute("A", tri.a);
			b->AddAtomicAttribute("B", tri.b);
			b->AddAtomicAttribute("C", tri.c);
			b->AddAtomicAttribute("NormalDotBody", tDiags[(size_t)t].normalDotBody);
			b->CloseDirective();
		}
		b->CloseDirective();

		if (params.bodyVertices && params.bodyVertexCount > 0 && params.bodyTriangles && params.bodyTriangleCount > 0)
		{
			AddBodyMesh(*b, params.bodyVertices, params.bodyVertexCount, params.bodyTriangles, params.bodyTriangleCount);
		}
		AddShirtMesh(*b, params.clothPositions, params.particleCount, params.clothTriangles, params.triangleCount, params.trianglePanels);

		b->CloseDirective();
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
				sexmlPath, summary.insideParticleCount, summary.invertedTriangleCount, summary.maxPenetrationDepth * 1000.0f);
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

		int32 drawn = 0;

		if (clothPositions != nullptr && particleCount > 0)
		{
			// 1. Colour-coded seam edges
			if (seamEdges != nullptr && seamEdgeCount > 0)
			{
				for (int32 i = 0; i < seamEdgeCount; i++)
				{
					const auto& e = seamEdges[i];
					if (e.a < 0 || e.a >= particleCount || e.b < 0 || e.b >= particleCount) continue;
					RGBAb colour{ 255, 255, 255, 255 };
					if (!TrySeamColour(e.kind, colour)) continue;
					AddDiagRod(rod, mb, clothPositions[e.a], clothPositions[e.b], SEAM_ROD_RADIUS, colour);
					drawn++;
				}
			}

			// 2. Pinned vertex crosses
			if (pinnedFlags != nullptr)
			{
				for (int32 i = 0; i < particleCount; i++)
				{
					if (!pinnedFlags[i]) continue;
					AddPinCross(rod, mb, clothPositions[i]);
					drawn++;
				}
			}

			// 3. Penetrating or inverted triangles in bright red
			if (clothTriangles != nullptr && triangleCount > 0 && bodyVertices != nullptr && bodyVertexCount > 0 && bodyTriangles != nullptr && bodyTriangleCount > 0)
			{
				GarmentDiagSummary summary;
				std::vector<GarmentTriangleDiag> tDiags((size_t)triangleCount);
				EvaluateGarmentDiagnostics(
					clothPositions,
					particleCount,
					clothTriangles,
					triangleCount,
					bodyVertices,
					bodyVertexCount,
					bodyTriangles,
					bodyTriangleCount,
					pinnedFlags,
					trianglePanels,
					nullptr,
					summary,
					nullptr,
					tDiags.data());

				for (int32 t = 0; t < triangleCount; t++)
				{
					if (!tDiags[(size_t)t].isPenetrating && !tDiags[(size_t)t].isInverted) continue;
					const auto& tri = clothTriangles[t];
					if (tri.a < 0 || tri.a >= particleCount || tri.b < 0 || tri.b >= particleCount || tri.c < 0 || tri.c >= particleCount) continue;
					AddHighlightedTriangle(mb, clothPositions[tri.a], clothPositions[tri.b], clothPositions[tri.c], COLOUR_BAD_TRI);
					drawn++;
				}
			}
		}

		rod.Clear();

		if (drawn == 0)
		{
			Graphics::ObjectVertex v[3];
			for (int32 k = 0; k < 3; k++)
			{
				v[k].position = Vec3{ 0.001f * (float)k, 0, -100.0f };
				v[k].normal = Vec3{ 0, 0, 1 };
				v[k].uv = Vec2{ 0, 0 };
				v[k].material = Graphics::MaterialVertexData::Untextured(COLOUR_PIN, 0.1f);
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
		Apparel::ShirtClothData cloth;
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

	void BuildSkinnedShirtOverlayMesh(Platform& platform, cstr meshName, Apparel::ISkinnedShirtGeometry& shirt, Components::ROID& overlayEntityId)
	{
		Apparel::ShirtClothData cloth;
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
