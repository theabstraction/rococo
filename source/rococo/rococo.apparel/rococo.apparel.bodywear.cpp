// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Tight-fitting bodywear behind IBodywearGeometry (rococo.apparel.h):
// reuses and overlays the character's LOD 0 skinned body mesh. Any overlaid body triangle is reported in CoveredBodyTriangles
// so the body mesh does not render it. Straddling triangles along the garment's cut curve are split cleanly into Fabric (inside)
// and SkinTrim (outside) sub-polygons with interpolated normals, UVs and folded 4-bone skin weights, giving a razor-sharp edge
// with zero sawtooth, zero gaps and zero z-fighting.

#include <rococo.apparel.bodywear.h>
#include <rococo.apparel.covered.h>
#include <rococo.apparel.materials.h>
#include <rococo.apparel.profile.h>
#include "rococo.apparel.internal.h"
#include <rococo.dolls.skinning.h>
#include <rococo.tailor.h>
#include <rococo.maths.h>
#include <rococo.strings.h>
#include <vector>
#include <unordered_map>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_set>

namespace Rococo::Apparel
{
	uint64 NextAttachmentRevision()
	{
		static std::atomic<uint64> revision{ 0 };
		return ++revision;
	}
	namespace
	{
		constexpr float BODYWEAR_OVER_TIGHTS_CLEARANCE = 0.0009f; // 0.9 mm outside body mesh (0.5 mm proud of tights' 0.4 mm) when layered over tights
		constexpr float BODYWEAR_NUDE_CLEARANCE = 0.0f;           // Flush with the hidden body surface (and neck trim at 0.0 mm) on skinned stages
		constexpr float BODYWEAR_STUDIO_NUDE_CLEARANCE = 0.0002f; // 0.2 mm in Garment Studio where the body may be shown translucent/wireframe
		constexpr float BODYWEAR_OVER_NUDE_CLEARANCE = 0.0006f;   // 0.6 mm outside the body when the swimsuit is worn without tights
		constexpr float BODYWEAR_STUDIO_CLEARANCE = 0.0004f;      // 0.4 mm in Garment Studio when body is shown translucent/wireframe
		constexpr float BODYWEAR_RING_HALF_BAND = 0.015f;         // +/- 1.5 cm height band for Ring paint fill
		constexpr float BODYWEAR_COL_COS_LIMIT = 0.978f;          // +/- 12 deg azimuthal band for Column paint fill
		constexpr float BODYWEAR_SKIN_TRIM_GLOSS = 0.1f;
		constexpr float BODYWEAR_RIM_AO_SCALE = 0.72f;            // Subtle ambient-occlusion darkening on the inward boundary rim

		const RGBAb BODYWEAR_FALLBACK_SKIN(222, 184, 160, 0);
		float MeshBodysuitThickness(bool active, const BodywearSettings& settings)
		{
			return active ? clamp(settings.meshBodysuitThicknessMm, 0.0f, 5.0f) * 0.001f : 0.0f;
		}

		FORCE_INLINE Vec3 OffsetPosition(const Vec3& p, const Vec3& n, float offset)
		{
			return offset != 0.0f ? (p + n * offset) : p;
		}

		struct RimPosition
		{
			float x = 0.0f, y = 0.0f, z = 0.0f;
			bool operator==(const RimPosition& o) const { return x == o.x && y == o.y && z == o.z; }
		};

		struct RimEdge
		{
			RimPosition a, b;
			bool operator==(const RimEdge& o) const { return a == o.a && b == o.b; }
		};

		struct RimEdgeHash
		{
			size_t operator()(const RimEdge& e) const
			{
				size_t h = (size_t)1469598103u;
				const float v[6] = { e.a.x, e.a.y, e.a.z, e.b.x, e.b.y, e.b.z };
				for (int i = 0; i < 6; i++)
				{
					float f = v[i] == 0.0f ? 0.0f : v[i];
					uint32 bits = 0;
					memcpy(&bits, &f, sizeof(bits));
					h = (h ^ (size_t)bits) * (size_t)16777619u;
				}
				return h;
			}
		};

		RimEdge ToRimEdge(const Vec3& a, const Vec3& b)
		{
			RimEdge e;
			e.a.x = a.x; e.a.y = a.y; e.a.z = a.z;
			e.b.x = b.x; e.b.y = b.y; e.b.z = b.z;
			return e;
		}

		uint64 MakeUndirectedEdgeKey(int32 a, int32 b)
		{
			if (a > b) std::swap(a, b);
			return ((uint64)(uint32)a << 32) | (uint64)(uint32)b;
		}

		// Blends two sets of 4 palette skin weights, keeping the four heaviest palette entries, weights summing to 65535
		CoveredBodyBoneWeights BlendSkinWeights(const CoveredBodyBoneWeights& a, const CoveredBodyBoneWeights& b, float s)
		{
			int32 bones[8];
			float ws[8];
			int32 count = 0;
			auto add = [&](const CoveredBodyBoneWeights& src, float f)
			{
				for (int k = 0; k < CoveredBodyBoneWeights::MAX_BONES_PER_VERTEX; k++)
				{
					float w = (float)src.weight[k] * f;
					if (w <= 0.0f) continue;
					int32 bone = (int32)src.index[k];
					int32 at = -1;
					for (int j = 0; j < count; j++) if (bones[j] == bone) { at = j; break; }
					if (at < 0) { at = count++; bones[at] = bone; ws[at] = 0.0f; }
					ws[at] += w;
				}
			};
			add(a, 1.0f - s);
			add(b, s);
			for (int i = 0; i < count; i++)
			{
				for (int j = i + 1; j < count; j++)
				{
					if (ws[j] > ws[i]) { std::swap(ws[i], ws[j]); std::swap(bones[i], bones[j]); }
				}
			}
			CoveredBodyBoneWeights r;
			int32 keep = min(count, (int32)CoveredBodyBoneWeights::MAX_BONES_PER_VERTEX);
			float sum = 0.0f;
			for (int i = 0; i < keep; i++) sum += ws[i];
			int32 total = 0;
			for (int i = 0; i < keep; i++)
			{
				r.index[i] = (uint16)bones[i];
				int32 q = sum > 0.0f ? (int32)(ws[i] / sum * 65535.0f + 0.5f) : 0;
				r.weight[i] = (uint16)q;
				total += q;
			}
			if (keep > 0) r.weight[0] = (uint16)clamp((int32)r.weight[0] + 65535 - total, 0, 65535);
			return r;
		}

		RGBAb BlendRgb(RGBAb a, RGBAb b, float t)
		{
			float s = clamp(t, 0.0f, 1.0f);
			auto ch = [s](uint8 ca, uint8 cb) -> uint8
			{
				return (uint8)clamp((int32)(ca + (cb - ca) * s + 0.5f), 0, 255);
			};
			return RGBAb(ch(a.red, b.red), ch(a.green, b.green), ch(a.blue, b.blue), 0);
		}

		float SmoothStep01(float t)
		{
			float x = clamp(t, 0.0f, 1.0f);
			return x * x * (3.0f - 2.0f * x);
		}

		// Welds area-weighted face normal sums by 3D position so coincident vertices across UV seams
		// and body-to-appendage seams extrude along identical outward normals without opening cracks.
		struct SpatialNormalGrid
		{
			static constexpr float CELL_SIZE = 0.0005f;
			static constexpr float WELD_RADIUS_SQ = CELL_SIZE * CELL_SIZE;
			static constexpr size_t EMPTY_HEAD = (size_t)-1;

			struct Entry
			{
				Vec3 pos{ 0, 0, 0 };
				Vec3 normalSum{ 0, 0, 0 };
			};

			std::vector<Entry> entries;
			std::vector<size_t> entryNext;
			std::unordered_map<uint64, size_t> cellHead;

			static uint64 PackCellKey(int32 cx, int32 cy, int32 cz)
			{
				uint64 ux = (uint64)(uint32)(cx + 0x100000) & 0x1FFFFFull;
				uint64 uy = (uint64)(uint32)(cy + 0x100000) & 0x1FFFFFull;
				uint64 uz = (uint64)(uint32)(cz + 0x100000) & 0x1FFFFFull;
				return (ux << 42) | (uy << 21) | uz;
			}

			static void CellCoords(cr_vec3 p, OUT int32& cx, OUT int32& cy, OUT int32& cz)
			{
				cx = (int32)floorf(p.x / CELL_SIZE);
				cy = (int32)floorf(p.y / CELL_SIZE);
				cz = (int32)floorf(p.z / CELL_SIZE);
			}

			void AddMesh(const std::vector<Vec3>& positions, const std::vector<Vec3>& rawFaceNormalSums)
			{
				size_t count = min(positions.size(), rawFaceNormalSums.size());
				entries.reserve(entries.size() + count);
				entryNext.reserve(entryNext.size() + count);
				for (size_t i = 0; i < count; i++)
				{
					if (Dot(rawFaceNormalSums[i], rawFaceNormalSums[i]) <= 1.0e-18f) continue;
					int32 cx = 0;
					int32 cy = 0;
					int32 cz = 0;
					CellCoords(positions[i], OUT cx, OUT cy, OUT cz);
					uint64 key = PackCellKey(cx, cy, cz);
					size_t idx = entries.size();
					entries.push_back(Entry{ positions[i], rawFaceNormalSums[i] });
					auto it = cellHead.find(key);
					if (it == cellHead.end())
					{
						entryNext.push_back(EMPTY_HEAD);
						cellHead.emplace(key, idx);
					}
					else
					{
						entryNext.push_back(it->second);
						it->second = idx;
					}
				}
			}

			Vec3 QueryWeldedNormal(cr_vec3 p, cr_vec3 ownRawSum, cr_vec3 fallback) const
			{
				int32 cx = 0;
				int32 cy = 0;
				int32 cz = 0;
				CellCoords(p, OUT cx, OUT cy, OUT cz);
				bool hasOwn = Dot(ownRawSum, ownRawSum) > 1.0e-18f;
				Vec3 total{ 0, 0, 0 };
				for (int32 dx = -1; dx <= 1; dx++)
				{
					for (int32 dy = -1; dy <= 1; dy++)
					{
						for (int32 dz = -1; dz <= 1; dz++)
						{
							auto it = cellHead.find(PackCellKey(cx + dx, cy + dy, cz + dz));
							if (it == cellHead.end()) continue;
							for (size_t idx = it->second; idx != EMPTY_HEAD; idx = entryNext[idx])
							{
								const auto& e = entries[idx];
								Vec3 d = e.pos - p;
								if (Dot(d, d) > WELD_RADIUS_SQ) continue;
								if (hasOwn && Dot(e.normalSum, ownRawSum) < 0.0f) continue;
								total = total + e.normalSum;
							}
						}
					}
				}
				return NormalizeOr(total, NormalizeOr(ownRawSum, fallback));
			}
		};
	}

	class BodywearGeometry final : public IBodywearGeometry
	{
		struct StoredCorner
		{
			Vec3 position{ 0, 0, 0 }; // On the body surface (bind pose)
			Vec3 normal{ 0, 0, 1 };   // Vertex normal (bind pose)
			Vec3 pushNormal{ 0, 0, 1 }; // Smooth outward normal for optional clearance offset
			Vec2 uv{ 0, 0 };
			CoveredBodyBoneWeights boneWeights;
		};

		enum class EBodywearFabricZone : uint8
		{
			Base = 0,
			MeshTop = 1,
			MeshOverSwimsuit = 2,
			MeshCollar = 3,
			MeshBodysuit = 4 // The mesh bodysuit layer under the leotard, with its own colour, sheerness and gloss
		};

		struct TriMeta
		{
			EBodywearLayer layer = EBodywearLayer::Fabric;
			EBodywearFabricZone zone = EBodywearFabricZone::Base;
			bool isRim = false;
			int32 bodyVert[3] = { -1, -1, -1 }; // Original LOD 0 body vertex indices (-1 for cut corners)
			Vec3 bindCentroid{ 0, 0, 0 };
			Vec3 bindNormal{ 0, 0, 1 };
			float bindHeight = 0.0f;
			Vec2 radialDir{ 1, 0 }; // Unit horizontal direction from torso axis for Column fill
		};

		bool isBuilt = false;
		std::vector<int32> paletteBones;
		float topHeight = 0.0f;
		Vec3 upAxis{ 0, 0, 1 };
		Vec3 forwardAxis{ 1, 0, 0 };
		Vec3 leftAxis{ 0, 1, 0 };

		std::vector<StoredCorner> fabricCorners;    // 3 * fabricTriCount
		std::vector<StoredCorner> skinTrimCorners;  // 3 * skinTrimTriCount (outside portion of straddling body triangles)
		std::vector<TriMeta> triMeta;               // fabricTriCount
		std::vector<uint8> triLayers;               // fabricTriCount
		std::vector<uint8> coveredBodyTriangles;    // all overlaid body triangles (fully inside + straddling)
		std::vector<uint8> fullyCoveredTriangles;   // body triangles completely inside the bodywear

		std::vector<Vec3> posedPositions;
		std::vector<Vec3> posedNormals;
		std::vector<Vec2> posedUVs;

		std::vector<Vec3> posedSkinTrimPositions;
		std::vector<Vec3> posedSkinTrimNormals;
		std::vector<Vec2> posedSkinTrimUVs;

		bool nudeBodysuit = false;
		std::vector<int32> skinTrimBodyTris;
		std::vector<int32> bodysuitFabricBodyTris; // Body triangle of each fabric triangle, or -1 when it is not mesh bodysuit fabric
		std::vector<uint8> excludedNudeTriangles;
		std::vector<StoredCorner> neckTrimCorners;
		std::vector<Vec3> posedNeckTrimPositions;
		std::vector<Vec3> posedNeckTrimNormals;
		std::vector<Vec2> posedNeckTrimUVs;

		struct BodysuitRim
		{
			StoredCorner outerA, outerB;
			StoredCorner innerA, innerB;
			Vec3 normal{ 0, 0, 1 };
			int32 bodyTri = -1;
			bool leotard = false; // Wall from the leotard down to the mesh bodysuit; otherwise from the bodysuit down to the body
		};
		struct AppendageBodysuit
		{
			std::vector<StoredCorner> fabric;
			std::vector<uint8> fabricIsRim;
			std::vector<uint8> fabricZone;
			std::vector<int32> attachmentPalette;
			std::vector<StoredCorner> nude;
			std::vector<StoredCorner> neckTrim;
			std::vector<uint8> covered;
			std::vector<BodysuitRim> rims;
		};
		std::vector<AppendageBodysuit> appendageBodysuits;
		std::vector<BodysuitRim> bodysuitRims;
		bool meshBodysuitActive = false;
		float studioThickness = 0.0f;
		float builtExtrusionMeters = 0.0f;
		uint64 attachmentRevision = 0;
		Vec3 attachmentCollarAxis{ 0, 0, 0 };
		float attachmentCollarTop = 0.0f;
		float attachmentKeyholeTop = 0.0f;
		float attachmentNeckBase = 0.0f;

		void BuildBodysuitRims(const std::vector<StoredCorner>& corners, const std::vector<uint8>& zones, const std::vector<uint8>& rimFlags,
			const std::vector<int32>* bodyTris, std::vector<BodysuitRim>& out)
		{
			struct LeotardEdge
			{
				size_t corner = 0;
				size_t next = 0;
			};
			std::unordered_set<RimEdge, RimEdgeHash> bodysuitEdges;
			std::unordered_map<RimEdge, LeotardEdge, RimEdgeHash> leotardEdges;
			size_t nTris = corners.size() / 3;
			const StoredCorner* c = corners.data();
			bodysuitEdges.reserve(nTris * 3);
			for (size_t i = 0; i < nTris; i++)
			{
				bool isBodysuit = i < zones.size() && zones[i] == (uint8)EBodywearFabricZone::MeshBodysuit;
				bool isRim = i < rimFlags.size() && rimFlags[i] != 0;
				if (isRim) continue;
				for (size_t k = 0; k < 3; k++)
				{
					size_t p = i * 3 + k;
					size_t q = i * 3 + (k + 1) % 3;
					if (isBodysuit)
					{
						bodysuitEdges.insert(ToRimEdge(c[p].position, c[q].position));
					}
					else
					{
						Vec3 a = OffsetPosition(c[p].position, c[p].pushNormal, -builtExtrusionMeters);
						Vec3 b = OffsetPosition(c[q].position, c[q].pushNormal, -builtExtrusionMeters);
						LeotardEdge le;
						le.corner = p;
						le.next = q;
						leotardEdges.emplace(ToRimEdge(a, b), le);
					}
				}
			}
			for (size_t i = 0; i < nTris; i++)
			{
				if (i >= zones.size() || zones[i] != (uint8)EBodywearFabricZone::MeshBodysuit) continue;
				for (size_t k = 0; k < 3; k++)
				{
					size_t p = i * 3 + k;
					size_t q = i * 3 + (k + 1) % 3;
					RimEdge reverse = ToRimEdge(c[q].position, c[p].position);
					if (bodysuitEdges.find(reverse) != bodysuitEdges.end()) continue;
					BodysuitRim rim;
					rim.bodyTri = bodyTris && i < bodyTris->size() ? (*bodyTris)[i] : -1;
					auto le = leotardEdges.find(reverse);
					Vec3 surfaceNormal = NormalizeOr(c[i * 3].pushNormal + c[i * 3 + 1].pushNormal + c[i * 3 + 2].pushNormal, c[p].pushNormal);
					if (le != leotardEdges.end())
					{
						// Existing extruded leotards already have their own rim
						if (builtExtrusionMeters > 0.0f)
						{
							rim.outerA = c[p]; rim.outerB = c[q];
							rim.innerA = c[p]; rim.innerB = c[q];
							rim.leotard = false;
						}
						else
						{
							rim.outerA = c[le->second.corner];
							rim.outerB = c[le->second.next];
							rim.innerA = c[q];
							rim.innerB = c[p];
							rim.leotard = true;
						}
					}
					else
					{
						rim.outerA = c[p]; rim.outerB = c[q];
						rim.innerA = c[p]; rim.innerB = c[q];
					}
					Vec3 edge = rim.outerB.position - rim.outerA.position;
					rim.normal = NormalizeOr(Cross(surfaceNormal, edge), surfaceNormal);
					out.push_back(rim);
				}
			}
		}

		// Walls from the raised leotard down to the surface beneath it, on cut edges that have no wall yet.
		// Body and face fabric are considered together so their shared seam does not gain an internal wall.
		void BuildLeotardWalls(float minimumHeight)
		{
			if (builtExtrusionMeters > 0.0f) return; // Extruded leotards already have side walls
			std::unordered_set<RimEdge, RimEdgeHash> leotardEdges;
			std::unordered_set<RimEdge, RimEdgeHash> existingWalls;
			size_t nBody = fabricCorners.size() / 3;
			size_t total = nBody;
			for (const auto& ap : appendageBodysuits) total += ap.fabric.size() / 3;
			leotardEdges.reserve(total * 3);

			auto recordExisting = [&](const std::vector<BodysuitRim>& rims)
			{
				for (const auto& r : rims)
				{
					if (r.leotard) existingWalls.insert(ToRimEdge(r.outerA.position, r.outerB.position));
				}
			};
			recordExisting(bodysuitRims);
			for (const auto& ap : appendageBodysuits) recordExisting(ap.rims);

			auto isLeotardTri = [&](int32 appendage, size_t tri) -> bool
			{
				if (appendage < 0)
				{
					return tri < triMeta.size() && !triMeta.data()[tri].isRim && triMeta.data()[tri].zone != EBodywearFabricZone::MeshBodysuit;
				}
				const auto& ap = appendageBodysuits[(size_t)appendage];
				if (tri < ap.fabricIsRim.size() && ap.fabricIsRim.data()[tri]) return false;
				return tri >= ap.fabricZone.size() || ap.fabricZone.data()[tri] != (uint8)EBodywearFabricZone::MeshBodysuit;
			};

			int32 appendageCount = (int32)appendageBodysuits.size();
			for (int32 pass = 0; pass < 2; pass++)
			{
				for (int32 ai = -1; ai < appendageCount; ai++)
				{
					const std::vector<StoredCorner>& corners = ai < 0 ? fabricCorners : appendageBodysuits[(size_t)ai].fabric;
					const StoredCorner* c = corners.data();
					size_t nTris = corners.size() / 3;
					for (size_t i = 0; i < nTris; i++)
					{
						if (!isLeotardTri(ai, i)) continue;
						for (size_t k = 0; k < 3; k++)
						{
							const StoredCorner& a = c[i * 3 + k];
							const StoredCorner& b = c[i * 3 + (k == 2 ? 0 : k + 1)];
							RimEdge e = ToRimEdge(a.position, b.position);
							if (pass == 0)
							{
								leotardEdges.insert(e);
								continue;
							}
							if (leotardEdges.find(ToRimEdge(b.position, a.position)) != leotardEdges.end()) continue;
							if (existingWalls.find(e) != existingWalls.end()) continue;
							float h = Dot((a.position + b.position) * 0.5f, upAxis);
							if (h < minimumHeight) continue;
							BodysuitRim rim;
							rim.outerA = a; rim.outerB = b;
							rim.innerA = b; rim.innerB = a;
							rim.leotard = true;
							Vec3 surfaceNormal = NormalizeOr(c[i * 3].pushNormal + c[i * 3 + 1].pushNormal + c[i * 3 + 2].pushNormal, a.pushNormal);
							rim.normal = NormalizeOr(Cross(surfaceNormal, b.position - a.position), surfaceNormal);
							if (ai < 0) bodysuitRims.push_back(rim);
							else appendageBodysuits[(size_t)ai].rims.push_back(rim);
						}
					}
				}
			}
		}

		static bool RimDrawn(const BodysuitRim& rim, float thickness)
		{
			return rim.leotard || thickness > 0.0f;
		}

		bool BodyRimDrawn(const BodysuitRim& rim, float thickness) const
		{
			if (!RimDrawn(rim, thickness)) return false;
			if (!rim.leotard && rim.bodyTri >= 0 && (size_t)rim.bodyTri < excludedNudeTriangles.size() && excludedNudeTriangles[(size_t)rim.bodyTri] != 0) return false;
			return true;
		}

		static void RimCorners(const BodysuitRim& rim, float thickness, float leotardOffset, OUT StoredCorner out[6])
		{
			float outerOffset = rim.leotard ? leotardOffset : thickness;
			float innerOffset = rim.leotard ? thickness : 0.0f;
			StoredCorner aOut = rim.outerA, bOut = rim.outerB, aIn = rim.innerA, bIn = rim.innerB;
			aOut.position = OffsetPosition(aOut.position, aOut.pushNormal, outerOffset);
			bOut.position = OffsetPosition(bOut.position, bOut.pushNormal, outerOffset);
			aIn.position = OffsetPosition(aIn.position, aIn.pushNormal, innerOffset);
			bIn.position = OffsetPosition(bIn.position, bIn.pushNormal, innerOffset);
			aOut.normal = aIn.normal = bOut.normal = bIn.normal = rim.normal;
			out[0] = aOut; out[1] = aIn; out[2] = bIn;
			out[3] = aOut; out[4] = bIn; out[5] = bOut;
		}

		std::unordered_map<int32, RGBAb> paintedTriangles;

		void SyncPosedFromBind()
		{
			size_t n = fabricCorners.size();
			posedPositions.resize(n);
			posedNormals.resize(n);
			posedUVs.resize(n);
			for (size_t i = 0; i < n; i++)
			{
				bool isBodysuit = meshBodysuitActive && i / 3 < triMeta.size() && triMeta[i / 3].zone == EBodywearFabricZone::MeshBodysuit;
				float studioOffset = meshBodysuitActive ? (isBodysuit ? studioThickness : BODYWEAR_STUDIO_CLEARANCE + studioThickness) : BODYWEAR_STUDIO_CLEARANCE;
				posedPositions[i] = OffsetPosition(fabricCorners[i].position, fabricCorners[i].pushNormal, studioOffset);
				posedNormals[i] = fabricCorners[i].normal;
				posedUVs[i] = fabricCorners[i].uv;
			}

			size_t ns = skinTrimCorners.size();
			posedSkinTrimPositions.resize(ns);
			posedSkinTrimNormals.resize(ns);
			posedSkinTrimUVs.resize(ns);
			for (size_t i = 0; i < ns; i++)
			{
				posedSkinTrimPositions[i] = nudeBodysuit ? (skinTrimCorners[i].position + skinTrimCorners[i].pushNormal * BODYWEAR_STUDIO_NUDE_CLEARANCE) : skinTrimCorners[i].position;
				posedSkinTrimNormals[i] = skinTrimCorners[i].normal;
				posedSkinTrimUVs[i] = skinTrimCorners[i].uv;
			}
			size_t nn = neckTrimCorners.size();
			posedNeckTrimPositions.resize(nn);
			posedNeckTrimNormals.resize(nn);
			posedNeckTrimUVs.resize(nn);
			for (size_t i = 0; i < nn; i++)
			{
				posedNeckTrimPositions[i] = neckTrimCorners[i].position;
				posedNeckTrimNormals[i] = neckTrimCorners[i].normal;
				posedNeckTrimUVs[i] = neckTrimCorners[i].uv;
			}
		}

		static void ResolveZoneAppearance(EBodywearFabricZone zone, const BodywearSettings& settings, const GarmentMaterial& baseMat, OUT RGBAb& outRgb, OUT float& outSheer)
		{
			const bool isUnderbust = (settings.swimsuitMeshTop == ESwimsuitMeshTop::UnderbustTurtleneck);
			switch (zone)
			{
			case EBodywearFabricZone::MeshTop:
				outRgb = isUnderbust ? settings.meshTopColour : baseMat.colour;
				outSheer = clamp(settings.meshTopSheerness, 0.0f, 1.0f);
				return;
			case EBodywearFabricZone::MeshCollar:
				outRgb = settings.meshCollarColour;
				outSheer = clamp(settings.meshCollarSheerness, 0.0f, 1.0f);
				return;
			case EBodywearFabricZone::MeshOverSwimsuit:
			{
				float sSwim = clamp(settings.sheerness, 0.0f, 1.0f);
				float sMesh = clamp(settings.meshTopSheerness, 0.0f, 1.0f);
				float aSwim = 1.0f - sSwim;
				float aMesh = 1.0f - sMesh;
				float aTotal = aMesh + aSwim * (1.0f - aMesh);
				outSheer = clamp(1.0f - aTotal, 0.0f, 1.0f);
				outRgb = aTotal > 1.0e-5f
					? BlendRgb(baseMat.colour, settings.meshTopColour, aMesh / aTotal)
					: settings.meshTopColour;
				return;
			}
			case EBodywearFabricZone::MeshBodysuit:
				outRgb = settings.meshBodysuitColour;
				outSheer = clamp(settings.meshBodysuitSheerness, 0.0f, 1.0f);
				return;
			case EBodywearFabricZone::Base:
			default:
				outRgb = baseMat.colour;
				outSheer = clamp(settings.sheerness, 0.0f, 1.0f);
				return;
			}
		}

		static float FabricGloss(EBodywearFabricZone zone, const BodywearSettings& settings, const GarmentMaterial& baseMat)
		{
			if (zone == EBodywearFabricZone::MeshBodysuit) return clamp(settings.meshBodysuitGloss, 0.0f, 1.0f);
			return baseMat.gloss;
		}

		static RGBAb PackSheerColour(RGBAb rgb, float sheer, bool sheerShader)
		{
			if (sheerShader)
			{
				uint8 sheerByte = (uint8)clamp((int32)(sheer * 255.0f + 0.5f), 0, 255);
				return RGBAb(rgb.red, rgb.green, rgb.blue, sheerByte);
			}
			return BlendRgb(BODYWEAR_FALLBACK_SKIN, rgb, 1.0f - sheer);
		}

		RGBAb CornerColourForTriangle(int32 triIdx, const BodywearSettings& settings, const GarmentMaterial& baseMat, bool sheerShader) const
		{
			EBodywearFabricZone zone = (triIdx >= 0 && (size_t)triIdx < triMeta.size()) ? triMeta[(size_t)triIdx].zone : EBodywearFabricZone::Base;
			RGBAb rgb = baseMat.colour;
			float sheer = 0.0f;
			ResolveZoneAppearance(zone, settings, baseMat, OUT rgb, OUT sheer);

			auto it = paintedTriangles.find(triIdx);
			if (it != paintedTriangles.end())
			{
				rgb = it->second;
			}

			bool isRim = triIdx >= 0 && (size_t)triIdx < triMeta.size() && triMeta[(size_t)triIdx].isRim;
			if (isRim)
			{
				rgb = BlendRgb(RGBAb(0, 0, 0, 0), rgb, BODYWEAR_RIM_AO_SCALE);
			}

			return PackSheerColour(rgb, sheer, sheerShader);
		}

	public:
		bool IsBuilt() const override { return isBuilt; }

		void Clear() override
		{
			attachmentRevision = NextAttachmentRevision();
			isBuilt = false;
			topHeight = 0.0f;
			paletteBones.clear();
			fabricCorners.clear();
			skinTrimCorners.clear();
			triMeta.clear();
			bodysuitFabricBodyTris.clear();
			triLayers.clear();
			coveredBodyTriangles.clear();
			fullyCoveredTriangles.clear();
			posedPositions.clear();
			posedNormals.clear();
			posedUVs.clear();
			posedSkinTrimPositions.clear();
			posedSkinTrimNormals.clear();
			posedSkinTrimUVs.clear();
			nudeBodysuit = false;
			skinTrimBodyTris.clear();
			excludedNudeTriangles.clear();
			neckTrimCorners.clear();
			posedNeckTrimPositions.clear();
			posedNeckTrimNormals.clear();
			posedNeckTrimUVs.clear();
			appendageBodysuits.clear();
			bodysuitRims.clear();
			meshBodysuitActive = false;
			builtExtrusionMeters = 0.0f;
		}

		void Build(const DollApparelSource& doll, cstr foldHelpers, uint32 bonePaletteCapacity, const BodywearSettings& settings) override
		{
			Clear();

			if (!doll.body)
			{
				Throw(0, "IBodywearGeometry::Build: the bodywear cannot be made because the doll has no body sub model");
			}
			if (!doll.pose)
			{
				Throw(0, "IBodywearGeometry::Build: the bodywear cannot be made because the body %s has no pose", doll.body->Name());
			}
			if (doll.body->GetLODCount() <= 0)
			{
				Throw(0, "IBodywearGeometry::Build: the body %s has no LOD", doll.body->Name());
			}

			ApparelProfileScope bodywearBuildScope(EApparelProfileSlot::GenBodywear);
			ApparelProfilePhase bodywearPhase;
			auto* subModel = doll.body;
			auto* pose = doll.pose;
			auto& lod = subModel->Lod(0);
			auto bones = subModel->GetBoneArray();

			// 1. Measure the doll model-agnostically from its body capsules
			BindDollTailoring bindBody;
			for (int32 i = 0; doll.capsules && i < doll.capsuleCount && i < Dolls::Weapons::MAX_BODY_CAPSULES; i++)
			{
				auto& c = doll.capsules[i];
				int32 from = FindBoneByName(bones, c.from.c_str());
				int32 to = FindBoneByName(bones, c.to.c_str());
				if (from < 0 || to < 0)
				{
					Throw(0, "The bodywear of body %s: (BodyCapsule (Name %s) ...): skeleton has no bone %s",
						subModel->Name(), c.name.c_str(), from < 0 ? c.from.c_str() : c.to.c_str());
				}
				Tailor::TailorCapsule cap;
				cap.a = pose->GetBindWorld(from).GetPosition() + c.fromOffset;
				cap.b = pose->GetBindWorld(to).GetPosition() + c.toOffset;
				cap.radius = c.radius;
				cap.part = ToTailorPart(c.part);
				bindBody.capsules.push_back(cap);
			}
			bindBody.forward = NormalizeOr(doll.modelForward, Vec3{ 1, 0, 0 });
			bindBody.up = Vec3{ 0, 0, 1 };

			AutoFree<Tailor::ITailorSupervisor> tailor(Tailor::CreateTailor());
			Tailor::TailorMeasurements measurements;
			if (!tailor->TryMeasure(bindBody, measurements))
			{
				Throw(0, "The bodywear of body %s: doll file has no Torso capsule to measure", subModel->Name());
			}
			Tailor::TrousersMeasurements tm;
			if (!Tailor::TryMeasureTrousers(bindBody, measurements, tm))
			{
				Throw(0, "The bodywear of body %s: doll file has no Thigh capsules on both sides", subModel->Name());
			}

			upAxis = measurements.up;
			forwardAxis = measurements.forward;
			leftAxis = measurements.left;

			// 2. Build folded 4-bone skin weights identical to the body's own covered skin
			std::vector<int32> foldTargets(bones.nElements);
			AutoFree<Dolls::Skinning::ISubModelSkin> skin;
			try
			{
				(void)Dolls::Skinning::MapSkinFolds(bones, foldHelpers ? foldHelpers : "", foldTargets.data(), (int32)foldTargets.size());
				skin = Dolls::Skinning::BuildSubModelSkin(lod, (int32)bones.nElements, bonePaletteCapacity, { foldTargets.data(), foldTargets.size() });
			}
			catch (IException& ex)
			{
				Throw(ex.ErrorCode(), "IBodywearGeometry::Build: skin of body %s could not be built: %s", subModel->Name(), ex.Message());
			}
			auto weights = skin->VertexWeights();
			auto pb = skin->PaletteBones();
			paletteBones.assign(pb.data, pb.data + pb.nElements);
			auto toWeights = [](const Dolls::Skinning::SkinWeights4& w)
			{
				CoveredBodyBoneWeights r;
				for (int k = 0; k < CoveredBodyBoneWeights::MAX_BONES_PER_VERTEX; k++)
				{
					r.index[k] = (uint16)w.bone[k];
					r.weight[k] = w.weight[k];
				}
				return r;
			};

			// 3. Gather LOD 0 body vertices and triangles in exact BuildCoveredBodySkin order
			auto vertices = lod.GetVertexArray();
			size_t nVerts = vertices.nElements;
			std::vector<Vec3> bodyPos(nVerts);
			std::vector<Vec3> rawBodyNormals(nVerts, Vec3{ 0, 0, 0 });
			for (size_t i = 0; i < nVerts; i++) bodyPos[i] = vertices.data[i].position;

			std::vector<Maths::Triangulation::IndexTriangle> bodyTris;
			for (int32 s = 0; s < lod.GetSectionCount(); s++)
			{
				auto tris = lod.GetSection(s).GetTriangleArray();
				for (size_t t = 0; t < tris.nElements; t++)
				{
					const auto& tri = tris.data[t];
					bodyTris.push_back(Maths::Triangulation::IndexTriangle{ tri.A, tri.B, tri.C });
					Vec3 e1 = bodyPos[(size_t)tri.B] - bodyPos[(size_t)tri.A];
					Vec3 e2 = bodyPos[(size_t)tri.C] - bodyPos[(size_t)tri.A];
					Vec3 fn = -Cross(e1, e2);
					rawBodyNormals[(size_t)tri.A] = rawBodyNormals[(size_t)tri.A] + fn;
					rawBodyNormals[(size_t)tri.B] = rawBodyNormals[(size_t)tri.B] + fn;
					rawBodyNormals[(size_t)tri.C] = rawBodyNormals[(size_t)tri.C] + fn;
				}
			}

			SpatialNormalGrid normalGrid;
			normalGrid.AddMesh(bodyPos, rawBodyNormals);
			for (int32 ai = 0; doll.appendages && ai < doll.appendageCount; ai++)
			{
				const auto* appModel = doll.appendages[ai];
				if (!appModel || appModel->GetLODCount() <= 0) continue;
				auto& appLod = appModel->Lod(0);
				auto av = appLod.GetVertexArray();
				std::vector<Vec3> appPos(av.nElements, Vec3{ 0, 0, 0 });
				std::vector<Vec3> appRawNormals(av.nElements, Vec3{ 0, 0, 0 });
				for (size_t i = 0; i < av.nElements; i++) appPos[i] = av.data[i].position;
				uint64 skipped = doll.appendageSkippedSections ? doll.appendageSkippedSections[ai] : 0;
				for (int32 s = 0; s < appLod.GetSectionCount(); s++)
				{
					if (s < 64 && (skipped & (uint64(1) << s)) != 0) continue;
					auto tris = appLod.GetSection(s).GetTriangleArray();
					for (size_t t = 0; t < tris.nElements; t++)
					{
						const auto& tri = tris.data[t];
						Vec3 fn = -Cross(appPos[(size_t)tri.B] - appPos[(size_t)tri.A], appPos[(size_t)tri.C] - appPos[(size_t)tri.A]);
						appRawNormals[(size_t)tri.A] = appRawNormals[(size_t)tri.A] + fn;
						appRawNormals[(size_t)tri.B] = appRawNormals[(size_t)tri.B] + fn;
						appRawNormals[(size_t)tri.C] = appRawNormals[(size_t)tri.C] + fn;
					}
				}
				normalGrid.AddMesh(appPos, appRawNormals);
			}

			std::vector<Vec3> smoothNormals(nVerts, Vec3{ 0, 0, 0 });
			for (size_t i = 0; i < nVerts; i++)
			{
				smoothNormals[i] = normalGrid.QueryWeldedNormal(bodyPos[i], rawBodyNormals[i], NormalizeOr(vertices.data[i].normal, Vec3{ 0, 0, 1 }));
			}

			size_t nBodyTris = bodyTris.size();
			coveredBodyTriangles.assign(nBodyTris, 0);
			fullyCoveredTriangles.assign(nBodyTris, 0);
			if (nBodyTris == 0)
			{
				isBuilt = true;
				return;
			}

			std::vector<uint32> regions(nBodyTris, Tailor::BodyRegionMask::Any);
			Tailor::ClassifyBodyTrianglesByRegion(bindBody, measurements, bodyPos.data(), (int32)nVerts, bodyTris.data(), (int32)nBodyTris, regions.data());

			const uint32 allowedMask = Tailor::BodyRegionMask::Pelvis | Tailor::BodyRegionMask::LeftLeg | Tailor::BodyRegionMask::RightLeg | Tailor::BodyRegionMask::Torso;
			const uint32 excludedMask = Tailor::BodyRegionMask::LeftArm | Tailor::BodyRegionMask::RightArm | Tailor::BodyRegionMask::Head;

			bodywearPhase.Next(EApparelProfileSlot::GenBodywearMeasureSkin);
			// 4. Measure the pelvis lateral midline, half-width, and true groin/crotch saddle height from the body mesh.
			//    Centering lateral distance on the pelvis mesh midline keeps the groin V-cut symmetric even if the
			//    upper torso capsules sit slightly off-center from the pelvis. Filtering for downward-facing midline
			//    vertices isolates the actual crotch underside cleanly on any body mesh.
			float waistH = tm.waistHeight;
			float crotchH = tm.crotchHeight;
			float pelvisMinY = 0.0f;
			float pelvisMaxY = 0.0f;
			bool foundPelvisVert = false;
			for (size_t t = 0; t < nBodyTris; t++)
			{
				uint32 reg = regions[t];
				if ((reg & allowedMask) == 0 || (reg & excludedMask) != 0) continue;
				const auto& tri = bodyTris[t];
				const int32 idx[3] = { tri.a, tri.b, tri.c };
				for (int k = 0; k < 3; k++)
				{
					const Vec3& p = bodyPos[(size_t)idx[k]];
					float h = Dot(p, upAxis);
					if (h >= crotchH - 0.06f && h <= waistH)
					{
						float y = Dot(p - measurements.torsoAxis, leftAxis);
						if (!foundPelvisVert)
						{
							pelvisMinY = y;
							pelvisMaxY = y;
							foundPelvisVert = true;
						}
						else
						{
							pelvisMinY = min(pelvisMinY, y);
							pelvisMaxY = max(pelvisMaxY, y);
						}
					}
				}
			}
			float pelvisMidY = foundPelvisVert ? 0.5f * (pelvisMinY + pelvisMaxY) : 0.0f;
			float bodyHalfWidth = foundPelvisVert ? max(0.5f * (pelvisMaxY - pelvisMinY), 0.10f) : max(tm.hipRadius, 0.12f);

			float thighTopH = 0.5f * (Dot(tm.legs[0].hip, upAxis) + Dot(tm.legs[1].hip, upAxis));
			float kneeH = 0.5f * (Dot(tm.legs[0].knee, upAxis) + Dot(tm.legs[1].knee, upAxis));
			float midThighH = 0.5f * (thighTopH + kneeH);
			float crotchSearchMinH = min(midThighH, tm.crotchHeight - 0.06f);
			float crotchSearchMaxH = min(waistH - 0.04f, thighTopH + 0.05f);
			float crotchMidlineHalfW = max(tm.hipRadius * 0.18f, 0.025f);
			float maxCrotchDepth = max(tm.hipRadius, 0.12f);

			float groinMeshMinH = tm.crotchHeight;
			bool foundGroinVert = false;
			float groinFallbackMinH = tm.crotchHeight;
			bool foundGroinFallback = false;

			for (size_t t = 0; t < nBodyTris; t++)
			{
				uint32 reg = regions[t];
				if ((reg & allowedMask) == 0 || (reg & excludedMask) != 0) continue;
				const auto& tri = bodyTris[t];
				const int32 idx[3] = { tri.a, tri.b, tri.c };
				for (int k = 0; k < 3; k++)
				{
					size_t vi = (size_t)idx[k];
					const Vec3& p = bodyPos[vi];
					float h = Dot(p, upAxis);
					if (h < crotchSearchMinH || h > crotchSearchMaxH) continue;

					Vec3 rel = p - measurements.torsoAxis;
					float absY = fabsf(Dot(rel, leftAxis) - pelvisMidY);
					if (absY > crotchMidlineHalfW) continue;

					float absX = fabsf(Dot(rel, forwardAxis));
					if (absX > maxCrotchDepth) continue;

					float nUp = Dot(smoothNormals[vi], upAxis);
					if (nUp < -0.50f)
					{
						if (!foundGroinVert || h < groinMeshMinH)
						{
							groinMeshMinH = h;
							foundGroinVert = true;
						}
					}
					else if (nUp < -0.30f)
					{
						if (!foundGroinFallback || h < groinFallbackMinH)
						{
							groinFallbackMinH = h;
							foundGroinFallback = true;
						}
					}
				}
			}

			float groinSaddleH = foundGroinVert ? groinMeshMinH : (foundGroinFallback ? groinFallbackMinH : tm.crotchHeight);
			groinSaddleH = clamp(groinSaddleH, midThighH, waistH - 0.08f);

			// 5. V-cut bodywear signed distance function (shared groin & V-cut leg openings for VCutBriefs and VCutSwimsuit):
			//    - On the front, both leg openings meet closely at the groin apex (tiny frontGussetHalfW at groinSaddleH)
			//      and rise symmetrically at settings.vCutAngleDegrees (30 to 60 deg) so the cut follows the V of the inner
			//      legs right into the groin without a flat horizontal tab onto the upper inner thigh.
			//    - Underneath and on the back, a fuller gusset keeps the crotch underside and lower glutes covered and
			//      sweeps up to meet the exact same side height at the outer hip.
			//    - VCutBriefs: top edge height is controlled by settings.briefHeight (0.45 to 1.15 of crotch-to-waist span,
			//      default 0.62 just under the hip, 1.0 at the waist, up to 1.15 just above the waist), with a gentle front V dip.
			//    - VCutSwimsuit: continues up over the bust; top edge follows the mesh-measured upper side of the bustline
			//      in front, passes cleanly under the arms at the sides, and curves downwards at the back by settings.backCurve.
			const bool isBriefs = (settings.style == EBodywearStyle::VCutBriefs);
			const bool isSwimsuit = (settings.style == EBodywearStyle::VCutSwimsuit);
			const bool isLeotard = (settings.style == EBodywearStyle::Leotard);
			const float extrusionMeters = (isBriefs || isLeotard) ? clamp(settings.extrusionMm, 0.0f, 3.0f) * 0.001f : 0.0f;
			builtExtrusionMeters = extrusionMeters;
			studioThickness = clamp(settings.meshBodysuitThicknessMm, 0.0f, 5.0f) * 0.001f;
			const bool isUnderbustMeshTop = isSwimsuit && (settings.swimsuitMeshTop == ESwimsuitMeshTop::UnderbustTurtleneck);
			const bool hasSwimsuitMeshTop = isSwimsuit && (settings.swimsuitMeshTop != ESwimsuitMeshTop::None);
			const bool swimsuitMeshSleeved = isSwimsuit && (settings.swimsuitMeshTop == ESwimsuitMeshTop::Sleeved || isUnderbustMeshTop);
			const bool hasUpperTorsoOverlay = hasSwimsuitMeshTop || isLeotard;
			float pelvisSpan = max(waistH - crotchH, 0.08f);
			float briefHeightFrac = clamp(settings.briefHeight, 0.45f, 1.15f);
			float topBaseH = crotchH + pelvisSpan * briefHeightFrac;

			// Compute the neck cut height once so the nude bodysuit and turtle-neck mesh top meet at the exact same collar height.
			float headBottomH = FLT_MAX;
			for (const auto& cap : bindBody.capsules)
			{
				if (cap.part == Tailor::ETailorBodyPart::Head)
				{
					float bottom = min(Dot(cap.a, upAxis), Dot(cap.b, upAxis)) - cap.radius;
					headBottomH = min(headBottomH, bottom);
				}
			}
			float defaultNeckCutH = measurements.neckBaseHeight;
			{
				float neckExtension = 0.25f * max(measurements.neckRadius, 0.0f);
				if (headBottomH < FLT_MAX && headBottomH > defaultNeckCutH)
				{
					neckExtension = min(0.5f * (headBottomH - defaultNeckCutH), max(measurements.neckRadius, 0.0f));
				}
				defaultNeckCutH += neckExtension;
			}
			float neckCutH = defaultNeckCutH;
			float neckAxisX = 0.0f;
			float neckAxisY = pelvisMidY;
			float neckCylR = max(measurements.neckRadius, 0.045f);
			float collarBottomH = defaultNeckCutH - 0.015f;

			float torsoSpanShared = max(measurements.neckBaseHeight - waistH, 0.25f);
			float armpitHShared = waistH + torsoSpanShared * 0.72f;
			if (measurements.hasArms)
			{
				float shoulderH = 0.5f * (Dot(measurements.shoulders[0], upAxis) + Dot(measurements.shoulders[1], upAxis));
				armpitHShared = shoulderH - measurements.armRadius;
			}
			armpitHShared = clamp(armpitHShared, waistH + torsoSpanShared * 0.50f, measurements.neckBaseHeight - torsoSpanShared * 0.08f);

			float chestMidY = pelvisMidY;
			float chestHalfWidth = max(measurements.halfWidth * 0.85f, 0.12f);
			float leftNippleY = chestHalfWidth * 0.48f;
			float rightNippleY = -chestHalfWidth * 0.48f;
			float leftCupTopH = topBaseH;
			float rightCupTopH = topBaseH;
			float leftSideTopH = topBaseH;
			float rightSideTopH = topBaseH;
			float sideTopH = topBaseH;
			float underbustH = waistH + torsoSpanShared * 0.30f;
			float cleftBustH = waistH + torsoSpanShared * 0.52f; // Height of the forward-most points of the current, possibly morphed, body
			float cupArcRadius = clamp(settings.cupRadius, 0.1f, 0.35f);
			float backDrop = 0.0f;
			float chestDepthScale = max(measurements.halfDepth * 0.50f, 0.04f);

			auto evalCupArc = [](float y, float centerY, float crownH, float radius) -> float
			{
				float dy = min(fabsf(y - centerY), radius * 0.99f);
				return crownH - (radius - sqrtf(max(radius * radius - dy * dy, 0.0f)));
			};

			if (isSwimsuit || isLeotard)
			{
				float chestMinY = 0.0f;
				float chestMaxY = 0.0f;
				bool foundChestVert = false;
				for (size_t t = 0; t < nBodyTris; t++)
				{
					uint32 reg = regions[t];
					if ((reg & allowedMask) == 0 || (reg & excludedMask) != 0) continue;
					const auto& tri = bodyTris[t];
					const int32 idx[3] = { tri.a, tri.b, tri.c };
					for (int k = 0; k < 3; k++)
					{
						const Vec3& p = bodyPos[(size_t)idx[k]];
						float h = Dot(p, upAxis);
						if (h >= waistH + torsoSpanShared * 0.15f && h <= armpitHShared + 0.02f)
						{
							float y = Dot(p - measurements.torsoAxis, leftAxis);
							if (!foundChestVert)
							{
								chestMinY = y;
								chestMaxY = y;
								foundChestVert = true;
							}
							else
							{
								chestMinY = min(chestMinY, y);
								chestMaxY = max(chestMaxY, y);
							}
						}
					}
				}
				if (foundChestVert)
				{
					chestMidY = 0.5f * (chestMinY + chestMaxY);
					chestHalfWidth = max(0.5f * (chestMaxY - chestMinY), 0.10f);
				}
			}

			if (isSwimsuit || isLeotard)
			{
				float neckH = measurements.neckBaseHeight;
				float torsoSpan = torsoSpanShared;
				float armpitH = armpitHShared;

				// Locate the left and right nipples as the forward-most torso vertices (max projection along forwardAxis)
				// on each side of the chest. The lateral distance from the chest midline to each nipple gives that side's
				// breast radius, placing each upper cup crown at nippleHeight + breastRadius.
				float nippleSearchMinH = waistH + torsoSpan * 0.22f;
				float nippleSearchMaxH = min(armpitH + 0.03f, neckH - torsoSpan * 0.10f);
				bool foundLeftNipple = false;
				bool foundRightNipple = false;
				float leftMaxX = -FLT_MAX;
				float rightMaxX = -FLT_MAX;
				float leftNippleH = waistH + torsoSpan * 0.52f;
				float rightNippleH = waistH + torsoSpan * 0.52f;

				for (size_t t = 0; t < nBodyTris; t++)
				{
					uint32 reg = regions[t];
					if ((reg & allowedMask) == 0 || (reg & excludedMask) != 0) continue;
					const auto& tri = bodyTris[t];
					const int32 idx[3] = { tri.a, tri.b, tri.c };
					for (int k = 0; k < 3; k++)
					{
						size_t vi = (size_t)idx[k];
						const Vec3& p = bodyPos[vi];
						float h = Dot(p, upAxis);
						if (h < nippleSearchMinH || h > nippleSearchMaxH) continue;

						Vec3 rel = p - measurements.torsoAxis;
						float x = Dot(rel, forwardAxis);
						if (x <= 0.0f) continue;
						if (Dot(smoothNormals[vi], forwardAxis) <= 0.15f) continue;

						float y = Dot(rel, leftAxis) - chestMidY;
						float absY = fabsf(y);
						if (absY < 0.01f || absY > chestHalfWidth * 0.85f) continue;

						if (y > 0.0f)
						{
							if (!foundLeftNipple || x > leftMaxX)
							{
								leftMaxX = x;
								leftNippleY = y;
								leftNippleH = h;
								foundLeftNipple = true;
							}
						}
						else
						{
							if (!foundRightNipple || x > rightMaxX)
							{
								rightMaxX = x;
								rightNippleY = y;
								rightNippleH = h;
								foundRightNipple = true;
							}
						}
					}
				}

				if (foundLeftNipple && !foundRightNipple)
				{
					rightNippleY = -leftNippleY;
					rightNippleH = leftNippleH;
					foundRightNipple = true;
				}
				else if (!foundLeftNipple && foundRightNipple)
				{
					leftNippleY = -rightNippleY;
					leftNippleH = rightNippleH;
					foundLeftNipple = true;
				}
				else if (!foundLeftNipple && !foundRightNipple)
				{
					leftNippleY = chestHalfWidth * 0.48f;
					rightNippleY = -chestHalfWidth * 0.48f;
					leftNippleH = waistH + torsoSpan * 0.52f;
					rightNippleH = leftNippleH;
				}

				float maxBreastR = min(0.14f, chestHalfWidth * 0.65f);
				float leftBreastRadius = clamp(fabsf(leftNippleY), 0.04f, max(maxBreastR, 0.05f));
				float rightBreastRadius = clamp(fabsf(rightNippleY), 0.04f, max(maxBreastR, 0.05f));
				float maxCupCrownH = min(armpitH + 0.04f, neckH - torsoSpan * 0.08f);
				leftCupTopH = clamp(leftNippleH + leftBreastRadius, leftNippleH + 0.03f, max(maxCupCrownH, leftNippleH + 0.03f));
				rightCupTopH = clamp(rightNippleH + rightBreastRadius, rightNippleH + 0.03f, max(maxCupCrownH, rightNippleH + 0.03f));

				float armpitCapH = armpitH - 0.008f;
				float leftArcAtSide = evalCupArc(chestHalfWidth, leftNippleY, leftCupTopH, cupArcRadius);
				float rightArcAtSide = evalCupArc(-chestHalfWidth, rightNippleY, rightCupTopH, cupArcRadius);
				leftSideTopH = clamp(min(leftArcAtSide, armpitCapH), waistH + torsoSpan * 0.45f, leftCupTopH);
				rightSideTopH = clamp(min(rightArcAtSide, armpitCapH), waistH + torsoSpan * 0.45f, rightCupTopH);
				sideTopH = 0.5f * (leftSideTopH + rightSideTopH);

				float backCurveFrac = clamp(settings.backCurve, 0.0f, 1.0f);
				float maxBackDrop = max(sideTopH - waistH, 0.08f) * 0.85f;
				backDrop = maxBackDrop * backCurveFrac;
				topBaseH = max(leftCupTopH, rightCupTopH);

				cleftBustH = 0.5f * (leftNippleH + rightNippleH);
				float leftUnderbustH = leftNippleH - leftBreastRadius;
				float rightUnderbustH = rightNippleH - rightBreastRadius;
				float rawUnderbustH = min(leftUnderbustH, rightUnderbustH);
				float minUnderbustH = waistH + torsoSpan * 0.16f;
				float maxUnderbustH = min(min(leftCupTopH, rightCupTopH) - 0.04f, sideTopH - 0.02f);
				underbustH = clamp(rawUnderbustH, minUnderbustH, max(maxUnderbustH, minUnderbustH));
			}

			// Measure the purely vertical cylindrical neck for the swimsuit turtleneck collar so it never spreads onto
			// the shoulders or the widening trapezius/neck-shoulder curve, and spans settings.meshCollarHeightMm (10-30 mm).
			if (hasSwimsuitMeshTop)
			{
				neckAxisY = chestMidY;
				float scanMinH = measurements.neckBaseHeight - 0.02f;
				float scanMaxH = (headBottomH < FLT_MAX && headBottomH > defaultNeckCutH + 0.01f)
					? min(headBottomH, defaultNeckCutH + 0.06f)
					: (defaultNeckCutH + 0.06f);
				float latLimit = chestHalfWidth * 0.90f;

				auto visitNeckVerts = [&](auto&& visitor)
				{
					for (size_t vi = 0; vi < nVerts; vi++)
					{
						const Vec3& p = bodyPos[vi];
						float vh = Dot(p, upAxis);
						if (vh < scanMinH || vh > scanMaxH) continue;
						Vec3 rel = p - measurements.torsoAxis;
						float vy = Dot(rel, leftAxis);
						if (fabsf(vy - chestMidY) > latLimit) continue;
						visitor(vh, Dot(rel, forwardAxis), vy, smoothNormals[vi]);
					}
					for (int32 ai = 0; doll.appendages && ai < doll.appendageCount; ai++)
					{
						const auto* appModel = doll.appendages[ai];
						if (!appModel || appModel->GetLODCount() <= 0) continue;
						auto av = appModel->Lod(0).GetVertexArray();
						for (size_t vi = 0; vi < av.nElements; vi++)
						{
							const Vec3& p = av.data[vi].position;
							float vh = Dot(p, upAxis);
							if (vh < scanMinH || vh > scanMaxH) continue;
							Vec3 rel = p - measurements.torsoAxis;
							float vy = Dot(rel, leftAxis);
							if (fabsf(vy - chestMidY) > latLimit) continue;
							visitor(vh, Dot(rel, forwardAxis), vy, NormalizeOr(av.data[vi].normal, Vec3{ 1, 0, 0 }));
						}
					}
				};

				// Pass 1: center the upright neck axis on the full neck cross-section (front, sides, and back)
				// and measure the outer neck radius rather than a front-biased normal-filtered average.
				float neckCylLat = neckCylR;
				float cylBandMinH = defaultNeckCutH;
				float cylBandMaxH = min(scanMaxH, defaultNeckCutH + 0.035f);
				float cylLatMax = max(measurements.neckRadius * 1.4f, chestHalfWidth * 0.55f);
				float cylMinX = FLT_MAX;
				float cylMaxX = -FLT_MAX;
				float cylMinY = FLT_MAX;
				float cylMaxY = -FLT_MAX;
				int32 cylCount = 0;
				auto gatherCylBounds = [&](float bandMinH, float bandMaxH)
				{
					cylMinX = FLT_MAX;
					cylMaxX = -FLT_MAX;
					cylMinY = FLT_MAX;
					cylMaxY = -FLT_MAX;
					cylCount = 0;
					visitNeckVerts([&](float vh, float vx, float vy, cr_vec3 vn)
					{
						if (vh < bandMinH || vh > bandMaxH) return;
						if (fabsf(vy - chestMidY) > cylLatMax) return;
						if (fabsf(Dot(vn, upAxis)) > 0.75f) return;
						cylMinX = min(cylMinX, vx);
						cylMaxX = max(cylMaxX, vx);
						cylMinY = min(cylMinY, vy);
						cylMaxY = max(cylMaxY, vy);
						cylCount++;
					});
				};
				gatherCylBounds(cylBandMinH, cylBandMaxH);
				if (cylCount == 0)
				{
					cylBandMinH = defaultNeckCutH - 0.015f;
					gatherCylBounds(cylBandMinH, cylBandMaxH);
				}
				if (cylCount > 0)
				{
					neckAxisX = 0.5f * (cylMinX + cylMaxX);
					neckAxisY = 0.5f * (cylMinY + cylMaxY);
					float outerR = 0.0f;
					float outerLat = 0.0f;
					visitNeckVerts([&](float vh, float vx, float vy, cr_vec3 vn)
					{
						if (vh < cylBandMinH || vh > cylBandMaxH) return;
						if (fabsf(vy - chestMidY) > cylLatMax) return;
						if (fabsf(Dot(vn, upAxis)) > 0.75f) return;
						float dx = vx - neckAxisX;
						float dy = vy - neckAxisY;
						float r = sqrtf(dx * dx + dy * dy);
						if (r > outerR) outerR = r;
						float absLat = fabsf(dy);
						if (absLat > outerLat) outerLat = absLat;
					});
					if (outerR > 0.0f)
					{
						neckCylR = clamp(outerR, 0.035f, max(measurements.neckRadius * 1.45f, 0.085f));
					}
					if (outerLat > 0.0f)
					{
						neckCylLat = clamp(outerLat, 0.030f, neckCylR);
					}
				}

				// Pass 2: bin vertices vertically and walk down from the upright neck until the widening curve or shoulder slope begins
				constexpr int32 NECK_BINS = 48;
				float binSpan = max(scanMaxH - scanMinH, 0.04f);
				float binStep = binSpan / (float)NECK_BINS;
				int32 binCount[NECK_BINS] = { 0 };
				float binMaxR[NECK_BINS] = { 0.0f };
				float binMaxLatY[NECK_BINS] = { 0.0f };
				float binMaxUpN[NECK_BINS] = { -1.0f };
				for (int32 b = 0; b < NECK_BINS; b++) binMaxUpN[b] = -1.0f;

				visitNeckVerts([&](float vh, float vx, float vy, cr_vec3 vn)
				{
					int32 b = clamp((int32)((vh - scanMinH) / binStep), 0, NECK_BINS - 1);
					float dx = vx - neckAxisX;
					float dy = vy - neckAxisY;
					float r = sqrtf(dx * dx + dy * dy);
					float absLat = fabsf(dy);
					if (r <= neckCylR * 2.2f)
					{
						binCount[b]++;
						if (r > binMaxR[b]) binMaxR[b] = r;
					}
					if (absLat <= chestHalfWidth * 0.85f && absLat > binMaxLatY[b])
					{
						binMaxLatY[b] = absLat;
					}
					if (r <= neckCylR * 1.6f)
					{
						float upN = Dot(vn, upAxis);
						if (upN > binMaxUpN[b]) binMaxUpN[b] = upN;
					}
				});

				int32 startBin = clamp((int32)((defaultNeckCutH - scanMinH) / binStep), 0, NECK_BINS - 1);
				int32 maxSearchBin = clamp((int32)((min(scanMaxH, defaultNeckCutH + 0.03f) - scanMinH) / binStep), startBin, NECK_BINS - 1);
				for (int32 b = maxSearchBin; b >= startBin; b--)
				{
					if (binCount[b] > 0 && binMaxUpN[b] <= 0.65f && binMaxR[b] <= neckCylR * 1.08f)
					{
						startBin = b;
						break;
					}
				}

				bool foundFlare = false;
				float flareTopH = max(measurements.neckBaseHeight + 0.015f, defaultNeckCutH - 0.010f);
				for (int32 b = startBin; b >= 0; b--)
				{
					if (binCount[b] == 0) continue;
					if (binMaxR[b] > neckCylR * 1.08f || binMaxLatY[b] > neckCylLat * 1.12f || binMaxUpN[b] > 0.70f)
					{
						flareTopH = scanMinH + (float)(b + 1) * binStep;
						foundFlare = true;
						break;
					}
				}
				if (!foundFlare)
				{
					flareTopH = max(measurements.neckBaseHeight + 0.015f, defaultNeckCutH - 0.010f);
				}

				collarBottomH = flareTopH;
				float collarHeightM = clamp(settings.meshCollarHeightMm, 10.0f, 30.0f) * 0.001f;
				float collarTopH = collarBottomH + collarHeightM;
				if (headBottomH < FLT_MAX && headBottomH > collarBottomH + 0.010f)
				{
					collarTopH = min(collarTopH, headBottomH);
				}
				neckCutH = collarTopH;
			}

			topHeight = topBaseH;
			float groinBaseH = groinSaddleH - min(0.004f, pelvisSpan * 0.02f);
			if (groinBaseH > topBaseH - 0.01f)
			{
				groinBaseH = topBaseH - 0.01f;
			}
			float frontGroinH = min(groinSaddleH, topBaseH - 0.005f);
			float frontGussetHalfW = bodyHalfWidth * 0.025f;
			float backGussetHalfW = bodyHalfWidth * 0.12f;
			float frontLatSpan = max(bodyHalfWidth - frontGussetHalfW, 0.03f);
			float backLatSpan = max(bodyHalfWidth - backGussetHalfW, 0.03f);
			float vCutAngleDeg = clamp(settings.vCutAngleDegrees, 30.0f, 60.0f);
			float vCutSlope = tanf(vCutAngleDeg * (3.14159265f / 180.0f));
			float maxSwimsuitLegH = min(sideTopH - 0.03f, waistH + pelvisSpan * 0.15f);
			float maxSideBottomH = (isSwimsuit || isLeotard) ? max(maxSwimsuitLegH, groinBaseH + 0.02f) : topBaseH;
			float sideBottomH = clamp(frontGroinH + frontLatSpan * vCutSlope, groinBaseH + 0.01f, maxSideBottomH);
			float hipDepthScale = max(tm.hipRadius * 0.45f, 0.04f);

			// Armhole and arm-length helpers (model-agnostic, from TailorMeasurements)
			float shoulderY = chestHalfWidth;
			Vec3 upperArmDir[2] = { leftAxis, leftAxis * -1.0f };
			float upperArmLen[2] = { 0.28f, 0.28f };
			Vec3 forearmDir[2] = { leftAxis, leftAxis * -1.0f };
			float forearmLen[2] = { 0.25f, 0.25f };
			if (measurements.hasArms)
			{
				float sy0 = fabsf(Dot(measurements.shoulders[0] - measurements.torsoAxis, leftAxis) - chestMidY);
				float sy1 = fabsf(Dot(measurements.shoulders[1] - measurements.torsoAxis, leftAxis) - chestMidY);
				shoulderY = max(0.5f * (sy0 + sy1), chestHalfWidth * 0.85f);
				for (int side = 0; side < 2; side++)
				{
					Vec3 uv = measurements.elbows[side] - measurements.shoulders[side];
					float ul = Length(uv);
					upperArmLen[side] = max(ul, 0.05f);
					upperArmDir[side] = ul > 1.0e-5f ? uv * (1.0f / ul) : (side == 0 ? leftAxis : leftAxis * -1.0f);
					if (measurements.hasForearms)
					{
						Vec3 fv = measurements.wrists[side] - measurements.elbows[side];
						float fl = Length(fv);
						forearmLen[side] = max(fl, 0.05f);
						forearmDir[side] = fl > 1.0e-5f ? fv * (1.0f / fl) : upperArmDir[side];
					}
				}
			}

			auto evalArmholeY = [&](float h) -> float
			{
				float armR = max(measurements.armRadius, 0.04f);
				float tArm = SmoothStep01((h - armpitHShared) / (armR * 1.5f));
				return shoulderY + tArm * (armR * 0.35f);
			};

			auto evalArmDist = [&](cr_vec3 p, int side) -> float
			{
				float u = Dot(p - measurements.shoulders[side], upperArmDir[side]);
				if (!measurements.hasForearms || u <= upperArmLen[side])
				{
					return u;
				}
				float f = Dot(p - measurements.elbows[side], forearmDir[side]);
				return upperArmLen[side] + max(0.0f, f);
			};

			auto evalSwimsuitTopH = [&](cr_vec3 rel, float x) -> float
			{
				float chestY = Dot(rel, leftAxis) - chestMidY;
				float chestAbsY = fabsf(chestY);
				float uChest = clamp(chestAbsY / chestHalfWidth, 0.0f, 1.0f);

				// Each upper cup edge is a circular arc of radius cupArcRadius (0.1 to 0.35 m) centered laterally
				// on its side's nipple at height nippleH + breastRadius. max(hLeft, hRight) forms a continuous
				// two-cup bustline that dips at the center cleavage and tapers cleanly to the underarm side height.
				float hLeft = evalCupArc(chestY, leftNippleY, leftCupTopH, cupArcRadius);
				float hRight = evalCupArc(chestY, rightNippleY, rightCupTopH, cupArcRadius);
				float frontTopH = max(hLeft, hRight);

				float localSideH = chestY >= 0.0f ? leftSideTopH : rightSideTopH;
				float outerBlend = SmoothStep01((uChest - 0.72f) / 0.28f);
				frontTopH = frontTopH + (min(frontTopH, localSideH) - frontTopH) * outerBlend;

				float sideLR = SmoothStep01(0.5f + 0.5f * (chestY / max(chestHalfWidth * 0.25f, 0.02f)));
				float backSideH = rightSideTopH + (leftSideTopH - rightSideTopH) * sideLR;
				float backTopH = backSideH - backDrop * (1.0f - uChest * uChest);
				float fbTop = SmoothStep01(0.5f + 0.5f * (x / chestDepthScale));
				return backTopH + (frontTopH - backTopH) * fbTop;
			};

			auto evalSwimsuitMeshTopSdf = [&](cr_vec3 p) -> float
			{
				float h = Dot(p, upAxis);
				float dNeck = neckCutH - h;
				if (isUnderbustMeshTop)
				{
					return min(h - underbustH, dNeck);
				}
				Vec3 rel = p - measurements.torsoAxis;
				float x = Dot(rel, forwardAxis);
				float topH = evalSwimsuitTopH(rel, x);
				float dAbove = h - topH;
				float d = min(dAbove, dNeck);
				if (!swimsuitMeshSleeved)
				{
					float chestAbsY = fabsf(Dot(rel, leftAxis) - chestMidY);
					float dArmhole = evalArmholeY(h) - chestAbsY;
					d = min(d, dArmhole);
				}
				return d;
			};

			// The sleeveless cut: below the underarm, the boundary between the arm capsules and the rest of the body;
			// above it, the same shoulder line as a sleeveless leotard, which keeps the lower neck and the upper back covered.
			const bool sleevelessBodysuit = isLeotard && settings.leotardMeshBodysuit && settings.meshBodysuitSleeves == EMeshBodysuitSleeves::Sleeveless && measurements.hasArms;
			const bool isHalterLeotard = isLeotard && settings.leotardNeckline == ELeotardNeckline::Halter; // A halter is always sleeveless; the stored sleeve choice is kept
			const ELeotardSleeve effectiveLeotardSleeve = isHalterLeotard ? ELeotardSleeve::Sleeveless : settings.leotardSleeve;
			const bool continuousLeotardArmhole = isHalterLeotard && measurements.hasArms;
			struct ArmholeCapsule
			{
				Vec3 a{ 0, 0, 0 };
				Vec3 dir{ 0, 0, 0 };
				float invLenSq = 0.0f;
				float radius = 0.0f;
			};
			std::vector<ArmholeCapsule> armCapsules;
			std::vector<ArmholeCapsule> restCapsules;
			std::vector<float> armholeValues;
			constexpr float ARMHOLE_UNKNOWN = 3.0e38f; // Marks a body vertex whose armhole distance has not been evaluated
			if (sleevelessBodysuit || continuousLeotardArmhole)
			{
				for (const auto& cap : bindBody.capsules)
				{
					ArmholeCapsule ac;
					ac.a = cap.a;
					ac.dir = cap.b - cap.a;
					float lenSq = Dot(ac.dir, ac.dir);
					ac.invLenSq = lenSq > 1.0e-12f ? 1.0f / lenSq : 0.0f;
					ac.radius = cap.radius;
					if (cap.part == Tailor::ETailorBodyPart::UpperArm || cap.part == Tailor::ETailorBodyPart::Forearm) armCapsules.push_back(ac);
					else restCapsules.push_back(ac);
				}
				armholeValues.assign(nVerts, ARMHOLE_UNKNOWN);
			}
			auto nearestCapsule = [](const ArmholeCapsule* caps, size_t count, cr_vec3 p) -> float
			{
				float best = FLT_MAX;
				for (size_t i = 0; i < count; i++)
				{
					const ArmholeCapsule& cap = caps[i];
					float rx = p.x - cap.a.x;
					float ry = p.y - cap.a.y;
					float rz = p.z - cap.a.z;
					float u = (rx * cap.dir.x + ry * cap.dir.y + rz * cap.dir.z) * cap.invLenSq;
					u = u < 0.0f ? 0.0f : (u > 1.0f ? 1.0f : u);
					rx -= cap.dir.x * u;
					ry -= cap.dir.y * u;
					rz -= cap.dir.z * u;
					float dist = sqrtf(rx * rx + ry * ry + rz * rz) - cap.radius;
					if (dist < best) best = dist;
				}
				return best;
			};
			const ArmholeCapsule* armCapData = armCapsules.data();
			const ArmholeCapsule* restCapData = restCapsules.data();
			const size_t armCapCount = armCapsules.size();
			const size_t restCapCount = restCapsules.size();
			const float armholeR = max(measurements.armRadius, 0.04f);
			const float armholeBlendLow = armpitHShared - armholeR * 0.5f;
			constexpr float ARMHOLE_HAND_REACH = 0.35f; // Metres below the lowest arm capsule end allowed for a hanging hand
			float armFieldLowH = FLT_MAX;
			if (continuousLeotardArmhole && !sleevelessBodysuit)
			{
				for (size_t i = 0; i < armCapCount; i++)
				{
					armFieldLowH = min(armFieldLowH, min(Dot(armCapData[i].a, upAxis), Dot(armCapData[i].a + armCapData[i].dir, upAxis)));
				}
			}
			armFieldLowH = (continuousLeotardArmhole && !sleevelessBodysuit && armCapCount > 0) ? armFieldLowH - ARMHOLE_HAND_REACH : -FLT_MAX;
			auto evalSleevelessD = [&](cr_vec3 p) -> float
			{
				float h = Dot(p, upAxis);
				float chestAbsY = fabsf(Dot(p - measurements.torsoAxis, leftAxis) - chestMidY);
				float shoulderD = evalArmholeY(h) - chestAbsY;
				if (h >= armholeBlendLow + armholeR) return shoulderD;
				float capsuleD = (continuousLeotardArmhole && h < armFieldLowH) ? 1.0f : (armCapCount > 0 && restCapCount > 0)
					? nearestCapsule(armCapData, armCapCount, p) - nearestCapsule(restCapData, restCapCount, p)
					: 1.0f;
				if (h <= armholeBlendLow) return capsuleD;
				float w = SmoothStep01((h - armholeBlendLow) / armholeR);
				return capsuleD + (shoulderD - capsuleD) * w;
			};
			auto bodyArmholeD = [&](cr_vec3 p, int32 bodyTriangle) -> float
			{
				if (bodyTriangle >= 0 && (size_t)bodyTriangle < bodyTris.size())
				{
					const auto& bt = bodyTris.data()[bodyTriangle];
					const int32 ids[3] = { bt.a, bt.b, bt.c };
					const Vec3* positions = bodyPos.data();
					for (int j = 0; j < 3; j++)
					{
						int32 id = ids[j];
						const Vec3& v = positions[id];
						if (v.x == p.x && v.y == p.y && v.z == p.z)
						{
							float& value = armholeValues.data()[id];
							if (value == ARMHOLE_UNKNOWN) value = evalSleevelessD(p);
							return value;
						}
					}
				}
				return evalSleevelessD(p);
			};
			// 6 standard leotard necklines: Scoop, Crew, V-neck, Square, Sweetheart, Halter.
			// Returns >= 0 inside the garment fabric and < 0 inside the open neckline cutout.
			auto evalLeotardNecklineSdf = [&](cr_vec3 p) -> float
			{
				Vec3 rel = p - measurements.torsoAxis;
				float h = Dot(p, upAxis);
				float x = Dot(rel, forwardAxis);
				float chestAbsY = fabsf(Dot(rel, leftAxis) - chestMidY);
				float fb = SmoothStep01(0.5f + 0.5f * (x / chestDepthScale));
				float neckBaseH = measurements.neckBaseHeight;

				auto evalEllipticalCutout = [&](float rx, float centerH, float ry) -> float
				{
					float safeRx = max(rx, 0.02f);
					float safeRy = max(ry, 0.02f);
					float dy = chestAbsY / safeRx;
					float dh = min(0.0f, (h - centerH) / safeRy);
					return (sqrtf(dy * dy + dh * dh) - 1.0f) * min(safeRx, safeRy);
				};

				switch (settings.leotardNeckline)
				{
				case ELeotardNeckline::Crew:
				{
					float rx = max(measurements.neckRadius * 1.35f, chestHalfWidth * 0.36f);
					float centerH = neckBaseH + 0.025f;
					float ryFront = torsoSpanShared * 0.11f + 0.025f;
					float ryBack = torsoSpanShared * 0.05f + 0.025f;
					return evalEllipticalCutout(rx, centerH, ryBack + (ryFront - ryBack) * fb);
				}
				case ELeotardNeckline::VNeck:
				{
					float rx = max(chestHalfWidth * 0.50f, 0.05f);
					float vFrontApexH = neckBaseH - torsoSpanShared * 0.35f;
					float vBackApexH = neckBaseH - torsoSpanShared * 0.20f;
					float apexH = vBackApexH + (vFrontApexH - vBackApexH) * fb;
					float topCornerH = neckBaseH + 0.01f;
					float slope = (topCornerH - apexH) / rx;
					float vLineH = apexH + slope * chestAbsY;
					return (vLineH - h) / sqrtf(1.0f + slope * slope);
				}
				case ELeotardNeckline::Square:
				{
					float rx = chestHalfWidth * 0.52f;
					float frontFloorH = neckBaseH - torsoSpanShared * 0.27f;
					float backFloorH = neckBaseH - torsoSpanShared * 0.21f;
					float floorH = backFloorH + (frontFloorH - backFloorH) * fb;
					return max(chestAbsY - rx, floorH - h);
				}
				case ELeotardNeckline::Sweetheart:
				{
					float rx = max(chestHalfWidth * 0.54f, 0.05f);
					float u = clamp(chestAbsY / rx, 0.0f, 1.0f);
					float centerDipH = neckBaseH - torsoSpanShared * 0.34f;
					float strapTopH = neckBaseH + 0.01f;
					float frontCurveH = centerDipH + (strapTopH - centerDipH) * (u * u) + torsoSpanShared * 0.11f * sinf(u * 3.14159265f);
					float dFront = max(chestAbsY - rx, frontCurveH - h);
					float dBack = evalEllipticalCutout(rx, strapTopH, torsoSpanShared * 0.24f);
					return dBack + (dFront - dBack) * fb;
				}
				case ELeotardNeckline::Halter:
				{
					float neckSpan = max(neckCutH - neckBaseH, 0.025f);
					float collarTopH = min(neckBaseH + neckSpan * 0.82f, neckCutH);
					float collarHalfW = max(measurements.neckRadius * 1.05f, chestHalfWidth * 0.28f); // Original width, kept for the keyhole
					constexpr float HALTER_NECK_WIDTH_SCALE = 1.55f;    // Half-width of the halter collar relative to the neck radius
					constexpr float HALTER_CHEST_WIDTH_SCALE = 0.48f;   // Minimum half-width of the halter collar relative to the chest half-width
					float wideCollarHalfW = max(measurements.neckRadius * HALTER_NECK_WIDTH_SCALE, chestHalfWidth * HALTER_CHEST_WIDTH_SCALE);
					float outerY = max(max(chestHalfWidth * 0.92f, shoulderY), wideCollarHalfW + 0.04f);
					float tLat = clamp((chestAbsY - wideCollarHalfW) / (outerY - wideCollarHalfW), 0.0f, 1.0f);
					float halterEdgeH = collarTopH + ((armpitHShared - 0.01f) - collarTopH) * tLat;
					float dFront = halterEdgeH - h;

					// Raised, narrower halter back: tapers inward from the underarms up into the collar
					// so the collar joins the back continuously at the same elevation (collarTopH) around
					// front, sides, and rear, with a narrow raised keyhole in the upper center back.
					float dBack = halterEdgeH - h;
					float collarBotH = neckBaseH - torsoSpanShared * 0.05f;
					float backFloorH = armpitHShared + torsoSpanShared * 0.06f;
					if (collarBotH > backFloorH + 0.02f)
					{
						float keyCenterH = 0.5f * (backFloorH + collarBotH);
						float keyRy = 0.5f * (collarBotH - backFloorH);
						float keyRx = min(max(chestHalfWidth * 0.26f, 0.03f), collarHalfW * 0.85f);
						float ky = chestAbsY / max(keyRx, 0.02f);
						float kh = (h - keyCenterH) / max(keyRy, 0.02f);
						float dKeyhole = (sqrtf(ky * ky + kh * kh) - 1.0f) * min(keyRx, keyRy);
						dBack = min(dBack, dKeyhole);
					}
					return dBack + (dFront - dBack) * fb;
				}
				case ELeotardNeckline::Turtleneck:
					return neckCutH - h;
				case ELeotardNeckline::Scoop:
				default:
				{
					float rx = chestHalfWidth * 0.52f;
					float centerH = neckBaseH + 0.01f;
					float ryFront = torsoSpanShared * 0.28f;
					float ryBack = torsoSpanShared * 0.24f;
					return evalEllipticalCutout(rx, centerH, ryBack + (ryFront - ryBack) * fb);
				}
				}
			};

			auto evalLeotardUpperSdf = [&](cr_vec3 p, float cachedArmhole = 3.0e38f) -> float
			{
				float h = Dot(p, upAxis);
				float d = min(neckCutH - h, evalLeotardNecklineSdf(p));
				if (continuousLeotardArmhole)
				{
					// One continuous field across the torso and arms, so the cut follows the curve rather than the triangle regions
					d = min(d, cachedArmhole != 3.0e38f ? cachedArmhole : evalSleevelessD(p));
				}
				else if (effectiveLeotardSleeve == ELeotardSleeve::Sleeveless)
				{
					float armR = max(measurements.armRadius, 0.04f);
					float chestAbsY = fabsf(Dot(p - measurements.torsoAxis, leftAxis) - chestMidY);
					float dArmhole = max(evalArmholeY(h) - chestAbsY, (armpitHShared - armR * 0.5f) - h);
					d = min(d, dArmhole);
				}
				return d;
			};

			auto evalBodywearSdf = [&](cr_vec3 p, float cachedArmhole = 3.0e38f) -> float
			{
				Vec3 rel = p - measurements.torsoAxis;
				float h = Dot(p, upAxis);
				float x = Dot(rel, forwardAxis);
				float absY = fabsf(Dot(rel, leftAxis) - pelvisMidY);

				float topH = topBaseH;
				float dTop = 0.0f;
				if (isSwimsuit)
				{
					topH = evalSwimsuitTopH(rel, x);
					dTop = topH - h;
				}
				else if (isLeotard)
				{
					topH = evalSwimsuitTopH(rel, x);
					dTop = evalLeotardUpperSdf(p, cachedArmhole);
				}
				else
				{
					float uLat = clamp(absY / bodyHalfWidth, 0.0f, 1.0f);
					float frontW = SmoothStep01(x / hipDepthScale);
					topH = topBaseH - frontW * (1.0f - uLat * uLat) * (pelvisSpan * 0.10f);
					dTop = topH - h;
				}

				float frontDy = max(absY - frontGussetHalfW, 0.0f);
				float frontLegCapH = (isSwimsuit || isLeotard) ? min(topH - 0.02f, maxSideBottomH) : topH;
				float frontLegH = min(frontGroinH + min(frontDy, frontLatSpan) * vCutSlope, frontLegCapH);

				float backDy = max(absY - backGussetHalfW, 0.0f);
				float backTLat = clamp(backDy / backLatSpan, 0.0f, 1.0f);
				float backLegH = groinBaseH + (sideBottomH - groinBaseH) * powf(backTLat, 1.55f);

				float fb = SmoothStep01(0.5f + 0.5f * (x / hipDepthScale));
				float legH = backLegH + (frontLegH - backLegH) * fb;

				float dBot = h - legH;
				return min(dTop, dBot);
			};

			// Evaluate SDF once per body vertex so shared edges interpolate bit-for-bit identically
			std::vector<float> vertSdf(nVerts, -1.0f);
			std::vector<float> vertMeshTopSdf;
			if (hasSwimsuitMeshTop)
			{
				vertMeshTopSdf.resize(nVerts, -1.0f);
			}
			for (size_t i = 0; i < nVerts; i++)
			{
				float cachedArmhole = 3.0e38f;
				if (continuousLeotardArmhole)
				{
					cachedArmhole = evalSleevelessD(bodyPos[i]);
					armholeValues.data()[i] = cachedArmhole;
				}
				vertSdf[i] = evalBodywearSdf(bodyPos[i], cachedArmhole);
				if (hasSwimsuitMeshTop)
				{
					vertMeshTopSdf[i] = evalSwimsuitMeshTopSdf(bodyPos[i]);
				}
			}
			if (hasUpperTorsoOverlay)
			{
				topHeight = max(topHeight, neckCutH);
			}

			auto computeRadial = [&](cr_vec3 c, float h) -> Vec2
			{
				Vec3 axisPt = measurements.torsoAxis + upAxis * (h - Dot(measurements.torsoAxis, upAxis));
				Vec3 d = c - axisPt;
				d = d - upAxis * Dot(d, upAxis);
				Vec2 r{ Dot(d, forwardAxis), Dot(d, leftAxis) };
				float lenSq = r.x * r.x + r.y * r.y;
				if (lenSq > 1.0e-10f)
				{
					float inv = 1.0f / sqrtf(lenSq);
					return Vec2{ r.x * inv, r.y * inv };
				}
				return Vec2{ 1.0f, 0.0f };
			};

			struct SplitCorner
			{
				Vec3 p{ 0, 0, 0 };
				Vec3 n{ 0, 0, 1 };
				Vec3 pushN{ 0, 0, 1 };
				Vec2 uv{ 0, 0 };
				CoveredBodyBoneWeights w;
				int32 bodyVert = -1;
				float sdf = 0.0f;
				float outerSdf = 1.0f;
			};

			bodywearPhase.Next(EApparelProfileSlot::GenBodywearShape);
			// 6. Classify and clip body triangles against sdf == 0
			float preMinH = groinBaseH - 0.08f;
			float preMaxH = max(max(waistH, topBaseH), hasUpperTorsoOverlay ? neckCutH : topBaseH) + 0.05f;

			auto clipPoly = [isHalterLeotard](const std::vector<SplitCorner>& src, bool keepInside, bool updateOuterSdf = true) -> std::vector<SplitCorner>
			{
				std::vector<SplitCorner> poly;
				size_t n = src.size();
				if (n < 3) return poly;
				poly.reserve(n + 1);
				for (size_t k = 0; k < n; k++)
				{
					const SplitCorner& a = src[k];
					const SplitCorner& b = src[(k + 1) % n];
					bool aIn = keepInside ? (a.sdf >= 0.0f) : (a.sdf <= 0.0f);
					bool bIn = keepInside ? (b.sdf >= 0.0f) : (b.sdf <= 0.0f);
					if (aIn) poly.push_back(a);
					if (aIn != bIn)
					{
						// Canonicalize endpoint order so shared edges between adjacent triangles produce bit-for-bit identical cut vertices
						bool swapOrder = false;
						if (isHalterLeotard || a.bodyVert < 0 || b.bodyVert < 0)
						{
							// Position order is the same on both sides of a UV seam and where the body meets the face
							if (a.p.x != b.p.x) swapOrder = a.p.x > b.p.x;
							else if (a.p.y != b.p.y) swapOrder = a.p.y > b.p.y;
							else swapOrder = a.p.z > b.p.z;
						}
						else
						{
							swapOrder = (a.bodyVert > b.bodyVert);
						}
						const SplitCorner& p0 = swapOrder ? b : a;
						const SplitCorner& p1 = swapOrder ? a : b;
						float denom = p1.sdf - p0.sdf;
						float frac = (fabsf(denom) > 1.0e-8f) ? clamp(-p0.sdf / denom, 0.0f, 1.0f) : 0.5f;
						SplitCorner cut;
						cut.p = p0.p + (p1.p - p0.p) * frac;
						cut.n = NormalizeOr(p0.n + (p1.n - p0.n) * frac, p0.n);
						cut.pushN = NormalizeOr(p0.pushN + (p1.pushN - p0.pushN) * frac, p0.pushN);
						cut.uv = p0.uv + (p1.uv - p0.uv) * frac;
						cut.w = BlendSkinWeights(p0.w, p1.w, frac);
						cut.bodyVert = -1;
						cut.sdf = 0.0f;
						cut.outerSdf = updateOuterSdf ? 0.0f : (p0.outerSdf + (p1.outerSdf - p0.outerSdf) * frac);
						poly.push_back(cut);
					}
				}
				return poly;
			};

			auto emitFabric = [&](const std::vector<SplitCorner>& poly, EBodywearFabricZone fabricZone, bool checkBodyUnion = true)
			{
				if (poly.size() < 3) return;
				bool whole = poly.size() == 3 && poly[0].bodyVert >= 0 && poly[1].bodyVert >= 0 && poly[2].bodyVert >= 0;
				bool anyPositive = false;
				for (const auto& c : poly)
				{
					if (c.outerSdf > 1.0e-5f) { anyPositive = true; break; }
				}
				for (size_t k = 1; k + 1 < poly.size(); k++)
				{
					const SplitCorner* pc[3] = { &poly[0], &poly[k], &poly[k + 1] };
					Vec3 e1 = pc[1]->p - pc[0]->p;
					Vec3 e2 = pc[2]->p - pc[0]->p;
					if (Length(Cross(e1, e2)) < 1.0e-10f) continue;

					Vec3 p[3];
					for (int j = 0; j < 3; j++)
					{
						StoredCorner sc;
						sc.position = extrusionMeters > 1.0e-6f ? (pc[j]->p + pc[j]->pushN * extrusionMeters) : pc[j]->p;
						sc.normal = pc[j]->n;
						sc.pushNormal = pc[j]->pushN;
						sc.uv = pc[j]->uv;
						sc.boneWeights = pc[j]->w;
						fabricCorners.push_back(sc);
						p[j] = sc.position;
					}
					TriMeta meta;
					meta.layer = EBodywearLayer::Fabric;
					meta.zone = fabricZone;
					if (whole)
					{
						for (int j = 0; j < 3; j++) meta.bodyVert[j] = poly[(size_t)j].bodyVert;
					}
					meta.bindCentroid = (p[0] + p[1] + p[2]) * (1.0f / 3.0f);
					meta.bindNormal = NormalizeOr(-Cross(p[1] - p[0], p[2] - p[0]), pc[0]->n);
					meta.bindHeight = Dot(meta.bindCentroid, upAxis);
					meta.radialDir = computeRadial(meta.bindCentroid, meta.bindHeight);
					triMeta.push_back(meta);
					triLayers.push_back((uint8)EBodywearLayer::Fabric);
				}

				if (extrusionMeters > 1.0e-6f && anyPositive)
				{
					size_t m = poly.size();
					for (size_t k = 0; k < m; k++)
					{
						const SplitCorner& a = poly[k];
						const SplitCorner& b = poly[(k + 1) % m];
						if (fabsf(a.outerSdf) > 1.0e-5f || fabsf(b.outerSdf) > 1.0e-5f) continue;

						if (checkBodyUnion && hasSwimsuitMeshTop)
						{
							Vec3 mid = (a.p + b.p) * 0.5f;
							if (fabricZone == EBodywearFabricZone::Base)
							{
								if (evalSwimsuitMeshTopSdf(mid) >= -0.002f) continue;
							}
							else
							{
								if (evalBodywearSdf(mid) >= -0.002f) continue;
							}
						}

						Vec3 aOut = a.p + a.pushN * extrusionMeters;
						Vec3 bOut = b.p + b.pushN * extrusionMeters;
						Vec3 aIn = a.p;
						Vec3 bIn = b.p;
						if (Length(bOut - aOut) < 1.0e-6f) continue;

						Vec3 rimN = NormalizeOr(-Cross(aIn - aOut, bIn - aOut), NormalizeOr(a.n + b.n, a.n));

						StoredCorner cAOut{ aOut, rimN, a.pushN, a.uv, a.w };
						StoredCorner cBOut{ bOut, rimN, b.pushN, b.uv, b.w };
						StoredCorner cAIn{ aIn, rimN, Vec3{ 0, 0, 0 }, a.uv, a.w };
						StoredCorner cBIn{ bIn, rimN, Vec3{ 0, 0, 0 }, b.uv, b.w };

						auto pushRimTri = [&](const StoredCorner& t0, const StoredCorner& t1, const StoredCorner& t2)
						{
							Vec3 e1 = t1.position - t0.position;
							Vec3 e2 = t2.position - t0.position;
							if (Length(Cross(e1, e2)) < 1.0e-10f) return;
							fabricCorners.push_back(t0);
							fabricCorners.push_back(t1);
							fabricCorners.push_back(t2);
							TriMeta meta;
							meta.layer = EBodywearLayer::Fabric;
							meta.zone = fabricZone;
							meta.isRim = true;
							meta.bindCentroid = (t0.position + t1.position + t2.position) * (1.0f / 3.0f);
							meta.bindNormal = rimN;
							meta.bindHeight = Dot(meta.bindCentroid, upAxis);
							meta.radialDir = computeRadial(meta.bindCentroid, meta.bindHeight);
							triMeta.push_back(meta);
							triLayers.push_back((uint8)EBodywearLayer::Fabric);
						};

						pushRimTri(cAOut, cAIn, cBIn);
						pushRimTri(cAOut, cBIn, cBOut);
					}
				}
			};

			auto evalCollarSdf = [&](cr_vec3 p) -> float
			{
				float ch = Dot(p, upAxis) - collarBottomH;
				Vec3 rel = p - measurements.torsoAxis;
				float dx = Dot(rel, forwardAxis) - neckAxisX;
				float dy = Dot(rel, leftAxis) - neckAxisY;
				float r = sqrtf(dx * dx + dy * dy);
				return min(ch, neckCylR * 1.15f - r);
			};

			auto emitMeshSplitCollar = [&](const std::vector<SplitCorner>& poly, EBodywearFabricZone belowCollarZone)
			{
				if (poly.size() < 3) return;
				if (!hasSwimsuitMeshTop)
				{
					emitFabric(poly, belowCollarZone);
					return;
				}
				bool anyAbove = false;
				bool anyBelow = false;
				for (const auto& c : poly)
				{
					if (evalCollarSdf(c.p) >= 0.0f) anyAbove = true;
					else anyBelow = true;
				}
				if (!anyAbove)
				{
					emitFabric(poly, belowCollarZone);
				}
				else if (!anyBelow)
				{
					emitFabric(poly, EBodywearFabricZone::MeshCollar);
				}
				else
				{
					std::vector<SplitCorner> splitPoly = poly;
					for (auto& c : splitPoly) c.sdf = evalCollarSdf(c.p);
					emitFabric(clipPoly(splitPoly, true, false), EBodywearFabricZone::MeshCollar);
					emitFabric(clipPoly(splitPoly, false, false), belowCollarZone);
				}
			};

			auto emitTrimTo = [&](const std::vector<SplitCorner>& poly, std::vector<StoredCorner>& out, std::vector<int32>* bodyTrisOut, int32 bodyTriIdx)
			{
				if (poly.size() < 3) return;
				for (size_t k = 1; k + 1 < poly.size(); k++)
				{
					const SplitCorner* pc[3] = { &poly[0], &poly[k], &poly[k + 1] };
					Vec3 e1 = pc[1]->p - pc[0]->p;
					Vec3 e2 = pc[2]->p - pc[0]->p;
					if (Length(Cross(e1, e2)) < 1.0e-10f) continue;
					for (int j = 0; j < 3; j++)
					{
						StoredCorner sc;
						sc.position = pc[j]->p;
						sc.normal = pc[j]->n;
						sc.pushNormal = pc[j]->pushN;
						sc.uv = pc[j]->uv;
						sc.boneWeights = pc[j]->w;
						out.push_back(sc);
					}
					if (bodyTrisOut) bodyTrisOut->push_back(bodyTriIdx);
				}
			};

			for (size_t t = 0; t < nBodyTris; t++)
			{
				uint32 reg = regions[t];
				bool isArmTri = (reg & (Tailor::BodyRegionMask::LeftArm | Tailor::BodyRegionMask::RightArm)) != 0;
				bool isHeadTri = (reg & Tailor::BodyRegionMask::Head) != 0;

				if (!hasUpperTorsoOverlay)
				{
					if ((reg & allowedMask) == 0 || (reg & excludedMask) != 0) continue;
				}
				else
				{
					if ((reg & allowedMask) == 0 && !isArmTri && !isHeadTri) continue;
				}

				const auto& tri = bodyTris[t];
				const int32 idx[3] = { tri.a, tri.b, tri.c };

				if (hasUpperTorsoOverlay && isArmTri && !continuousLeotardArmhole)
				{
					int side = (reg & Tailor::BodyRegionMask::LeftArm) != 0 ? 0 : 1;
					bool hasSleeves = hasSwimsuitMeshTop ? swimsuitMeshSleeved : (effectiveLeotardSleeve != ELeotardSleeve::Sleeveless);
					float maxSleeveS = 0.0f;
					if (hasSwimsuitMeshTop)
					{
						maxSleeveS = measurements.hasForearms
							? (upperArmLen[side] + forearmLen[side] * 0.96f)
							: (upperArmLen[side] * 1.85f);
					}
					else
					{
						switch (settings.leotardSleeve)
						{
						case ELeotardSleeve::Cap:   maxSleeveS = upperArmLen[side] * 0.24f; break;
						case ELeotardSleeve::Short: maxSleeveS = upperArmLen[side] * 0.52f; break;
						case ELeotardSleeve::Long:
							maxSleeveS = measurements.hasForearms
								? (upperArmLen[side] + forearmLen[side] * 0.96f)
								: (upperArmLen[side] * 1.85f);
							break;
						default: maxSleeveS = 0.0f; break;
						}
					}

					std::vector<SplitCorner> armPoly(3);
					int32 armIn = 0;
					for (int k = 0; k < 3; k++)
					{
						size_t vi = (size_t)idx[k];
						armPoly[(size_t)k].p = bodyPos[vi];
						armPoly[(size_t)k].n = NormalizeOr(vertices.data[vi].normal, smoothNormals[vi]);
						armPoly[(size_t)k].pushN = smoothNormals[vi];
						armPoly[(size_t)k].uv = vertices.data[vi].uv;
						armPoly[(size_t)k].w = (vi < weights.nElements) ? toWeights(weights.data[vi]) : CoveredBodyBoneWeights();
						armPoly[(size_t)k].bodyVert = idx[k];
						if (hasSleeves)
						{
							armPoly[(size_t)k].sdf = maxSleeveS - evalArmDist(bodyPos[vi], side);
						}
						else
						{
							float h = Dot(bodyPos[vi], upAxis);
							float chestAbsY = fabsf(Dot(bodyPos[vi] - measurements.torsoAxis, leftAxis) - chestMidY);
							float d = min(evalArmholeY(h) - chestAbsY, h - (armpitHShared - 0.02f));
							if (isLeotard)
							{
								d = min(d, evalLeotardNecklineSdf(bodyPos[vi]));
							}
							armPoly[(size_t)k].sdf = d;
						}
						armPoly[(size_t)k].outerSdf = armPoly[(size_t)k].sdf;
						if (armPoly[(size_t)k].sdf >= 0.0f) armIn++;
					}
					if (armIn == 0) continue;

					coveredBodyTriangles[t] = 1;
					EBodywearFabricZone armZone = hasSwimsuitMeshTop ? EBodywearFabricZone::MeshTop : EBodywearFabricZone::Base;
					if (armIn == 3)
					{
						fullyCoveredTriangles[t] = 1;
						emitFabric(armPoly, armZone, false);
					}
					else
					{
						emitFabric(clipPoly(armPoly, true, true), armZone, false);
						emitTrimTo(clipPoly(armPoly, false, true), skinTrimCorners, &skinTrimBodyTris, (int32)t);
					}
					continue;
				}

				float h0 = Dot(bodyPos[(size_t)idx[0]], upAxis);
				float h1 = Dot(bodyPos[(size_t)idx[1]], upAxis);
				float h2 = Dot(bodyPos[(size_t)idx[2]], upAxis);
				if (max(h0, max(h1, h2)) < preMinH || min(h0, min(h1, h2)) > preMaxH) continue;

				float s0 = vertSdf[(size_t)idx[0]];
				float s1 = vertSdf[(size_t)idx[1]];
				float s2 = vertSdf[(size_t)idx[2]];

				bool in0 = s0 >= 0.0f;
				bool in1 = s1 >= 0.0f;
				bool in2 = s2 >= 0.0f;

				bool meshIn0 = hasSwimsuitMeshTop && vertMeshTopSdf[(size_t)idx[0]] >= 0.0f;
				bool meshIn1 = hasSwimsuitMeshTop && vertMeshTopSdf[(size_t)idx[1]] >= 0.0f;
				bool meshIn2 = hasSwimsuitMeshTop && vertMeshTopSdf[(size_t)idx[2]] >= 0.0f;

				if (!in0 && !in1 && !in2 && !meshIn0 && !meshIn1 && !meshIn2) continue;

				coveredBodyTriangles[t] = 1;
				bool allSwimIn = in0 && in1 && in2;
				bool allCovered = (in0 || meshIn0) && (in1 || meshIn1) && (in2 || meshIn2);
				if (allCovered) fullyCoveredTriangles[t] = 1;

				std::vector<SplitCorner> basePoly(3);
				for (int k = 0; k < 3; k++)
				{
					size_t vi = (size_t)idx[k];
					basePoly[(size_t)k].p = bodyPos[vi];
					basePoly[(size_t)k].n = NormalizeOr(vertices.data[vi].normal, smoothNormals[vi]);
					basePoly[(size_t)k].pushN = smoothNormals[vi];
					basePoly[(size_t)k].uv = vertices.data[vi].uv;
					basePoly[(size_t)k].w = (vi < weights.nElements) ? toWeights(weights.data[vi]) : CoveredBodyBoneWeights();
					basePoly[(size_t)k].bodyVert = idx[k];
					basePoly[(size_t)k].sdf = vertSdf[vi];
					basePoly[(size_t)k].outerSdf = vertSdf[vi];
				}

				auto emitInsideSwim = [&](const std::vector<SplitCorner>& swimPoly)
				{
					if (swimPoly.size() < 3) return;
					if (!isUnderbustMeshTop)
					{
						emitFabric(swimPoly, EBodywearFabricZone::Base);
						return;
					}
					bool anyOver = false;
					bool allOver = true;
					std::vector<SplitCorner> splitSwim = swimPoly;
					for (auto& c : splitSwim)
					{
						c.sdf = (c.bodyVert >= 0) ? vertMeshTopSdf[(size_t)c.bodyVert] : evalSwimsuitMeshTopSdf(c.p);
						if (c.sdf >= 0.0f) anyOver = true;
						else allOver = false;
					}
					if (!anyOver)
					{
						emitFabric(swimPoly, EBodywearFabricZone::Base);
					}
					else if (allOver)
					{
						emitMeshSplitCollar(splitSwim, EBodywearFabricZone::MeshOverSwimsuit);
					}
					else
					{
						emitMeshSplitCollar(clipPoly(splitSwim, true, false), EBodywearFabricZone::MeshOverSwimsuit);
						emitFabric(clipPoly(splitSwim, false, false), EBodywearFabricZone::Base);
					}
				};

				if (allSwimIn)
				{
					emitInsideSwim(basePoly);
				}
				else
				{
					std::vector<SplitCorner> outsideSwim;
					if (in0 || in1 || in2)
					{
						emitInsideSwim(clipPoly(basePoly, true));
						outsideSwim = clipPoly(basePoly, false);
					}
					else
					{
						outsideSwim = basePoly;
					}

					if (hasSwimsuitMeshTop && outsideSwim.size() >= 3)
					{
						bool anyMIn = false;
						bool allMIn = true;
						for (auto& c : outsideSwim)
						{
							c.sdf = (c.bodyVert >= 0) ? vertMeshTopSdf[(size_t)c.bodyVert] : evalSwimsuitMeshTopSdf(c.p);
							c.outerSdf = c.sdf;
							if (c.sdf >= 0.0f) anyMIn = true;
							else allMIn = false;
						}
						if (allMIn)
						{
							emitMeshSplitCollar(outsideSwim, EBodywearFabricZone::MeshTop);
						}
						else
						{
							std::vector<SplitCorner> rem = outsideSwim;
							if (anyMIn)
							{
								emitMeshSplitCollar(clipPoly(outsideSwim, true), EBodywearFabricZone::MeshTop);
								rem = clipPoly(outsideSwim, false);
							}
							if (rem.size() >= 3)
							{
								for (auto& c : rem) c.sdf = neckCutH - Dot(c.p, upAxis);
								emitTrimTo(clipPoly(rem, true), skinTrimCorners, &skinTrimBodyTris, (int32)t);
								emitTrimTo(clipPoly(rem, false), neckTrimCorners, nullptr, -1);
							}
						}
					}
					else if (isLeotard && outsideSwim.size() >= 3)
					{
						for (auto& c : outsideSwim) c.sdf = neckCutH - Dot(c.p, upAxis);
						emitTrimTo(clipPoly(outsideSwim, true), skinTrimCorners, &skinTrimBodyTris, (int32)t);
						emitTrimTo(clipPoly(outsideSwim, false), neckTrimCorners, nullptr, -1);
					}
					else
					{
						emitTrimTo(outsideSwim, skinTrimCorners, &skinTrimBodyTris, (int32)t);
					}
				}
			}

			bodywearPhase.Next(EApparelProfileSlot::GenBodywearClip);
			// 7. Non-brief bodywear: replace the whole body below the neck with an opaque nude overlay.
			//    Arms, hands, legs and feet are included. The garment's own fabric and painting indices stay unchanged.
			nudeBodysuit = (settings.style != EBodywearStyle::VCutBriefs);
			if (nudeBodysuit)
			{
				// Keep outside sub-polygons of triangles straddling the garment cut (already in skinTrimCorners)
				// and skip all body triangles already handled by step 6 (fully covered or straddling) so the nude
				// bodysuit never duplicates coplanar triangles underneath the garment fabric.
				std::vector<uint8> fabricHandled = coveredBodyTriangles;

				// Reuse neckCutH computed above so the nude bodysuit and turtle-neck mesh top meet at the exact same collar height.

				auto buildSurface = [&](const Dolls::Geometry::ILod& surfaceLod, const Dolls::Skinning::ISubModelSkin& surfaceSkin,
					const std::vector<Vec3>& positions, const std::vector<Vec3>& normals, const std::vector<uint32>* surfaceRegions, uint64 skippedSections,
					const std::vector<uint8>* skipTriangles, std::vector<int32>* outNudeBodyTris,
					std::vector<StoredCorner>& nude, std::vector<StoredCorner>& neckTrim, std::vector<uint8>& covered)
				{
					auto surfaceVertices = surfaceLod.GetVertexArray();
					auto surfaceWeights = surfaceSkin.VertexWeights();
					size_t t = 0;
					for (int32 s = 0; s < surfaceLod.GetSectionCount(); s++)
					{
						auto tris = surfaceLod.GetSection(s).GetTriangleArray();
						for (size_t st = 0; st < tris.nElements; st++, t++)
						{
							if (s < 64 && (skippedSections & (uint64(1) << s)) != 0) continue;
							if (skipTriangles && t < skipTriangles->size() && (*skipTriangles)[t] != 0) continue;
							const auto& tri = tris.data[st];
							const int32 idx[3] = { tri.A, tri.B, tri.C };
							bool isArm = surfaceRegions != nullptr &&
								((*surfaceRegions)[t] & (Tailor::BodyRegionMask::LeftArm | Tailor::BodyRegionMask::RightArm)) != 0;

							SplitCorner corners[3];
							int32 insideCount = 0;
							for (int k = 0; k < 3; k++)
							{
								size_t vi = (size_t)idx[k];
								corners[k].p = positions[vi];
								corners[k].n = NormalizeOr(surfaceVertices.data[vi].normal, normals[vi]);
								corners[k].pushN = normals[vi];
								corners[k].uv = surfaceVertices.data[vi].uv;
								corners[k].w = (vi < surfaceWeights.nElements) ? toWeights(surfaceWeights.data[vi]) : CoveredBodyBoneWeights();
								corners[k].bodyVert = idx[k];
								corners[k].sdf = isArm ? 1.0f : (neckCutH - Dot(positions[vi], upAxis));
								if (corners[k].sdf >= 0.0f) insideCount++;
							}
							if (insideCount == 0) continue;

							covered[t] = 1;

							auto emit = [&](const std::vector<SplitCorner>& poly, std::vector<StoredCorner>& out, std::vector<int32>* bodyTrisOut)
							{
								for (size_t k = 1; k + 1 < poly.size(); k++)
								{
									const SplitCorner* pc[3] = { &poly[0], &poly[k], &poly[k + 1] };
									if (Length(Cross(pc[1]->p - pc[0]->p, pc[2]->p - pc[0]->p)) < 1.0e-10f) continue;
									for (int j = 0; j < 3; j++)
									{
										StoredCorner sc;
										sc.position = pc[j]->p;
										sc.normal = pc[j]->n;
										sc.pushNormal = pc[j]->pushN;
										sc.uv = pc[j]->uv;
										sc.boneWeights = pc[j]->w;
										out.push_back(sc);
									}
									if (bodyTrisOut) bodyTrisOut->push_back((int32)t);
								}
							};

							if (insideCount == 3)
							{
								if (Length(Cross(corners[1].p - corners[0].p, corners[2].p - corners[0].p)) >= 1.0e-10f)
								{
									for (int k = 0; k < 3; k++)
									{
										StoredCorner sc;
										sc.position = corners[k].p;
										sc.normal = corners[k].n;
										sc.pushNormal = corners[k].pushN;
										sc.uv = corners[k].uv;
										sc.boneWeights = corners[k].w;
										nude.push_back(sc);
									}
									if (outNudeBodyTris) outNudeBodyTris->push_back((int32)t);
								}
								continue;
							}

							auto clipNeck = [&](bool keepBelow) -> std::vector<SplitCorner>
							{
								std::vector<SplitCorner> poly;
								poly.reserve(4);
								for (int k = 0; k < 3; k++)
								{
									const SplitCorner& a = corners[k];
									const SplitCorner& b = corners[(k + 1) % 3];
									bool aIn = keepBelow ? (a.sdf >= 0.0f) : (a.sdf <= 0.0f);
									bool bIn = keepBelow ? (b.sdf >= 0.0f) : (b.sdf <= 0.0f);
									if (aIn) poly.push_back(a);
									if (aIn != bIn)
									{
										float denom = b.sdf - a.sdf;
										float frac = fabsf(denom) > 1.0e-8f ? clamp(-a.sdf / denom, 0.0f, 1.0f) : 0.5f;
										SplitCorner cut;
										cut.p = a.p + (b.p - a.p) * frac;
										cut.n = NormalizeOr(a.n + (b.n - a.n) * frac, a.n);
										cut.pushN = NormalizeOr(a.pushN + (b.pushN - a.pushN) * frac, a.pushN);
										cut.uv = a.uv + (b.uv - a.uv) * frac;
										cut.w = BlendSkinWeights(a.w, b.w, frac);
										cut.bodyVert = -1;
										cut.sdf = 0.0f;
										poly.push_back(cut);
									}
								}
								return poly;
							};
							emit(clipNeck(true), nude, outNudeBodyTris);
							emit(clipNeck(false), neckTrim, nullptr);
						}
					}
				};

				skinTrimCorners.reserve(nBodyTris * 3);
				skinTrimBodyTris.reserve(nBodyTris);
				buildSurface(lod, *skin, bodyPos, smoothNormals, &regions, 0, &fabricHandled, &skinTrimBodyTris, skinTrimCorners, neckTrimCorners, coveredBodyTriangles);

				// A face appendage may carry the lower neck and the tops of the shoulders. Cover that part too.
				int32 appendageCount = doll.appendages ? max(doll.appendageCount, 0) : 0;
				appendageBodysuits.resize((size_t)appendageCount);
				for (int32 ai = 0; ai < appendageCount; ai++)
				{
					const auto* appendage = doll.appendages[ai];
					if (!appendage || appendage->GetLODCount() <= 0) continue;
					auto& appendageLod = appendage->Lod(0);
					auto av = appendageLod.GetVertexArray();
					bool reachesBelowNeck = false;
					for (size_t i = 0; i < av.nElements; i++)
					{
						if (Dot(av.data[i].position, upAxis) <= neckCutH)
						{
							reachesBelowNeck = true;
							break;
						}
					}
					if (!reachesBelowNeck) continue;

					auto appendageBones = appendage->GetBoneArray();
					AutoFree<Dolls::Skinning::ISubModelSkin> appendageSkin;
					try
					{
						std::vector<int32> appendageFolds(appendageBones.nElements);
						cstr appendageHelpers = (doll.appendageFoldHelpers && doll.appendageFoldHelpers[ai]) ? doll.appendageFoldHelpers[ai] : "";
						(void)Dolls::Skinning::MapSkinFolds(appendageBones, appendageHelpers, appendageFolds.data(), (int32)appendageFolds.size());
						appendageSkin = Dolls::Skinning::BuildSubModelSkin(appendageLod, (int32)appendageBones.nElements, bonePaletteCapacity, { appendageFolds.data(), appendageFolds.size() });
					}
					catch (IException& ex)
					{
						Throw(ex.ErrorCode(), "IBodywearGeometry::Build: skin of appendage %s could not be built: %s", appendage->Name(), ex.Message());
					}

					std::vector<Vec3> appendagePos(av.nElements, Vec3{ 0, 0, 0 });
					std::vector<Vec3> rawAppendageNormals(av.nElements, Vec3{ 0, 0, 0 });
					for (size_t i = 0; i < av.nElements; i++) appendagePos[i] = av.data[i].position;
					size_t appendageTriCount = 0;
					uint64 skippedAppSections = doll.appendageSkippedSections ? doll.appendageSkippedSections[ai] : 0;
					for (int32 s = 0; s < appendageLod.GetSectionCount(); s++)
					{
						auto tris = appendageLod.GetSection(s).GetTriangleArray();
						appendageTriCount += tris.nElements;
						if (s < 64 && (skippedAppSections & (uint64(1) << s)) != 0) continue;
						for (size_t t = 0; t < tris.nElements; t++)
						{
							const auto& tri = tris.data[t];
							Vec3 fn = -Cross(appendagePos[(size_t)tri.B] - appendagePos[(size_t)tri.A], appendagePos[(size_t)tri.C] - appendagePos[(size_t)tri.A]);
							rawAppendageNormals[(size_t)tri.A] = rawAppendageNormals[(size_t)tri.A] + fn;
							rawAppendageNormals[(size_t)tri.B] = rawAppendageNormals[(size_t)tri.B] + fn;
							rawAppendageNormals[(size_t)tri.C] = rawAppendageNormals[(size_t)tri.C] + fn;
						}
					}
					std::vector<Vec3> appendageNormals(av.nElements, Vec3{ 0, 0, 0 });
					for (size_t i = 0; i < av.nElements; i++)
					{
						appendageNormals[i] = normalGrid.QueryWeldedNormal(appendagePos[i], rawAppendageNormals[i], NormalizeOr(av.data[i].normal, Vec3{ 0, 0, 1 }));
					}
					auto& out = appendageBodysuits[(size_t)ai];
					auto apPalette = appendageSkin->PaletteBones();
					out.attachmentPalette.assign(apPalette.data, apPalette.data + apPalette.nElements);
					out.covered.assign(appendageTriCount, 0);
					if (hasUpperTorsoOverlay)
					{
						std::vector<StoredCorner> belowNeck;
						buildSurface(appendageLod, *appendageSkin, appendagePos, appendageNormals, nullptr, doll.appendageSkippedSections ? doll.appendageSkippedSections[ai] : 0, nullptr, nullptr, belowNeck, out.neckTrim, out.covered);
						for (size_t ci = 0; ci + 2 < belowNeck.size(); ci += 3)
						{
							std::vector<SplitCorner> apPoly(3);
							int32 inCount = 0;
							for (int k = 0; k < 3; k++)
							{
								const auto& sc = belowNeck[ci + (size_t)k];
								apPoly[(size_t)k].p = sc.position;
								apPoly[(size_t)k].n = sc.normal;
								apPoly[(size_t)k].pushN = sc.pushNormal;
								apPoly[(size_t)k].uv = sc.uv;
								apPoly[(size_t)k].w = sc.boneWeights;
								float d = hasSwimsuitMeshTop ? evalSwimsuitMeshTopSdf(sc.position) : evalLeotardUpperSdf(sc.position);
								apPoly[(size_t)k].sdf = d;
								apPoly[(size_t)k].outerSdf = d;
								if (d >= 0.0f) inCount++;
							}
							auto emitAppendageFabricZone = [&](const std::vector<SplitCorner>& poly, EBodywearFabricZone apZone)
							{
								if (poly.size() < 3) return;
								bool anyPositive = false;
								for (const auto& c : poly)
								{
									if (c.outerSdf > 1.0e-5f) { anyPositive = true; break; }
								}
								for (size_t k = 1; k + 1 < poly.size(); k++)
								{
									const SplitCorner* pc[3] = { &poly[0], &poly[k], &poly[k + 1] };
									if (Length(Cross(pc[1]->p - pc[0]->p, pc[2]->p - pc[0]->p)) < 1.0e-10f) continue;
									for (int j = 0; j < 3; j++)
									{
										StoredCorner sc;
										sc.position = extrusionMeters > 1.0e-6f ? (pc[j]->p + pc[j]->pushN * extrusionMeters) : pc[j]->p;
										sc.normal = pc[j]->n;
										sc.pushNormal = pc[j]->pushN;
										sc.uv = pc[j]->uv;
										sc.boneWeights = pc[j]->w;
										out.fabric.push_back(sc);
									}
									out.fabricIsRim.push_back(0);
									out.fabricZone.push_back((uint8)apZone);
								}
								if (extrusionMeters > 1.0e-6f && anyPositive)
								{
									size_t m = poly.size();
									for (size_t k = 0; k < m; k++)
									{
										const SplitCorner& a = poly[k];
										const SplitCorner& b = poly[(k + 1) % m];
										if (fabsf(a.outerSdf) > 1.0e-5f || fabsf(b.outerSdf) > 1.0e-5f) continue;
										Vec3 aOut = a.p + a.pushN * extrusionMeters;
										Vec3 bOut = b.p + b.pushN * extrusionMeters;
										Vec3 aIn = a.p;
										Vec3 bIn = b.p;
										if (Length(bOut - aOut) < 1.0e-6f) continue;
										Vec3 rimN = NormalizeOr(-Cross(aIn - aOut, bIn - aOut), NormalizeOr(a.n + b.n, a.n));
										StoredCorner cAOut{ aOut, rimN, a.pushN, a.uv, a.w };
										StoredCorner cBOut{ bOut, rimN, b.pushN, b.uv, b.w };
										StoredCorner cAIn{ aIn, rimN, Vec3{ 0, 0, 0 }, a.uv, a.w };
										StoredCorner cBIn{ bIn, rimN, Vec3{ 0, 0, 0 }, b.uv, b.w };
										auto pushApRim = [&](const StoredCorner& t0, const StoredCorner& t1, const StoredCorner& t2)
										{
											if (Length(Cross(t1.position - t0.position, t2.position - t0.position)) < 1.0e-10f) return;
											out.fabric.push_back(t0);
											out.fabric.push_back(t1);
											out.fabric.push_back(t2);
											out.fabricIsRim.push_back(1);
											out.fabricZone.push_back((uint8)apZone);
										};
										pushApRim(cAOut, cAIn, cBIn);
										pushApRim(cAOut, cBIn, cBOut);
									}
								}
							};

							auto emitAppendageFabric = [&](const std::vector<SplitCorner>& poly)
							{
								EBodywearFabricZone baseZone = hasSwimsuitMeshTop ? EBodywearFabricZone::MeshTop : EBodywearFabricZone::Base;
								if (!hasSwimsuitMeshTop)
								{
									emitAppendageFabricZone(poly, baseZone);
									return;
								}
								bool anyAbove = false;
								bool anyBelow = false;
								for (const auto& c : poly)
								{
									if (evalCollarSdf(c.p) >= 0.0f) anyAbove = true;
									else anyBelow = true;
								}
								if (!anyAbove)
								{
									emitAppendageFabricZone(poly, baseZone);
								}
								else if (!anyBelow)
								{
									emitAppendageFabricZone(poly, EBodywearFabricZone::MeshCollar);
								}
								else
								{
									std::vector<SplitCorner> splitPoly = poly;
									for (auto& c : splitPoly) c.sdf = evalCollarSdf(c.p);
									emitAppendageFabricZone(clipPoly(splitPoly, true, false), EBodywearFabricZone::MeshCollar);
									emitAppendageFabricZone(clipPoly(splitPoly, false, false), baseZone);
								}
							};

							if (inCount == 3)
							{
								emitAppendageFabric(apPoly);
							}
							else if (inCount == 0)
							{
								emitTrimTo(apPoly, out.nude, nullptr, -1);
							}
							else
							{
								emitAppendageFabric(clipPoly(apPoly, true));
								emitTrimTo(clipPoly(apPoly, false), out.nude, nullptr, -1);
							}
						}
					}
					else
					{
						buildSurface(appendageLod, *appendageSkin, appendagePos, appendageNormals, nullptr, doll.appendageSkippedSections ? doll.appendageSkippedSections[ai] : 0, nullptr, nullptr, out.nude, out.neckTrim, out.covered);
					}
				}
			}

			// Mesh bodysuit: a layer under the leotard. The nude overlay that replaces the body below the neck becomes bodysuit fabric,
			// from the feet and legs up to the base of the neck (a high neck edge, independent of the leotard neckline) and down the arms to the wrists.
			// Hands stay skin. Where the leotard covers, the nude overlay was already left out, so the bodysuit is culled there and the leotard,
			// offset outward over the nude surface, is drawn as the leotard with its own colour, sheerness and gloss.
			if (nudeBodysuit && isLeotard && settings.leotardMeshBodysuit)
			{
				auto wristS = [&](int side) -> float
				{
					return measurements.hasForearms ? (upperArmLen[side] + forearmLen[side] * 0.96f) : (upperArmLen[side] * 1.85f);
				};
				auto isHand = [&](cr_vec3 p, uint32 reg) -> bool
				{
					// Hands are often unclassified (Any): a point past the wrist, close to that arm, is a hand
					constexpr float HAND_AXIS_RADIUS = 0.09f; // Metres from the forearm axis, beyond the wrist, within which a point is the hand
					bool armRegion = (reg & (Tailor::BodyRegionMask::LeftArm | Tailor::BodyRegionMask::RightArm)) != 0;
					if (!armRegion && reg != Tailor::BodyRegionMask::Any) return false;
					for (int side = 0; side < 2; side++)
					{
						if (armRegion)
						{
							int want = (reg & Tailor::BodyRegionMask::LeftArm) != 0 ? 0 : 1;
							if (side != want) continue;
						}
						if (evalArmDist(p, side) <= wristS(side)) continue;
						Vec3 wrist = measurements.hasForearms ? measurements.wrists[side] : measurements.elbows[side];
						Vec3 axis = measurements.hasForearms ? forearmDir[side] : upperArmDir[side];
						Vec3 rel = p - wrist;
						Vec3 radial = rel - axis * Dot(rel, axis);
						if (Length(radial) <= HAND_AXIS_RADIUS) return true;
					}
					return false;
				};

				auto sameArmholePoint = [](const StoredCorner& x, const StoredCorner& y) -> bool
				{
					return x.position.x == y.position.x && x.position.y == y.position.y && x.position.z == y.position.z;
				};
				auto clipArmhole = [&](const StoredCorner* src, const float* d, bool keepFabric, StoredCorner* outPoly) -> int
				{
					int count = 0;
					auto add = [&](const StoredCorner& corner)
					{
						if (count > 0 && sameArmholePoint(outPoly[count - 1], corner)) return;
						outPoly[count++] = corner;
					};
					for (int k = 0; k < 3; k++)
					{
						int nk = k == 2 ? 0 : k + 1;
						bool in0 = keepFabric ? (d[k] >= 0.0f) : (d[k] < 0.0f);
						bool in1 = keepFabric ? (d[nk] >= 0.0f) : (d[nk] < 0.0f);
						if (in0) add(src[k]);
						if (in0 != in1)
						{
							// Canonical endpoint order gives both sides and adjacent triangles the same cut vertex
							const StoredCorner* p0 = &src[k];
							const StoredCorner* p1 = &src[nk];
							float d0 = d[k];
							float d1 = d[nk];
							bool swapOrder = false;
							if (p0->position.x != p1->position.x) swapOrder = p0->position.x > p1->position.x;
							else if (p0->position.y != p1->position.y) swapOrder = p0->position.y > p1->position.y;
							else swapOrder = p0->position.z > p1->position.z;
							if (swapOrder)
							{
								p0 = &src[nk]; p1 = &src[k];
								d0 = d[nk]; d1 = d[k];
							}
							float denom = d1 - d0;
							float frac = fabsf(denom) > 1.0e-8f ? clamp(-d0 / denom, 0.0f, 1.0f) : 0.5f;
							if (frac <= 0.0f) add(*p0);
							else if (frac >= 1.0f) add(*p1);
							else
							{
								StoredCorner cut;
								cut.position = p0->position + (p1->position - p0->position) * frac;
								cut.normal = NormalizeOr(p0->normal + (p1->normal - p0->normal) * frac, p0->normal);
								cut.pushNormal = NormalizeOr(p0->pushNormal + (p1->pushNormal - p0->pushNormal) * frac, p0->pushNormal);
								cut.uv = p0->uv + (p1->uv - p0->uv) * frac;
								cut.boneWeights = BlendSkinWeights(p0->boneWeights, p1->boneWeights, frac);
								add(cut);
							}
						}
					}
					if (count > 1 && sameArmholePoint(outPoly[0], outPoly[count - 1])) count--;
					return count;
				};

				std::vector<StoredCorner> keptSkin;
				std::vector<int32> keptSkinTris;
				size_t nSkinTris = skinTrimCorners.size() / 3;
				keptSkin.reserve(skinTrimCorners.size());
				keptSkinTris.reserve(nSkinTris);

				auto emitSkin = [&](const StoredCorner& x, const StoredCorner& y, const StoredCorner& z, int32 bodyTri)
				{
					keptSkin.push_back(x);
					keptSkin.push_back(y);
					keptSkin.push_back(z);
					keptSkinTris.push_back(bodyTri);
				};
				auto emitBodysuit = [&](const StoredCorner& x, const StoredCorner& y, const StoredCorner& z, int32 bodyTri)
				{
					fabricCorners.push_back(x);
					fabricCorners.push_back(y);
					fabricCorners.push_back(z);
					Vec3 centre = (x.position + y.position + z.position) * (1.0f / 3.0f);
					TriMeta meta;
					meta.layer = EBodywearLayer::Fabric;
					meta.zone = EBodywearFabricZone::MeshBodysuit;
					meta.bindCentroid = centre;
					meta.bindNormal = x.normal;
					meta.bindHeight = Dot(centre, upAxis);
					triMeta.push_back(meta);
					triLayers.push_back((uint8)EBodywearLayer::Fabric);
					while (bodysuitFabricBodyTris.size() + 1 < triMeta.size()) bodysuitFabricBodyTris.push_back(-1);
					bodysuitFabricBodyTris.push_back(bodyTri);
				};

				const StoredCorner* skinData = skinTrimCorners.data();
				const uint32* regionData = regions.data();
				for (size_t t = 0; t < nSkinTris; t++)
				{
					const StoredCorner* tri = skinData + t * 3;
					const StoredCorner& a = tri[0];
					const StoredCorner& b = tri[1];
					const StoredCorner& c = tri[2];
					Vec3 mid = (a.position + b.position + c.position) * (1.0f / 3.0f);
					uint32 reg = Tailor::BodyRegionMask::Any;
					int32 bodyTri = t < skinTrimBodyTris.size() ? skinTrimBodyTris.data()[t] : -1;
					if (bodyTri >= 0 && (size_t)bodyTri < regions.size()) reg = regionData[bodyTri];
					bool keepSkin = isHand(mid, reg);
					if (keepSkin)
					{
						emitSkin(a, b, c, bodyTri);
						continue;
					}
					if (sleevelessBodysuit)
					{
						float d[3] = { bodyArmholeD(a.position, bodyTri), bodyArmholeD(b.position, bodyTri), bodyArmholeD(c.position, bodyTri) };
						int inCount = (d[0] >= 0.0f ? 1 : 0) + (d[1] >= 0.0f ? 1 : 0) + (d[2] >= 0.0f ? 1 : 0);
						if (inCount == 0)
						{
							emitSkin(a, b, c, bodyTri);
							continue;
						}
						if (inCount < 3)
						{
							StoredCorner poly[6];
							for (int side = 0; side < 2; side++)
							{
								bool fabricSide = side == 0;
								int count = clipArmhole(tri, d, fabricSide, poly);
								for (int k = 1; k + 1 < count; k++)
								{
									if (Length(Cross(poly[k].position - poly[0].position, poly[k + 1].position - poly[0].position)) < 1.0e-10f) continue;
									if (fabricSide) emitBodysuit(poly[0], poly[k], poly[k + 1], bodyTri);
									else emitSkin(poly[0], poly[k], poly[k + 1], bodyTri);
								}
							}
							continue;
						}
					}
					emitBodysuit(a, b, c, bodyTri);
				}
				skinTrimCorners.swap(keptSkin);
				skinTrimBodyTris.swap(keptSkinTris);

				for (auto& out : appendageBodysuits)
				{
					std::vector<StoredCorner> keptNude;
					size_t nNude = out.nude.size() / 3;
					for (size_t t = 0; t < nNude; t++)
					{
						const StoredCorner& a = out.nude[t * 3];
						const StoredCorner& b = out.nude[t * 3 + 1];
						const StoredCorner& c = out.nude[t * 3 + 2];
						if (sleevelessBodysuit)
						{
							// Use the same armholes where the face carries the outer shoulders; the lower neck and upper back stay covered
							StoredCorner tri[3] = { a, b, c };
							float d[3] = { evalSleevelessD(tri[0].position), evalSleevelessD(tri[1].position), evalSleevelessD(tri[2].position) };
							int inCount = (d[0] >= 0.0f ? 1 : 0) + (d[1] >= 0.0f ? 1 : 0) + (d[2] >= 0.0f ? 1 : 0);
							if (inCount == 0)
							{
								keptNude.push_back(tri[0]);
								keptNude.push_back(tri[1]);
								keptNude.push_back(tri[2]);
								continue;
							}
							if (inCount < 3)
							{
								StoredCorner poly[6];
								for (int side = 0; side < 2; side++)
								{
									bool fabricSide = side == 0;
									int count = clipArmhole(tri, d, fabricSide, poly);
									for (int k = 1; k + 1 < count; k++)
									{
										if (Length(Cross(poly[k].position - poly[0].position, poly[k + 1].position - poly[0].position)) < 1.0e-10f) continue;
										if (fabricSide)
										{
											out.fabric.push_back(poly[0]);
											out.fabric.push_back(poly[k]);
											out.fabric.push_back(poly[k + 1]);
											out.fabricIsRim.push_back(0);
											out.fabricZone.push_back((uint8)EBodywearFabricZone::MeshBodysuit);
										}
										else
										{
											keptNude.push_back(poly[0]);
											keptNude.push_back(poly[k]);
											keptNude.push_back(poly[k + 1]);
										}
									}
								}
								continue;
							}
						}
						// The appendage nude overlay is already cut at the base of the neck, so all of it becomes bodysuit fabric
						out.fabric.push_back(a);
						out.fabric.push_back(b);
						out.fabric.push_back(c);
						out.fabricIsRim.push_back(0);
						out.fabricZone.push_back((uint8)EBodywearFabricZone::MeshBodysuit);
					}
					out.nude.swap(keptNude);
				}
			}

			if (nudeBodysuit && isLeotard && settings.leotardMeshBodysuit)
			{
				meshBodysuitActive = true;
				std::vector<uint8> zones(triMeta.size()), rims(triMeta.size());
				for (size_t i = 0; i < triMeta.size(); i++)
				{
					zones[i] = (uint8)triMeta[i].zone;
					rims[i] = triMeta[i].isRim ? 1 : 0;
					if (triMeta[i].zone == EBodywearFabricZone::MeshBodysuit && i < bodysuitFabricBodyTris.size())
					{
						int32 bodyTri = bodysuitFabricBodyTris[i];
						if (bodyTri >= 0 && (size_t)bodyTri < coveredBodyTriangles.size()) coveredBodyTriangles[(size_t)bodyTri] = 1;
					}
				}
				BuildBodysuitRims(fabricCorners, zones, rims, &bodysuitFabricBodyTris, bodysuitRims);
				for (auto& ap : appendageBodysuits)
				{
					if (!ap.fabric.empty()) BuildBodysuitRims(ap.fabric, ap.fabricZone, ap.fabricIsRim, nullptr, ap.rims);
				}
			}
			if (nudeBodysuit && isHalterLeotard)
			{
				// Close the clearance between the raised halter fabric and the skin or bodysuit beneath its shoulders and neck
				BuildLeotardWalls(armpitHShared - max(measurements.armRadius, 0.04f) * 2.0f);
			}
			if (nudeBodysuit && isLeotard &&
				(settings.leotardNeckline == ELeotardNeckline::VNeck || settings.leotardNeckline == ELeotardNeckline::Sweetheart))
			{
				// Stretched fabric spans the cleft between the breasts instead of following the skin into it.
				// The current body surface supplies both breast points, so a morph rebuilds the bridge to fit.
				constexpr float CLEFT_STRENGTH = 0.60f;          // Fraction of the way from the skin to the line joining the left and right breasts
				constexpr float CLEFT_FULL_WIDTH = 0.35f;        // Fraction of the centre-to-breast distance that keeps the full bridge
				constexpr float CLEFT_ABOVE_HOLD = 0.01f;        // Metres above the bottom of the neckline with the full bridge
				constexpr float CLEFT_ABOVE_FADE = 0.04f;        // Metres over which the bridge fades up the sides of the neckline
				constexpr float CLEFT_CAVITY_MIN = 0.00025f;     // Metres of lift above which the surface behind the fabric is drawn
				constexpr int CLEFT_ROWS = 17;                   // Horizontal sections sampled between the underbust and the neckline
				float apexH = measurements.neckBaseHeight - torsoSpanShared * (settings.leotardNeckline == ELeotardNeckline::VNeck ? 0.35f : 0.34f);
				float bottomH = min(underbustH, apexH - 0.04f);
				float holdH = clamp(cleftBustH, bottomH + 0.01f, apexH);
				float topH = apexH + CLEFT_ABOVE_HOLD + CLEFT_ABOVE_FADE;
				float leftW = max(leftNippleY, 0.03f);
				float rightW = max(-rightNippleY, 0.03f);
				float spanW = leftW + rightW;
				float rowStep = (topH - bottomH) / (float)(CLEFT_ROWS - 1);
				float invRowStep = 1.0f / rowStep;
				float samples[CLEFT_ROWS][2];
				float sideY[2] = { chestMidY - rightW, chestMidY + leftW };
				for (int r = 0; r < CLEFT_ROWS; r++)
				{
					samples[r][0] = -FLT_MAX;
					samples[r][1] = -FLT_MAX;
				}

				const Vec3 origin = measurements.torsoAxis;
				const Vec3* body = bodyPos.data();
				const Vec3* smooth = smoothNormals.data();
				const uint32* region = regions.data();
				const auto* tris = bodyTris.data();
				for (size_t t = 0; t < nBodyTris; t++)
				{
					uint32 reg = region[t];
					if ((reg & allowedMask) == 0 || (reg & excludedMask) != 0) continue;
					Vec3 q0 = body[tris[t].a] - origin;
					Vec3 q1 = body[tris[t].b] - origin;
					Vec3 q2 = body[tris[t].c] - origin;
					float h0 = Dot(body[tris[t].a], upAxis);
					float h1 = Dot(body[tris[t].b], upAxis);
					float h2 = Dot(body[tris[t].c], upAxis);
					float loH = min(h0, min(h1, h2));
					float hiH = max(h0, max(h1, h2));
					if (hiH < bottomH || loH > topH) continue;
					float y0 = Dot(q0, leftAxis), y1 = Dot(q1, leftAxis), y2 = Dot(q2, leftAxis);
					float loY = min(y0, min(y1, y2));
					float hiY = max(y0, max(y1, y2));
					if (!((loY <= sideY[0] && hiY >= sideY[0]) || (loY <= sideY[1] && hiY >= sideY[1]))) continue;
					float e1y = y1 - y0, e1h = h1 - h0;
					float e2y = y2 - y0, e2h = h2 - h0;
					float det = e1y * e2h - e2y * e1h;
					if (fabsf(det) < 1.0e-12f) continue;
					float invDet = 1.0f / det;
					float x0 = Dot(q0, forwardAxis), x1 = Dot(q1, forwardAxis), x2 = Dot(q2, forwardAxis);
					int r0 = clamp((int)ceilf((loH - bottomH) * invRowStep), 0, CLEFT_ROWS - 1);
					int r1 = clamp((int)floorf((hiH - bottomH) * invRowStep), 0, CLEFT_ROWS - 1);
					for (int side = 0; side < 2; side++)
					{
						if (sideY[side] < loY || sideY[side] > hiY) continue;
						for (int r = r0; r <= r1; r++)
						{
							float sh = bottomH + rowStep * (float)r;
							float dy = sideY[side] - y0;
							float dh = sh - h0;
							float u = (dy * e2h - e2y * dh) * invDet;
							float v = (e1y * dh - dy * e1h) * invDet;
							if (u < -1.0e-4f || v < -1.0e-4f || u + v > 1.0001f) continue;
							float x = x0 + u * (x1 - x0) + v * (x2 - x0);
							if (x > samples[r][side]) samples[r][side] = x;
						}
					}
				}

				bool haveSamples = true;
				for (int side = 0; side < 2; side++)
				{
					int first = -1;
					for (int r = 0; r < CLEFT_ROWS; r++)
					{
						if (samples[r][side] != -FLT_MAX) { first = r; break; }
					}
					if (first < 0) { haveSamples = false; break; }
					for (int r = 0; r < first; r++) samples[r][side] = samples[first][side];
					for (int r = first + 1; r < CLEFT_ROWS; r++)
					{
						if (samples[r][side] == -FLT_MAX) samples[r][side] = samples[r - 1][side];
					}
				}

				if (haveSamples)
				{
					// Forward displacement in metres; the optional normal becomes the normal of the spanning fabric
					auto cleftLift = [&](cr_vec3 p, cr_vec3 push, Vec3* spanningNormal, float* spanningWeight) -> float
					{
						Vec3 rel = p - origin;
						float y = Dot(rel, leftAxis) - chestMidY;
						float lateralExtent = y >= 0.0f ? y / leftW : -y / rightW;
						if (lateralExtent >= 1.0f) return 0.0f;
						float h = Dot(p, upAxis);
						if (h <= bottomH || h >= topH) return 0.0f;
						float x = Dot(rel, forwardAxis);
						float facing = Dot(push, forwardAxis);
						if (x <= 0.0f || facing <= 0.0f) return 0.0f;

						float lateral = 1.0f - SmoothStep01((lateralExtent - CLEFT_FULL_WIDTH) / (1.0f - CLEFT_FULL_WIDTH));
						float vertical = h < holdH ? SmoothStep01((h - bottomH) / (holdH - bottomH)) :
							1.0f - SmoothStep01((h - (apexH + CLEFT_ABOVE_HOLD)) / CLEFT_ABOVE_FADE);
						float front = SmoothStep01(facing / 0.25f);
						float f = clamp((h - bottomH) * invRowStep, 0.0f, (float)(CLEFT_ROWS - 1));
						int r = min((int)f, CLEFT_ROWS - 2);
						float a = f - (float)r;
						float rightX = samples[r][0] + (samples[r + 1][0] - samples[r][0]) * a;
						float leftX = samples[r][1] + (samples[r + 1][1] - samples[r][1]) * a;
						float across = (y + rightW) / spanW;
						float target = rightX + (leftX - rightX) * across;
						float gap = target - x;
						if (gap <= 0.0f) return 0.0f;
						float weight = CLEFT_STRENGTH * lateral * vertical * front;
						if (spanningNormal && spanningWeight)
						{
							float slopeY = (leftX - rightX) / spanW;
							float dRight = (samples[r + 1][0] - samples[r][0]) * invRowStep;
							float dLeft = (samples[r + 1][1] - samples[r][1]) * invRowStep;
							float slopeH = dRight + (dLeft - dRight) * across;
							*spanningNormal = NormalizeOr(forwardAxis - leftAxis * slopeY - upAxis * slopeH, forwardAxis);
							// Lose the concave shading in proportion to how far the skin lies behind the bridge
							*spanningWeight = lateral * vertical * front * SmoothStep01(gap / 0.006f);
						}
						return gap * weight;
					};

					size_t nFabricTris = min(triMeta.size(), fabricCorners.size() / 3);
					StoredCorner* fabric = fabricCorners.data();
					TriMeta* metaData = triMeta.data();
					bool extruded = extrusionMeters > 1.0e-6f;
					for (size_t t = 0; t < nFabricTris; t++)
					{
						TriMeta& meta = metaData[t];
						if (meta.zone == EBodywearFabricZone::MeshBodysuit) continue;
						StoredCorner* tri = fabric + t * 3;
						bool moved = false;
						for (int k = 0; k < 3; k++)
						{
							StoredCorner& c = tri[k];
							if (meta.isRim && c.pushNormal.x == 0.0f && c.pushNormal.y == 0.0f && c.pushNormal.z == 0.0f) continue; // Inner edge of an extruded wall stays on the skin
							Vec3 base = extruded ? c.position - c.pushNormal * extrusionMeters : c.position;
							Vec3 spanningNormal{ 0, 0, 1 };
							float spanningWeight = 0.0f;
							float lift = cleftLift(base, c.pushNormal, &spanningNormal, &spanningWeight);
							if (lift <= 0.0f) continue;
							c.position = c.position + forwardAxis * lift;
							if (!meta.isRim)
							{
								c.normal = NormalizeOr(c.normal + (spanningNormal - c.normal) * spanningWeight, c.normal);
							}
							moved = true;
						}
						if (moved && !meta.isRim)
						{
							meta.bindCentroid = (tri[0].position + tri[1].position + tri[2].position) * (1.0f / 3.0f);
							meta.bindNormal = NormalizeOr(-Cross(tri[1].position - tri[0].position, tri[2].position - tri[0].position), tri[0].normal);
							meta.bindHeight = Dot(meta.bindCentroid, upAxis);
						}
					}

					// Draw the skin, or the mesh bodysuit, behind the raised fabric so looking into the opening shows the body and never the background
					for (size_t t = 0; t < nBodyTris; t++)
					{
						if (!coveredBodyTriangles.data()[t]) continue;
						uint32 reg = region[t];
						if ((reg & allowedMask) == 0 || (reg & excludedMask) != 0) continue;
						const int32 ids[3] = { tris[t].a, tris[t].b, tris[t].c };
						float lifts[3] = { 0.0f, 0.0f, 0.0f };
						float maxLift = 0.0f;
						for (int k = 0; k < 3; k++)
						{
							size_t vi = (size_t)ids[k];
							lifts[k] = cleftLift(body[vi], smooth[vi], nullptr, nullptr);
							maxLift = max(maxLift, lifts[k]);
						}
						if (maxLift <= CLEFT_CAVITY_MIN)
						{
							Vec3 centre = (body[ids[0]] + body[ids[1]] + body[ids[2]]) * (1.0f / 3.0f);
							Vec3 centreNormal = NormalizeOr(smooth[ids[0]] + smooth[ids[1]] + smooth[ids[2]], smooth[ids[0]]);
							if (cleftLift(centre, centreNormal, nullptr, nullptr) <= CLEFT_CAVITY_MIN) continue;
						}

						float d[3] = { 0.0f, 0.0f, 0.0f };
						int inside = 0;
						for (int k = 0; k < 3; k++)
						{
							d[k] = vertSdf.data()[ids[k]];
							if (d[k] >= 0.0f) inside++;
						}
						if (inside == 0) continue;

						StoredCorner src[3];
						for (int k = 0; k < 3; k++)
						{
							size_t vi = (size_t)ids[k];
							src[k].position = body[vi];
							src[k].normal = NormalizeOr(vertices.data[vi].normal, smooth[vi]);
							src[k].pushNormal = smooth[vi];
							src[k].uv = vertices.data[vi].uv;
							src[k].boneWeights = vi < weights.nElements ? toWeights(weights.data[vi]) : CoveredBodyBoneWeights();
						}
						StoredCorner poly[4];
						int count = 0;
						for (int k = 0; k < 3; k++)
						{
							int nk = k == 2 ? 0 : k + 1;
							bool aIn = d[k] >= 0.0f;
							bool bIn = d[nk] >= 0.0f;
							if (aIn && count < 4) poly[count++] = src[k];
							if (aIn != bIn && count < 4)
							{
								// Use the same endpoint order as the leotard cut
								bool swapOrder = ids[k] > ids[nk];
								int i0 = swapOrder ? nk : k;
								int i1 = swapOrder ? k : nk;
								const StoredCorner& p0 = src[i0];
								const StoredCorner& p1 = src[i1];
								float denom = d[i1] - d[i0];
								float frac = fabsf(denom) > 1.0e-8f ? clamp(-d[i0] / denom, 0.0f, 1.0f) : 0.5f;
								StoredCorner cut;
								cut.position = p0.position + (p1.position - p0.position) * frac;
								cut.normal = NormalizeOr(p0.normal + (p1.normal - p0.normal) * frac, p0.normal);
								cut.pushNormal = NormalizeOr(p0.pushNormal + (p1.pushNormal - p0.pushNormal) * frac, p0.pushNormal);
								cut.uv = p0.uv + (p1.uv - p0.uv) * frac;
								cut.boneWeights = BlendSkinWeights(p0.boneWeights, p1.boneWeights, frac);
								poly[count++] = cut;
							}
						}
						for (int k = 1; k + 1 < count; k++)
						{
							const StoredCorner* c[3] = { &poly[0], &poly[k], &poly[k + 1] };
							if (Length(Cross(c[1]->position - c[0]->position, c[2]->position - c[0]->position)) < 1.0e-10f) continue;
							if (meshBodysuitActive)
							{
								for (int j = 0; j < 3; j++) fabricCorners.push_back(*c[j]);
								Vec3 centre = (c[0]->position + c[1]->position + c[2]->position) * (1.0f / 3.0f);
								TriMeta meta;
								meta.layer = EBodywearLayer::Fabric;
								meta.zone = EBodywearFabricZone::MeshBodysuit;
								meta.bindCentroid = centre;
								meta.bindNormal = c[0]->normal;
								meta.bindHeight = Dot(centre, upAxis);
								triMeta.push_back(meta);
								triLayers.push_back((uint8)EBodywearLayer::Fabric);
								while (bodysuitFabricBodyTris.size() + 1 < triMeta.size()) bodysuitFabricBodyTris.push_back(-1);
								bodysuitFabricBodyTris.push_back((int32)t);
							}
							else
							{
								for (int j = 0; j < 3; j++) skinTrimCorners.push_back(*c[j]);
								while (skinTrimBodyTris.size() + 1 < skinTrimCorners.size() / 3) skinTrimBodyTris.push_back(-1);
								skinTrimBodyTris.push_back((int32)t);
							}
						}
					}

					if (meshBodysuitActive)
					{
						// Remove the walls that would close the open cavity; the restored layer beneath fills the view
						size_t kept = 0;
						BodysuitRim* rimData = bodysuitRims.data();
						for (size_t r = 0; r < bodysuitRims.size(); r++)
						{
							const BodysuitRim& rim = rimData[r];
							bool open = false;
							if (rim.leotard)
							{
								float la = cleftLift(rim.innerB.position, rim.innerB.pushNormal, nullptr, nullptr);
								float lb = cleftLift(rim.innerA.position, rim.innerA.pushNormal, nullptr, nullptr);
								open = la > CLEFT_CAVITY_MIN * 2.0f && lb > CLEFT_CAVITY_MIN * 2.0f;
								if (!open)
								{
									Vec3 spanningNormal{ 0, 0, 1 };
									float spanningWeight = 0.0f;
									BodysuitRim updated = rim;
									updated.outerA.position = updated.outerA.position + forwardAxis * cleftLift(rim.outerA.position, rim.outerA.pushNormal, &spanningNormal, &spanningWeight);
									updated.outerB.position = updated.outerB.position + forwardAxis * cleftLift(rim.outerB.position, rim.outerB.pushNormal, &spanningNormal, &spanningWeight);
									rimData[r] = updated;
								}
							}
							if (!open)
							{
								if (kept != r) rimData[kept] = rimData[r];
								kept++;
							}
						}
						bodysuitRims.resize(kept);
					}
				}
			}

			attachmentCollarAxis = measurements.torsoAxis + forwardAxis * neckAxisX + leftAxis * chestMidY;
			{
				float attachmentSpan = max(neckCutH - measurements.neckBaseHeight, 0.025f);
				attachmentNeckBase = measurements.neckBaseHeight;
				attachmentCollarTop = min(measurements.neckBaseHeight + attachmentSpan * 0.82f, neckCutH);
				attachmentKeyholeTop = measurements.neckBaseHeight - torsoSpanShared * 0.05f;
				float attachmentBackFloor = armpitHShared + torsoSpanShared * 0.06f;
				if (attachmentKeyholeTop <= attachmentBackFloor + 0.02f) attachmentKeyholeTop = attachmentBackFloor;
			}

			SyncPosedFromBind();
			isBuilt = true;
			bodywearPhase.Next(EApparelProfileSlot::GenBodywearOverlay);
		}

		const uint8* CoveredBodyTriangles(OUT int32& count) const override
		{
			count = (int32)coveredBodyTriangles.size();
			return count > 0 ? coveredBodyTriangles.data() : nullptr;
		}

		const uint8* FullyCoveredBodyTriangles(OUT int32& count) const override
		{
			count = (int32)fullyCoveredTriangles.size();
			return count > 0 ? fullyCoveredTriangles.data() : nullptr;
		}

		void Pose(Dolls::Skinning::ISkeletonPose& pose) override
		{
			if (!isBuilt) return;

			std::vector<Matrix4x4> palette(paletteBones.size());
			if (!paletteBones.empty())
			{
				pose.ComputePalette({ paletteBones.data(), paletteBones.size() }, palette.data());
			}
			int32 paletteCount = (int32)palette.size();

			auto skinArray = [&](const std::vector<StoredCorner>& src, float offset, std::vector<Vec3>& outPos, std::vector<Vec3>& outNrm, std::vector<Vec2>& outUV)
			{
				size_t n = src.size();
				outPos.resize(n);
				outNrm.resize(n);
				outUV.resize(n);
				for (size_t i = 0; i < n; i++)
				{
					const auto& sc = src[i];
					float cornerOffset = offset;
					if (meshBodysuitActive && &src == &fabricCorners)
					{
						bool isBodysuit = i / 3 < triMeta.size() && triMeta[i / 3].zone == EBodywearFabricZone::MeshBodysuit;
						cornerOffset = isBodysuit ? studioThickness : offset + studioThickness;
					}
					Vec3 bindP = OffsetPosition(sc.position, sc.pushNormal, cornerOffset);
					Vec3 pos{ 0, 0, 0 };
					Vec3 nrm{ 0, 0, 0 };
					float totalW = 0.0f;
					for (int k = 0; k < CoveredBodyBoneWeights::MAX_BONES_PER_VERTEX; k++)
					{
						uint16 w16 = sc.boneWeights.weight[k];
						if (w16 == 0) continue;
						int32 pi = (int32)sc.boneWeights.index[k];
						if (pi < 0 || pi >= paletteCount) continue;
						float w = (float)w16 * (1.0f / 65535.0f);
						const Matrix4x4& m = palette[(size_t)pi];
						Vec4 p4 = m * Vec4{ bindP.x, bindP.y, bindP.z, 1.0f };
						Vec4 n4 = m * Vec4{ sc.normal.x, sc.normal.y, sc.normal.z, 0.0f };
						pos = pos + Vec3{ p4.x, p4.y, p4.z } * w;
						nrm = nrm + Vec3{ n4.x, n4.y, n4.z } * w;
						totalW += w;
					}
					if (totalW > 1.0e-5f)
					{
						float inv = 1.0f / totalW;
						outPos[i] = pos * inv;
						outNrm[i] = NormalizeOr(nrm, sc.normal);
					}
					else
					{
						outPos[i] = bindP;
						outNrm[i] = sc.normal;
					}
					outUV[i] = sc.uv;
				}
			};

			skinArray(fabricCorners, BODYWEAR_STUDIO_CLEARANCE, posedPositions, posedNormals, posedUVs);
			skinArray(skinTrimCorners, nudeBodysuit ? BODYWEAR_STUDIO_NUDE_CLEARANCE : 0.0f, posedSkinTrimPositions, posedSkinTrimNormals, posedSkinTrimUVs);
			skinArray(neckTrimCorners, 0.0f, posedNeckTrimPositions, posedNeckTrimNormals, posedNeckTrimUVs);
		}

		int32 SkinnedCornerCount(const BodywearSettings& settings) const override
		{
			int32 count = CornerCount();
			float thickness = MeshBodysuitThickness(meshBodysuitActive, settings);
			for (size_t i = 0; i < bodysuitRims.size(); i++)
			{
				if (BodyRimDrawn(bodysuitRims[i], thickness)) count += 6;
			}
			return count;
		}

		int32 AppendageSkinnedFabricCornerCount(int32 appendageIndex, const BodywearSettings& settings) const override
		{
			int32 count = AppendageFabricCornerCount(appendageIndex);
			if (appendageIndex < 0 || (size_t)appendageIndex >= appendageBodysuits.size()) return count;
			const auto& rims = appendageBodysuits[(size_t)appendageIndex].rims;
			float thickness = MeshBodysuitThickness(meshBodysuitActive, settings);
			for (size_t i = 0; i < rims.size(); i++)
			{
				if (RimDrawn(rims[i], thickness)) count += 6;
			}
			return count;
		}
		int32 TriangleCount() const override { return (int32)triMeta.size(); }
		bool IsBodysuitTriUnderTights(size_t triIndex) const
		{
			if (excludedNudeTriangles.empty() || triIndex >= bodysuitFabricBodyTris.size()) return false;
			if (triIndex >= triMeta.size() || triMeta[triIndex].zone != EBodywearFabricZone::MeshBodysuit) return false;
			int32 bodyTri = bodysuitFabricBodyTris[triIndex];
			return bodyTri >= 0 && (size_t)bodyTri < excludedNudeTriangles.size() && excludedNudeTriangles[(size_t)bodyTri] != 0;
		}

		int32 CornerCount() const override
		{
			if (excludedNudeTriangles.empty() || bodysuitFabricBodyTris.empty()) return (int32)fabricCorners.size();
			int32 kept = 0;
			size_t nTris = fabricCorners.size() / 3;
			for (size_t t = 0; t < nTris; t++)
			{
				if (!IsBodysuitTriUnderTights(t)) kept++;
			}
			return kept * 3;
		}
		bool IsSkinTrimTriExcluded(size_t triIndex) const
		{
			if (!nudeBodysuit || excludedNudeTriangles.empty() || triIndex >= skinTrimBodyTris.size()) return false;
			int32 bodyTri = skinTrimBodyTris[triIndex];
			return bodyTri >= 0 && (size_t)bodyTri < excludedNudeTriangles.size() && excludedNudeTriangles[(size_t)bodyTri] != 0;
		}

		int32 SkinTrimCornerCount() const override
		{
			if (!nudeBodysuit || excludedNudeTriangles.empty()) return (int32)skinTrimCorners.size();
			size_t nTris = skinTrimCorners.size() / 3;
			int32 kept = 0;
			for (size_t t = 0; t < nTris; t++)
			{
				if (!IsSkinTrimTriExcluded(t)) kept++;
			}
			return kept * 3;
		}

		void WriteSkinnedCorners(const BodywearSettings& settings, bool sheerShader, bool overTights, OUT CoveredBodyCorner* corners, int32 capacity) const override
		{
			int32 nCorners = SkinnedCornerCount(settings);
			if (nCorners == 0) return;
			if (!corners || capacity < nCorners)
			{
				Throw(0, "IBodywearGeometry::WriteSkinnedCorners: need capacity %d, got %d", nCorners, capacity);
			}

			GarmentMaterial baseMat = BodywearMaterial(settings);
			float offset = overTights ? BODYWEAR_OVER_TIGHTS_CLEARANCE : (nudeBodysuit ? BODYWEAR_OVER_NUDE_CLEARANCE : 0.0f);
			float thickness = MeshBodysuitThickness(meshBodysuitActive, settings);
			offset += thickness;
			int32 nTris = (int32)triMeta.size();
			int32 outIdx = 0;
			const StoredCorner* fabric = fabricCorners.data();
			for (int32 t = 0; t < nTris; t++)
			{
				if (IsBodysuitTriUnderTights((size_t)t)) continue;
				RGBAb col = CornerColourForTriangle(t, settings, baseMat, sheerShader);
				EBodywearFabricZone zone = (size_t)t < triMeta.size() ? triMeta[(size_t)t].zone : EBodywearFabricZone::Base;
				float fabricGloss = FabricGloss(zone, settings, baseMat);
				for (int32 k = 0; k < 3; k++)
				{
					int32 ci = 3 * t + k;
					const auto& sc = fabric[ci];
					auto& dst = corners[outIdx++];
					dst.position = OffsetPosition(sc.position, sc.pushNormal, zone == EBodywearFabricZone::MeshBodysuit ? thickness : offset);
					dst.normal = sc.normal;
					dst.uv = sc.uv;
					dst.colour = col;
					dst.gloss = fabricGloss;
					dst.boneWeights = sc.boneWeights;
				}
			}
			for (size_t r = 0; r < bodysuitRims.size(); r++)
			{
				const BodysuitRim& rim = bodysuitRims[r];
				if (!BodyRimDrawn(rim, thickness)) continue;
				StoredCorner rc[6];
				RimCorners(rim, thickness, offset, OUT rc);
				EBodywearFabricZone zone = rim.leotard ? EBodywearFabricZone::Base : EBodywearFabricZone::MeshBodysuit;
				RGBAb rgb = baseMat.colour;
				float sheer = 0.0f;
				ResolveZoneAppearance(zone, settings, baseMat, OUT rgb, OUT sheer);
				RGBAb col = PackSheerColour(rgb, sheer, sheerShader);
				float gloss = FabricGloss(zone, settings, baseMat);
				for (int k = 0; k < 6; k++)
				{
					auto& dst = corners[outIdx++];
					dst.position = rc[k].position;
					dst.normal = rc[k].normal;
					dst.uv = rc[k].uv;
					dst.colour = col;
					dst.gloss = gloss;
					dst.boneWeights = rc[k].boneWeights;
				}
			}
		}

		void WriteSkinTrimSkinnedCorners(OUT CoveredBodyCorner* corners, int32 capacity) const override
		{
			int32 nCorners = SkinTrimCornerCount();
			if (nCorners == 0) return;
			if (!corners || capacity < nCorners)
			{
				Throw(0, "IBodywearGeometry::WriteSkinTrimSkinnedCorners: need capacity %d, got %d", nCorners, capacity);
			}
			float offset = nudeBodysuit ? BODYWEAR_NUDE_CLEARANCE : 0.0f;
			size_t nTris = skinTrimCorners.size() / 3;
			int32 outIdx = 0;
			for (size_t t = 0; t < nTris; t++)
			{
				if (IsSkinTrimTriExcluded(t)) continue;
				for (size_t k = 0; k < 3; k++)
				{
					const auto& sc = skinTrimCorners[t * 3 + k];
					auto& dst = corners[outIdx++];
					dst.position = offset != 0.0f ? (sc.position + sc.pushNormal * offset) : sc.position;
					dst.normal = sc.normal;
					dst.uv = sc.uv;
					dst.colour = BODYWEAR_FALLBACK_SKIN;
					dst.gloss = BODYWEAR_SKIN_TRIM_GLOSS;
					dst.boneWeights = sc.boneWeights;
				}
			}
		}

		void WritePosedDrawCorners(const BodywearSettings& settings, bool sheerShader, IApparelDrawSink& sink) const override
		{
			if (!isBuilt || triMeta.empty()) return;
			GarmentMaterial baseMat = BodywearMaterial(settings);
			int32 nTris = (int32)triMeta.size();
			for (int32 t = 0; t < nTris; t++)
			{
				if (IsBodysuitTriUnderTights((size_t)t)) continue;
				RGBAb col = CornerColourForTriangle(t, settings, baseMat, sheerShader);
				GarmentMaterial m;
				m.colour = col;
				m.gloss = FabricGloss(triMeta[(size_t)t].zone, settings, baseMat);
				m.keepsTextures = sheerShader;
				GarmentDrawCorner c[3];
				for (int32 k = 0; k < 3; k++)
				{
					size_t ci = (size_t)(3 * t + k);
					c[k].position = posedPositions[ci];
					c[k].normal = posedNormals[ci];
					c[k].uv = posedUVs[ci];
					c[k].material = m;
				}
				sink.AddTriangle(c[0], c[1], c[2]);
			}
		}

		void GetPosedDrawMesh(OUT const Vec3*& positions, OUT const Vec3*& normals, OUT const Vec2*& uvs, OUT const uint8*& outTriLayers, OUT int32& cornerCount) const override
		{
			cornerCount = (int32)posedPositions.size();
			positions = cornerCount > 0 ? posedPositions.data() : nullptr;
			normals = cornerCount > 0 ? posedNormals.data() : nullptr;
			uvs = cornerCount > 0 ? posedUVs.data() : nullptr;
			outTriLayers = !triLayers.empty() ? triLayers.data() : nullptr;
		}

		void WritePosedSkinTrimCorners(IApparelDrawSink& sink) const override
		{
			if (!isBuilt || posedSkinTrimPositions.empty()) return;
			GarmentMaterial m;
			m.colour = BODYWEAR_FALLBACK_SKIN;
			m.gloss = BODYWEAR_SKIN_TRIM_GLOSS;
			m.keepsTextures = !nudeBodysuit;
			size_t nTris = posedSkinTrimPositions.size() / 3;
			for (size_t t = 0; t < nTris; t++)
			{
				if (IsSkinTrimTriExcluded(t)) continue;
				size_t i = t * 3;
				GarmentDrawCorner c[3];
				for (size_t k = 0; k < 3; k++)
				{
					c[k].position = posedSkinTrimPositions[i + k];
					c[k].normal = posedSkinTrimNormals[i + k];
					c[k].uv = posedSkinTrimUVs[i + k];
					c[k].material = m;
				}
				sink.AddTriangle(c[0], c[1], c[2]);
			}
		}

	private:
		static void WriteSurfaceCorners(const std::vector<StoredCorner>& src, float offset, OUT CoveredBodyCorner* corners, int32 capacity)
		{
			int32 n = (int32)src.size();
			if (n == 0) return;
			if (!corners || capacity < n)
			{
				Throw(0, "IBodywearGeometry: bodysuit surface needs capacity %d, got %d", n, capacity);
			}
			for (int32 i = 0; i < n; i++)
			{
				const auto& sc = src[(size_t)i];
				auto& dst = corners[i];
				dst.position = offset != 0.0f ? (sc.position + sc.pushNormal * offset) : sc.position;
				dst.normal = sc.normal;
				dst.uv = sc.uv;
				dst.colour = BODYWEAR_FALLBACK_SKIN;
				dst.gloss = BODYWEAR_SKIN_TRIM_GLOSS;
				dst.boneWeights = sc.boneWeights;
			}
		}

	public:
		bool HasNudeBodysuit() const override { return nudeBodysuit; }

		void SetExcludedNudeTriangles(const uint8* excluded, int32 count) override
		{
			if (excluded && count > 0)
			{
				excludedNudeTriangles.assign(excluded, excluded + count);
			}
			else
			{
				excludedNudeTriangles.clear();
			}
		}
		int32 NeckTrimCornerCount() const override { return (int32)neckTrimCorners.size(); }

		void WriteNeckTrimSkinnedCorners(OUT CoveredBodyCorner* corners, int32 capacity) const override
		{
			WriteSurfaceCorners(neckTrimCorners, 0.0f, corners, capacity);
		}

		void WritePosedNeckTrimCorners(IApparelDrawSink& sink) const override
		{
			if (!isBuilt) return;
			GarmentMaterial m;
			m.colour = BODYWEAR_FALLBACK_SKIN;
			m.gloss = BODYWEAR_SKIN_TRIM_GLOSS;
			m.keepsTextures = true;
			for (size_t i = 0; i + 2 < posedNeckTrimPositions.size(); i += 3)
			{
				GarmentDrawCorner c[3];
				for (size_t k = 0; k < 3; k++)
				{
					c[k].position = posedNeckTrimPositions[i + k];
					c[k].normal = posedNeckTrimNormals[i + k];
					c[k].uv = posedNeckTrimUVs[i + k];
					c[k].material = m;
				}
				sink.AddTriangle(c[0], c[1], c[2]);
			}
		}

		int32 AppendageFabricCornerCount(int32 appendageIndex) const override
		{
			if (appendageIndex < 0 || (size_t)appendageIndex >= appendageBodysuits.size()) return 0;
			return (int32)appendageBodysuits[(size_t)appendageIndex].fabric.size();
		}

		void WriteAppendageFabricSkinnedCorners(int32 appendageIndex, const BodywearSettings& settings, bool sheerShader, bool overTights, OUT CoveredBodyCorner* corners, int32 capacity) const override
		{
			if (appendageIndex < 0 || (size_t)appendageIndex >= appendageBodysuits.size()) return;
			const auto& ap = appendageBodysuits[(size_t)appendageIndex];
			int32 n = (int32)ap.fabric.size();
			int32 total = AppendageSkinnedFabricCornerCount(appendageIndex, settings);
			if (n == 0) return;
			if (!corners || capacity < total)
			{
				Throw(0, "IBodywearGeometry::WriteAppendageFabricSkinnedCorners: need capacity %d, got %d", total, capacity);
			}
			GarmentMaterial baseMat = BodywearMaterial(settings);
			float thickness = MeshBodysuitThickness(meshBodysuitActive, settings);
			float offset = (overTights ? BODYWEAR_OVER_TIGHTS_CLEARANCE : BODYWEAR_OVER_NUDE_CLEARANCE) + thickness;
			for (int32 i = 0; i < n; i++)
			{
				const auto& sc = ap.fabric[(size_t)i];
				size_t triIdx = (size_t)(i / 3);
				bool isRim = triIdx < ap.fabricIsRim.size() && ap.fabricIsRim[triIdx] != 0;
				EBodywearFabricZone zone = triIdx < ap.fabricZone.size() ? (EBodywearFabricZone)ap.fabricZone[triIdx] : EBodywearFabricZone::Base;
				RGBAb rgb = baseMat.colour;
				float sheer = 0.0f;
				ResolveZoneAppearance(zone, settings, baseMat, OUT rgb, OUT sheer);
				if (isRim)
				{
					rgb = BlendRgb(RGBAb(0, 0, 0, 0), rgb, BODYWEAR_RIM_AO_SCALE);
				}
				auto& dst = corners[i];
				dst.position = OffsetPosition(sc.position, sc.pushNormal, zone == EBodywearFabricZone::MeshBodysuit ? thickness : offset);
				dst.normal = sc.normal;
				dst.uv = sc.uv;
				dst.colour = PackSheerColour(rgb, sheer, sheerShader);
				dst.gloss = FabricGloss(zone, settings, baseMat);
				dst.boneWeights = sc.boneWeights;
			}
			int32 outIdx = n;
			for (size_t r = 0; r < ap.rims.size(); r++)
			{
				const BodysuitRim& rim = ap.rims[r];
				if (!RimDrawn(rim, thickness)) continue;
				StoredCorner rc[6];
				RimCorners(rim, thickness, offset, OUT rc);
				EBodywearFabricZone zone = rim.leotard ? EBodywearFabricZone::Base : EBodywearFabricZone::MeshBodysuit;
				RGBAb rgb = baseMat.colour;
				float sheer = 0.0f;
				ResolveZoneAppearance(zone, settings, baseMat, OUT rgb, OUT sheer);
				RGBAb col = PackSheerColour(rgb, sheer, sheerShader);
				float gloss = FabricGloss(zone, settings, baseMat);
				for (int k = 0; k < 6; k++)
				{
					auto& dst = corners[outIdx++];
					dst.position = rc[k].position;
					dst.normal = rc[k].normal;
					dst.uv = rc[k].uv;
					dst.colour = col;
					dst.gloss = gloss;
					dst.boneWeights = rc[k].boneWeights;
				}
			}
		}

		int32 AppendageBodysuitCornerCount(int32 appendageIndex) const override
		{
			if (appendageIndex < 0 || (size_t)appendageIndex >= appendageBodysuits.size()) return 0;
			return (int32)appendageBodysuits[(size_t)appendageIndex].nude.size();
		}

		void WriteAppendageBodysuitSkinnedCorners(int32 appendageIndex, OUT CoveredBodyCorner* corners, int32 capacity) const override
		{
			if (appendageIndex < 0 || (size_t)appendageIndex >= appendageBodysuits.size()) return;
			WriteSurfaceCorners(appendageBodysuits[(size_t)appendageIndex].nude, BODYWEAR_NUDE_CLEARANCE, corners, capacity);
		}

		const uint8* CoveredAppendageTriangles(int32 appendageIndex, OUT int32& count) const override
		{
			count = 0;
			if (appendageIndex < 0 || (size_t)appendageIndex >= appendageBodysuits.size()) return nullptr;
			const auto& covered = appendageBodysuits[(size_t)appendageIndex].covered;
			count = (int32)covered.size();
			return count > 0 ? covered.data() : nullptr;
		}

		int32 AppendageNeckTrimCornerCount(int32 appendageIndex) const override
		{
			if (appendageIndex < 0 || (size_t)appendageIndex >= appendageBodysuits.size()) return 0;
			return (int32)appendageBodysuits[(size_t)appendageIndex].neckTrim.size();
		}

		void WriteAppendageNeckTrimSkinnedCorners(int32 appendageIndex, OUT CoveredBodyCorner* corners, int32 capacity) const override
		{
			if (appendageIndex < 0 || (size_t)appendageIndex >= appendageBodysuits.size()) return;
			WriteSurfaceCorners(appendageBodysuits[(size_t)appendageIndex].neckTrim, 0.0f, corners, capacity);
		}

		void GetAttachmentSurface(const BodywearSettings& settings, bool overTights, std::vector<AttachmentTriangle>& triangles) const override
		{
			triangles.clear();
			if (!isBuilt) return;
			float thickness = MeshBodysuitThickness(meshBodysuitActive, settings);
			float deltaExtrusion = (settings.style == EBodywearStyle::Leotard || settings.style == EBodywearStyle::VCutBriefs) ? clamp(settings.extrusionMm, 0.0f, 3.0f) * 0.001f - builtExtrusionMeters : 0.0f;
			auto add = [&](const std::vector<StoredCorner>& src, size_t t, EBodywearFabricZone zone, float offset, const std::vector<int32>& palette, int32 appendage)
			{
				bool under = zone == EBodywearFabricZone::MeshBodysuit;
				AttachmentTriangle tr;
				tr.kind = under ? (uint8)1 : (uint8)0;
				tr.appendage = appendage;
				for (int32 k = 0; k < 3; k++)
				{
					const StoredCorner& sc = src[3 * t + (size_t)k];
					AttachmentCorner& dst = tr.corner[k];
					float o = under ? thickness : offset + deltaExtrusion;
					dst.position = sc.position + sc.pushNormal * o;
					dst.normal = sc.normal;
					for (int32 b = 0; b < 4; b++)
					{
						int32 pi = (int32)sc.boneWeights.index[b];
						uint16 w = sc.boneWeights.weight[b];
						if (w == 0) continue;
						if (pi < 0 || (size_t)pi >= palette.size()) Throw(0, "IBodywearGeometry::GetAttachmentSurface: a garment corner uses a bone outside its palette");
						dst.bone[b] = palette[(size_t)pi];
						dst.weight[b] = (float)w * (1.0f / 65535.0f);
					}
				}
				triangles.push_back(tr);
			};
			float offset = (overTights ? BODYWEAR_OVER_TIGHTS_CLEARANCE : (nudeBodysuit ? BODYWEAR_OVER_NUDE_CLEARANCE : 0.0f)) + thickness;
			for (size_t t = 0; t < triMeta.size() && 3 * t + 2 < fabricCorners.size(); t++)
			{
				if (triMeta[t].isRim) continue;
				add(fabricCorners, t, triMeta[t].zone, offset, paletteBones, -1);
			}
			for (size_t ai = 0; ai < appendageBodysuits.size(); ai++)
			{
				const auto& ap = appendageBodysuits[ai];
				float apOffset = (overTights ? BODYWEAR_OVER_TIGHTS_CLEARANCE : BODYWEAR_OVER_NUDE_CLEARANCE) + thickness;
				for (size_t t = 0; t < ap.fabric.size() / 3; t++)
				{
					if (t < ap.fabricIsRim.size() && ap.fabricIsRim[t]) continue;
					EBodywearFabricZone zone = t < ap.fabricZone.size() ? (EBodywearFabricZone)ap.fabricZone[t] : EBodywearFabricZone::Base;
					add(ap.fabric, t, zone, apOffset, ap.attachmentPalette, (int32)ai);
				}
			}
		}

		void GetHalterClosure(OUT Vec3& collarAxis, OUT float& collarTop, OUT float& keyholeTop, OUT float& neckBase) const override
		{
			collarAxis = attachmentCollarAxis;
			collarTop = attachmentCollarTop;
			keyholeTop = attachmentKeyholeTop;
			neckBase = attachmentNeckBase;
		}

		uint64 AttachmentRevision() const override { return attachmentRevision; }

		float TopHeight() const override { return topHeight; }

		void SetPaintedTriangles(const TriangleColourOverride* overrides, int32 count) override
		{
			paintedTriangles.clear();
			if (!overrides || count <= 0) return;
			for (int32 i = 0; i < count; i++)
			{
				if (overrides[i].triangleIndex >= 0)
				{
					paintedTriangles[overrides[i].triangleIndex] = overrides[i].colour;
				}
			}
		}

		int32 CollectPaintFillTriangles(int32 seedTriangle, EShoePaintFillMode fillMode, OUT int32* outTriangles, int32 maxOut) const override
		{
			int32 nTris = (int32)triMeta.size();
			if (!isBuilt || seedTriangle < 0 || seedTriangle >= nTris || !outTriangles || maxOut <= 0) return 0;

			if (fillMode == EShoePaintFillMode::Triangle)
			{
				outTriangles[0] = seedTriangle;
				return 1;
			}

			const TriMeta& seed = triMeta[(size_t)seedTriangle];

			if (fillMode == EShoePaintFillMode::Quad)
			{
				outTriangles[0] = seedTriangle;
				if (maxOut < 2 || seed.bodyVert[0] < 0) return 1;

				float bestLenSq = -1.0f;
				uint64 diagKey = 0;
				for (int e = 0; e < 3; e++)
				{
					int32 va = seed.bodyVert[e];
					int32 vb = seed.bodyVert[(e + 1) % 3];
					Vec3 d = fabricCorners[(size_t)(3 * seedTriangle + ((e + 1) % 3))].position - fabricCorners[(size_t)(3 * seedTriangle + e)].position;
					float lsq = Dot(d, d);
					if (lsq > bestLenSq)
					{
						bestLenSq = lsq;
						diagKey = MakeUndirectedEdgeKey(va, vb);
					}
				}

				for (int32 t = 0; t < nTris; t++)
				{
					if (t == seedTriangle) continue;
					const TriMeta& cand = triMeta[(size_t)t];
					if (cand.layer != seed.layer || cand.bodyVert[0] < 0) continue;
					if (Dot(cand.bindNormal, seed.bindNormal) < 0.65f) continue;
					for (int e = 0; e < 3; e++)
					{
						if (MakeUndirectedEdgeKey(cand.bodyVert[e], cand.bodyVert[(e + 1) % 3]) == diagKey)
						{
							outTriangles[1] = t;
							return 2;
						}
					}
				}
				return 1;
			}

			int32 written = 0;
			if (fillMode == EShoePaintFillMode::Ring)
			{
				for (int32 t = 0; t < nTris && written < maxOut; t++)
				{
					const TriMeta& cand = triMeta[(size_t)t];
					if (fabsf(cand.bindHeight - seed.bindHeight) <= BODYWEAR_RING_HALF_BAND)
					{
						outTriangles[written++] = t;
					}
				}
				return written;
			}

			if (fillMode == EShoePaintFillMode::Column)
			{
				for (int32 t = 0; t < nTris && written < maxOut; t++)
				{
					const TriMeta& cand = triMeta[(size_t)t];
					float cosA = cand.radialDir.x * seed.radialDir.x + cand.radialDir.y * seed.radialDir.y;
					if (cosA >= BODYWEAR_COL_COS_LIMIT)
					{
						outTriangles[written++] = t;
					}
				}
				return written;
			}

			outTriangles[0] = seedTriangle;
			return 1;
		}

		void Free() override { delete this; }
	};

	IBodywearGeometry* CreateBodywearGeometry()
	{
		return new BodywearGeometry();
	}
}
