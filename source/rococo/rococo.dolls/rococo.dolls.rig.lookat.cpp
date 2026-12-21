#include "rococo.dolls.rig.internal.h"
#include <vector>
#include <math.h>
#include <string.h>

// The look-at and the eyes of the doll rig (IDollLookAt, IDollEyes). See rococo.dolls.rig.internal.h

namespace Rococo::Dolls::IK
{
	namespace
	{
		struct RigLookAtComponent final : IRigLookAtComponent
		{
			IRigCore& core;

			std::vector<BoneIndex> lookChain;
			std::vector<BoneIndex> eyes;
			LookAtSettings lookSettings;
			Vec3 lookTarget{ 0, 0, 0 };
			float lookGoalWeight = 0;
			float lookWeight = 0;
			YawPitch lookSmoothed{ 0, 0 };
			bool hasLookSmoothed = false;

			// The eyes: each holds its own smoothed direction, yaw and pitch in the body's frame, and the gaze jumps by a shared saccade offset
			EyeSettings eyeSettings;
			std::vector<YawPitch> eyeSmoothed;
			bool hasEyeSmoothed = false;
			YawPitch saccadeOffset{ 0, 0 };
			float saccadeClock = 0;
			float saccadeWait = 0;
			uint32 saccadeIndex = 0;
			explicit RigLookAtComponent(IRigCore& coreRef) : core(coreRef)
			{
			}

			void Free() override
			{
				delete this;
			}

			void EaseWeight(float dt) override
			{
				lookWeight = EaseTowards(lookWeight, lookGoalWeight, lookSettings.blendRate, dt);
			}

			bool IsActive() const override
			{
				return lookGoalWeight > 0 || lookWeight > 0;
			}

			void ClearSmoothing() override
			{
				hasLookSmoothed = false;
			}

			int32 LookChainCount() const override
			{
				return (int32)lookChain.size();
			}

			BoneIndex LookChainBone(int32 index) const override
			{
				return lookChain[(size_t)index];
			}

			int32 EyeBoneCount() const override
			{
				return (int32)eyes.size();
			}

			BoneIndex EyeBone(int32 index) const override
			{
				return eyes[(size_t)index];
			}

			void SetLookAtBones(cstr chainBones, cstr eyeBones)
			{
				std::vector<BoneIndex> chain, newEyes;
				chain.resize((size_t)core.ParseBoneList("IDollRig.SetLookAtBones", chainBones));
				for (int32 i = 0; i < (int32)chain.size(); i++) chain[i] = core.ParsedBone(i);
				newEyes.resize((size_t)core.ParseBoneList("IDollRig.SetLookAtBones", eyeBones));
				for (int32 i = 0; i < (int32)newEyes.size(); i++) newEyes[i] = core.ParsedBone(i);

				for (size_t i = 1; i < chain.size(); i++)
				{
					if (!core.IsDescendant(chain[i], chain[i - 1]))
					{
						Throw(0, "IDollRig.SetLookAtBones: in '%s' bone '%s' is not a descendant of '%s'", chainBones, core.BoneName(chain[i]), core.BoneName(chain[i - 1]));
					}
				}

				lookChain = chain;
				eyes = newEyes;
				hasEyeSmoothed = false;
				core.UpdateGuessedForward();
			}

			void SetEyeBones(cstr eyeBones)
			{
				std::vector<BoneIndex> newEyes;
				newEyes.resize((size_t)core.ParseBoneList("IDollRig.SetEyeBones", eyeBones));
				for (int32 i = 0; i < (int32)newEyes.size(); i++) newEyes[i] = core.ParsedBone(i);
				eyes = newEyes;
				hasEyeSmoothed = false;
				core.UpdateGuessedForward();
			}

			static void CheckEyeRange(cstr name, float value, float lo, float hi)
			{
				if (!isfinite(value) || value < lo || value > hi)
				{
					Throw(0, "IDollRig.SetEyeSettings: %s was %g. It has to be from %g to %g", name, value, lo, hi);
				}
			}

			void SetEyeSettings(const EyeSettings& settings)
			{
				CheckEyeRange("maxYaw", settings.maxYaw.degrees, 0, 89.0f);
				CheckEyeRange("maxPitch", settings.maxPitch.degrees, 0, 89.0f);
				CheckEyeRange("trackRate", settings.trackRate, 0, 1000.0f);
				CheckEyeRange("saccadeSeconds", settings.saccadeSeconds, 0.05f, 60.0f);
				CheckEyeRange("saccadeAmplitude", settings.saccadeAmplitude.degrees, 0, 10.0f);
				eyeSettings = settings;
				lookSettings.eyeYawLimit = settings.maxYaw.degrees;
				lookSettings.eyePitchLimit = settings.maxPitch.degrees;
				if (settings.saccadeAmplitude.degrees == 0)
				{
					saccadeOffset = YawPitch{ 0, 0 };
				}
			}

			const EyeSettings& GetEyeSettings() const
			{
				return eyeSettings;
			}

			void SetLookAt(cr_vec3 worldTarget, float weight)
			{
				if (!IsFinite(worldTarget))
				{
					Throw(0, "IDollRig.SetLookAt: the target was not finite");
				}

				if (lookChain.empty() && eyes.empty())
				{
					Throw(0, "IDollRig.SetLookAt: the rig has no look-at bones. Give it the look-at chain and the eyes with SetLookAtBones");
				}
				lookTarget = worldTarget;
				lookGoalWeight = Clamp01(weight);
			}

			void ClearLookAt()
			{
				lookGoalWeight = 0;
			}

			void SetLookAtSettings(const LookAtSettings& settings)
			{
				lookSettings = settings;
				eyeSettings.maxYaw = Degrees{ settings.eyeYawLimit };
				eyeSettings.maxPitch = Degrees{ settings.eyePitchLimit };
			}

			const LookAtSettings& GetLookAtSettings() const
			{
				return lookSettings;
			}

			// Turns the bone so that the forward of the reference bone moves from its yaw and pitch to the goal, by the fraction
			void TurnTowards(BoneIndex bone, BoneIndex reference, YawPitch goal, float fraction)
			{
				Vec3 f = core.Forward(reference);
				YawPitch now = GetYawPitch(f, core.ModelForward());
				float yaw = Radians(Degrees{ WrapToHalfTurn(Degrees{ goal.yaw - now.yaw }).degrees * fraction });
				float pitch = Radians(Degrees{ (goal.pitch - now.pitch) * fraction });

				// Pitch about the horizontal right of the reference forward (positive is up), then yaw about up (positive is left), so neither disturbs the other
				Vec3 right = Cross(Horizontal(f), MODEL_UP);
				Vec3 unitRight;
				if (!TryNormalize(right, OUT unitRight, TINY))
				{
					unitRight = Cross(core.ModelForward(), MODEL_UP);
				}

				core.RotateBone(bone, RotationAboutAxis(MODEL_UP, yaw) * RotationAboutAxis(unitRight, pitch));
			}

			// A hash of the seed and an index, 0 to 1
			[[nodiscard]] static float Hash01(int32 seed, uint32 index)
			{
				uint32 h = (uint32)seed * 0x9E3779B1u ^ (index + 0x7F4A7C15u) * 0x85EBCA77u;
				h ^= h >> 15;
				h *= 0x2C1B3C6Du;
				h ^= h >> 12;
				h *= 0x297A2D39u;
				h ^= h >> 15;
				return (float)(h & 0xFFFFFF) / (float)0xFFFFFF;
			}

			// The gaze jumps to a new offset from the target every 0.6 to 1.4 saccadeSeconds, by the hash of the seed and the jump's number
			void UpdateSaccade(float dt)
			{
				const EyeSettings& es = eyeSettings;
				if (!(es.saccadeAmplitude.degrees > 0))
				{
					saccadeOffset = YawPitch{ 0, 0 };
					return;
				}

				saccadeClock += dt;
				if (saccadeClock < saccadeWait)
				{
					return;
				}

				saccadeClock = 0;
				saccadeIndex++;
				float a = es.saccadeAmplitude.degrees;
				saccadeOffset.yaw = a * (2.0f * Hash01(es.saccadeSeed, 3 * saccadeIndex) - 1.0f);
				saccadeOffset.pitch = 0.5f * a * (2.0f * Hash01(es.saccadeSeed, 3 * saccadeIndex + 1) - 1.0f);
				saccadeWait = es.saccadeSeconds * (0.6f + 0.8f * Hash01(es.saccadeSeed, 3 * saccadeIndex + 2));
			}

			void SolveLookAt(cr_m4x4 inverseModel, float dt)
			{
				core.EditReport([&](RigReport& report) { report.lookWeight = lookWeight; });

				if (!(lookWeight > 0) || (lookChain.empty() && eyes.empty()))
				{
					hasLookSmoothed = false;
					hasEyeSmoothed = false;
					return;
				}

				const LookAtSettings& ls = lookSettings;
				Vec3 target = TransformPosition(inverseModel, lookTarget);

				if (!lookChain.empty())
				{
					BoneIndex head = lookChain.back();
					Vec3 toTarget;
					if (TryNormalize(target - core.Position(head), OUT toTarget, TINY))
					{
						YawPitch goal = ClampYawPitch(GetYawPitch(toTarget, core.ModelForward()), ls.yawLimit, ls.pitchUpLimit, ls.pitchDownLimit);
						if (!hasLookSmoothed)
						{
							lookSmoothed = goal;
							hasLookSmoothed = true;
						}
						else
						{
							float f = GetEaseFraction(ls.turnRate, dt);
							lookSmoothed.yaw += WrapToHalfTurn(Degrees{ goal.yaw - lookSmoothed.yaw }).degrees * f;
							lookSmoothed.pitch += (goal.pitch - lookSmoothed.pitch) * f;
						}

						// The weight blends the animated head direction with the goal
						YawPitch animated = GetYawPitch(core.Forward(head), core.ModelForward());
						YawPitch blended{ animated.yaw + WrapToHalfTurn(Degrees{ lookSmoothed.yaw - animated.yaw }).degrees * lookWeight, animated.pitch + (lookSmoothed.pitch - animated.pitch) * lookWeight };

						// More of the turn goes to the bones nearer the head: shares 1, 2, 3 ... of the total. The last bone takes what is left, so the head reaches the goal
						float remaining = 0;
						for (size_t i = 0; i < lookChain.size(); i++) remaining += (float)(i + 1);

						for (size_t i = 0; i < lookChain.size(); i++)
						{
							float share = (float)(i + 1);
							TurnTowards(lookChain[i], head, blended, share / remaining);
							remaining -= share;
						}

						core.EditReport([&](RigReport& report) { report.lookGoal = lookSmoothed; });
					}

					core.EditReport([&](RigReport& report) { report.lookDirection = core.Forward(head); });
				}

				// Each eye aims at the target, within its limits of the forward of its parent, the head. It follows faster than the head (EyeSettings.trackRate) and holds its direction in the body's frame between frames,
				// so the gaze leads the head and stays on the target as the head turns under it. The saccade offset jumps the gaze about the target
				UpdateSaccade(dt);
				if (eyeSmoothed.size() != eyes.size())
				{
					eyeSmoothed.assign(eyes.size(), YawPitch{ 0, 0 });
					hasEyeSmoothed = false;
				}

				float eyeRate = 0;
				if (ls.turnRate > 0 && eyeSettings.trackRate > 0)
				{
					eyeRate = eyeSettings.trackRate > ls.turnRate ? eyeSettings.trackRate : ls.turnRate;
				}
				float eyeFraction = (hasEyeSmoothed && eyeRate > 0) ? GetEaseFraction(eyeRate, dt) : 1.0f;

				for (size_t k = 0; k < eyes.size(); k++)
				{
					BoneIndex eye = eyes[k];
					int32 parent = core.ParentIndex(eye);
					BoneIndex reference = parent >= 0 ? BoneIndex(parent) : eye;

					Vec3 toTarget;
					if (!TryNormalize(target - core.Position(eye), OUT toTarget, TINY))
					{
						continue;
					}

					YawPitch want = GetYawPitch(toTarget, core.ModelForward());
					YawPitch base = GetYawPitch(core.Forward(reference), core.ModelForward());
					YawPitch relative{ WrapToHalfTurn(Degrees{ want.yaw - base.yaw }).degrees + saccadeOffset.yaw, want.pitch - base.pitch + saccadeOffset.pitch };
					relative = ClampYawPitch(relative, ls.eyeYawLimit, ls.eyePitchLimit, ls.eyePitchLimit);
					YawPitch goal{ base.yaw + relative.yaw, base.pitch + relative.pitch };

					YawPitch& smoothed = eyeSmoothed[k];
					if (eyeFraction >= 1.0f)
					{
						smoothed = goal;
					}
					else
					{
						smoothed.yaw += WrapToHalfTurn(Degrees{ goal.yaw - smoothed.yaw }).degrees * eyeFraction;
						smoothed.pitch += (goal.pitch - smoothed.pitch) * eyeFraction;
					}

					// Within the limits of the head as it is now
					YawPitch held{ WrapToHalfTurn(Degrees{ smoothed.yaw - base.yaw }).degrees, smoothed.pitch - base.pitch };
					held = ClampYawPitch(held, ls.eyeYawLimit, ls.eyePitchLimit, ls.eyePitchLimit);
					smoothed = YawPitch{ base.yaw + held.yaw, base.pitch + held.pitch };

					YawPitch animated = GetYawPitch(core.Forward(eye), core.ModelForward());
					YawPitch blended{ animated.yaw + WrapToHalfTurn(Degrees{ smoothed.yaw - animated.yaw }).degrees * lookWeight, animated.pitch + (smoothed.pitch - animated.pitch) * lookWeight };
					TurnTowards(eye, eye, blended, 1.0f);

					if (k == 0)
					{
						YawPitch solved = GetYawPitch(core.Forward(eye), core.ModelForward());
						YawPitch head = GetYawPitch(core.Forward(reference), core.ModelForward());
						core.EditReport([&](RigReport& report) { report.eyeYaw = Degrees{ WrapToHalfTurn(Degrees{ solved.yaw - head.yaw }).degrees }; });
						core.EditReport([&](RigReport& report) { report.eyePitch = Degrees{ solved.pitch - head.pitch }; });
						core.EditReport([&](RigReport& report) { report.eyeDirection = core.Forward(eye); });
					}
				}
				hasEyeSmoothed = !eyes.empty();

				if (lookChain.empty() && !eyes.empty())
				{
					core.EditReport([&](RigReport& report) { report.lookDirection = core.Forward(eyes[0]); });
				}
			}
		};
	}

	IRigLookAtComponent* CreateRigLookAtComponent(IRigCore& core)
	{
		return new RigLookAtComponent(core);
	}
}
