// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The debug meaning of the shirt diagnostics of rococo.apparel, apart from the renderer:
//   - which skin links are suspect, and the colours of the skin link debug draw
//   - the shirt diagnostic overlay: which seam edges, pins and bad triangles are drawn, and in what colours, given to a caller-supplied sink that draws them
//   - the shirt snapshot: the diagnostic report and the body and shirt meshes, as SEXML written through a caller-supplied writer
// The caller builds the meshes, owns the overlay entity, and chooses where the snapshot file is written
#include <rococo.apparel.diagnostics.h>
#include <rococo.tailor.h>
#include <vector>

using namespace Rococo::Tailor;
using namespace Rococo::Maths::Physics;
using namespace Rococo::Maths::Triangulation;

namespace Rococo::Apparel
{
	namespace
	{
		constexpr float LONG_LINK_METRES = 0.03f;    // A link longer than this in the bind pose is drawn red, as are mismatched and fallback links
		const RGBAb LINK_TORSO_COLOUR{ 40, 220, 70, 255 };
		const RGBAb LINK_LEFT_ARM_COLOUR{ 50, 110, 255, 255 };
		const RGBAb LINK_RIGHT_ARM_COLOUR{ 220, 60, 230, 255 };
		const RGBAb LINK_SEAM_COLOUR{ 255, 220, 20, 255 };
		const RGBAb LINK_SUSPECT_COLOUR{ 255, 30, 30, 255 };
		const RGBAb LINK_OTHER_COLOUR{ 230, 230, 230, 255 };
		// Heads of red (suspect) links show the cause, in this priority: black = unmatched, orange = fallback, cyan = region mismatch, white = longer than 30 mm
		const RGBAb LINK_UNMATCHED_HEAD_COLOUR{ 20, 20, 20, 255 };
		const RGBAb LINK_FALLBACK_HEAD_COLOUR{ 255, 140, 0, 255 };
		const RGBAb LINK_MISMATCH_HEAD_COLOUR{ 0, 235, 255, 255 };
		const RGBAb LINK_LONG_HEAD_COLOUR{ 255, 255, 255, 255 };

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
			case EShirtSeamKind::Side:         colour = COLOUR_SIDE;     return true;
			case EShirtSeamKind::Underarm:     colour = COLOUR_UNDERARM; return true;
			case EShirtSeamKind::Princess:     colour = COLOUR_SHOULDER; return true;
			case EShirtSeamKind::FrontOpening: colour = COLOUR_NECKLINE; return true;
			default: return false;
			}
		}
	}

	bool IsSuspectSkinLink(const Tailor::SkinTransferDebugLink& link)
	{
		if (link.bodyTriangleIndex == 0xFFFFFFFFu || link.isFallback || link.linkDistance > LONG_LINK_METRES) return true;
		return (link.clothRegion & link.bodyRegion) == 0;
	}

	RGBAb SkinLinkColour(const Tailor::SkinTransferDebugLink& link)
	{
		if (IsSuspectSkinLink(link)) return LINK_SUSPECT_COLOUR;
		if (link.isSeam) return LINK_SEAM_COLOUR;
		if ((link.clothRegion & Tailor::BodyRegionMask::LeftArm) != 0) return LINK_LEFT_ARM_COLOUR;
		if ((link.clothRegion & Tailor::BodyRegionMask::RightArm) != 0) return LINK_RIGHT_ARM_COLOUR;
		if ((link.clothRegion & (Tailor::BodyRegionMask::Torso | Tailor::BodyRegionMask::Pelvis)) != 0) return LINK_TORSO_COLOUR;
		return LINK_OTHER_COLOUR;
	}

	// The ball at the body end of a link: for a suspect link the colour of its cause, otherwise the shaft colour
	RGBAb SkinLinkHeadColour(const Tailor::SkinTransferDebugLink& link)
	{
		if (link.bodyTriangleIndex == 0xFFFFFFFFu) return LINK_UNMATCHED_HEAD_COLOUR;
		if (!IsSuspectSkinLink(link)) return SkinLinkColour(link);
		if (link.isFallback) return LINK_FALLBACK_HEAD_COLOUR;
		if ((link.clothRegion & link.bodyRegion) == 0) return LINK_MISMATCH_HEAD_COLOUR;
		return LINK_LONG_HEAD_COLOUR;
	}

	RGBAb SkinLinkOtherColour()
	{
		return LINK_OTHER_COLOUR;
	}

	RGBAb SkinLinkUnmatchedHeadColour()
	{
		return LINK_UNMATCHED_HEAD_COLOUR;
	}

	namespace
	{
		void AddPinCross(IShirtOverlaySink& sink, cr_vec3 p)
		{
			sink.AddRod(p - Vec3{ PIN_CROSS_HALF, 0, 0 }, p + Vec3{ PIN_CROSS_HALF, 0, 0 }, PIN_CROSS_RADIUS, COLOUR_PIN);
			sink.AddRod(p - Vec3{ 0, PIN_CROSS_HALF, 0 }, p + Vec3{ 0, PIN_CROSS_HALF, 0 }, PIN_CROSS_RADIUS, COLOUR_PIN);
			sink.AddRod(p - Vec3{ 0, 0, PIN_CROSS_HALF }, p + Vec3{ 0, 0, PIN_CROSS_HALF }, PIN_CROSS_RADIUS, COLOUR_PIN);
		}

		void AddMeshVertices(IShirtSnapshotWriter& b, const Vec3* verts, int32 vertCount)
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

		void AddTriangle(IShirtSnapshotWriter& b, int32 a, int32 bi, int32 c)
		{
			b.AddDirective("Triangle");
			b.AddAtomicAttribute("A", a);
			b.AddAtomicAttribute("B", bi);
			b.AddAtomicAttribute("C", c);
			b.CloseDirective();
		}

		// Triangle indices are zero based
		void AddBodyMesh(IShirtSnapshotWriter& b, const Vec3* verts, int32 vertCount, const IndexTriangle* tris, int32 triCount)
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

		void AddShirtMesh(IShirtSnapshotWriter& b, const Vec3* verts, int32 vertCount, const ParticleTriangle* tris, int32 triCount, const int32* trianglePanels)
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

	RGBAb ShirtOverlayPinColour()
	{
		return COLOUR_PIN;
	}

	int32 DrawShirtOverlay(
		IShirtOverlaySink& sink,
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
		int32 bodyTriangleCount)
	{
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
				sink.AddRod(clothPositions[e.a], clothPositions[e.b], SEAM_ROD_RADIUS, colour);
				drawn++;
			}
		}

		// 2. Pinned vertex crosses
		if (pinnedFlags != nullptr)
		{
			for (int32 i = 0; i < particleCount; i++)
			{
				if (!pinnedFlags[i]) continue;
				AddPinCross(sink, clothPositions[i]);
				drawn++;
			}
		}

		// 3. Penetrating or inverted triangles in bright red
		if (clothTriangles != nullptr && triangleCount > 0 && bodyVertices != nullptr && bodyVertexCount > 0 && bodyTriangles != nullptr && bodyTriangleCount > 0)
		{
			GarmentDiagnosticsSummary summary;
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
				sink.AddOffsetTriangle(clothPositions[tri.a], clothPositions[tri.b], clothPositions[tri.c], BAD_TRI_OFFSET, COLOUR_BAD_TRI);
				drawn++;
			}
		}
	}

		return drawn;
	}

	void WriteShirtSnapshot(const ShirtSnapshotParams& params, IShirtSnapshotWriter& b, OUT ShirtSnapshotResult& result)
	{
		// Evaluate full diagnostics
		GarmentDiagnosticsSummary summary;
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
		b.AddDirective("ShirtDiag");
		// Version 2: the body and shirt meshes are stored in this file (BodyMesh and ShirtMesh), not in companion OBJ files
		b.AddAtomicAttribute("Version", 2);
		b.AddStringLiteral("Mode", params.modeName ? params.modeName : "unknown");
		b.AddStringLiteral("Doll", params.dollName ? params.dollName : "");

		b.AddDirective("Settings");
		b.AddAtomicAttribute("Narrowness", params.shirtSettings.fit);
		b.AddAtomicAttribute("LengthBelowWaist", params.shirtSettings.lengthBelowWaist);
		b.AddAtomicAttribute("SleeveLength", params.shirtSettings.sleeveLength);
		b.AddAtomicAttribute("UpperArmTaper", params.shirtSettings.upperArmTaper);
		b.AddAtomicAttribute("WristTaper", params.shirtSettings.wristTaper);
		b.AddAtomicAttribute("ClothStiffness", params.clothStiffness);
		b.AddAtomicAttribute("ClothDamping", params.clothDamping);
		b.AddAtomicAttribute("WindOn", params.isWindOn);
		b.AddAtomicAttribute("ShirtWindOn", params.isShirtWindOn);
		b.AddAtomicAttribute("SkinLinkDebug", params.skinLinkDebug);
		b.CloseDirective();

		b.AddDirective("Summary");
		b.AddAtomicAttribute("Particles", summary.particleCount);
		b.AddAtomicAttribute("Triangles", summary.triangleCount);
		b.AddAtomicAttribute("Pinned", summary.pinnedCount);
		b.AddAtomicAttribute("InsideParticles", summary.insideParticleCount);
		b.AddAtomicAttribute("PenetratingTriangles", summary.penetratingTriangleCount);
		b.AddAtomicAttribute("InvertedTriangles", summary.invertedTriangleCount);
		b.AddAtomicAttribute("DegenerateTriangles", summary.degenerateTriangleCount);
		b.AddAtomicAttribute("MaxPenetrationMm", summary.maxPenetrationDepth * 1000.0f);
		b.AddAtomicAttribute("WorstPenetrationParticle", summary.worstPenetrationParticle);
		b.AddVec3("WorstPenetrationPos", summary.worstPenetrationPos.x, summary.worstPenetrationPos.y, summary.worstPenetrationPos.z);
		b.AddAtomicAttribute("HemZ", summary.hemZ);
		b.AddAtomicAttribute("TopZ", summary.topZ);
		b.AddAtomicAttribute("WaistMonotonic", summary.isWaistMonotonic);
		b.AddAtomicAttribute("WaistReversalMm", summary.waistReversalMetres * 1000.0f);
		b.AddAtomicAttribute("LateFrameMaxMotionMm", summary.lateFrameMaxMotion * 1000.0f);
		b.CloseDirective();

		b.AddDirective("BodyFrame");
		b.AddVec3("Forward", params.bodyForward.x, params.bodyForward.y, params.bodyForward.z);
		b.AddVec3("Up", params.bodyUp.x, params.bodyUp.y, params.bodyUp.z);
		b.CloseDirective();

		b.AddDirective("BodyCapsules");
		for (int32 i = 0; i < params.capsuleCount; i++)
		{
			const auto& cap = params.capsules[i];
			b.AddDirective("Capsule");
			b.AddStringLiteral("Part", BodyPartName(cap.part));
			b.AddVec3("A", cap.a.x, cap.a.y, cap.a.z);
			b.AddVec3("B", cap.b.x, cap.b.y, cap.b.z);
			b.AddAtomicAttribute("Radius", cap.radius);
			b.CloseDirective();
		}
		b.CloseDirective();

		b.AddDirective("PinnedParticles");
		if (params.pinnedFlags != nullptr)
		{
			for (int32 i = 0; i < params.particleCount; i++)
			{
				if (!params.pinnedFlags[i]) continue;
				b.AddDirective("Pin");
				b.AddAtomicAttribute("Index", i);
				b.AddVec3("Pos", params.clothPositions[i].x, params.clothPositions[i].y, params.clothPositions[i].z);
				b.CloseDirective();
			}
		}
		b.CloseDirective();

		b.AddDirective("SeamEdges");
		if (params.seamEdges != nullptr)
		{
			for (int32 i = 0; i < params.seamEdgeCount; i++)
			{
				const auto& e = params.seamEdges[i];
				b.AddDirective("Edge");
				b.AddStringLiteral("Kind", ShirtSeamKindName(e.kind));
				b.AddStringLiteral("Panel", ShirtPanelName((EShirtPanel)e.panel));
				b.AddAtomicAttribute("A", e.a);
				b.AddAtomicAttribute("B", e.b);
				b.CloseDirective();
			}
		}
		b.CloseDirective();

		b.AddDirective("PenetratingParticles");
		for (int32 i = 0; i < params.particleCount; i++)
		{
			if (!pDiags[(size_t)i].isInside) continue;
			b.AddDirective("Particle");
			b.AddAtomicAttribute("Index", i);
			b.AddAtomicAttribute("DepthMm", pDiags[(size_t)i].penetrationDepth * 1000.0f);
			b.AddVec3("Pos", params.clothPositions[i].x, params.clothPositions[i].y, params.clothPositions[i].z);
			b.AddAtomicAttribute("Pinned", pDiags[(size_t)i].isPinned != 0);
			b.CloseDirective();
		}
		b.CloseDirective();

		b.AddDirective("InvertedTriangles");
		for (int32 t = 0; t < params.triangleCount; t++)
		{
			if (!tDiags[(size_t)t].isInverted) continue;
			int32 tp = params.trianglePanels != nullptr ? params.trianglePanels[t] : 0;
			const auto& tri = params.clothTriangles[t];
			b.AddDirective("Triangle");
			b.AddAtomicAttribute("Index", t);
			b.AddStringLiteral("Panel", ShirtPanelName((EShirtPanel)tp));
			b.AddAtomicAttribute("A", tri.a);
			b.AddAtomicAttribute("B", tri.b);
			b.AddAtomicAttribute("C", tri.c);
			b.AddAtomicAttribute("NormalDotBody", tDiags[(size_t)t].normalDotBody);
			b.CloseDirective();
		}
		b.CloseDirective();

		if (params.bodyVertices && params.bodyVertexCount > 0 && params.bodyTriangles && params.bodyTriangleCount > 0)
		{
			AddBodyMesh(b, params.bodyVertices, params.bodyVertexCount, params.bodyTriangles, params.bodyTriangleCount);
		}
		AddShirtMesh(b, params.clothPositions, params.particleCount, params.clothTriangles, params.triangleCount, params.trianglePanels);

		b.CloseDirective();

		result.insideParticleCount = summary.insideParticleCount;
		result.invertedTriangleCount = summary.invertedTriangleCount;
		result.maxPenetrationDepth = summary.maxPenetrationDepth;
	}
}
