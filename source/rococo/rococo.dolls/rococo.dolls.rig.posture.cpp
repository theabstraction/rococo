#include "rococo.dolls.rig.internal.h"
#include <math.h>
#include <string.h>

// The posture of the doll rig: standing, crouching and seated (IDollPosture). See rococo.dolls.rig.internal.h

namespace Rococo::Dolls::IK
{
	namespace
	{
		struct RigPostureComponent final : IRigPostureComponent
		{
			IRigCore& core;

			// The posture of SetPosture: the eased shares of the crouch and the seat, 0 to 1
			EPosture posture = EPosture::Standing;
			PostureSettings postureSettings;
			float crouchBlend = 0;
			float seatBlend = 0;

			const IRigFeetQuery* feet = nullptr;
			explicit RigPostureComponent(IRigCore& coreRef) : core(coreRef)
			{
			}

			void Free() override
			{
				delete this;
			}

			void Connect(const IRigFeetQuery& feetQuery) override
			{
				feet = &feetQuery;
			}

			PostureSettings Settings() const override
			{
				return postureSettings;
			}

			float CrouchBlend() const override
			{
				return crouchBlend;
			}

			float SeatBlend() const override
			{
				return seatBlend;
			}

			void EasePosture(float dt) override
			{
				crouchBlend = EaseTowards(crouchBlend, posture == EPosture::Crouching ? 1.0f : 0.0f, postureSettings.blendRate, dt);
				seatBlend = EaseTowards(seatBlend, posture == EPosture::Seated ? 1.0f : 0.0f, postureSettings.blendRate, dt);
			}

			void SetPosture(EPosture value)
			{
				switch (value)
				{
				case EPosture::Standing:
				case EPosture::Crouching:
				case EPosture::Seated:
					break;
				default:
					Throw(0, "IDollRig.SetPosture: unknown posture %d", (int)value);
				}

				if (value != EPosture::Standing && (!feet->Pelvis() || !feet->Leg(0).IsValid() || !feet->Leg(1).IsValid()))
				{
					Throw(0, "IDollRig.SetPosture: the rig has no foot bones. Call SetFootBones first, as the posture lowers the pelvis and bends the legs");
				}

				posture = value;
			}

			EPosture GetPosture() const
			{
				return posture;
			}

			void SetPostureSettings(const PostureSettings& s)
			{
				auto check = [](cstr name, float value, float lo, float hi)
					{
						if (!isfinite(value) || value < lo || value > hi)
						{
							Throw(0, "IDollRig.SetPostureSettings: %s was %g. It has to be from %g to %g", name, value, lo, hi);
						}
					};
				check("crouchDropMetres", s.crouchDropMetres, 0, 1.5f);
				check("seatDropMetres", s.seatDropMetres, 0, 1.5f);
				check("blendRate", s.blendRate, 0, 1000.0f);
				check("crouchSpeedFraction", s.crouchSpeedFraction, 0.05f, 1.0f);
				check("crouchSpinePitch", s.crouchSpinePitch.degrees, -60.0f, 60.0f);
				check("seatSpinePitch", s.seatSpinePitch.degrees, -60.0f, 60.0f);
				postureSettings = s;
			}

			const PostureSettings& GetPostureSettings() const
			{
				return postureSettings;
			}

			float PostureSpeedFraction() const
			{
				float crouched = Lerp(1.0f, postureSettings.crouchSpeedFraction, crouchBlend);
				return crouched * (1.0f - seatBlend);
			}

			[[nodiscard]] bool HasPosture() const
			{
				return posture != EPosture::Standing || crouchBlend > 0 || seatBlend > 0;
			}

			// Lowers the pelvis by the eased drop of the posture and solves the legs back to where their ankles were, each foot keeping its turn, with the knees bent forward over the feet
			void SolvePosture()
			{
				const PostureSettings& ps = postureSettings;
				float drop = crouchBlend * ps.crouchDropMetres + seatBlend * ps.seatDropMetres;
				core.EditReport([&](RigReport& report) { report.crouchBlend = crouchBlend; });
				core.EditReport([&](RigReport& report) { report.seatBlend = seatBlend; });
				if (!feet->Pelvis() || !feet->Leg(0).IsValid() || !feet->Leg(1).IsValid() || !(drop > 0))
				{
					return;
				}

				Vec3 ankles[2];
				Matrix4x4 footRotation[2];
				for (int k = 0; k < 2; k++)
				{
					ankles[k] = core.Position(feet->Leg(k).end);
					footRotation[k] = GetRotationPart(core.World(feet->Leg(k).end));
				}

				core.TranslateBone(feet->Pelvis(), MODEL_UP * -drop);

				for (int k = 0; k < 2; k++)
				{
					BoneChain2 leg = feet->Leg(k);
					Vec3 pole = core.Position(leg.mid) + core.ModelForward() * 0.5f;
					bool inReach = core.SolveChain(leg, ankles[k], pole);
					if (!inReach)
					core.EditReport([&](RigReport& report) { report.limbsOutOfReach++; });

					Matrix4x4 now = GetRotationPart(core.World(leg.end));
					core.RotateBone(leg.end, footRotation[k] * TransposeMatrix(now));
				}

				core.EditReport([&](RigReport& report) { report.postureDrop = drop; });
			}
		};
	}

	IRigPostureComponent* CreateRigPostureComponent(IRigCore& core)
	{
		return new RigPostureComponent(core);
	}
}
