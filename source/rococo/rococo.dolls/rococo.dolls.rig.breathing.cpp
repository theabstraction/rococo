#include "rococo.dolls.rig.internal.h"
#include <vector>
#include <math.h>
#include <string.h>

// The breathing of the doll rig (IDollBreathing). See rococo.dolls.rig.internal.h

namespace Rococo::Dolls::IK
{
	namespace
	{
		struct RigBreathingComponent final : IRigBreathingComponent
		{
			IRigCore& core;

			// Breathing: the chest bones (blank for the lean spine), the shoulder bones, the phase of the breath, 0 to 1, and the exertion the walker gives
			BreathingSettings breathingSettings;
			std::vector<BoneIndex> breathChest;
			std::vector<BoneIndex> breathShoulders;
			float breathPhase = 0;
			float exertion = 0;

			const IRigFeetQuery* feet = nullptr;
			const IRigSpineQuery* torso = nullptr;
			explicit RigBreathingComponent(IRigCore& coreRef) : core(coreRef)
			{
			}

			void Free() override
			{
				delete this;
			}

			void Connect(const IRigFeetQuery& feetQuery, const IRigSpineQuery& torsoQuery) override
			{
				feet = &feetQuery;
				torso = &torsoQuery;
			}

			void SetBreathingBones(cstr chestBones, cstr shoulderBones)
			{
				cstr fn = "IDollRig.SetBreathingBones";
				std::vector<BoneIndex> chest, shoulders;
				chest.resize((size_t)core.ParseBoneList(fn, chestBones));
				for (int32 i = 0; i < (int32)chest.size(); i++) chest[i] = core.ParsedBone(i);
				shoulders.resize((size_t)core.ParseBoneList(fn, shoulderBones));
				for (int32 i = 0; i < (int32)shoulders.size(); i++) shoulders[i] = core.ParsedBone(i);
				if (chest.size() > MAX_SPINE_BONES)
				{
					Throw(0, "%s: '%s' names %llu chest bones. The most is %d", fn, chestBones, (unsigned long long) chest.size(), (int)MAX_SPINE_BONES);
				}

				if (shoulders.size() > 4)
				{
					Throw(0, "%s: '%s' names %llu shoulder bones. The most is 4", fn, shoulderBones, (unsigned long long) shoulders.size());
				}

				for (size_t i = 1; i < chest.size(); i++)
				{
					if (!core.IsDescendant(chest[i], chest[i - 1]))
					{
						Throw(0, "%s: in '%s' bone '%s' is not a descendant of '%s'", fn, chestBones, core.BoneName(chest[i]), core.BoneName(chest[i - 1]));
					}
				}

				if (feet->Pelvis())
				{
					for (BoneIndex b : chest)
					{
						for (int32 legIndex = 0; legIndex < LEG_COUNT; legIndex++)
						{
							BoneChain2 leg = feet->Leg(legIndex);
							if (b == leg.root || core.IsDescendant(leg.root, b))
							{
								Throw(0, "%s: '%s' carries the leg from '%s', so breathing with it would undo foot planting. Give chest bones above the legs", fn, core.BoneName(b), core.BoneName(leg.root));
							}
						}
					}
				}

				breathChest = chest;
				breathShoulders = shoulders;
			}

			void SetBreathingSettings(const BreathingSettings& settings)
			{
				cstr fn = "IDollRig.SetBreathingSettings";
				auto check = [fn](cstr name, float value, float lo, float hi)
					{
						if (!isfinite(value) || value < lo || value > hi)
						{
							Throw(0, "%s: %s was %g. It has to be from %g to %g", fn, name, value, lo, hi);
						}
					};
				check("rateHz", settings.rateHz, 0.01f, 5.0f);
				check("chestPitch", settings.chestPitch.degrees, 0, 10.0f);
				check("shoulderLift", settings.shoulderLift, 0, 0.05f);
				check("exertedRateScale", settings.exertedRateScale, 1.0f, 5.0f);
				check("exertedDepthScale", settings.exertedDepthScale, 1.0f, 5.0f);
				check("exertion", settings.exertion, 0, 1.0f);
				if (!settings.enabled)
				{
					breathPhase = 0;
				}
				breathingSettings = settings;
			}

			const BreathingSettings& GetBreathingSettings() const
			{
				return breathingSettings;
			}

			void SetExertion(float value)
			{
				if (!isfinite(value))
				{
					Throw(0, "IDollRig.SetExertion: the exertion was not finite");
				}
				exertion = Clamp01(value);
			}

			[[nodiscard]] bool IsBreathing() const
			{
				return breathingSettings.enabled && (!breathChest.empty() || !breathShoulders.empty() || torso->LeanSpineCount() > 0);
			}

			// Breathing: the phase moves on at the rate of the exertion, and at the top of the breath the chest pitches back by chestPitch and the shoulders rise by shoulderLift, deeper when exerted
			void SolveBreathing(float dt)
			{
				const BreathingSettings& bs = breathingSettings;
				if (!IsBreathing())
				{
					return;
				}

				float e = exertion > bs.exertion ? exertion : bs.exertion;
				float rate = bs.rateHz * Lerp(1.0f, bs.exertedRateScale, e);
				if (dt > 0 && isfinite(dt))
				{
					breathPhase = fmodf(breathPhase + rate * dt, 1.0f);
				}

				float depth = Lerp(1.0f, bs.exertedDepthScale, e);
				float breath = 0.5f - 0.5f * cosf(2.0f * 3.14159265f * breathPhase); // 0 breathed out, 1 at the top of the breath, smooth at both
				float pitch = Radians(Degrees{ bs.chestPitch.degrees }) * depth * breath;
				float lift = bs.shoulderLift * depth * breath;

				if (!breathChest.empty())
			{
					core.TurnBones(breathChest.data(), (int32)breathChest.size(), -pitch, 0, 0);
				}
				else
				{
					BoneIndex leanSpine[MAX_SPINE_BONES];
					for (int32 i = 0; i < torso->LeanSpineCount(); i++) leanSpine[i] = torso->LeanSpineBone(i);
					core.TurnBones(leanSpine, torso->LeanSpineCount(), -pitch, 0, 0);
				}
				if (lift > 0)
				{
					for (BoneIndex b : breathShoulders)
					{
						core.TranslateBone(b, MODEL_UP * lift);
					}
				}

				core.EditReport([&](RigReport& report) { report.breathPitch = Degrees(Radians{ pitch }); });
				core.EditReport([&](RigReport& report) { report.breathLift = lift; });
				core.EditReport([&](RigReport& report) { report.breathPhase = breathPhase; });
			}
		};
	}

	IRigBreathingComponent* CreateRigBreathingComponent(IRigCore& core)
	{
		return new RigBreathingComponent(core);
	}
}
