// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Headless C++ tailoring diagnostic CLI (rococo.tailor.diag.exe):
//   --inspect  <dir-or-sexml>   Reads animatrix.cloth.dump.sexml + companion OBJs and prints penetration hotspots, inverted triangles and seam kinks.
//   --simulate <dir-or-obj>     Runs rococo.tailor on a body collider across all 6 presets (Tee, Crop, Long, Fitted, Loose, Max) and prints a summary table.
//                               Options: --preset <all|tee|crop|long|fitted|loose|max> --frames <N> --damping <D> --out <dir>
#include <rococo.tailor.h>
#include <rococo.mplat.h>
#include <rococo.sexml.h>
#include <rococo.strings.h>
#include <vector>
#include <string>
#include <algorithm>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <float.h>
#ifdef _WIN32
# include <direct.h>
# include <errno.h>
#else
# include <sys/stat.h>
# include <errno.h>
#endif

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

	bool MakeDirIfNeeded(cstr dir)
	{
#ifdef _WIN32
		return _mkdir(dir) == 0 || errno == EEXIST;
#else
		return mkdir(dir, 0755) == 0 || errno == EEXIST;
#endif
	}

	bool FileExists(cstr path)
	{
		FILE* fp = fopen(path, "rb");
		if (!fp) return false;
		fclose(fp);
		return true;
	}

	std::string DirNameOf(const std::string& path)
	{
		size_t pos = path.find_last_of("/\\");
		return pos == std::string::npos ? std::string(".") : path.substr(0, pos);
	}

	std::string JoinPath(const std::string& dir, const std::string& name)
	{
		if (dir.empty() || dir == ".") return name;
		char last = dir.back();
		if (last == '/' || last == '\\') return dir + name;
		return dir + "/" + name;
	}

	ETailorBodyPart ParseBodyPart(cstr name)
	{
		if (!name) return ETailorBodyPart::Other;
		if (strcmp(name, "Pelvis") == 0) return ETailorBodyPart::Pelvis;
		if (strcmp(name, "Torso") == 0) return ETailorBodyPart::Torso;
		if (strcmp(name, "Head") == 0) return ETailorBodyPart::Head;
		if (strcmp(name, "UpperArm") == 0) return ETailorBodyPart::UpperArm;
		if (strcmp(name, "Forearm") == 0) return ETailorBodyPart::Forearm;
		if (strcmp(name, "Thigh") == 0) return ETailorBodyPart::Thigh;
		if (strcmp(name, "Shin") == 0) return ETailorBodyPart::Shin;
		return ETailorBodyPart::Other;
	}

	EShirtSeamKind ParseSeamKind(cstr name)
	{
		if (!name) return EShirtSeamKind::Neckline;
		if (strcmp(name, "neckline") == 0) return EShirtSeamKind::Neckline;
		if (strcmp(name, "shoulder") == 0) return EShirtSeamKind::Shoulder;
		if (strcmp(name, "armhole") == 0) return EShirtSeamKind::Armhole;
		if (strcmp(name, "side") == 0) return EShirtSeamKind::Side;
		if (strcmp(name, "underarm") == 0) return EShirtSeamKind::Underarm;
		if (strcmp(name, "hem") == 0) return EShirtSeamKind::Hem;
		if (strcmp(name, "cuff") == 0) return EShirtSeamKind::Cuff;
		return EShirtSeamKind::Neckline;
	}

	int32 ParsePanelName(cstr name)
	{
		if (!name) return 0;
		if (strcmp(name, "front") == 0) return (int32)EShirtPanel::Front;
		if (strcmp(name, "back") == 0) return (int32)EShirtPanel::Back;
		if (strcmp(name, "left_sleeve") == 0) return (int32)EShirtPanel::LeftSleeve;
		if (strcmp(name, "right_sleeve") == 0) return (int32)EShirtPanel::RightSleeve;
		return 0;
	}

	bool LoadObj(cstr path, std::vector<Vec3>& verts, std::vector<IndexTriangle>& tris, std::vector<int32>* triPanels = nullptr)
	{
		FILE* fp = fopen(path, "rb");
		if (!fp) return false;
		verts.clear();
		tris.clear();
		if (triPanels) triPanels->clear();

		int32 currentPanel = 0;
		char line[512] = { 0 };
		while (fgets(line, sizeof line, fp) != nullptr)
		{
			if (line[0] == 'v' && (line[1] == ' ' || line[1] == '\t'))
			{
				float x = 0.0f, y = 0.0f, z = 0.0f;
				if (sscanf(line + 2, "%f %f %f", &x, &y, &z) == 3)
				{
					verts.push_back(Vec3{ x, y, z });
				}
			}
			else if (line[0] == 'g' && (line[1] == ' ' || line[1] == '\t'))
			{
				char gname[64] = { 0 };
				if (sscanf(line + 2, "%63s", gname) == 1)
				{
					currentPanel = ParsePanelName(gname);
				}
			}
			else if (line[0] == 'f' && (line[1] == ' ' || line[1] == '\t'))
			{
				int32 idx[4] = { 0, 0, 0, 0 };
				int32 count = 0;
				const char* p = line + 2;
				while (*p && count < 4)
				{
					while (*p == ' ' || *p == '\t') p++;
					if (*p == 0 || *p == '\r' || *p == '\n') break;
					int32 v = (int32)strtol(p, nullptr, 10);
					if (v < 0) v = (int32)verts.size() + v + 1;
					idx[count++] = v - 1;
					while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') p++;
				}
				if (count >= 3)
				{
					tris.push_back(IndexTriangle{ idx[0], idx[1], idx[2] });
					if (triPanels) triPanels->push_back(currentPanel);
					if (count == 4)
					{
						tris.push_back(IndexTriangle{ idx[0], idx[2], idx[3] });
						if (triPanels) triPanels->push_back(currentPanel);
					}
				}
			}
		}
		fclose(fp);
		return !verts.empty() && !tris.empty();
	}

	bool WriteObj(cstr path, const Vec3* verts, int32 vertCount, const ParticleTriangle* tris, int32 triCount, const int32* triPanels)
	{
		FILE* fp = fopen(path, "wb");
		if (!fp) return false;
		fprintf(fp, "# rococo.tailor.diag shirt mesh\r\n");
		for (int32 i = 0; i < vertCount; i++)
		{
			fprintf(fp, "v %.6f %.6f %.6f\r\n", verts[i].x, verts[i].y, verts[i].z);
		}
		for (int32 panel = 0; panel < 4; panel++)
		{
			fprintf(fp, "g %s\r\n", ShirtPanelName((EShirtPanel)panel));
			for (int32 t = 0; t < triCount; t++)
			{
				int32 tp = triPanels ? triPanels[t] : 0;
				if (tp != panel) continue;
				fprintf(fp, "f %d %d %d\r\n", tris[t].a + 1, tris[t].b + 1, tris[t].c + 1);
			}
		}
		fclose(fp);
		return true;
	}

	struct DumpData
	{
		std::string mode = "unknown";
		std::string doll;
		std::string bodyObj = "animatrix.cloth.dump.body.obj";
		std::string shirtObj = "animatrix.cloth.dump.shirt.obj";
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
	};

	cstr AttrStr(const ISEXMLDirective& d, cstr name, cstr defVal = "")
	{
		const ISEXMLAttribute* a = d.FindAttributeByName(name);
		if (!a) return defVal;
		const auto& v = a->Value();
		if (v.Type() == SEXMLValueType::Atomic || v.Type() == SEXMLValueType::StringLiteral)
		{
			return static_cast<const ISEXMLAttributeStringValue&>(v).c_str();
		}
		return defVal;
	}

	float AttrFloat(const ISEXMLDirective& d, cstr name, float defVal = 0.0f)
	{
		cstr s = AttrStr(d, name, nullptr);
		return s ? (float)atof(s) : defVal;
	}

	int32 AttrInt(const ISEXMLDirective& d, cstr name, int32 defVal = 0)
	{
		cstr s = AttrStr(d, name, nullptr);
		return s ? (int32)atoi(s) : defVal;
	}

	bool AttrBool(const ISEXMLDirective& d, cstr name, bool defVal = false)
	{
		cstr s = AttrStr(d, name, nullptr);
		if (!s) return defVal;
		return strcmp(s, "true") == 0 || strcmp(s, "1") == 0;
	}

	Vec3 AttrVec3(const ISEXMLDirective& d, cstr name, Vec3 defVal)
	{
		const ISEXMLAttribute* a = d.FindAttributeByName(name);
		if (!a) return defVal;
		const auto& v = a->Value();
		if (v.Type() == SEXMLValueType::SmallVector)
		{
			const auto& sv = static_cast<const ISEXMLAttributeSmallVectorValue&>(v);
			if (sv.NumberOfDimensions() >= 3)
			{
				const double* x = sv.X();
				return Vec3{ (float)x[0], (float)x[1], (float)x[2] };
			}
		}
		if (v.Type() == SEXMLValueType::AtomicList || v.Type() == SEXMLValueType::MixedStringList)
		{
			const auto& list = static_cast<const ISEXMLAttributeStringListValue&>(v);
			if (list.NumberOfElements() >= 3)
			{
				return Vec3{
					(float)atof(list[0].buffer),
					(float)atof(list[1].buffer),
					(float)atof(list[2].buffer)
				};
			}
		}
		return defVal;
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
					if (strcmp(root.FQName(), "ShirtDiag") != 0) continue;

					out.mode = AttrStr(root, "Mode", "unknown");
					out.doll = AttrStr(root, "Doll", "");
					out.bodyObj = AttrStr(root, "BodyObj", "animatrix.cloth.dump.body.obj");
					out.shirtObj = AttrStr(root, "ShirtObj", "animatrix.cloth.dump.shirt.obj");

					const auto& children = root.Children();
					for (size_t c = 0; c < children.NumberOfDirectives(); c++)
					{
						const auto& child = children[c];
						cstr cname = child.FQName();
						if (strcmp(cname, "Settings") == 0)
						{
							out.narrowness = AttrFloat(child, "Narrowness", 0.0f);
							out.lengthBelowWaist = AttrFloat(child, "LengthBelowWaist", 0.04f);
							out.sleeveLength = AttrFloat(child, "SleeveLength", 0.6f);
							out.upperArmTaper = AttrFloat(child, "UpperArmTaper", 0.0f);
							out.wristTaper = AttrFloat(child, "WristTaper", 0.0f);
							out.clothStiffness = AttrFloat(child, "ClothStiffness", 0.25f);
							out.clothDamping = AttrFloat(child, "ClothDamping", 0.30f);
							out.windOn = AttrBool(child, "WindOn", false);
							out.shirtWindOn = AttrBool(child, "ShirtWindOn", false);
							out.skinLinkDebug = AttrInt(child, "SkinLinkDebug", 0);
						}
						else if (strcmp(cname, "Summary") == 0)
						{
							out.lateFrameMaxMotionMm = AttrFloat(child, "LateFrameMaxMotionMm", 0.0f);
						}
						else if (strcmp(cname, "BodyFrame") == 0)
						{
							out.bodyForward = AttrVec3(child, "Forward", Vec3{ 1, 0, 0 });
							out.bodyUp = AttrVec3(child, "Up", Vec3{ 0, 0, 1 });
						}
						else if (strcmp(cname, "BodyCapsules") == 0)
						{
							const auto& caps = child.Children();
							for (size_t k = 0; k < caps.NumberOfDirectives(); k++)
							{
								const auto& cd = caps[k];
								if (strcmp(cd.FQName(), "Capsule") != 0) continue;
								TailorCapsule tc;
								tc.part = ParseBodyPart(AttrStr(cd, "Part", "Other"));
								tc.a = AttrVec3(cd, "A", Vec3{ 0, 0, 0 });
								tc.b = AttrVec3(cd, "B", Vec3{ 0, 0, 0 });
								tc.radius = AttrFloat(cd, "Radius", 0.05f);
								out.capsules.push_back(tc);
							}
						}
						else if (strcmp(cname, "PinnedParticles") == 0)
						{
							const auto& pins = child.Children();
							for (size_t k = 0; k < pins.NumberOfDirectives(); k++)
							{
								const auto& pd = pins[k];
								if (strcmp(pd.FQName(), "Pin") != 0) continue;
								out.pinnedIndices.push_back(AttrInt(pd, "Index", -1));
							}
						}
						else if (strcmp(cname, "SeamEdges") == 0)
						{
							const auto& edges = child.Children();
							for (size_t k = 0; k < edges.NumberOfDirectives(); k++)
							{
								const auto& ed = edges[k];
								if (strcmp(ed.FQName(), "Edge") != 0) continue;
								ShirtSeamEdge se;
								se.kind = ParseSeamKind(AttrStr(ed, "Kind", "neckline"));
								se.panel = ParsePanelName(AttrStr(ed, "Panel", "front"));
								se.a = AttrInt(ed, "A", 0);
								se.b = AttrInt(ed, "B", 0);
								out.seamEdges.push_back(se);
							}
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
		std::string sexmlPath = targetPath;
		std::string dir = ".";
		if (sexmlPath.size() < 6 || sexmlPath.substr(sexmlPath.size() - 6) != ".sexml")
		{
			dir = sexmlPath;
			sexmlPath = JoinPath(dir, "animatrix.cloth.dump.sexml");
		}
		else
		{
			dir = DirNameOf(sexmlPath);
		}

		DumpData dump;
		if (!LoadDumpSexml(sexmlPath.c_str(), dump))
		{
			fprintf(stderr, "Failed to load SEXML dump: %s\n", sexmlPath.c_str());
			return 1;
		}

		std::string bodyPath = JoinPath(dir, dump.bodyObj);
		std::string shirtPath = JoinPath(dir, dump.shirtObj);

		std::vector<Vec3> bodyVerts;
		std::vector<IndexTriangle> bodyTris;
		if (!LoadObj(bodyPath.c_str(), bodyVerts, bodyTris))
		{
			fprintf(stderr, "Failed to load body OBJ: %s\n", bodyPath.c_str());
			return 1;
		}

		std::vector<Vec3> shirtVerts;
		std::vector<IndexTriangle> shirtIdxTris;
		std::vector<int32> triPanels;
		if (!LoadObj(shirtPath.c_str(), shirtVerts, shirtIdxTris, &triPanels))
		{
			fprintf(stderr, "Failed to load shirt OBJ: %s\n", shirtPath.c_str());
			return 1;
		}

		std::vector<ParticleTriangle> shirtTris(shirtIdxTris.size());
		for (size_t i = 0; i < shirtIdxTris.size(); i++)
		{
			shirtTris[i] = ParticleTriangle{ shirtIdxTris[i].a, shirtIdxTris[i].b, shirtIdxTris[i].c };
		}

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
		printf("File:      %s\n", sexmlPath.c_str());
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

	int RunSimulate(cstr targetPath, cstr presetFilter, int32 frames, float damping, cstr outDir)
	{
		std::string bodyPath;
		SimpleDollTailoring dollBody;
		DumpData dump;
		bool loadedSexml = false;

		std::string tp = targetPath;
		if (tp.size() >= 6 && tp.substr(tp.size() - 6) == ".sexml")
		{
			loadedSexml = LoadDumpSexml(tp.c_str(), dump);
			bodyPath = JoinPath(DirNameOf(tp), dump.bodyObj);
		}
		else if (tp.size() >= 4 && tp.substr(tp.size() - 4) == ".obj")
		{
			bodyPath = tp;
			std::string maybeSexml = JoinPath(DirNameOf(tp), "animatrix.cloth.dump.sexml");
			if (FileExists(maybeSexml.c_str())) loadedSexml = LoadDumpSexml(maybeSexml.c_str(), dump);
		}
		else
		{
			std::string sexmlPath = JoinPath(tp, "animatrix.cloth.dump.sexml");
			if (FileExists(sexmlPath.c_str())) loadedSexml = LoadDumpSexml(sexmlPath.c_str(), dump);
			bodyPath = JoinPath(tp, loadedSexml ? dump.bodyObj : std::string("animatrix.cloth.dump.body.obj"));
		}

		std::vector<Vec3> bodyVerts;
		std::vector<IndexTriangle> bodyTris;
		if (!LoadObj(bodyPath.c_str(), bodyVerts, bodyTris))
		{
			fprintf(stderr, "Failed to load body collider OBJ: %s\n", bodyPath.c_str());
			return 1;
		}

		if (loadedSexml && !dump.capsules.empty())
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

		if (outDir && *outDir) MakeDirIfNeeded(outDir);

		printf("Body collider: %d verts, %d tris  (frames=%d, damping=%.2f)\n",
			(int32)bodyVerts.size(), (int32)bodyTris.size(), frames, damping);
		printf("%-12s  %6s  %6s  %9s  %6s  %9s  %6s  %9s\n",
			"Preset", "HemZ", "TopZ", "WaistMono", "Inside", "MaxPenMm", "InvTri", "MotionCm");
		printf("--------------------------------------------------------------------------------\n");

		for (const auto& preset : PRESETS)
		{
			if (presetFilter && strcmp(presetFilter, "all") != 0 && strcmp(presetFilter, preset.key) != 0)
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
				std::string objOut = JoinPath(outDir, std::string("shirt_") + preset.key + ".obj");
				WriteObj(objOut.c_str(), curPos.data(), nP, physics->Triangles(), physics->TriangleCount(),
					physPanels.size() == (size_t)physics->TriangleCount() ? physPanels.data() : nullptr);
			}
		}

		return 0;
	}

	void PrintUsage()
	{
		printf("rococo.tailor.diag - Headless tailoring diagnostic tool\n");
		printf("Usage:\n");
		printf("  rococo.tailor.diag --inspect  <dir-or-animatrix.cloth.dump.sexml>\n");
		printf("  rococo.tailor.diag --simulate <dir-or-sexml-or-body.obj> [--preset all|tee|crop|long|fitted|loose|max] [--frames 600] [--damping 0.30] [--out <dir>]\n");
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
		if (strcmp(argv[i], "--inspect") == 0 && i + 1 < argc)
		{
			doSimulate = false;
			target = argv[++i];
		}
		else if (strcmp(argv[i], "--simulate") == 0 && i + 1 < argc)
		{
			doSimulate = true;
			target = argv[++i];
		}
		else if (strcmp(argv[i], "--preset") == 0 && i + 1 < argc)
		{
			preset = argv[++i];
		}
		else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc)
		{
			frames = atoi(argv[++i]);
			if (frames < 1) frames = 1;
		}
		else if (strcmp(argv[i], "--damping") == 0 && i + 1 < argc)
		{
			damping = (float)atof(argv[++i]);
		}
		else if (strcmp(argv[i], "--out") == 0 && i + 1 < argc)
		{
			outDir = argv[++i];
		}
		else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0)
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
