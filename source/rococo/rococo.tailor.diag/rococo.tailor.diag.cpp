// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Headless C++ tailoring diagnostic CLI (rococo.tailor.diag.exe):
//   --inspect  <dir-or-sexml>   Reads animatrix.cloth.dump.sexml (which holds the body and shirt meshes) and prints penetration hotspots, inverted triangles and seam kinks.
//   --simulate <dir-or-sexml>   Runs rococo.tailor on the body collider in a dump across all 6 presets (Tee, Crop, Long, Fitted, Loose, Max) and prints a summary table.
//                               Options: --preset <all|tee|crop|long|fitted|loose|max> --frames <N> --damping <D> --out <dir>
#include <rococo.tailor.h>
#include <rococo.mplat.h>
#include <rococo.sexml.h>
#include <rococo.strings.h>
#include <rococo.io.h>
#include <vector>
#include <algorithm>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <float.h>

using namespace Rococo;
using namespace Rococo::Tailor;
using namespace Rococo::Graphics;
using namespace Rococo::Sex::SEXML;
using namespace Rococo::Strings;
using namespace Rococo::Maths::Physics;
using namespace Rococo::Maths::Triangulation;

namespace
{
	constexpr float SHIRT_PARTICLE_RADIUS = 0.008f;
	constexpr float SHIRT_MESH_CLEARANCE = 0.005f;
	constexpr float MESH_CAPSULE_BACKSTOP = 0.85f;
	constexpr int32 MAX_GARMENT_COLLIDERS = 64;
	constexpr size_t DIAG_PATH_CAPACITY = 600;

	void MakeDirIfNeeded(cstr dir)
	{
		U8FilePath folder;
		Assign(folder, dir);
		IO::CreateDirectoryFolder(folder);
	}

	void JoinPath(char* out, size_t capacity, cstr dir, cstr name)
	{
		size_t len = strlen(dir);
		if (len == 0 || Eq(dir, "."))
		{
			CopyString(out, capacity, name);
		}
		else if (dir[len - 1] == '/' || dir[len - 1] == '\\')
		{
			SecureFormat(out, capacity, "%s%s", dir, name);
		}
		else
		{
			SecureFormat(out, capacity, "%s%s%s", dir, IO::GetFileSeparatorString(), name);
+		}
	}

	ETailorBodyPart ParseBodyPart(cstr name)
	{
		if (!name) return ETailorBodyPart::Other;
		if (Eq(name, "Pelvis")) return ETailorBodyPart::Pelvis;
		if (Eq(name, "Torso")) return ETailorBodyPart::Torso;
		if (Eq(name, "Head")) return ETailorBodyPart::Head;
		if (Eq(name, "UpperArm")) return ETailorBodyPart::UpperArm;
		if (Eq(name, "Forearm")) return ETailorBodyPart::Forearm;
		if (Eq(name, "Thigh")) return ETailorBodyPart::Thigh;
		if (Eq(name, "Shin")) return ETailorBodyPart::Shin;
		return ETailorBodyPart::Other;
	}

	EShirtSeamKind ParseSeamKind(cstr name)
	{
		if (!name) return EShirtSeamKind::Neckline;
		if (Eq(name, "neckline")) return EShirtSeamKind::Neckline;
		if (Eq(name, "shoulder")) return EShirtSeamKind::Shoulder;
		if (Eq(name, "armhole")) return EShirtSeamKind::Armhole;
		if (Eq(name, "side")) return EShirtSeamKind::Side;
		if (Eq(name, "underarm")) return EShirtSeamKind::Underarm;
		if (Eq(name, "hem")) return EShirtSeamKind::Hem;
		if (Eq(name, "cuff")) return EShirtSeamKind::Cuff;
		return EShirtSeamKind::Neckline;
	}

	int32 ParsePanelName(cstr name)
	{
		if (!name) return 0;
		if (Eq(name, "front")) return (int32)EShirtPanel::Front;
		if (Eq(name, "back")) return (int32)EShirtPanel::Back;
		if (Eq(name, "left_sleeve")) return (int32)EShirtPanel::LeftSleeve;
		if (Eq(name, "right_sleeve")) return (int32)EShirtPanel::RightSleeve;
		return 0;
	}

	struct DumpData
	{
		HString mode = "unknown";
		HString doll;
		int32 version = 1;
		float narrowness = 0.0f;
		float lengthBelowWaist = 0.04f;
		float sleeveLength = 0.6f;
		float upperArmTaper = 0.0f;
		float wristTaper = 0.0f;
		float clothStiffness = 0.25f;
		float clothDamping = 0.30f;
		bool windOn = false;
		bool shirtWindOn = false;
		int32 skinLinkDebug = 0;
		float lateFrameMaxMotionMm = 0.0f;
		Vec3 bodyForward{ 1, 0, 0 };
		Vec3 bodyUp{ 0, 0, 1 };
		std::vector<TailorCapsule> capsules;
		std::vector<int32> pinnedIndices;
		std::vector<ShirtSeamEdge> seamEdges;
		std::vector<Vec3> bodyVertices;
		std::vector<IndexTriangle> bodyTriangles;
		std::vector<Vec3> shirtVertices;
		std::vector<ParticleTriangle> shirtTriangles;
		std::vector<int32> shirtTrianglePanels;
	};

	// SEXML has GetOptionalAttribute overloads for int, bool and string, but none for float or Vec3, so these two read those with the SEXML casts
	float OptionalFloat(const ISEXMLDirective& d, cstr name, float defVal)
	{
		const ISEXMLAttribute* a = d.FindAttributeByName(name);
		return a ? (float)AsAtomicDouble(a->Value()) : defVal;
	}

	Vec3 OptionalVec3(const ISEXMLDirective& d, cstr name, Vec3 defVal)
	{
		const ISEXMLAttribute* a = d.FindAttributeByName(name);
		if (!a) return defVal;
		const auto& v = AsSmallVector(a->Value());
		if (v.NumberOfDimensions() < 3) return defVal;
		return Vec3{ (float)v.X()[0], (float)v.X()[1], (float)v.X()[2] };
	}

	bool IsValidTriangle(int32 a, int32 bi, int32 c, size_t vertexCount)
	{
		int32 n = (int32)vertexCount;
		return a >= 0 && a < n && bi >= 0 && bi < n && c >= 0 && c < n;
	}

	void LoadVertices(const ISEXMLDirective& mesh, std::vector<Vec3>& verts)
	{
		size_t start = 0;
		const ISEXMLDirective* vertices = mesh.FindFirstChild(start, "Vertices");
		if (!vertices) return;
		for (size_t i = 0; i < vertices->NumberOfChildren(); i++)
		{
			const auto& v = vertices->GetChild(i);
			if (!Eq(v.FQName(), "Vertex")) continue;
			verts.push_back(OptionalVec3(v, "P", Vec3{ 0, 0, 0 }));
		}
	}

	// Appends the Triangle children of [parent] whose indices refer to vertices in [0, vertexCount)
	template<class TRIANGLE>
	void LoadTriangles(const ISEXMLDirective& parent, size_t vertexCount, std::vector<TRIANGLE>& tris, std::vector<int32>* panels, int32 panel)
	{
		for (size_t i = 0; i < parent.NumberOfChildren(); i++)
		{
			const auto& t = parent.GetChild(i);
			if (!Eq(t.FQName(), "Triangle")) continue;
			int32 a = GetOptionalAttribute(t, "A", -1);
			int32 bi = GetOptionalAttribute(t, "B", -1);
			int32 c = GetOptionalAttribute(t, "C", -1);
			if (!IsValidTriangle(a, bi, c, vertexCount)) continue;
			TRIANGLE tri{};
			tri.a = a;
			tri.b = bi;
			tri.c = c;
			tris.push_back(tri);
			if (panels) panels->push_back(panel);
		}
	}

	void LoadBodyMesh(const ISEXMLDirective& mesh, DumpData& out)
	{
		LoadVertices(mesh, out.bodyVertices);
		size_t start = 0;
		const ISEXMLDirective* triangles = mesh.FindFirstChild(start, "Triangles");
		if (triangles) LoadTriangles(*triangles, out.bodyVertices.size(), out.bodyTriangles, nullptr, 0);
	}

	void LoadShirtMesh(const ISEXMLDirective& mesh, DumpData& out)
	{
		LoadVertices(mesh, out.shirtVertices);
		for (size_t i = 0; i < mesh.NumberOfChildren(); i++)
		{
			const auto& panel = mesh.GetChild(i);
			if (!Eq(panel.FQName(), "Panel")) continue;
			int32 panelIndex = ParsePanelName(GetOptionalAttribute(panel, "Name", to_fstring("front")).buffer);
			LoadTriangles(panel, out.shirtVertices.size(), out.shirtTriangles, &out.shirtTrianglePanels, panelIndex);
		}
	}

	bool LoadDumpSexml(cstr path, DumpData& out)
	{
		try
		{
			OS::LoadSXMLBySysPath(path, [&out](const ISEXMLDirectiveList& top)
			{
				for (size_t i = 0; i < top.NumberOfDirectives(); i++)
				{
					const auto& root = top[i];
					if (!Eq(root.FQName(), "ShirtDiag")) continue;

					out.version = GetOptionalAttribute(root, "Version", 1);
					out.mode = GetOptionalAttribute(root, "Mode", to_fstring("unknown")).buffer;
					out.doll = GetOptionalAttribute(root, "Doll", to_fstring("")).buffer;

					const auto& children = root.Children();
					for (size_t c = 0; c < children.NumberOfDirectives(); c++)
					{
						const auto& child = children[c];
						cstr cname = child.FQName();
						if (Eq(cname, "Settings"))
						{
							out.narrowness = OptionalFloat(child, "Narrowness", 0.0f);
							out.lengthBelowWaist = OptionalFloat(child, "LengthBelowWaist", 0.04f);
							out.sleeveLength = OptionalFloat(child, "SleeveLength", 0.6f);
							out.upperArmTaper = OptionalFloat(child, "UpperArmTaper", 0.0f);
							out.wristTaper = OptionalFloat(child, "WristTaper", 0.0f);
							out.clothStiffness = OptionalFloat(child, "ClothStiffness", 0.25f);
							out.clothDamping = OptionalFloat(child, "ClothDamping", 0.30f);
							out.windOn = GetOptionalAttribute(child, "WindOn", false);
							out.shirtWindOn = GetOptionalAttribute(child, "ShirtWindOn", false);
							out.skinLinkDebug = GetOptionalAttribute(child, "SkinLinkDebug", 0);
						}
						else if (Eq(cname, "Summary"))
						{
							out.lateFrameMaxMotionMm = OptionalFloat(child, "LateFrameMaxMotionMm", 0.0f);
						}
						else if (Eq(cname, "BodyFrame"))
						{
							out.bodyForward = OptionalVec3(child, "Forward", Vec3{ 1, 0, 0 });
							out.bodyUp = OptionalVec3(child, "Up", Vec3{ 0, 0, 1 });
						}
						else if (Eq(cname, "BodyCapsules"))
						{
							const auto& caps = child.Children();
							for (size_t k = 0; k < caps.NumberOfDirectives(); k++)
							{
								const auto& cd = caps[k];
								if (!Eq(cd.FQName(), "Capsule")) continue;
								TailorCapsule tc;
								tc.part = ParseBodyPart(GetOptionalAttribute(cd, "Part", to_fstring("Other")).buffer);
								tc.a = OptionalVec3(cd, "A", Vec3{ 0, 0, 0 });
								tc.b = OptionalVec3(cd, "B", Vec3{ 0, 0, 0 });
								tc.radius = OptionalFloat(cd, "Radius", 0.05f);
								out.capsules.push_back(tc);
							}
						}
						else if (Eq(cname, "PinnedParticles"))
						{
							const auto& pins = child.Children();
							for (size_t k = 0; k < pins.NumberOfDirectives(); k++)
							{
								const auto& pd = pins[k];
								if (!Eq(pd.FQName(), "Pin")) continue;
								out.pinnedIndices.push_back(GetOptionalAttribute(pd, "Index", -1));
							}
						}
						else if (Eq(cname, "SeamEdges"))
						{
							const auto& edges = child.Children();
							for (size_t k = 0; k < edges.NumberOfDirectives(); k++)
							{
								const auto& ed = edges[k];
								if (!Eq(ed.FQName(), "Edge")) continue;
								ShirtSeamEdge se;
								se.kind = ParseSeamKind(GetOptionalAttribute(ed, "Kind", to_fstring("neckline")).buffer);
								se.panel = ParsePanelName(GetOptionalAttribute(ed, "Panel", to_fstring("front")).buffer);
								se.a = GetOptionalAttribute(ed, "A", 0);
								se.b = GetOptionalAttribute(ed, "B", 0);
								out.seamEdges.push_back(se);
							}
						}
						else if (Eq(cname, "BodyMesh"))
						{
							LoadBodyMesh(child, out);
						}
						else if (Eq(cname, "ShirtMesh"))
						{
							LoadShirtMesh(child, out);
						}
					}
				}
			});
			return true;
		}
		catch (IException& ex)
		{
			fprintf(stderr, "SEXML parse error (%s): %s\n", path, ex.Message());
			return false;
		}
	}

	class SimpleDollTailoring final : public IDollTailoring
	{
	public:
		std::vector<TailorCapsule> capsules;
		Vec3 forward{ 1, 0, 0 };
		Vec3 up{ 0, 0, 1 };

		int32 BodyCapsuleCount() const override { return (int32)capsules.size(); }
		TailorCapsule GetBodyCapsule(int32 index) const override { return capsules[(size_t)index]; }
		void GetBodyFrame(OUT Vec3& outForward, OUT Vec3& outUp) const override
		{
			outForward = forward;
			outUp = up;
		}
	};

	void SynthesizeCapsulesFromBodyMesh(const std::vector<Vec3>& verts, SimpleDollTailoring& body)
	{
		Vec3 bMin{ FLT_MAX, FLT_MAX, FLT_MAX };
		Vec3 bMax{ -FLT_MAX, -FLT_MAX, -FLT_MAX };
		for (const auto& v : verts)
		{
			if (v.x < bMin.x) bMin.x = v.x;
			if (v.y < bMin.y) bMin.y = v.y;
			if (v.z < bMin.z) bMin.z = v.z;
			if (v.x > bMax.x) bMax.x = v.x;
			if (v.y > bMax.y) bMax.y = v.y;
			if (v.z > bMax.z) bMax.z = v.z;
		}
		float h = bMax.z - bMin.z;
		float cx = 0.5f * (bMin.x + bMax.x);
		float cy = 0.5f * (bMin.y + bMax.y);
		body.forward = Vec3{ 1, 0, 0 };
		body.up = Vec3{ 0, 0, 1 };
		body.capsules.clear();
		body.capsules.push_back(TailorCapsule{ Vec3{ cx, cy, bMin.z + 0.52f * h }, Vec3{ cx, cy, bMin.z + 0.60f * h }, 0.11f, ETailorBodyPart::Pelvis });
		body.capsules.push_back(TailorCapsule{ Vec3{ cx, cy, bMin.z + 0.60f * h }, Vec3{ cx, cy, bMin.z + 0.80f * h }, 0.115f, ETailorBodyPart::Torso });
		body.capsules.push_back(TailorCapsule{ Vec3{ cx, cy, bMin.z + 0.84f * h }, Vec3{ cx, cy, bMin.z + 0.94f * h }, 0.06f, ETailorBodyPart::Head });
		body.capsules.push_back(TailorCapsule{ Vec3{ cx, cy + 0.15f, bMin.z + 0.78f * h }, Vec3{ cx, cy + 0.34f, bMin.z + 0.62f * h }, 0.042f, ETailorBodyPart::UpperArm });
		body.capsules.push_back(TailorCapsule{ Vec3{ cx, cy - 0.15f, bMin.z + 0.78f * h }, Vec3{ cx, cy - 0.34f, bMin.z + 0.62f * h }, 0.042f, ETailorBodyPart::UpperArm });
		body.capsules.push_back(TailorCapsule{ Vec3{ cx, cy + 0.34f, bMin.z + 0.62f * h }, Vec3{ cx, cy + 0.50f, bMin.z + 0.48f * h }, 0.034f, ETailorBodyPart::Forearm });
		body.capsules.push_back(TailorCapsule{ Vec3{ cx, cy - 0.34f, bMin.z + 0.62f * h }, Vec3{ cx, cy - 0.50f, bMin.z + 0.48f * h }, 0.034f, ETailorBodyPart::Forearm });
	}

	void PrintSeamSummary(const std::vector<Vec3>& clothPos, const std::vector<ShirtSeamEdge>& seamEdges)
	{
		if (seamEdges.empty()) return;
		printf("\nSeam geometry summary:\n");
		printf("  %-10s  %5s  %7s  %7s  %10s\n", "Seam", "Edges", "MinZ", "MaxZ", "MaxKinkDeg");
		for (int32 k = 0; k <= (int32)EShirtSeamKind::Cuff; k++)
		{
			EShirtSeamKind kind = (EShirtSeamKind)k;
			int32 count = 0;
			float minZ = FLT_MAX;
			float maxZ = -FLT_MAX;
			std::vector<std::pair<int32, int32>> kindEdges;
			for (const auto& e : seamEdges)
			{
				if (e.kind != kind) continue;
				if (e.a < 0 || e.a >= (int32)clothPos.size() || e.b < 0 || e.b >= (int32)clothPos.size()) continue;
				count++;
				minZ = min(minZ, min(clothPos[(size_t)e.a].z, clothPos[(size_t)e.b].z));
				maxZ = max(maxZ, max(clothPos[(size_t)e.a].z, clothPos[(size_t)e.b].z));
				kindEdges.push_back({ e.a, e.b });
			}
			if (count == 0) continue;

			// Compute max kink angle between incident edges of the same seam kind
			float maxKinkDeg = 0.0f;
			for (size_t i = 0; i < kindEdges.size(); i++)
			{
				for (size_t j = i + 1; j < kindEdges.size(); j++)
				{
					int32 shared = -1, otherA = -1, otherB = -1;
					if (kindEdges[i].first == kindEdges[j].first) { shared = kindEdges[i].first; otherA = kindEdges[i].second; otherB = kindEdges[j].second; }
					else if (kindEdges[i].first == kindEdges[j].second) { shared = kindEdges[i].first; otherA = kindEdges[i].second; otherB = kindEdges[j].first; }
					else if (kindEdges[i].second == kindEdges[j].first) { shared = kindEdges[i].second; otherA = kindEdges[i].first; otherB = kindEdges[j].second; }
					else if (kindEdges[i].second == kindEdges[j].second) { shared = kindEdges[i].second; otherA = kindEdges[i].first; otherB = kindEdges[j].first; }
					if (shared < 0) continue;
					Vec3 va = clothPos[(size_t)shared] - clothPos[(size_t)otherA];
					Vec3 vb = clothPos[(size_t)otherB] - clothPos[(size_t)shared];
					float la = Length(va);
					float lb = Length(vb);
					if (la > 1.0e-6f && lb > 1.0e-6f)
					{
						float c = Dot(va, vb) / (la * lb);
						if (c < -1.0f) c = -1.0f;
						if (c > 1.0f) c = 1.0f;
						float deg = acosf(c) * (180.0f / 3.14159265f);
						if (deg > maxKinkDeg) maxKinkDeg = deg;
					}
				}
			}
			printf("  %-10s  %5d  %7.3f  %7.3f  %9.1f\n", ShirtSeamKindName(kind), count, minZ, maxZ, maxKinkDeg);
		}
	}


	int RunInspect(cstr targetPath)
	{
		char sexmlPath[DIAG_PATH_CAPACITY] = { 0 };
		if (EndsWithI(targetPath, ".sexml"))
		{
			CopyString(sexmlPath, sizeof sexmlPath, targetPath);
		}
		else
		{
			JoinPath(sexmlPath, sizeof sexmlPath, targetPath, "animatrix.cloth.dump.sexml");
		}

		DumpData dump;
		if (!LoadDumpSexml(sexmlPath, dump))
		{
			fprintf(stderr, "Failed to load SEXML dump: %s\n", sexmlPath);
			return 1;
		}

		if (dump.bodyVertices.empty() || dump.bodyTriangles.empty() || dump.shirtVertices.empty() || dump.shirtTriangles.empty())
		{
			fprintf(stderr, "%s has no BodyMesh/ShirtMesh (version %d). Make a new dump with F9 in Animatrix.\n", sexmlPath, dump.version);
			return 1;
		}

		const std::vector<Vec3>& bodyVerts = dump.bodyVertices;
		const std::vector<IndexTriangle>& bodyTris = dump.bodyTriangles;
		const std::vector<Vec3>& shirtVerts = dump.shirtVertices;
		const std::vector<ParticleTriangle>& shirtTris = dump.shirtTriangles;
		const std::vector<int32>& triPanels = dump.shirtTrianglePanels;

		std::vector<uint8> pinned(shirtVerts.size(), 0);
		for (int32 idx : dump.pinnedIndices)
		{
			if (idx >= 0 && idx < (int32)pinned.size()) pinned[(size_t)idx] = 1;
		}

		GarmentDiagSummary summary;
		std::vector<GarmentParticleDiag> pDiags(shirtVerts.size());
		std::vector<GarmentTriangleDiag> tDiags(shirtTris.size());
		EvaluateGarmentDiagnostics(
			shirtVerts.data(), (int32)shirtVerts.size(),
			shirtTris.data(), (int32)shirtTris.size(),
			bodyVerts.data(), (int32)bodyVerts.size(),
			bodyTris.data(), (int32)bodyTris.size(),
			pinned.data(), triPanels.data(), nullptr,
			summary, pDiags.data(), tDiags.data());

		printf("=== Animatrix Shirt Diagnostic Report ===\n");
		printf("File:      %s\n", sexmlPath);
		printf("Mode:      %s   Doll: %s\n", dump.mode.c_str(), dump.doll.c_str());
		printf("Settings:  narrowness=%+.0f%%  length=%+.2fm  sleeve=%.2f  upperArm=%+.0f%%  wrist=%+.0f%%  stiff=%.2f  damp=%.2f\n",
			dump.narrowness * 100.0f, dump.lengthBelowWaist, dump.sleeveLength,
			dump.upperArmTaper * 100.0f, dump.wristTaper * 100.0f, dump.clothStiffness, dump.clothDamping);
		printf("Summary:   particles=%d  tris=%d  pinned=%d  hemZ=%.3f  topZ=%.3f  waistMono=%s (rev %.1fmm)\n",
			summary.particleCount, summary.triangleCount, summary.pinnedCount,
			summary.hemZ, summary.topZ, summary.isWaistMonotonic ? "yes" : "NO", summary.waistReversalMetres * 1000.0f);
		printf("Issues:    insideParticles=%d  penetratingTris=%d  invertedTris=%d  degenerateTris=%d  maxPen=%.2fmm  lateMotion=%.2fmm\n",
			summary.insideParticleCount, summary.penetratingTriangleCount, summary.invertedTriangleCount,
			summary.degenerateTriangleCount, summary.maxPenetrationDepth * 1000.0f, dump.lateFrameMaxMotionMm);

		// Map each particle to a seam kind if on one
		std::vector<cstr> particleSeam(shirtVerts.size(), "-");
		for (const auto& e : dump.seamEdges)
		{
			cstr sname = ShirtSeamKindName(e.kind);
			if (e.a >= 0 && e.a < (int32)particleSeam.size()) particleSeam[(size_t)e.a] = sname;
			if (e.b >= 0 && e.b < (int32)particleSeam.size()) particleSeam[(size_t)e.b] = sname;
		}

		// Top penetration hotspots
		std::vector<int32> insideIds;
		for (int32 i = 0; i < (int32)pDiags.size(); i++)
		{
			if (pDiags[(size_t)i].isInside) insideIds.push_back(i);
		}
		std::sort(insideIds.begin(), insideIds.end(), [&](int32 a, int32 b)
		{
			return pDiags[(size_t)a].penetrationDepth > pDiags[(size_t)b].penetrationDepth;
		});
		if (!insideIds.empty())
		{
			printf("\nTop penetration hotspots (showing %d of %d):\n", (int32)min((size_t)10, insideIds.size()), (int32)insideIds.size());
			printf("  %6s  %8s  %-10s  %6s  %28s\n", "Index", "DepthMm", "Seam", "Pinned", "Position (x, y, z)");
			for (size_t k = 0; k < min((size_t)10, insideIds.size()); k++)
			{
				int32 idx = insideIds[k];
				const Vec3& p = shirtVerts[(size_t)idx];
				printf("  %6d  %8.2f  %-10s  %6s  (%+.4f, %+.4f, %+.4f)\n",
					idx, pDiags[(size_t)idx].penetrationDepth * 1000.0f, particleSeam[(size_t)idx],
					pDiags[(size_t)idx].isPinned ? "yes" : "no", p.x, p.y, p.z);
			}
		}

		// Inverted triangles by panel
		int32 invByPanel[4] = { 0, 0, 0, 0 };
		for (size_t t = 0; t < tDiags.size(); t++)
		{
			if (tDiags[t].isInverted && triPanels[t] >= 0 && triPanels[t] < 4) invByPanel[triPanels[t]]++;
		}
		if (summary.invertedTriangleCount > 0)
		{
			printf("\nInverted/folded triangles by panel: front=%d  back=%d  left_sleeve=%d  right_sleeve=%d\n",
				invByPanel[0], invByPanel[1], invByPanel[2], invByPanel[3]);
		}

		PrintSeamSummary(shirtVerts, dump.seamEdges);
		return 0;
	}

	struct PresetSpec
	{
		cstr name;
		cstr key;
		float narrowness;
		float lengthBelowWaist;
		float sleeveLength;
		float upperArmTaper;
		float wristTaper;
	};

	static const PresetSpec PRESETS[] =
	{
		{ "Tee",         "tee",    0.00f,  0.04f, 0.60f,  0.00f,  0.00f },
		{ "Crop",        "crop",   0.00f, -0.06f, 0.45f,  0.00f,  0.00f },
		{ "Long sleeve", "long",   0.00f,  0.06f, 1.85f,  0.00f,  0.00f },
		{ "Fitted",      "fitted", 0.70f,  0.04f, 0.60f,  0.50f,  0.50f },
		{ "Loose",       "loose", -0.60f,  0.08f, 0.70f, -0.50f, -0.50f },
		{ "Max",         "max",    1.00f,  0.04f, 0.60f,  0.50f,  0.50f },
	};

	// Writes a simulated shirt as SEXML, with the same ShirtMesh layout as the Animatrix dump
	void WriteShirtSexml(cstr path, cstr presetName, const Vec3* verts, int32 vertCount, const ParticleTriangle* tris, int32 triCount, const int32* triPanels)
	{
		AutoFree<IDynamicStringBuilder> dsb = CreateDynamicStringBuilder(64_kilobytes);
		AutoFree<ISEXMLBuilder> b = CreateSEXMLBuilder(dsb->Builder(), false);

		b->AddDirective("ShirtDiag");
		b->AddAtomicAttribute("Version", 2);
		b->AddStringLiteral("Preset", presetName);

		b->AddDirective("ShirtMesh");
		b->AddDirective("Vertices");
		for (int32 i = 0; i < vertCount; i++)
		{
			b->AddDirective("Vertex");
			b->AddVec3("P", verts[i].x, verts[i].y, verts[i].z);
			b->CloseDirective();
		}
		b->CloseDirective();

		for (int32 panel = 0; panel < 4; panel++)
		{
			b->AddDirective("Panel");
			b->AddStringLiteral("Name", ShirtPanelName((EShirtPanel)panel));
			for (int32 t = 0; t < triCount; t++)
			{
				int32 tp = triPanels ? triPanels[t] : 0;
				if (tp != panel) continue;
				b->AddDirective("Triangle");
				b->AddAtomicAttribute("A", tris[t].a);
				b->AddAtomicAttribute("B", tris[t].b);
				b->AddAtomicAttribute("C", tris[t].c);
				b->CloseDirective();
			}
			b->CloseDirective();
		}
		b->CloseDirective();

		b->CloseDirective();
		b->ValidateClosed();

		fstring text = *dsb->Builder();
		IO::SaveBinaryFile(path, (const uint8*)text.buffer, (size_t)text.length);
	}

	int RunSimulate(cstr targetPath, cstr presetFilter, int32 frames, float damping, cstr outDir)
	{
		DumpData dump;
		SimpleDollTailoring dollBody;

		char sexmlPath[DIAG_PATH_CAPACITY] = { 0 };
		if (EndsWithI(targetPath, ".sexml"))
		{
			CopyString(sexmlPath, sizeof sexmlPath, targetPath);
		}
		else
		{
			JoinPath(sexmlPath, sizeof sexmlPath, targetPath, "animatrix.cloth.dump.sexml");
		}

		if (!LoadDumpSexml(sexmlPath, dump))
		{
			fprintf(stderr, "Failed to load SEXML dump: %s\n", sexmlPath);
			return 1;
		}

		const std::vector<Vec3>& bodyVerts = dump.bodyVertices;
		const std::vector<IndexTriangle>& bodyTris = dump.bodyTriangles;
		if (bodyVerts.empty() || bodyTris.empty())
		{
			fprintf(stderr, "%s has no BodyMesh (version %d). Make a new dump with F9 in Animatrix.\n", sexmlPath, dump.version);
			return 1;
		}

		if (!dump.capsules.empty())
		{
			dollBody.capsules = dump.capsules;
			dollBody.forward = dump.bodyForward;
			dollBody.up = dump.bodyUp;
		}
		else
		{
			SynthesizeCapsulesFromBodyMesh(bodyVerts, dollBody);
		}

		AutoFree<ITailorSupervisor> tailor = CreateTailor();
		AutoFree<IClothTesselatorSupervisor> tess = CreateClothTesselator();
		AutoFree<IClothPhysicsSupervisor> physics = CreateClothPhysics();

		TailorMeasurements m;
		if (!tailor->TryMeasure(dollBody, m))
		{
			fprintf(stderr, "ITailor::TryMeasure failed (no torso capsule)\n");
			return 1;
		}

		ParticleCapsule colliders[MAX_GARMENT_COLLIDERS];
		int32 colliderCount = tailor->GetGarmentColliders(dollBody, m, colliders, MAX_GARMENT_COLLIDERS);
		for (int32 i = 0; i < colliderCount; i++) colliders[i].radius *= MESH_CAPSULE_BACKSTOP;

		if (outDir && *outDir)
		{
			try
			{
				MakeDirIfNeeded(outDir);
			}
			catch (IException& ex)
			{
				fprintf(stderr, "%s\n", ex.Message());
				return 1;
			}
		}

		printf("Body collider: %d verts, %d tris  (frames=%d, damping=%.2f)\n",
			(int32)bodyVerts.size(), (int32)bodyTris.size(), frames, damping);
		printf("%-12s  %6s  %6s  %9s  %6s  %9s  %6s  %9s\n",
			"Preset", "HemZ", "TopZ", "WaistMono", "Inside", "MaxPenMm", "InvTri", "MotionCm");
		printf("--------------------------------------------------------------------------------\n");

		for (const auto& preset : PRESETS)
		{
			if (presetFilter && !Eq(presetFilter, "all") && !Eq(presetFilter, preset.key))
			{
				continue;
			}

			ShirtStyle style;
			style.narrowness = preset.narrowness;
			style.lengthBelowWaist = preset.lengthBelowWaist;
			style.sleeveLength = preset.sleeveLength;
			style.upperArmTaper = preset.upperArmTaper;
			style.wristTaper = preset.wristTaper;

			tailor->DraftShirt(m, style, *tess);
			physics->LoadFromTesselator(*tess);

			ClothPhysicsSettings ps;
			ps.particleRadius = SHIRT_PARTICLE_RADIUS;
			ps.bendStiffness = 0.25f;
			ps.damping = damping;
			ps.hasFloor = true;
			ps.floorHeight = 0.0f;
			physics->SetSettings(ps);

			GustingWind noWind;
			noWind.speed = 0.0f;
			physics->SetWind(noWind, false);
			physics->SetColliders(colliders, colliderCount);
			physics->SetColliderMesh(bodyVerts.data(), (int32)bodyVerts.size(), bodyTris.data(), (int32)bodyTris.size(), SHIRT_MESH_CLEARANCE);

			int32 nP = physics->ParticleCount();
			std::vector<Vec3> prevPos((size_t)nP);
			for (int32 f = 0; f < frames; f++)
			{
				if (f == frames - 5)
				{
					auto* pa = physics->Particles();
					for (int32 i = 0; i < nP; i++) prevPos[(size_t)i] = pa[i].position;
				}
				physics->Advance(ps.stepSeconds);
			}

			auto* pa = physics->Particles();
			std::vector<Vec3> curPos((size_t)nP);
			std::vector<uint8> pinned((size_t)nP, 0);
			for (int32 i = 0; i < nP; i++)
			{
				curPos[(size_t)i] = pa[i].position;
				pinned[(size_t)i] = pa[i].inverseMass <= 0.0f ? 1 : 0;
			}

			std::vector<int32> tessPanels((size_t)tess->TriangleCount(), 0);
			ExtractShirtTrianglePanels(*tess, tessPanels.data(), (int32)tessPanels.size());
			std::vector<int32> physPanels;
			physPanels.reserve((size_t)physics->TriangleCount());
			auto* tessPt = tess->ParticleTriangles();
			for (int32 t = 0; t < tess->TriangleCount(); t++)
			{
				if (tessPt[t].a == tessPt[t].b || tessPt[t].b == tessPt[t].c || tessPt[t].c == tessPt[t].a) continue;
				physPanels.push_back(tessPanels[(size_t)t]);
			}

			GarmentDiagSummary summary;
			EvaluateGarmentDiagnostics(
				curPos.data(), nP,
				physics->Triangles(), physics->TriangleCount(),
				bodyVerts.data(), (int32)bodyVerts.size(),
				bodyTris.data(), (int32)bodyTris.size(),
				pinned.data(), physPanels.size() == (size_t)physics->TriangleCount() ? physPanels.data() : nullptr,
				frames >= 5 ? prevPos.data() : nullptr,
				summary, nullptr, nullptr);

			printf("%-12s  %6.3f  %6.3f  %9s  %6d  %9.2f  %6d  %9.2f\n",
				preset.name,
				summary.hemZ,
				summary.topZ,
				summary.isWaistMonotonic ? "yes" : "NO",
				summary.insideParticleCount,
				summary.maxPenetrationDepth * 1000.0f,
				summary.invertedTriangleCount,
				summary.lateFrameMaxMotion * 100.0f);

			if (outDir && *outDir)
			{
				char outPath[DIAG_PATH_CAPACITY] = { 0 };
				char fileName[64] = { 0 };
				SafeFormat(fileName, "shirt_%s.sexml", preset.key);
				JoinPath(outPath, sizeof outPath, outDir, fileName);
				try
				{
					WriteShirtSexml(outPath, preset.name, curPos.data(), nP, physics->Triangles(), physics->TriangleCount(),
						physPanels.size() == (size_t)physics->TriangleCount() ? physPanels.data() : nullptr);
				}
				catch (IException& ex)
				{
					fprintf(stderr, "Could not write %s: %s\n", outPath, ex.Message());
				}
			}
		}

		return 0;
	}


	void PrintUsage()
	{
		printf("rococo.tailor.diag - Headless tailoring diagnostic tool\n");
		printf("Usage:\n");
		printf("  rococo.tailor.diag --inspect  <dir-or-animatrix.cloth.dump.sexml>\n");
		printf("  rococo.tailor.diag --simulate <dir-or-sexml> [--preset all|tee|crop|long|fitted|loose|max] [--frames 600] [--damping 0.30] [--out <dir>]\n");
	}
}

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		PrintUsage();
		return 1;
	}

	bool doSimulate = false;
	cstr target = nullptr;
	cstr preset = "all";
	int32 frames = 600;
	float damping = 0.30f;
	cstr outDir = nullptr;

	for (int i = 1; i < argc; i++)
	{
		if (Eq(argv[i], "--inspect") && i + 1 < argc)
		{
			doSimulate = false;
			target = argv[++i];
		}
		else if (Eq(argv[i], "--simulate") && i + 1 < argc)
		{
			doSimulate = true;
			target = argv[++i];
		}
		else if (Eq(argv[i], "--preset") && i + 1 < argc)
		{
			preset = argv[++i];
		}
		else if (Eq(argv[i], "--frames") && i + 1 < argc)
		{
			frames = atoi(argv[++i]);
			if (frames < 1) frames = 1;
		}
		else if (Eq(argv[i], "--damping") && i + 1 < argc)
		{
			damping = (float)atof(argv[++i]);
		}
		else if (Eq(argv[i], "--out") && i + 1 < argc)
		{
			outDir = argv[++i];
		}
		else if (Eq(argv[i], "-h") || Eq(argv[i], "--help"))
		{
			PrintUsage();
			return 0;
		}
		else if (!target)
		{
			target = argv[i];
		}
	}

	if (!target)
	{
		PrintUsage();
		return 1;
	}

	return doSimulate ? RunSimulate(target, preset, frames, damping, outDir) : RunInspect(target);
}
