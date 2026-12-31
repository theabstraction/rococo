// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#include "rococo.apparel.internal.h"
#include <algorithm>
#include <float.h>
#include <queue>
#include <unordered_map>
#include <rococo.apparel.profile.h>

namespace Rococo::Apparel
{
	namespace
	{
		constexpr int32 MAX_COLLIDER_TRIANGLES = 20000; // The finest LOD of a sub model with at most this many triangles is the one taken as a collider
	}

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

	int32 FindBoneByName(ArrayInternal<Dolls::Geometry::Bone> bones, cstr name)
	{
		if (!name || !*name) return -1;
		for (size_t i = 0; i < bones.nElements; i++)
		{
			cstr boneName = bones.data[i].boneName;
			if (boneName && Strings::EqI(boneName, name)) return (int32)i;
		}
		return -1;
	}

	Tailor::GarmentSkinWeights ExtractVertexWeights(
		const Dolls::Geometry::Vertex& v,
		const int32* appendageToBodyMap,
		int32 appendageBoneCount,
		ArrayInternal<Dolls::Geometry::Bone> appendageBones)
	{
		Dolls::Geometry::Influence mapped[Dolls::Geometry::Vertex::MAX_INFLUENCES];
		int32 mappedCount = 0;
		for (int32 k = 0; k < Dolls::Geometry::Vertex::MAX_INFLUENCES; k++)
		{
			auto inf = v.influences[k];
			if (inf.weight <= 0) continue;
			int32 boneId = inf.boneId;
			if (appendageToBodyMap != nullptr)
			{
				int32 resolved = -1;
				int32 cursor = boneId;
				int32 guard = 0;
				while (cursor >= 0 && cursor < appendageBoneCount && guard < 64)
				{
					if (appendageToBodyMap[cursor] >= 0)
					{
						resolved = appendageToBodyMap[cursor];
						break;
					}
					if ((size_t)cursor >= appendageBones.nElements) break;
					int32 parent = appendageBones.data[cursor].parentBoneId;
					if (parent == cursor) break;
					cursor = parent;
					guard++;
				}
				boneId = resolved >= 0 ? resolved : 0;
			}
			mapped[mappedCount].boneId = boneId;
			mapped[mappedCount].weight = inf.weight;
			mappedCount++;
		}

		auto sw4 = Dolls::Skinning::SelectTopInfluences(mapped, mappedCount);
		Tailor::GarmentSkinWeights out;
		float sum = 0.0f;
		for (int32 k = 0; k < 4; k++)
		{
			out.bone[k] = sw4.bone[k];
			out.weight[k] = (float)sw4.weight[k] / 65535.0f;
			sum += out.weight[k];
		}
		if (sum > 0.0f)
		{
			float inv = 1.0f / sum;
			for (int32 k = 0; k < 4; k++) out.weight[k] *= inv;
		}
		else
		{
			out = Tailor::GarmentSkinWeights();
		}
		return out;
	}

	void AppendSkinnedCollider(
		const Dolls::Geometry::ISubModel& subModel,
		const int32* appendageToBodyMap,
		int32 appendageBoneCount,
		std::vector<Vec3>& outVertices,
		std::vector<Tailor::GarmentSkinWeights>& outWeights,
		std::vector<Maths::Triangulation::IndexTriangle>& outTriangles)
	{
		int32 lodCount = subModel.GetLODCount();
		if (lodCount <= 0) return;

		auto countLodTris = [](const Dolls::Geometry::ILod& lod)
		{
			size_t total = 0;
			for (int32 i = 0; i < lod.GetSectionCount(); i++) total += lod.GetSection(i).GetTriangleArray().nElements;
			return total;
		};

		int32 chosen = lodCount - 1;
		for (int32 l = 0; l < lodCount; l++)
		{
			if (countLodTris(subModel.Lod(l)) <= (size_t)MAX_COLLIDER_TRIANGLES)
			{
				chosen = l;
				break;
			}
		}

		auto& lod = subModel.Lod(chosen);
		auto vertices = lod.GetVertexArray();
		auto appendageBones = subModel.GetBoneArray();
		int32 firstVertex = (int32)outVertices.size();
		outVertices.reserve(outVertices.size() + vertices.nElements);
		outWeights.reserve(outWeights.size() + vertices.nElements);
		for (size_t i = 0; i < vertices.nElements; i++)
		{
			outVertices.push_back(vertices.data[i].position);
			outWeights.push_back(ExtractVertexWeights(vertices.data[i], appendageToBodyMap, appendageBoneCount, appendageBones));
		}

		outTriangles.reserve(outTriangles.size() + countLodTris(lod));
		for (int32 s = 0; s < lod.GetSectionCount(); s++)
		{
			auto sectionTris = lod.GetSection(s).GetTriangleArray();
			for (size_t t = 0; t < sectionTris.nElements; t++)
			{
				auto& tri = sectionTris.data[t];
				Maths::Triangulation::IndexTriangle it;
				it.a = firstVertex + tri.A;
				it.b = firstVertex + tri.B;
				it.c = firstVertex + tri.C;
				outTriangles.push_back(it);
			}
		}
	}
}

namespace Rococo::Apparel
{
	// ---- Clothing profiler: fixed slots of CPU time, for the Profiling section of the Animatrix apparel panel ----

	struct ApparelProfileSlotState
	{
		Time::ticks frameTicks = 0;   // Summed over this frame, over every doll dresser
		int32 frameCalls = 0;
		int32 frameCount = 0;
		float smoothedMs = 0;        // Exponential average of the frame sums, for the per-frame slots
		Time::ticks runTicks = 0;     // Generation slots: summed over the generation run under way
		int32 runCalls = 0;
		int32 runCount = 0;
		float lastMs = 0;            // The last run (generation slots) or the last frame in which the slot ran (per-frame slots)
		int32 lastCalls = 0;
		int32 lastCount = 0;
		bool hasLast = false;
		int32 epoch = 0;             // The generation run that last wrote this slot
	};

	ApparelProfileSlotState apparelProfileSlots[(int32)EApparelProfileSlot::Count];
	float apparelProfileSolveMs = 0;
	Time::ticks apparelProfileLastFrameEnd = 0;
	bool apparelProfileHasFrame = false;
	int32 apparelGenerationRunDepth = 0;
	constexpr float APPAREL_PROFILE_TIME_CONSTANT = 0.25f; // Seconds, as the solve/frame overlay

	int32 apparelGenerationEpoch = 1;       // Changes when a new generation run, or a new outermost generation scope outside a run, starts
	int32 apparelGenerationScopeDepth = 0;  // Generation scopes under way outside a run

	bool IsApparelGenerationSlot(int32 i)
	{
		if (i >= (int32)EApparelProfileSlot::GenFirst) return true;
		// The dresser's own generation slots, which sit among its per-frame slots
		switch ((EApparelProfileSlot)i)
		{
		case EApparelProfileSlot::ShirtGenerate:
		case EApparelProfileSlot::ShirtBuildShape:
		case EApparelProfileSlot::ShirtBuildMesh:
		case EApparelProfileSlot::LiveShirtGenerate:
		case EApparelProfileSlot::LiveShirtBuildShape:
		case EApparelProfileSlot::LiveShirtBuildMesh:
		case EApparelProfileSlot::TrousersGenerate:
		case EApparelProfileSlot::TrousersBuildShape:
		case EApparelProfileSlot::TrousersBuildMesh:
		case EApparelProfileSlot::FootwearGenerate:
		case EApparelProfileSlot::FootwearBuildShape:
		case EApparelProfileSlot::FootwearBuildMesh:
		case EApparelProfileSlot::TightsGenerate:
		case EApparelProfileSlot::TightsBuildShape:
		case EApparelProfileSlot::TightsBuildMesh:
		case EApparelProfileSlot::BodywearGenerate:
		case EApparelProfileSlot::BodywearBuildShape:
		case EApparelProfileSlot::BodywearBuildMesh:
			return true;
		default:
			return false;
		}
	}

	// A generation slot keeps its last run in lastMs/lastCalls/lastCount, written as the time is recorded, so nothing that happens later,
	// such as the next frame or a run that ends without committing, can lose it. The first record of a slot in a new run starts it again
	void StartApparelGenerationSlotIfNew(ApparelProfileSlotState& s)
	{
		if (s.epoch == apparelGenerationEpoch) return;
		s.epoch = apparelGenerationEpoch;
		s.lastMs = 0;
		s.lastCalls = 0;
		s.lastCount = 0;
		s.hasLast = true;
	}

	void BeginApparelGenerationRun()
	{
		if (apparelGenerationRunDepth == 0) apparelGenerationEpoch++;
		apparelGenerationRunDepth++;
	}

	void EndApparelGenerationRun()
	{
		if (apparelGenerationRunDepth > 0) apparelGenerationRunDepth--;
	}

	void AddApparelProfileTime(EApparelProfileSlot slot, Time::ticks elapsed)
	{
		int32 i = (int32)slot;
		if (i < 0 || i >= (int32)EApparelProfileSlot::Count) return;
		ApparelProfileSlotState& s = apparelProfileSlots[i];
		if (IsApparelGenerationSlot(i))
		{
			StartApparelGenerationSlotIfNew(s);
			s.lastMs += (float)Time::ToMilliseconds(elapsed);
			s.lastCalls++;
			return;
		}
		s.frameTicks += elapsed;
		s.frameCalls++;
	}

	void BeginApparelProfileScope(EApparelProfileSlot slot)
	{
		int32 i = (int32)slot;
		if (i < 0 || i >= (int32)EApparelProfileSlot::Count) return;
		if (!IsApparelGenerationSlot(i)) return;
		if (apparelGenerationRunDepth == 0 && apparelGenerationScopeDepth == 0) apparelGenerationEpoch++;
		apparelGenerationScopeDepth++;
	}

	void EndApparelProfileScope(EApparelProfileSlot slot)
	{
		int32 i = (int32)slot;
		if (i < 0 || i >= (int32)EApparelProfileSlot::Count) return;
		if (!IsApparelGenerationSlot(i)) return;
		if (apparelGenerationScopeDepth > 0) apparelGenerationScopeDepth--;
	}

	void AddApparelProfileCount(EApparelProfileSlot slot, int32 count)
	{
		int32 i = (int32)slot;
		if (i < 0 || i >= (int32)EApparelProfileSlot::Count) return;
		ApparelProfileSlotState& s = apparelProfileSlots[i];
		if (IsApparelGenerationSlot(i))
		{
			StartApparelGenerationSlotIfNew(s);
			s.lastCount += count;
			return;
		}
		s.frameCount += count;
	}

	void BeginApparelProfileFrame()
	{
		for (int32 i = 0; i < (int32)EApparelProfileSlot::Count; i++)
		{
			apparelProfileSlots[i].frameTicks = 0;
			apparelProfileSlots[i].frameCalls = 0;
			apparelProfileSlots[i].frameCount = 0;
		}
	}

	void EndApparelProfileFrame(Time::ticks solveTicks)
	{
		Time::ticks now = Time::TickCount();
		float dt = apparelProfileHasFrame ? (float)(0.001 * Time::ToMilliseconds(now - apparelProfileLastFrameEnd)) : 0.0f;
		apparelProfileLastFrameEnd = now;
		bool isFirst = !apparelProfileHasFrame;
		apparelProfileHasFrame = true;
		apparelProfileSolveMs = Maths::Smoothing::GetExponentialAverage(apparelProfileSolveMs, (float)Time::ToMilliseconds(solveTicks), dt, APPAREL_PROFILE_TIME_CONSTANT, isFirst);
		for (int32 i = 0; i < (int32)EApparelProfileSlot::Count; i++)
		{
			ApparelProfileSlotState& s = apparelProfileSlots[i];
			float ms = (float)Time::ToMilliseconds(s.frameTicks);
			s.smoothedMs = Maths::Smoothing::GetExponentialAverage(s.smoothedMs, ms, dt, APPAREL_PROFILE_TIME_CONSTANT, isFirst);
			if (!IsApparelGenerationSlot(i) && s.frameCalls > 0)
			{
				s.lastMs = ms;
				s.lastCalls = s.frameCalls;
				s.lastCount = s.frameCount;
				s.hasLast = true;
			}
		}
	}

	void GetApparelProfile(OUT ApparelProfileSnapshot& snapshot)
	{
		snapshot.solveMs = apparelProfileSolveMs;
		for (int32 i = 0; i < (int32)EApparelProfileSlot::Count; i++)
		{
			const ApparelProfileSlotState& s = apparelProfileSlots[i];
			snapshot.slotMs[i] = s.smoothedMs;
			snapshot.lastMs[i] = s.hasLast ? s.lastMs : 0.0f;
			snapshot.lastCalls[i] = s.hasLast ? s.lastCalls : 0;
			snapshot.lastCount[i] = s.hasLast ? s.lastCount : 0;
		}
	}
}

namespace Rococo::Apparel
{
	static uint64 MakeUndirectedBoningEdgeKey(int32 a, int32 b)
	{
		if (a > b) std::swap(a, b);
		return ((uint64)(uint32)a << 32) | (uint64)(uint32)b;
	}

	void CollectShirtBoningEdges(
		EShirtBoning pattern,
		int32 particleCount,
		const Tailor::ShirtSeamEdge* seamEdges,
		int32 seamEdgeCount,
		const int32* baseCorners,
		const Vec2* baseUVs,
		const uint8* baseTriKind,
		const int32* trianglePanels,
		int32 baseTriCount,
		float uvMetres,
		std::vector<int32>& outEdgePairs)
	{
		outEdgePairs.clear();
		if (pattern == EShirtBoning::None || particleCount <= 0 || baseTriCount <= 0 || !baseCorners)
		{
			return;
		}

		std::vector<uint64> keys;
		auto addEdge = [&](int32 a, int32 b)
		{
			if (a == b || a < 0 || b < 0 || a >= particleCount || b >= particleCount) return;
			keys.push_back(MakeUndirectedBoningEdgeKey(a, b));
		};

		// 1. Garment seams (including true princess-line panel seams when pattern == Princess)
		if (seamEdges && seamEdgeCount > 0)
		{
			for (int32 i = 0; i < seamEdgeCount; i++)
			{
				const auto& se = seamEdges[i];
				if (pattern == EShirtBoning::Seams)
				{
					if (se.kind == Tailor::EShirtSeamKind::Side || se.kind == Tailor::EShirtSeamKind::Shoulder || se.kind == Tailor::EShirtSeamKind::Armhole)
					{
						addEdge(se.a, se.b);
					}
				}
				else if (pattern == EShirtBoning::Princess)
				{
					if (se.kind == Tailor::EShirtSeamKind::Side || se.kind == Tailor::EShirtSeamKind::Princess)
					{
						addEdge(se.a, se.b);
					}
				}
				else
				{
					if (se.kind == Tailor::EShirtSeamKind::Side)
					{
						addEdge(se.a, se.b);
					}
				}
			}
		}

		// 2. Interior bodice mesh lines (Horizontal, Chevron, Diamond follow straight equilateral-lattice edges)
		if (pattern != EShirtBoning::Seams && pattern != EShirtBoning::Princess && baseUVs && baseTriKind && trianglePanels)
		{
			struct PanelEdgeInfo
			{
				int32 a = 0;
				int32 b = 0;
				Vec2 pa{ 0, 0 };
				Vec2 pb{ 0, 0 };
				float len = 0.0f;
			};

			const int32 bodicePanels[2] = { (int32)Tailor::EShirtPanel::Front, (int32)Tailor::EShirtPanel::Back };
			for (int32 bpIdx = 0; bpIdx < 2; bpIdx++)
			{
				int32 panelId = bodicePanels[bpIdx];
				std::unordered_map<uint64, PanelEdgeInfo> edgeMap;
				std::unordered_map<uint64, int32> edgeCount;
				float minX = 1.0e9f, maxX = -1.0e9f, minY = 1.0e9f, maxY = -1.0e9f;
				bool hasVerts = false;

				for (int32 t = 0; t < baseTriCount; t++)
				{
					if (baseTriKind[t] != 0 || trianglePanels[t] != panelId) continue;
					for (int32 c = 0; c < 3; c++)
					{
						int32 ia = baseCorners[3 * t + c];
						int32 ib = baseCorners[3 * t + ((c + 1) % 3)];
						Vec2 pa = baseUVs[3 * t + c] * uvMetres;
						Vec2 pb = baseUVs[3 * t + ((c + 1) % 3)] * uvMetres;
						minX = min(minX, pa.x); maxX = max(maxX, pa.x);
						minY = min(minY, pa.y); maxY = max(maxY, pa.y);
						hasVerts = true;
						uint64 key = MakeUndirectedBoningEdgeKey(ia, ib);
						edgeCount[key]++;
						if (edgeMap.find(key) == edgeMap.end())
						{
							PanelEdgeInfo info;
							info.a = ia; info.b = ib;
							info.pa = pa; info.pb = pb;
							info.len = Length(pb - pa);
							edgeMap.emplace(key, info);
						}
					}
				}
				if (!hasVerts || edgeMap.empty()) continue;

				std::vector<float> interiorLens;
				interiorLens.reserve(edgeMap.size());
				for (const auto& kv : edgeMap)
				{
					if (edgeCount[kv.first] >= 2 && kv.second.len > 1.0e-4f)
					{
						interiorLens.push_back(kv.second.len);
					}
				}
				float spacing = 0.025f;
				if (!interiorLens.empty())
				{
					size_t mid = interiorLens.size() / 2;
					std::nth_element(interiorLens.begin(), interiorLens.begin() + (ptrdiff_t)mid, interiorLens.end());
					spacing = clamp(interiorLens[mid], 0.008f, 0.10f);
				}
				float rowStep = spacing * 0.8660254f;
				float centreX = 0.5f * (minX + maxX);
				constexpr float INV_SQRT3 = 0.57735027f;

				float yRef = maxY;
				bool foundHoriz = false;
				for (const auto& kv : edgeMap)
				{
					if (edgeCount[kv.first] < 2) continue;
					const auto& e = kv.second;
					if (fabsf(e.pb.y - e.pa.y) < 0.25f * rowStep)
					{
						float my = 0.5f * (e.pa.y + e.pb.y);
						if (my < yRef) { yRef = my; foundHoriz = true; }
					}
				}
				if (!foundHoriz) yRef = minY;

				constexpr int32 LINE_STRIDE = 3;
				for (const auto& kv : edgeMap)
				{
					if (edgeCount[kv.first] < 2) continue;
					const auto& e = kv.second;
					float dx = e.pb.x - e.pa.x;
					float dy = e.pb.y - e.pa.y;
					float absDy = fabsf(dy);
					float midX = 0.5f * (e.pa.x + e.pb.x);
					float midY = 0.5f * (e.pa.y + e.pb.y);

					if (pattern == EShirtBoning::Horizontal)
					{
						if (absDy < 0.25f * rowStep)
						{
							int32 rowIdx = (int32)lroundf((midY - yRef) / rowStep);
							if (rowIdx % LINE_STRIDE == 0) addEdge(e.a, e.b);
						}
					}
					else if (pattern == EShirtBoning::Diamond)
					{
						if (absDy > 0.5f * rowStep)
						{
							if (dx * dy > 0.0f)
							{
								float dPlus = (midX - centreX) - (midY - yRef) * INV_SQRT3;
								int32 li = (int32)lroundf(dPlus / spacing);
								if (li % LINE_STRIDE == 0) addEdge(e.a, e.b);
							}
							else
							{
								float dMinus = (midX - centreX) + (midY - yRef) * INV_SQRT3;
								int32 li = (int32)lroundf(dMinus / spacing);
								if (li % LINE_STRIDE == 0) addEdge(e.a, e.b);
							}
						}
					}
					else if (pattern == EShirtBoning::Chevron)
					{
						if (absDy > 0.5f * rowStep)
						{
							if (midX >= centreX - 0.1f * spacing && dx * dy > 0.0f)
							{
								float dPlus = (midX - centreX) - (midY - yRef) * INV_SQRT3;
								int32 li = (int32)lroundf(dPlus / spacing);
								if (li % LINE_STRIDE == 0) addEdge(e.a, e.b);
							}
							else if (midX <= centreX + 0.1f * spacing && dx * dy < 0.0f)
							{
								float dMinus = (midX - centreX) + (midY - yRef) * INV_SQRT3;
								int32 li = (int32)lroundf(dMinus / spacing);
								if (li % LINE_STRIDE == 0) addEdge(e.a, e.b);
							}
						}
					}
				}
			}
		}

		std::sort(keys.begin(), keys.end());
		keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
		outEdgePairs.reserve(2 * keys.size());
		for (uint64 ek : keys)
		{
			outEdgePairs.push_back((int32)(uint32)(ek >> 32));
			outEdgePairs.push_back((int32)(uint32)(ek & 0xFFFFFFFFull));
		}
	}

	void ComputeBoningSeamDistances(
		const Vec3* positions,
		int32 particleCount,
		const int32* baseCorners,
		int32 baseTriCount,
		const int32* seamEdgePairs,
		int32 seamEdgeCount,
		float maxDist,
		std::vector<float>& outDistances)
	{
		outDistances.assign((size_t)max(particleCount, 0), FLT_MAX);
		if (!positions || particleCount <= 0 || !baseCorners || baseTriCount <= 0 || !seamEdgePairs || seamEdgeCount <= 0 || !(maxDist > 0.0f))
		{
			return;
		}

		// Build unique edge adjacency from base triangles
		std::vector<uint64> edgeKeys;
		edgeKeys.reserve((size_t)baseTriCount * 3);
		for (int32 t = 0; t < baseTriCount; t++)
		{
			int32 c0 = baseCorners[3 * t + 0];
			int32 c1 = baseCorners[3 * t + 1];
			int32 c2 = baseCorners[3 * t + 2];
			if (c0 >= 0 && c1 >= 0 && c0 < particleCount && c1 < particleCount && c0 != c1) edgeKeys.push_back(MakeUndirectedBoningEdgeKey(c0, c1));
			if (c1 >= 0 && c2 >= 0 && c1 < particleCount && c2 < particleCount && c1 != c2) edgeKeys.push_back(MakeUndirectedBoningEdgeKey(c1, c2));
			if (c2 >= 0 && c0 >= 0 && c2 < particleCount && c0 < particleCount && c2 != c0) edgeKeys.push_back(MakeUndirectedBoningEdgeKey(c2, c0));
		}
		std::sort(edgeKeys.begin(), edgeKeys.end());
		edgeKeys.erase(std::unique(edgeKeys.begin(), edgeKeys.end()), edgeKeys.end());

		std::vector<int32> adjOff((size_t)particleCount + 1, 0);
		for (uint64 ek : edgeKeys)
		{
			int32 a = (int32)(uint32)(ek >> 32);
			int32 b = (int32)(uint32)(ek & 0xFFFFFFFFull);
			adjOff[(size_t)a + 1]++;
			adjOff[(size_t)b + 1]++;
		}
		for (int32 i = 0; i < particleCount; i++) adjOff[(size_t)i + 1] += adjOff[(size_t)i];

		struct AdjEdge { int32 to; float len; };
		std::vector<AdjEdge> adj((size_t)adjOff[(size_t)particleCount]);
		std::vector<int32> cursor(adjOff.begin(), adjOff.begin() + particleCount);
		for (uint64 ek : edgeKeys)
		{
			int32 a = (int32)(uint32)(ek >> 32);
			int32 b = (int32)(uint32)(ek & 0xFFFFFFFFull);
			float len = Length(positions[b] - positions[a]);
			adj[(size_t)cursor[(size_t)a]++] = AdjEdge{ b, len };
			adj[(size_t)cursor[(size_t)b]++] = AdjEdge{ a, len };
		}

		using DistNode = std::pair<float, int32>;
		std::priority_queue<DistNode, std::vector<DistNode>, std::greater<DistNode>> pq;
		float* distData = outDistances.data();
		for (int32 e = 0; e < seamEdgeCount; e++)
		{
			int32 ea = seamEdgePairs[2 * e + 0];
			int32 eb = seamEdgePairs[2 * e + 1];
			if (ea >= 0 && ea < particleCount && distData[ea] > 0.0f) { distData[ea] = 0.0f; pq.push(DistNode{ 0.0f, ea }); }
			if (eb >= 0 && eb < particleCount && distData[eb] > 0.0f) { distData[eb] = 0.0f; pq.push(DistNode{ 0.0f, eb }); }
		}

		const AdjEdge* adjData = adj.data();
		const int32* offData = adjOff.data();
		while (!pq.empty())
		{
			DistNode top = pq.top();
			pq.pop();
			float d = top.first;
			int32 u = top.second;
			if (d > distData[u] || d >= maxDist) continue;
			int32 start = offData[u];
			int32 end = offData[u + 1];
			for (int32 ei = start; ei < end; ei++)
			{
				int32 v = adjData[ei].to;
				float nd = d + adjData[ei].len;
				if (nd < maxDist && nd < distData[v])
				{
					distData[v] = nd;
					pq.push(DistNode{ nd, v });
				}
			}
		}
	}
}
