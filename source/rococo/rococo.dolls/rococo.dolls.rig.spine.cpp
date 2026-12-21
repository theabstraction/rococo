#include "rococo.dolls.rig.internal.h"
#include <vector>
#include <math.h>
#include <string.h>

// The torso of the doll rig: the lean spine, its lean and twist, and the hip sway (IDollSpine). See rococo.dolls.rig.internal.h

namespace Rococo::Dolls::IK
{
	namespace
	{
		struct RigSpineComponent final : IRigSpineComponent
		{
			IRigCore& core;

			// The torso lean of SetBodyLean, spread over the lean spine. Radians
			std::vector<BoneIndex> leanSpine;
			float leanGoalPitch = 0, leanGoalRoll = 0;
			float leanPitch = 0, leanRoll = 0;
			float bodyTwist = 0; // SetBodyTwist, radians, applied as given
			float hipSway = 0;   // SetHipSway, metres to the doll's left, applied as given

			const IRigFeetQuery* feet = nullptr;
			const IRigReachQuery* reachRig = nullptr;
			const IRigPostureQuery* postureRig = nullptr;
			explicit RigSpineComponent(IRigCore& coreRef) : core(coreRef)
			{
			}

			void Free() override
			{
				delete this;
			}

			void Connect(const IRigFeetQuery& feetQuery, const IRigReachQuery& reach, const IRigPostureQuery& posture) override
			{
				feet = &feetQuery;
				reachRig = &reach;
				postureRig = &posture;
			}

			int32 LeanSpineCount() const override
			{
				return (int32)leanSpine.size();
			}

			BoneIndex LeanSpineBone(int32 index) const override
			{
				return leanSpine[(size_t)index];
			}

			bool IsActive() const override
			{
				return !leanSpine.empty() && (leanGoalPitch != 0 || leanGoalRoll != 0 || leanPitch != 0 || leanRoll != 0);
			}

			void SetLeanSpine(cstr spineBones)
			{
				cstr fn = "IDollRig.SetLeanSpine";
				std::vector<BoneIndex> spine;
				spine.resize((size_t)core.ParseBoneList(fn, spineBones));
				for (int32 i = 0; i < (int32)spine.size(); i++) spine[i] = core.ParsedBone(i);
				if (spine.size() > MAX_SPINE_BONES)
				{
					Throw(0, "%s: '%s' names %llu bones. The most is %d", fn, spineBones, (unsigned long long) spine.size(), (int)MAX_SPINE_BONES);
				}

				for (size_t i = 1; i < spine.size(); i++)
				{
					if (!core.IsDescendant(spine[i], spine[i - 1]))
					{
						Throw(0, "%s: in '%s' bone '%s' is not a descendant of '%s'", fn, spineBones, core.BoneName(spine[i]), core.BoneName(spine[i - 1]));
					}
				}

				if (feet->Pelvis())
				{
					for (BoneIndex b : spine)
					{
						for (int32 legIndex = 0; legIndex < LEG_COUNT; legIndex++)
						{
							BoneChain2 leg = feet->Leg(legIndex);
							if (b == leg.root || core.IsDescendant(leg.root, b))
							{
								Throw(0, "%s: '%s' carries the leg from '%s', so leaning it would undo foot planting. Give the spine bones above the legs", fn, core.BoneName(b), core.BoneName(leg.root));
							}
						}
					}
				}

				leanSpine = spine;
			}

			void SetBodyLean(Degrees pitchForward, Degrees rollLeft)
			{
				if (!isfinite(pitchForward.degrees) || !isfinite(rollLeft.degrees) || fabsf(pitchForward.degrees) > 45.0f || fabsf(rollLeft.degrees) > 45.0f)
				{
					Throw(0, "IDollRig.SetBodyLean: the pitch (%g) and roll (%g) have to be finite and within 45 degrees", pitchForward.degrees, rollLeft.degrees);
				}
				leanGoalPitch = Radians(pitchForward);
				leanGoalRoll = Radians(rollLeft);
			}

			void SetBodyTwist(Degrees yawLeft)
			{
				if (!isfinite(yawLeft.degrees) || fabsf(yawLeft.degrees) > 120.0f)
				{
					Throw(0, "IDollRig.SetBodyTwist: the yaw (%g) has to be finite and within 120 degrees", yawLeft.degrees);
				}
				bodyTwist = Radians(yawLeft);
			}

			void SetHipSway(float metresToLeft)
			{
				if (!isfinite(metresToLeft) || fabsf(metresToLeft) > 0.5f)
				{
					Throw(0, "IDollRig.SetHipSway: the sway (%g) has to be finite and within half a metre", metresToLeft);
				}
				hipSway = metresToLeft;
			}

			// Moves the pelvis and the legs hanging from it sideways by the hip sway, and the first bone of the lean spine, which carries the torso, back by as much, so the upper body stays where it was
			void SolveHipSway()
			{
				if (hipSway == 0 || !feet->Pelvis())
				{
					return;
				}

				Vec3 shift = Cross(MODEL_UP, core.ModelForward()) * hipSway;
				core.TranslateBone(feet->Pelvis(), shift);
				if (!leanSpine.empty())
				{
					core.TranslateBone(leanSpine[0], shift * -1.0f);
				}
			}

			// Leans the torso: the lean eases to its goal, and each bone of the lean spine turns by an even share, pitch about the body's left, then roll about its forward
			void SolveLean(float dt)
			{
				leanPitch = EaseTowards(leanPitch, leanGoalPitch, reachRig->Settings().blendRate, dt);
				leanRoll = EaseTowards(leanRoll, leanGoalRoll, reachRig->Settings().blendRate, dt);
				if (fabsf(leanPitch) < 1.0e-6f && leanGoalPitch == 0) leanPitch = 0;
				if (fabsf(leanRoll) < 1.0e-6f && leanGoalRoll == 0) leanRoll = 0;

				// The posture pitches the torso too, on top of the lean
				const PostureSettings& ps = postureRig->Settings();
				float posturePitch = Radians(Degrees{ postureRig->CrouchBlend() * ps.crouchSpinePitch.degrees + postureRig->SeatBlend() * ps.seatSpinePitch.degrees });

				if (leanSpine.empty() || (leanPitch == 0 && leanRoll == 0 && posturePitch == 0 && bodyTwist == 0))
				{
					return;
				}

				core.EditReport([&](RigReport& report) { report.posturePitch = Degrees(Radians{ posturePitch }); });

				Vec3 left = Cross(MODEL_UP, core.ModelForward());
				float n = (float)leanSpine.size();
				Matrix4x4 step = RotationAboutAxis(left, (leanPitch + posturePitch) / n) * RotationAboutAxis(core.ModelForward(), -leanRoll / n) * RotationAboutAxis(MODEL_UP, bodyTwist / n);
				for (BoneIndex b : leanSpine)
				{
					core.RotateBone(b, step);
				}
				core.EditReport([&](RigReport& report) { report.leanPitch = Degrees(Radians{ leanPitch }); });
				core.EditReport([&](RigReport& report) { report.leanRoll = Degrees(Radians{ leanRoll }); });
				core.EditReport([&](RigReport& report) { report.bodyTwist = Degrees(Radians{ bodyTwist }); });
			}
		};
	}

	IRigSpineComponent* CreateRigSpineComponent(IRigCore& core)
	{
		return new RigSpineComponent(core);
	}
}
