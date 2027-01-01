// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Key-frame pose stage for rococo.animatrix: nude figure (no apparel, no weapons), model-agnostic
// bone group isolation (excluding face bones), sane anatomical joint constraints, bone selection
// by panel or 3D click, and named pose editing / saving to content/models/poses/user/user-pose.sexml.

#include "animatrix.h"
#include "animatrix.impl.h"
#include <rococo.dolls.ik.h>
#include <rococo.dolls.skinning.h>
#include <rococo.io.h>
#include <rococo.maths.h>
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <rococo.sexml.h>
#include <rococo.strings.h>
#include <components/rococo.components.body.h>
#include <components/rococo.components.skeleton.h>
#include <math.h>
#include <string.h>
#include <vector>

using namespace Rococo;
using namespace Rococo::Components;
using namespace Rococo::Dolls;
using namespace Rococo::Graphics;
using namespace Rococo::Sex;
using namespace Rococo::Sex::SEXML;
using namespace Rococo::Strings;

namespace Rococo::Animatrix
{
	cstr PoseBoneGroupName(EPoseBoneGroup group)
	{
		switch (group)
		{
		case EPoseBoneGroup::FullBody:  return "FullBody";
		case EPoseBoneGroup::HeadNeck:  return "HeadNeck";
		case EPoseBoneGroup::LeftArm:   return "LeftArm";
		case EPoseBoneGroup::RightArm:  return "RightArm";
		case EPoseBoneGroup::LeftHand:  return "LeftHand";
		case EPoseBoneGroup::RightHand: return "RightHand";
		case EPoseBoneGroup::LeftLeg:   return "LeftLeg";
		case EPoseBoneGroup::RightLeg:  return "RightLeg";
		case EPoseBoneGroup::LeftToes:  return "LeftToes";
		case EPoseBoneGroup::RightToes: return "RightToes";
		default:                        return "FullBody";
		}
	}

	cstr PoseBoneGroupTitle(EPoseBoneGroup group)
	{
		switch (group)
		{
		case EPoseBoneGroup::FullBody:  return "Full body (sans ext.)";
		case EPoseBoneGroup::HeadNeck:  return "Head / Neck";
		case EPoseBoneGroup::LeftArm:   return "Left Arm";
		case EPoseBoneGroup::RightArm:  return "Right Arm";
		case EPoseBoneGroup::LeftHand:  return "Left Hand";
		case EPoseBoneGroup::RightHand: return "Right Hand";
		case EPoseBoneGroup::LeftLeg:   return "Left Leg";
		case EPoseBoneGroup::RightLeg:  return "Right Leg";
		case EPoseBoneGroup::LeftToes:  return "Left Toes";
		case EPoseBoneGroup::RightToes: return "Right Toes";
		default:                        return "Full body (sans ext.)";
		}
	}

	bool TryParsePoseBoneGroup(cstr name, OUT EPoseBoneGroup& group)
	{
		for (int32 i = 0; i < (int32)EPoseBoneGroup::Count; i++)
		{
			EPoseBoneGroup g = (EPoseBoneGroup)i;
			if (EqI(name, PoseBoneGroupName(g)))
			{
				group = g;
				return true;
			}
		}
		return false;
	}

	namespace
	{
		constexpr cstr FLOOR_MESH = "animatrix.pose.stage.floor";
		constexpr cstr POSE_BONES_MESH = "animatrix.pose.bones";
		constexpr cstr FORWARD_ARROW_MESH = "animatrix.pose.forward";
		constexpr cstr USER_POSE_PING = "!models/poses/user/user-pose.sexml";
		constexpr cstr USER_POSE_FOLDER_MODELS = "!models";
		constexpr cstr USER_POSE_FOLDER_POSES = "!models/poses";
		constexpr cstr USER_POSE_FOLDER_USER = "!models/poses/user";

		constexpr float FLOOR_HALF_SPAN = 1.8f;
		constexpr float DRAG_DEGREES_PER_PIXEL = 0.30f;
		constexpr float FREE_PITCH_LIMIT = 85.0f;
		constexpr float ZOOM_STEP_METRES = 0.08f;
		constexpr float CAMERA_NEAR_PLANE = 0.02f;
		constexpr float CAMERA_FAR_PLANE = 100.0f;
		constexpr float BODY_SEE_THROUGH_ALPHA = 0.55f;

		constexpr float BONE_RADIUS_FRACTION = 0.085f;
		constexpr float BONE_MIN_RADIUS = 0.0022f;
		constexpr float BONE_MAX_RADIUS = 0.015f;
		constexpr float BONE_WIDEST_FRACTION = 0.22f;
		constexpr float JOINT_RADIUS_FRACTION = 1.30f;

		const RGBAb SELECTED_BONE_COLOUR(255, 215, 40, 0);
		const RGBAb SELECTED_JOINT_COLOUR(255, 245, 130, 0);
		const RGBAb GROUP_BONE_COLOUR(76, 206, 255, 0);
		const RGBAb GROUP_JOINT_COLOUR(160, 232, 255, 0);
		const RGBAb FORWARD_ARROW_COLOUR(64, 235, 110, 0);
		const RGBAb FORWARD_ARROW_TIP_COLOUR(145, 255, 170, 0);

		enum class EBoneRole : int32
		{
			Generic = 0,
			Pelvis,
			Spine,
			Neck,
			Head,
			Clavicle,
			UpperArmLeft,
			UpperArmRight,
			Forearm,
			Hand,
			Finger,
			ThighLeft,
			ThighRight,
			Calf,
			Foot,
			Toe
		};

		struct JointLimits
		{
			float minPitch = -45.0f;
			float maxPitch = 45.0f;
			float minYaw = -45.0f;
			float maxYaw = 45.0f;
			float minRoll = -45.0f;
			float maxRoll = 45.0f;
		};

		JointLimits LimitsForRole(EBoneRole role)
		{
			switch (role)
			{
			case EBoneRole::Pelvis:        return { -45.0f,  45.0f, -120.0f, 120.0f, -35.0f,  35.0f };
			case EBoneRole::Spine:         return { -40.0f,  30.0f,  -35.0f,  35.0f, -25.0f,  25.0f };
			case EBoneRole::Neck:          return { -40.0f,  35.0f,  -45.0f,  45.0f, -30.0f,  30.0f };
			case EBoneRole::Head:          return { -45.0f,  40.0f,  -65.0f,  65.0f, -35.0f,  35.0f };
			case EBoneRole::Clavicle:      return { -25.0f,  25.0f,  -25.0f,  25.0f, -20.0f,  20.0f };
			case EBoneRole::UpperArmLeft:  return { -60.0f, 165.0f, -120.0f, 120.0f, -45.0f, 165.0f };
			case EBoneRole::UpperArmRight: return { -60.0f, 165.0f, -120.0f, 120.0f, -165.0f, 45.0f };
			case EBoneRole::Forearm:       return { -145.0f, 145.0f, -120.0f, 120.0f, -15.0f,  15.0f };
			case EBoneRole::Hand:          return { -75.0f,  75.0f,  -45.0f,  45.0f, -35.0f,  35.0f };
			case EBoneRole::Finger:        return { -35.0f,  95.0f,  -45.0f,  45.0f, -95.0f,  95.0f };
			case EBoneRole::ThighLeft:     return { -35.0f, 125.0f,  -45.0f,  45.0f, -25.0f, 145.0f };
			case EBoneRole::ThighRight:    return { -35.0f, 125.0f,  -45.0f,  45.0f, -145.0f,  25.0f };
			case EBoneRole::Calf:          return { -145.0f,  0.0f,  -15.0f,  15.0f, -10.0f,  10.0f };
			case EBoneRole::Foot:          return { -45.0f,  55.0f,  -30.0f,  30.0f, -30.0f,  30.0f };
			case EBoneRole::Toe:           return { -45.0f,  65.0f,  -15.0f,  15.0f, -15.0f,  15.0f };
			default:                       return { -45.0f,  45.0f,  -45.0f,  45.0f, -45.0f,  45.0f };
			}
		}

		struct BonePoseAngles
		{
			float pitchDeg = 0.0f;
			float yawDeg = 0.0f;
			float rollDeg = 0.0f;
		};

		struct SavedBoneAngle
		{
			HString boneName;
			float pitchDeg = 0.0f;
			float yawDeg = 0.0f;
			float rollDeg = 0.0f;
		};

		struct SavedPose
		{
			HString name;
			EPoseBoneGroup group = EPoseBoneGroup::FullBody;
			bool restrictToGroup = false;
			std::vector<SavedBoneAngle> bones;
		};

		Matrix4x4 RotationAboutAxis(cr_vec3 axis, Radians angle)
		{
			float len = Length(axis);
			if (len < 1.0e-6f || fabsf(angle.radians) < 1.0e-7f)
			{
				return Matrix4x4::Identity();
			}

			Vec3 u = axis * (1.0f / len);
			float c = Cos(angle);
			float s = Sin(angle);
			float t = 1.0f - c;

			Matrix4x4 m = Matrix4x4::Identity();
			m.row0 = Vec4{ t * u.x * u.x + c,         t * u.x * u.y - s * u.z, t * u.x * u.z + s * u.y, 0.0f };
			m.row1 = Vec4{ t * u.x * u.y + s * u.z,   t * u.y * u.y + c,       t * u.y * u.z - s * u.x, 0.0f };
			m.row2 = Vec4{ t * u.x * u.z - s * u.y,   t * u.y * u.z + s * u.x, t * u.z * u.z + c,       0.0f };
			return m;
		}

		Matrix4x4 ExtractPureRotation(const Matrix4x4& m)
		{
			Vec3 c0 = NormalizeOr(Vec3{ m.row0.x, m.row1.x, m.row2.x }, Vec3{ 1, 0, 0 });
			Vec3 c1 = NormalizeOr(Vec3{ m.row0.y, m.row1.y, m.row2.y }, Vec3{ 0, 1, 0 });
			Vec3 c2 = NormalizeOr(Cross(c0, c1), Vec3{ 0, 0, 1 });
			c1 = NormalizeOr(Cross(c2, c0), Vec3{ 0, 1, 0 });

			Matrix4x4 r = Matrix4x4::Identity();
			r.row0 = Vec4{ c0.x, c1.x, c2.x, 0.0f };
			r.row1 = Vec4{ c0.y, c1.y, c2.y, 0.0f };
			r.row2 = Vec4{ c0.z, c1.z, c2.z, 0.0f };
			return r;
		}

		Matrix4x4 Transpose3x3(const Matrix4x4& m)
		{
			Matrix4x4 t = Matrix4x4::Identity();
			t.row0 = Vec4{ m.row0.x, m.row1.x, m.row2.x, 0.0f };
			t.row1 = Vec4{ m.row0.y, m.row1.y, m.row2.y, 0.0f };
			t.row2 = Vec4{ m.row0.z, m.row1.z, m.row2.z, 0.0f };
			return t;
		}

		Vec3 LocalAxisVector(int32 axisIndex)
		{
			if (axisIndex == 0) return Vec3{ 1.0f, 0.0f, 0.0f };
			if (axisIndex == 1) return Vec3{ 0.0f, 1.0f, 0.0f };
			return Vec3{ 0.0f, 0.0f, 1.0f };
		}

		Vec3 RotationColumn(const Matrix4x4& r, int32 col)
		{
			if (col == 0) return Vec3{ r.row0.x, r.row1.x, r.row2.x };
			if (col == 1) return Vec3{ r.row0.y, r.row1.y, r.row2.y };
			return Vec3{ r.row0.z, r.row1.z, r.row2.z };
		}

		// Inverse of rLocal = RotationAboutAxis(axes.pitchAxis, P) * RotationAboutAxis(axes.rollAxis, R) * RotationAboutAxis(axes.yawAxis, Y)
		// Yaw is applied last, so changing yaw always turns the bone about its own long axis.
		BonePoseAngles ExtractLocalPitchYawRoll(const Matrix4x4& rLocal, const PoseLocalAxes& axes)
		{
			Vec3 c0 = axes.rollAxis;
			Vec3 c1 = axes.yawAxis;
			Vec3 c2 = axes.pitchAxis;
			float det = Dot(Cross(c0, c1), c2);
			float signR = det >= 0.0f ? 1.0f : -1.0f;
			c0 = c0 * signR;

			Matrix4x4 E = Matrix4x4::Identity();
			E.row0 = Vec4{ c0.x, c1.x, c2.x, 0.0f };
			E.row1 = Vec4{ c0.y, c1.y, c2.y, 0.0f };
			E.row2 = Vec4{ c0.z, c1.z, c2.z, 0.0f };

			Matrix4x4 M = Transpose3x3(E) * (rLocal * E);
			Vec3 v{ M.row0.y, M.row1.y, M.row2.y };
			float rollRad = asinf(clamp(v.z, -1.0f, 1.0f));
			float pitchRad = 0.0f;
			float yawRad = 0.0f;
			if (fabsf(cosf(rollRad)) > 1.0e-5f)
			{
				pitchRad = atan2f(-v.x, v.y);
				Matrix4x4 unpitch = RotationAboutAxis(Vec3{ 0.0f, 0.0f, 1.0f }, Radians{ -pitchRad });
				Matrix4x4 unrolled = RotationAboutAxis(Vec3{ 1.0f, 0.0f, 0.0f }, Radians{ -rollRad });
				Matrix4x4 yawOnly = unrolled * (unpitch * M);
				yawRad = atan2f(yawOnly.row0.z, yawOnly.row0.x);
			}
			else
			{
				pitchRad = 0.0f;
				Matrix4x4 yawOnly = RotationAboutAxis(Vec3{ 1.0f, 0.0f, 0.0f }, Radians{ -rollRad }) * M;
				yawRad = atan2f(-yawOnly.row2.x, yawOnly.row0.x);
			}
			rollRad *= signR;

			BonePoseAngles out;
			out.pitchDeg = Degrees(Radians{ pitchRad }).degrees;
			out.yawDeg = Degrees(Radians{ yawRad }).degrees;
			out.rollDeg = Degrees(Radians{ rollRad }).degrees;
			if (fabsf(out.pitchDeg) < 1.0e-3f) out.pitchDeg = 0.0f;
			if (fabsf(out.yawDeg) < 1.0e-3f) out.yawDeg = 0.0f;
			if (fabsf(out.rollDeg) < 1.0e-3f) out.rollDeg = 0.0f;
			return out;
		}

		bool WidenLimitsForAngle(JointLimits& lim, const BonePoseAngles& a)
		{
			bool widened = false;
			if (a.pitchDeg < lim.minPitch) { lim.minPitch = clamp(floorf(a.pitchDeg), -180.0f, 180.0f); widened = true; }
			if (a.pitchDeg > lim.maxPitch) { lim.maxPitch = clamp(ceilf(a.pitchDeg), -180.0f, 180.0f); widened = true; }
			if (a.yawDeg < lim.minYaw)     { lim.minYaw = clamp(floorf(a.yawDeg), -180.0f, 180.0f); widened = true; }
			if (a.yawDeg > lim.maxYaw)     { lim.maxYaw = clamp(ceilf(a.yawDeg), -180.0f, 180.0f); widened = true; }
			if (a.rollDeg < lim.minRoll)   { lim.minRoll = clamp(floorf(a.rollDeg), -180.0f, 180.0f); widened = true; }
			if (a.rollDeg > lim.maxRoll)   { lim.maxRoll = clamp(ceilf(a.rollDeg), -180.0f, 180.0f); widened = true; }
			return widened;
		}

		Vec3 TransformPoint(const Matrix4x4& m, cr_vec3 p)
		{
			Vec4 v = m * Vec4{ p.x, p.y, p.z, 1.0f };
			return Vec3{ v.x, v.y, v.z };
		}

		int32 FindBoneByName(ArrayInternal<Geometry::Bone> bones, cstr name)
		{
			if (!name || !*name) return -1;
			for (size_t i = 0; i < bones.nElements; i++)
			{
				if (bones.data[i].boneName && EqI(bones.data[i].boneName, name))
				{
					return (int32)i;
				}
			}
			return -1;
		}

		void ParseChain(ArrayInternal<Geometry::Bone> bones, cstr chainText, std::vector<int32>& outChain)
		{
			outChain.clear();
			if (!chainText || !*chainText) return;
			cstr p = chainText;
			while (*p)
			{
				while (*p == ' ' || *p == '	' || *p == ',') p++;
				if (!*p) break;
				cstr start = p;
				while (*p && *p != ' ' && *p != '	' && *p != ',') p++;
				size_t len = (size_t)(p - start);
				if (len > 0 && len < 128)
				{
					char token[128];
					memcpy(token, start, len);
					token[len] = 0;
					int32 idx = FindBoneByName(bones, token);
					if (idx >= 0) outChain.push_back(idx);
				}
			}
		}

		bool ContainsInt(const std::vector<int32>& list, int32 value)
		{
			for (int32 v : list)
			{
				if (v == value) return true;
			}
			return false;
		}

		void AddUnique(std::vector<int32>& list, int32 value)
		{
			if (value >= 0 && !ContainsInt(list, value))
			{
				list.push_back(value);
			}
		}

		// Shortest distance between a ray (o + t*d, t >= 0) and a finite segment [a, b]
		float RaySegmentDistanceSq(cr_vec3 rayOrigin, cr_vec3 rayDir, cr_vec3 a, cr_vec3 b, OUT float& rayT)
		{
			Vec3 u = rayDir;
			Vec3 v = b - a;
			Vec3 w = rayOrigin - a;

			float aDot = Dot(u, u);
			float bDot = Dot(u, v);
			float cDot = Dot(v, v);
			float dDot = Dot(u, w);
			float eDot = Dot(v, w);
			float denom = aDot * cDot - bDot * bDot;

			float sN = 0.0f;
			float sD = denom;
			float tN = 0.0f;
			float tD = denom;

			if (denom < 1.0e-7f)
			{
				sN = 0.0f;
				sD = 1.0f;
				tN = eDot;
				tD = cDot;
			}
			else
			{
				sN = (bDot * eDot - cDot * dDot);
				tN = (aDot * eDot - bDot * dDot);
				if (sN < 0.0f)
				{
					sN = 0.0f;
					tN = eDot;
					tD = cDot;
				}
			}

			if (tN < 0.0f)
			{
				tN = 0.0f;
				if (-dDot < 0.0f) sN = 0.0f;
				else { sN = -dDot; sD = aDot; }
			}
			else if (tN > tD)
			{
				tN = tD;
				if ((-dDot + bDot) < 0.0f) sN = 0.0f;
				else { sN = (-dDot + bDot); sD = aDot; }
			}

			float sc = fabsf(sN) < 1.0e-7f ? 0.0f : (sN / sD);
			float tc = fabsf(tN) < 1.0e-7f ? 0.0f : (tN / tD);
			if (sc < 0.0f) sc = 0.0f;
			tc = clamp(tc, 0.0f, 1.0f);

			rayT = sc;
			Vec3 diff = (rayOrigin + u * sc) - (a + v * tc);
			return Dot(diff, diff);
		}

		void AppendNumber(ISEXMLBuilder& b, cstr attrName, float value)
		{
			char text[32];
			SafeFormat(text, "%.4g", fabsf(value) < 1.0e-4f ? 0.0f : value);
			b.AddAtomicAttribute(attrName, text);
		}

		float ParseFloatAttr(const ISEXMLDirective& d, cstr attrName, float fallback)
		{
			const ISEXMLAttribute* a = d.FindAttributeByName(attrName);
			if (!a) return fallback;
			cstr s = AsString(a->Value()).c_str();
			return s && *s ? (float)atof(s) : fallback;
		}

		bool ParseBoolAttr(const ISEXMLDirective& d, cstr attrName, bool fallback)
		{
			const ISEXMLAttribute* a = d.FindAttributeByName(attrName);
			if (!a) return fallback;
			cstr s = AsString(a->Value()).c_str();
			if (!s || !*s) return fallback;
			return EqI(s, "true") || EqI(s, "1") || EqI(s, "yes");
		}

		HString TrimString(cstr s)
		{
			if (!s) return HString("");
			while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
			size_t len = strlen(s);
			while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' || s[len - 1] == '\r' || s[len - 1] == '\n')) len--;
			if (len == 0) return HString("");
			char buf[256];
			size_t copyLen = min(len, sizeof(buf) - 1);
			memcpy(buf, s, copyLen);
			buf[copyLen] = 0;
			return HString(buf);
		}

		class PoseStage final : public IPoseStage
		{
			Platform& platform;
			AnimatrixConfig config;
			bool isActive = false;

			ROID floorId;
			ROID forwardArrowId;
			ROID bodyId;
			ROID bonesId;
			ROID appendageIds[MAX_DOLL_APPENDAGES];
			std::vector<int32> appendageMaps[MAX_DOLL_APPENDAGES];
			int32 appendageCount = 0;
			IdDollModel dollModelId = IdDollModel::Invalid();
			Matrix4x4 dollModelMatrix = Matrix4x4::Identity();
			bool hasDoll = false;

			// Camera (right-mouse drag orbits/turns, wheel zooms, WASD moves)
			Vec3 focusPoint{ 0.0f, 0.0f, 0.95f };
			Vec3 cameraEye{ 1.9f, 0.85f, 1.15f };
			Degrees viewYaw{ -155.0f };
			Degrees viewPitch{ -7.0f };
			bool isViewPlaced = false;

			// Skeleton & bone groups (100% model-agnostic)
			PoseLocalAxes localAxes;
			std::vector<HString> boneNames;
			std::vector<int32> boneParents;
			std::vector<EBoneRole> boneRoles;
			std::vector<JointLimits> boneLimits;
			std::vector<BonePoseAngles> boneAngles;
			std::vector<int32> groupBones[(int32)EPoseBoneGroup::Count];

			EPoseBoneGroup activeGroup = EPoseBoneGroup::FullBody;
			int32 selectedInGroup = 0;
			bool restrictToGroup = false;
			bool showBones = true;
			bool bodyTranslucent = false;

			// Named pose library persisted in content/models/poses/user/user-pose.sexml
			std::vector<SavedPose> savedPoses;
			int32 selectedSavedIndex = -1;
			HString poseName{ "Pose_001" };
			HString statusText{ "Ready" };

			struct PendingPoseCapture
			{
				bool active = false;
				HString sourceLabel;
				std::vector<Matrix4x4> boneWorldRot;
				std::vector<Matrix4x4> bindWorldRot;
			};
			PendingPoseCapture pendingCapture;

			Vec3 ViewForward() const
			{
				return Maths::Kinematics::GetDirectionInFrame(viewYaw.ToRadians(), viewPitch.ToRadians(), Vec3{ 1, 0, 0 }, Vec3{ 0, 0, 1 });
			}

			void Deprecate(ROID& id)
			{
				if (id && platform.world.ECS.IsActive(id))
				{
					platform.world.ECS.Deprecate(id);
				}
				id = ROID();
			}

			ROID CreateBodyEntity(cstr meshName)
			{
				ROID id = platform.world.ECS.NewROID();
				auto body = API::ForIBodyComponent::Add(id);
				body->SetModelMatrix(Matrix4x4::Identity());
				body->SetScale(Vec3{ 1.0f, 1.0f, 1.0f });
				body->SetMeshByName(to_fstring(meshName));
				return id;
			}

			void BuildFloorMesh()
			{
				auto& mb = platform.graphics.meshes;
				mb.Begin(to_fstring(FLOOR_MESH));

				const int32 cells = 12;
				float step = (2.0f * FLOOR_HALF_SPAN) / (float)cells;
				for (int32 ix = 0; ix < cells; ix++)
				{
					for (int32 iy = 0; iy < cells; iy++)
					{
						float x0 = -FLOOR_HALF_SPAN + ix * step;
						float y0 = -FLOOR_HALF_SPAN + iy * step;
						float x1 = x0 + step;
						float y1 = y0 + step;
						bool dark = ((ix + iy) & 1) == 0;
						RGBAb col = dark ? RGBAb(46, 50, 58, 0) : RGBAb(56, 61, 70, 0);
						auto mat = MaterialVertexData::Untextured(col, 0.08f);
						auto mk = [&](float x, float y)
						{
							ObjectVertex v{};
							v.position = Vec3{ x, y, 0.0f };
							v.normal = Vec3{ 0.0f, 0.0f, 1.0f };
							v.uv = Vec2{ 0.0f, 0.0f };
							v.material = mat;
							return v;
						};
						ObjectVertex v00 = mk(x0, y0);
						ObjectVertex v10 = mk(x1, y0);
						ObjectVertex v11 = mk(x1, y1);
						ObjectVertex v01 = mk(x0, y1);
						mb.AddTriangleEx(VertexTriangle{ v00, v11, v10 });
						mb.AddTriangleEx(VertexTriangle{ v00, v01, v11 });
					}
				}
				mb.End(true, false);
				mb.SetShadowCasting(to_fstring(FLOOR_MESH), false);
			}

			void DestroyDoll()
			{
				Deprecate(bonesId);
				Deprecate(bodyId);
				for (int32 i = 0; i < appendageCount; i++)
				{
					Deprecate(appendageIds[i]);
					appendageMaps[i].clear();
				}
				appendageCount = 0;
				hasDoll = false;
				dollModelId = IdDollModel::Invalid();
			}

			bool IsFaceNodeBone(cstr boneName) const
			{
				if (!boneName || !*boneName) return false;
				for (int32 i = 0; i < config.doll.faceNodeCount; i++)
				{
					if (EqI(config.doll.faceNodes[i].bone.c_str(), boneName))
					{
						return true;
					}
				}
				return false;
			}

			// Builds the 10 bone groups and anatomical constraints from the skeleton and doll chains alone
			void ClassifyBones(const Skinning::ISkeletonPose& pose, ArrayInternal<Geometry::Bone> bones)
			{
				localAxes = DetectPoseLocalAxes(pose, config.doll.modelForward);
				int32 nBones = pose.BoneCount();
				boneNames.clear();
				boneParents.clear();
				boneRoles.assign((size_t)nBones, EBoneRole::Generic);
				boneLimits.assign((size_t)nBones, LimitsForRole(EBoneRole::Generic));
				boneAngles.assign((size_t)nBones, BonePoseAngles{});
				for (int32 g = 0; g < (int32)EPoseBoneGroup::Count; g++) groupBones[g].clear();

				boneNames.reserve((size_t)nBones);
				boneParents.reserve((size_t)nBones);
				for (int32 i = 0; i < nBones; i++)
				{
					cstr bname = (i < (int32)bones.nElements && bones.data[i].boneName) ? bones.data[i].boneName : "";
					boneNames.push_back(HString(bname));
					boneParents.push_back(pose.Parent(i));
				}

				// Identify folded helper bones for the Body sub-model so helpers/twists/correctives are never exposed
				std::vector<uint8> isHelper((size_t)nBones, 0);
				for (int32 i = 0; i < config.doll.skinFoldCount; i++)
				{
					auto& f = config.doll.skinFolds[i];
					if (EqI(f.subModel.c_str(), config.doll.body.c_str()) && f.helperBones.length() > 0)
					{
						std::vector<int32> foldTargets((size_t)nBones, 0);
						try
						{
							[[maybe_unused]] int32 foldedCount = Skinning::MapSkinFolds(bones, f.helperBones.c_str(), foldTargets.data(), nBones);
							for (int32 b = 0; b < nBones; b++)
							{
								if (foldTargets[(size_t)b] != b) isHelper[(size_t)b] = 1;
							}
						}
						catch (IException&)
						{
						}
					}
				}

				for (int32 b = 0; b < nBones; b++)
				{
					if (IsFaceNodeBone(boneNames[(size_t)b].c_str()))
					{
						isHelper[(size_t)b] = 1;
					}
				}

				// Build child adjacency list
				std::vector<std::vector<int32>> children((size_t)nBones);
				for (int32 b = 0; b < nBones; b++)
				{
					int32 p = boneParents[(size_t)b];
					if (p >= 0 && p < nBones) children[(size_t)p].push_back(b);
				}

				std::vector<int32> leftLegChain, rightLegChain, leftArmChain, rightArmChain, spineChain;
				ParseChain(bones, config.doll.leftLeg.c_str(), leftLegChain);
				ParseChain(bones, config.doll.rightLeg.c_str(), rightLegChain);
				ParseChain(bones, config.doll.leftArm.c_str(), leftArmChain);
				ParseChain(bones, config.doll.rightArm.c_str(), rightArmChain);
				ParseChain(bones, config.doll.spine.c_str(), spineChain);

				int32 pelvisBone = config.doll.pelvis.length() > 0 ? FindBoneByName(bones, config.doll.pelvis.c_str()) : -1;
				if (pelvisBone < 0 && !leftLegChain.empty()) pelvisBone = boneParents[(size_t)leftLegChain[0]];

				auto isAncestorOf = [&](int32 ancestor, int32 node) -> bool
				{
					int32 cur = node;
					int32 guard = 0;
					while (cur >= 0 && cur < nBones && guard++ < nBones)
					{
						if (cur == ancestor) return true;
						cur = boneParents[(size_t)cur];
					}
					return false;
				};

				auto assignRole = [&](int32 b, EBoneRole role)
				{
					if (b >= 0 && b < nBones)
					{
						boneRoles[(size_t)b] = role;
						boneLimits[(size_t)b] = LimitsForRole(role);
					}
				};

				// Collect all non-helper descendants of a bone in BFS/parent-first order
				auto collectDescendants = [&](int32 rootBone, std::vector<int32>& outList)
				{
					if (rootBone < 0 || rootBone >= nBones) return;
					std::vector<int32> queue;
					for (int32 ch : children[(size_t)rootBone]) queue.push_back(ch);
					size_t headIdx = 0;
					while (headIdx < queue.size())
					{
						int32 cur = queue[headIdx++];
						if (!isHelper[(size_t)cur]) AddUnique(outList, cur);
						for (int32 ch : children[(size_t)cur]) queue.push_back(ch);
					}
				};

				// Clavicles (shoulder roots between spine and upperarm)
				int32 leftClavicle = -1;
				if (!leftArmChain.empty())
				{
					int32 p = boneParents[(size_t)leftArmChain[0]];
					if (p >= 0 && p != pelvisBone && !ContainsInt(spineChain, p) && !isHelper[(size_t)p])
					{
						leftClavicle = p;
					}
				}
				int32 rightClavicle = -1;
				if (!rightArmChain.empty())
				{
					int32 p = boneParents[(size_t)rightArmChain[0]];
					if (p >= 0 && p != pelvisBone && !ContainsInt(spineChain, p) && !isHelper[(size_t)p])
					{
						rightClavicle = p;
					}
				}

				// Head / Neck: advance past any upper chest/spine hub where both arms still descend,
				// then walk the ascending neck->head chain excluding arm branches and stopping at the head bone (no face bones!)
				std::vector<int32> headNeckChain;
				if (!spineChain.empty())
				{
					int32 cur = spineChain.back();
					if (!leftArmChain.empty() && !rightArmChain.empty())
					{
						for (int32 trunkDepth = 0; trunkDepth < 6; trunkDepth++)
						{
							int32 trunkChild = -1;
							for (int32 ch : children[(size_t)cur])
							{
								if (isHelper[(size_t)ch]) continue;
								if (isAncestorOf(ch, leftArmChain[0]) && isAncestorOf(ch, rightArmChain[0]))
								{
									trunkChild = ch;
									break;
								}
							}
							if (trunkChild < 0) break;
							cur = trunkChild;
						}
					}
					for (int32 depth = 0; depth < 6; depth++)
					{
						int32 bestChild = -1;
						float bestZ = -1.0e9f;
						for (int32 ch : children[(size_t)cur])
						{
							if (isHelper[(size_t)ch]) continue;
							if (!leftArmChain.empty() && isAncestorOf(ch, leftArmChain[0])) continue;
							if (!rightArmChain.empty() && isAncestorOf(ch, rightArmChain[0])) continue;
							if (ch == leftClavicle || ch == rightClavicle) continue;

							float z = pose.BindOrigin(ch).z;
							if (z >= pose.BindOrigin(cur).z - 0.02f && z > bestZ)
							{
								bestZ = z;
								bestChild = ch;
							}
						}
						if (bestChild < 0) break;
						headNeckChain.push_back(bestChild);

						// Count non-helper children of bestChild: if it fans out into >= 2 children (e.g. eyes/jaw/face),
						// bestChild is the head bone itself — stop here so NO face bones are ever exposed!
						int32 liveChildren = 0;
						for (int32 gc : children[(size_t)bestChild])
						{
							if (!isHelper[(size_t)gc]) liveChildren++;
						}
						if (liveChildren != 1) break;
						cur = bestChild;
					}
				}

				// 1. Head / Neck group
				for (size_t i = 0; i < headNeckChain.size(); i++)
				{
					int32 b = headNeckChain[i];
					AddUnique(groupBones[(int32)EPoseBoneGroup::HeadNeck], b);
					assignRole(b, (i + 1 == headNeckChain.size()) ? EBoneRole::Head : EBoneRole::Neck);
				}

				// 2. Left Arm & Left Hand
				if (leftClavicle >= 0)
				{
					AddUnique(groupBones[(int32)EPoseBoneGroup::LeftArm], leftClavicle);
					assignRole(leftClavicle, EBoneRole::Clavicle);
				}
				for (size_t i = 0; i < leftArmChain.size(); i++)
				{
					int32 b = leftArmChain[i];
					AddUnique(groupBones[(int32)EPoseBoneGroup::LeftArm], b);
					if (i == 0) assignRole(b, EBoneRole::UpperArmLeft);
					else if (i + 1 == leftArmChain.size()) assignRole(b, EBoneRole::Hand);
					else assignRole(b, EBoneRole::Forearm);
				}
				if (!leftArmChain.empty())
				{
					int32 handBone = leftArmChain.back();
					AddUnique(groupBones[(int32)EPoseBoneGroup::LeftHand], handBone);
					std::vector<int32> fingers;
					collectDescendants(handBone, fingers);
					for (int32 f : fingers)
					{
						AddUnique(groupBones[(int32)EPoseBoneGroup::LeftHand], f);
						assignRole(f, EBoneRole::Finger);
					}
				}

				// 3. Right Arm & Right Hand
				if (rightClavicle >= 0)
				{
					AddUnique(groupBones[(int32)EPoseBoneGroup::RightArm], rightClavicle);
					assignRole(rightClavicle, EBoneRole::Clavicle);
				}
				for (size_t i = 0; i < rightArmChain.size(); i++)
				{
					int32 b = rightArmChain[i];
					AddUnique(groupBones[(int32)EPoseBoneGroup::RightArm], b);
					if (i == 0) assignRole(b, EBoneRole::UpperArmRight);
					else if (i + 1 == rightArmChain.size()) assignRole(b, EBoneRole::Hand);
					else assignRole(b, EBoneRole::Forearm);
				}
				if (!rightArmChain.empty())
				{
					int32 handBone = rightArmChain.back();
					AddUnique(groupBones[(int32)EPoseBoneGroup::RightHand], handBone);
					std::vector<int32> fingers;
					collectDescendants(handBone, fingers);
					for (int32 f : fingers)
					{
						AddUnique(groupBones[(int32)EPoseBoneGroup::RightHand], f);
						assignRole(f, EBoneRole::Finger);
					}
				}

				// 4. Left Leg & Left Toes
				for (size_t i = 0; i < leftLegChain.size(); i++)
				{
					int32 b = leftLegChain[i];
					AddUnique(groupBones[(int32)EPoseBoneGroup::LeftLeg], b);
					if (i == 0) assignRole(b, EBoneRole::ThighLeft);
					else if (i + 1 == leftLegChain.size()) assignRole(b, EBoneRole::Foot);
					else assignRole(b, EBoneRole::Calf);
				}
				if (!leftLegChain.empty())
				{
					int32 footBone = leftLegChain.back();
					std::vector<int32> toes;
					collectDescendants(footBone, toes);
					if (toes.empty())
					{
						AddUnique(groupBones[(int32)EPoseBoneGroup::LeftToes], footBone);
					}
					else
					{
						for (int32 t : toes)
						{
							AddUnique(groupBones[(int32)EPoseBoneGroup::LeftToes], t);
							assignRole(t, EBoneRole::Toe);
						}
					}
				}

				// 5. Right Leg & Right Toes
				for (size_t i = 0; i < rightLegChain.size(); i++)
				{
					int32 b = rightLegChain[i];
					AddUnique(groupBones[(int32)EPoseBoneGroup::RightLeg], b);
					if (i == 0) assignRole(b, EBoneRole::ThighRight);
					else if (i + 1 == rightLegChain.size()) assignRole(b, EBoneRole::Foot);
					else assignRole(b, EBoneRole::Calf);
				}
				if (!rightLegChain.empty())
				{
					int32 footBone = rightLegChain.back();
					std::vector<int32> toes;
					collectDescendants(footBone, toes);
					if (toes.empty())
					{
						AddUnique(groupBones[(int32)EPoseBoneGroup::RightToes], footBone);
					}
					else
					{
						for (int32 t : toes)
						{
							AddUnique(groupBones[(int32)EPoseBoneGroup::RightToes], t);
							assignRole(t, EBoneRole::Toe);
						}
					}
				}

				// 6. Full body (sans extremities): pelvis, spine, head/neck, clavicles, upper/lower arms (no hands/fingers), thighs/calves (no feet/toes)
				if (pelvisBone >= 0)
				{
					AddUnique(groupBones[(int32)EPoseBoneGroup::FullBody], pelvisBone);
					assignRole(pelvisBone, EBoneRole::Pelvis);
				}
				for (int32 b : spineChain)
				{
					AddUnique(groupBones[(int32)EPoseBoneGroup::FullBody], b);
					assignRole(b, EBoneRole::Spine);
				}
				for (int32 b : headNeckChain)
				{
					AddUnique(groupBones[(int32)EPoseBoneGroup::FullBody], b);
				}
				if (leftClavicle >= 0) AddUnique(groupBones[(int32)EPoseBoneGroup::FullBody], leftClavicle);
				for (size_t i = 0; i + 1 < leftArmChain.size(); i++) AddUnique(groupBones[(int32)EPoseBoneGroup::FullBody], leftArmChain[i]);
				if (rightClavicle >= 0) AddUnique(groupBones[(int32)EPoseBoneGroup::FullBody], rightClavicle);
				for (size_t i = 0; i + 1 < rightArmChain.size(); i++) AddUnique(groupBones[(int32)EPoseBoneGroup::FullBody], rightArmChain[i]);
				for (size_t i = 0; i + 1 < leftLegChain.size(); i++) AddUnique(groupBones[(int32)EPoseBoneGroup::FullBody], leftLegChain[i]);
				for (size_t i = 0; i + 1 < rightLegChain.size(); i++) AddUnique(groupBones[(int32)EPoseBoneGroup::FullBody], rightLegChain[i]);

				selectedInGroup = 0;
			}

			int32 CurrentBoneIndex() const
			{
				const auto& g = groupBones[(int32)activeGroup];
				if (g.empty()) return -1;
				int32 idx = clamp(selectedInGroup, 0, (int32)g.size() - 1);
				return g[(size_t)idx];
			}

			void CreateDoll()
			{
				DestroyDoll();
				auto& doll = config.doll;
				if (doll.path.length() == 0)
				{
					statusText = "No doll in config";
					return;
				}

				auto& dolls = platform.world.dollHouse;
				try
				{
					dollModelId = dolls.LoadDoll(to_fstring(doll.path));

					dollModelMatrix = Maths::GetHeadingMatrix(doll.modelForward, Degrees{ 0.0f }, Vec3{ 0.0f, 0.0f, 0.0f });

					HString meshName;
					{
						HStringPopulator populator(meshName);
						dolls.AppendDollSkinnedMeshName(populator, dollModelId, to_fstring(doll.body), 0);
					}
					bodyId = CreateBodyEntity(meshName.c_str());
					auto bodyComp = API::ForIBodyComponent::Get(bodyId);
					if (bodyComp)
					{
						bodyComp->SetModelMatrix(dollModelMatrix);
						bodyComp->SetTransparency(bodyTranslucent ? BODY_SEE_THROUGH_ALPHA : 0.0f);
					}
					dolls.BindSkinnedBody(bodyId, dollModelId, to_fstring(doll.body));

					auto skeleton = API::ForISkeletonComponent::Get(bodyId);
					auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
					auto* pose = skeleton ? skeleton->DollPose() : nullptr;
					if (!subModel || !pose)
					{
						Throw(0, "The body %s has no skeleton", doll.body.c_str());
					}

					auto bodyBones = subModel->GetBoneArray();
					ClassifyBones(*pose, bodyBones);

					// Bind appendages (Face, Hair) with zero apparel and zero weapons, mapped to follow the Body skeleton
					for (int32 i = 0; i < doll.appendageCount && i < MAX_DOLL_APPENDAGES; i++)
					{
						auto subModelName = to_fstring(doll.appendages[i]);
						meshName = "";
						{
							HStringPopulator populator(meshName);
							dolls.AppendDollSkinnedMeshName(populator, dollModelId, subModelName, 0);
						}
						ROID id = CreateBodyEntity(meshName.c_str());
						auto appComp = API::ForIBodyComponent::Get(id);
						if (appComp)
						{
							appComp->SetModelMatrix(dollModelMatrix);
							appComp->SetTransparency(bodyTranslucent ? BODY_SEE_THROUGH_ALPHA : 0.0f);
						}
						dolls.BindSkinnedBody(id, dollModelId, subModelName);

						auto appSkel = API::ForISkeletonComponent::Get(id);
						auto* appSub = appSkel ? appSkel->DollSubModel() : nullptr;
						appendageMaps[appendageCount].clear();
						if (appSub)
						{
							auto appBones = appSub->GetBoneArray();
							appendageMaps[appendageCount].assign(appBones.nElements, -1);
							for (size_t b = 0; b < appBones.nElements; b++)
							{
								appendageMaps[appendageCount][b] = FindBoneByName(bodyBones, appBones.data[b].boneName);
							}
						}
						if (appSkel) appSkel->MarkPaletteStale();
						appendageIds[appendageCount++] = id;
					}

					hasDoll = true;
					BuildForwardArrowMesh();
					if (pendingCapture.active)
					{
						ApplyPendingCapture();
					}
					ApplyPoseToSkeleton();
				}
				catch (IException& ex)
				{
					char msg[512];
					SafeFormat(msg, "Pose stage doll error: %s", ex.Message());
					statusText = msg;
					DestroyDoll();
					if (!isHotReloadingDoll) Throw(ex.ErrorCode(), "%s", msg);
				}
			}

			void ApplyBodyTransparency()
			{
				if (!hasDoll) return;
				float alpha = bodyTranslucent ? BODY_SEE_THROUGH_ALPHA : 0.0f;
				auto bodyComp = API::ForIBodyComponent::Get(bodyId);
				if (bodyComp) bodyComp->SetTransparency(alpha);
				for (int32 i = 0; i < appendageCount; i++)
				{
					auto appComp = API::ForIBodyComponent::Get(appendageIds[i]);
					if (appComp) appComp->SetTransparency(alpha);
				}
			}

			void ApplyPoseToSkeleton()
			{
				if (!hasDoll) return;
				auto skeleton = API::ForISkeletonComponent::Get(bodyId);
				auto* pose = skeleton ? skeleton->DollPose() : nullptr;
				if (!pose) return;

				pose->ResetPose();
				pose->ClearIKCorrections();

				int32 nBones = pose->BoneCount();
				for (int32 i = 0; i < nBones && i < (int32)boneAngles.size(); i++)
				{
					const auto& a = boneAngles[(size_t)i];
					if (fabsf(a.pitchDeg) < 1.0e-4f && fabsf(a.yawDeg) < 1.0e-4f && fabsf(a.rollDeg) < 1.0e-4f)
					{
						continue;
					}

					Matrix4x4 rLocal = ComposeLocalBoneRotation(localAxes, a.pitchDeg, a.yawDeg, a.rollDeg);
					pose->SetRotation(i, rLocal);
				}
				skeleton->MarkPaletteStale();

				for (int32 i = 0; i < appendageCount; i++)
				{
					auto appSkel = API::ForISkeletonComponent::Get(appendageIds[i]);
					auto* appPose = appSkel ? appSkel->DollPose() : nullptr;
					if (appPose && !appendageMaps[i].empty())
					{
						appPose->ResetPose();
						appPose->ClearIKCorrections();
						IK::FollowLeaderPose(*pose, *appPose, ArrayInternal<int32>{ appendageMaps[i].data(), appendageMaps[i].size() });
						appSkel->MarkPaletteStale();
					}
				}

				RebuildBonesMesh();
				RebuildSceneList();
			}

			void SetRodMaterial(IRodTesselator& rod, RGBAb colour)
			{
				auto mat = MaterialVertexData::Untextured(colour, 0.25f);
				rod.SetMaterialBottom(mat);
				rod.SetMaterialMiddle(mat);
				rod.SetMaterialTop(mat);
			}

			void EmitRod(IRodTesselator& rod, IMeshBuilder& mb, cr_m4x4 frame)
			{
				rod.TransformVertices(frame);
				VertexTriangle t;
				while (rod.PopNextTriangle(t))
				{
					mb.AddTriangleEx(t);
				}
			}

			void AddJointBall(IRodTesselator& rod, IMeshBuilder& mb, cr_vec3 pos, float radius, RGBAb colour)
			{
				Matrix4x4 frame = Matrix4x4::Translate(pos);
				rod.Clear();
				rod.UseSmoothNormals();
				SetRodMaterial(rod, colour);
				rod.SetOrigin(Vec3{ 0.0f, 0.0f, -radius });
				rod.AddSphere(Metres{ radius }, 4, 6);
				EmitRod(rod, mb, frame);
			}

			void AddBoneRod(IRodTesselator& rod, IMeshBuilder& mb, cr_vec3 a, cr_vec3 b, bool isSelected)
			{
				Matrix4x4 frame;
				float length = 0.0f;
				if (!Maths::TryGetFrameAlong(a, b, 0.001f, frame, length)) return;

				float radius = clamp(BONE_RADIUS_FRACTION * length, BONE_MIN_RADIUS, BONE_MAX_RADIUS);
				float ball = JOINT_RADIUS_FRACTION * radius;

				rod.Clear();
				rod.UseFaceNormals();
				rod.SetTubeCaps(false, false);
				rod.SetOrigin(Vec3{ 0.0f, 0.0f, 0.0f });
				SetRodMaterial(rod, isSelected ? SELECTED_BONE_COLOUR : GROUP_BONE_COLOUR);
				rod.AddTube(Metres{ BONE_WIDEST_FRACTION * length }, Metres{ 0.0f }, Metres{ radius }, 4);
				rod.AddTube(Metres{ (1.0f - BONE_WIDEST_FRACTION) * length }, Metres{ radius }, Metres{ 0.0f }, 4);
				EmitRod(rod, mb, frame);

				AddJointBall(rod, mb, a, ball, isSelected ? SELECTED_JOINT_COLOUR : GROUP_JOINT_COLOUR);
			}

			Vec3 BoneWorldPos(const Skinning::ISkeletonPose& pose, int32 boneIndex) const
			{
				Matrix4x4 bw = pose.GetBoneWorld(boneIndex);
				return TransformPoint(dollModelMatrix, Vec3{ bw.row0.w, bw.row1.w, bw.row2.w });
			}

			Vec3 ModelWorldForward() const
			{
				Vec3 modelFwd = NormalizeOr(config.doll.modelForward, Vec3{ 1.0f, 0.0f, 0.0f });
				Vec3 worldFwd = TransformDirection(dollModelMatrix, modelFwd);
				return NormalizeOr(Vec3{ worldFwd.x, worldFwd.y, 0.0f }, Vec3{ 1.0f, 0.0f, 0.0f });
			}

			void BuildForwardArrowMesh()
			{
				if (!isActive)
				{
					Deprecate(forwardArrowId);
					return;
				}

				Vec3 fwd = ModelWorldForward();
				constexpr float ARROW_Z = 0.008f;
				constexpr float SHAFT_LENGTH = 0.72f;
				constexpr float HEAD_LENGTH = 0.20f;
				constexpr float SHAFT_RADIUS = 0.010f;
				constexpr float HEAD_RADIUS = 0.036f;
				constexpr float ORIGIN_RADIUS = 0.016f;

				Vec3 start{ 0.0f, 0.0f, ARROW_Z };
				Vec3 shaftEnd = start + fwd * SHAFT_LENGTH;
				Vec3 tip = shaftEnd + fwd * HEAD_LENGTH;

				auto& mb = platform.graphics.meshes;
				auto& rod = platform.tesselators.rod;
				mb.Begin(to_fstring(FORWARD_ARROW_MESH));

				AddJointBall(rod, mb, start, ORIGIN_RADIUS, FORWARD_ARROW_COLOUR);

				Matrix4x4 frame;
				float segLen = 0.0f;
				if (Maths::TryGetFrameAlong(start, shaftEnd, 0.001f, frame, segLen))
				{
					rod.Clear();
					rod.UseSmoothNormals();
					rod.SetTubeCaps(true, true);
					rod.SetOrigin(Vec3{ 0.0f, 0.0f, 0.0f });
					SetRodMaterial(rod, FORWARD_ARROW_COLOUR);
					rod.AddTube(Metres{ segLen }, Metres{ SHAFT_RADIUS }, Metres{ SHAFT_RADIUS }, 8);
					EmitRod(rod, mb, frame);
				}

				if (Maths::TryGetFrameAlong(shaftEnd, tip, 0.001f, frame, segLen))
				{
					rod.Clear();
					rod.UseFaceNormals();
					rod.SetTubeCaps(true, false);
					rod.SetOrigin(Vec3{ 0.0f, 0.0f, 0.0f });
					SetRodMaterial(rod, FORWARD_ARROW_TIP_COLOUR);
					rod.AddTube(Metres{ segLen }, Metres{ HEAD_RADIUS }, Metres{ 0.0f }, 8);
					EmitRod(rod, mb, frame);
				}

				mb.End(true, false);
				mb.SetShadowCasting(to_fstring(FORWARD_ARROW_MESH), false);

				if (!forwardArrowId || !platform.world.ECS.IsActive(forwardArrowId))
				{
					forwardArrowId = CreateBodyEntity(FORWARD_ARROW_MESH);
				}
			}

			void RebuildBonesMesh()
			{
				if (!isActive || !hasDoll || !showBones)
				{
					Deprecate(bonesId);
					return;
				}

				auto skeleton = API::ForISkeletonComponent::Get(bodyId);
				auto* pose = skeleton ? skeleton->DollPose() : nullptr;
				if (!pose)
				{
					Deprecate(bonesId);
					return;
				}

				const auto& g = groupBones[(int32)activeGroup];
				if (g.empty())
				{
					Deprecate(bonesId);
					return;
				}

				int32 selectedBone = CurrentBoneIndex();
				int32 nBones = pose->BoneCount();

				auto& mb = platform.graphics.meshes;
				auto& rod = platform.tesselators.rod;
				mb.Begin(to_fstring(POSE_BONES_MESH));

				// Draw only the isolated bone group so the group is clearly isolated
				for (int32 b : g)
				{
					Vec3 p = BoneWorldPos(*pose, b);
					bool isSel = (b == selectedBone);

					// Find a child in the same group (or any non-zero-length child) to draw a bone rod toward
					bool drewRod = false;
					for (int32 c = 0; c < nBones; c++)
					{
						if (boneParents[(size_t)c] == b && ContainsInt(g, c))
						{
							Vec3 cp = BoneWorldPos(*pose, c);
							if (Length(cp - p) > 0.002f)
							{
								AddBoneRod(rod, mb, p, cp, isSel);
								drewRod = true;
							}
						}
					}

					if (!drewRod)
					{
						// Leaf bone in this group: draw a short marker rod from parent or a joint sphere at its origin
						float ballRadius = (activeGroup == EPoseBoneGroup::LeftHand || activeGroup == EPoseBoneGroup::RightHand ||
							activeGroup == EPoseBoneGroup::LeftToes || activeGroup == EPoseBoneGroup::RightToes) ? 0.006f : 0.014f;
						AddJointBall(rod, mb, p, isSel ? ballRadius * 1.35f : ballRadius, isSel ? SELECTED_JOINT_COLOUR : GROUP_JOINT_COLOUR);
					}
				}

				mb.End(true, false);
				mb.SetShadowCasting(to_fstring(POSE_BONES_MESH), false);

				if (!bonesId || !platform.world.ECS.IsActive(bonesId))
				{
					bonesId = CreateBodyEntity(POSE_BONES_MESH);
				}
			}

			void RebuildSceneList()
			{
				if (!isActive) return;
				auto& sb = platform.graphics.scene.Builder();
				sb.Clear();
				if (floorId) sb.AddStatics(floorId);
				if (forwardArrowId) sb.AddDynamicObject(forwardArrowId);
				if (bodyId) sb.AddDynamicObject(bodyId);
				for (int32 i = 0; i < appendageCount; i++)
				{
					if (appendageIds[i]) sb.AddDynamicObject(appendageIds[i]);
				}
				if (bonesId) sb.AddDynamicObject(bonesId);
			}

			void AimCameraAt(cr_vec3 target, float distance)
			{
				focusPoint = target;
				Radians yaw = (26_degrees).ToRadians();
				Radians pitch = (8_degrees).ToRadians();
				cameraEye = focusPoint + Vec3{ distance * Cos(pitch) * Cos(yaw), distance * Cos(pitch) * Sin(yaw), distance * Sin(pitch) };
				Radians lookYaw{ 0 };
				Radians lookPitch{ 0 };
				Maths::Kinematics::GetYawPitchInFrame(focusPoint - cameraEye, Vec3{ 1, 0, 0 }, Vec3{ 0, 0, 1 }, OUT lookYaw, OUT lookPitch);
				viewYaw = Maths::WrapToFullTurn(Degrees(lookYaw));
				viewPitch = Degrees{ clamp(Degrees(lookPitch).degrees, -FREE_PITCH_LIMIT, FREE_PITCH_LIMIT) };
				isViewPlaced = true;
			}

			void PlaceDefaultView()
			{
				AimCameraAt(Vec3{ 0.0f, 0.0f, 0.92f }, 2.35f);
			}

			void UpdateCamera()
			{
				if (!isViewPlaced) PlaceDefaultView();
				Vec3 forward = ViewForward();
				Vec3 right = NormalizeOr(Cross(forward, Vec3{ 0, 0, 1 }), Vec3{ 0, -1, 0 });
				Vec3 up = Cross(right, forward);
				Vec3 back = -forward;

				Matrix4x4 rotation = Matrix4x4::Identity();
				rotation.row0 = Vec4{ right.x, up.x, back.x, 0.0f };
				rotation.row1 = Vec4{ right.y, up.y, back.y, 0.0f };
				rotation.row2 = Vec4{ right.z, up.z, back.z, 0.0f };

				Quat q;
				Matrix4x4::GetRotationQuat(rotation, q);

				auto& camera = platform.graphics.camera;
				camera.SetRHProjection(config.stage.cameraFov, CAMERA_NEAR_PLANE, CAMERA_FAR_PLANE);
				camera.SetPosition(cameraEye);
				camera.SetOrientation(q);
			}

			void SetLights()
			{
				auto& sb = platform.graphics.scene.Builder();
				sb.ClearLights();
				sb.SetClearColour(0.05f, 0.06f, 0.08f, 1.0f);

				auto& li = config.lighting;
				Vec3 centre{ 0.0f, 0.0f, 0.95f };
				auto placeLight = [&](Degrees az, Degrees el, float dist)
				{
					Radians a = az.ToRadians(), e = el.ToRadians();
					return centre + Vec3{ dist * Cos(e) * Cos(a), dist * Cos(e) * Sin(a), dist * Sin(e) };
				};

				LightSpec key{};
				key.position = placeLight(li.keyAzimuth, li.keyElevation, 3.8f);
				key.direction = NormalizeOr(centre - key.position, Vec3{ 0, 0, -1 });
				key.fov = 45_degrees;
				key.diffuse = RGBA(li.keyIntensity, li.keyIntensity * 0.95f, li.keyIntensity * 0.88f, 1.0f);
				key.ambience = RGBA(0.55f, 0.58f, 0.65f, 0.5f);
				key.cutoffAngle = 42_degrees;
				key.cutoffPower = 8.0f;
				key.attenuation = -0.4f;
				key.nearPlane = Metres{ 0.3f };
				key.farPlane = Metres{ 12.0f };
				key.fogConstant = -0.02f;
				key.shadowFudge = 1.0f;

				bool isKeyOn = li.keyIntensity > 0;
				sb.SetLight(key, 0);
				sb.SetLightPriority(0, 100);
				sb.SetLightShadows(0, isKeyOn);
				sb.SetLightEnabled(0, isKeyOn);

				auto spot = [&](int32 slot, Degrees az, Degrees el, float dist, RGBA tint, float intensity, int32 priority)
				{
					SpotlightSpec spec{};
					spec.position = placeLight(az, el, dist);
					spec.direction = centre - spec.position;
					spec.colour = tint;
					spec.intensity = intensity;
					spec.range = 10.0f;
					spec.attenuation = 0.02f;
					spec.innerAngle = 32_degrees;
					spec.outerAngle = 58_degrees;
					spec.priority = priority;
					spec.castsShadows = false;
					sb.SetSpotlight(spec, slot);
					sb.SetLightEnabled(slot, intensity > 0);
				};

				spot(1, Degrees{ -(li.keyAzimuth.degrees + 20.0f) }, 16_degrees, 3.4f, RGBA(0.75f, 0.84f, 1.0f, 1.0f), max(li.fillIntensity, 0.8f), 50);
				spot(2, Degrees{ -145.0f }, 30_degrees, 3.4f, RGBA(1.0f, 0.96f, 0.92f, 1.0f), max(li.rimIntensity, 0.7f), 40);
			}

			void EnsurePoseDirectories()
			{
				cstr folders[3] = { USER_POSE_FOLDER_MODELS, USER_POSE_FOLDER_POSES, USER_POSE_FOLDER_USER };
				for (int32 i = 0; i < 3; i++)
				{
					WideFilePath dirPath;
					platform.os.installation.ConvertPingPathToSysPath(folders[i], OUT dirPath);
					if (!IO::IsDirectory(dirPath))
					{
						IO::CreateDirectoryFolder(dirPath);
					}
				}
			}

			void LoadPoseFile()
			{
				savedPoses.clear();
				selectedSavedIndex = -1;

				try
				{
					WideFilePath sysPath;
					platform.os.installation.ConvertPingPathToSysPath(USER_POSE_PING, OUT sysPath);
					if (!IO::IsFileExistant(sysPath))
					{
						return;
					}

					OS::LoadSXMLBySysPath(sysPath, [this](const ISEXMLDirectiveList& top)
					{
						for (size_t i = 0; i < top.NumberOfDirectives(); i++)
						{
							auto& root = top[i];
							if (!EqI(root.FQName(), "UserPoses")) continue;

							for (size_t p = 0; p < root.NumberOfChildren(); p++)
							{
								auto& pd = root.GetChild(p);
								if (!EqI(pd.FQName(), "Pose")) continue;

								SavedPose sp;
								if (const auto* nameAttr = pd.FindAttributeByName("Name"))
								{
									sp.name = TrimString(AsString(nameAttr->Value()).c_str());
								}
								if (const auto* groupAttr = pd.FindAttributeByName("Group"))
								{
									EPoseBoneGroup parsed = EPoseBoneGroup::FullBody;
									if (TryParsePoseBoneGroup(AsString(groupAttr->Value()).c_str(), OUT parsed))
									{
										sp.group = parsed;
									}
								}
								sp.restrictToGroup = ParseBoolAttr(pd, "RestrictToGroup", false);

								for (size_t c = 0; c < pd.NumberOfChildren(); c++)
								{
									auto& bd = pd.GetChild(c);
									if (!EqI(bd.FQName(), "Bone")) continue;
									const auto* bnAttr = bd.FindAttributeByName("Name");
									if (!bnAttr) continue;
									SavedBoneAngle ba;
									ba.boneName = TrimString(AsString(bnAttr->Value()).c_str());
									if (ba.boneName.length() == 0) continue;
									ba.pitchDeg = ParseFloatAttr(bd, "Pitch", 0.0f);
									ba.yawDeg = ParseFloatAttr(bd, "Yaw", 0.0f);
									ba.rollDeg = ParseFloatAttr(bd, "Roll", 0.0f);
									sp.bones.push_back(ba);
								}

								if (sp.name.length() > 0)
								{
									savedPoses.push_back(sp);
								}
							}
						}
					});
				}
				catch (IException& ex)
				{
					char msg[512];
					SafeFormat(msg, "Pose load error: %s", ex.Message());
					statusText = msg;
				}
			}

			bool WritePoseFile(OUT char* errBuf, size_t errCap)
			{
				try
				{
					EnsurePoseDirectories();
					WideFilePath sysPath;
					platform.os.installation.ConvertPingPathToSysPath(USER_POSE_PING, OUT sysPath);

					OS::SaveSXMLBySysPath(sysPath, false, [this](ISEXMLBuilder& b)
					{
						b.AddDirective("UserPoses");
						b.AddAtomicAttribute("Version", 1);

						for (const auto& sp : savedPoses)
						{
							b.AddDirective("Pose");
							b.AddStringLiteral("Name", sp.name.c_str());
							b.AddAtomicAttribute("Group", PoseBoneGroupName(sp.group));
							b.AddAtomicAttribute("RestrictToGroup", sp.restrictToGroup ? "true" : "false");

							for (const auto& ba : sp.bones)
							{
								b.AddDirective("Bone");
								b.AddStringLiteral("Name", ba.boneName.c_str());
								AppendNumber(b, "Pitch", ba.pitchDeg);
								AppendNumber(b, "Yaw", ba.yawDeg);
								AppendNumber(b, "Roll", ba.rollDeg);
								b.CloseDirective();
							}

							b.CloseDirective();
						}

						b.CloseDirective();
						b.ValidateClosed();
					});
					return true;
				}
				catch (IException& ex)
				{
					if (errBuf && errCap > 0) SafeFormat(errBuf, errCap, "%s", ex.Message());
					return false;
				}
			}

			void RestoreDefaultLimits()
			{
				for (size_t i = 0; i < boneLimits.size() && i < boneRoles.size(); i++)
				{
					boneLimits[i] = LimitsForRole(boneRoles[i]);
				}
			}

			void ApplyPendingCapture()
			{
				if (!pendingCapture.active) return;
				int32 nBones = (int32)boneAngles.size();
				int32 srcCount = (int32)pendingCapture.boneWorldRot.size();
				if (nBones <= 0 || srcCount <= 0)
				{
					pendingCapture.active = false;
					return;
				}

				// Only capture bones exposed in the 10 Key Frames groups (body, limbs, hands, toes, head/neck; never face or folded helper bones)
				std::vector<uint8> isPosedBone((size_t)nBones, 0);
				for (int32 g = 0; g < (int32)EPoseBoneGroup::Count; g++)
				{
					for (int32 b : groupBones[g])
					{
						if (b >= 0 && b < nBones) isPosedBone[(size_t)b] = 1;
					}
				}

				RestoreDefaultLimits();
				for (auto& a : boneAngles) a = BonePoseAngles{};

				int32 capturedCount = 0;
				int32 widenedCount = 0;
				int32 limitCount = min(nBones, srcCount);
				for (int32 i = 0; i < limitCount; i++)
				{
					if (!isPosedBone[(size_t)i]) continue;

					// Walk up to nearest posed ancestor (or -1 if none, e.g. pelvis under unposed root)
					int32 anc = boneParents[(size_t)i];
					int32 guard = 0;
					while (anc >= 0 && anc < limitCount && !isPosedBone[(size_t)anc] && guard++ < nBones)
					{
						anc = boneParents[(size_t)anc];
					}

					const Matrix4x4& Wi = pendingCapture.boneWorldRot[(size_t)i];
					const Matrix4x4& Bi = pendingCapture.bindWorldRot[(size_t)i];
					Matrix4x4 rLocal = Matrix4x4::Identity();
					if (anc >= 0 && anc < limitCount)
					{
						const Matrix4x4& Wa = pendingCapture.boneWorldRot[(size_t)anc];
						const Matrix4x4& Ba = pendingCapture.bindWorldRot[(size_t)anc];
						rLocal = Transpose3x3(Bi) * (Ba * (Transpose3x3(Wa) * Wi));
					}
					else
					{
						rLocal = Transpose3x3(Bi) * Wi;
					}

					BonePoseAngles a = ExtractLocalPitchYawRoll(rLocal, localAxes);
					boneAngles[(size_t)i] = a;
					if (WidenLimitsForAngle(boneLimits[(size_t)i], a)) widenedCount++;
					if (fabsf(a.pitchDeg) >= 1.0e-3f || fabsf(a.yawDeg) >= 1.0e-3f || fabsf(a.rollDeg) >= 1.0e-3f)
					{
						capturedCount++;
					}
				}

				selectedSavedIndex = -1;
				poseName = GenerateNextPoseName();

				char msg[256] = {};
				cstr src = pendingCapture.sourceLabel.length() > 0 ? pendingCapture.sourceLabel.c_str() : "stage";
				if (widenedCount > 0)
				{
					SafeFormat(msg, "Captured from %s (%d bones, %d limits widened)", src, capturedCount, widenedCount);
				}
				else
				{
					SafeFormat(msg, "Captured from %s (%d bones)", src, capturedCount);
				}
				statusText = msg;
				pendingCapture.active = false;
			}

			void ApplySavedPose(int32 index)
			{
				if (index < 0 || index >= (int32)savedPoses.size()) return;
				selectedSavedIndex = index;
				const auto& sp = savedPoses[(size_t)index];
				poseName = sp.name;
				activeGroup = sp.group;
				selectedInGroup = 0;
				restrictToGroup = sp.restrictToGroup;

				RestoreDefaultLimits();
				for (auto& a : boneAngles) a = BonePoseAngles{};

				for (const auto& ba : sp.bones)
				{
					for (size_t i = 0; i < boneNames.size(); i++)
					{
						if (EqI(boneNames[i].c_str(), ba.boneName.c_str()))
						{
							boneAngles[i].pitchDeg = clamp(ba.pitchDeg, -180.0f, 180.0f);
							boneAngles[i].yawDeg = clamp(ba.yawDeg, -180.0f, 180.0f);
							boneAngles[i].rollDeg = clamp(ba.rollDeg, -180.0f, 180.0f);
							WidenLimitsForAngle(boneLimits[i], boneAngles[i]);
							break;
						}
					}
				}

				ApplyPoseToSkeleton();
				char msg[256];
				SafeFormat(msg, "Loaded pose '%s' (%d bones)", sp.name.c_str(), (int32)sp.bones.size());
				statusText = msg;
			}

			HString GenerateNextPoseName() const
			{
				for (int32 n = 1; n <= 999; n++)
				{
					char candidate[64];
					SafeFormat(candidate, "Pose_%03d", n);
					bool exists = false;
					for (const auto& sp : savedPoses)
					{
						if (EqI(sp.name.c_str(), candidate))
						{
							exists = true;
							break;
						}
					}
					if (!exists) return HString(candidate);
				}
				return HString("Pose");
			}

			int32 CountModifiedBones() const
			{
				int32 count = 0;
				for (const auto& a : boneAngles)
				{
					if (fabsf(a.pitchDeg) >= 1.0e-3f || fabsf(a.yawDeg) >= 1.0e-3f || fabsf(a.rollDeg) >= 1.0e-3f)
					{
						count++;
					}
				}
				return count;
			}

			// ---- Hand poses of the Key Frames editor: the selected hand's fingers and thumb set to a grip round a 1 cm cylinder, or to a flat palm ----

			static constexpr int32 MAX_POSE_FINGERS = 5;
			static constexpr int32 MAX_POSE_PHALANGES = 4;

			struct PoseFingerChain
			{
				int32 bones[MAX_POSE_PHALANGES] = { -1, -1, -1, -1 };
				int32 count = 0;
				Vec3 flexLocal[MAX_POSE_PHALANGES] = { Vec3{ 1, 0, 0 }, Vec3{ 1, 0, 0 }, Vec3{ 1, 0, 0 }, Vec3{ 1, 0, 0 } }; // Each phalanx's flexion axis in its own bind space
				Vec3 tipLocal{ 0, 0, 0 }; // The tip of the last phalanx in the last bone's own bind space
			};

			static Vec3 RotateVector(const Matrix4x4& r, cr_vec3 v)
			{
				return Vec3{ r.row0.x * v.x + r.row0.y * v.y + r.row0.z * v.z, r.row1.x * v.x + r.row1.y * v.y + r.row1.z * v.z, r.row2.x * v.x + r.row2.y * v.y + r.row2.z * v.z };
			}

			// Reads the bone names of one chain, separated by spaces, commas or tabs, up to a semicolon or the end, and returns the position after it
			static cstr ParsePoseFingerChain(cstr p, ArrayInternal<Geometry::Bone> bones, PoseFingerChain& chain)
			{
				chain.count = 0;
				while (*p && *p != ';')
				{
					while (*p == ' ' || *p == ',' || *p == '\t') p++;
					cstr start = p;
					while (*p && *p != ' ' && *p != ',' && *p != '\t' && *p != ';') p++;
					size_t len = (size_t)(p - start);
					if (len > 0 && len < 128 && chain.count < MAX_POSE_PHALANGES)
					{
						char token[128];
						memcpy(token, start, len);
						token[len] = 0;
						int32 idx = FindBoneByName(bones, token);
						if (idx >= 0) chain.bones[chain.count++] = idx;
					}
				}
				if (*p == ';') p++;
				return p;
			}

			// Turns bone b and its descendants, as posed so far, about the bone's origin by the model space rotation turn
			void TurnPosedBone(int32 b, const Matrix4x4& turn, std::vector<Matrix4x4>& posedR, std::vector<Vec3>& posedO) const
			{
				int32 nBones = (int32)posedR.size();
				Vec3 pivot = posedO[(size_t)b];
				for (int32 d = 0; d < nBones; d++)
				{
					bool isSelf = d == b;
					int32 cur = boneParents[(size_t)d];
					int32 guard = 0;
					while (!isSelf && cur >= 0 && cur < nBones && guard++ < nBones)
					{
						if (cur == b) { isSelf = true; break; }
						cur = boneParents[(size_t)cur];
					}
					if (!isSelf) continue;
					posedR[(size_t)d] = turn * posedR[(size_t)d];
					if (d != b) posedO[(size_t)d] = pivot + RotateVector(turn, posedO[(size_t)d] - pivot);
				}
			}

			// The far end of phalanx j of the chain as posed: the origin of the next bone, or the tip of the last
			Vec3 PosedPhalanxEnd(const PoseFingerChain& c, int32 j, const std::vector<Matrix4x4>& posedR, const std::vector<Vec3>& posedO) const
			{
				if (j + 1 < c.count) return posedO[(size_t)c.bones[j + 1]];
				int32 last = c.bones[c.count - 1];
				return posedO[(size_t)last] + RotateVector(posedR[(size_t)last], c.tipLocal);
			}

			// Turns bone b the shortest way so that the direction fromDir, as posed, points along toDir
			void AlignPosedDirection(int32 b, cr_vec3 fromDir, cr_vec3 toDir, std::vector<Matrix4x4>& posedR, std::vector<Vec3>& posedO) const
			{
				Vec3 u{ 0, 0, 0 };
				Vec3 v{ 0, 0, 0 };
				if (!TryNormalize(fromDir, u) || !TryNormalize(toDir, v)) return;
				Vec3 axis{ 0, 0, 0 };
				float angle = acosf(clamp(Dot(u, v), -1.0f, 1.0f));
				if (angle < 1.0e-5f) return;
				if (!TryNormalize(Cross(u, v), axis))
				{
					// Opposite directions: turn half a circle about any axis across u
					Vec3 helper = fabsf(u.z) < 0.9f ? Vec3{ 0, 0, 1 } : Vec3{ 1, 0, 0 };
					if (!TryNormalize(Cross(u, helper), axis)) return;
				}
				TurnPosedBone(b, RotationAboutAxis(axis, Radians{ angle }), posedR, posedO);
			}

			// Sets the finger and thumb bones of the left (handIndex 0) or right (1) hand to a hand pose, as Key Frames pitch/yaw/roll.
			// gripCylinder: each joint closes about its flexion axis until its phalanx, a capsule of the finger radius, touches a cylinder 1 cm in diameter
			// whose axis is perpendicular to the lower arm and lies across the palm, on the palm side, as a rod held in the hand. The thumb first swings across the palm.
			// Otherwise the flat palm: every finger and thumb joint is straightened, and each finger and the thumb laid along the finger direction,
			// in the plane of the palm, so the fingers lie close together and the thumb is extended beside them rather than out to the side
			void SetHandPose(int32 handIndex, bool gripCylinder) override
			{
				if (!hasDoll || handIndex < 0 || handIndex > 1) return;
				auto skeleton = API::ForISkeletonComponent::Get(bodyId);
				auto* pose = skeleton ? skeleton->DollPose() : nullptr;
				if (!pose) return;

				int32 nBones = pose->BoneCount();
				if (nBones <= 0 || (int32)boneAngles.size() < nBones) return;

				auto& doll = config.doll;
				auto& h = doll.weaponRig.hands[handIndex];

				std::vector<int32> armChain;
				ArrayInternal<Geometry::Bone> skelBones{ nullptr, 0 };
				{
					auto* subModel = skeleton->DollSubModel();
					if (!subModel) return;
					skelBones = subModel->GetBoneArray();
					ParseChain(skelBones, (handIndex == 0 ? doll.leftArm : doll.rightArm).c_str(), armChain);
				}
				if (armChain.size() < 2)
				{
					statusText = "The doll has no arm chain for this hand";
					return;
				}
				int32 handBone = armChain.back();
				int32 forearmBone = armChain[armChain.size() - 2];

				auto bones = skelBones;
				PoseFingerChain fingers[MAX_POSE_FINGERS];
				int32 fingerCount = 0;
				PoseFingerChain thumb;
				bool hasThumb = false;
				if (h.isDefined)
				{
					cstr cursor = h.fingers.c_str();
					while (*cursor && fingerCount < MAX_POSE_FINGERS)
					{
						PoseFingerChain chain;
						cursor = ParsePoseFingerChain(cursor, bones, chain);
						if (chain.count > 0) fingers[fingerCount++] = chain;
					}
					if (h.thumb.length() > 0)
					{
						ParsePoseFingerChain(h.thumb.c_str(), bones, thumb);
						hasThumb = thumb.count > 0;
					}
				}
				if (fingerCount < 1)
				{
					statusText = "The doll file gives no finger chains (WeaponHand Fingers) for this hand";
					return;
				}

				std::vector<Matrix4x4> bindR((size_t)nBones, Matrix4x4::Identity());
				std::vector<Vec3> bindO((size_t)nBones, Vec3{ 0, 0, 0 });
				for (int32 i = 0; i < nBones; i++)
				{
					bindR[(size_t)i] = ExtractPureRotation(pose->GetBindWorld(i));
					bindO[(size_t)i] = pose->BindOrigin(i);
				}

				// The palm frame from the finger bones at the bind pose, as the weapon grips build it
				const PoseFingerChain& first = fingers[0];
				const PoseFingerChain& last = fingers[fingerCount - 1];
				const PoseFingerChain& middle = fingers[fingerCount >= 3 ? 1 : 0];
				Vec3 indexBase = bindO[(size_t)first.bones[0]];
				Vec3 littleBase = bindO[(size_t)last.bones[0]];
				Vec3 middleBase = bindO[(size_t)middle.bones[0]];
				Vec3 middleNext = middle.count > 1 ? bindO[(size_t)middle.bones[1]] : middleBase + (middleBase - bindO[(size_t)handBone]);

				Vec3 knuckleLine{ 1, 0, 0 };
				if (fingerCount < 2 || !TryNormalize(littleBase - indexBase, knuckleLine))
				{
					Vec3 palmInModel = RotateVector(bindR[(size_t)handBone], h.palmNormal);
					if (!TryNormalize(Cross(middleNext - middleBase, palmInModel), knuckleLine))
					{
						statusText = "The finger bones of this hand do not give a palm frame";
						return;
					}
				}

				Vec3 along = middleNext - middleBase;
				along = along - knuckleLine * Dot(along, knuckleLine);
				Vec3 fingerDirection{ 0, 0, 0 };
				if (!TryNormalize(along, fingerDirection))
				{
					statusText = "The finger bones of this hand do not give a finger direction";
					return;
				}

				// Which face is the palm: the configured PalmNormal, else the side the fingers bend to at rest
				Vec3 palmNormal = Cross(knuckleLine, fingerDirection);
				Vec3 palmInModel = RotateVector(bindR[(size_t)handBone], h.palmNormal);
				float side = Dot(palmNormal, palmInModel);
				if (fabsf(side) < 0.1f * Length(palmInModel))
				{
					Vec3 middleEnd = bindO[(size_t)middle.bones[middle.count - 1]];
					side = Dot(palmNormal, middleEnd - middleBase - fingerDirection * Dot(middleEnd - middleBase, fingerDirection));
				}
				if (side < 0.0f) palmNormal = palmNormal * -1.0f;

				// The tips of the last phalanges, and each phalanx's bind-pose flexion axis, in their own bone space
				auto setChainGeometry = [&](PoseFingerChain& c)
				{
					int32 lastBone = c.bones[c.count - 1];
					Vec3 lastO = bindO[(size_t)lastBone];
					Vec3 before = c.count > 1 ? bindO[(size_t)c.bones[c.count - 2]] : bindO[(size_t)handBone];
					Vec3 tipModel = (lastO - before) * h.tipLength;
					c.tipLocal = RotateVector(Transpose3x3(bindR[(size_t)lastBone]), tipModel);

					for (int32 j = 0; j < c.count; j++)
					{
						int32 b = c.bones[j];
						Vec3 o = bindO[(size_t)b];
						Vec3 end = j + 1 < c.count ? bindO[(size_t)c.bones[j + 1]] : o + tipModel;
						// Turning about (phalanx x palm normal) at the bind pose moves the far end towards the palm
						Vec3 axis{ 0, 0, 0 };
						if (!TryNormalize(Cross(end - o, palmNormal), axis)) axis = knuckleLine;
						Vec3 axisLocal = RotateVector(Transpose3x3(bindR[(size_t)b]), axis);
						c.flexLocal[j] = NormalizeOr(axisLocal, Vec3{ 1, 0, 0 });
					}
				};
				for (int32 f = 0; f < fingerCount; f++) setChainGeometry(fingers[f]);
				if (hasThumb) setChainGeometry(thumb);

				std::vector<Matrix4x4> posedR = bindR;
				std::vector<Vec3> posedO = bindO;

				if (gripCylinder)
				{
					constexpr float CYLINDER_RADIUS = 0.005f; // 1 cm diameter

					// The cylinder axis is perpendicular to the lower arm and lies across the palm
					Vec3 lowerArm{ 0, 0, 0 };
					Vec3 cylinderAxis{ 0, 0, 0 };
					if (!TryNormalize(bindO[(size_t)handBone] - bindO[(size_t)forearmBone], lowerArm) || !TryNormalize(Cross(lowerArm, palmNormal), cylinderAxis))
					{
						cylinderAxis = knuckleLine;
					}
					if (Dot(cylinderAxis, knuckleLine) < 0.0f) cylinderAxis = cylinderAxis * -1.0f;

					// Under the middle of the palm, the grip inset towards the wrist from the knuckles, and the palm depth plus the cylinder radius off the palm
					Vec3 knuckleMiddle = fingerCount >= 2 ? (indexBase + littleBase) * 0.5f : indexBase;
					Vec3 cylinderPoint = knuckleMiddle - fingerDirection * h.gripInset + palmNormal * (h.palmDepth + CYLINDER_RADIUS);

					auto closeChain = [&](PoseFingerChain& c, const Degrees (&limits)[3], bool isThumb)
					{
						for (int32 j = 0; j < c.count; j++)
						{
							int32 bone = c.bones[j];
							Vec3 o = posedO[(size_t)bone];
							Vec3 end = PosedPhalanxEnd(c, j, posedR, posedO);

							Vec3 axis{ 0, 0, 0 };
							if (isThumb)
							{
								Vec3 onAxis = cylinderPoint + cylinderAxis * Dot(o - cylinderPoint, cylinderAxis);
								if (!TryNormalize(Cross(end - o, onAxis - o), axis)) continue;
							}
							else
							{
								// Rotate the bind-pose flexion axis with the phalanx so later joints keep curling towards the palm past 90 degrees
								axis = RotateVector(posedR[(size_t)bone], c.flexLocal[j]);
								if (!TryNormalize(axis, axis)) continue;
							}

							Maths::Kinematics::HingeCylinderProblem problem;
							problem.pivot = o;
							problem.unitAxis = axis;
							problem.segmentStart = o + (end - o) * 0.25f; // The knuckle itself is inside the palm, which the cylinder lies against
							problem.segmentEnd = end;
							problem.segmentRadius = h.fingerRadius;
							problem.cylinderPoint = cylinderPoint;
							problem.cylinderDirection = cylinderAxis;
							problem.cylinderRadius = CYLINDER_RADIUS;
							problem.minRadians = 0;
							problem.maxRadians = Radians(limits[j < 3 ? j : 2]).radians;
							auto solution = Maths::Kinematics::SolveHingeTouchingCylinder(problem);
							if (solution.radians > 0 && (!isThumb || solution.touches))
							{
								TurnPosedBone(bone, RotationAboutAxis(axis, Radians{ solution.radians }), posedR, posedO);
							}
						}
					};

					for (int32 f = 0; f < fingerCount; f++)
					{
						closeChain(fingers[f], h.fingerFlex, false);
					}

					if (hasThumb)
					{
						// Swing the base of the thumb across the palm, so the thumb runs round the cylinder rather than along it
						int32 root = thumb.bones[0];
						Vec3 o = posedO[(size_t)root];
						Vec3 tip = PosedPhalanxEnd(thumb, thumb.count - 1, posedR, posedO);
						Vec3 u{ 0, 0, 0 };
						Vec3 round{ 0, 0, 0 };
						Vec3 axis{ 0, 0, 0 };
						if (TryNormalize(tip - o, u) && TryNormalize(u - cylinderAxis * Dot(u, cylinderAxis), round) && TryNormalize(Cross(u, round), axis))
						{
							float angle = min(acosf(clamp(Dot(u, round), -1.0f, 1.0f)), Radians(h.thumbOpposition).radians);
							Vec3 swung = Maths::Kinematics::RotatePointAboutAxis(tip, o, axis, angle);
							Vec3 lineA = cylinderPoint - cylinderAxis * 10.0f;
							Vec3 lineB = cylinderPoint + cylinderAxis * 10.0f;
							float before = Maths::Kinematics::GetDistanceFromPointToSegment(tip, lineA, lineB);
							float after = Maths::Kinematics::GetDistanceFromPointToSegment(swung, lineA, lineB);
							if (after <= before + 0.001f && angle > 0.0f)
							{
								TurnPosedBone(root, RotationAboutAxis(axis, Radians{ angle }), posedR, posedO);
							}
						}
						closeChain(thumb, h.thumbFlex, true);
					}
				}
				else
				{
					auto straightenChain = [&](PoseFingerChain& c)
					{
						Vec3 previousDir{ 0, 0, 0 };
						for (int32 j = 0; j < c.count; j++)
						{
							int32 bone = c.bones[j];
							Vec3 o = posedO[(size_t)bone];
							Vec3 dir = PosedPhalanxEnd(c, j, posedR, posedO) - o;
							Vec3 desired = previousDir;
							if (j == 0)
							{
								// The root phalanx laid along the finger direction, in the plane of the palm, so the fingers are not left splayed
								// as they are at the bind pose, and the thumb does not stay out to the side
								desired = fingerDirection;
							}
							AlignPosedDirection(bone, dir, desired, posedR, posedO);
							previousDir = PosedPhalanxEnd(c, j, posedR, posedO) - posedO[(size_t)bone];
						}
					};
					for (int32 f = 0; f < fingerCount; f++) straightenChain(fingers[f]);
					if (hasThumb) straightenChain(thumb);
				}

				// Posed world rotations to Key Frames angles, each bone relative to its nearest posed ancestor, as a capture does
				std::vector<uint8> isPosedBone((size_t)nBones, 0);
				for (int32 g = 0; g < (int32)EPoseBoneGroup::Count; g++)
				{
					for (int32 b : groupBones[g])
					{
						if (b >= 0 && b < nBones) isPosedBone[(size_t)b] = 1;
					}
				}

				int32 widenedCount = 0;
				auto storeChain = [&](const PoseFingerChain& c)
				{
					for (int32 j = 0; j < c.count; j++)
					{
						int32 i = c.bones[j];
						int32 anc = boneParents[(size_t)i];
						int32 guard = 0;
						while (anc >= 0 && anc < nBones && !isPosedBone[(size_t)anc] && guard++ < nBones)
						{
							anc = boneParents[(size_t)anc];
						}

						const Matrix4x4& Wi = posedR[(size_t)i];
						const Matrix4x4& Bi = bindR[(size_t)i];
						Matrix4x4 rLocal = Matrix4x4::Identity();
						if (anc >= 0 && anc < nBones)
						{
							const Matrix4x4& Wa = posedR[(size_t)anc];
							const Matrix4x4& Ba = bindR[(size_t)anc];
							rLocal = Transpose3x3(Bi) * (Ba * (Transpose3x3(Wa) * Wi));
						}
						else
						{
							rLocal = Transpose3x3(Bi) * Wi;
						}

						BonePoseAngles a = ExtractLocalPitchYawRoll(rLocal, localAxes);
						boneAngles[(size_t)i] = a;
						if (WidenLimitsForAngle(boneLimits[(size_t)i], a)) widenedCount++;
					}
				};
				// Clear earlier angles on descendants of the hand (such as metacarpals) so the bind-based solve is not skewed by them
				for (int32 d = 0; d < nBones; d++)
				{
					if (d == handBone) continue;
					int32 cur = boneParents[(size_t)d];
					int32 guard = 0;
					while (cur >= 0 && cur < nBones && guard++ < nBones)
					{
						if (cur == handBone)
						{
							boneAngles[(size_t)d] = BonePoseAngles{};
							break;
						}
						cur = boneParents[(size_t)cur];
					}
				}
				for (int32 f = 0; f < fingerCount; f++) storeChain(fingers[f]);
				if (hasThumb) storeChain(thumb);

				ApplyPoseToSkeleton();

				char msg[200];
				SafeFormat(msg, "%s hand: %s%s", handIndex == 0 ? "Left" : "Right", gripCylinder ? "grip round a 1 cm cylinder" : "flat palm, fingers straightened", widenedCount > 0 ? " (limits widened)" : "");
				statusText = msg;
			}


		public:
			PoseStage(Platform& _platform) : platform(_platform)
			{
			}

			~PoseStage()
			{
				Deactivate();
			}

			void Build(const AnimatrixConfig& _config) override
			{
				config = _config;
				LoadPoseFile();
				if (isActive)
				{
					CreateDoll();
					RebuildSceneList();
					SetLights();
					UpdateCamera();
				}
			}

			void Activate() override
			{
				Deprecate(floorId);
				isActive = true;

				BuildFloorMesh();
				floorId = CreateBodyEntity(FLOOR_MESH);
				BuildForwardArrowMesh();

				LoadPoseFile();
				CreateDoll();
				RebuildSceneList();
				PlaceDefaultView();
				SetLights();
				UpdateCamera();
			}

			void Deactivate() override
			{
				if (!isActive) return;
				DestroyDoll();
				Deprecate(forwardArrowId);
				Deprecate(floorId);
				isActive = false;
				isViewPlaced = false;
			}

			bool IsActive() const override { return isActive; }

			void Update(Seconds dt) override
			{
				UNUSED(dt);
				if (!isActive) return;
				UpdateCamera();
			}

			void SetBoneGroup(EPoseBoneGroup group) override
			{
				int32 g = clamp((int32)group, 0, (int32)EPoseBoneGroup::Count - 1);
				if ((EPoseBoneGroup)g == activeGroup) return;
				activeGroup = (EPoseBoneGroup)g;
				selectedInGroup = 0;
				RebuildBonesMesh();
				RebuildSceneList();
			}

			void CycleBone(int32 delta) override
			{
				const auto& g = groupBones[(int32)activeGroup];
				if (g.empty()) return;
				int32 n = (int32)g.size();
				selectedInGroup = (selectedInGroup + delta) % n;
				if (selectedInGroup < 0) selectedInGroup += n;
				RebuildBonesMesh();
				RebuildSceneList();
			}

			void SetSelectedBonePitch(float degrees) override
			{
				int32 b = CurrentBoneIndex();
				if (b < 0 || b >= (int32)boneAngles.size()) return;
				const auto& lim = boneLimits[(size_t)b];
				boneAngles[(size_t)b].pitchDeg = clamp(degrees, lim.minPitch, lim.maxPitch);
				ApplyPoseToSkeleton();
			}

			void SetSelectedBoneYaw(float degrees) override
			{
				int32 b = CurrentBoneIndex();
				if (b < 0 || b >= (int32)boneAngles.size()) return;
				const auto& lim = boneLimits[(size_t)b];
				boneAngles[(size_t)b].yawDeg = clamp(degrees, lim.minYaw, lim.maxYaw);
				ApplyPoseToSkeleton();
			}

			void SetSelectedBoneRoll(float degrees) override
			{
				int32 b = CurrentBoneIndex();
				if (b < 0 || b >= (int32)boneAngles.size()) return;
				const auto& lim = boneLimits[(size_t)b];
				boneAngles[(size_t)b].rollDeg = clamp(degrees, lim.minRoll, lim.maxRoll);
				ApplyPoseToSkeleton();
			}

			void ResetSelectedBone() override
			{
				int32 b = CurrentBoneIndex();
				if (b < 0 || b >= (int32)boneAngles.size()) return;
				boneAngles[(size_t)b] = BonePoseAngles{};
				ApplyPoseToSkeleton();
			}

			void ResetGroupBones() override
			{
				const auto& g = groupBones[(int32)activeGroup];
				for (int32 b : g)
				{
					if (b >= 0 && b < (int32)boneAngles.size())
					{
						boneAngles[(size_t)b] = BonePoseAngles{};
					}
				}
				ApplyPoseToSkeleton();
			}

			void ResetAllBones() override
			{
				RestoreDefaultLimits();
				for (auto& a : boneAngles) a = BonePoseAngles{};
				ApplyPoseToSkeleton();
			}

			void SetRestrictToGroup(bool restrict) override
			{
				restrictToGroup = restrict;
			}

			void SetShowBones(bool show) override
			{
				if (showBones == show) return;
				showBones = show;
				RebuildBonesMesh();
				RebuildSceneList();
			}

			void SetBodyTranslucent(bool translucent) override
			{
				if (bodyTranslucent == translucent) return;
				bodyTranslucent = translucent;
				ApplyBodyTransparency();
			}

			void SetPoseName(cstr name) override
			{
				poseName = TrimString(name);
			}

			void NewPose() override
			{
				RestoreDefaultLimits();
				for (auto& a : boneAngles) a = BonePoseAngles{};
				selectedSavedIndex = -1;
				poseName = GenerateNextPoseName();
				ApplyPoseToSkeleton();
				char msg[128];
				SafeFormat(msg, "New pose '%s'", poseName.c_str());
				statusText = msg;
			}

			void CycleSavedPose(int32 delta) override
			{
				if (savedPoses.empty())
				{
					statusText = "No saved poses in user-pose.sexml";
					return;
				}
				int32 n = (int32)savedPoses.size();
				int32 next = selectedSavedIndex < 0 ? (delta >= 0 ? 0 : n - 1) : ((selectedSavedIndex + delta) % n);
				if (next < 0) next += n;
				ApplySavedPose(next);
			}

			bool SaveCurrentPose(cstr explicitName, OUT char* outStatus, size_t outStatusCapacity) override
			{
				HString targetName = TrimString(explicitName);
				if (targetName.length() == 0) targetName = TrimString(poseName.c_str());
				if (targetName.length() == 0) targetName = GenerateNextPoseName();
				poseName = targetName;

				SavedPose sp;
				sp.name = targetName;
				sp.group = activeGroup;
				sp.restrictToGroup = restrictToGroup;

				const auto& g = groupBones[(int32)activeGroup];
				for (size_t i = 0; i < boneAngles.size() && i < boneNames.size(); i++)
				{
					const auto& a = boneAngles[i];
					if (fabsf(a.pitchDeg) < 1.0e-3f && fabsf(a.yawDeg) < 1.0e-3f && fabsf(a.rollDeg) < 1.0e-3f)
					{
						continue;
					}
					if (restrictToGroup && !ContainsInt(g, (int32)i))
					{
						continue;
					}
					SavedBoneAngle ba;
					ba.boneName = boneNames[i];
					ba.pitchDeg = a.pitchDeg;
					ba.yawDeg = a.yawDeg;
					ba.rollDeg = a.rollDeg;
					sp.bones.push_back(ba);
				}

				int32 existingIndex = -1;
				for (size_t i = 0; i < savedPoses.size(); i++)
				{
					if (EqI(savedPoses[i].name.c_str(), sp.name.c_str()))
					{
						existingIndex = (int32)i;
						break;
					}
				}

				if (existingIndex >= 0)
				{
					savedPoses[(size_t)existingIndex] = sp;
					selectedSavedIndex = existingIndex;
				}
				else
				{
					selectedSavedIndex = (int32)savedPoses.size();
					savedPoses.push_back(sp);
				}

				char err[256] = {};
				if (!WritePoseFile(OUT err, sizeof(err)))
				{
					char msg[320];
					SafeFormat(msg, "Save failed: %s", err);
					statusText = msg;
					if (outStatus && outStatusCapacity > 0) SafeFormat(outStatus, outStatusCapacity, "%s", msg);
					return false;
				}

				char msg[320];
				SafeFormat(msg, "Saved '%s' (%d bones%s) to content/models/poses/user/user-pose.sexml",
					sp.name.c_str(), (int32)sp.bones.size(), sp.restrictToGroup ? ", group-only" : "");
				statusText = msg;
				if (outStatus && outStatusCapacity > 0) SafeFormat(outStatus, outStatusCapacity, "%s", msg);
				return true;
			}

			bool DeleteSelectedPose(OUT char* outStatus, size_t outStatusCapacity) override
			{
				if (selectedSavedIndex < 0 || selectedSavedIndex >= (int32)savedPoses.size())
				{
					cstr msg = "No saved pose selected to delete";
					statusText = msg;
					if (outStatus && outStatusCapacity > 0) SafeFormat(outStatus, outStatusCapacity, "%s", msg);
					return false;
				}

				HString removedName = savedPoses[(size_t)selectedSavedIndex].name;
				savedPoses.erase(savedPoses.begin() + selectedSavedIndex);
				if (savedPoses.empty()) selectedSavedIndex = -1;
				else if (selectedSavedIndex >= (int32)savedPoses.size()) selectedSavedIndex = (int32)savedPoses.size() - 1;

				char err[256] = {};
				if (!WritePoseFile(OUT err, sizeof(err)))
				{
					char msg[320];
					SafeFormat(msg, "Delete failed: %s", err);
					statusText = msg;
					if (outStatus && outStatusCapacity > 0) SafeFormat(outStatus, outStatusCapacity, "%s", msg);
					return false;
				}

				char msg[256];
				SafeFormat(msg, "Deleted pose '%s'", removedName.c_str());
				statusText = msg;
				if (outStatus && outStatusCapacity > 0) SafeFormat(outStatus, outStatusCapacity, "%s", msg);
				return true;
			}

			bool CaptureFromPose(const Skinning::ISkeletonPose& srcPose, cstr sourceLabel, OUT char* outStatus, size_t outStatusCapacity) override
			{
				int32 nBones = srcPose.BoneCount();
				if (nBones <= 0)
				{
					cstr msg = "Capture failed: source skeleton has no bones";
					statusText = msg;
					if (outStatus && outStatusCapacity > 0) SafeFormat(outStatus, outStatusCapacity, "%s", msg);
					return false;
				}

				pendingCapture.active = true;
				pendingCapture.sourceLabel = sourceLabel ? sourceLabel : "stage";
				pendingCapture.boneWorldRot.resize((size_t)nBones);
				pendingCapture.bindWorldRot.resize((size_t)nBones);
				for (int32 i = 0; i < nBones; i++)
				{
					pendingCapture.boneWorldRot[(size_t)i] = ExtractPureRotation(srcPose.GetBoneWorld(i));
					pendingCapture.bindWorldRot[(size_t)i] = ExtractPureRotation(srcPose.GetBindWorld(i));
				}

				if (hasDoll)
				{
					ApplyPendingCapture();
					ApplyPoseToSkeleton();
					if (outStatus && outStatusCapacity > 0) SafeFormat(outStatus, outStatusCapacity, "%s", statusText.c_str());
				}
				else
				{
					char msg[160] = {};
					SafeFormat(msg, "Captured pose from %s", pendingCapture.sourceLabel.c_str());
					statusText = msg;
					if (outStatus && outStatusCapacity > 0) SafeFormat(outStatus, outStatusCapacity, "%s", msg);
				}
				return true;
			}

			void FocusActiveGroup() override
			{
				if (!isActive || !hasDoll) return;
				auto skeleton = API::ForISkeletonComponent::Get(bodyId);
				auto* pose = skeleton ? skeleton->DollPose() : nullptr;
				const auto& g = groupBones[(int32)activeGroup];
				if (!pose || g.empty())
				{
					PlaceDefaultView();
					UpdateCamera();
					return;
				}

				Vec3 lo{ 1.0e9f, 1.0e9f, 1.0e9f };
				Vec3 hi{ -1.0e9f, -1.0e9f, -1.0e9f };
				for (int32 b : g)
				{
					Vec3 p = BoneWorldPos(*pose, b);
					lo.x = min(lo.x, p.x); lo.y = min(lo.y, p.y); lo.z = min(lo.z, p.z);
					hi.x = max(hi.x, p.x); hi.y = max(hi.y, p.y); hi.z = max(hi.z, p.z);
				}

				Vec3 centre = (lo + hi) * 0.5f;
				float span = Length(hi - lo);
				float dist = clamp(span * 2.0f + 0.35f, 0.42f, 2.5f);
				AimCameraAt(centre, dist);
				UpdateCamera();
			}

			void ResetView() override
			{
				PlaceDefaultView();
				if (isActive) UpdateCamera();
			}

			void MoveView(float forward, float right, float up, float metresPerSecond, float realSeconds) override
			{
				if (!isActive || realSeconds <= 0) return;
				Vec3 look = ViewForward();
				Vec3 side = NormalizeOr(Cross(look, Vec3{ 0, 0, 1 }), Vec3{ 0, -1, 0 });
				Vec3 step = look * forward + side * right + Vec3{ 0, 0, up };
				float len = Length(step);
				if (len > 1.0f) step = step * (1.0f / len);
				cameraEye = cameraEye + step * (metresPerSecond * realSeconds);
				UpdateCamera();
			}

			void DragView(int32 dx, int32 dy) override
			{
				if (!isActive) return;
				viewYaw = Maths::WrapToFullTurn(Degrees{ viewYaw.degrees - dx * DRAG_DEGREES_PER_PIXEL });
				viewPitch = Degrees{ clamp(viewPitch.degrees - dy * DRAG_DEGREES_PER_PIXEL, -FREE_PITCH_LIMIT, FREE_PITCH_LIMIT) };
				UpdateCamera();
			}

			void RotateViewBy(Degrees yaw) override
			{
				if (!isActive) return;
				viewYaw = Maths::WrapToFullTurn(Degrees{ viewYaw.degrees + yaw.degrees });
				UpdateCamera();
			}

			void ZoomBy(int32 clicks) override
			{
				if (!isActive || clicks == 0) return;
				cameraEye = cameraEye + ViewForward() * (clicks * ZOOM_STEP_METRES);
				UpdateCamera();
			}

			bool ClickAt(Vec2i cursor) override
			{
				if (!isActive || !hasDoll) return false;
				const auto& g = groupBones[(int32)activeGroup];
				if (g.empty()) return false;

				auto skeleton = API::ForISkeletonComponent::Get(bodyId);
				auto* pose = skeleton ? skeleton->DollPose() : nullptr;
				if (!pose) return false;

				GuiMetrics metrics;
				platform.graphics.renderer.GetGuiMetrics(metrics);
				if (metrics.screenSpan.x <= 0 || metrics.screenSpan.y <= 0) return false;
				UpdateCamera();

				Vec2 frustum;
				frustum.x = 2.0f * (cursor.x + 0.5f) / (float)metrics.screenSpan.x - 1.0f;
				frustum.y = 1.0f - 2.0f * (cursor.y + 0.5f) / (float)metrics.screenSpan.y;
				Vec3 rayOrigin{ 0, 0, 0 };
				Vec3 rayDir{ 1, 0, 0 };
				platform.graphics.camera.GetPosition(OUT rayOrigin);
				platform.graphics.camera.GetPixelDirection(frustum, OUT rayDir);
				rayDir = NormalizeOr(rayDir, Vec3{ 1, 0, 0 });

				float maxHitRadius = (activeGroup == EPoseBoneGroup::LeftHand || activeGroup == EPoseBoneGroup::RightHand ||
					activeGroup == EPoseBoneGroup::LeftToes || activeGroup == EPoseBoneGroup::RightToes) ? 0.025f : 0.055f;
				float bestDistSq = maxHitRadius * maxHitRadius;
				int32 bestIdx = -1;
				int32 nBones = pose->BoneCount();

				for (size_t gi = 0; gi < g.size(); gi++)
				{
					int32 b = g[gi];
					Vec3 a = BoneWorldPos(*pose, b);
					bool testedSegment = false;
					for (int32 c = 0; c < nBones; c++)
					{
						if (boneParents[(size_t)c] == b && ContainsInt(g, c))
						{
							Vec3 cp = BoneWorldPos(*pose, c);
							float t = 0.0f;
							float dSq = RaySegmentDistanceSq(rayOrigin, rayDir, a, cp, OUT t);
							if (dSq < bestDistSq)
							{
								bestDistSq = dSq;
								bestIdx = (int32)gi;
							}
							testedSegment = true;
						}
					}
					if (!testedSegment)
					{
						float t = 0.0f;
						float dSq = RaySegmentDistanceSq(rayOrigin, rayDir, a, a + Vec3{ 0.0f, 0.0f, 0.001f }, OUT t);
						if (dSq < bestDistSq)
						{
							bestDistSq = dSq;
							bestIdx = (int32)gi;
						}
					}
				}

				if (bestIdx >= 0)
				{
					selectedInGroup = bestIdx;
					RebuildBonesMesh();
					RebuildSceneList();
					return true;
				}
				return false;
			}

			void GetTelemetry(OUT PoseStageTelemetry& t) const override
			{
				t = PoseStageTelemetry();
				t.group = activeGroup;
				const auto& g = groupBones[(int32)activeGroup];
				t.groupBoneCount = (int32)g.size();
				t.selectedBoneIndexInGroup = g.empty() ? -1 : clamp(selectedInGroup, 0, (int32)g.size() - 1);

				int32 b = CurrentBoneIndex();
				if (b >= 0 && b < (int32)boneNames.size())
				{
					t.selectedBoneName = boneNames[(size_t)b];
					t.pitchDeg = boneAngles[(size_t)b].pitchDeg;
					t.yawDeg = boneAngles[(size_t)b].yawDeg;
					t.rollDeg = boneAngles[(size_t)b].rollDeg;
					t.minPitchDeg = boneLimits[(size_t)b].minPitch;
					t.maxPitchDeg = boneLimits[(size_t)b].maxPitch;
					t.minYawDeg = boneLimits[(size_t)b].minYaw;
					t.maxYawDeg = boneLimits[(size_t)b].maxYaw;
					t.minRollDeg = boneLimits[(size_t)b].minRoll;
					t.maxRollDeg = boneLimits[(size_t)b].maxRoll;
				}

				t.restrictToGroup = restrictToGroup;
				t.showBones = showBones;
				t.bodyTranslucent = bodyTranslucent;
				t.modelForward = ModelWorldForward();
				t.poseName = poseName;
				t.savedPoseCount = (int32)savedPoses.size();
				t.selectedSavedPoseIndex = selectedSavedIndex;
				if (selectedSavedIndex >= 0 && selectedSavedIndex < (int32)savedPoses.size())
				{
					t.selectedSavedPoseName = savedPoses[(size_t)selectedSavedIndex].name;
				}
				t.modifiedBoneCount = CountModifiedBones();
				t.statusText = statusText;
			}

			void Free() override
			{
				delete this;
			}
		};
	}

	PoseLocalAxes DetectPoseLocalAxes(const Dolls::Skinning::ISkeletonPose& pose, cr_vec3 modelForward)
	{
		PoseLocalAxes result;
		int32 nBones = pose.BoneCount();
		if (nBones <= 0) return result;

		Vec3 fwd = NormalizeOr(modelForward, Vec3{ 1.0f, 0.0f, 0.0f });
		Vec3 up{ 0.0f, 0.0f, 1.0f };
		Vec3 modelPitchAxis = NormalizeOr(Cross(fwd, up), Vec3{ 0.0f, -1.0f, 0.0f });

		std::vector<Matrix4x4> bindR((size_t)nBones, Matrix4x4::Identity());
		for (int32 i = 0; i < nBones; i++)
		{
			bindR[(size_t)i] = ExtractPureRotation(pose.GetBindWorld(i));
		}

		int32 longVotes[3] = { 0, 0, 0 };
		for (int32 i = 0; i < nBones; i++)
		{
			int32 p = pose.Parent(i);
			if (p < 0 || p >= nBones) continue;
			Vec3 worldOff = pose.BindOrigin(i) - pose.BindOrigin(p);
			float dist = Length(worldOff);
			if (dist <= 0.01f) continue;

			Vec3 d = worldOff * (1.0f / dist);
			const Matrix4x4& pr = bindR[(size_t)p];
			float ax[3] = {
				fabsf(Dot(RotationColumn(pr, 0), d)),
				fabsf(Dot(RotationColumn(pr, 1), d)),
				fabsf(Dot(RotationColumn(pr, 2), d))
			};
			int32 best = (ax[0] >= ax[1] && ax[0] >= ax[2]) ? 0 : (ax[1] >= ax[2] ? 1 : 2);
			if (ax[best] > 0.85f)
			{
				longVotes[best]++;
			}
		}

		int32 yawIdx = 1;
		if (longVotes[0] > 0 || longVotes[1] > 0 || longVotes[2] > 0)
		{
			yawIdx = (longVotes[0] >= longVotes[1] && longVotes[0] >= longVotes[2]) ? 0 : (longVotes[1] >= longVotes[2] ? 1 : 2);
		}

		int32 rem[2] = { 0, 0 };
		int32 remCount = 0;
		for (int32 k = 0; k < 3; k++)
		{
			if (k != yawIdx && remCount < 2)
			{
				rem[remCount++] = k;
			}
		}

		float score0 = 0.0f;
		float score1 = 0.0f;
		float fallback0 = 0.0f;
		float fallback1 = 0.0f;
		float totalW = 0.0f;
		for (int32 i = 0; i < nBones; i++)
		{
			const Matrix4x4& r = bindR[(size_t)i];
			Vec3 cYaw = RotationColumn(r, yawIdx);
			Vec3 cA = RotationColumn(r, rem[0]);
			Vec3 cB = RotationColumn(r, rem[1]);
			float sA = fabsf(Dot(cA, modelPitchAxis)) + fabsf(Dot(cB, fwd));
			float sB = fabsf(Dot(cB, modelPitchAxis)) + fabsf(Dot(cA, fwd));
			float w = fabsf(Dot(cYaw, up));
			totalW += w;
			score0 += w * sA;
			score1 += w * sB;
			fallback0 += sA;
			fallback1 += sB;
		}

		bool pickFirst = (totalW > 1.0e-3f) ? (score0 >= score1) : (fallback0 >= fallback1);
		int32 pitchIdx = pickFirst ? rem[0] : rem[1];
		int32 rollIdx = pickFirst ? rem[1] : rem[0];

		result.pitchAxis = LocalAxisVector(pitchIdx);
		result.yawAxis = LocalAxisVector(yawIdx);
		result.rollAxis = LocalAxisVector(rollIdx);
		return result;
	}

	Matrix4x4 ComposeLocalBoneRotation(const PoseLocalAxes& axes, float pitchDeg, float yawDeg, float rollDeg)
	{
		if (fabsf(pitchDeg) < 1.0e-4f && fabsf(yawDeg) < 1.0e-4f && fabsf(rollDeg) < 1.0e-4f)
		{
			return Matrix4x4::Identity();
		}
		Matrix4x4 rPitch = RotationAboutAxis(axes.pitchAxis, Degrees{ pitchDeg }.ToRadians());
		Matrix4x4 rYaw = RotationAboutAxis(axes.yawAxis, Degrees{ yawDeg }.ToRadians());
		Matrix4x4 rRoll = RotationAboutAxis(axes.rollAxis, Degrees{ rollDeg }.ToRadians());
		return rPitch * (rRoll * rYaw);
	}

	Matrix4x4 MirrorLocalBoneRotation(
		const Dolls::Skinning::ISkeletonPose& pose,
		int32 srcBone,
		int32 dstBone,
		const Matrix4x4& srcLocalRotation,
		cr_vec3 mirrorNormal)
	{
		Vec3 n = NormalizeOr(mirrorNormal, Vec3{ 0.0f, -1.0f, 0.0f });
		Matrix4x4 S = Matrix4x4::Identity();
		S.row0 = Vec4{ 1.0f - 2.0f * n.x * n.x, -2.0f * n.x * n.y, -2.0f * n.x * n.z, 0.0f };
		S.row1 = Vec4{ -2.0f * n.y * n.x, 1.0f - 2.0f * n.y * n.y, -2.0f * n.y * n.z, 0.0f };
		S.row2 = Vec4{ -2.0f * n.z * n.x, -2.0f * n.z * n.y, 1.0f - 2.0f * n.z * n.z, 0.0f };

		Matrix4x4 bindRSrc = ExtractPureRotation(pose.GetBindWorld(srcBone));
		Matrix4x4 rModelSrc = bindRSrc * (srcLocalRotation * Transpose3x3(bindRSrc));
		Matrix4x4 rModelMir = S * (rModelSrc * S);
		Matrix4x4 bindRDst = ExtractPureRotation(pose.GetBindWorld(dstBone));
		return Transpose3x3(bindRDst) * (rModelMir * bindRDst);
	}

	IPoseStage* CreatePoseStage(Platform& platform)
	{
		return new PoseStage(platform);
	}
}
