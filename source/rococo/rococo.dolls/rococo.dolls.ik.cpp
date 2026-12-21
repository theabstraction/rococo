#include <rococo.dolls.ik.h>
#include <rococo.maths.h>
#include <rococo.strings.h>
#include <vector>
#include <math.h>
#include <string.h>

// Inverse kinematics of dolls, see rococo.dolls.ik.h for the conventions and where it sits in the pose pipeline

using namespace Rococo::Dolls::Geometry;
using namespace Rococo::Dolls::Skinning;
using namespace Rococo::Strings;

namespace Rococo::Dolls::IK
{
	using namespace Rococo::Maths;
	using namespace Rococo::Maths::Kinematics;
	using Rococo::Maths::Smoothing::GetEaseFraction;
	using Rococo::Maths::Smoothing::EaseTowards;

	namespace
	{
		constexpr float TINY = 1.0e-6f;
		const Vec3 MODEL_UP{ 0, 0, 1 };

		[[nodiscard]] Vec3 Horizontal(cr_vec3 v)
		{
			return Vec3{ v.x, v.y, 0 };
		}
	}

	YawPitch GetYawPitch(cr_vec3 direction, cr_vec3 forward)
	{
		Vec3 f;
		if (!TryNormalize(Horizontal(forward), OUT f, TINY))
		{
			f = Vec3{ 0, 1, 0 };
		}

		Vec3 left = Cross(MODEL_UP, f);

		float x = Dot(direction, f);
		float y = Dot(direction, left);
		float horizontal = sqrtf(x * x + y * y);

		YawPitch yp;
		yp.yaw = Degrees(Radians{ horizontal > TINY ? atan2f(y, x) : 0.0f });
		yp.pitch = Degrees(Radians{ atan2f(direction.z, horizontal) });
		return yp;
	}

	Vec3 DirectionFromYawPitch(YawPitch angles, cr_vec3 forward)
	{
		Vec3 f;
		if (!TryNormalize(Horizontal(forward), OUT f, TINY))
		{
			f = Vec3{ 0, 1, 0 };
		}

		Vec3 left = Cross(MODEL_UP, f);
		float yaw = Radians(Degrees{ angles.yaw });
		float pitch = Radians(Degrees{ angles.pitch });
		float cp = cosf(pitch);
		return f * (cosf(yaw) * cp) + left * (sinf(yaw) * cp) + MODEL_UP * sinf(pitch);
	}

	YawPitch ClampYawPitch(YawPitch angles, float yawLimit, float pitchUpLimit, float pitchDownLimit)
	{
		yawLimit = fabsf(yawLimit);
		pitchUpLimit = fabsf(pitchUpLimit);
		pitchDownLimit = fabsf(pitchDownLimit);
		return YawPitch{ ClampRange(angles.yaw, -yawLimit, yawLimit), ClampRange(angles.pitch, -pitchDownLimit, pitchUpLimit) };
	}

	namespace
	{
		struct StepBox
		{
			float x0, y0, x1, y1, height;
		};

		struct Ramp
		{
			Vec2 start;
			Vec2 axis;       // unit, start to end
			float length;
			float halfWidth;
			float startHeight;
			float endHeight;
			Vec3 normal;
		};

		struct StepFloor final : IStepFloorSupervisor
		{
			std::vector<StepBox> boxes;
			std::vector<Ramp> ramps;
			bool hasPlane = false;
			float planeHeight = 0;
			Vec3 planeNormal{ 0, 0, 1 };

			void Free() override
			{
				delete this;
			}

			void Clear() override
			{
				boxes.clear();
				ramps.clear();
				hasPlane = false;
			}

			void SetPlane(float baseHeight, cr_vec3 normal) override
			{
				Vec3 n;
				if (!isfinite(baseHeight) || !TryNormalize(normal, OUT n, TINY) || n.z < 0.1f)
				{
					Throw(0, "IStepFloor.SetPlane: the height has to be finite, and the normal (%g, %g, %g) has to point up", normal.x, normal.y, normal.z);
				}

				hasPlane = true;
				planeHeight = baseHeight;
				planeNormal = n;
			}

			void AddStep(float x0, float y0, float x1, float y1, float height) override
			{
				if (!isfinite(x0) || !isfinite(y0) || !isfinite(x1) || !isfinite(y1) || !isfinite(height) || x0 == x1 || y0 == y1)
				{
					Throw(0, "IStepFloor.AddStep: the box (%g, %g) to (%g, %g) at height %g has to be finite with an area", x0, y0, x1, y1, height);
				}

				boxes.push_back(StepBox{ x0 < x1 ? x0 : x1, y0 < y1 ? y0 : y1, x0 < x1 ? x1 : x0, y0 < y1 ? y1 : y0, height });
			}

			void AddRamp(cr_vec2 start, cr_vec2 end, float width, float startHeight, float endHeight) override
			{
				Vec2 d{ end.x - start.x, end.y - start.y };
				float length = sqrtf(d.x * d.x + d.y * d.y);
				bool isFinite = isfinite(start.x) && isfinite(start.y) && isfinite(end.x) && isfinite(end.y) && isfinite(width) && isfinite(startHeight) && isfinite(endHeight);
				if (!isFinite || !(length >= 0.01f) || !(width > 0) || fabsf(endHeight - startHeight) > 5.67f * length) // tan 80 degrees
				{
					Throw(0, "IStepFloor.AddRamp: the ramp (%g, %g) at %g to (%g, %g) at %g, %g wide, has to be finite, at least a centimetre long, with a width, and less steep than 80 degrees", start.x, start.y, startHeight, end.x, end.y, endHeight, width);
				}

				Ramp r;
				r.start = start;
				r.axis = Vec2{ d.x / length, d.y / length };
				r.length = length;
				r.halfWidth = 0.5f * width;
				r.startHeight = startHeight;
				r.endHeight = endHeight;
				float slope = (endHeight - startHeight) / length;
				Vec3 n{ -slope * r.axis.x, -slope * r.axis.y, 1.0f };
				r.normal = n * (1.0f / Length(n));
				ramps.push_back(r);
			}

			bool IsEmpty() const override
			{
				return boxes.empty() && ramps.empty() && !hasPlane;
			}

			bool TryGetFloor(cr_vec3 footWorldPos, Metres searchUp, Metres searchDown, OUT FloorHit& outHit) const override
			{
				float x = footWorldPos.x, y = footWorldPos.y;
				float zTop = footWorldPos.z + fabsf(searchUp.value);
				float zBottom = footWorldPos.z - fabsf(searchDown.value);
				bool found = false;

				if (hasPlane)
				{
					// n.(p - (0,0,h)) = 0, so z = h - (nx x + ny y) / nz
					float z = planeHeight - (planeNormal.x * x + planeNormal.y * y) / planeNormal.z;
					if (z <= zTop && z >= zBottom)
					{
						outHit.height = z;
						outHit.normal = planeNormal;
						found = true;
					}
				}

				for (auto& b : boxes)
				{
					if (x >= b.x0 && x <= b.x1 && y >= b.y0 && y <= b.y1 && b.height <= zTop && b.height >= zBottom && (!found || b.height > outHit.height))
					{
						outHit.height = b.height;
						outHit.normal = Vec3{ 0, 0, 1 };
						found = true;
					}
				}

				for (auto& r : ramps)
				{
					float px = x - r.start.x, py = y - r.start.y;
					float along = px * r.axis.x + py * r.axis.y;
					float across = -px * r.axis.y + py * r.axis.x;
					if (along < 0 || along > r.length || fabsf(across) > r.halfWidth)
					{
						continue;
					}

					float z = r.startHeight + (r.endHeight - r.startHeight) * (along / r.length);
					if (z <= zTop && z >= zBottom && (!found || z > outHit.height))
					{
						outHit.height = z;
						outHit.normal = r.normal;
						found = true;
					}
				}

				return found;
			}
		};
	}

	IStepFloorSupervisor* CreateStepFloor()
	{
		return new StepFloor();
	}


	int32 MapBonesByName(ArrayInternal<Bone> leaderBones, ArrayInternal<Bone> appendageBones, int32* map, int32 mapCapacity)
	{
		if (mapCapacity < (int32)appendageBones.nElements)
		{
			Throw(0, "MapBonesByName: the map has room for %d bones, but the appendage has %llu", mapCapacity, (unsigned long long) appendageBones.nElements);
		}

		int32 matched = 0;
		for (size_t i = 0; i < appendageBones.nElements; i++)
		{
			map[i] = -1;
			cstr name = appendageBones.data[i].boneName;
			for (size_t j = 0; j < leaderBones.nElements && name; j++)
			{
				if (leaderBones.data[j].boneName && EqI(name, leaderBones.data[j].boneName))
				{
					map[i] = (int32)j;
					matched++;
					break;
				}
			}
		}
		return matched;
	}

	void FollowLeaderPose(const ISkeletonPose& leader, ISkeletonPose& appendage, ArrayInternal<int32> map)
	{
		int32 n = appendage.BoneCount();
		if ((int32)map.nElements != n)
		{
			Throw(0, "FollowLeaderPose: the map has %llu entries, but the appendage has %d bones", (unsigned long long) map.nElements, n);
		}

		// The world matrices of the appendage as it will be posed. A parent precedes its children, so each bone finds its parent's matrix already made
		std::vector<Matrix4x4> world((size_t)n);

		for (int32 i = 0; i < n; i++)
		{
			int32 parent = appendage.Parent(i);
			Matrix4x4 parentWorld = parent >= 0 ? world[parent] : Matrix4x4::Identity();

			int32 j = map.data[i];
			if (j >= 0 && j < leader.BoneCount())
			{
				// The appendage bone takes the skinning matrix of the leader bone: world = skin(leader) * bindWorld(appendage). The correction in its own space makes parentWorld * local * correction equal that
				Matrix4x4 target = leader.GetSkinMatrix(j) * appendage.GetBindWorld(i);
				Matrix4x4 posedWithoutCorrection = parentWorld * appendage.GetBoneLocal(i);

				if (!(fabsf(Determinant(posedWithoutCorrection)) > 1.0e-12f))
				{
					Throw(0, "FollowLeaderPose: appendage bone %d is posed with a singular matrix", i);
				}

				appendage.SetIKCorrection(i, InvertMatrix(posedWithoutCorrection) * target);
				world[i] = target;
			}
			else
			{
				Matrix4x4 correction;
				bool hasCorrection = appendage.TryGetIKCorrection(i, OUT correction);
				world[i] = hasCorrection ? parentWorld * appendage.GetBoneLocal(i) * correction : parentWorld * appendage.GetBoneLocal(i);
			}
		}
	}

	void CopyIKCorrections(const ISkeletonPose& leader, ISkeletonPose& appendage, ArrayInternal<int32> map)
	{
		if ((int32)map.nElements != appendage.BoneCount())
		{
			Throw(0, "CopyIKCorrections: the map has %llu entries, but the appendage has %d bones", (unsigned long long) map.nElements, appendage.BoneCount());
		}

		if (!leader.HasIKCorrections())
		{
			return;
		}

		for (int32 i = 0; i < (int32)map.nElements; i++)
		{
			int32 j = map.data[i];
			if (j >= 0 && j < leader.BoneCount())
			{
				Matrix4x4 correction;
				if (leader.TryGetIKCorrection(j, OUT correction))
				{
					appendage.SetIKCorrection(i, correction);
				}
			}
		}
	}
}
