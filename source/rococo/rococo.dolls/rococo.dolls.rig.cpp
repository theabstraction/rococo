#include "rococo.dolls.rig.internal.h"
#include <math.h>

// The master of the doll rig (IDollRig). It owns the core and one component per feature, hands each component the queries of the others (Connect),
// passes the feature calls on through LookAt(), Eyes(), Spine() and the other accessors, and runs the solve in its fixed order. See rococo.dolls.rig.internal.h

namespace Rococo::Dolls::IK
{
	namespace
	{
		struct DollRig final : IDollRig
		{
			IRigCore& core;

			IRigLookAtComponent* lookAt;
			IRigSpineComponent* spine;
			IRigSpringsComponent* springs;
			IRigBreathingComponent* breathing;
			IRigFeetComponent* feet;
			IRigLimbsComponent* limbs;
			IRigGripsComponent* grips;
			IRigPostureComponent* posture;
			IRigReachComponent* reach;

			mutable RigReport lastReport{}; // The report as LastReport last gave it, or as the last solve left it

			explicit DollRig(ArrayInternal<Bone> bones) : core(*CreateRigCore(bones))
			{
				lookAt = CreateRigLookAtComponent(core);
				spine = CreateRigSpineComponent(core);
				springs = CreateRigSpringsComponent(core);
				breathing = CreateRigBreathingComponent(core);
				feet = CreateRigFeetComponent(core);
				limbs = CreateRigLimbsComponent(core);
				grips = CreateRigGripsComponent(core);
				posture = CreateRigPostureComponent(core);
				reach = CreateRigReachComponent(core);

				core.ConnectForwardSources(*feet, *lookAt);
				spine->Connect(*feet, *reach, *posture);
				springs->Connect(*spine, *lookAt);
				breathing->Connect(*feet, *spine);
				feet->Connect(*reach, *spine);
				grips->Connect(*limbs);
				posture->Connect(*feet);
				reach->Connect(*feet, *limbs);
			}

			void Free() override
			{
				lookAt->Free();
				spine->Free();
				springs->Free();
				breathing->Free();
				feet->Free();
				limbs->Free();
				grips->Free();
				posture->Free();
				reach->Free();
				core.Free();
				delete this;
			}

			int32 BoneCount() const override
			{
				return core.BoneCount();
			}

			IDollLookAt& LookAt() override { return *lookAt; }
			const IDollLookAt& LookAt() const override { return *lookAt; }
			IDollEyes& Eyes() override { return *lookAt; }
			const IDollEyes& Eyes() const override { return *lookAt; }
			IDollSpine& Spine() override { return *spine; }
			const IDollSpine& Spine() const override { return *spine; }
			IDollSprings& Springs() override { return *springs; }
			const IDollSprings& Springs() const override { return *springs; }
			IDollBreathing& Breathing() override { return *breathing; }
			const IDollBreathing& Breathing() const override { return *breathing; }
			IDollFeet& Feet() override { return *feet; }
			const IDollFeet& Feet() const override { return *feet; }
			IDollLimbs& Limbs() override { return *limbs; }
			const IDollLimbs& Limbs() const override { return *limbs; }
			IDollGrips& Grips() override { return *grips; }
			const IDollGrips& Grips() const override { return *grips; }
			IDollContacts& Contacts() override { return *limbs; }
			const IDollContacts& Contacts() const override { return *limbs; }
			IDollPosture& Posture() override { return *posture; }
			const IDollPosture& Posture() const override { return *posture; }
			IDollReachFollowThrough& Reach() override { return *reach; }
			const IDollReachFollowThrough& Reach() const override { return *reach; }

			void SetModelForward(cr_vec3 forward) override
			{
				Vec3 f;
				if (!TryNormalize(Horizontal(forward), OUT f, TINY))
				{
					Throw(0, "IDollRig.SetModelForward: (%g, %g, %g) has no horizontal direction", forward.x, forward.y, forward.z);
				}
				core.SetModelForward(f);
			}

			Vec3 ModelForward() const override
			{
				return core.ModelForward();
			}

			bool IsActive() const override
			{
				if (lookAt->IsActive()) return true;
				if (feet->IsActive()) return true;
				if (limbs->IsActive()) return true;
				if (grips->IsActive()) return true;
				if (reach->IsActive()) return true;
				if (spine->IsActive()) return true;
				if (springs->IsActive()) return true;
				if (feet->HasBallTurns()) return true;
				if (breathing->IsBreathing()) return true;
				if (posture->HasPosture()) return true;
				return false;
			}

			const RigReport& LastReport() const override
			{
				// A copy kept in the rig and refreshed at the end of each solve, so the reference stays valid and follows the report without exposing where the core keeps it
				lastReport = core.Report();
				return lastReport;
			}

			void Solve(ISkeletonPose& pose, cr_m4x4 model, float dt, const DollSurroundings& surroundings) override
			{
				int32 n = core.BoneCount();
				if (pose.BoneCount() != n)
				{
					Throw(0, "IDollRig.Solve: the pose has %d bones, but the rig was made for %d", pose.BoneCount(), n);
				}

				// Ease the weights
				lookAt->EaseWeight(dt);
				feet->EaseWeight(dt);
				limbs->EaseWeights(dt);
				grips->EaseWeights(dt);

				springs->AdvanceSprings(dt);

				posture->EasePosture(dt);

				core.SetReport(RigReport{});
				core.EditReport([&](RigReport& report)
				{
					report.lookDirection = core.ModelForward();
					report.eyeDirection = core.ModelForward();
				});

				if (!IsActive())
				{
					lookAt->ClearSmoothing();
					feet->ClearHistory();
					lastReport = core.Report();
					return;
				}

				core.BeginSolve(pose);

				if (Determinant(model) == 0)
				{
					Throw(0, "IDollRig.Solve: the model matrix is singular");
				}

				Matrix4x4 inverseModel = InvertMatrix(model);

				// Feet first, as the pelvis carries the rest of the body. Then the spine and clavicles follow through for far reaching limbs, bringing the shoulders nearer their targets,
				// then the limbs, each placed and then its end turned, then the fingers, which curl in the space of the hand that carries them, then the head, which looks from where the body ended up
				// The posture lowers the pelvis after the feet are planted, keeping them where they are, and pitches the torso with the lean. Hand contacts take their goals from the body as it then is
				feet->SolveFeet(model, inverseModel, dt, surroundings.floor);
				posture->SolvePosture();
				spine->SolveHipSway();
				spine->SolveLean(dt);
				springs->SolveSpineSpring();
				breathing->SolveBreathing(dt);
				limbs->UpdateAnchoredGoals(model); // so the follow-through of an anchored limb reaches for where its anchor is before the limbs are solved
				core.SetLastModel(model);
				limbs->UpdateContactGoals(model, inverseModel);
				reach->SolveReach(inverseModel, dt);
				limbs->ClampContactGoals(model);
				limbs->SolveLimbs(model, inverseModel);
				limbs->ReportContacts();
				springs->SolveLimbSprings(inverseModel);
				grips->SolveGrips();
				feet->SolveBallTurns(inverseModel);
				lookAt->SolveLookAt(inverseModel, dt);
				springs->SolveHeadSpring();

				core.EndSolve(pose);
				lastReport = core.Report(); // so a reference kept from LastReport() follows the report of each solve, as it did before
			}
		};
	}

	IDollRig* CreateDollRig(ArrayInternal<Bone> bones)
	{
		return new DollRig(bones);
	}
}
