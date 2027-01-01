#include <rococo.mplat.h>
#include <rococo.io.h>
#include <rococo.strings.h>
#include <rococo.dolls.h>
#include <rococo.renderer.h>
#include <3D/rococo.mesh-builder.h>
#include <rococo.renderer.textures.h>
#include <RAL/RAL.h>
#include <rococo.dolls.skinning.h>
#include <rococo.dolls.ik.h>
#include <rococo.dolls.walk.h>
#include <rococo.dolls.reach.h>
#include <rococo.maths.h>
#include "rococo.mplat.dolls.h"
#include <components/rococo.components.body.h>
#include <components/rococo.components.skeleton.h>
#include <components/rococo.components.animation.h>
#include <vector>
#include <math.h>
#include <string.h>
#include <map>

using namespace Rococo::Graphics;
using namespace Rococo::Strings;
using Rococo::Components::ROID;
using Rococo::Components::Ref;
using Rococo::Components::ISkeletonComponent;
using Rococo::Components::IAnimationComponent;

namespace Rococo::Dolls
{
	namespace Impl
	{
		// Mesh naming. The renderer meshes created for a doll are named <doll name>.<sub model name>.LOD<n>
		// For example, the doll loaded from !models/MarySue.doll.s has the mesh !models/MarySue.doll.s.Body.LOD0 for its body, and !models/MarySue.doll.s.Face.LOD0 for its face
		// The names can be used with IBody.SetMeshByName. Scripts can obtain the name through IDollHouse.AppendDollMeshName
		// Only LOD0 is mapped for now.
		void FormatDollMeshName(char (&meshName)[MAX_FQ_NAME_LEN + 1], cstr dollName, cstr subModelName, int32 lod)
		{
			// SecureFormat throws if the name does not fit in the mesh builder's name buffer
			SecureFormat(meshName, "%s.%s.LOD%d", dollName, subModelName, lod);
		}

		// The skinned version of each sub model is a second mesh with a bone weight stream. It is named <static mesh name>.Skinned
		// Its vertices are the bind pose vertices, so with an identity palette it looks the same as the static mesh.
		void FormatSkinnedDollMeshName(char (&meshName)[MAX_FQ_NAME_LEN + 1], cstr dollName, cstr subModelName, int32 lod)
		{
			SecureFormat(meshName, "%s.%s.LOD%d.Skinned", dollName, subModelName, lod);
		}

		// The vertex shaders that read the palette and the bone weights. The names are historic: the shaders blend four bones
		constexpr cstr skinnedAmbientVS = "!shaders/compiled/skinned_2bone.ambient.vs";
		// MHost renders objects through the G-buffer pipeline (RAL.g-buffer.renderer.cpp), where the ambient phase fills the colour, depth, normal and position targets.
		// A mesh with a special ambient shader replaces the pixel shader of that phase, so it has to write all four targets. ambient.ps writes only SV_TARGET0,
		// which leaves depth, normal and position at their clear values, and the final pass then shows ambient.ps output unlit (black, as the ambient constant buffer is not bound in this pipeline).
		constexpr cstr skinnedAmbientPS = "!shaders/compiled/g.object.ps";
		constexpr cstr skinnedSpotlightVS = "!shaders/compiled/skinned_2bone.vs";
		constexpr cstr skinnedSpotlightPS = "!shaders/compiled/object.ps";

		// The doll format does not (yet) carry textures, only a material index per section.
		// Until it does, each material index is given a flat colour.
		// ObjectVertex colour alpha is the blend factor between vertex colour and material texture, so zero gives flat colour.
		const RGBAb sectionColours[] =
		{
			RGBAb(222, 184, 160, 0), // 0 skin
			RGBAb(70,   45,  35, 0), // 1 dark brown
			RGBAb(235, 235, 235, 0), // 2 white
			RGBAb(60,  100, 160, 0), // 3 blue
			RGBAb(150,  60,  60, 0), // 4 red
			RGBAb(80,  140,  80, 0), // 5 green
			RGBAb(180, 150,  60, 0), // 6 ochre
			RGBAb(120,  80, 160, 0), // 7 purple
			RGBAb(60,   60,  60, 0), // 8 grey
		};

		MaterialVertexData GetPlaceholderMaterial(int32 dollMaterialIndex)
		{
			constexpr size_t nColours = sizeof(sectionColours) / sizeof(RGBAb);

			// No slices: a default slice is slice 0, so the placeholder would be bumped by the normal map of material 0 and take its metalness, which is the cold grey metal look of a doll without its textures
			return MaterialVertexData::Untextured(sectionColours[((size_t)dollMaterialIndex) % nColours], 0.1f);
		}

		// The doll's UVs are used as they are. Direct3D and Unreal both put the texture origin at the top left, so no flip is expected.
		// If the doll exporter flips V (some DCC exporters do) then set this to true.
		constexpr bool flipV = false;

		// What the doll house keeps for each skinned mesh, so that bodies can be bound to it
		struct SkinnedSubModel
		{
			// The doll bones in the palette, in palette order
			std::vector<int32> paletteBones;
		};

		// The key is the id of the doll model and the index of the sub model
		typedef std::pair<int32, int32> SkinKey;

		// A skinned doll sub model in the scene, which is an entity bound with BindSkinnedBody.
		// The pose is in the entity's skeleton component and the playback in its animation component, which die with the entity, so the doll house keeps nothing per entity.
		// This gathers them for the duration of a call: the refs keep the components alive until it goes out of scope.
		struct DollBody
		{
			Ref<ISkeletonComponent> skeleton;
			Ref<IAnimationComponent> animation;
			const Geometry::ISubModel& subModel;
			Skinning::ISkeletonPose& pose;
			Skinning::IAnimationMixer& mixer;

			// Poses the skeleton as the playing animation is at the current time, blended with the animation it is replacing if there is a crossfade under way
			void SampleAnimation()
			{
				mixer.Sample(pose);
				skeleton->MarkPaletteStale();
			}

			void ResetPose()
			{
				pose.ResetPose();
				skeleton->MarkPaletteStale();
			}
		};

		// The IK of an entity: its own rig, if a script has set one up, and the leader it follows, if any (IDollHouse.FollowIK). The rig and map refer to the sub model bound to the entity when it was made.
		// Unlike the pose and the playback, which are in the entity's components, the IK is kept by the doll house, and entries of entities that are no longer bound are dropped by Update
		struct IKBody
		{
			ROID id;
			const Geometry::ISubModel* subModel = nullptr;
			AutoFree<IK::IDollRig> rig;
			AutoFree<IK::IDollWalker> walker; // Procedural walking with the rig (IDollHouse.SetWalkLegs, StartWalk), declared after the rig, which it refers to, so it is freed first
			AutoFree<IK::IDollReach> reach;   // Reaching to press and pull (IDollHouse.StartReach), on the rig, which it refers to, so declared after it
			bool reachTookArm[2] = { false, false }; // The reach took the left or right arm from the walk (NoteHostArm), to give back once its contact has eased out
			float walkTimeStep = 0; // IDollHouse.SetWalkTimeStep: a fixed time step for the walker, or 0 for the frame time
			Vec3 walkFacing{ 0, 0, 0 }; // IDollHouse.SetWalkFacing, kept for each SetWalkIntent. Zero faces the travel
			float walkSpeed = 0;        // The speed of the last SetWalkIntent, for SetWalkFacing
			ROID leader;
			const Geometry::ISubModel* leaderSubModel = nullptr; // The sub model the map was made for
			std::vector<int32> leaderMap; // leaderMap[i] is the leader bone of bone i, or -1

			// Two dolls (IDollHouse.SetLookAtDoll, SetLimbTargetOnDollBone, SetLimbTargetOnDollProp): targets put into the world each frame from another doll's posed bone, or from a prop it holds, before this body's rig is solved
			struct PairedTarget
			{
				ROID other;                                         // The doll whose bone or held prop is followed
				const Geometry::ISubModel* otherSubModel = nullptr; // The sub model the bone index refers to. The pairing ends if the doll is bound to another
				int32 bone = -1;                                    // The bone of the other doll, unused for a prop
				ROID prop;                                          // The prop held by the other doll, or none for a bone
				Vec3 localOffset{ 0, 0, 0 };                        // The point in the bone's or prop's space
				float weight = 0;
				HString chain;                                      // The limb that reaches, blank for the look-at
			};
			bool hasPairedLook = false;
			PairedTarget pairedLook;
			std::vector<PairedTarget> pairedLimbs;
		};

		// A prop held by a doll (IDollHouse.AttachToDollBone, AttachToDollHand): each frame, after the doll's animation and IK, the model matrix of the prop's body is set to the doll's model matrix times the bone's world transform in doll model space times the socket
		struct PropSocket
		{
			ROID prop;
			ROID doll;
			const Geometry::ISubModel* subModel = nullptr; // The sub model the bone index refers to. The socket is dropped if the doll is bound to another
			int32 bone = -1;
			HString boneName;
			Matrix4x4 socket;  // The prop's space to the bone's space
		};

		// How a script has dressed one section of a sub model: its textures, the pixel shader variant that samples just those textures, and whether it is drawn
		// See IDollHouse.SetSectionTextures, IDollHouse.SetSectionHairShading, IDollHouse.SetSectionVisible and IDollHouse.SetSectionTwoSided
		struct SectionLook
		{
			ID_PIXEL_SHADER psAmbient; // Invalid for the default shading by vertex colour
			Texturing::SectionMaps maps; // The maps that chose psAmbient
			ID_TEXTURE colour;
			ID_TEXTURE normal;
			ID_TEXTURE srmf;
			ID_TEXTURE hairTangent; // The strand direction map of hair shading, see IDollHouse.SetSectionHairShading
			bool isHidden = false;
			bool isTwoSided = false; // Back faces are drawn too, see RAL::RALMeshSection::isTwoSided
			bool isAlphaClipped = false; // The colour map alpha clips the section, in the shadow pass too, see RAL::RALMeshSection::isAlphaClipped
			bool isEye = false; // Drawn with the eyeball shader, see IDollHouseSupervisor::SetSectionEyeShading

			[[nodiscard]] bool IsDefault() const
			{
				return !psAmbient && !isHidden && !isTwoSided && !isEye;
			}
		};

		struct DollHouseImpl : IDollHouseSupervisor, IDollHouse, IEntityAnimator
		{
			IRenderer& renderer;
			IMeshBuilderSupervisor& meshes;
			IDollLoader& dollLoader;
			AutoFree<IDollAnimationLoaderSupervisor> animationLoader = CreateDollAnimationLoader();
			AutoFree<IAnimationPortfolioLibrarySupervisor> portfolios = CreateAnimationPortfolioLibrary();
			std::map<SkinKey, SkinnedSubModel> skinnedSubModels;

			// True once BindSkinnedBody has given an entity a pose and a mixer, which means the skeleton and animation component tables are linked
			bool hasBoundBodies = false;

			// The section looks of sub models that a script has textured or partly hidden, keyed by (doll id, sub model index). There is one look per section of LOD0
			// The looks apply to both the static and the skinned mesh of the sub model, and so to every instance of the doll model
			std::map<SkinKey, std::vector<SectionLook>> sectionLooks;

			// IK, see rococo.dolls.ik.h. A list, as there are few bodies with IK, and leaders are solved before their appendages, and dolls before those whose paired targets follow them
			std::vector<IKBody> ikBodies;
			AutoFree<IK::IStepFloorSupervisor> testFloor = IK::CreateStepFloor(); // The floor of IDollHouse.SetIKFloorPlane and AddIKFloorStep
			const IK::IDollFloorQuery* hostFloor = nullptr; // The floor of SetFloorQuery, which replaces the test floor

			// Props held by dolls, see PropSocket. A list, as there are few
			std::vector<PropSocket> sockets;

			// Called by Update once the dolls of the frame are posed, see IDollHouseSupervisor::SetPostPoseAnimator
			IEntityAnimator* postPoseAnimator = nullptr;

			DollHouseImpl(IRenderer& _renderer, IMeshBuilderSupervisor& _meshes, IDollLoader& _dollLoader) : renderer(_renderer), meshes(_meshes), dollLoader(_dollLoader)
			{
			}

			~DollHouseImpl()
			{
				// The component tables outlive the doll house. Their doll state refers to the animations and portfolios that die with it, so it is released now.
				// The tables are only touched if a body was bound, as calling an ECS table API before the table is linked is not allowed
				if (!hasBoundBodies)
				{
					return;
				}

				Components::API::ForIAnimationComponent::ForEach([](ROID, IAnimationComponent& animation)
					{
						animation.UnbindDollMixer();
						return EFlowLogic::CONTINUE;
					}
				);

				Components::API::ForISkeletonComponent::ForEach([](ROID, ISkeletonComponent& skeleton)
					{
						skeleton.UnbindDollPose();
						return EFlowLogic::CONTINUE;
					}
				);
			}

			void Free() override
			{
				delete this;
			}

			IDollHouse& Interop() override
			{
				return *this;
			}

			IEntityAnimator& Animator() override
			{
				return *this;
			}

			void SetFloorQuery(const IK::IDollFloorQuery* query) override
			{
				hostFloor = query;
			}

			void SetPostPoseAnimator(IEntityAnimator* animator) override
			{
				postPoseAnimator = animator;
			}

			bool SetWalkHeelPitch(ROID entityId, Degrees heelPitch) override
			{
				IKBody* b = FindIKBody(entityId);
				if (!b || !b->walker)
				{
					return false;
				}
				b->walker->SetHeelPitch(heelPitch);
				return b->walker->Report().state != EWalkState::Off;
			}

			// Called once per frame by the scene's AdvanceAnimations, never from rendering, which can happen several times a frame.
			// The animation components of deprecated entities are not enumerated, so the bodies of entities that are no longer active are not advanced, and die with their entities.
			void Update(Seconds dt) override
			{
				float dtSeconds = dt.value;
				if (hasBoundBodies && isfinite(dtSeconds) && dtSeconds > 0.0f)
				{
					AdvanceDolls(dtSeconds);
				}

				// What follows the posed dolls, such as the doll dresser components, even when the dolls were not advanced, so that AdvanceAnimations(Seconds{ 0 }) refreshes it
				if (postPoseAnimator && isfinite(dtSeconds))
				{
					postPoseAnimator->Update(dt);
				}
			}

			void AdvanceDolls(float dtSeconds)
			{

				Components::API::ForIAnimationComponent::ForEach([dtSeconds](ROID id, IAnimationComponent& animation)
					{
						auto* mixer = animation.DollMixer();

						// A clamped animation holds its last frame, so the mixer only asks for posing when time or a crossfade has moved
						if (mixer && mixer->Advance(dtSeconds))
						{
							auto skeleton = Components::API::ForISkeletonComponent::Get(id);
							auto* pose = skeleton ? skeleton->DollPose() : nullptr;
							if (pose)
							{
								mixer->Sample(*pose);
								skeleton->MarkPaletteStale();
							}
						}

						return EFlowLogic::CONTINUE;
					}
				);

				UpdateIK(dtSeconds);
				UpdateSockets();
			}

			// The world transform of the socket of a prop: the doll's model matrix times the posed bone (IK included) times the socket. False if the doll is no longer bound to the sub model the socket was made for
			[[nodiscard]] static bool TryGetSocketWorld(const PropSocket& s, OUT Matrix4x4& world)
			{
				Ref<ISkeletonComponent> skeleton;
				auto* pose = BoundPose(s.doll, s.subModel, OUT skeleton);
				if (!pose)
				{
					return false;
				}

				auto dollBody = Components::API::ForIBodyComponent::Get(s.doll);
				Matrix4x4 model = dollBody ? dollBody->Model() : Matrix4x4::Identity();
				world = model * pose->GetBoneWorld(s.bone) * s.socket;
				return true;
			}

			// Puts each held prop in its socket, after the animation and IK of the frame. Sockets whose prop or doll has gone are dropped
			void UpdateSockets()
			{
				bool hasDead = false;
				for (auto& s : sockets)
				{
					auto propBody = Components::API::ForIBodyComponent::Get(s.prop);
					Matrix4x4 world;
					if (!propBody || !TryGetSocketWorld(s, OUT world))
					{
						s.subModel = nullptr;
						hasDead = true;
						continue;
					}

					propBody->SetModelMatrix(world);
				}

				if (hasDead)
				{
					std::vector<PropSocket> alive;
					for (auto& s : sockets)
					{
						if (s.subModel) alive.push_back(s);
					}
					sockets.swap(alive);
				}
			}

			// A rotation whose z column is along axisZ and whose y column is axisY made perpendicular to it, with x = y cross z, and the translation of the position. Throws if the axes are zero, not finite or parallel
			[[nodiscard]] static Matrix4x4 MakeSocket(cstr functionName, cr_vec3 position, cr_vec3 axisZ, cr_vec3 axisY)
			{
				Matrix4x4 frame;
				if (!isfinite(position.x) || !isfinite(position.y) || !isfinite(position.z) || !IK::TryMakeFrame(axisZ, axisY, OUT frame))
				{
					Throw(0, "IDollHouse.%s: the position (%g, %g, %g) has to be finite, and the axes (%g, %g, %g) and (%g, %g, %g) finite, non zero and not parallel", functionName, position.x, position.y, position.z, axisZ.x, axisZ.y, axisZ.z, axisY.x, axisY.y, axisY.z);
				}

				// TryMakeFrame gives the columns (z, y, z cross y), so x is the negated third column
				Matrix4x4 m = Matrix4x4::Identity();
				m.row0 = Vec4{ -frame.row0.z, frame.row0.y, frame.row0.x, position.x };
				m.row1 = Vec4{ -frame.row1.z, frame.row1.y, frame.row1.x, position.y };
				m.row2 = Vec4{ -frame.row2.z, frame.row2.y, frame.row2.x, position.z };
				return m;
			}

			void Attach(cstr functionName, ROID propId, ROID dollId, const DollBody& body, int32 boneIndex, cstr boneName, const Matrix4x4& socket)
			{
				if (!propId || propId == dollId)
				{
					Throw(0, "IDollHouse.%s: the prop #%llX has to be a valid entity other than the doll", functionName, (unsigned long long) propId.Value());
				}

				if (!Components::API::ForIBodyComponent::Get(propId))
				{
					Throw(0, "IDollHouse.%s: the prop #%llX has no body component", functionName, (unsigned long long) propId.Value());
				}

				PropSocket* s = FindSocket(propId);
				if (!s)
				{
					sockets.push_back(PropSocket());
					s = &sockets.back();
				}

				s->prop = propId;
				s->doll = dollId;
				s->subModel = &body.subModel;
				s->bone = boneIndex;
				s->boneName = boneName;
				s->socket = socket;

				// In the hand at once, rather than at the next frame
				Matrix4x4 world;
				if (TryGetSocketWorld(*s, OUT world))
				{
					Components::API::ForIBodyComponent::Get(propId)->SetModelMatrix(world);
				}
			}

			[[nodiscard]] PropSocket* FindSocket(ROID propId)
			{
				for (auto& s : sockets)
				{
					if (s.prop == propId) return &s;
				}
				return nullptr;
			}

			// The socket of a prop held by the doll, or throws
			[[nodiscard]] const PropSocket& GetHeldProp(cstr functionName, ROID dollId, ROID propId)
			{
				PropSocket* s = FindSocket(propId);
				if (!s || s->doll != dollId)
				{
					Throw(0, "IDollHouse.%s: the prop #%llX is not held by entity #%llX. Attach it with AttachToDollBone or AttachToDollHand", functionName, (unsigned long long) propId.Value(), (unsigned long long) dollId.Value());
				}

				DollBody body = GetDollBody(functionName, dollId);
				if (&body.subModel != s->subModel)
				{
					Throw(0, "IDollHouse.%s: entity #%llX has been bound to another sub model since the prop #%llX was attached", functionName, (unsigned long long) dollId.Value(), (unsigned long long) propId.Value());
				}
				return *s;
			}

			void AttachToDollBone(ROID propId, ROID dollId, const fstring& boneName, const Vec3& position, const Vec3& axisZ, const Vec3& axisY) override
			{
				DollBody body = GetDollBody("AttachToDollBone", dollId);
				int32 boneIndex = body.subModel.GetBoneIndex(boneName);
				if (boneIndex < 0)
				{
					Throw(0, "IDollHouse.AttachToDollBone: sub model '%s' has no bone '%s'", body.subModel.Name(), (cstr) boneName);
				}

				Matrix4x4 socket = MakeSocket("AttachToDollBone", position, axisZ, axisY);
				Attach("AttachToDollBone", propId, dollId, body, boneIndex, boneName, socket);
			}

			void AttachToDollHand(ROID propId, ROID dollId, const fstring& chainBones, const Vec3& position, const Vec3& axisZ, const Vec3& axisY) override
			{
				Matrix4x4 handFrame;
				WithRig("AttachToDollHand", dollId, [&](IK::IDollRig& rig) { handFrame = rig.Limbs().LimbEndFrame(chainBones); });

				DollBody body = GetDollBody("AttachToDollHand", dollId);
				auto endBone = LastBoneName(chainBones);
				int32 boneIndex = body.subModel.GetBoneIndex(endBone.c_str());
				if (boneIndex < 0)
				{
					Throw(0, "IDollHouse.AttachToDollHand: sub model '%s' has no bone '%s'", body.subModel.Name(), endBone.c_str());
				}

				Matrix4x4 socket = handFrame * MakeSocket("AttachToDollHand", position, axisZ, axisY);
				Attach("AttachToDollHand", propId, dollId, body, boneIndex, endBone.c_str(), socket);
			}

			// The last name of a list of bone names separated by spaces or commas
			[[nodiscard]] static HString LastBoneName(const fstring& list)
			{
				cstr end = list.buffer + list.length;
				while (end > list.buffer && (end[-1] == ' ' || end[-1] == ',' || end[-1] == '\t')) end--;
				cstr start = end;
				while (start > list.buffer && start[-1] != ' ' && start[-1] != ',' && start[-1] != '\t') start--;

				char name[128];
				size_t len = (size_t)(end - start);
				if (len >= sizeof name) len = sizeof name - 1;
				memcpy(name, start, len);
				name[len] = 0;
				return HString(name);
			}

			void DetachFromDoll(ROID propId) override
			{
				for (auto i = sockets.begin(); i != sockets.end(); ++i)
				{
					if (i->prop == propId)
					{
						sockets.erase(i);
						return;
					}
				}
			}

			void GetLimbEndFrame(ROID dollId, const fstring& chainBones, Matrix4x4& frame) override
			{
				WithRig("GetLimbEndFrame", dollId, [&](IK::IDollRig& rig) { frame = rig.Limbs().LimbEndFrame(chainBones); });
			}

			void GetPropPointWorld(ROID propId, const Vec3& propPoint, Vec3& worldPoint) override
			{
				auto propBody = Components::API::ForIBodyComponent::Get(propId);
				if (!propBody)
				{
					Throw(0, "IDollHouse.GetPropPointWorld: entity #%llX has no body component", (unsigned long long) propId.Value());
				}

				TransformPosition(propBody->Model(), propPoint, OUT worldPoint);
			}

			void SetLimbTargetOnProp(ROID dollId, const fstring& chainBones, ROID propId, const Vec3& propPoint, const Vec3& pole, float weight) override
			{
				const PropSocket& s = GetHeldProp("SetLimbTargetOnProp", dollId, propId);
				Vec3 anchorPoint;
				TransformPosition(s.socket, propPoint, OUT anchorPoint);
				HString anchor = s.boneName;
				WithRig("SetLimbTargetOnProp", dollId, [&](IK::IDollRig& rig) { rig.Limbs().SetLimbTargetOnBone(chainBones, anchor, anchorPoint, pole, weight); });
				DropPairedLimb(dollId, chainBones);
				NoteHostArm(dollId, chainBones, weight > 0);
			}

			void SetLimbEndOrientationOnProp(ROID dollId, const fstring& chainBones, ROID propId, const Vec3& fingers, const Vec3& palm, float weight) override
			{
				const PropSocket& s = GetHeldProp("SetLimbEndOrientationOnProp", dollId, propId);
				Vec3 anchorFingers, anchorPalm;
				TransformDirection(s.socket, fingers, OUT anchorFingers);
				TransformDirection(s.socket, palm, OUT anchorPalm);
				HString anchor = s.boneName;
				WithRig("SetLimbEndOrientationOnProp", dollId, [&](IK::IDollRig& rig) { rig.Limbs().SetLimbEndOrientationOnBone(chainBones, anchor, anchorFingers, anchorPalm, weight); });
				NoteHostArm(dollId, chainBones, weight > 0);
			}

			[[nodiscard]] const IK::IDollFloorQuery* CurrentFloor() const
			{
				if (hostFloor) return hostFloor;
				return testFloor->IsEmpty() ? nullptr : static_cast<const IK::IDollFloorQuery*>(testFloor);
			}

			// The pose of an entity if it is still bound to the sub model, else null
			[[nodiscard]] static Skinning::ISkeletonPose* BoundPose(ROID id, const Geometry::ISubModel* subModel, OUT Ref<ISkeletonComponent>& skeleton)
			{
				skeleton = Components::API::ForISkeletonComponent::Get(id);
				if (!skeleton || skeleton->DollSubModel() != subModel)
				{
					return nullptr;
				}
				return skeleton->DollPose();
			}

			[[nodiscard]] IKBody* FindIKBody(ROID id)
			{
				for (auto& b : ikBodies)
				{
					if (b.id == id) return &b;
				}
				return nullptr;
			}

			// IK runs after the animation is sampled, every frame, as targets and floors move even when the animation does not.
			// The IK corrections of each pose are cleared and solved again: leaders first, then appendages, which copy their leader's corrections before solving their own rig (such as the eyes of a Face)
			void UpdateIK(float dtSeconds)
			{
				if (ikBodies.empty())
				{
					return;
				}

				IK::DollSurroundings surroundings;
				surroundings.floor = CurrentFloor();

				bool hasDead = false;

				// Leaders and dolls in the first pass, appendages in the second. Within a pass a body whose paired targets follow other dolls waits until those dolls are solved, so it reaches for their solved bones.
				// If every body left waits on another, they wait on each other: a look-at, which needs no millimetres, stops waiting first, so two dolls looking at each other still order their hands, and if that is not enough the first is solved with the others' poses as they are
				solvedIK.assign(ikBodies.size(), 0);
				for (int pass = 0; pass < 2; pass++)
				{
					for (;;)
					{
						bool hasLeft = false, hasSolved = false;
						for (int strictness = 0; strictness < 2 && !hasSolved; strictness++)
						{
							for (size_t i = 0; i < ikBodies.size(); i++)
							{
								IKBody& b = ikBodies[i];
								if (solvedIK[i] || (pass == 0) == (bool)b.leader)
								{
									continue;
								}

								hasLeft = true;
								if (IsWaitingOnPairs(b, pass, strictness == 0))
								{
									continue;
								}

								SolveIKBody(b, pass, dtSeconds, surroundings, hasDead);
								solvedIK[i] = 1;
								hasSolved = true;
							}

							if (!hasLeft)
							{
								break;
							}
						}

						if (!hasLeft)
						{
							break;
						}

						if (!hasSolved)
						{
							for (size_t i = 0; i < ikBodies.size(); i++)
							{
								if (!solvedIK[i] && (pass == 0) != (bool)ikBodies[i].leader)
								{
									SolveIKBody(ikBodies[i], pass, dtSeconds, surroundings, hasDead);
									solvedIK[i] = 1;
									break;
								}
							}
						}
					}
				}

				if (hasDead)
				{
					std::vector<IKBody> alive;
					for (auto& b : ikBodies)
					{
						if (b.subModel) alive.push_back(std::move(b));
					}
					ikBodies.swap(alive);
				}
			}

			std::vector<uint8> solvedIK; // Scratch of UpdateIK: solvedIK[i] is 1 once ikBodies[i] is solved this frame

			// True if a paired target of the body follows a doll with IK in the same pass that is not yet solved this frame. The look-at counts only if withLook is true
			[[nodiscard]] bool IsWaitingOnPairs(const IKBody& b, int pass, bool withLook) const
			{
				auto waitsOn = [&](ROID other)
					{
						for (size_t j = 0; j < ikBodies.size(); j++)
						{
							const IKBody& o = ikBodies[j];
							if (o.id == other && &o != &b)
							{
								return !solvedIK[j] && (pass == 0) != (bool)o.leader;
							}
						}
						return false;
					};

				if (withLook && b.hasPairedLook && waitsOn(b.pairedLook.other))
				{
					return true;
				}

				for (auto& p : b.pairedLimbs)
				{
					if (waitsOn(p.other))
					{
						return true;
					}
				}
				return false;
			}

			// The world point of a paired target from the other doll as it is posed now, IK included. False if the doll is no longer bound to the sub model, it has no body, or the prop is no longer held by it
			[[nodiscard]] bool TryGetPairedPoint(const IKBody::PairedTarget& p, OUT Vec3& worldPoint)
			{
				Ref<ISkeletonComponent> skeleton;
				auto* pose = BoundPose(p.other, p.otherSubModel, OUT skeleton);
				auto otherBody = Components::API::ForIBodyComponent::Get(p.other);
				if (!pose || !otherBody)
				{
					return false;
				}

				Matrix4x4 boneToWorld;
				if (p.prop)
				{
					PropSocket* s = FindSocket(p.prop);
					if (!s || s->doll != p.other || s->subModel != p.otherSubModel || !Components::API::ForIBodyComponent::Get(p.prop))
					{
						return false;
					}
					boneToWorld = otherBody->Model() * pose->GetBoneWorld(s->bone) * s->socket;
				}
				else
				{
					if (p.bone < 0 || p.bone >= pose->BoneCount())
					{
						return false;
					}
					boneToWorld = otherBody->Model() * pose->GetBoneWorld(p.bone);
				}

				TransformPosition(boneToWorld, p.localOffset, OUT worldPoint);
				return isfinite(worldPoint.x) && isfinite(worldPoint.y) && isfinite(worldPoint.z);
			}

			// Gives the rig of the body the targets of its pairs, from the other dolls as they are now. Pairs whose doll, bone or prop has gone end, and their limbs and look-at ease back to the animation
			void ApplyPairedTargets(IKBody& b)
			{
				if (!b.rig)
				{
					b.hasPairedLook = false;
					b.pairedLimbs.clear();
					return;
				}

				if (b.hasPairedLook)
				{
					Vec3 point;
					if (TryGetPairedPoint(b.pairedLook, OUT point))
					{
						b.rig->LookAt().SetLookAt(point, b.pairedLook.weight);
					}
					else
					{
						b.hasPairedLook = false;
						b.rig->LookAt().ClearLookAt();
					}
				}

				for (size_t i = 0; i < b.pairedLimbs.size(); )
				{
					auto& p = b.pairedLimbs[i];
					Vec3 point;
					if (TryGetPairedPoint(p, OUT point))
					{
						b.rig->Limbs().SetLimbTargetBending(p.chain, point, p.weight);
						i++;
					}
					else
					{
						HString chain = p.chain;
						b.pairedLimbs.erase(b.pairedLimbs.begin() + (ptrdiff_t)i);
						b.rig->Limbs().ClearLimbTarget(chain);
						NoteHostArm(b.id, chain, false);
					}
				}
			}

			void SolveIKBody(IKBody& b, int pass, float dtSeconds, const IK::DollSurroundings& surroundings, bool& hasDead)
			{
				bool isAppendage = pass == 1;

				Ref<ISkeletonComponent> skeleton;
				auto* pose = BoundPose(b.id, b.subModel, OUT skeleton);
				if (!pose)
				{
					b.subModel = nullptr; // marks it dead
					hasDead = true;
					return;
				}

				bool hadCorrections = pose->HasIKCorrections();
				pose->ClearIKCorrections();

				if (isAppendage)
				{
					IKBody* leader = FindIKBody(b.leader);
					Ref<ISkeletonComponent> leaderSkeleton;
					auto* leaderPose = leader ? BoundPose(leader->id, leader->subModel, OUT leaderSkeleton) : nullptr;
					if (leaderPose)
					{
						if (b.leaderSubModel != leader->subModel)
						{
							auto appendageBones = b.subModel->GetBoneArray();
							b.leaderMap.resize(appendageBones.nElements);
							int32 matched = IK::MapBonesByName(leader->subModel->GetBoneArray(), appendageBones, b.leaderMap.data(), (int32)b.leaderMap.size());
							UNUSED(matched);
							b.leaderSubModel = leader->subModel;
						}

						// The shared bones take the leader's skinning matrices, so the seams where the appendage's mesh meets the leader's stay closed even where their skeletons were bound with different bone lengths
						IK::FollowLeaderPose(*leaderPose, *pose, { b.leaderMap.data(), b.leaderMap.size() });
					}
				}

				// A walk with a fixed time step (SetWalkTimeStep) solves its rig with the same step, as do the bodies that follow its IK, so the eyes of a Face keep pace with the head of the Body
				float bodyDt = (b.walker && b.walkTimeStep > 0) ? b.walkTimeStep : dtSeconds;
				if (isAppendage && !(b.walker && b.walkTimeStep > 0))
				{
					const IKBody* walkLeader = FindIKBody(b.leader);
					if (walkLeader && walkLeader->walker && walkLeader->walkTimeStep > 0)
					{
						bodyDt = walkLeader->walkTimeStep;
					}
				}

				if (b.walker && b.walker->Report().state != EWalkState::Off)
				{
					// The walk moves the body, and the bodies that follow its IK, such as the Face and Hair, before the rig is solved. Appendages are solved in the second pass, so they are solved at the new model matrix too
					b.walker->Advance(bodyDt, *pose, surroundings.floor);
					Matrix4x4 walkModel = b.walker->Model();
					auto walkBody = Components::API::ForIBodyComponent::Get(b.id);
					if (walkBody) walkBody->SetModelMatrix(walkModel);
					for (auto& f : ikBodies)
					{
						if (f.leader == b.id)
						{
							auto appendageBody = Components::API::ForIBodyComponent::Get(f.id);
							if (appendageBody) appendageBody->SetModelMatrix(walkModel);
						}
					}
				}

				ApplyPairedTargets(b);

				if (b.reach && b.rig)
				{
					// The reach reads how its hand went in the last solve and gives the rig its contact for this one, at the model matrix the walk has just set
					auto reachBody = Components::API::ForIBodyComponent::Get(b.id);
					b.reach->Advance(bodyDt, *pose, reachBody ? reachBody->Model() : Matrix4x4::Identity());
					GiveBackReachArms(b);
				}

				if (b.rig && b.rig->IsActive())
				{
					auto body = Components::API::ForIBodyComponent::Get(b.id);
					Matrix4x4 model = body ? body->Model() : Matrix4x4::Identity();
					b.rig->Solve(*pose, model, bodyDt, surroundings);
				}

				if (hadCorrections || pose->HasIKCorrections())
				{
					skeleton->MarkPaletteStale();
				}
			}

			// The IK of an entity bound with BindSkinnedBody, made on first use. Throws if it is not bound
			IKBody& GetIKBody(cstr functionName, ROID entityId)
			{
				DollBody body = GetDollBody(functionName, entityId);
				IKBody* b = FindIKBody(entityId);
				if (b && b->subModel != &body.subModel)
				{
					// Bound again to another sub model since the IK was made
					b->reach = nullptr;
					b->walker = nullptr;
					b->rig = nullptr;
					b->reachTookArm[0] = b->reachTookArm[1] = false;
					b->subModel = &body.subModel;
					b->leaderSubModel = nullptr;
				}

				if (!b)
				{
					ikBodies.push_back(IKBody());
					b = &ikBodies.back();
					b->id = entityId;
					b->subModel = &body.subModel;
				}
				return *b;
			}

			IK::IDollRig& GetRig(cstr functionName, ROID entityId)
			{
				IKBody& b = GetIKBody(functionName, entityId);
				if (!b.rig)
				{
					b.rig = IK::CreateDollRig(b.subModel->GetBoneArray());
				}
				return *b.rig;
			}

			// Script errors in IK calls name the call
			template<class FN> void WithRig(cstr functionName, ROID entityId, FN fn)
			{
				IK::IDollRig& rig = GetRig(functionName, entityId);
				try
				{
					fn(rig);
				}
				catch (IException& ex)
				{
					Throw(ex.ErrorCode(), "IDollHouse.%s: %s", functionName, ex.Message());
				}
			}

			void SetLookAt(ROID entityId, const Vec3& target, float weight) override
			{
				WithRig("SetLookAt", entityId, [&target, weight](IK::IDollRig& rig) { rig.LookAt().SetLookAt(target, weight); });
				DropPairedLook(entityId);
			}

			void ClearLookAt(ROID entityId) override
			{
				WithRig("ClearLookAt", entityId, [](IK::IDollRig& rig) { rig.LookAt().ClearLookAt(); });
				DropPairedLook(entityId);
			}

			void SetLookAtBones(ROID entityId, const fstring& chainBones, const fstring& eyeBones) override
			{
				WithRig("SetLookAtBones", entityId, [&chainBones, &eyeBones](IK::IDollRig& rig) { rig.LookAt().SetLookAtBones(chainBones, eyeBones); });
			}

			void SetLookAtLimits(ROID entityId, Degrees yaw, Degrees pitchUp, Degrees pitchDown, Degrees eyeYaw, Degrees eyePitch) override
			{
				WithRig("SetLookAtLimits", entityId, [=](IK::IDollRig& rig)
					{
						IK::LookAtSettings settings = rig.LookAt().GetLookAtSettings();
						settings.yawLimit = ValidAngle("SetLookAtLimits", yaw, 180.0f);
						settings.pitchUpLimit = ValidAngle("SetLookAtLimits", pitchUp, 89.0f);
						settings.pitchDownLimit = ValidAngle("SetLookAtLimits", pitchDown, 89.0f);
						settings.eyeYawLimit = ValidAngle("SetLookAtLimits", eyeYaw, 90.0f);
						settings.eyePitchLimit = ValidAngle("SetLookAtLimits", eyePitch, 89.0f);
						rig.LookAt().SetLookAtSettings(settings);
					}
				);
			}

			[[nodiscard]] static float ValidAngle(cstr functionName, Degrees angle, float maxDegrees)
			{
				float degrees = angle.degrees;
				if (!isfinite(degrees) || degrees < 0 || degrees > maxDegrees)
				{
					Throw(0, "%s: %g degrees was not in the range 0 to %g", functionName, degrees, maxDegrees);
				}
				return degrees;
			}

			[[nodiscard]] static float ValidRange(cstr functionName, cstr what, float value, float maxValue)
			{
				if (!isfinite(value) || value < 0 || value > maxValue)
				{
					Throw(0, "%s: %s was %g. It has to be in the range 0 to %g", functionName, what, value, maxValue);
				}
				return value;
			}

			void SetLookAtRates(ROID entityId, float turnRate, float blendRate) override
			{
				WithRig("SetLookAtRates", entityId, [=](IK::IDollRig& rig)
					{
						IK::LookAtSettings settings = rig.LookAt().GetLookAtSettings();
						settings.turnRate = ValidRange("SetLookAtRates", "turnRate", turnRate, 1000.0f);
						settings.blendRate = ValidRange("SetLookAtRates", "blendRate", blendRate, 1000.0f);
						rig.LookAt().SetLookAtSettings(settings);
					}
				);
			}

			float GetLookDirection(ROID entityId, Vec3& worldDirection) override
			{
				IK::IDollRig& rig = GetRig("GetLookDirection", entityId);
				auto body = Components::API::ForIBodyComponent::Get(entityId);
				Matrix4x4 model = body ? body->Model() : Matrix4x4::Identity();
				const auto& report = rig.LastReport();
				Vec3 d;
				TransformDirection(model, report.lookDirection, OUT d);
				worldDirection = Normalize(d);
				return report.lookWeight;
			}

			void EnableFootIK(ROID entityId, boolean32 isEnabled) override
			{
				WithRig("EnableFootIK", entityId, [isEnabled](IK::IDollRig& rig) { rig.Feet().EnableFootIK(isEnabled ? true : false); });
			}

			void SetFootBones(ROID entityId, const fstring& leftLeg, const fstring& rightLeg, const fstring& pelvis) override
			{
				WithRig("SetFootBones", entityId, [&](IK::IDollRig& rig) { rig.Feet().SetFootBones(leftLeg, rightLeg, pelvis); });
			}

			void SetFootLimits(ROID entityId, float maxPelvisDrop, float maxPelvisRaise, float maxStepUp, float maxStepDown, Degrees maxFootTilt) override
			{
				WithRig("SetFootLimits", entityId, [=](IK::IDollRig& rig)
					{
						IK::FootSettings settings = rig.Feet().GetFootSettings();
						settings.maxPelvisDrop = ValidRange("SetFootLimits", "maxPelvisDrop", maxPelvisDrop, 2.0f);
						settings.maxPelvisRaise = ValidRange("SetFootLimits", "maxPelvisRaise", maxPelvisRaise, 2.0f);
						settings.maxStepUp = ValidRange("SetFootLimits", "maxStepUp", maxStepUp, 2.0f);
						settings.maxStepDown = ValidRange("SetFootLimits", "maxStepDown", maxStepDown, 2.0f);
						settings.maxFootTilt = ValidAngle("SetFootLimits", maxFootTilt, 80.0f);
						rig.Feet().SetFootSettings(settings);
					}
				);
			}

			void SetFootRates(ROID entityId, float rate, float blendRate) override
			{
				WithRig("SetFootRates", entityId, [=](IK::IDollRig& rig)
					{
						IK::FootSettings settings = rig.Feet().GetFootSettings();
						settings.rate = ValidRange("SetFootRates", "rate", rate, 1000.0f);
						settings.blendRate = ValidRange("SetFootRates", "blendRate", blendRate, 1000.0f);
						rig.Feet().SetFootSettings(settings);
					}
				);
			}

			void SetLegStretch(ROID entityId, float maxStretch) override
			{
				WithRig("SetLegStretch", entityId, [=](IK::IDollRig& rig)
					{
						if (!isfinite(maxStretch) || maxStretch < 0.5f || maxStretch > 1.0f)
						{
							Throw(0, "SetLegStretch: maxStretch was %g. It has to be in the range 0.5 to 1", maxStretch);
						}
						IK::FootSettings settings = rig.Feet().GetFootSettings();
						settings.maxLegStretch = maxStretch;
						rig.Feet().SetFootSettings(settings);
					}
				);
			}

			float GetPelvisOffset(ROID entityId) override
			{
				return GetRig("GetPelvisOffset", entityId).LastReport().pelvisOffset;
			}

			void SetLimbTarget(ROID entityId, const fstring& chainBones, const Vec3& target, const Vec3& pole, float weight) override
			{
				WithRig("SetLimbTarget", entityId, [&](IK::IDollRig& rig) { rig.Limbs().SetLimbTarget(chainBones, target, pole, weight); });
				DropPairedLimb(entityId, chainBones);
				NoteHostArm(entityId, chainBones, weight > 0);
			}

			void ClearLimbTarget(ROID entityId, const fstring& chainBones) override
			{
				WithRig("ClearLimbTarget", entityId, [&](IK::IDollRig& rig) { rig.Limbs().ClearLimbTarget(chainBones); });
				DropPairedLimb(entityId, chainBones);
				NoteHostArm(entityId, chainBones, false);
			}

			float GetLimbWeight(ROID entityId, const fstring& chainBones) override
			{
				float weight = 0;
				WithRig("GetLimbWeight", entityId, [&](IK::IDollRig& rig) { weight = rig.Limbs().LimbWeight(chainBones); });
				return weight;
			}

			void SetHandRates(ROID entityId, float limbBlendRate, float gripBlendRate) override
			{
				WithRig("SetHandRates", entityId, [=](IK::IDollRig& rig)
					{
						IK::HandSettings settings = rig.Limbs().GetHandSettings();
						settings.limbBlendRate = ValidRange("SetHandRates", "limbBlendRate", limbBlendRate, 1000.0f);
						settings.gripBlendRate = ValidRange("SetHandRates", "gripBlendRate", gripBlendRate, 1000.0f);
						rig.Limbs().SetHandSettings(settings);
					}
				);
			}

			void SetLimbEndOrientation(ROID entityId, const fstring& chainBones, const Vec3& fingers, const Vec3& palm, float weight) override
			{
				WithRig("SetLimbEndOrientation", entityId, [&](IK::IDollRig& rig) { rig.Limbs().SetLimbEndOrientation(chainBones, fingers, palm, weight); });
				NoteHostArm(entityId, chainBones, weight > 0);
			}

			void SetLimbEndOffset(ROID entityId, const fstring& chainBones, const Vec3& localOffset) override
			{
				WithRig("SetLimbEndOffset", entityId, [&](IK::IDollRig& rig) { rig.Limbs().SetLimbEndOffset(chainBones, localOffset); });
			}

			void SetWristLimits(ROID entityId, Degrees maxSwing, Degrees maxTwist) override
			{
				WithRig("SetWristLimits", entityId, [=](IK::IDollRig& rig)
					{
						IK::HandSettings settings = rig.Limbs().GetHandSettings();
						settings.maxWristSwing = ValidAngle("SetWristLimits", maxSwing, 180.0f);
						settings.maxForearmTwist = ValidAngle("SetWristLimits", maxTwist, 180.0f);
						rig.Limbs().SetHandSettings(settings);
					}
				);
			}

			void SetGrip(ROID entityId, const fstring& fingers, float curl, float weight) override
			{
				WithRig("SetGrip", entityId, [&](IK::IDollRig& rig) { rig.Grips().SetGrip(fingers, curl, weight); });
			}

			void ClearGrip(ROID entityId, const fstring& fingers) override
			{
				WithRig("ClearGrip", entityId, [&](IK::IDollRig& rig) { rig.Grips().ClearGrip(fingers); });
			}

			float GetGripWeight(ROID entityId, const fstring& fingers) override
			{
				float weight = 0;
				WithRig("GetGripWeight", entityId, [&](IK::IDollRig& rig) { weight = rig.Grips().GripWeight(fingers); });
				return weight;
			}

			void SetGripLimits(ROID entityId, Degrees joint1, Degrees joint2, Degrees joint3, Degrees joint4) override
			{
				WithRig("SetGripLimits", entityId, [=](IK::IDollRig& rig)
					{
						IK::HandSettings settings = rig.Limbs().GetHandSettings();
						settings.maxCurl[0] = ValidAngle("SetGripLimits", joint1, 180.0f);
						settings.maxCurl[1] = ValidAngle("SetGripLimits", joint2, 180.0f);
						settings.maxCurl[2] = ValidAngle("SetGripLimits", joint3, 180.0f);
						settings.maxCurl[3] = ValidAngle("SetGripLimits", joint4, 180.0f);
						rig.Limbs().SetHandSettings(settings);
					}
				);
			}

			void SetReachBones(ROID entityId, const fstring& chainBones, const fstring& clavicleBone) override
			{
				WithRig("SetReachBones", entityId, [&](IK::IDollRig& rig) { rig.Reach().SetLimbReachBones(chainBones, clavicleBone); });
			}

			void ClearReachBones(ROID entityId, const fstring& chainBones) override
			{
				WithRig("ClearReachBones", entityId, [&](IK::IDollRig& rig) { rig.Reach().ClearLimbReachBones(chainBones); });
			}

			void SetReachSpine(ROID entityId, const fstring& spineBones) override
			{
				WithRig("SetReachSpine", entityId, [&](IK::IDollRig& rig) { rig.Reach().SetReachSpine(spineBones); });
			}

			void SetReachLimits(ROID entityId, float startFraction, Degrees maxClavicleTurn, Degrees maxSpineTurn, float blendRate) override
			{
				WithRig("SetReachLimits", entityId, [=](IK::IDollRig& rig)
					{
						IK::ReachSettings settings = rig.Reach().GetReachSettings();
						settings.startFraction = ValidRange("SetReachLimits", "startFraction", startFraction, 1.0f);
						settings.maxClavicleTurn = Degrees{ ValidAngle("SetReachLimits", maxClavicleTurn, 90.0f) };
						settings.maxSpineTurn = Degrees{ ValidAngle("SetReachLimits", maxSpineTurn, 90.0f) };
						settings.blendRate = ValidRange("SetReachLimits", "blendRate", blendRate, 1000.0f);
						rig.Reach().SetReachSettings(settings);
					}
				);
			}

			// ---- Hand contacts ----

			void GetDefaultHandContact(Rococo::Dolls::HandContact& out) override
			{
				IK::HandContactTarget t;
				out.worldPoint = t.worldPoint;
				out.worldNormal = t.worldNormal;
				out.worldUp = t.worldUp;
				out.weight = t.weight;
				out.blendRate = t.blendRate;
				out.maxReachFraction = t.maxReachFraction;
				out.palmOffset = t.palmOffset;
			}

			[[nodiscard]] static IK::EHandContactKind ToContactKind(Rococo::MPlat::EHandContactKindInterop kind)
			{
				switch (kind)
				{
				case Rococo::MPlat::EHandContactKindInterop::None:       return IK::EHandContactKind::None;
				case Rococo::MPlat::EHandContactKindInterop::WallBrace:  return IK::EHandContactKind::WallBrace;
				case Rococo::MPlat::EHandContactKindInterop::LedgeGrab:  return IK::EHandContactKind::LedgeGrab;
				case Rococo::MPlat::EHandContactKindInterop::DoorHandle: return IK::EHandContactKind::DoorHandle;
				case Rococo::MPlat::EHandContactKindInterop::PropReach:  return IK::EHandContactKind::PropReach;
				case Rococo::MPlat::EHandContactKindInterop::Poke:       return IK::EHandContactKind::Poke;
				default:
					Throw(0, "IDollHouse.SetHandContact: unknown contact kind %d", (int)kind);
				}
			}

			void SetHandContact(ROID entityId, const fstring& chainBones, Rococo::MPlat::EHandContactKindInterop kind, const Rococo::Dolls::HandContact& contact) override
			{
				IK::HandContactTarget t;
				t.kind = ToContactKind(kind);
				t.worldPoint = contact.worldPoint;
				t.worldNormal = contact.worldNormal;
				t.worldUp = contact.worldUp;
				t.weight = contact.weight;
				t.blendRate = contact.blendRate;
				t.maxReachFraction = contact.maxReachFraction;
				t.palmOffset = contact.palmOffset;
				WithRig("SetHandContact", entityId, [&](IK::IDollRig& rig) { rig.Contacts().SetHandContact(chainBones, t); });
				DropPairedLimb(entityId, chainBones);
				NoteHostArm(entityId, chainBones, t.kind != IK::EHandContactKind::None && t.weight > 0);
			}

			void ClearHandContact(ROID entityId, const fstring& chainBones) override
			{
				bool hadContact = false;
				WithRig("ClearHandContact", entityId, [&](IK::IDollRig& rig) { hadContact = rig.Contacts().HasHandContact(chainBones); rig.Contacts().ClearHandContact(chainBones); });
				if (hadContact)
				{
					NoteHostArm(entityId, chainBones, false);
				}
			}

			boolean32 HasHandContact(ROID entityId, const fstring& chainBones) override
			{
				bool hasContact = false;
				WithRig("HasHandContact", entityId, [&](IK::IDollRig& rig) { hasContact = rig.Contacts().HasHandContact(chainBones); });
				return hasContact ? 1 : 0;
			}

			// ---- Reaching, see rococo.dolls.reach.h ----

			[[nodiscard]] static IK::EReachHand ToReachHand(Rococo::MPlat::EReachHandInterop hand)
			{
				switch (hand)
				{
				case Rococo::MPlat::EReachHandInterop::None:  return IK::EReachHand::None;
				case Rococo::MPlat::EReachHandInterop::Left:  return IK::EReachHand::Left;
				case Rococo::MPlat::EReachHandInterop::Right: return IK::EReachHand::Right;
				case Rococo::MPlat::EReachHandInterop::Auto:  return IK::EReachHand::Auto;
				default:
					Throw(0, "IDollHouse: unknown reach hand %d", (int)hand);
				}
			}

			[[nodiscard]] static Rococo::MPlat::EReachHandInterop FromReachHand(IK::EReachHand hand)
			{
				switch (hand)
				{
				case IK::EReachHand::Left:  return Rococo::MPlat::EReachHandInterop::Left;
				case IK::EReachHand::Right: return Rococo::MPlat::EReachHandInterop::Right;
				case IK::EReachHand::Auto:  return Rococo::MPlat::EReachHandInterop::Auto;
				default:                    return Rococo::MPlat::EReachHandInterop::None;
				}
			}

			[[nodiscard]] static IK::EReachKind ToReachKind(Rococo::MPlat::EReachKindInterop kind)
			{
				switch (kind)
				{
				case Rococo::MPlat::EReachKindInterop::Press: return IK::EReachKind::Press;
				case Rococo::MPlat::EReachKindInterop::Grip:  return IK::EReachKind::Grip;
				default:
					Throw(0, "IDollHouse.StartReach: unknown reach kind %d", (int)kind);
				}
			}

			// The reach of an entity, made with its rig on first use
			IK::IDollReach& GetReach(cstr functionName, ROID entityId)
			{
				IK::IDollRig& rig = GetRig(functionName, entityId);
				IKBody& b = GetIKBody(functionName, entityId);
				if (!b.reach)
				{
					b.reach = IK::CreateDollReach(rig);
				}
				return *b.reach;
			}

			// Script errors in reach calls name the call
			template<class FN> void WithReach(cstr functionName, ROID entityId, FN fn)
			{
				IK::IDollReach& reach = GetReach(functionName, entityId);
				try
				{
					fn(reach);
				}
				catch (IException& ex)
				{
					Throw(ex.ErrorCode(), "IDollHouse.%s: %s", functionName, ex.Message());
				}
			}

			// The pose and model matrix of a bound entity, for a reach to measure the arms on
			Skinning::ISkeletonPose& ReachPose(cstr functionName, ROID entityId, OUT Matrix4x4& model, OUT Ref<ISkeletonComponent>& skeleton)
			{
				IKBody& b = GetIKBody(functionName, entityId);
				auto* pose = BoundPose(entityId, b.subModel, OUT skeleton);
				if (!pose)
				{
					Throw(0, "IDollHouse.%s: the entity has no pose", functionName);
				}
				auto body = Components::API::ForIBodyComponent::Get(entityId);
				model = body ? body->Model() : Matrix4x4::Identity();
				return *pose;
			}

			// Gives the walk back an arm the reach took once the arm's contact has eased out
			void GiveBackReachArms(IKBody& b)
			{
				for (int32 i = 0; i < 2; i++)
				{
					if (!b.reachTookArm[i])
					{
						continue;
					}

					cstr chain = b.reach->ArmChain(i == 0 ? IK::EReachHand::Left : IK::EReachHand::Right);
					if (*chain == 0 || !b.rig->Contacts().HasHandContact(chain))
					{
						b.reachTookArm[i] = false;
						if (*chain) NoteHostArm(b.id, chain, false);
					}
				}
			}

			void SetReachArms(ROID entityId, const fstring& leftArm, const fstring& rightArm) override
			{
				WithReach("SetReachArms", entityId, [&](IK::IDollReach& reach) { reach.SetArms(leftArm, rightArm); });
			}

			void SetReachHandPoints(ROID entityId, Rococo::MPlat::EReachHandInterop side, const Vec3& fingertip, const Vec3& palm) override
			{
				WithReach("SetReachHandPoints", entityId, [&](IK::IDollReach& reach)
					{
						IK::EReachHand hand = ToReachHand(side);
						reach.SetFingertip(hand, fingertip);
						reach.SetPalm(hand, palm);
					}
				);
			}

			void SetReachSight(ROID entityId, const Vec3& worldEye) override
			{
				WithReach("SetReachSight", entityId, [&](IK::IDollReach& reach) { reach.SetSight(worldEye); });
			}

			void ClearReachSight(ROID entityId) override
			{
				WithReach("ClearReachSight", entityId, [](IK::IDollReach& reach) { reach.ClearSight(); });
			}

			void SetReachHandBusy(ROID entityId, Rococo::MPlat::EReachHandInterop side, boolean32 isBusy) override
			{
				WithReach("SetReachHandBusy", entityId, [&](IK::IDollReach& reach) { reach.SetHandBusy(ToReachHand(side), isBusy != 0); });
			}

			void GetReachSettings(ROID entityId, Rococo::Dolls::ReachConfig& out) override
			{
				const IK::DollReachSettings& s = GetReach("GetReachSettings", entityId).Settings();
				out.blendRate = s.blendRate;
				out.maxReachFraction = s.maxReachFraction;
				out.pressOffset = s.pressOffset;
				out.gripOffset = s.gripOffset;
				out.contactMetres = s.contactMetres;
				out.outOfReachSeconds = s.outOfReachSeconds;
				out.maxReachSeconds = s.maxReachSeconds;
				out.extraReachMetres = s.extraReachMetres;
				out.stretchMetres = s.stretchMetres;
			}

			void SetReachSettings(ROID entityId, const Rococo::Dolls::ReachConfig& in) override
			{
				IK::DollReachSettings s;
				s.blendRate = in.blendRate;
				s.maxReachFraction = in.maxReachFraction;
				s.pressOffset = in.pressOffset;
				s.gripOffset = in.gripOffset;
				s.contactMetres = in.contactMetres;
				s.outOfReachSeconds = in.outOfReachSeconds;
				s.maxReachSeconds = in.maxReachSeconds;
				s.extraReachMetres = in.extraReachMetres;
				s.stretchMetres = in.stretchMetres;
				WithReach("SetReachSettings", entityId, [&s](IK::IDollReach& reach) { reach.SetSettings(s); });
			}

			Rococo::MPlat::EReachHandInterop ChooseReachHand(ROID entityId, const Vec3& worldPoint, Rococo::MPlat::EReachHandInterop hand) override
			{
				IK::EReachHand chosen = IK::EReachHand::None;
				WithReach("ChooseReachHand", entityId, [&](IK::IDollReach& reach)
					{
						Matrix4x4 model;
						Ref<ISkeletonComponent> skeleton;
						auto& pose = ReachPose("ChooseReachHand", entityId, OUT model, OUT skeleton);
						chosen = reach.ChooseHand(pose, model, worldPoint, ToReachHand(hand));
					}
				);
				return FromReachHand(chosen);
			}

			Rococo::MPlat::EReachHandInterop StartReach(ROID entityId, Rococo::MPlat::EReachKindInterop kind, const Vec3& worldPoint, const Vec3& worldNormal, const Vec3& worldAxis, Rococo::MPlat::EReachHandInterop hand) override
			{
				IK::EReachHand chosen = IK::EReachHand::None;
				WithReach("StartReach", entityId, [&](IK::IDollReach& reach)
					{
						IK::ReachTarget t;
						t.kind = ToReachKind(kind);
						t.worldPoint = worldPoint;
						t.worldNormal = worldNormal;
						t.worldAxis = worldAxis;
						Matrix4x4 model;
						Ref<ISkeletonComponent> skeleton;
						auto& pose = ReachPose("StartReach", entityId, OUT model, OUT skeleton);
						chosen = reach.Start(pose, model, t, ToReachHand(hand));
					}
				);

				if (chosen != IK::EReachHand::None)
				{
					IKBody& b = GetIKBody("StartReach", entityId);
					int32 i = chosen == IK::EReachHand::Left ? 0 : 1;
					b.reachTookArm[i] = true;
					DropPairedLimb(entityId, b.reach->ArmChain(chosen));
					NoteHostArm(entityId, b.reach->ArmChain(chosen), true);
				}
				return FromReachHand(chosen);
			}

			void MoveReachTarget(ROID entityId, const Vec3& worldPoint, const Vec3& worldNormal, const Vec3& worldAxis) override
			{
				WithReach("MoveReachTarget", entityId, [&](IK::IDollReach& reach)
					{
						IK::ReachTarget t;
						t.kind = reach.Status().kind;
						t.worldPoint = worldPoint;
						t.worldNormal = worldNormal;
						t.worldAxis = worldAxis;
						reach.MoveTarget(t);
					}
				);
			}

			boolean32 ActOnReach(ROID entityId) override
			{
				bool isActing = false;
				WithReach("ActOnReach", entityId, [&isActing](IK::IDollReach& reach) { isActing = reach.Act(); });
				return isActing ? 1 : 0;
			}

			void ReleaseReach(ROID entityId) override
			{
				WithReach("ReleaseReach", entityId, [](IK::IDollReach& reach) { reach.Release(); });
			}

			Rococo::MPlat::EReachStateInterop GetReachState(ROID entityId) override
			{
				switch (GetReach("GetReachState", entityId).Status().state)
				{
				case IK::EReachState::Reaching:  return Rococo::MPlat::EReachStateInterop::Reaching;
				case IK::EReachState::Contact:   return Rococo::MPlat::EReachStateInterop::Contact;
				case IK::EReachState::Acting:    return Rococo::MPlat::EReachStateInterop::Acting;
				case IK::EReachState::Releasing: return Rococo::MPlat::EReachStateInterop::Releasing;
				default:                         return Rococo::MPlat::EReachStateInterop::Idle;
				}
			}

			Rococo::MPlat::EReachHandInterop GetReachHand(ROID entityId) override
			{
				return FromReachHand(GetReach("GetReachHand", entityId).Status().hand);
			}

			void GetReachReport(ROID entityId, Rococo::Dolls::ReachReport& out) override
			{
				const IK::ReachStatus& s = GetReach("GetReachReport", entityId).Status();
				out.weight = s.weight;
				out.gap = s.gap;
				out.stateSeconds = s.stateSeconds;
				out.isOutOfReach = s.isOutOfReach ? 1 : 0;
				out.isStretched = s.isStretched ? 1 : 0;
				out.contacts = s.contacts;
			}

			// ---- Posture ----

			void SetPosture(ROID entityId, Rococo::MPlat::EPostureInterop posture) override
			{
				IK::EPosture p;
				switch (posture)
				{
				case Rococo::MPlat::EPostureInterop::Standing:  p = IK::EPosture::Standing; break;
				case Rococo::MPlat::EPostureInterop::Crouching: p = IK::EPosture::Crouching; break;
				case Rococo::MPlat::EPostureInterop::Seated:    p = IK::EPosture::Seated; break;
				default:
					Throw(0, "IDollHouse.SetPosture: unknown posture %d", (int)posture);
				}
				WithRig("SetPosture", entityId, [p](IK::IDollRig& rig) { rig.Posture().SetPosture(p); });
			}

			Rococo::MPlat::EPostureInterop GetPosture(ROID entityId) override
			{
				switch (GetRig("GetPosture", entityId).Posture().GetPosture())
				{
				case IK::EPosture::Crouching: return Rococo::MPlat::EPostureInterop::Crouching;
				case IK::EPosture::Seated:    return Rococo::MPlat::EPostureInterop::Seated;
				default:                      return Rococo::MPlat::EPostureInterop::Standing;
				}
			}

			void GetPostureSettings(ROID entityId, Rococo::Dolls::PostureConfig& out) override
			{
				const IK::PostureSettings& s = GetRig("GetPostureSettings", entityId).Posture().GetPostureSettings();
				out.crouchDropMetres = s.crouchDropMetres;
				out.seatDropMetres = s.seatDropMetres;
				out.blendRate = s.blendRate;
				out.crouchSpeedFraction = s.crouchSpeedFraction;
				out.crouchSpinePitch = s.crouchSpinePitch;
				out.seatSpinePitch = s.seatSpinePitch;
			}

			void SetPostureSettings(ROID entityId, const Rococo::Dolls::PostureConfig& in) override
			{
				IK::PostureSettings s;
				s.crouchDropMetres = in.crouchDropMetres;
				s.seatDropMetres = in.seatDropMetres;
				s.blendRate = in.blendRate;
				s.crouchSpeedFraction = in.crouchSpeedFraction;
				s.crouchSpinePitch = in.crouchSpinePitch;
				s.seatSpinePitch = in.seatSpinePitch;
				WithRig("SetPostureSettings", entityId, [&s](IK::IDollRig& rig) { rig.Posture().SetPostureSettings(s); });
			}

			// ---- Two dolls ----

			// The other doll of a pairing, its sub model and the bone, which must be bound, other than the doll itself and, for a bone, have the bone. Throws otherwise
			void ResolvePairedDoll(cstr functionName, ROID entityId, ROID otherDollId, cstr boneName, OUT IKBody::PairedTarget& p)
			{
				if (otherDollId == entityId)
				{
					Throw(0, "IDollHouse.%s: entity #%llX cannot pair with itself", functionName, (unsigned long long) entityId.Value());
				}

				DollBody other = GetDollBody(functionName, otherDollId);
				if (!Components::API::ForIBodyComponent::Get(otherDollId))
				{
					Throw(0, "IDollHouse.%s: entity #%llX has no body component", functionName, (unsigned long long) otherDollId.Value());
				}

				p.other = otherDollId;
				p.otherSubModel = &other.subModel;
				if (boneName)
				{
					p.bone = other.subModel.GetBoneIndex(boneName);
					if (p.bone < 0)
					{
						Throw(0, "IDollHouse.%s: sub model '%s' of entity #%llX has no bone '%s'", functionName, other.subModel.Name(), (unsigned long long) otherDollId.Value(), boneName);
					}
				}
			}

			[[nodiscard]] static bool SameChain(cstr a, cstr b)
			{
				// Bone lists compare by their names, whatever separates them
				auto next = [](cstr& s, char* name, size_t capacity)
					{
						while (*s == ' ' || *s == ',' || *s == '\t') s++;
						size_t n = 0;
						while (*s && *s != ' ' && *s != ',' && *s != '\t')
						{
							if (n + 1 < capacity) name[n++] = *s;
							s++;
						}
						name[n] = 0;
						return n > 0;
					};

				char x[128], y[128];
				for (;;)
				{
					bool hasX = next(a, x, sizeof x);
					bool hasY = next(b, y, sizeof y);
					if (hasX != hasY) return false;
					if (!hasX) return true;
					if (!EqI(x, y)) return false;
				}
			}

			void DropPairedLook(ROID entityId)
			{
				IKBody* b = FindIKBody(entityId);
				if (b) b->hasPairedLook = false;
			}

			void DropPairedLimb(ROID entityId, cstr chainBones)
			{
				IKBody* b = FindIKBody(entityId);
				if (!b) return;
				for (auto i = b->pairedLimbs.begin(); i != b->pairedLimbs.end(); ++i)
				{
					if (SameChain(i->chain, chainBones))
					{
						b->pairedLimbs.erase(i);
						return;
					}
				}
			}

			void SetLookAtDoll(ROID viewerId, ROID targetDollId, const fstring& targetBoneName, float weight) override
			{
				IKBody::PairedTarget p;
				ResolvePairedDoll("SetLookAtDoll", viewerId, targetDollId, (cstr) targetBoneName, OUT p);
				if (!isfinite(weight))
				{
					Throw(0, "IDollHouse.SetLookAtDoll: the weight was not finite");
				}
				p.weight = weight < 0 ? 0.0f : (weight > 1.0f ? 1.0f : weight);

				Vec3 point;
				if (!TryGetPairedPoint(p, OUT point))
				{
					Throw(0, "IDollHouse.SetLookAtDoll: the bone '%s' of entity #%llX has no world position", (cstr) targetBoneName, (unsigned long long) targetDollId.Value());
				}

				WithRig("SetLookAtDoll", viewerId, [&](IK::IDollRig& rig) { rig.LookAt().SetLookAt(point, p.weight); });
				IKBody& b = GetIKBody("SetLookAtDoll", viewerId);
				b.pairedLook = p;
				b.hasPairedLook = true;
			}

			void AddPairedLimb(cstr functionName, ROID entityId, const fstring& limbChain, IKBody::PairedTarget& p, const Vec3& localOffset, float weight)
			{
				if (!isfinite(localOffset.x) || !isfinite(localOffset.y) || !isfinite(localOffset.z) || !isfinite(weight))
				{
					Throw(0, "IDollHouse.%s: the offset and weight have to be finite", functionName);
				}

				p.localOffset = localOffset;
				p.weight = weight < 0 ? 0.0f : (weight > 1.0f ? 1.0f : weight);
				p.chain = limbChain;

				Vec3 point;
				if (!TryGetPairedPoint(p, OUT point))
				{
					Throw(0, "IDollHouse.%s: the target on entity #%llX has no world position", functionName, (unsigned long long) p.other.Value());
				}

				// The rig checks the chain and makes its slot now, so a bad chain throws here and not in a later frame
				WithRig(functionName, entityId, [&](IK::IDollRig& rig) { rig.Limbs().SetLimbTargetBending(limbChain, point, p.weight); });

				IKBody& b = GetIKBody(functionName, entityId);
				for (auto& q : b.pairedLimbs)
				{
					if (SameChain(q.chain, limbChain))
					{
						q = p;
						NoteHostArm(entityId, limbChain, p.weight > 0);
						return;
					}
				}
				b.pairedLimbs.push_back(p);
				NoteHostArm(entityId, limbChain, p.weight > 0);
			}

			void SetLimbTargetOnDollBone(ROID entityId, const fstring& limbChain, ROID otherDollId, const fstring& otherBoneName, const Vec3& localOffset, float weight) override
			{
				IKBody::PairedTarget p;
				ResolvePairedDoll("SetLimbTargetOnDollBone", entityId, otherDollId, (cstr) otherBoneName, OUT p);
				AddPairedLimb("SetLimbTargetOnDollBone", entityId, limbChain, p, localOffset, weight);
			}

			void SetLimbTargetOnDollProp(ROID entityId, const fstring& limbChain, ROID otherDollId, ROID otherPropId, const Vec3& localOffset, float weight) override
			{
				IKBody::PairedTarget p;
				ResolvePairedDoll("SetLimbTargetOnDollProp", entityId, otherDollId, nullptr, OUT p);
				const PropSocket& s = GetHeldProp("SetLimbTargetOnDollProp", otherDollId, otherPropId);
				p.prop = otherPropId;
				p.bone = s.bone;
				AddPairedLimb("SetLimbTargetOnDollProp", entityId, limbChain, p, localOffset, weight);
			}

			void ClearPairedTargets(ROID entityId) override
			{
				IKBody* b = FindIKBody(entityId);
				if (!b || !b->rig)
				{
					return;
				}

				if (b->hasPairedLook)
				{
					b->hasPairedLook = false;
					b->rig->LookAt().ClearLookAt();
				}

				std::vector<IKBody::PairedTarget> limbs;
				limbs.swap(b->pairedLimbs);
				for (auto& p : limbs)
				{
					b->rig->Limbs().ClearLimbTarget(p.chain);
					NoteHostArm(entityId, p.chain, false);
				}
			}

			int32 GetPairedTargetCount(ROID entityId) override
			{
				IKBody* b = FindIKBody(entityId);
				return b ? (int32)b->pairedLimbs.size() + (b->hasPairedLook ? 1 : 0) : 0;
			}

			void GetIKReport(ROID entityId, Rococo::Dolls::IKReport& out) override
			{
				const IK::RigReport& r = GetRig("GetIKReport", entityId).LastReport();
				out.lookWeight = r.lookWeight;
				out.lookYaw = Degrees{ r.lookGoal.yaw };
				out.lookPitch = Degrees{ r.lookGoal.pitch };
				out.footWeight = r.footWeight;
				out.pelvisOffset = r.pelvisOffset;
				out.leftFootLift = r.footLift[0];
				out.rightFootLift = r.footLift[1];
				out.leftFootPlanted = r.footPlanted[0] ? 1 : 0;
				out.rightFootPlanted = r.footPlanted[1] ? 1 : 0;
				out.limbsSolved = r.limbsSolved;
				out.limbsOutOfReach = r.limbsOutOfReach;
				out.endsOriented = r.endsOriented;
				out.endsClamped = r.endsClamped;
				out.fingersCurled = r.fingersCurled;
				out.limbsAssisted = r.limbsAssisted;
				out.spineTurn = r.spineTurn;
				out.clavicleTurn = r.clavicleTurn;
				out.eyeYaw = r.eyeYaw;
				out.eyePitch = r.eyePitch;
				out.eyeDirection = r.eyeDirection;
				out.leanPitch = r.leanPitch;
				out.leanRoll = r.leanRoll;
				out.pelvisLift = r.pelvisLift;
				out.leftFootPush = r.footPush[0];
				out.rightFootPush = r.footPush[1];
				out.springSpinePitch = r.springSpinePitch;
				out.springSpineRoll = r.springSpineRoll;
				out.springSpineYaw = r.springSpineYaw;
				out.springHeadPitch = r.springHeadPitch;
				out.springHeadYaw = r.springHeadYaw;
				out.springLimbOffset = r.springLimbOffset;
				out.breathPitch = r.breathPitch;
				out.breathLift = r.breathLift;
				out.breathPhase = r.breathPhase;
				out.contactsActive = r.contactsActive;
				out.contactsReached = r.contactsReached;
				out.contactWeight = r.contactWeight;
				out.contactGap = r.contactGap;
				out.postureDrop = r.postureDrop;
				out.crouchBlend = r.crouchBlend;
				out.seatBlend = r.seatBlend;
				out.posturePitch = r.posturePitch;
			}

			void SetFootPushLift(ROID entityId, boolean32 isEnabled, float maxPelvisLift) override
			{
				WithRig("SetFootPushLift", entityId, [=](IK::IDollRig& rig)
					{
						IK::FootSettings settings = rig.Feet().GetFootSettings();
						settings.allowPelvisLift = isEnabled ? true : false;
						settings.maxPelvisLift = ValidRange("SetFootPushLift", "maxPelvisLift", maxPelvisLift, 2.0f);
						rig.Feet().SetFootSettings(settings);
					}
				);
			}

			void ApplySpineImpulse(ROID entityId, Degrees pitchRate, Degrees rollRate, Degrees yawRate) override
			{
				WithRig("ApplySpineImpulse", entityId, [=](IK::IDollRig& rig) { rig.Springs().ApplySpineImpulse(pitchRate, rollRate, yawRate); });
			}

			void ApplyHeadImpulse(ROID entityId, Degrees pitchRate, Degrees yawRate) override
			{
				WithRig("ApplyHeadImpulse", entityId, [=](IK::IDollRig& rig) { rig.Springs().ApplyHeadImpulse(pitchRate, yawRate); });
			}

			void ApplyLimbImpulse(ROID entityId, const fstring& chainBones, const Vec3& worldVelocity) override
			{
				WithRig("ApplyLimbImpulse", entityId, [&](IK::IDollRig& rig) { rig.Springs().ApplyLimbImpulse(chainBones, worldVelocity); });
			}

			void GetSpringSettings(ROID entityId, Rococo::Dolls::SpringConfig& out) override
			{
				const IK::SpringSettings& s = GetRig("GetSpringSettings", entityId).Springs().GetSpringSettings();
				out.stiffness = s.stiffness;
				out.damping = s.damping;
				out.maxAngle = s.maxAngle;
				out.maxOffset = s.maxOffset;
			}

			void SetSpringSettings(ROID entityId, const Rococo::Dolls::SpringConfig& in) override
			{
				IK::SpringSettings s;
				s.stiffness = in.stiffness;
				s.damping = in.damping;
				s.maxAngle = in.maxAngle;
				s.maxOffset = in.maxOffset;
				WithRig("SetSpringSettings", entityId, [&s](IK::IDollRig& rig) { rig.Springs().SetSpringSettings(s); });
			}

			void SetBreathingBones(ROID entityId, const fstring& chestBones, const fstring& shoulderBones) override
			{
				WithRig("SetBreathingBones", entityId, [&](IK::IDollRig& rig) { rig.Breathing().SetBreathingBones(chestBones, shoulderBones); });
			}

			void GetBreathingSettings(ROID entityId, Rococo::Dolls::BreathConfig& out) override
			{
				const IK::BreathingSettings& s = GetRig("GetBreathingSettings", entityId).Breathing().GetBreathingSettings();
				out.enabled = s.enabled ? 1 : 0;
				out.rateHz = s.rateHz;
				out.chestPitch = s.chestPitch;
				out.shoulderLift = s.shoulderLift;
				out.exertedRateScale = s.exertedRateScale;
				out.exertedDepthScale = s.exertedDepthScale;
				out.exertion = s.exertion;
			}

			void SetBreathingSettings(ROID entityId, const Rococo::Dolls::BreathConfig& in) override
			{
				IK::BreathingSettings s;
				s.enabled = in.enabled ? true : false;
				s.rateHz = in.rateHz;
				s.chestPitch = in.chestPitch;
				s.shoulderLift = in.shoulderLift;
				s.exertedRateScale = in.exertedRateScale;
				s.exertedDepthScale = in.exertedDepthScale;
				s.exertion = in.exertion;
				WithRig("SetBreathingSettings", entityId, [&s](IK::IDollRig& rig) { rig.Breathing().SetBreathingSettings(s); });
			}

			void SetEyeBones(ROID entityId, const fstring& eyeBones) override
			{
				WithRig("SetEyeBones", entityId, [&eyeBones](IK::IDollRig& rig) { rig.Eyes().SetEyeBones(eyeBones); });
			}

			void GetEyeSettings(ROID entityId, Rococo::Dolls::EyeConfig& out) override
			{
				const IK::EyeSettings& s = GetRig("GetEyeSettings", entityId).Eyes().GetEyeSettings();
				out.maxYaw = s.maxYaw;
				out.maxPitch = s.maxPitch;
				out.trackRate = s.trackRate;
				out.saccadeSeconds = s.saccadeSeconds;
				out.saccadeAmplitude = s.saccadeAmplitude;
				out.saccadeSeed = s.saccadeSeed;
			}

			void SetEyeSettings(ROID entityId, const Rococo::Dolls::EyeConfig& in) override
			{
				IK::EyeSettings s;
				s.maxYaw = in.maxYaw;
				s.maxPitch = in.maxPitch;
				s.trackRate = in.trackRate;
				s.saccadeSeconds = in.saccadeSeconds;
				s.saccadeAmplitude = in.saccadeAmplitude;
				s.saccadeSeed = in.saccadeSeed;
				WithRig("SetEyeSettings", entityId, [&s](IK::IDollRig& rig) { rig.Eyes().SetEyeSettings(s); });
			}

			void SetWalkSpine(ROID entityId, const fstring& spineBones) override
			{
				WithRig("SetWalkSpine", entityId, [&spineBones](IK::IDollRig& rig) { rig.Spine().SetLeanSpine(spineBones); });
			}

			// ---- Procedural walking, see rococo.dolls.walk.h ----

			// A script that targets an arm the walk swings takes it from the walk until it clears the target
			void NoteHostArm(ROID entityId, cstr chainBones, bool isBusy)
			{
				IKBody* b = FindIKBody(entityId);
				if (!b || !b->walker)
				{
					return;
				}

				EWalkSide side = b->walker->ArmOfChain(chainBones);
				if (side != EWalkSide::None)
				{
					b->walker->SetArmBusy(side, isBusy);
				}
			}

			// The walker of an entity, made with its rig on first use
			IK::IDollWalker& GetWalker(cstr functionName, ROID entityId)
			{
				IK::IDollRig& rig = GetRig(functionName, entityId);
				IKBody& b = GetIKBody(functionName, entityId);
				if (!b.walker)
				{
					b.walker = IK::CreateDollWalker(rig, b.subModel->GetBoneArray());
				}
				return *b.walker;
			}

			template<class FN> void WithWalker(cstr functionName, ROID entityId, FN fn)
			{
				IK::IDollWalker& walker = GetWalker(functionName, entityId);
				try
				{
					fn(walker);
				}
				catch (IException& ex)
				{
					Throw(ex.ErrorCode(), "IDollHouse.%s: %s", functionName, ex.Message());
				}
			}

			void SetWalkLegs(ROID entityId, const fstring& leftLeg, const fstring& rightLeg) override
			{
				WithWalker("SetWalkLegs", entityId, [&](IK::IDollWalker& walker) { walker.SetLegs(leftLeg, rightLeg); });
			}

			void SetWalkArms(ROID entityId, const fstring& leftArm, const fstring& rightArm) override
			{
				WithWalker("SetWalkArms", entityId, [&](IK::IDollWalker& walker) { walker.SetArms(leftArm, rightArm); });
			}

			void GetWalkSettings(ROID entityId, Rococo::Dolls::WalkConfig& out) override
			{
				const IK::WalkSettings& s = GetWalker("GetWalkSettings", entityId).GetSettings();
				out.speed = s.speed;
				out.stepSeconds = s.stepSeconds;
				out.doubleSupportSeconds = s.doubleSupportSeconds;
				out.maxStepMetres = s.maxStepMetres;
				out.acceleration = s.acceleration;
				out.turnRate = s.turnRate;
				out.turnSlowdown = s.turnSlowdown;
				out.triggerMetres = s.triggerMetres;
				out.turnTriggerMetres = s.turnTriggerMetres;
				out.maxFootTwist = s.maxFootTwist;
				out.settleMetres = s.settleMetres;
				out.forcedStepReach = s.forcedStepReach;
				out.leashStartReach = s.leashStartReach;
				out.leashEndReach = s.leashEndReach;
				out.leashStartDropMetres = s.leashStartDropMetres;
				out.leashEndDropMetres = s.leashEndDropMetres;
				out.liftMetres = s.liftMetres;
				out.crouchMetres = s.crouchMetres;
				out.bobMetres = s.bobMetres;
				out.shiftMetres = s.shiftMetres;
				out.pelvisForwardMetres = s.pelvisForwardMetres;
				out.legStretch = s.legStretch;
				out.riseRate = s.riseRate;
				out.maxPelvisDropMetres = s.maxPelvisDropMetres;
				out.kneePoleMetres = s.kneePoleMetres;
				out.maxStepUpMetres = s.maxStepUpMetres;
				out.maxStepDownMetres = s.maxStepDownMetres;
				out.orientFeet = s.orientFeet ? 1 : 0;
				out.alignToFloor = s.alignToFloor ? 1 : 0;
				out.maxAnklePitch = s.maxAnklePitch;
				out.maxAnkleRoll = s.maxAnkleRoll;
				out.toeOffPitch = s.toeOffPitch;
				out.heelStrikePitch = s.heelStrikePitch;
				out.footSettleRate = s.footSettleRate;
				out.tightrope = s.tightrope;
				out.armSwingMetres = s.armSwingMetres;
				out.armHangFraction = s.armHangFraction;
				out.armOutwardsMetres = s.armOutwardsMetres;
				out.strafeSpeedFraction = s.strafeSpeedFraction;
				out.backpedalSpeedFraction = s.backpedalSpeedFraction;
				out.footClearanceMetres = s.footClearanceMetres;
				out.strafeSwingOutMetres = s.strafeSwingOutMetres;
				out.ballStrikePitch = s.ballStrikePitch;
				out.pivotTurnRate = s.pivotTurnRate;
				out.runThresholdSpeed = s.runThresholdSpeed;
				out.runSpeed = s.runSpeed;
				out.runStepSeconds = s.runStepSeconds;
				out.runFlightSeconds = s.runFlightSeconds;
				out.runMaxStepMetres = s.runMaxStepMetres;
				out.runLiftMetres = s.runLiftMetres;
				out.runCrouchMetres = s.runCrouchMetres;
				out.runBounceMetres = s.runBounceMetres;
				out.runAcceleration = s.runAcceleration;
				out.runBlendRate = s.runBlendRate;
				out.runArmSwingMetres = s.runArmSwingMetres;
				out.runArmHangFraction = s.runArmHangFraction;
				out.runLandingImpact = s.runLandingImpact;
				out.landingDipMetres = s.landingDipMetres;
				out.maxLandingDipMetres = s.maxLandingDipMetres;
				out.landingStiffness = s.landingStiffness;
				out.landingDamping = s.landingDamping;
				out.autoLandingDropMetres = s.autoLandingDropMetres;
				out.leanPerAcceleration = s.leanPerAcceleration;
				out.runLean = s.runLean;
				out.walkLean = s.walkLean;
				out.bankPerAcceleration = s.bankPerAcceleration;
				out.maxLeanPitch = s.maxLeanPitch;
				out.maxLeanRoll = s.maxLeanRoll;
				out.leanRate = s.leanRate;
				out.stairMinRiseMetres = s.stairMinRiseMetres;
				out.stairStrideFraction = s.stairStrideFraction;
				out.stairLiftExtraMetres = s.stairLiftExtraMetres;
				out.stairLeanUp = s.stairLeanUp;
				out.stairLeanDown = s.stairLeanDown;
				out.stairBlendRate = s.stairBlendRate;
				out.facingDeadZone = s.facingDeadZone;
				out.maxTorsoTwist = s.maxTorsoTwist;
				out.torsoTwistRate = s.torsoTwistRate;
			}

			void SetWalkSettings(ROID entityId, const Rococo::Dolls::WalkConfig& in) override
			{
				IK::WalkSettings s;
				s.speed = in.speed;
				s.stepSeconds = in.stepSeconds;
				s.doubleSupportSeconds = in.doubleSupportSeconds;
				s.maxStepMetres = in.maxStepMetres;
				s.acceleration = in.acceleration;
				s.turnRate = in.turnRate;
				s.turnSlowdown = in.turnSlowdown;
				s.triggerMetres = in.triggerMetres;
				s.turnTriggerMetres = in.turnTriggerMetres;
				s.maxFootTwist = in.maxFootTwist;
				s.settleMetres = in.settleMetres;
				s.forcedStepReach = in.forcedStepReach;
				s.leashStartReach = in.leashStartReach;
				s.leashEndReach = in.leashEndReach;
				s.leashStartDropMetres = in.leashStartDropMetres;
				s.leashEndDropMetres = in.leashEndDropMetres;
				s.liftMetres = in.liftMetres;
				s.crouchMetres = in.crouchMetres;
				s.bobMetres = in.bobMetres;
				s.shiftMetres = in.shiftMetres;
				s.pelvisForwardMetres = in.pelvisForwardMetres;
				s.legStretch = in.legStretch;
				s.riseRate = in.riseRate;
				s.maxPelvisDropMetres = in.maxPelvisDropMetres;
				s.kneePoleMetres = in.kneePoleMetres;
				s.maxStepUpMetres = in.maxStepUpMetres;
				s.maxStepDownMetres = in.maxStepDownMetres;
				s.orientFeet = in.orientFeet != 0;
				s.alignToFloor = in.alignToFloor != 0;
				s.maxAnklePitch = in.maxAnklePitch;
				s.maxAnkleRoll = in.maxAnkleRoll;
				s.toeOffPitch = in.toeOffPitch;
				s.heelStrikePitch = in.heelStrikePitch;
				s.footSettleRate = in.footSettleRate;
				s.tightrope = in.tightrope;
				s.armSwingMetres = in.armSwingMetres;
				s.armHangFraction = in.armHangFraction;
				s.armOutwardsMetres = in.armOutwardsMetres;
				s.strafeSpeedFraction = in.strafeSpeedFraction;
				s.backpedalSpeedFraction = in.backpedalSpeedFraction;
				s.footClearanceMetres = in.footClearanceMetres;
				s.strafeSwingOutMetres = in.strafeSwingOutMetres;
				s.ballStrikePitch = in.ballStrikePitch;
				s.pivotTurnRate = in.pivotTurnRate;
				s.runThresholdSpeed = in.runThresholdSpeed;
				s.runSpeed = in.runSpeed;
				s.runStepSeconds = in.runStepSeconds;
				s.runFlightSeconds = in.runFlightSeconds;
				s.runMaxStepMetres = in.runMaxStepMetres;
				s.runLiftMetres = in.runLiftMetres;
				s.runCrouchMetres = in.runCrouchMetres;
				s.runBounceMetres = in.runBounceMetres;
				s.runAcceleration = in.runAcceleration;
				s.runBlendRate = in.runBlendRate;
				s.runArmSwingMetres = in.runArmSwingMetres;
				s.runArmHangFraction = in.runArmHangFraction;
				s.runLandingImpact = in.runLandingImpact;
				s.landingDipMetres = in.landingDipMetres;
				s.maxLandingDipMetres = in.maxLandingDipMetres;
				s.landingStiffness = in.landingStiffness;
				s.landingDamping = in.landingDamping;
				s.autoLandingDropMetres = in.autoLandingDropMetres;
				s.leanPerAcceleration = in.leanPerAcceleration;
				s.runLean = in.runLean;
				s.walkLean = in.walkLean;
				s.bankPerAcceleration = in.bankPerAcceleration;
				s.maxLeanPitch = in.maxLeanPitch;
				s.maxLeanRoll = in.maxLeanRoll;
				s.leanRate = in.leanRate;
				s.stairMinRiseMetres = in.stairMinRiseMetres;
				s.stairStrideFraction = in.stairStrideFraction;
				s.stairLiftExtraMetres = in.stairLiftExtraMetres;
				s.stairLeanUp = in.stairLeanUp;
				s.stairLeanDown = in.stairLeanDown;
				s.stairBlendRate = in.stairBlendRate;
				s.facingDeadZone = in.facingDeadZone;
				s.maxTorsoTwist = in.maxTorsoTwist;
				s.torsoTwistRate = in.torsoTwistRate;
				WithWalker("SetWalkSettings", entityId, [&](IK::IDollWalker& walker) { walker.SetSettings(s); });
			}

			void StartWalk(ROID entityId) override
			{
				DollBody body = GetDollBody("StartWalk", entityId);
				auto bodyComponent = Components::API::ForIBodyComponent::Get(entityId);
				Matrix4x4 model = bodyComponent ? bodyComponent->Model() : Matrix4x4::Identity();
				WithWalker("StartWalk", entityId, [&](IK::IDollWalker& walker) { walker.Start(body.pose, model, CurrentFloor()); });
			}

			void StartWalkMoving(ROID entityId, const Vec3& velocity) override
			{
				DollBody body = GetDollBody("StartWalkMoving", entityId);
				auto bodyComponent = Components::API::ForIBodyComponent::Get(entityId);
				Matrix4x4 model = bodyComponent ? bodyComponent->Model() : Matrix4x4::Identity();
				WithWalker("StartWalkMoving", entityId, [&](IK::IDollWalker& walker) { walker.StartMoving(body.pose, model, CurrentFloor(), velocity); });
			}

			void SetWalkTimeStep(ROID entityId, float seconds) override
			{
				if (!(seconds >= 0 && seconds <= 0.25f))
				{
					Throw(0, "IDollHouse.SetWalkTimeStep: %g s has to be from 0 to 0.25 s", seconds);
				}
				GetWalker("SetWalkTimeStep", entityId);
				GetIKBody("SetWalkTimeStep", entityId).walkTimeStep = seconds;
			}

			void SetWalkIntent(ROID entityId, const Vec3& direction, float speed) override
			{
				GetWalker("SetWalkIntent", entityId);
				IKBody& b = GetIKBody("SetWalkIntent", entityId);
				WithWalker("SetWalkIntent", entityId, [&](IK::IDollWalker& w) { w.SetIntent(IK::WalkIntent{ direction, speed, b.walkFacing }); });
				b.walkSpeed = speed;
			}

			void SetWalkFacing(ROID entityId, const Vec3& facing) override
			{
				GetWalker("SetWalkFacing", entityId);
				IKBody& b = GetIKBody("SetWalkFacing", entityId);
				if (!isfinite(facing.x) || !isfinite(facing.y))
				{
					Throw(0, "IDollHouse.SetWalkFacing: the facing has to be finite");
				}
				// The facing goes with the speed of the last SetWalkIntent, and a zero direction keeps its direction
				Vec3 flat{ facing.x, facing.y, 0 };
				WithWalker("SetWalkFacing", entityId, [&](IK::IDollWalker& w) { w.SetIntent(IK::WalkIntent{ Vec3{ 0, 0, 0 }, b.walkSpeed, flat }); });
				b.walkFacing = flat;
			}

			void NotifyWalkLanding(ROID entityId, float impactSpeed) override
			{
				WithWalker("NotifyWalkLanding", entityId, [impactSpeed](IK::IDollWalker& walker) { walker.NotifyLanding(impactSpeed); });
			}

			void StopWalk(ROID entityId) override
			{
				WithWalker("StopWalk", entityId, [](IK::IDollWalker& walker) { walker.Stop(); });
			}

			Rococo::MPlat::EWalkStateInterop GetWalkState(ROID entityId) override
			{
				switch (GetWalker("GetWalkState", entityId).Report().state)
				{
				case EWalkState::Standing: return Rococo::MPlat::EWalkStateInterop::Standing;
				case EWalkState::Walking:  return Rococo::MPlat::EWalkStateInterop::Walking;
				case EWalkState::Settling: return Rococo::MPlat::EWalkStateInterop::Settling;
				case EWalkState::EasingIn: return Rococo::MPlat::EWalkStateInterop::EasingIn;
				default:                   return Rococo::MPlat::EWalkStateInterop::Off;
				}
			}

			Rococo::MPlat::EWalkFootInterop GetWalkSwingFoot(ROID entityId) override
			{
				switch (GetWalker("GetWalkSwingFoot", entityId).Report().swingFoot)
				{
				case EWalkSide::Left:  return Rococo::MPlat::EWalkFootInterop::Left;
				case EWalkSide::Right: return Rococo::MPlat::EWalkFootInterop::Right;
				default:               return Rococo::MPlat::EWalkFootInterop::None;
				}
			}

			void GetWalkStatus(ROID entityId, Rococo::Dolls::WalkStatus& out) override
			{
				const IK::WalkReport& r = GetWalker("GetWalkStatus", entityId).Report();
				out.swingProgress = r.swingProgress;
				out.steps = r.steps;
				out.forcedSteps = r.forcedSteps;
				out.outOfReachFrames = r.outOfReachFrames;
				out.speed = r.speed;
				out.heading = r.heading;
				out.root = r.root;
				out.forward = r.forward;
				out.pelvisDrop = r.pelvisDrop;
				out.stagger = r.stagger;
				out.worstOffset = r.worstOffset;
				out.leftAnkle = r.feet[0].ankle;
				out.rightAnkle = r.feet[1].ankle;
				out.leftSoleUp = r.feet[0].soleUp;
				out.rightSoleUp = r.feet[1].soleUp;
				out.leftHeel = r.feet[0].heel;
				out.rightHeel = r.feet[1].heel;
				out.leftBall = r.feet[0].ball;
				out.rightBall = r.feet[1].ball;
				out.leftFloorHeight = r.feet[0].floorHeight;
				out.rightFloorHeight = r.feet[1].floorHeight;
				out.leftRoll = r.feet[0].roll;
				out.rightRoll = r.feet[1].roll;
				out.leftSlopePitch = r.feet[0].slopePitch;
				out.rightSlopePitch = r.feet[1].slopePitch;
				out.leftSlopeRoll = r.feet[0].slopeRoll;
				out.rightSlopeRoll = r.feet[1].slopeRoll;
				out.leftReach = r.feet[0].reach;
				out.rightReach = r.feet[1].reach;
				out.leftPlanted = r.feet[0].isPlanted ? 1 : 0;
				out.rightPlanted = r.feet[1].isPlanted ? 1 : 0;
				out.velocity = r.velocity;
				out.travelHeading = r.travelHeading;
				out.hasFacing = r.hasFacing ? 1 : 0;
				out.isAirborne = r.isAirborne ? 1 : 0;
				out.flightFrames = r.flightFrames;
				out.runBlend = r.runBlend;
				out.landings = r.landings;
				out.landingDip = r.landingDip;
				out.footGap = r.footGap;
				out.crossoverFrames = r.crossoverFrames;
				out.leanPitch = r.leanPitch;
				out.leanRoll = r.leanRoll;
				out.stairBlend = r.stairBlend;
				out.isOnStairs = r.isOnStairs ? 1 : 0;
				out.stairSteps = r.stairSteps;
				out.worstSolePenetration = r.worstSolePenetration;
			}

			void GetWalkWorldPoint(ROID entityId, const Vec3& bodyPoint, Vec3& worldPoint) override
			{
				worldPoint = GetWalker("GetWalkWorldPoint", entityId).ToWorldPoint(bodyPoint);
			}

			void GetWalkWorldDirection(ROID entityId, const Vec3& bodyDirection, Vec3& worldDirection) override
			{
				worldDirection = GetWalker("GetWalkWorldDirection", entityId).ToWorldDirection(bodyDirection);
			}

			void SetIKForward(ROID entityId, const Vec3& modelForward) override
			{
				WithRig("SetIKForward", entityId, [&](IK::IDollRig& rig) { rig.SetModelForward(modelForward); });
			}

			void FollowIK(ROID appendageId, ROID leaderId) override
			{
				if (appendageId == leaderId)
				{
					Throw(0, "IDollHouse.FollowIK: an entity cannot follow itself");
				}

				IKBody& leader = GetIKBody("FollowIK", leaderId);
				if (leader.leader)
				{
					Throw(0, "IDollHouse.FollowIK: entity #%llX follows another, so it cannot lead", (unsigned long long) leaderId.Value());
				}

				IKBody& appendage = GetIKBody("FollowIK", appendageId); // may move leader in the vector, so leader is not used after this

				for (auto& b : ikBodies)
				{
					if (b.leader == appendageId)
					{
						Throw(0, "IDollHouse.FollowIK: entity #%llX leads others, so it cannot follow", (unsigned long long) appendageId.Value());
					}
				}

				appendage.leader = leaderId;
				appendage.leaderSubModel = nullptr;
			}

			void ClearIK(ROID entityId) override
			{
				for (auto i = ikBodies.begin(); i != ikBodies.end(); ++i)
				{
					if (i->id == entityId)
					{
						Ref<ISkeletonComponent> skeleton;
						auto* pose = BoundPose(i->id, i->subModel, OUT skeleton);
						if (pose && pose->HasIKCorrections())
						{
							pose->ClearIKCorrections();
							skeleton->MarkPaletteStale();
						}
						ikBodies.erase(i);
						break;
					}
				}

				for (auto& b : ikBodies)
				{
					if (b.leader == entityId)
					{
						b.leader = ROID();
					}
				}
			}

			void ClearIKFloor() override
			{
				testFloor->Clear();
			}

			void SetIKFloorPlane(float baseHeight, const Vec3& normal) override
			{
				testFloor->SetPlane(baseHeight, normal);
			}

			void AddIKFloorStep(float x0, float y0, float x1, float y1, float height) override
			{
				testFloor->AddStep(x0, y0, x1, y1, height);
			}

			void AddIKFloorRamp(const Vec2& start, const Vec2& end, float width, float startHeight, float endHeight) override
			{
				try
				{
					testFloor->AddRamp(start, end, width, startHeight, endHeight);
				}
				catch (IException& ex)
				{
					Throw(ex.ErrorCode(), "IDollHouse.AddIKFloorRamp: %s", ex.Message());
				}
			}

			// Builds a bind pose mesh from the LOD
			// The doll's UE style cm, left handed coordinates are converted to Rococo metres and right handed coordinates, see rococo.dolls.ue.h
			// There is a single mesh for the whole LOD. Sections only differ by their material, which is a placeholder flat colour
			// If a skin is given then each vertex also gets its bone weights. Otherwise the mesh is static.
			void BakeBindPoseMesh(cstr meshName, const Geometry::ILod& lod, const Skinning::ISubModelSkin* skin)
			{
				auto vertices = lod.GetVertexArray();
				auto weights = skin ? skin->VertexWeights() : ArrayInternal<Skinning::SkinWeights4>{ nullptr, 0 };

				std::vector<ObjectVertex> converted;
				converted.resize(vertices.nElements);

				for (size_t i = 0; i < vertices.nElements; i++)
				{
					const Geometry::Vertex& src = vertices.data[i];
					ObjectVertex& dest = converted[i];
					dest.position = src.position;
					dest.normal = src.normal;
					dest.uv = src.uv;

					if constexpr (flipV)
					{
						dest.uv.y = 1.0f - src.uv.y;
					}
					dest.material = GetPlaceholderMaterial(0);
				}

				meshes.Begin(to_fstring(meshName));

				for (int32 sectionIndex = 0; sectionIndex < lod.GetSectionCount(); sectionIndex++)
				{
					const Geometry::ISection& section = lod.GetSection(sectionIndex);
					MaterialVertexData material = GetPlaceholderMaterial(section.MaterialIndex());

					auto triangles = section.GetTriangleArray();
					for (size_t i = 0; i < triangles.nElements; i++)
					{
						// The loader guarantees triangle indices are within the vertex array
						Geometry::Triangle t = triangles.data[i];

						ObjectVertex a = converted[t.A];
						ObjectVertex b = converted[t.B];
						ObjectVertex c = converted[t.C];
						a.material = b.material = c.material = material;

						meshes.AddTriangle(a, b, c);

						if (skin)
						{
							meshes.AddBoneWeights(ToBoneWeights(weights.data[t.A]), ToBoneWeights(weights.data[t.B]), ToBoneWeights(weights.data[t.C]));
						}
					}
				}

				// The mesh is static and we do not need the vertices again on the CPU
				meshes.End(false, false);

				if (skin)
				{
					meshes.SetSpecialAmbientShader(to_fstring(meshName), to_fstring(skinnedAmbientVS), to_fstring(skinnedAmbientPS), false);
					meshes.SetSpecialSpotlightShader(to_fstring(meshName), to_fstring(skinnedSpotlightVS), to_fstring(skinnedSpotlightPS), false);
				}
			}

			static BoneWeights ToBoneWeights(const Skinning::SkinWeights4& w)
			{
				// Palette indices are in the range 0 to BONE_MATRIX_CAPACITY-1, which fits in 16 bits
				BoneWeights result;
				for (int k = 0; k < BoneWeights::MAX_BONES_PER_VERTEX; k++)
				{
					result.index[k] = (uint16) w.bone[k];
					result.weight[k] = w.weight[k];
				}
				return result;
			}

			// Creates the rendering meshes associated with the model on the GPU
			// Each sub model gets a static bind pose mesh, and a skinned mesh that is the same in the bind pose
			// This is called as the doll is loaded, and an exception thrown here discards the doll, so we also discard the meshes
			void MapToRenderer(const IDollModel& model)
			{
				std::vector<HString> createdMeshes;
				std::vector<SkinKey> createdSkins;

				try
				{
					for (int32 subModelIndex = 0; subModelIndex < model.SubModelCount(); subModelIndex++)
					{
						const Geometry::ISubModel& subModel = model.GetSubModel(subModelIndex);
						const Geometry::ILod& lod = subModel.Lod(0);

						// Build the skin first, as it throws if the sub model has too many bones to fit in a palette
						AutoFree<Skinning::ISubModelSkin> skin = Skinning::BuildSubModelSkin(lod, (int32) subModel.GetBoneArray().nElements, BoneMatrices::BONE_MATRIX_CAPACITY);

						char meshName[MAX_FQ_NAME_LEN + 1];
						FormatDollMeshName(meshName, model.Name(), subModel.Name(), 0);

						// Record the name first, as MeshBuilder::Delete ignores meshes that do not exist
						createdMeshes.push_back(meshName);

						BakeBindPoseMesh(meshName, lod, nullptr);

						char skinnedMeshName[MAX_FQ_NAME_LEN + 1];
						FormatSkinnedDollMeshName(skinnedMeshName, model.Name(), subModel.Name(), 0);

						createdMeshes.push_back(skinnedMeshName);

						BakeBindPoseMesh(skinnedMeshName, lod, skin);

						SkinKey key(model.Id().value, subModelIndex);
						createdSkins.push_back(key);
						auto paletteBones = skin->PaletteBones();
						skinnedSubModels[key].paletteBones.assign(paletteBones.data, paletteBones.data + paletteBones.nElements);
					}
				}
				catch (...)
				{
					// If the failure was part way through a mesh, then the mesh builder is left expecting an End()
					meshes.Clear();

					for (const HString& meshName : createdMeshes)
					{
						meshes.Delete(to_fstring(meshName));
					}

					for (const SkinKey& key : createdSkins)
					{
						skinnedSubModels.erase(key);
					}

					throw;
				}
			}

			// Finds the sub model of the doll, or throws. The function name is used in the error messages
			const Geometry::ISubModel& FindSubModel(cstr functionName, IdDollModel id, const fstring& subModelName, int32& subModelIndex, cstr& dollName)
			{
				if (!id)
				{
					Throw(0, "IDollHouse.%s: Invalid doll id = 0", functionName);
				}

				auto* model = dollLoader.Find(id);
				if (!model)
				{
					Throw(0, "IDollHouse.%s: No doll with id %lld", functionName, (int64) id.value);
				}

				for (int32 i = 0; i < model->SubModelCount(); i++)
				{
					const Geometry::ISubModel& subModel = model->GetSubModel(i);
					if (Eq(subModel.Name(), subModelName))
					{
						subModelIndex = i;
						dollName = model->Name();
						return subModel;
					}
				}

				Throw(0, "IDollHouse.%s: Doll %s has no sub model named '%s'", functionName, model->Name(), (cstr) subModelName);
			}

			void AppendDollMeshName(IStringPopulator& populator, IdDollModel id, const fstring& subModelName, int32 lod) override
			{
				if (lod != 0)
				{
					Throw(0, "IDollHouse.AppendDollMeshName: Only LOD 0 is available as a renderer mesh. Requested LOD %d", lod);
				}

				int32 subModelIndex;
				cstr dollName;
				const Geometry::ISubModel& subModel = FindSubModel("AppendDollMeshName", id, subModelName, OUT subModelIndex, OUT dollName);

				char meshName[MAX_FQ_NAME_LEN + 1];
				FormatDollMeshName(meshName, dollName, subModel.Name(), lod);
				populator.Populate(meshName);
			}

			void AppendDollSkinnedMeshName(IStringPopulator& populator, IdDollModel id, const fstring& subModelName, int32 lod) override
			{
				if (lod != 0)
				{
					Throw(0, "IDollHouse.AppendDollSkinnedMeshName: Only LOD 0 is available as a renderer mesh. Requested LOD %d", lod);
				}

				int32 subModelIndex;
				cstr dollName;
				const Geometry::ISubModel& subModel = FindSubModel("AppendDollSkinnedMeshName", id, subModelName, OUT subModelIndex, OUT dollName);

				char meshName[MAX_FQ_NAME_LEN + 1];
				FormatSkinnedDollMeshName(meshName, dollName, subModel.Name(), lod);
				populator.Populate(meshName);
			}

			// The doll body of an entity that was bound with BindSkinnedBody. Throws if it was not, or if its skeleton or animation component was removed or unbound
			DollBody GetDollBody(cstr functionName, ROID entityId)
			{
				auto skeleton = Components::API::ForISkeletonComponent::Get(entityId);
				auto animation = Components::API::ForIAnimationComponent::Get(entityId);

				auto* pose = skeleton ? skeleton->DollPose() : nullptr;
				auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
				auto* mixer = animation ? animation->DollMixer() : nullptr;

				if (!pose || !subModel || !mixer)
				{
					Throw(0, "IDollHouse.%s: entity #%llX has not been bound to a doll with BindSkinnedBody", functionName, (unsigned long long) entityId.Value());
				}

				return DollBody{ skeleton, animation, *subModel, *pose, *mixer };
			}

			void BindSkinnedBody(ROID entityId, IdDollModel id, const fstring& subModelName) override
			{
				if (!entityId)
				{
					Throw(0, "IDollHouse.BindSkinnedBody: entity id was zero/invalid");
				}

				int32 subModelIndex;
				cstr dollName;
				const Geometry::ISubModel& subModel = FindSubModel("BindSkinnedBody", id, subModelName, OUT subModelIndex, OUT dollName);

				auto skin = skinnedSubModels.find(SkinKey(id.value, subModelIndex));
				if (skin == skinnedSubModels.end())
				{
					Throw(0, "IDollHouse.BindSkinnedBody: Doll %s sub model '%s' has no skinned mesh", dollName, (cstr) subModelName);
				}

				// The entity may already have the components, such as a skeleton component that IMobiles.Link added for the first person orientation, which is kept
				auto skeleton = Components::API::ForISkeletonComponent::Get(entityId);
				if (!skeleton)
				{
					skeleton = Components::API::ForISkeletonComponent::Add(entityId);
				}

				auto animation = Components::API::ForIAnimationComponent::Get(entityId);
				if (!animation)
				{
					animation = Components::API::ForIAnimationComponent::Add(entityId);
				}

				// Add returns an empty ref for an entity that is not active in the ECS
				if (!skeleton || !animation)
				{
					Throw(0, "IDollHouse.BindSkinnedBody: entity #%llX is not active in the ECS", (unsigned long long) entityId.Value());
				}

				const std::vector<int32>& paletteBones = skin->second.paletteBones;

				// A body bound twice starts again at the bind pose, and is not playing an animation. The components take ownership of the pose and the mixer.
				// The mixer is made first, so that if anything throws the entity keeps the pose and mixer it had, which match each other
				AutoFree<Skinning::IAnimationMixer> mixer = Skinning::CreateAnimationMixer(subModel.GetBoneArray());
				skeleton->BindDollPose(subModel, Skinning::CreateSkeletonPose(subModel.GetBoneArray()), { paletteBones.data(), paletteBones.size() });
				animation->BindDollMixer(mixer.Detach());
				hasBoundBodies = true;

				// A body bound again starts without IK. What it follows, or leads, is kept, and the bone maps are made again.
				// The walker and the reach refer to the rig, so they are freed before it. Leaving them would make the next SetWalkLegs call Stop on a freed rig
				IKBody* ik = FindIKBody(entityId);
				if (ik)
				{
					ik->reach = nullptr;
					ik->walker = nullptr;
					ik->rig = nullptr;
					ik->reachTookArm[0] = ik->reachTookArm[1] = false;
					ik->subModel = &subModel;
					ik->leaderSubModel = nullptr;
				}
			}

			boolean32 SetBoneRotation(ROID entityId, const fstring& boneName, Degrees aboutX, Degrees aboutY, Degrees aboutZ) override
			{
				DollBody body = GetDollBody("SetBoneRotation", entityId);

				int32 boneIndex = body.subModel.GetBoneIndex(boneName);
				if (boneIndex < 0)
				{
					return false;
				}

				body.pose.SetRotation(boneIndex, Matrix4x4::RotateRHAnticlockwiseXThenYThenZ(aboutX, aboutY, aboutZ));
				body.skeleton->MarkPaletteStale();
				return true;
			}

			void ResetPose(ROID entityId) override
			{
				DollBody body = GetDollBody("ResetPose", entityId);
				body.ResetPose();
			}

			void AppendDollModelName(IStringPopulator& populator, IdDollModel id) override
			{
				if (!id)
				{
					Throw(0, "IDollHouse.AppendDollModelName: Invalid doll id = 0");
				}

				auto* model = dollLoader.Find(id);
				populator.Populate(model->Name());
			}

			// The cannonical ping path of a resource, which is the source name used by the loaders
			void GetCanonicalPath(const fstring& pingPath, OUT U8FilePath& canPath)
			{
				U8FilePath sysPath;
				renderer.Installation().ConvertPingPathToSysPath(pingPath, OUT sysPath);
				renderer.Installation().ConvertSysPathToPingPath(sysPath, OUT canPath);
			}

			float LoadAnimation(const fstring& pingPath) override
			{
				U8FilePath canPath;
				GetCanonicalPath(pingPath, OUT canPath);

				auto* existing = animationLoader->Find(canPath);
				if (existing)
				{
					return existing->Duration();
				}

				// Loads the .anim.bin beside the source if it is current, otherwise parses the source and writes the .anim.bin
				auto& animation = animationLoader->LoadFromPingPath(canPath, renderer.Installation(), 256_megabytes, [](const IDollAnimation&) {});
				return animation.Duration();
			}

			const IDollAnimation& GetLoadedAnimation(cstr functionName, const fstring& pingPath)
			{
				U8FilePath canPath;
				GetCanonicalPath(pingPath, OUT canPath);

				auto* animation = animationLoader->Find(canPath);
				if (!animation)
				{
					Throw(0, "IDollHouse.%s: animation '%s' has not been loaded. Load it with LoadAnimation", functionName, (cstr) pingPath);
				}
				return *animation;
			}

			// Starts the animation on the body at time 0, replacing the one that was playing and any rotations set by SetBoneRotation. Returns the number of bones that have a channel
			// If blendSeconds is more than zero then the pose on show fades to the new animation over that time, and a zero blendSeconds snaps to it
			int32 StartAnimation(cstr functionName, DollBody& body, const IDollAnimation& animation, cstr animationName, boolean32 loop, float speed, float blendSeconds)
			{
				return StartSlotAnimation(functionName, body, EAnimationSlot::FullBody, animation, animationName, loop, speed, blendSeconds);
			}

			// As StartAnimation, on a body slot. The FullBody is StartAnimation as it was before slots
			int32 StartSlotAnimation(cstr functionName, DollBody& body, EAnimationSlot slot, const IDollAnimation& animation, cstr animationName, boolean32 loop, float speed, float blendSeconds)
			{
				if (!isfinite(speed))
				{
					Throw(0, "IDollHouse.%s: speed was not a finite number", functionName);
				}

				if (!isfinite(blendSeconds) || blendSeconds < 0.0f)
				{
					Throw(0, "IDollHouse.%s: blendSeconds was %f. It has to be zero or more", functionName, blendSeconds);
				}

				AutoFree<Skinning::IAnimationBinding> binding = Skinning::CreateAnimationBinding(animation, body.subModel.GetBoneArray());
				int32 matchedBones = binding->MatchedBoneCount();
				if (matchedBones == 0)
				{
					Throw(0, "IDollHouse.%s: none of the %d channels of animation '%s' matched a bone of sub model '%s'", functionName, animation.ChannelCount(), animationName, body.subModel.Name());
				}

				// The mixer throws if the slot has no bones (SetAnimationSlotBones) or the animation animates none of them
				int32 mixedBones = 0;
				try
				{
					mixedBones = body.mixer.PlaySlot(slot, animation, loop ? true : false, speed, blendSeconds);
				}
				catch (IException& ex)
				{
					Throw(ex.ErrorCode(), "IDollHouse.%s: animation '%s' on the %s slot of sub model '%s': %s", functionName, animationName, GetSlotName(slot), body.subModel.Name(), ex.Message());
				}

				body.pose.ResetPose();
				body.SampleAnimation();
				return mixedBones;
			}

			[[nodiscard]] static EAnimationSlot ToDollSlot(cstr functionName, Rococo::MPlat::EAnimationSlotInterop slot)
			{
				switch (slot)
				{
				case Rococo::MPlat::EAnimationSlotInterop::FullBody:  return EAnimationSlot::FullBody;
				case Rococo::MPlat::EAnimationSlotInterop::LowerBody: return EAnimationSlot::LowerBody;
				case Rococo::MPlat::EAnimationSlotInterop::UpperBody: return EAnimationSlot::UpperBody;
				case Rococo::MPlat::EAnimationSlotInterop::Head:      return EAnimationSlot::Head;
				}

				Throw(0, "IDollHouse.%s: %d is not a Rococo.Dolls.EAnimationSlot", functionName, (int32)slot);
			}

			[[nodiscard]] static Rococo::MPlat::EAnimationSlotInterop ToInteropSlot(EAnimationSlot slot)
			{
				switch (slot)
				{
				case EAnimationSlot::FullBody:  return Rococo::MPlat::EAnimationSlotInterop::FullBody;
				case EAnimationSlot::LowerBody: return Rococo::MPlat::EAnimationSlotInterop::LowerBody;
				case EAnimationSlot::UpperBody: return Rococo::MPlat::EAnimationSlotInterop::UpperBody;
				case EAnimationSlot::Head:      return Rococo::MPlat::EAnimationSlotInterop::Head;
				}

				Throw(0, "IDollHouse: %d is not an EAnimationSlot", (int32)slot);
			}

			[[nodiscard]] static bool IsAnySlotActive(const Skinning::IAnimationMixer& mixer)
			{
				for (int32 s = 0; s < ANIMATION_SLOT_COUNT; s++)
				{
					if (mixer.IsSlotPlaying((EAnimationSlot)s) || mixer.IsSlotBlending((EAnimationSlot)s))
					{
						return true;
					}
				}
				return false;
			}

			int32 SetAnimationSlotBones(ROID entityId, Rococo::MPlat::EAnimationSlotInterop slot, const fstring& rootBones) override
			{
				DollBody body = GetDollBody("SetAnimationSlotBones", entityId);
				EAnimationSlot dollSlot = ToDollSlot("SetAnimationSlotBones", slot);

				int32 slotBones = 0;
				try
				{
					slotBones = body.mixer.SetSlotBones(dollSlot, rootBones);
				}
				catch (IException& ex)
				{
					Throw(ex.ErrorCode(), "IDollHouse.SetAnimationSlotBones: sub model '%s': %s", body.subModel.Name(), ex.Message());
				}

				// The bones that change slots change what they show
				if (IsAnySlotActive(body.mixer))
				{
					body.SampleAnimation();
				}

				return slotBones;
			}

			Rococo::MPlat::EAnimationSlotInterop GetAnimationSlotOfBone(ROID entityId, const fstring& boneName) override
			{
				DollBody body = GetDollBody("GetAnimationSlotOfBone", entityId);
				if (body.subModel.GetBoneIndex(boneName) < 0)
				{
					Throw(0, "IDollHouse.GetAnimationSlotOfBone: sub model '%s' has no bone '%s'", body.subModel.Name(), (cstr) boneName);
				}
				return ToInteropSlot(body.mixer.BoneSlot(boneName));
			}

			int32 PlaySlotAnimation(ROID entityId, Rococo::MPlat::EAnimationSlotInterop slot, const fstring& pingPathAnimation, boolean32 loop, float speed, float blendSeconds) override
			{
				DollBody body = GetDollBody("PlaySlotAnimation", entityId);
				EAnimationSlot dollSlot = ToDollSlot("PlaySlotAnimation", slot);
				const IDollAnimation& animation = GetLoadedAnimation("PlaySlotAnimation", pingPathAnimation);
				return StartSlotAnimation("PlaySlotAnimation", body, dollSlot, animation, (cstr) pingPathAnimation, loop, speed, blendSeconds);
			}

			int32 PlaySlotPortfolioAnimation(ROID entityId, Rococo::MPlat::EAnimationSlotInterop slot, const fstring& shortName, boolean32 loop, float speed, float blendSeconds) override
			{
				DollBody body = GetDollBody("PlaySlotPortfolioAnimation", entityId);
				EAnimationSlot dollSlot = ToDollSlot("PlaySlotPortfolioAnimation", slot);
				IAnimationPortfolio* portfolio = body.animation->Portfolio();
				if (!portfolio)
				{
					Throw(0, "IDollHouse.PlaySlotPortfolioAnimation: entity #%llX has no animation portfolio. Give it one with BindAnimationPortfolio", (unsigned long long) entityId.Value());
				}

				const IDollAnimation& animation = portfolio->Get((cstr) shortName);
				return StartSlotAnimation("PlaySlotPortfolioAnimation", body, dollSlot, animation, (cstr) shortName, loop, speed, blendSeconds);
			}

			void StopSlotAnimation(ROID entityId, Rococo::MPlat::EAnimationSlotInterop slot, float blendSeconds) override
			{
				StopSlot("StopSlotAnimation", entityId, ToDollSlot("StopSlotAnimation", slot), blendSeconds);
			}

			void SetSlotAnimationTime(ROID entityId, Rococo::MPlat::EAnimationSlotInterop slot, float seconds) override
			{
				DollBody body = GetDollBody("SetSlotAnimationTime", entityId);
				EAnimationSlot dollSlot = ToDollSlot("SetSlotAnimationTime", slot);
				if (!body.mixer.IsSlotPlaying(dollSlot))
				{
					Throw(0, "IDollHouse.SetSlotAnimationTime: the %s slot of entity #%llX is not playing an animation", GetSlotName(dollSlot), (unsigned long long) entityId.Value());
				}

				body.mixer.SetSlotTime(dollSlot, seconds);
				body.SampleAnimation();
			}

			float GetSlotAnimationTime(ROID entityId, Rococo::MPlat::EAnimationSlotInterop slot) override
			{
				DollBody body = GetDollBody("GetSlotAnimationTime", entityId);
				return body.mixer.SlotTime(ToDollSlot("GetSlotAnimationTime", slot));
			}

			boolean32 IsSlotPlaying(ROID entityId, Rococo::MPlat::EAnimationSlotInterop slot) override
			{
				DollBody body = GetDollBody("IsSlotPlaying", entityId);
				return body.mixer.IsSlotPlaying(ToDollSlot("IsSlotPlaying", slot));
			}

			// Stops a slot, fading to its fallback over blendSeconds or at once. Stopping the FullBody at once with no other slot playing returns the body to the bind pose, as StopAnimation did before slots
			void StopSlot(cstr functionName, ROID entityId, EAnimationSlot slot, float blendSeconds)
			{
				DollBody body = GetDollBody(functionName, entityId);

				if (!isfinite(blendSeconds) || blendSeconds < 0.0f)
				{
					Throw(0, "IDollHouse.%s: blendSeconds was %f. It has to be zero or more", functionName, blendSeconds);
				}

				if (!body.mixer.IsSlotPlaying(slot) && !body.mixer.IsSlotBlending(slot))
				{
					return;
				}

				body.mixer.StopSlot(slot, blendSeconds);

				if (blendSeconds > 0.0f)
				{
					// The pose fades to the fallback as time passes, and Update does the sampling
					body.SampleAnimation();
				}
				else
				{
					body.ResetPose();
					if (IsAnySlotActive(body.mixer))
					{
						body.SampleAnimation();
					}
				}
			}

			int32 PlayAnimation(ROID entityId, const fstring& pingPathAnimation, boolean32 loop, float speed, float blendSeconds) override
			{
				DollBody body = GetDollBody("PlayAnimation", entityId);
				const IDollAnimation& animation = GetLoadedAnimation("PlayAnimation", pingPathAnimation);
				return StartAnimation("PlayAnimation", body, animation, (cstr) pingPathAnimation, loop, speed, blendSeconds);
			}

			IAnimationPortfolio& GetPortfolio(cstr functionName, const fstring& portfolioName)
			{
				auto* portfolio = portfolios->Find((cstr) portfolioName);
				if (!portfolio)
				{
					Throw(0, "IDollHouse.%s: there is no animation portfolio named '%s'. Create it with DefineAnimationPortfolio", functionName, (cstr) portfolioName);
				}
				return *portfolio;
			}

			void DefineAnimationPortfolio(const fstring& portfolioName, IdDollModel dollId, const fstring& subModelName) override
			{
				int32 subModelIndex;
				cstr dollName;
				const Geometry::ISubModel& subModel = FindSubModel("DefineAnimationPortfolio", dollId, subModelName, OUT subModelIndex, OUT dollName);

				if (portfolioName.length == 0)
				{
					Throw(0, "IDollHouse.DefineAnimationPortfolio: the portfolio name was blank");
				}

				// Scripts run again when they are changed, and the doll house outlives them. Defining a portfolio again for the same skeleton is accepted and changes nothing, as loading a doll twice is.
				IAnimationPortfolio* existing = portfolios->Find((cstr) portfolioName);
				if (existing != nullptr)
				{
					if (!(existing->Rig() == ComputeRigSignature(subModel.GetBoneArray())))
					{
						Throw(0, "IDollHouse.DefineAnimationPortfolio: there is already an animation portfolio named '%s', and it is for a different skeleton than sub model '%s' of doll %s", (cstr) portfolioName, subModel.Name(), dollName);
					}
					return;
				}

				(void) portfolios->Create((cstr) portfolioName, subModel.GetBoneArray());
			}

			float AddAnimationToPortfolio(const fstring& portfolioName, const fstring& shortName, const fstring& pingPathAnimation) override
			{
				IAnimationPortfolio& portfolio = GetPortfolio("AddAnimationToPortfolio", portfolioName);

				float duration = LoadAnimation(pingPathAnimation);
				const IDollAnimation& animation = GetLoadedAnimation("AddAnimationToPortfolio", pingPathAnimation);
				// Adding the same animation under the same name again, as a script that runs again does, changes nothing. A different animation under the name is an error.
				if (portfolio.Find((cstr) shortName) != &animation)
				{
					portfolio.Add((cstr) shortName, animation);
				}
				return duration;
			}

			int32 BindAnimationPortfolio(ROID entityId, const fstring& portfolioName, boolean32 allowPartialRig) override
			{
				DollBody body = GetDollBody("BindAnimationPortfolio", entityId);
				IAnimationPortfolio& portfolio = GetPortfolio("BindAnimationPortfolio", portfolioName);

				auto bones = body.subModel.GetBoneArray();
				portfolio.ThrowIfIncompatible(bones, allowPartialRig ? RigMatch::Partial : RigMatch::Exact);

				body.animation->SetPortfolio(&portfolio);
				return portfolio.Compare(bones).sharedBones;
			}

			int32 PlayPortfolioAnimation(ROID entityId, const fstring& shortName, boolean32 loop, float speed, float blendSeconds) override
			{
				DollBody body = GetDollBody("PlayPortfolioAnimation", entityId);
				IAnimationPortfolio* portfolio = body.animation->Portfolio();
				if (!portfolio)
				{
					Throw(0, "IDollHouse.PlayPortfolioAnimation: entity #%llX has no animation portfolio. Give it one with BindAnimationPortfolio", (unsigned long long) entityId.Value());
				}

				const IDollAnimation& animation = portfolio->Get((cstr) shortName);
				return StartAnimation("PlayPortfolioAnimation", body, animation, (cstr) shortName, loop, speed, blendSeconds);
			}

			int32 GetSectionCount(IdDollModel dollId, const fstring& subModelName) override
			{
				int32 subModelIndex;
				cstr dollName;
				const Geometry::ISubModel& subModel = FindSubModel("GetSectionCount", dollId, subModelName, OUT subModelIndex, OUT dollName);
				return subModel.Lod(0).GetSectionCount();
			}

			// Returns the section looks of the sub model, creating default looks if the sub model has none yet. Throws if the section index is out of range
			std::vector<SectionLook>& GetSectionLooks(cstr functionName, IdDollModel dollId, const Geometry::ISubModel& subModel, int32 subModelIndex, int32 sectionIndex)
			{
				int32 nSections = subModel.Lod(0).GetSectionCount();
				if (sectionIndex < 0 || sectionIndex >= nSections)
				{
					Throw(0, "IDollHouse.%s: section index %d is out of range. Sub model %s has %d sections [0, %d]", functionName, sectionIndex, subModel.Name(), nSections, nSections - 1);
				}

				auto& looks = sectionLooks[SkinKey(dollId.value, subModelIndex)];
				looks.resize(nSections);
				return looks;
			}

			// Gives the renderer meshes of the sub model the section ranges, shaders and textures of the section looks.
			// If every section has the default look, the meshes are given no sections, so they are drawn whole, as they were before any script dressed them
			void ApplySectionLooks(IdDollModel dollId, const Geometry::ISubModel& subModel, int32 subModelIndex, cstr dollName)
			{
				SkinKey key(dollId.value, subModelIndex);

				std::vector<RAL::RALMeshSection> sections;

				auto i = sectionLooks.find(key);
				if (i != sectionLooks.end())
				{
					bool isDefault = true;
					for (const SectionLook& look : i->second)
					{
						if (!look.IsDefault())
						{
							isDefault = false;
							break;
						}
					}

					if (isDefault)
					{
						sectionLooks.erase(i);
					}
					else
					{
						// The meshes were baked section by section, three vertices per triangle, so each section is a contiguous range of vertices
						const Geometry::ILod& lod = subModel.Lod(0);
						sections.resize(i->second.size());
						for (size_t s = 0; s < sections.size(); s++)
						{
							Texturing::SectionVertexRange range = Texturing::GetSectionVertexRange(lod, (int32) s);
							const SectionLook& look = i->second[s];

							RAL::RALMeshSection& section = sections[s];
							section.firstVertex = (uint32) range.firstVertex;
							section.vertexCount = (uint32) range.vertexCount;
							section.psAmbientShader = look.psAmbient;
							section.colour = look.colour;
							section.normal = look.normal;
							section.srmf = look.srmf;
							section.hairTangent = look.hairTangent;
							section.isHidden = look.isHidden;
							section.isTwoSided = look.isTwoSided;
							section.isAlphaClipped = look.isAlphaClipped;
						}
					}
				}

				char meshName[MAX_FQ_NAME_LEN + 1];
				FormatDollMeshName(meshName, dollName, subModel.Name(), 0);

				char skinnedMeshName[MAX_FQ_NAME_LEN + 1];
				FormatSkinnedDollMeshName(skinnedMeshName, dollName, subModel.Name(), 0);

				for (cstr name : { (cstr) meshName, (cstr) skinnedMeshName })
				{
					ID_SYS_MESH meshId;
					AABB bounds;
					if (!meshes.TryGetByName(name, OUT meshId, OUT bounds))
					{
						Throw(0, "IDollHouse: the renderer has no mesh named %s", name);
					}

					renderer.Meshes().SetMeshSections(meshId, sections.empty() ? nullptr : sections.data(), (uint32) sections.size());
				}
			}

			// Loads the texture if the path is not blank, otherwise returns an invalid id. The texture manager caches textures by ping path, so dolls that share a texture share the GPU resource
			ID_TEXTURE LoadSectionTexture(const fstring& pingPath)
			{
				if (pingPath.length == 0)
				{
					return ID_TEXTURE::Invalid();
				}

				return renderer.Textures().LoadDDSTexture(pingPath);
			}

			void SetSectionTextures(IdDollModel dollId, const fstring& subModelName, int32 sectionIndex, const fstring& colourPingPath, const fstring& normalPingPath, const fstring& srmfPingPath, boolean32 alphaClip) override
			{
				int32 subModelIndex;
				cstr dollName;
				const Geometry::ISubModel& subModel = FindSubModel("SetSectionTextures", dollId, subModelName, OUT subModelIndex, OUT dollName);

				int32 nSections = subModel.Lod(0).GetSectionCount();
				if (sectionIndex < 0 || sectionIndex >= nSections)
				{
					Throw(0, "IDollHouse.SetSectionTextures: section index %d is out of range. Sub model %s has %d sections [0, %d]", sectionIndex, subModel.Name(), nSections, nSections - 1);
				}

				const SectionLook& previous = GetSectionLooks("SetSectionTextures", dollId, subModel, subModelIndex, sectionIndex)[sectionIndex];

				Texturing::SectionMaps maps;
				maps.hasColour = colourPingPath.length > 0;
				maps.hasNormal = normalPingPath.length > 0;
				maps.hasSRMF = srmfPingPath.length > 0;
				maps.alphaClip = alphaClip ? true : false;

				// Hair shading set by SetSectionHairShading is kept while the section has a colour map, as the hair variants need one
				maps.hasHairTangent = previous.maps.hasHairTangent && maps.hasColour;

				// Everything that can throw is done before the look changes, so a bad path leaves the section as it was
				SectionLook look;

				try
				{
					// Throws if a normal map, SRMF map or alpha clip is requested without a colour map
					cstr pixelShader = Texturing::GetSectionPixelShader(maps);

					look.maps = maps;
					look.isAlphaClipped = maps.alphaClip;
					look.colour = LoadSectionTexture(colourPingPath);
					look.normal = LoadSectionTexture(normalPingPath);
					look.srmf = LoadSectionTexture(srmfPingPath);
					look.hairTangent = maps.hasHairTangent ? previous.hairTangent : ID_TEXTURE::Invalid();

					if (pixelShader)
					{
						look.psAmbient = renderer.Shaders().CreatePixelShader(pixelShader);
					}
				}
				catch (IException& ex)
				{
					Throw(ex.ErrorCode(), "IDollHouse.SetSectionTextures(%s, %s, section %d): %s", dollName, subModel.Name(), sectionIndex, ex.Message());
				}

				auto& looks = GetSectionLooks("SetSectionTextures", dollId, subModel, subModelIndex, sectionIndex);
				look.isHidden = looks[sectionIndex].isHidden;
				look.isTwoSided = looks[sectionIndex].isTwoSided;
				look.isEye = looks[sectionIndex].isEye && maps.hasColour && maps.hasNormal && !maps.hasSRMF && !maps.alphaClip && !maps.hasHairTangent;
				if (look.isEye)
				{
					look.psAmbient = renderer.Shaders().CreatePixelShader("!shaders/compiled/doll.g.cn.eye.ps");
				}
				looks[sectionIndex] = look;

				ApplySectionLooks(dollId, subModel, subModelIndex, dollName);
			}

			void SetSectionHairShading(IdDollModel dollId, const fstring& subModelName, int32 sectionIndex, const fstring& tangentPingPath) override
			{
				int32 subModelIndex;
				cstr dollName;
				const Geometry::ISubModel& subModel = FindSubModel("SetSectionHairShading", dollId, subModelName, OUT subModelIndex, OUT dollName);

				auto& looks = GetSectionLooks("SetSectionHairShading", dollId, subModel, subModelIndex, sectionIndex);

				// Everything that can throw is done before the look changes, so a bad path leaves the section as it was
				SectionLook look = looks[sectionIndex];

				try
				{
					look.maps.hasHairTangent = tangentPingPath.length > 0;
					if (look.maps.hasHairTangent && !look.maps.hasColour)
					{
						Throw(0, "the section has no colour map. Call SetSectionTextures with a colour map first");
					}

					look.hairTangent = LoadSectionTexture(tangentPingPath);

					cstr pixelShader = Texturing::GetSectionPixelShader(look.maps);
					look.psAmbient = pixelShader ? renderer.Shaders().CreatePixelShader(pixelShader) : ID_PIXEL_SHADER::Invalid();
				}
				catch (IException& ex)
				{
					Throw(ex.ErrorCode(), "IDollHouse.SetSectionHairShading(%s, %s, section %d): %s", dollName, subModel.Name(), sectionIndex, ex.Message());
				}

				looks[sectionIndex] = look;

				ApplySectionLooks(dollId, subModel, subModelIndex, dollName);
			}

			void SetSectionEyeShading(IdDollModel dollId, const fstring& subModelName, int32 sectionIndex, bool isEye) override
			{
				int32 subModelIndex;
				cstr dollName;
				const Geometry::ISubModel& subModel = FindSubModel("SetSectionEyeShading", dollId, subModelName, OUT subModelIndex, OUT dollName);

				auto& looks = GetSectionLooks("SetSectionEyeShading", dollId, subModel, subModelIndex, sectionIndex);

				// Everything that can throw is done before the look changes, so a missing shader leaves the section as it was
				SectionLook look = looks[sectionIndex];

				try
				{
					if (isEye && (!look.maps.hasColour || !look.maps.hasNormal || look.maps.hasSRMF || look.maps.alphaClip || look.maps.hasHairTangent))
					{
						Throw(0, "an eyeball section needs a colour map and a normal map, and no SRMF map, alpha clipping or hair shading. Call SetSectionTextures first");
					}

					cstr pixelShader = isEye ? "!shaders/compiled/doll.g.cn.eye.ps" : Texturing::GetSectionPixelShader(look.maps);
					look.psAmbient = pixelShader ? renderer.Shaders().CreatePixelShader(pixelShader) : ID_PIXEL_SHADER::Invalid();
					look.isEye = isEye;
				}
				catch (IException& ex)
				{
					Throw(ex.ErrorCode(), "IDollHouseSupervisor.SetSectionEyeShading(%s, %s, section %d): %s", dollName, subModel.Name(), sectionIndex, ex.Message());
				}

				looks[sectionIndex] = look;

				ApplySectionLooks(dollId, subModel, subModelIndex, dollName);
			}

			void SetSectionVisible(IdDollModel dollId, const fstring& subModelName, int32 sectionIndex, boolean32 isVisible) override
			{
				int32 subModelIndex;
				cstr dollName;
				const Geometry::ISubModel& subModel = FindSubModel("SetSectionVisible", dollId, subModelName, OUT subModelIndex, OUT dollName);

				auto& looks = GetSectionLooks("SetSectionVisible", dollId, subModel, subModelIndex, sectionIndex);
				looks[sectionIndex].isHidden = !isVisible;

				ApplySectionLooks(dollId, subModel, subModelIndex, dollName);
			}

			void SetSectionTwoSided(IdDollModel dollId, const fstring& subModelName, int32 sectionIndex, boolean32 isTwoSided) override
			{
				int32 subModelIndex;
				cstr dollName;
				const Geometry::ISubModel& subModel = FindSubModel("SetSectionTwoSided", dollId, subModelName, OUT subModelIndex, OUT dollName);

				auto& looks = GetSectionLooks("SetSectionTwoSided", dollId, subModel, subModelIndex, sectionIndex);
				looks[sectionIndex].isTwoSided = isTwoSided ? true : false;

				ApplySectionLooks(dollId, subModel, subModelIndex, dollName);
			}

			// Splits a list of names separated by blanks or commas, such as "clavicle_l, clavicle_r thigh_l thigh_r", into its names
			static void SplitNameList(const fstring& list, std::vector<HString>& names)
			{
				names.clear();

				auto isSeparator = [](char c) { return c == ' ' || c == ',' || c == '\t' || c == '\r' || c == '\n'; };

				int32 i = 0;
				while (i < list.length)
				{
					while (i < list.length && isSeparator(list.buffer[i])) i++;

					int32 start = i;
					while (i < list.length && !isSeparator(list.buffer[i])) i++;

					if (i > start)
					{
						char name[MAX_FQ_NAME_LEN + 1];
						int32 length = i - start;
						if (length > MAX_FQ_NAME_LEN)
						{
							Throw(0, "IDollHouse.DeriveFilteredDoll: the name starting '%.32s' in the list is longer than %d characters", list.buffer + start, (int32) MAX_FQ_NAME_LEN);
						}
						memcpy(name, list.buffer + start, (size_t) length);
						name[length] = 0;
						names.push_back(HString(name));
					}
				}
			}

			IdDollModel DeriveFilteredDoll(IdDollModel sourceId, const fstring& derivedName, const fstring& keepRootBones, const fstring& dropSubModels, float weightThreshold) override
			{
				std::vector<HString> listedNames;
				SplitNameList(keepRootBones, OUT listedNames);

				// A name that starts with a minus sign, such as -spine_03, is a bone whose subtree is culled from the kept subtrees, see FilteredDollSpec::cullRootBones
				std::vector<HString> rootNames;
				std::vector<HString> cullNames;
				for (const HString& s : listedNames)
				{
					if (s.c_str()[0] == '-')
					{
						if (s.c_str()[1] == 0)
						{
							Throw(0, "IDollHouse.DeriveFilteredDoll: a minus sign in the bone list '%s' is not followed by a bone name", (cstr) keepRootBones);
						}
						cullNames.push_back(HString(s.c_str() + 1));
					}
					else
					{
						rootNames.push_back(s);
					}
				}

				std::vector<HString> dropNames;
				SplitNameList(dropSubModels, OUT dropNames);

				// The spec refers to the strings, which live until the doll is made
				std::vector<cstr> roots;
				for (const HString& s : rootNames) roots.push_back(s.c_str());

				std::vector<cstr> culls;
				for (const HString& s : cullNames) culls.push_back(s.c_str());

				std::vector<cstr> drops;
				for (const HString& s : dropNames) drops.push_back(s.c_str());

				FilteredDollSpec spec;
				spec.keepRootBones = { roots.data(), roots.size() };
				spec.cullRootBones = { culls.data(), culls.size() };
				spec.capCuts = true;
				spec.dropSubModels = { drops.data(), drops.size() };
				spec.weightThreshold = weightThreshold;

				// The derived doll has no file, so the name is used as it is, not made canonical as a ping path is
				auto& doll = dollLoader.DeriveFilteredDoll(sourceId, derivedName, spec,
					[this](const IDollModel& model)
					{
						MapToRenderer(model);
					}
				);

				return doll.Id();
			}

			void SetShadowCasting(IdDollModel dollId, const fstring& subModelName, boolean32 castsShadows) override
			{
				int32 subModelIndex;
				cstr dollName;
				const Geometry::ISubModel& subModel = FindSubModel("SetShadowCasting", dollId, subModelName, OUT subModelIndex, OUT dollName);

				char meshName[MAX_FQ_NAME_LEN + 1];
				FormatDollMeshName(meshName, dollName, subModel.Name(), 0);

				char skinnedMeshName[MAX_FQ_NAME_LEN + 1];
				FormatSkinnedDollMeshName(skinnedMeshName, dollName, subModel.Name(), 0);

				for (cstr name : { (cstr) meshName, (cstr) skinnedMeshName })
				{
					ID_SYS_MESH meshId;
					AABB bounds;
					if (!meshes.TryGetByName(name, OUT meshId, OUT bounds))
					{
						Throw(0, "IDollHouse.SetShadowCasting: the renderer has no mesh named %s", name);
					}

					renderer.Meshes().SetShadowCasting(meshId, castsShadows);
				}
			}

			int32 FoldSkinWeights(IdDollModel dollId, const fstring& subModelName, const fstring& helperBones) override
			{
				int32 subModelIndex;
				cstr dollName;
				const Geometry::ISubModel& subModel = FindSubModel("FoldSkinWeights", dollId, subModelName, OUT subModelIndex, OUT dollName);

				// Bound bodies keep a copy of the palette bones, which the new skin changes, so the weights are folded before any body is bound
				if (hasBoundBodies)
				{
					const Geometry::ISubModel* target = &subModel;
					bool isBound = false;
					Components::API::ForISkeletonComponent::ForEach([target, &isBound](ROID, ISkeletonComponent& skeleton)
						{
							if (skeleton.DollSubModel() == target)
							{
								isBound = true;
								return EFlowLogic::BREAK;
							}
							return EFlowLogic::CONTINUE;
						}
					);

					if (isBound)
					{
						Throw(0, "IDollHouse.FoldSkinWeights: sub model %s of %s is bound to a body. Fold its weights before BindSkinnedBody", subModel.Name(), dollName);
					}
				}

				auto bones = subModel.GetBoneArray();
				std::vector<int32> foldTargets(bones.nElements);
				int32 foldedBones = 0;
				AutoFree<Skinning::ISubModelSkin> skin;

				try
				{
					foldedBones = Skinning::MapSkinFolds(bones, helperBones, foldTargets.data(), (int32)foldTargets.size());
					skin = Skinning::BuildSubModelSkin(subModel.Lod(0), (int32)bones.nElements, BoneMatrices::BONE_MATRIX_CAPACITY, { foldTargets.data(), foldTargets.size() });
				}
				catch (IException& ex)
				{
					Throw(ex.ErrorCode(), "IDollHouse.FoldSkinWeights: %s", ex.Message());
				}

				char skinnedMeshName[MAX_FQ_NAME_LEN + 1];
				FormatSkinnedDollMeshName(skinnedMeshName, dollName, subModel.Name(), 0);

				try
				{
					// The mesh keeps its id, so the bodies that draw it, and its shadow casting, are as they were. The renderer drops its sections, which are given back below
					BakeBindPoseMesh(skinnedMeshName, subModel.Lod(0), skin);
				}
				catch (...)
				{
					// If the failure was part way through the mesh, then the mesh builder is left expecting an End()
					meshes.Clear();
					throw;
				}

				SkinKey key(dollId.value, subModelIndex);
				auto paletteBones = skin->PaletteBones();
				skinnedSubModels[key].paletteBones.assign(paletteBones.data, paletteBones.data + paletteBones.nElements);

				ApplySectionLooks(dollId, subModel, subModelIndex, dollName);
				return foldedBones;
			}

			boolean32 GetBoneWorld(ROID entityId, const fstring& boneName, Matrix4x4& world) override
			{
				DollBody body = GetDollBody("GetBoneWorld", entityId);

				int32 boneIndex = body.subModel.GetBoneIndex(boneName);
				if (boneIndex < 0)
				{
					world = Matrix4x4::Identity();
					return false;
				}

				auto bodyComponent = Components::API::ForIBodyComponent::Get(entityId);
				Matrix4x4 model = bodyComponent ? bodyComponent->Model() : Matrix4x4::Identity();

				world = model * body.pose.GetBoneWorld(boneIndex);
				return true;
			}

			void StopAnimation(ROID entityId, float blendSeconds) override
			{
				StopSlot("StopAnimation", entityId, EAnimationSlot::FullBody, blendSeconds);
			}

			void SetAnimationTime(ROID entityId, float seconds) override
			{
				DollBody body = GetDollBody("SetAnimationTime", entityId);
				if (!body.mixer.IsPlaying())
				{
					Throw(0, "IDollHouse.SetAnimationTime: entity #%llX is not playing an animation", (unsigned long long) entityId.Value());
				}

				body.mixer.SetTime(seconds);
				body.SampleAnimation();
			}

			IdDollModel LoadDoll(const fstring& pingPath) override
			{
				U8FilePath canPath;
				GetCanonicalPath(pingPath, OUT canPath);

				auto* existingDoll = dollLoader.Find(canPath);
				if (!existingDoll)
				{
					// Loads the .doll.bin beside the source if it is current, otherwise parses the source and writes the .doll.bin
					auto& doll = dollLoader.LoadFromPingPath(canPath, renderer.Installation(), 256_megabytes,
						[this](const IDollModel& model)
						{
							MapToRenderer(model);
						}
					);

					return doll.Id();
				}
				else
				{
					return existingDoll->Id();
				}
			}

			IdDollModel CloneUnmorphedDoll(IdDollModel sourceId, const fstring& cloneName) override
			{
				IDollModel* existing = cloneName.length > 0 ? dollLoader.Find(cloneName) : nullptr;
				IDollModel* doll = existing;
				if (!doll)
				{
					// The clone has no file, so the name is used as it is, as for a derived doll
					doll = &dollLoader.CloneUnmorphedDoll(sourceId, cloneName, [this](const IDollModel& model)
						{
							MapToRenderer(model);
						}
					);
				}

				// Copy the source looks every time, including onto a clone made before the source was textured,
				// and put them back on the clone meshes. A kept clone otherwise stays on the flat placeholder skin.
				IDollModel* source = dollLoader.Find(sourceId);
				for (int32 subModelIndex = 0; source && doll && subModelIndex < source->SubModelCount(); subModelIndex++)
				{
					auto i = sectionLooks.find(SkinKey(sourceId.value, subModelIndex));
					if (i == sectionLooks.end()) continue;

					const Geometry::ISubModel& srcSubModel = source->GetSubModel(subModelIndex);
					int32 cloneIndex = -1;
					for (int32 k = 0; k < doll->SubModelCount(); k++)
					{
						if (Eq(doll->GetSubModel(k).Name(), srcSubModel.Name())) cloneIndex = k;
					}
					if (cloneIndex < 0) continue;

					std::vector<SectionLook> looks = i->second;
					sectionLooks[SkinKey(doll->Id().value, cloneIndex)] = looks;
					ApplySectionLooks(doll->Id(), doll->GetSubModel(cloneIndex), cloneIndex, doll->Name());
				}

				return doll ? doll->Id() : IdDollModel();
			}

			void ApplyDollMorph(IdDollModel id, const DollMorphLandmarks& landmarks, const DollMorphSettings& morph) override
			{
				dollLoader.ApplyDollMorph(id, landmarks, morph);
				IDollModel* model = dollLoader.Find(id);
				if (!model) return;

				std::vector<Vec3> positions;
				std::vector<Vec3> normals;
				for (int32 subModelIndex = 0; subModelIndex < model->SubModelCount(); subModelIndex++)
				{
					const Geometry::ISubModel& subModel = model->GetSubModel(subModelIndex);
					if (subModel.GetLODCount() <= 0) continue;
					const Geometry::ILod& lod = subModel.Lod(0);
					auto vertices = lod.GetVertexArray();

					positions.clear();
					normals.clear();
					for (int32 sectionIndex = 0; sectionIndex < lod.GetSectionCount(); sectionIndex++)
					{
						auto triangles = lod.GetSection(sectionIndex).GetTriangleArray();
						for (size_t i = 0; i < triangles.nElements; i++)
						{
							Geometry::Triangle t = triangles.data[i];
							positions.push_back(vertices.data[t.A].position);
							positions.push_back(vertices.data[t.B].position);
							positions.push_back(vertices.data[t.C].position);
							normals.push_back(vertices.data[t.A].normal);
							normals.push_back(vertices.data[t.B].normal);
							normals.push_back(vertices.data[t.C].normal);
						}
					}
					if (positions.empty()) continue;

					char meshName[MAX_FQ_NAME_LEN + 1];
					FormatDollMeshName(meshName, model->Name(), subModel.Name(), 0);
					char skinnedMeshName[MAX_FQ_NAME_LEN + 1];
					FormatSkinnedDollMeshName(skinnedMeshName, model->Name(), subModel.Name(), 0);

					for (cstr name : { (cstr)meshName, (cstr)skinnedMeshName })
					{
						ID_SYS_MESH meshId;
						AABB bounds;
						if (meshes.TryGetByName(name, OUT meshId, OUT bounds))
						{
							renderer.Meshes().UpdateDynamicPositionsAndNormals(meshId, positions.data(), normals.data(), (uint32)positions.size());
						}
					}
					// Keep the section looks on the meshes after the morph patches their positions and normals.
					ApplySectionLooks(id, subModel, subModelIndex, model->Name());
				}
			}
		};
	}

	IDollHouseSupervisor* CreateDollHouse(IRenderer& renderer, IMeshBuilderSupervisor& meshes, IDollLoader& dollLoader)
	{
		return new Impl::DollHouseImpl(renderer, meshes, dollLoader);
	}
}