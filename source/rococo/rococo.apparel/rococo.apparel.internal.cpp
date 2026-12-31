// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#include "rococo.apparel.internal.h"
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
