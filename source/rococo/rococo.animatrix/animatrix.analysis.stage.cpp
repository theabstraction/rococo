// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Analysis mode: replays saved combat SEXML logs frame by frame with slow-motion interpolation, looping, and loop clip saving.

#include "animatrix.h"
#include "animatrix.impl.h"
#include <rococo.maths.h>
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <rococo.strings.h>
#include <rococo.dolls.h>
#include <rococo.dolls.skinning.h>
#include <rococo.dolls.combat.h>
#include <rococo.dolls.weapons.h>
#include <rococo.apparel.rendering.h>
#include <components/rococo.components.body.h>
#include <components/rococo.components.skeleton.h>
#include <rococo.mplat.dolls.h>
#include <algorithm>
#include <math.h>
#include <string.h>
#include <vector>

using namespace Rococo;
using namespace Rococo::Components;
using namespace Rococo::Dolls;
using namespace Rococo::Dolls::Skinning;
using namespace Rococo::Dolls::Weapons;
using namespace Rococo::Graphics;
using namespace Rococo::Strings;

namespace Rococo::Animatrix
{
	namespace
	{
		constexpr cstr ANALYSIS_FLOOR_MESH = "animatrix.analysis.floor";
		const RGBAb ANALYSIS_TILE_A(62, 66, 74, 255);
		const RGBAb ANALYSIS_TILE_B(48, 52, 60, 255);
		const RGBAb ANALYSIS_STEEL_COLOUR(188, 196, 206, 255);
		const RGBAb ANALYSIS_WOOD_COLOUR(132, 92, 54, 255);
		const RGBAb ANALYSIS_WRAP_COLOUR(64, 44, 32, 255);

		void CopyStr(OUT char* dst, size_t cap, cstr src)
		{
			if (!dst || cap == 0) return;
			if (!src) { dst[0] = 0; return; }
			size_t i = 0;
			while (src[i] && i + 1 < cap) { dst[i] = src[i]; ++i; }
			dst[i] = 0;
		}

		Vec3 SafeNormalize(cr_vec3 v, cr_vec3 fallback)
		{
			float lenSq = Dot(v, v);
			if (lenSq > 1.0e-12f) return v * (1.0f / sqrtf(lenSq));
			return fallback;
		}

		Quat NormalizeQuat(const Quat& q)
		{
			float lenSq = q.v.x * q.v.x + q.v.y * q.v.y + q.v.z * q.v.z + q.s * q.s;
			if (lenSq > 1.0e-12f)
			{
				float inv = 1.0f / sqrtf(lenSq);
				return Quat{ { q.v.x * inv, q.v.y * inv, q.v.z * inv }, q.s * inv };
			}
			return Quat{ { 0.0f, 0.0f, 0.0f }, 1.0f };
		}

		Quat SlerpQuat(const Quat& qa, const Quat& qb, float t)
		{
			Quat a = NormalizeQuat(qa);
			Quat b = NormalizeQuat(qb);
			float dot = a.v.x * b.v.x + a.v.y * b.v.y + a.v.z * b.v.z + a.s * b.s;
			if (dot < 0.0f)
			{
				b.v.x = -b.v.x; b.v.y = -b.v.y; b.v.z = -b.v.z; b.s = -b.s;
				dot = -dot;
			}
			if (dot > 0.9995f)
			{
				Quat r{
					{ a.v.x + (b.v.x - a.v.x) * t, a.v.y + (b.v.y - a.v.y) * t, a.v.z + (b.v.z - a.v.z) * t },
					a.s + (b.s - a.s) * t
				};
				return NormalizeQuat(r);
			}
			float theta = acosf(clamp(dot, -1.0f, 1.0f));
			float sinTheta = sinf(theta);
			float w0 = sinf((1.0f - t) * theta) / sinTheta;
			float w1 = sinf(t * theta) / sinTheta;
			Quat r{
				{ a.v.x * w0 + b.v.x * w1, a.v.y * w0 + b.v.y * w1, a.v.z * w0 + b.v.z * w1 },
				a.s * w0 + b.s * w1
			};
			return NormalizeQuat(r);
		}

		Quat QuatFromMatrix(const Matrix4x4& m)
		{
			Vec3 c0 = SafeNormalize(Vec3{ m.row0.x, m.row1.x, m.row2.x }, Vec3{ 1, 0, 0 });
			Vec3 c1 = Vec3{ m.row0.y, m.row1.y, m.row2.y };
			c1 = SafeNormalize(c1 - c0 * Dot(c0, c1), Vec3{ 0, 1, 0 });
			Vec3 c2 = SafeNormalize(Cross(c0, c1), Vec3{ 0, 0, 1 });
			float r00 = c0.x, r01 = c1.x, r02 = c2.x;
			float r10 = c0.y, r11 = c1.y, r12 = c2.y;
			float r20 = c0.z, r21 = c1.z, r22 = c2.z;
			float trace = r00 + r11 + r22;
			Quat q{ { 0.0f, 0.0f, 0.0f }, 1.0f };
			if (trace > 0.0f)
			{
				float s = sqrtf(trace + 1.0f) * 2.0f;
				q.s = 0.25f * s;
				q.v.x = (r21 - r12) / s;
				q.v.y = (r02 - r20) / s;
				q.v.z = (r10 - r01) / s;
			}
			else if (r00 > r11 && r00 > r22)
			{
				float s = sqrtf(max(1.0e-8f, 1.0f + r00 - r11 - r22)) * 2.0f;
				q.s = (r21 - r12) / s;
				q.v.x = 0.25f * s;
				q.v.y = (r01 + r10) / s;
				q.v.z = (r02 + r20) / s;
			}
			else if (r11 > r22)
			{
				float s = sqrtf(max(1.0e-8f, 1.0f + r11 - r00 - r22)) * 2.0f;
				q.s = (r02 - r20) / s;
				q.v.x = (r01 + r10) / s;
				q.v.y = 0.25f * s;
				q.v.z = (r12 + r21) / s;
			}
			else
			{
				float s = sqrtf(max(1.0e-8f, 1.0f + r22 - r00 - r11)) * 2.0f;
				q.s = (r10 - r01) / s;
				q.v.x = (r02 + r20) / s;
				q.v.y = (r12 + r21) / s;
				q.v.z = 0.25f * s;
			}
			return NormalizeQuat(q);
		}

		Matrix4x4 MatrixFromPosQuat(cr_vec3 pos, const Quat& qIn)
		{
			Quat q = NormalizeQuat(qIn);
			float x = q.v.x, y = q.v.y, z = q.v.z, w = q.s;
			float xx = x * x, yy = y * y, zz = z * z;
			float xy = x * y, xz = x * z, yz = y * z;
			float wx = w * x, wy = w * y, wz = w * z;

			Matrix4x4 m = Matrix4x4::Identity();
			m.row0 = Vec4{ 1.0f - 2.0f * (yy + zz), 2.0f * (xy - wz), 2.0f * (xz + wy), pos.x };
			m.row1 = Vec4{ 2.0f * (xy + wz), 1.0f - 2.0f * (xx + zz), 2.0f * (yz - wx), pos.y };
			m.row2 = Vec4{ 2.0f * (xz - wy), 2.0f * (yz + wx), 1.0f - 2.0f * (xx + yy), pos.z };
			m.row3 = Vec4{ 0.0f, 0.0f, 0.0f, 1.0f };
			return m;
		}

		Matrix4x4 InterpolateMatrix(const Matrix4x4& a, const Matrix4x4& b, float t)
		{
			if (t <= 0.0f) return a;
			if (t >= 1.0f) return b;
			Vec3 posA = a.GetPosition();
			Vec3 posB = b.GetPosition();
			Vec3 pos = posA + (posB - posA) * t;
			Quat rot = SlerpQuat(QuatFromMatrix(a), QuatFromMatrix(b), t);
			return MatrixFromPosQuat(pos, rot);
		}

		bool IsAppendageHair(cstr name)
		{
			if (!name || !*name) return false;
			for (cstr p = name; *p; ++p)
			{
				if ((p[0] == 'h' || p[0] == 'H') &&
					(p[1] == 'a' || p[1] == 'A') &&
					(p[2] == 'i' || p[2] == 'I') &&
					(p[3] == 'r' || p[3] == 'R'))
				{
					return true;
				}
			}
			return false;
		}

		int32 FindBoneByName(ArrayInternal<Geometry::Bone> bones, cstr name)
		{
			if (!name || !*name) return -1;
			for (int32 i = 0; i < (int32)bones.nElements; ++i)
			{
				if (EqI(bones.data[i].boneName, name)) return i;
			}
			return -1;
		}

		void AddQuad(IMeshBuilder& mb, cr_vec3 a, cr_vec3 b, cr_vec3 c, cr_vec3 d, cr_vec3 n, RGBAb col)
		{
			auto mk = [&](cr_vec3 p, float u, float v)
			{
				ObjectVertex ov{};
				ov.position = p;
				ov.normal = n;
				ov.uv = Vec2{ u, v };
				ov.material = MaterialVertexData::Untextured(col, 0.1f);
				return ov;
			};
			ObjectVertex va = mk(a, 0, 0), vb = mk(b, 1, 0), vc = mk(c, 1, 1), vd = mk(d, 0, 1);
			mb.AddTriangleEx(VertexTriangle{ va, vb, vc });
			mb.AddTriangleEx(VertexTriangle{ va, vc, vd });
		}

		void EmitRodTransformed(IRodTesselator& rod, IMeshBuilder& mb, cr_m4x4 frame)
		{
			rod.TransformVertices(frame);
			VertexTriangle t;
			while (rod.PopNextTriangle(t))
			{
				mb.AddTriangleEx(t);
			}
		}

		void AddTube(IRodTesselator& rod, IMeshBuilder& mb, cr_vec3 a, cr_vec3 b, float rA, float rB, RGBAb col, float gloss, int32 segs)
		{
			Vec3 diff = b - a;
			float len = Length(diff);
			if (len < 1.0e-5f) return;
			Vec3 z = diff * (1.0f / len);
			Vec3 ref = fabsf(z.z) < 0.9f ? Vec3{ 0, 0, 1 } : Vec3{ 1, 0, 0 };
			Vec3 x = SafeNormalize(Cross(ref, z), Vec3{ 1, 0, 0 });
			Vec3 y = Cross(z, x);
			Matrix4x4 frame = Matrix4x4::Identity();
			frame.row0 = Vec4{ x.x, y.x, z.x, a.x };
			frame.row1 = Vec4{ x.y, y.y, z.y, a.y };
			frame.row2 = Vec4{ x.z, y.z, z.z, a.z };
			rod.Clear();
			rod.UseSmoothNormals();
			auto mat = MaterialVertexData::Untextured(col, gloss);
			rod.SetMaterialBottom(mat);
			rod.SetMaterialMiddle(mat);
			rod.SetMaterialTop(mat);
			rod.SetOrigin(Vec3{ 0, 0, 0 });
			rod.AddTube(Metres{ len }, Metres{ rA }, Metres{ rB }, segs);
			EmitRodTransformed(rod, mb, frame);
		}

		void AddBall(IRodTesselator& rod, IMeshBuilder& mb, cr_vec3 c, float r, RGBAb col, float gloss)
		{
			rod.Clear();
			rod.UseSmoothNormals();
			auto mat = MaterialVertexData::Untextured(col, gloss);
			rod.SetMaterialBottom(mat);
			rod.SetMaterialMiddle(mat);
			rod.SetMaterialTop(mat);
			rod.SetOrigin(Vec3{ 0, 0, -r });
			rod.AddSphere(Metres{ r }, 6, 8);
			EmitRodTransformed(rod, mb, Matrix4x4::Translate(c));
		}

		cstr SwingPhaseName(int32 p)
		{
			switch ((ESwingPhase)p)
			{
			case ESwingPhase::Approach: return "Approach";
			case ESwingPhase::WindUp: return "WindUp";
			case ESwingPhase::Strike: return "Strike";
			case ESwingPhase::FollowThrough: return "FollowThrough";
			case ESwingPhase::Recovery: return "Recovery";
			default: return "None";
			}
		}

		cstr FighterMoveName(int32 m)
		{
			switch ((EFighterMove)m)
			{
			case EFighterMove::Advance: return "Advance";
			case EFighterMove::Retreat: return "Retreat";
			case EFighterMove::Swing: return "Swing";
			case EFighterMove::ChangeGuard: return "ChangeGuard";

			default: return "Hold";
			}
		}

		struct ReplayFighter
		{
			bool hasDoll = false;
			IdDollModel boundModelId;
			ROID bodyId;
			ROID weaponId;
			ROID appendageIds[MAX_DOLL_APPENDAGES];
			std::vector<int32> appendageMaps[MAX_DOLL_APPENDAGES];
			bool appendageIsHair[MAX_DOLL_APPENDAGES] = {};
			int32 appendageCount = 0;
			int32 headBone = -1;
			std::vector<int32> logBoneToDollBone;

			ROID customHairEntityId;
			bool customHairActive = false;

			Components::Ref<Components::IDollDresserComponent> dresserComponent;
			Apparel::IDollDresser* dresser = nullptr;
			bool dresserBodyGiven = false;
			AutoFree<IArmourRig> armour;
			AutoFree<IButtonRig> buttons;

			CombatFighterEquipment appliedEquip;
			bool hasAppliedEquip = false;
			char weaponMeshName[64] = { 0 };
			char hairMeshName[64] = { 0 };
			char builtWeaponName[64] = { 0 };
			float builtSlide = 0.0f;
			float builtGripSlide = 0.0f;
		};

		class AnalysisStage final : public IAnalysisStage, public ICombatEffectBones
		{
			Platform& platform;
			AnimatrixConfig config;
			RGBAb sampledNeckSkin{ 26, 26, 30, 255 };
			bool hasSampledNeckSkin = false;
			char sampledNeckTexture[260] = { 0 };

			void EnsureNeckSkinSampled()
			{
				cstr tex = NeckColourTexture(config);
				if (!tex || !tex[0])
				{
					hasSampledNeckSkin = false;
					sampledNeckTexture[0] = 0;
					return;
				}
				if (hasSampledNeckSkin && Strings::Eq(sampledNeckTexture, tex)) return;
				RGBAb neckSkin{ 26, 26, 30, 255 };
				if (TrySampleNeckSkinColour(platform, tex, OUT neckSkin))
				{
					sampledNeckSkin = neckSkin;
					hasSampledNeckSkin = true;
					SafeFormat(sampledNeckTexture, sizeof(sampledNeckTexture), "%s", tex);
				}
				else
				{
					hasSampledNeckSkin = false;
					sampledNeckTexture[0] = 0;
				}
			}
			bool isActive = false;

			ROID floorId;
			AutoFree<IHairStyleTextureCache> hairStyleTexCache;
			ReplayFighter fighters[COMBAT_LOG_MAX_FIGHTERS];

			CombatLogData log;
			bool isLoaded = false;
			char loadedFileName[160] = { 0 };
			char statusText[256] = { 0 };

			bool isPlaying = false;
			bool isLooping = false;
			float playbackSpeed = 1.0f;
			int32 currentPos = 0;
			float subFrameT = 0.0f; // 0..1 interpolation between currentPos and currentPos+1 while playing
			int32 loopStartPos = 0;
			int32 loopEndPos = 0;

			// Combat effects replayed from the log's recorded events
			AutoFree<ICombatEffects> combatEffects;
			int32 effectsPos = -1;          // The frame position the effects have been played up to, -1 for none
			size_t effectsNextEvent = 0;    // The next recorded event not yet played
			float effectsAppliedDt = 0.0f;  // Seconds of the current frame's interval already simulated

			// Orbit / free camera (orientation changed purely by right-mouse drag)
			Vec3 camTarget{ 0.0f, 0.0f, 1.05f };
			float camYawDeg = -90.0f;
			float camPitchDeg = -10.0f;
			float camDistance = 3.2f;

			void Deprecate(ROID& id)
			{
				if (id && platform.world.ECS.IsActive(id))
				{
					platform.world.ECS.Deprecate(id);
				}
				id = ROID();
			}

			ROID CreateBody(cr_m4x4 model, cstr meshName)
			{
				ROID id = platform.world.ECS.NewROID();
				auto body = API::ForIBodyComponent::Add(id);
				body->SetModelMatrix(model);
				body->SetScale(Vec3{ 1, 1, 1 });
				body->SetMeshByName(to_fstring(meshName));
				return id;
			}

			void DestroyFighter(int32 idx)
			{
				auto& rf = fighters[idx];
				if (rf.dresserComponent)
				{
					rf.dresserComponent.Release();
					rf.dresser = nullptr;
					rf.dresserBodyGiven = false;
				}
				if (rf.armour) rf.armour->Destroy();
				if (rf.buttons) rf.buttons->Destroy();
				Deprecate(rf.customHairEntityId);
				rf.customHairActive = false;
				Deprecate(rf.weaponId);
				for (int32 i = 0; i < rf.appendageCount; ++i)
				{
					Deprecate(rf.appendageIds[i]);
					rf.appendageMaps[i].clear();
					rf.appendageIsHair[i] = false;
				}
				rf.appendageCount = 0;
				Deprecate(rf.bodyId);
				rf.hasDoll = false;
				rf.headBone = -1;
				rf.logBoneToDollBone.clear();
				rf.hasAppliedEquip = false;
				rf.builtWeaponName[0] = 0;
			}

			void DestroyAllEntities()
			{
				for (int32 f = 0; f < COMBAT_LOG_MAX_FIGHTERS; ++f) DestroyFighter(f);
				Deprecate(floorId);
			}

			void BuildFloorMesh()
			{
				auto& mb = platform.graphics.meshes;
				mb.Begin(to_fstring(ANALYSIS_FLOOR_MESH));
				float size = max(4.0f, config.weapons.arena.floorSize);
				int32 tiles = 10;
				float tile = size / (float)tiles;
				float x0 = -0.5f * size;
				float y0 = -0.5f * size;
				for (int32 ix = 0; ix < tiles; ++ix)
				{
					for (int32 iy = 0; iy < tiles; ++iy)
					{
						RGBAb col = ((ix + iy) & 1) ? ANALYSIS_TILE_A : ANALYSIS_TILE_B;
						float xA = x0 + ix * tile;
						float xB = xA + tile;
						float yA = y0 + iy * tile;
						float yB = yA + tile;
						AddQuad(mb, Vec3{ xA, yA, 0 }, Vec3{ xB, yA, 0 }, Vec3{ xB, yB, 0 }, Vec3{ xA, yB, 0 }, Vec3{ 0, 0, 1 }, col);
					}
				}
				mb.End(true, false);
			}

			const WeaponSettings* FindWeaponByName(cstr name) const
			{
				if (!name || !*name) return nullptr;
				for (int32 i = 0; i < config.weapons.weaponCount; ++i)
				{
					if (EqI(config.weapons.weapons[i].name.c_str(), name))
					{
						return &config.weapons.weapons[i];
					}
				}
				return nullptr;
			}

			void BuildFighterWeaponMesh(int32 idx, cstr weaponName, float slide, float gripSlide)
			{
				auto& rf = fighters[idx];
				const WeaponSettings* weapon = FindWeaponByName(weaponName);
				auto& mb = platform.graphics.meshes;
				auto& rod = platform.tesselators.rod;
				mb.Begin(to_fstring(rf.weaponMeshName));

				if (weapon && !weapon->isUnarmed)
				{
					// The recorded weapon matrix has its origin at the weapon's hold, which is midway between two grips, so the mesh has its origin there too, as in the simulator
					WeaponSettings heldWeapon = *weapon;
					SlideForwardGrip(heldWeapon, slide + gripSlide);
					float hold = WeaponHoldAlong(heldWeapon);
					auto at = [hold](float along) { return Vec3{ 0, 0, along - hold }; };
					bool isWood = weapon->material == EWeaponMaterial::Wood;
					RGBAb body = isWood ? ANALYSIS_WOOD_COLOUR : ANALYSIS_STEEL_COLOUR;
					float gloss = isWood ? 0.25f : 0.8f;

					if (isWood || weapon->handleLength <= 0)
					{
						AddTube(rod, mb, at(0), at(weapon->length), weapon->radius, weapon->tipRadius > 0 ? weapon->tipRadius : weapon->radius, body, gloss, 10);
					}
					else
					{
						float handle = min(weapon->handleLength, weapon->length);
						AddTube(rod, mb, at(0), at(handle), weapon->radius * 1.15f, weapon->radius * 1.15f, ANALYSIS_WRAP_COLOUR, 0.1f, 10);
						AddTube(rod, mb, at(handle), at(weapon->length), weapon->radius, weapon->tipRadius > 0 ? weapon->tipRadius : 0.2f * weapon->radius, body, gloss, 10);
					}

					if (weapon->crossLength > 0)
					{
						Vec3 centre = at(weapon->crossAlong);
						Vec3 half{ 0.5f * weapon->crossLength, 0, 0 };
						AddTube(rod, mb, centre - half, centre + half, weapon->crossRadius, weapon->crossRadius, ANALYSIS_STEEL_COLOUR, 0.8f, 8);
					}

					if (weapon->pommelRadius > 0)
					{
						AddBall(rod, mb, at(-0.5f * weapon->pommelRadius), weapon->pommelRadius, ANALYSIS_STEEL_COLOUR, 0.8f);
					}
				}
				else
				{
					AddQuad(mb, Vec3{ 0, 0, 0 }, Vec3{ 0.001f, 0, 0 }, Vec3{ 0.001f, 0.001f, 0 }, Vec3{ 0, 0.001f, 0 }, Vec3{ 0, 0, 1 }, ANALYSIS_STEEL_COLOUR);
				}

				rod.Clear();
				mb.End(true, false);

				if (!rf.weaponId)
				{
					rf.weaponId = CreateBody(Matrix4x4::Identity(), rf.weaponMeshName);
					platform.graphics.meshes.SetShadowCasting(to_fstring(rf.weaponMeshName), true);
				}
				CopyStr(rf.builtWeaponName, sizeof(rf.builtWeaponName), weaponName ? weaponName : "");
				rf.builtSlide = slide;
				rf.builtGripSlide = gripSlide;
			}

			void SpawnReplayFighter(int32 idx, const CombatFighterEquipment& eq, OUT char* warnBuf, size_t warnCap)
			{
				DestroyFighter(idx);
				auto& rf = fighters[idx];
				SafeFormat(rf.weaponMeshName, "animatrix.analysis.weapon.%d", idx);
				SafeFormat(rf.hairMeshName, "animatrix.analysis.hair.%d", idx);

				try
				{
					auto& dolls = platform.world.dollHouse;
					auto& dollsSup = platform.world.dollHouseSupervisor;
					const auto& doll = config.doll;
					IdDollModel sharedId = dolls.LoadDoll(to_fstring(doll.path));
					IdDollModel modelId = sharedId;

					if (eq.hasMorph)
					{
						char cloneName[96] = {};
						SafeFormat(cloneName, "animatrix.analysis.morph.%d", idx);
						modelId = dollsSup.CloneUnmorphedDoll(sharedId, to_fstring(cloneName));
						// A clone is mapped with its skin unfolded, while the shared model has the helper bone weights of the doll file folded.
						// The tights and the bodywear fold those weights themselves and number their palette by the folded bones, and they are drawn
						// with the body's palette, so the clone is folded the same way before any body is bound to it, as the live opponent clones are.
						// Folding reads the doll's own vertices, so folding a clone that was folded before gives the same skin
						for (int32 i = 0; i < doll.skinFoldCount; i++)
						{
							auto& fold = doll.skinFolds[i];
							dolls.FoldSkinWeights(modelId, to_fstring(fold.subModel), to_fstring(fold.helperBones));
						}

						// The morph needs the doll's landmarks, as the live stage gives them: without the leg chains the legs are not lengthened,
						// and without the forward axis the sideways changes go the wrong way
						Dolls::DollMorphLandmarks landmarks{};
						landmarks.bodySubModel = to_fstring(doll.body);
						landmarks.modelForward = doll.modelForward;
						landmarks.pelvisBone = to_fstring(doll.pelvis);
						landmarks.leftLeg = to_fstring(doll.leftLeg);
						landmarks.rightLeg = to_fstring(doll.rightLeg);
						landmarks.leftArm = to_fstring(doll.leftArm);
						landmarks.rightArm = to_fstring(doll.rightArm);
						landmarks.headChain = doll.gaze.isDefined ? doll.gaze.headChain.c_str() : "";
						dollsSup.ApplyDollMorph(modelId, landmarks, eq.morphSettings);
					}
					rf.boundModelId = modelId;

					HString meshName;
					{
						HStringPopulator populator(meshName);
						dolls.AppendDollSkinnedMeshName(populator, modelId, to_fstring(doll.body), 0);
					}
					rf.bodyId = CreateBody(Matrix4x4::Identity(), meshName.c_str());
					dolls.BindSkinnedBody(rf.bodyId, modelId, to_fstring(doll.body));

					auto skel = API::ForISkeletonComponent::Get(rf.bodyId);
					auto* subModel = skel ? skel->DollSubModel() : nullptr;
					if (subModel)
					{
						auto bones = subModel->GetBoneArray();
						// Build log bone index -> doll bone index map
						rf.logBoneToDollBone.assign((size_t)log.header.boneCount, -1);
						for (int32 lb = 0; lb < log.header.boneCount; ++lb)
						{
							int32 db = FindBoneByName(bones, log.header.boneNames[lb]);
							// A log bone whose name the doll does not have is left unmapped, so no doll bone takes another bone's pose; a log without names is matched by index
							if (db < 0 && !log.header.boneNames[lb][0] && lb < (int32)bones.nElements) db = lb;
							rf.logBoneToDollBone[(size_t)lb] = db;
						}
						// Find head bone
						rf.headBone = FindBoneByName(bones, "head");
						if (rf.headBone < 0 && doll.gaze.headChain.length() > 0)
						{
							cstr last = doll.gaze.headChain.c_str();
							for (cstr p = last; *p; ++p)
							{
								if (*p == ' ' || *p == ',') last = p + 1;
							}
							rf.headBone = FindBoneByName(bones, last);
						}

						// Spawn appendages
						for (int32 i = 0; i < doll.appendageCount && rf.appendageCount < MAX_DOLL_APPENDAGES; ++i)
						{
							fstring subName = to_fstring(doll.appendages[i]);
							HString appMeshName;
							{
								HStringPopulator pop(appMeshName);
								dolls.AppendDollSkinnedMeshName(pop, modelId, subName, 0);
							}
							ROID appId = CreateBody(Matrix4x4::Identity(), appMeshName.c_str());
							rf.appendageIsHair[rf.appendageCount] = IsAppendageHair(doll.appendages[i].c_str());
							rf.appendageIds[rf.appendageCount] = appId;
							dolls.BindSkinnedBody(appId, modelId, subName);

							auto appSkel = API::ForISkeletonComponent::Get(appId);
							auto* appSub = appSkel ? appSkel->DollSubModel() : nullptr;
							if (appSub)
							{
								auto appBones = appSub->GetBoneArray();
								rf.appendageMaps[rf.appendageCount].resize(appBones.nElements, -1);
								for (int32 ab = 0; ab < (int32)appBones.nElements; ++ab)
								{
									rf.appendageMaps[rf.appendageCount][(size_t)ab] = FindBoneByName(bones, appBones.data[ab].boneName);
								}
							}
							rf.appendageCount++;
						}
					}

					rf.hasDoll = true;
					ApplyFighterEquipment(idx, eq, warnBuf, warnCap);
				}
				catch (IException& ex)
				{
					if (warnBuf && warnCap > 0) SafeFormat(warnBuf, warnCap, "Fighter %d doll load error: %s", idx + 1, ex.Message());
					DestroyFighter(idx);
					if (!isHotReloadingDoll) Throw(ex.ErrorCode(), "Fighter %d doll load error: %s", idx + 1, ex.Message());
				}
			}

			void ApplyFighterEquipment(int32 idx, const CombatFighterEquipment& eq, OUT char* warnBuf, size_t warnCap)
			{
				auto& rf = fighters[idx];
				if (!rf.hasDoll || !rf.bodyId) return;

				// Weapon
				if (eq.weaponName[0] && !FindWeaponByName(eq.weaponName))
				{
					if (warnBuf && warnCap > 0 && !warnBuf[0])
					{
						SafeFormat(warnBuf, warnCap, "Missing weapon asset '%s' for Fighter %d", eq.weaponName, idx + 1);
					}
				}
				BuildFighterWeaponMesh(idx, eq.weaponName, 0.0f, 0.0f);

				// Custom hairstyle
				Deprecate(rf.customHairEntityId);
				rf.customHairActive = false;
				if (eq.hairstyle[0] && rf.headBone >= 0)
				{
					if (!hairStyleTexCache) hairStyleTexCache = CreateHairStyleTextureCache(platform);
					std::vector<Vec3> headPts;
					HairMirrorPlane mirrorPlane{};
					char hairErr[160] = {};
					if (BuildHairStyleMeshForHead(platform, *hairStyleTexCache, eq.hairstyle, rf.hairMeshName, headPts, mirrorPlane, OUT rf.customHairEntityId, hairErr, sizeof(hairErr)))
					{
						rf.customHairActive = true;
					}
					else if (warnBuf && warnCap > 0 && !warnBuf[0])
					{
						SafeFormat(warnBuf, warnCap, "Missing hairstyle '%s' for Fighter %d (%s)", eq.hairstyle, idx + 1, hairErr);
					}
				}

				// Doll dresser (garments for Fighter 1 or any fighter wearing clothing)
				bool wantsAnyClothing = eq.showShirt || eq.showTrousers || eq.showSoles || eq.showTights || eq.showBodywear;
				if (wantsAnyClothing)
				{
					if (!rf.dresserComponent)
					{
						rf.dresserComponent = API::ForIDollDresserComponent::Add(rf.bodyId);
						rf.dresser = rf.dresserComponent ? &rf.dresserComponent->Dresser() : nullptr;
						if (rf.dresser)
						{
							Apparel::DollDescription desc;
							ToDollDescription(config.doll, OUT desc);
							rf.dresser->SetDollDescription(desc);
							rf.dresser->SetAppendages(rf.appendageIds, rf.appendageCount);
							rf.dresserBodyGiven = true;
						}
					}
					if (rf.dresser)
					{
						BodywearSettings replayBodywear = eq.bodywearSettings;
						if (!eq.hasMeshBodysuitColour && hasSampledNeckSkin)
						{
							replayBodywear.meshBodysuitColour = sampledNeckSkin;
						}
						rf.dresser->SetOutfit(MakeDressedOutfit(
							eq.shirtSettings, eq.trousersSettings, eq.solesSettings, eq.tightsSettings, replayBodywear,
							eq.showShirt, eq.showTrousers, eq.showSoles, eq.showTights, eq.showBodywear,
							Apparel::EShirtKind::Skinned));
					}
				}
				else if (rf.dresser)
				{
					Apparel::Outfit none;
					rf.dresser->SetOutfit(none);
				}

				// Armour & Shield
				bool wantsArmour = eq.armourSettings.AnyEnabled();
				if (wantsArmour)
				{
					if (!rf.armour)
					{
						char prefix[64] = {};
						SafeFormat(prefix, "animatrix.analysis.armour.%d", idx);
						rf.armour = CreateArmourRig(platform, prefix);
					}
					bool allowShield = eq.armourSettings.shieldType != ArmourSettings::EShieldType::None;
					MailFootwearClip clip{};
					// Replay draws chainmail at a quarter density, whatever density was logged
					ArmourSettings replayArmour = eq.armourSettings;
					replayArmour.mailDensity = ArmourSettings::REPLAY_CHAINMAIL_DENSITY;
					rf.armour->Build(rf.bodyId, rf.appendageIds, rf.appendageCount, config.doll, replayArmour, allowShield, clip);
				}
				else if (rf.armour)
				{
					rf.armour->Destroy();
				}

				const ArmourSettings::ButtonSettings& btn = eq.armourSettings.buttons;
				bool halterButtons = eq.showBodywear && eq.bodywearSettings.style == Apparel::EBodywearStyle::Leotard
					&& eq.bodywearSettings.leotardNeckline == Apparel::ELeotardNeckline::Halter && (btn.halterAuto || btn.halterTop);
				if (btn.sleeveEnds || btn.shirtFront || btn.collar || halterButtons)
				{
					if (!rf.buttons)
					{
						char prefix[64] = {};
						SafeFormat(prefix, "animatrix.analysis.buttons.%d", idx);
						rf.buttons = CreateButtonRig(platform, prefix);
					}
					ButtonGarment garment;
					garment.showShirt = eq.showShirt;
					garment.shirt = eq.shirtSettings;
					garment.showBodywear = eq.showBodywear;
					garment.bodywear = eq.bodywearSettings;
					rf.buttons->Build(rf.bodyId, config.doll, eq.armourSettings, garment);
				}
				else if (rf.buttons)
				{
					rf.buttons->Destroy();
				}

				rf.appliedEquip = eq;
				rf.hasAppliedEquip = true;
			}

			CombatFighterEquipment ResolveEquipmentAtFrame(int32 fighterIdx, uint64 frameIndex) const
			{
				CombatFighterEquipment eq = log.header.fighters[fighterIdx];
				for (const auto& ev : log.equipChanges)
				{
					if (ev.fighterIndex == fighterIdx && ev.frameIndex <= frameIndex)
					{
						eq = ev.equip;
					}
				}
				return eq;
			}

			void RebuildSceneList()
			{
				if (!isActive) return;
				auto& sb = platform.graphics.scene.Builder();
				sb.Clear();
				if (floorId) sb.AddStatics(floorId);
				for (int32 f = 0; f < COMBAT_LOG_MAX_FIGHTERS; ++f)
				{
					auto& rf = fighters[f];
					if (!rf.hasDoll || !rf.bodyId) continue;
					sb.AddDynamicObject(rf.bodyId);
					for (int32 i = 0; i < rf.appendageCount; ++i)
					{
						if (rf.customHairActive && rf.appendageIsHair[i]) continue;
						sb.AddDynamicObject(rf.appendageIds[i]);
					}
					if (rf.customHairActive && rf.customHairEntityId)
					{
						sb.AddDynamicObject(rf.customHairEntityId);
					}
					if (rf.dresserBodyGiven && rf.dresser)
					{
						ROID shirtId = rf.dresser->ShirtEntityId();
						ROID solesId = rf.dresser->IsSolesGpuSkinned() ? rf.dresser->SolesEntityId() : ROID();
						ROID tightsId = rf.dresser->TightsEntityId();
						ROID bodywearId = rf.dresser->BodywearEntityId();
						const Apparel::IDollDresser* dw = rf.dresser;
						rf.dresser->ForEachGarment([&sb, shirtId, solesId, tightsId, bodywearId, dw](ROID gId)
						{
							if (!gId) return;
							if ((shirtId && gId == shirtId) || (solesId && gId == solesId) || (tightsId && gId == tightsId) || (bodywearId && dw->IsBodywearEntity(gId)))
								sb.AddDynamicObject(gId);
							else
								sb.AddStatics(gId);
						});
					}
					if (rf.armour)
					{
						if (rf.armour->EntityId()) sb.AddDynamicObject(rf.armour->EntityId());
						if (rf.armour->MailEntityId()) sb.AddDynamicObject(rf.armour->MailEntityId());
					}
					if (rf.buttons && rf.buttons->EntityId()) sb.AddDynamicObject(rf.buttons->EntityId());
					if (rf.weaponId) sb.AddDynamicObject(rf.weaponId);
				}
			}

			void ApplyPoseFrame(int32 posA, int32 posB, float t)
			{
				if (!isLoaded || log.frames.empty()) return;
				int32 nFrames = (int32)log.frames.size();
				posA = clamp(posA, 0, nFrames - 1);
				posB = clamp(posB, 0, nFrames - 1);
				float blend = (posA == posB) ? 0.0f : clamp(t, 0.0f, 1.0f);

				uint64 activeFrameIdx = log.frames[(size_t)posA].frameIndex;
				int32 nBones = log.header.boneCount;
				bool sceneDirty = false;

				for (int32 f = 0; f < COMBAT_LOG_MAX_FIGHTERS; ++f)
				{
					const auto& ffA = log.fighterFrames[(size_t)posA * COMBAT_LOG_MAX_FIGHTERS + (size_t)f];
					const auto& ffB = log.fighterFrames[(size_t)posB * COMBAT_LOG_MAX_FIGHTERS + (size_t)f];
					auto& rf = fighters[f];
					if (!ffA.isPresent || !rf.hasDoll || !rf.bodyId) continue;

					// Check equipment change at this frame
					CombatFighterEquipment targetEq = ResolveEquipmentAtFrame(f, activeFrameIdx);
					if (!rf.hasAppliedEquip || memcmp(&rf.appliedEquip, &targetEq, sizeof(CombatFighterEquipment)) != 0)
					{
						char warn[160] = {};
						ApplyFighterEquipment(f, targetEq, warn, sizeof(warn));
						if (warn[0]) CopyStr(statusText, sizeof(statusText), warn);
						sceneDirty = true;
					}

					// Rebuild the weapon mesh when its slide changes, with the tolerance of the simulator
					if (ffA.hasWeapon && (fabsf(ffA.slide - rf.builtSlide) > 1.0e-4f || fabsf(ffA.gripSlide - rf.builtGripSlide) > 1.0e-4f || !EqI(ffA.weaponName, rf.builtWeaponName)))
					{
						BuildFighterWeaponMesh(f, ffA.weaponName, ffA.slide, ffA.gripSlide);
						sceneDirty = true;
					}

					Matrix4x4 bodyMat = (blend > 0.0f && ffB.isPresent) ? InterpolateMatrix(ffA.bodyToWorld, ffB.bodyToWorld, blend) : ffA.bodyToWorld;
					if (auto body = API::ForIBodyComponent::Get(rf.bodyId))
					{
						body->SetModelMatrix(bodyMat);
					}

					auto skel = API::ForISkeletonComponent::Get(rf.bodyId);
					auto* pose = skel ? skel->DollPose() : nullptr;
					if (pose && nBones > 0 && !log.bonePoses.empty())
					{
						pose->ResetPose();
						pose->ClearIKCorrections();
						const CombatBonePose* bonesA = log.bonePoses.data() + ((size_t)posA * COMBAT_LOG_MAX_FIGHTERS + (size_t)f) * (size_t)nBones;
						const CombatBonePose* bonesB = (blend > 0.0f && ffB.isPresent)
							? log.bonePoses.data() + ((size_t)posB * COMBAT_LOG_MAX_FIGHTERS + (size_t)f) * (size_t)nBones
							: bonesA;

						int32 dollBoneCount = pose->BoneCount();
						for (int32 lb = 0; lb < nBones; ++lb)
						{
							int32 db = (lb < (int32)rf.logBoneToDollBone.size()) ? rf.logBoneToDollBone[(size_t)lb] : lb;
							if (db < 0 || db >= dollBoneCount) continue;

							Geometry::Transform tr{};
							tr.scale = Vec3{ 1.0f, 1.0f, 1.0f };
							if (blend <= 0.0f)
							{
								tr.translation = bonesA[lb].localPos;
								tr.rotation = NormalizeQuat(bonesA[lb].localRot);
							}
							else
							{
								tr.translation = bonesA[lb].localPos + (bonesB[lb].localPos - bonesA[lb].localPos) * blend;
								tr.rotation = SlerpQuat(bonesA[lb].localRot, bonesB[lb].localRot, blend);
							}
							pose->SetLocalTransform(db, tr);
						}
						// The logged bones are the pose as it was drawn, heel pitch and toe seating included, but they are local transforms, so the pose has no IK corrections.
						// The doll dresser takes a pose without IK corrections and without a walker for a bind pose: for heeled shoes it pitches the feet again and raises the body by the heel rise.
						// An identity correction marks the pose as already posed, which changes nothing in it, so the dresser only seats the toes, as it does in combat
						pose->SetIKCorrection(0, Matrix4x4::Identity());
						skel->MarkPaletteStale();

						// Update appendages to share body transform & pose
						for (int32 ai = 0; ai < rf.appendageCount; ++ai)
						{
							if (auto appBody = API::ForIBodyComponent::Get(rf.appendageIds[ai]))
							{
								appBody->SetModelMatrix(bodyMat);
							}
							auto appSkel = API::ForISkeletonComponent::Get(rf.appendageIds[ai]);
							auto* appPose = appSkel ? appSkel->DollPose() : nullptr;
							if (appPose && !rf.appendageMaps[ai].empty())
							{
								appPose->ResetPose();
								appPose->ClearIKCorrections();
								int32 nAppBones = min(appPose->BoneCount(), (int32)rf.appendageMaps[ai].size());
								for (int32 ab = 0; ab < nAppBones; ++ab)
								{
									int32 bodyB = rf.appendageMaps[ai][(size_t)ab];
									if (bodyB >= 0 && bodyB < dollBoneCount)
									{
										Matrix4x4 bl = pose->GetBoneLocal(bodyB);
										Geometry::Transform tr{};
										tr.translation = bl.GetPosition();
										tr.rotation = QuatFromMatrix(bl);
										tr.scale = Vec3{ 1.0f, 1.0f, 1.0f };
										appPose->SetLocalTransform(ab, tr);
									}
								}
								appSkel->MarkPaletteStale();
							}
						}

						// Custom hairstyle follows head bone
						if (rf.customHairActive && rf.customHairEntityId && rf.headBone >= 0 && rf.headBone < dollBoneCount)
						{
							if (auto hairBody = API::ForIBodyComponent::Get(rf.customHairEntityId))
							{
								hairBody->SetModelMatrix(bodyMat * pose->GetBoneWorld(rf.headBone));
							}
						}
					}

					// Weapon world matrix directly from recorded data
					if (rf.weaponId)
					{
						if (auto wb = API::ForIBodyComponent::Get(rf.weaponId))
						{
							if (ffA.hasWeapon)
							{
								Matrix4x4 wMat = (blend > 0.0f && ffB.isPresent && ffB.hasWeapon)
									? InterpolateMatrix(ffA.weaponWorld, ffB.weaponWorld, blend)
									: ffA.weaponWorld;
								wb->SetModelMatrix(wMat);
							}
							else
							{
								wb->SetModelMatrix(Matrix4x4::Translate(Vec3{ 0, 0, -100.0f }));
							}
						}
					}

					// Update dresser on the posed body
					if (rf.dresserBodyGiven && rf.dresser)
					{
						platform.graphics.scene.AdvanceAnimations(Seconds{ 0.0f });
					}
				}

				// The logged body matrix is the drawn one, which already includes the sole lift, and the logged weapon is in the world.
				// The dresser raises the body onto its soles again, which lifts her away from her weapon, so put every body back where it was logged.
				// This follows all the dresser updates, as each fighter's update refreshes every dresser
				for (int32 f = 0; f < COMBAT_LOG_MAX_FIGHTERS; ++f)
				{
					const auto& ffA = log.fighterFrames[(size_t)posA * COMBAT_LOG_MAX_FIGHTERS + (size_t)f];
					const auto& ffB = log.fighterFrames[(size_t)posB * COMBAT_LOG_MAX_FIGHTERS + (size_t)f];
					auto& rf = fighters[f];
					if (!ffA.isPresent || !rf.hasDoll || !rf.bodyId) continue;
					Matrix4x4 bodyMat = (blend > 0.0f && ffB.isPresent) ? InterpolateMatrix(ffA.bodyToWorld, ffB.bodyToWorld, blend) : ffA.bodyToWorld;
					if (auto body = API::ForIBodyComponent::Get(rf.bodyId))
					{
						body->SetModelMatrix(bodyMat);
					}
					for (int32 ai = 0; ai < rf.appendageCount; ++ai)
					{
						if (auto appBody = API::ForIBodyComponent::Get(rf.appendageIds[ai]))
						{
							appBody->SetModelMatrix(bodyMat);
						}
					}
					if (rf.dresserBodyGiven && rf.dresser)
					{
						rf.dresser->ForEachGarment([&rf](ROID gId)
						{
							FollowDollModel(rf.bodyId, gId);
						});
					}
					auto skel = API::ForISkeletonComponent::Get(rf.bodyId);
					auto* pose = skel ? skel->DollPose() : nullptr;
					if (rf.customHairActive && rf.customHairEntityId && pose && rf.headBone >= 0 && rf.headBone < pose->BoneCount())
					{
						if (auto hairBody = API::ForIBodyComponent::Get(rf.customHairEntityId))
						{
							hairBody->SetModelMatrix(bodyMat * pose->GetBoneWorld(rf.headBone));
						}
					}
					if (rf.armour)
					{
						rf.armour->Update(rf.bodyId);
					}
					if (rf.buttons)
					{
						const Components::ROID previousButtons = rf.buttons->EntityId();
						if (rf.hasAppliedEquip)
						{
							const CombatFighterEquipment& eq = rf.appliedEquip;
							ButtonGarment garment;
							garment.showShirt = eq.showShirt;
							garment.shirt = eq.shirtSettings;
							garment.showBodywear = eq.showBodywear;
							garment.bodywear = eq.bodywearSettings;
							rf.buttons->Build(rf.bodyId, config.doll, eq.armourSettings, garment);
						}
						rf.buttons->Update(rf.bodyId);
						if (previousButtons != rf.buttons->EntityId()) sceneDirty = true;
					}
				}

				if (sceneDirty) RebuildSceneList();
			}

			// Aims the camera midway between the fighters of the frame on show, leaving it where it is if there are none
			void AimAtFighters()
			{
				if (log.frames.empty()) return;
				size_t first = (size_t)clamp(currentPos, 0, (int32)log.frames.size() - 1) * COMBAT_LOG_MAX_FIGHTERS;
				Vec3 sum{ 0, 0, 0 };
				int32 count = 0;
				for (size_t f = 0; f < (size_t)COMBAT_LOG_MAX_FIGHTERS && first + f < log.fighterFrames.size(); ++f)
				{
					auto& fighter = log.fighterFrames[first + f];
					if (!fighter.isPresent) continue;
					sum = sum + fighter.bodyToWorld.GetPosition();
					count++;
				}
				if (count > 0) camTarget = sum * (1.0f / (float)count) + Vec3{ 0, 0, 1.0f };
			}

			void UpdateCamera()
			{
				float yawRad = Degrees{ camYawDeg }.ToRadians().radians;
				float pitchRad = Degrees{ camPitchDeg }.ToRadians().radians;
				float cosP = cosf(pitchRad);
				Vec3 forward{ cosP * cosf(yawRad), cosP * sinf(yawRad), sinf(pitchRad) };
				Vec3 eye = camTarget - forward * camDistance;
				if (eye.z < 0.15f) eye.z = 0.15f;

				Vec3 lookFwd = SafeNormalize(camTarget - eye, Vec3{ 1, 0, 0 });
				Vec3 right = SafeNormalize(Cross(lookFwd, Vec3{ 0, 0, 1 }), Vec3{ 0, -1, 0 });
				Vec3 up = Cross(right, lookFwd);
				Vec3 back = -lookFwd;
				Matrix4x4 rot = Matrix4x4::Identity();
				rot.row0 = Vec4{ right.x, up.x, back.x, 0 };
				rot.row1 = Vec4{ right.y, up.y, back.y, 0 };
				rot.row2 = Vec4{ right.z, up.z, back.z, 0 };
				Quat q;
				Matrix4x4::GetRotationQuat(rot, q);
				auto& camera = platform.graphics.camera;
				camera.SetRHProjection(config.stage.cameraFov, 0.05f, 500.0f);
				camera.SetPosition(eye);
				camera.SetOrientation(q);
			}

			void UpdateLights()
			{
				auto& sb = platform.graphics.scene.Builder();
				const auto& li = config.lighting;

				LightSpec key{};
				key.position = camTarget + Vec3{ 2.5f, -3.5f, 4.5f };
				key.direction = SafeNormalize(camTarget - key.position, Vec3{ 0, 0, -1 });
				float kInt = max(0.8f, li.keyIntensity);
				key.diffuse = RGBA(1.0f * kInt, 0.98f * kInt, 0.95f * kInt, 1.0f);
				key.ambience = RGBA(0.28f, 0.30f, 0.35f, 1.0f);
				key.fov = Degrees{ 70.0f };
				key.cutoffAngle = Degrees{ 35.0f };
				key.cutoffPower = 1.0f;
				key.attenuation = 0.01f;
				key.nearPlane = Metres{ 0.5f };
				key.farPlane = Metres{ 25.0f };
				key.fogConstant = -0.01f;
				key.shadowFudge = 1.0f;
				sb.SetLight(key, 0);
				sb.SetLightPriority(0, 100);
				sb.SetLightShadows(0, true);
				sb.SetLightEnabled(0, true);

				LightSpec fill = key;
				fill.position = camTarget + Vec3{ -3.0f, 2.5f, 2.8f };
				fill.direction = SafeNormalize(camTarget - fill.position, Vec3{ 0, 0, -1 });
				fill.diffuse = RGBA(0.55f, 0.62f, 0.78f, 1.0f);
				fill.ambience = RGBA(0.0f, 0.0f, 0.0f, 0.0f);
				sb.SetLight(fill, 1);
				sb.SetLightPriority(1, 50);
				sb.SetLightShadows(1, false);
				sb.SetLightEnabled(1, true);
			}

		public:
			explicit AnalysisStage(Platform& p) : platform(p) {}

			~AnalysisStage()
			{
				DestroyAllEntities();
			}

			void Build(const AnimatrixConfig& cfg) override
			{
				config = cfg;
				EnsureNeckSkinSampled();
				if (isActive)
				{
					Deactivate();
					Activate();
				}
			}

			void Activate() override
			{
				if (isActive) return;
				isActive = true;
				BuildFloorMesh();
				floorId = CreateBody(Matrix4x4::Identity(), ANALYSIS_FLOOR_MESH);

				if (isLoaded && !log.frames.empty())
				{
					char warn[256] = {};
					uint64 fIdx = log.frames[(size_t)clamp(currentPos, 0, (int32)log.frames.size() - 1)].frameIndex;
					for (int32 f = 0; f < COMBAT_LOG_MAX_FIGHTERS; ++f)
					{
						if (f < log.header.initialFighterCount || log.fighterFrames[(size_t)currentPos * COMBAT_LOG_MAX_FIGHTERS + (size_t)f].isPresent)
						{
							SpawnReplayFighter(f, ResolveEquipmentAtFrame(f, fIdx), warn, sizeof(warn));
						}
					}
					if (warn[0]) CopyStr(statusText, sizeof(statusText), warn);
					ApplyPoseFrame(currentPos, currentPos, 0.0f);
				}

				RebuildSceneList();
				UpdateCamera();
				UpdateLights();
			}

			void Deactivate() override
			{
				if (!isActive) return;
				isActive = false;
				DestroyAllEntities();
				platform.graphics.renderer.Particles().ClearPlasma();
			}

			bool IsActive() const override { return isActive; }

			bool TryGetBoneToWorld(int32 fighter, int32 bone, OUT Matrix4x4& boneToWorld) const override
			{
				if (fighter < 0 || fighter >= COMBAT_LOG_MAX_FIGHTERS) return false;
				const auto& rf = fighters[fighter];
				if (!rf.hasDoll || !rf.bodyId) return false;
				auto skel = API::ForISkeletonComponent::Get(rf.bodyId);
				auto* pose = skel ? skel->DollPose() : nullptr;
				auto body = API::ForIBodyComponent::Get(rf.bodyId);
				if (!pose || !body || bone < 0 || bone >= pose->BoneCount()) return false;
				boneToWorld = body->Model() * pose->GetBoneWorld(bone);
				return true;
			}

			void PlayEventsUpTo(uint64 frameIndex)
			{
				const auto& events = log.effectEvents;
				while (effectsNextEvent < events.size() && events[effectsNextEvent].frameIndex <= frameIndex)
				{
					combatEffects->PlayEvent(events[effectsNextEvent]);
					effectsNextEvent++;
				}
			}

			// Plays the recorded effects up to posA, then part way through the interval to the next frame. Rebuilds from the start when going back
			void UpdateCombatEffects(int32 posA, float blend)
			{
				if (!combatEffects) combatEffects = CreateCombatEffects();
				combatEffects->SetSettings(config.effects);
				if (!isLoaded || log.frames.empty())
				{
					combatEffects->Clear();
					platform.graphics.renderer.Particles().ClearPlasma();
					return;
				}

				int32 nFrames = (int32)log.frames.size();
				posA = clamp(posA, 0, nFrames - 1);
				// Scrubbing back within the interval of the same frame cannot be undone, so start again from the beginning
				int32 nextForBlend = min(posA + 1, nFrames - 1);
				float wantNow = clamp(blend, 0.0f, 1.0f) * (nextForBlend > posA ? max(0.0f, log.frames[(size_t)nextForBlend].dt) : 0.0f);
				bool wentBackInFrame = posA == effectsPos && wantNow + 1.0e-6f < effectsAppliedDt;
				constexpr int32 MAX_FRAMES_STEPPED = 240; // A longer jump forward is rebuilt, as a jump back is
				if (effectsPos < 0 || posA < effectsPos || wentBackInFrame || posA - effectsPos > MAX_FRAMES_STEPPED)
				{
					combatEffects->Clear();
					effectsNextEvent = 0;
					effectsPos = -1;
					effectsAppliedDt = 0.0f;
					// Only as far back as a cut lasts, and in coarse steps until the last seconds, as anything flying before then has died. So scrubbing a long log stays quick
					constexpr float FINE_SECONDS = 1.5f;
					constexpr float COARSE_STEP_SECONDS = 0.1f;
					int32 startPos = posA;
					float secondsBack = 0.0f;
					while (startPos > 0 && secondsBack < config.effects.cutLifetime)
					{
						secondsBack += max(0.0f, log.frames[(size_t)startPos].dt);
						startPos--;
					}
					if (startPos > 0)
					{
						uint64 startFrame = log.frames[(size_t)startPos].frameIndex;
						while (effectsNextEvent < log.effectEvents.size() && log.effectEvents[effectsNextEvent].frameIndex < startFrame) effectsNextEvent++;
					}
					float unspent = 0.0f;
					for (int32 i = startPos; i < posA; i++)
					{
						PlayEventsUpTo(log.frames[(size_t)i].frameIndex);
						float stepDt = max(0.0f, log.frames[(size_t)i + 1].dt);
						unspent += stepDt;
						secondsBack -= stepDt;
						if (secondsBack > FINE_SECONDS && unspent < COARSE_STEP_SECONDS) continue;
						combatEffects->Advance(unspent, *this);
						unspent = 0.0f;
					}
					if (unspent > 0.0f) combatEffects->Advance(unspent, *this);
					effectsPos = posA;
					PlayEventsUpTo(log.frames[(size_t)posA].frameIndex);
				}
				else
				{
					bool firstStep = true;
					while (effectsPos < posA)
					{
						effectsPos++;
						PlayEventsUpTo(log.frames[(size_t)effectsPos].frameIndex);
						float dt = max(0.0f, log.frames[(size_t)effectsPos].dt);
						float already = firstStep ? effectsAppliedDt : 0.0f; // The part of this interval already simulated while interpolating
						firstStep = false;
						combatEffects->Advance(max(0.0f, dt - already), *this);
						effectsAppliedDt = 0.0f;
					}
					PlayEventsUpTo(log.frames[(size_t)posA].frameIndex);
				}

				int32 nextPos = min(posA + 1, nFrames - 1);
				float interval = nextPos > posA ? max(0.0f, log.frames[(size_t)nextPos].dt) : 0.0f;
				float want = clamp(blend, 0.0f, 1.0f) * interval;
				if (want > effectsAppliedDt)
				{
					combatEffects->Advance(want - effectsAppliedDt, *this);
					effectsAppliedDt = want;
				}

				Matrix4x4 worldToScreen, world, proj;
				Vec4 eye4{ 0, 0, 0, 0 }, viewDir{ 0, 0, 0, 0 };
				platform.graphics.scene.GetCamera(OUT worldToScreen, OUT world, OUT proj, OUT eye4, OUT viewDir);
				combatEffects->Submit(platform.graphics.renderer.Particles(), *this, Vec3{ eye4.x, eye4.y, eye4.z });
			}

			void Update(Seconds dt) override
			{
				if (!isActive) return;
				float realDt = clamp((float)dt, 0.0f, 0.1f);

				if (isLoaded && !log.frames.empty())
				{
					int32 nFrames = (int32)log.frames.size();
					int32 startP = isLooping ? clamp(loopStartPos, 0, nFrames - 1) : 0;
					int32 endP = isLooping ? clamp(loopEndPos, startP, nFrames - 1) : (nFrames - 1);

					if (isPlaying && nFrames > 1)
					{
						float advanceSec = realDt * clamp(playbackSpeed, 0.05f, 2.0f);
						float curDt = max(0.001f, log.frames[(size_t)currentPos].dt);
						subFrameT += advanceSec / curDt;
						while (subFrameT >= 1.0f)
						{
							subFrameT -= 1.0f;
							currentPos++;
							if (currentPos > endP)
							{
								if (isLooping)
								{
									currentPos = startP;
								}
								else
								{
									currentPos = endP;
									subFrameT = 0.0f;
									isPlaying = false;
									break;
								}
							}
							curDt = max(0.001f, log.frames[(size_t)currentPos].dt);
						}

						int32 nextPos = currentPos + 1;
						if (nextPos > endP) nextPos = isLooping ? startP : endP;
						ApplyPoseFrame(currentPos, nextPos, isPlaying ? subFrameT : 0.0f);
					}
					else
					{
						// Paused or single-frame: show exact recorded frame with no interpolation
						subFrameT = 0.0f;
						ApplyPoseFrame(currentPos, currentPos, 0.0f);
					}
				}

				UpdateCombatEffects(currentPos, isPlaying ? subFrameT : 0.0f);

				UpdateCamera();
				UpdateLights();
			}

			bool LoadLog(cstr fileName, OUT char* outStatus, size_t outStatusCapacity) override
			{
				CombatLogData newLog;
				char loadStatus[256] = {};
				if (!LoadCombatLogSEXML(platform, fileName, OUT newLog, loadStatus, sizeof(loadStatus)))
				{
					CopyStr(statusText, sizeof(statusText), loadStatus);
					if (outStatus && outStatusCapacity > 0) CopyStr(outStatus, outStatusCapacity, loadStatus);
					return false;
				}

				log = std::move(newLog);
				isLoaded = true;
				effectsPos = -1;
				CopyStr(loadedFileName, sizeof(loadedFileName), fileName ? fileName : "");
				isPlaying = false;
				currentPos = 0;
				subFrameT = 0.0f;
				loopStartPos = 0;
				loopEndPos = max(0, (int32)log.frames.size() - 1);

				char warn[256] = {};
				if (isActive)
				{
					uint64 firstIdx = log.frames[0].frameIndex;
					for (int32 f = 0; f < COMBAT_LOG_MAX_FIGHTERS; ++f)
					{
						bool anyPresent = (f < log.header.initialFighterCount);
						for (size_t i = 0; !anyPresent && i < log.frames.size(); ++i)
						{
							if (log.fighterFrames[i * COMBAT_LOG_MAX_FIGHTERS + (size_t)f].isPresent) anyPresent = true;
						}
						if (anyPresent)
						{
							SpawnReplayFighter(f, ResolveEquipmentAtFrame(f, firstIdx), warn, sizeof(warn));
						}
						else
						{
							DestroyFighter(f);
						}
					}
					ApplyPoseFrame(0, 0, 0.0f);
					RebuildSceneList();
				}

				// Frame camera on fighter midpoint
				AimAtFighters();

				if (warn[0])
				{
					SafeFormat(statusText, "%s (%s)", loadStatus, warn);
				}
				else
				{
					CopyStr(statusText, sizeof(statusText), loadStatus);
				}
				if (outStatus && outStatusCapacity > 0) CopyStr(outStatus, outStatusCapacity, statusText);
				return true;
			}

			bool SaveLoopClip(OUT char* outSavedFileName, size_t outFileNameCapacity, OUT char* outStatus, size_t outStatusCapacity) override
			{
				if (!isLoaded || log.frames.empty())
				{
					if (outStatus && outStatusCapacity > 0) SafeFormat(outStatus, outStatusCapacity, "No combat log loaded to save loop from.");
					return false;
				}
				char savedName[192] = {};
				char saveStatus[256] = {};
				bool ok = SaveCombatLogClipSEXML(platform, log, loopStartPos, loopEndPos, loadedFileName, savedName, sizeof(savedName), saveStatus, sizeof(saveStatus));
				CopyStr(statusText, sizeof(statusText), saveStatus);
				if (outSavedFileName && outFileNameCapacity > 0) CopyStr(outSavedFileName, outFileNameCapacity, savedName);
				if (outStatus && outStatusCapacity > 0) CopyStr(outStatus, outStatusCapacity, saveStatus);
				return ok;
			}

			void TogglePlayPause() override
			{
				if (!isLoaded || log.frames.empty()) return;
				isPlaying = !isPlaying;
				if (isPlaying)
				{
					int32 nFrames = (int32)log.frames.size();
					int32 startP = isLooping ? clamp(loopStartPos, 0, nFrames - 1) : 0;
					int32 endP = isLooping ? clamp(loopEndPos, startP, nFrames - 1) : (nFrames - 1);
					if (currentPos >= endP) currentPos = startP;
					subFrameT = 0.0f;
				}
			}

			void StepFrame(int32 delta) override
			{
				if (!isLoaded || log.frames.empty()) return;
				isPlaying = false;
				subFrameT = 0.0f;
				int32 nFrames = (int32)log.frames.size();
				currentPos = clamp(currentPos + delta, 0, nFrames - 1);
				if (isActive) ApplyPoseFrame(currentPos, currentPos, 0.0f);
			}

			void SetScrubPos(int32 pos) override
			{
				if (!isLoaded || log.frames.empty()) return;
				isPlaying = false;
				subFrameT = 0.0f;
				int32 nFrames = (int32)log.frames.size();
				currentPos = clamp(pos, 0, nFrames - 1);
				if (isActive) ApplyPoseFrame(currentPos, currentPos, 0.0f);
			}

			void SetPlaybackSpeed(float speed) override
			{
				playbackSpeed = clamp(speed, 0.05f, 2.0f);
			}

			void SetLooping(bool loop) override
			{
				isLooping = loop;
			}

			void SetLoopStartPos(int32 pos) override
			{
				if (!isLoaded || log.frames.empty()) return;
				int32 nFrames = (int32)log.frames.size();
				loopStartPos = clamp(pos, 0, nFrames - 1);
				if (loopEndPos < loopStartPos) loopEndPos = loopStartPos;
				if (isLooping && currentPos < loopStartPos) currentPos = loopStartPos;
			}

			void SetLoopEndPos(int32 pos) override
			{
				if (!isLoaded || log.frames.empty()) return;
				int32 nFrames = (int32)log.frames.size();
				loopEndPos = clamp(pos, 0, nFrames - 1);
				if (loopStartPos > loopEndPos) loopStartPos = loopEndPos;
				if (isLooping && currentPos > loopEndPos) currentPos = loopEndPos;
			}

			void DragView(int32 dx, int32 dy) override
			{
				camYawDeg -= (float)dx * 0.35f;
				camPitchDeg = clamp(camPitchDeg - (float)dy * 0.25f, -75.0f, 75.0f);
			}

			void ZoomBy(int32 clicks) override
			{
				camDistance = clamp(camDistance * powf(0.9f, (float)clicks), 0.6f, 15.0f);
			}

			void RotateViewBy(Degrees turn) override
			{
				camYawDeg += (float)turn;
			}

			void ResetView() override
			{
				camYawDeg = -90.0f;
				camPitchDeg = -10.0f;
				camDistance = 3.2f;
				camTarget = Vec3{ 0.0f, 0.0f, 1.05f };
				AimAtFighters();
			}

			void MoveFreeCamera(float forward, float right, float up, float metresPerSecond, float realSeconds) override
			{
				float yawRad = Degrees{ camYawDeg }.ToRadians().radians;
				Vec3 fwd{ cosf(yawRad), sinf(yawRad), 0.0f };
				Vec3 rgt{ sinf(yawRad), -cosf(yawRad), 0.0f };
				float step = metresPerSecond * realSeconds;
				camTarget = camTarget + fwd * (forward * step) + rgt * (right * step) + Vec3{ 0, 0, up * step };
			}

			void GetTelemetry(OUT AnalysisTelemetry& t) const override
			{
				t = AnalysisTelemetry{};
				t.isLoaded = isLoaded && !log.frames.empty();
				t.isPlaying = isPlaying;
				t.isLooping = isLooping;
				t.playbackSpeed = playbackSpeed;
				CopyStr(t.loadedFileName, sizeof(t.loadedFileName), loadedFileName);
				CopyStr(t.status, sizeof(t.status), statusText);

				if (!t.isLoaded) return;

				int32 nFrames = (int32)log.frames.size();
				int32 pos = clamp(currentPos, 0, nFrames - 1);
				t.frameCount = nFrames;
				t.currentPos = pos;
				t.currentFrameIndex = log.frames[(size_t)pos].frameIndex;
				t.firstFrameIndex = log.frames.front().frameIndex;
				t.lastFrameIndex = log.frames.back().frameIndex;
				t.currentTime = log.frames[(size_t)pos].simTime - log.frames.front().simTime;
				t.totalDuration = log.frames.back().simTime - log.frames.front().simTime;
				t.loopStartPos = clamp(loopStartPos, 0, nFrames - 1);
				t.loopEndPos = clamp(loopEndPos, t.loopStartPos, nFrames - 1);
				t.loopStartFrameIndex = log.frames[(size_t)t.loopStartPos].frameIndex;
				t.loopEndFrameIndex = log.frames[(size_t)t.loopEndPos].frameIndex;

				for (int32 f = 0; f < COMBAT_LOG_MAX_FIGHTERS; ++f)
				{
					const auto& ff = log.fighterFrames[(size_t)pos * COMBAT_LOG_MAX_FIGHTERS + (size_t)f];
					auto& outF = t.fighters[f];
					outF.isPresent = ff.isPresent != 0;
					if (!outF.isPresent) continue;

					CopyStr(outF.weaponName, sizeof(outF.weaponName), ff.weaponName);
					CopyStr(outF.guardName, sizeof(outF.guardName), ff.guardName);
					CopyStr(outF.swingName, sizeof(outF.swingName), ff.swingName);
					CopyStr(outF.attackSpot, sizeof(outF.attackSpot), ff.attackSpot);
					CopyStr(outF.gazeSpot, sizeof(outF.gazeSpot), ff.gazeSpot);
					CopyStr(outF.attackResult, sizeof(outF.attackResult), ff.attackResult);
					CopyStr(outF.lastEvent, sizeof(outF.lastEvent), ff.lastEvent);
					CopyStr(outF.intention, sizeof(outF.intention), ff.intention);
					CopyStr(outF.moveName, sizeof(outF.moveName), FighterMoveName(ff.lastMove));
					outF.scoreHits = ff.scoreHits;
					outF.scoreParries = ff.scoreParries;
					outF.scoreHitsTaken = ff.scoreHitsTaken;

					SafeFormat(outF.aiSummary, "%s | %s | ex:%s def:%s | tgt:%s (%.2fm)",
						ff.intention[0] ? ff.intention : FighterMoveName(ff.lastMove),
						Combat::ApproachPhaseName((Combat::EApproachPhase)ff.approachPhase),
						Combat::ExchangePhaseName((Combat::EExchangePhase)ff.exchangePhase),
						Combat::DefencePhaseName((Combat::EDefencePhase)ff.defencePhase),
						ff.attackSpot[0] ? ff.attackSpot : "-",
						ff.targetDistance);

					SafeFormat(outF.stateSummary, "%s | %s | %s (%s %.2fs)%s%s",
						ff.weaponName[0] ? ff.weaponName : "Unarmed",
						ff.guardName[0] ? ff.guardName : "-",
						ff.swingName[0] ? ff.swingName : "-",
						SwingPhaseName(ff.swingPhase),
						ff.swingSeconds,
						ff.isDead ? " [DEAD]" : "",
						ff.isHitRagdoll ? " [RAGDOLL]" : "");

					CombatFighterEquipment eq = ResolveEquipmentAtFrame(f, t.currentFrameIndex);
					SafeFormat(outF.equipSummary, "W:%s S:%d H:%s %s%s%s",
						eq.weaponName[0] ? eq.weaponName : "none",
						(int32)eq.armourSettings.shieldType,
						eq.hairstyle[0] ? eq.hairstyle : "orig",
						eq.showShirt ? "Shirt " : "",
						eq.showTrousers ? "Trousers " : "",
						eq.showSoles ? "Shoes" : "");
				}
			}

			void Free() override { delete this; }
		};
	}

	IAnalysisStage* CreateAnalysisStage(Platform& platform)
	{
		return new AnalysisStage(platform);
	}
}
