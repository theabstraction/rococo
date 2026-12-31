#include <rococo.dolls.h>
#include "rococo.dolls.cache.h"
#include <sexy.types.h>
#include <Sexy.S-Parser.h>
#include <rococo.allocators.h>
#include <rococo.hashtable.h>
#include <rococo.strings.h>
#include <rococo.functional.h>
#include <rococo.binaries.h>
#include <vector>
#include <unordered_map>
#include <cmath>
#include <rococo.maths.h>
#include <rococo.io.h>

using namespace Rococo::Sex;
using namespace Rococo::Strings;
using namespace Rococo::Dolls::Geometry;
using namespace Rococo::IO;

namespace Rococo::Dolls
{
	namespace Impl
	{
		using Triangle = Rococo::Dolls::Geometry::Triangle;
		enum { MAX_NAME_LENGTH = 255 };

		int AssertGetIndex(cr_sex s, cstr err)
		{
			if (!IsAtomic(s))
			{
				Throw(s, "Expecting atomic integer. %s", err);
			}

			cstr svalue = s.c_str();
			int i = atoi(svalue);
			if (i == 0)
			{
				if (!Eq(svalue, "0"))
				{
					Throw(s, "Expecting atomic integer. %s", err);
				}
			}

			return i;
		}

		void AssertAtomicLiteral(cr_sex s, cstr expected, cstr errMsg)
		{
			if (!IsAtomic(s) || !Eq(expected, s.c_str()))
			{
				Throw(s, "%s", errMsg);
			}
		}

		struct Section: ISection
		{
			int32 dollModelMaterialId = 0;
			std::vector<Triangle> triangles;

			int32 MaterialIndex() const override
			{
				return dollModelMaterialId;
			}

			ArrayInternal<Triangle> GetTriangleArray() const override
			{
				return { triangles.data(), triangles.size() };
			}
		};

		struct LOD: ILod
		{
			std::vector<Vertex> vertices;
			std::vector<Section> sections;

			ArrayInternal<Vertex> GetVertexArray() const override
			{
				return { vertices.data(), vertices.size() };
			}

			int32 GetSectionCount() const override
			{
				return (int32) sections.size();
			}

			const ISection& GetSection(int32 index) const override
			{
				size_t i = (size_t)index;
				if (i >= sections.size())
				{
					Throw(0, "Bad sections index %d", index);
				}
				return sections[index];
			}
		};

		struct SubModel: ISubModel
		{
			HString name;
			stringmap<int32> boneNameToIndex;
			std::vector<Bone> bones;
			std::vector<LOD> lods;

			cstr Name() const override
			{
				return name;
			}

			int32 GetBoneIndex(cstr boneName) const override
			{
				auto i = boneNameToIndex.find(boneName);
				return i != boneNameToIndex.end() ? i->second : -1;
			}

			ArrayInternal<Bone> GetBoneArray() const override
			{
				return { bones.data(), bones.size() };
			}

			int32 GetLODCount() const override
			{
				return (int32) lods.size();
			}

			const ILod& Lod(int32 index) const override
			{
				size_t i = (size_t)index;
				if (i >= lods.size())
				{
					Throw(0, "Bad Lod index %d", index);
				}
				return lods[i];
			}
		};

		struct DollModel: IDollModelSupervisor
		{
			IdDollModel id;
			cstr name = nullptr;

			IdDollModel Id() const override
			{
				return id;
			}

			cstr Name() const override
			{
				return name;
			}

			void Free() override
			{
				delete this;
			}

			// A copy of this doll as it was before any morph: the unmorphed snapshot if a morph has been applied, otherwise the doll as it is now.
			// The bone names are kept by the copy's own bone name maps, so the copy does not depend on this doll
			IDollModelSupervisor* CloneUnmorphed(IdDollModel cloneId, cstr cloneName) override
			{
				AutoFree<DollModel> clone = new DollModel(cloneId);
				clone->name = cloneName;
				clone->subModels.clear();
				clone->subModels.resize(subModels.size());

				for (size_t s = 0; s < subModels.size(); s++)
				{
					const SubModel& src = subModels[s];
					SubModel& dest = clone->subModels[s];
					dest.name = src.name;

					const std::vector<Bone>& bones = hasMorphSnapshot ? morphSnapshot[s].bones : src.bones;
					dest.bones.resize(bones.size());
					for (size_t b = 0; b < bones.size(); b++)
					{
						auto entry = dest.boneNameToIndex.insert(bones[b].boneName, (int32) b);
						dest.bones[b] = bones[b];
						dest.bones[b].boneName = entry.first->first;
					}

					dest.lods.resize(src.lods.size());
					for (size_t l = 0; l < src.lods.size(); l++)
					{
						dest.lods[l].sections = src.lods[l].sections;
						dest.lods[l].vertices = hasMorphSnapshot ? morphSnapshot[s].lodVertices[l] : src.lods[l].vertices;
					}
				}

				return clone.Detach();
			}

			int32 SubModelCount() const override
			{
				return (int32) subModels.size();
			}

			const ISubModel& GetSubModel(int32 index) const override
			{
				size_t i = (size_t)index;
				if (i >= subModels.size())
				{
					Throw(0, "Bad SubModels index %d", index);
				}
				return subModels[i];
			}

			std::vector<SubModel> subModels;

			struct SubModelSnapshot
			{
				std::vector<Bone> bones;
				std::vector<std::vector<Vertex>> lodVertices;
			};
			bool hasMorphSnapshot = false;
			std::vector<SubModelSnapshot> morphSnapshot;

			static Matrix4x4 MatrixFromTransform(const Transform& t)
			{
				Quat unitRotation;
				if (!TryNormalize(t.rotation, OUT unitRotation))
				{
					unitRotation = Quat();
				}
				Matrix4x4 rotation;
				Matrix4x4::FromQuatAndThenTranspose(unitRotation, OUT rotation);
				return Matrix4x4::Translate(t.translation) * rotation * Matrix4x4::Scale(t.scale.x, t.scale.y, t.scale.z);
			}

			static void ParseBoneChain(const SubModel& sm, cstr chainSpec, std::vector<int32>& outBones)
			{
				outBones.clear();
				if (!chainSpec || !*chainSpec) return;
				cstr p = chainSpec;
				while (*p)
				{
					while (*p == ' ' || *p == '\t' || *p == ',' || *p == ';') p++;
					if (!*p) break;
					cstr start = p;
					while (*p && *p != ' ' && *p != '\t' && *p != ',' && *p != ';') p++;
					char buf[MAX_NAME_LENGTH + 1];
					size_t len = (size_t)(p - start);
					if (len > MAX_NAME_LENGTH) len = MAX_NAME_LENGTH;
					memcpy(buf, start, len);
					buf[len] = 0;
					int32 idx = sm.GetBoneIndex(buf);
					if (idx >= 0) outBones.push_back(idx);
				}
			}

			static void MarkSubtree(const std::vector<Bone>& bones, int32 rootBone, std::vector<uint8>& mask)
			{
				if (rootBone < 0 || (size_t)rootBone >= bones.size()) return;
				mask[(size_t)rootBone] = 1;
				for (size_t i = (size_t)rootBone + 1; i < bones.size(); i++)
				{
					int32 parent = bones[i].parentBoneId;
					if (parent >= 0 && (size_t)parent < mask.size() && mask[(size_t)parent] != 0)
					{
						mask[i] = 1;
					}
				}
			}

			static float SmoothStep01(float t)
			{
				float x = clamp(t, 0.0f, 1.0f);
				return x * x * (3.0f - 2.0f * x);
			}

			static Vec3 NormalizeOrFallback(cr_vec3 v, cr_vec3 fallback)
			{
				float len = Length(v);
				return len > 1.0e-6f ? (v * (1.0f / len)) : fallback;
			}

			static void RecomputeSmoothNormals(LOD& lod, const std::vector<Vertex>& origVerts)
			{
				size_t nVerts = lod.vertices.size();
				if (nVerts == 0 || origVerts.size() != nVerts) return;

				std::vector<Vec3> accum(nVerts, Vec3{ 0, 0, 0 });
				for (const auto& sec : lod.sections)
				{
					for (const auto& tri : sec.triangles)
					{
						if (tri.A < 0 || tri.B < 0 || tri.C < 0 ||
							(size_t)tri.A >= nVerts || (size_t)tri.B >= nVerts || (size_t)tri.C >= nVerts) continue;
						const Vec3& pA = lod.vertices[(size_t)tri.A].position;
						const Vec3& pB = lod.vertices[(size_t)tri.B].position;
						const Vec3& pC = lod.vertices[(size_t)tri.C].position;
						Vec3 fn = Cross(pB - pA, pC - pA);
						if (Dot(fn, fn) < 1.0e-18f) continue;
						Vec3 origN = origVerts[(size_t)tri.A].normal + origVerts[(size_t)tri.B].normal + origVerts[(size_t)tri.C].normal;
						if (Dot(fn, origN) < 0.0f) fn = fn * -1.0f;
						accum[(size_t)tri.A] = accum[(size_t)tri.A] + fn;
						accum[(size_t)tri.B] = accum[(size_t)tri.B] + fn;
						accum[(size_t)tri.C] = accum[(size_t)tri.C] + fn;
					}
				}

				// Weld smooth normals across UV seams (vertices sharing original position and agreeing original normal)
				auto posKey = [](cr_vec3 p) -> uint64
				{
					int64 ix = (int64)llround((double)p.x * 10000.0);
					int64 iy = (int64)llround((double)p.y * 10000.0);
					int64 iz = (int64)llround((double)p.z * 10000.0);
					uint64 h = (uint64)ix * 73856093ULL;
					h ^= (uint64)iy * 19349663ULL;
					h ^= (uint64)iz * 83492791ULL;
					return h;
				};

				std::unordered_map<uint64, std::vector<size_t>> buckets;
				buckets.reserve(nVerts);
				for (size_t i = 0; i < nVerts; i++)
				{
					buckets[posKey(origVerts[i].position)].push_back(i);
				}

				for (size_t i = 0; i < nVerts; i++)
				{
					const auto& bucket = buckets[posKey(origVerts[i].position)];
					Vec3 sum{ 0, 0, 0 };
					const Vec3& op = origVerts[i].position;
					const Vec3& on = origVerts[i].normal;
					for (size_t j : bucket)
					{
						Vec3 dp = origVerts[j].position - op;
						if (Dot(dp, dp) > 1.0e-7f) continue;
						if (Dot(origVerts[j].normal, on) < 0.90f) continue;
						sum = sum + accum[j];
					}
					float len = Length(sum);
					lod.vertices[i].normal = len > 1.0e-12f ? (sum * (1.0f / len)) : origVerts[i].normal;
				}
			}

			// Finds the natural waist of the unmorphed bind-pose body: the narrowest horizontal torso slice between the pelvis and the shoulders.
			// Arm-subtree vertices (the arm chains are shoulder to wrist) are left out by their bone weights, so hanging arms and hands do not widen a slice.
			// The slice width is its extent along the doll's left axis, and the torso axis is the centre of that slice's horizontal bounds.
			static bool FindNaturalWaist(const LOD& lod, const std::vector<Vertex>& verts, const std::vector<uint8>& armMask, size_t nBones,
				cr_vec3 fwdAxis, cr_vec3 leftAxis, float zLow, float zHigh, float& waistHeight, Vec3& torsoAxis)
			{
				size_t nVerts = verts.size();
				if (nVerts == 0 || lod.sections.empty() || zHigh - zLow < 0.02f) return false;

				std::vector<uint8> isArm(nVerts, 0);
				for (size_t vi = 0; vi < nVerts; vi++)
				{
					float totalW = 0.0f;
					float armW = 0.0f;
					for (int k = 0; k < Vertex::MAX_INFLUENCES; k++)
					{
						int32 w = verts[vi].influences[k].weight;
						if (w <= 0) continue;
						int32 bi = verts[vi].influences[k].boneId;
						totalW += (float)w;
						if (bi >= 0 && (size_t)bi < nBones && armMask[(size_t)bi]) armW += (float)w;
					}
					isArm[vi] = (totalW > 0.0f && armW > 0.5f * totalW) ? 1 : 0;
				}

				const float step = 0.002f;
				int32 nSlices = (int32)floorf((zHigh - zLow) / step) + 1;
				float bestWidth = 0.0f;
				bool found = false;
				std::vector<Vec3> slicePoints;

				for (int32 si = 0; si < nSlices; si++)
				{
					float h = zLow + step * (float)si;
					slicePoints.clear();
					for (const auto& sec : lod.sections)
					{
						for (const auto& tri : sec.triangles)
						{
							if (tri.A < 0 || tri.B < 0 || tri.C < 0 ||
								(size_t)tri.A >= nVerts || (size_t)tri.B >= nVerts || (size_t)tri.C >= nVerts) continue;
							if (isArm[(size_t)tri.A] || isArm[(size_t)tri.B] || isArm[(size_t)tri.C]) continue;
							const Vec3* p[3] = { &verts[(size_t)tri.A].position, &verts[(size_t)tri.B].position, &verts[(size_t)tri.C].position };
							for (int e = 0; e < 3; e++)
							{
								const Vec3& a = *p[e];
								const Vec3& b = *p[(e + 1) % 3];
								float da = a.z - h;
								float db = b.z - h;
								if (da == 0.0f)
								{
									slicePoints.push_back(a);
								}
								else if ((da < 0.0f && db > 0.0f) || (da > 0.0f && db < 0.0f))
								{
									slicePoints.push_back(a + (b - a) * (da / (da - db)));
								}
							}
						}
					}
					if (slicePoints.size() < 3) continue;

					float latMin = 0.0f, latMax = 0.0f, fwdMin = 0.0f, fwdMax = 0.0f;
					for (size_t i = 0; i < slicePoints.size(); i++)
					{
						float lat = Dot(slicePoints[i], leftAxis);
						float fwd = Dot(slicePoints[i], fwdAxis);
						if (i == 0)
						{
							latMin = latMax = lat;
							fwdMin = fwdMax = fwd;
						}
						else
						{
							latMin = min(latMin, lat);
							latMax = max(latMax, lat);
							fwdMin = min(fwdMin, fwd);
							fwdMax = max(fwdMax, fwd);
						}
					}

					float width = latMax - latMin;
					if (width <= 1.0e-4f) continue;
					if (!found || width < bestWidth)
					{
						found = true;
						bestWidth = width;
						waistHeight = h;
						torsoAxis = leftAxis * (0.5f * (latMin + latMax)) + fwdAxis * (0.5f * (fwdMin + fwdMax));
						torsoAxis.z = 0.0f;
					}
				}
				return found;
			}

			void ApplyMorph(const DollMorphLandmarks& landmarks, const DollMorphSettings& morph) override
			{
				if (!hasMorphSnapshot)
				{
					morphSnapshot.resize(subModels.size());
					for (size_t s = 0; s < subModels.size(); s++)
					{
						morphSnapshot[s].bones = subModels[s].bones;
						morphSnapshot[s].lodVertices.resize(subModels[s].lods.size());
						for (size_t l = 0; l < subModels[s].lods.size(); l++)
						{
							morphSnapshot[s].lodVertices[l] = subModels[s].lods[l].vertices;
						}
					}
					hasMorphSnapshot = true;
				}

				// Always start from the unmorphed bind-pose snapshot (zero cumulative drift)
				for (size_t s = 0; s < subModels.size(); s++)
				{
					subModels[s].bones = morphSnapshot[s].bones;
					for (size_t l = 0; l < subModels[s].lods.size(); l++)
					{
						subModels[s].lods[l].vertices = morphSnapshot[s].lodVertices[l];
					}
				}

				float nipFrac = clamp((float)morph.waistNipPercent * 0.01f, 0.0f, 0.30f);
				float nipAbove = clamp(morph.waistNipAbove, 0.02f, 0.30f);
				float nipBelow = clamp(morph.waistNipBelow, 0.02f, 0.30f);
				float uFrac = clamp(morph.upperLegLengthen, 0.0f, 0.50f);
				float lFrac = clamp(morph.lowerLegLengthen, 0.0f, 0.50f);
				float bulk = clamp(morph.bulk, 0.75f, 2.0f);
				float torsoLength = clamp(morph.torsoLength, 0.75f, 1.25f);
				float armSize = clamp(morph.armSize, 0.75f, 3.0f);
				bool doBulk = fabsf(bulk - 1.0f) > 1.0e-5f;
				bool doTorso = fabsf(torsoLength - 1.0f) > 1.0e-5f;
				bool doArmSize = fabsf(armSize - 1.0f) > 1.0e-5f;
				float headSize = clamp(morph.headSize, 1.0f, 1.2f);
				float legSize = clamp(morph.legSize, 0.8f, 1.5f);
				bool doHeadSize = fabsf(headSize - 1.0f) > 1.0e-5f;
				bool doLegSize = fabsf(legSize - 1.0f) > 1.0e-5f;
				float tShape = clamp(morph.tShape, 0.0f, 0.25f);
				bool doTShape = tShape > 1.0e-5f;

				if (nipFrac <= 1.0e-5f && uFrac <= 1.0e-5f && lFrac <= 1.0e-5f && !doBulk && !doTorso && !doArmSize && !doHeadSize && !doLegSize && !doTShape)
				{
					return;
				}

				// Locate the body submodel
				size_t bodySubIdx = 0;
				bool foundBody = false;
				if (landmarks.bodySubModel && *landmarks.bodySubModel)
				{
					for (size_t s = 0; s < subModels.size(); s++)
					{
						if (Eq(subModels[s].Name(), landmarks.bodySubModel))
						{
							bodySubIdx = s;
							foundBody = true;
							break;
						}
					}
				}
				if (!foundBody && subModels.empty()) return;

				const SubModel& bodySm = subModels[bodySubIdx];
				const auto& bodyOrigBones = morphSnapshot[bodySubIdx].bones;
				size_t nBodyBones = bodyOrigBones.size();
				std::vector<Matrix4x4> bodyOrigWorld(nBodyBones, Matrix4x4::Identity());
				std::vector<Vec3> bodyOrigOrigin(nBodyBones, Vec3{ 0, 0, 0 });
				for (size_t i = 0; i < nBodyBones; i++)
				{
					int32 p = bodyOrigBones[i].parentBoneId;
					Matrix4x4 local = MatrixFromTransform(bodyOrigBones[i].transform);
					bodyOrigWorld[i] = (p >= 0 && (size_t)p < i) ? (bodyOrigWorld[(size_t)p] * local) : local;
					bodyOrigOrigin[i] = bodyOrigWorld[i].GetPosition();
				}

				Vec3 upAxis{ 0, 0, 1 };
				Vec3 fwdAxis = NormalizeOrFallback(Vec3{ landmarks.modelForward.x, landmarks.modelForward.y, 0.0f }, Vec3{ 1, 0, 0 });
				Vec3 leftAxis = Cross(upAxis, fwdAxis);

				std::vector<int32> legChain[2];
				ParseBoneChain(bodySm, landmarks.leftLeg, legChain[0]);
				ParseBoneChain(bodySm, landmarks.rightLeg, legChain[1]);

				std::vector<int32> armChain[2];
				ParseBoneChain(bodySm, landmarks.leftArm, armChain[0]);
				ParseBoneChain(bodySm, landmarks.rightArm, armChain[1]);

				std::vector<uint8> bodyArmMask(nBodyBones, 0);
				for (int side = 0; side < 2; side++)
				{
					if (!armChain[side].empty()) MarkSubtree(bodyOrigBones, armChain[side][0], bodyArmMask);
				}

				std::vector<uint8> bodyLegMask[2];
				bool hasLeg[2] = { false, false };
				Vec3 hipPos[2] = { Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 } };
				Vec3 kneePos[2] = { Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 } };
				Vec3 anklePos[2] = { Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 } };
				Vec3 dirUpper[2] = { Vec3{ 0, 0, -1 }, Vec3{ 0, 0, -1 } };
				Vec3 dirLower[2] = { Vec3{ 0, 0, -1 }, Vec3{ 0, 0, -1 } };
				float lenUpper[2] = { 0.4f, 0.4f };
				float lenLower[2] = { 0.4f, 0.4f };
				Vec3 dUpper[2] = { Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 } };
				Vec3 dLower[2] = { Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 } };
				float liftZSum = 0.0f;
				int32 validLegs = 0;

				for (int side = 0; side < 2; side++)
				{
					bodyLegMask[side].assign(nBodyBones, 0);
					if (legChain[side].size() >= 3)
					{
						int32 hb = legChain[side][0];
						int32 kb = legChain[side][1];
						int32 ab = legChain[side][2];
						MarkSubtree(bodyOrigBones, hb, bodyLegMask[side]);
						hipPos[side] = bodyOrigOrigin[(size_t)hb];
						kneePos[side] = bodyOrigOrigin[(size_t)kb];
						anklePos[side] = bodyOrigOrigin[(size_t)ab];
						Vec3 vu = kneePos[side] - hipPos[side];
						Vec3 vl = anklePos[side] - kneePos[side];
						float lu = Length(vu);
						float ll = Length(vl);
						if (lu > 0.05f && ll > 0.05f)
						{
							lenUpper[side] = lu;
							lenLower[side] = ll;
							dirUpper[side] = vu * (1.0f / lu);
							dirLower[side] = vl * (1.0f / ll);
							dUpper[side] = vu * uFrac;
							dLower[side] = vl * lFrac;
							liftZSum += -(dUpper[side].z + dLower[side].z);
							validLegs++;
							hasLeg[side] = true;
						}
					}
				}

				float liftZ = validLegs > 0 ? max(0.0f, liftZSum / (float)validLegs) : 0.0f;
				bool doLegs = (uFrac > 1.0e-5f || lFrac > 1.0e-5f) && validLegs > 0;

				int32 bodyPelvisBone = (landmarks.pelvisBone && *landmarks.pelvisBone) ? bodySm.GetBoneIndex(landmarks.pelvisBone) : -1;
				// Fallback when no waist can be measured: the pelvis, or the origin, with the nip 0.10 m above the pelvis
				Vec3 torsoAxis = bodyPelvisBone >= 0 ? bodyOrigOrigin[(size_t)bodyPelvisBone] : Vec3{ 0, 0, 0 };
				float waistH = bodyPelvisBone >= 0 ? bodyOrigOrigin[(size_t)bodyPelvisBone].z + 0.10f : 1.0f;
				if (landmarks.hasTorsoMeasurement)
				{
					torsoAxis = landmarks.torsoAxis;
					waistH = landmarks.waistHeight;
				}
				else if (nipFrac > 1.0e-5f && bodyPelvisBone >= 0 && !bodySm.lods.empty() && !morphSnapshot[bodySubIdx].lodVertices.empty())
				{
					// Natural waist from the unmorphed snapshot: narrowest torso slice between the pelvis and the shoulders (first bones of the arm chains)
					float shoulderZ = 0.0f;
					int32 shoulderCount = 0;
					for (int side = 0; side < 2; side++)
					{
						if (!armChain[side].empty())
						{
							shoulderZ += bodyOrigOrigin[(size_t)armChain[side][0]].z;
							shoulderCount++;
						}
					}
					if (shoulderCount > 0)
					{
						float foundWaist = 0.0f;
						Vec3 foundAxis{ 0, 0, 0 };
						if (FindNaturalWaist(bodySm.lods[0], morphSnapshot[bodySubIdx].lodVertices[0], bodyArmMask, nBodyBones,
							fwdAxis, leftAxis, bodyOrigOrigin[(size_t)bodyPelvisBone].z, shoulderZ / (float)shoulderCount, foundWaist, foundAxis))
						{
							waistH = foundWaist;
							torsoAxis = foundAxis;
						}
					}
				}

				// The pelvis height is the base of the torso: torso length keeps everything at or below it, the legs and the feet, where it is
				float pelvisZ = bodyPelvisBone >= 0 ? bodyOrigOrigin[(size_t)bodyPelvisBone].z : 0.0f;
				if (bodyPelvisBone < 0 && (hasLeg[0] || hasLeg[1]))
				{
					pelvisZ = hasLeg[0] && hasLeg[1] ? 0.5f * (hipPos[0].z + hipPos[1].z) : (hasLeg[0] ? hipPos[0].z : hipPos[1].z);
				}

				float shoulderZSum = 0.0f;
				int32 shoulderCount = 0;
				bool hasArm[2] = { false, false };
				Vec3 shoulderPos[2] = { Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 } };
				Vec3 elbowPos[2] = { Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 } };
				Vec3 wristPos[2] = { Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 } };
				Vec3 dirArmUpper[2] = { Vec3{ 0, 0, -1 }, Vec3{ 0, 0, -1 } };
				Vec3 dirArmLower[2] = { Vec3{ 0, 0, -1 }, Vec3{ 0, 0, -1 } };
				float lenArmUpper[2] = { 0.25f, 0.25f };
				float lenArmLower[2] = { 0.25f, 0.25f };
				for (int side = 0; side < 2; side++)
				{
					if (armChain[side].empty()) continue;
					shoulderZSum += bodyOrigOrigin[(size_t)armChain[side][0]].z;
					shoulderCount++;
					if (armChain[side].size() >= 3)
					{
						Vec3 sp = bodyOrigOrigin[(size_t)armChain[side][0]];
						Vec3 ep = bodyOrigOrigin[(size_t)armChain[side][1]];
						Vec3 wp = bodyOrigOrigin[(size_t)armChain[side][2]];
						float lu = Length(ep - sp);
						float ll = Length(wp - ep);
						if (lu > 0.05f && ll > 0.05f)
						{
							hasArm[side] = true;
							shoulderPos[side] = sp;
							elbowPos[side] = ep;
							wristPos[side] = wp;
							lenArmUpper[side] = lu;
							lenArmLower[side] = ll;
							dirArmUpper[side] = (ep - sp) * (1.0f / lu);
							dirArmLower[side] = (wp - ep) * (1.0f / ll);
						}
					}
				}
				float shoulderZ = shoulderCount > 0 ? shoulderZSum / (float)shoulderCount : pelvisZ + 0.45f;

				// The head chain: its first bone is the base of the neck and its last is the head. Without one, the head is the highest bone of the
				// body that is not in an arm or a leg, and the base of the neck is its highest ancestor whose parent is no higher than the shoulders
				std::vector<int32> headChain;
				ParseBoneChain(bodySm, landmarks.headChain, headChain);
				int32 headBone = -1;
				int32 neckBaseBone = -1;
				if (headChain.size() >= 2)
				{
					neckBaseBone = headChain.front();
					headBone = headChain.back();
				}
				else if (nBodyBones > 0)
				{
					float bestZ = -1.0e9f;
					for (size_t i = 0; i < nBodyBones; i++)
					{
						if (bodyArmMask[i] || bodyLegMask[0][i] || bodyLegMask[1][i]) continue;
						if (bodyOrigOrigin[i].z > bestZ)
						{
							bestZ = bodyOrigOrigin[i].z;
							headBone = (int32)i;
						}
					}
					if (headBone >= 0)
					{
						neckBaseBone = headBone;
						for (int32 guard = 0; guard < 64; guard++)
						{
							int32 parent = bodyOrigBones[(size_t)neckBaseBone].parentBoneId;
							if (parent < 0 || (size_t)parent >= nBodyBones || parent == neckBaseBone) break;
							if (bodyOrigOrigin[(size_t)parent].z <= shoulderZ) break;
							neckBaseBone = parent;
						}
					}
				}
				bool hasHead = headBone >= 0 && neckBaseBone >= 0;
				float neckBaseZ = hasHead ? bodyOrigOrigin[(size_t)neckBaseBone].z : 0.0f;
				float headZ = hasHead ? bodyOrigOrigin[(size_t)headBone].z : 0.0f;

				std::vector<uint8> bodyHeadMask(nBodyBones, 0);
				std::vector<uint8> bodyNeckMask(nBodyBones, 0);
				if (hasHead)
				{
					MarkSubtree(bodyOrigBones, headBone, bodyHeadMask);
					MarkSubtree(bodyOrigBones, neckBaseBone, bodyNeckMask);
					for (size_t i = 0; i < nBodyBones; i++)
					{
						if (bodyHeadMask[i]) bodyNeckMask[i] = 0;
					}
				}

				auto evalLegStretch = [&](cr_vec3 origP, int side) -> Vec3
				{
					if (!hasLeg[side]) return Vec3{ 0, 0, 0 };
					float tu = clamp(Dot(origP - hipPos[side], dirUpper[side]) / lenUpper[side], 0.0f, 1.0f);
					float tl = clamp(Dot(origP - kneePos[side], dirLower[side]) / lenLower[side], 0.0f, 1.0f);
					return dUpper[side] * tu + dLower[side] * tl;
				};

				// Bulk across the neck: the full factor at the base of the neck, 1 (unscaled) at the head bone and above
				auto neckBulk = [&](float z) -> float
				{
					if (!hasHead || headZ - neckBaseZ < 1.0e-4f) return bulk;
					float t = SmoothStep01((z - neckBaseZ) / (headZ - neckBaseZ));
					return bulk + (1.0f - bulk) * t;
				};

				// How far torso length raises a point of the torso at height z: nothing at or below the pelvis, growing linearly above it
				auto torsoRise = [&](float z) -> float
				{
					return max(0.0f, z - pelvisZ) * (torsoLength - 1.0f);
				};

				// The head is not stretched: it rises rigidly by the rise of the head bone, or of the base of the neck if there is no head bone
				float headRise = hasHead ? torsoRise(headZ) : torsoRise(neckBaseZ);

				// Torso length of one arm, along its bones: the shoulder rises with the torso, the upper arm and the forearm lengthen by the factor,
				// and the hand moves rigidly with the wrist. upperShare, foreShare and handShare are the shares of the arm weight on each part
				auto armTorsoDelta = [&](cr_vec3 origP, int side, float upperShare, float foreShare, float handShare) -> Vec3
				{
					if (!hasArm[side]) return Vec3{ 0, 0, torsoRise(shoulderZ) };
					float shareSum = upperShare + foreShare + handShare;
					if (shareSum > 1.0e-5f)
					{
						upperShare /= shareSum;
						foreShare /= shareSum;
						handShare /= shareSum;
					}
					else
					{
						// No part weights: the part follows from the position along the arm
						float alongUpper = Dot(origP - shoulderPos[side], dirArmUpper[side]);
						float alongLower = Dot(origP - elbowPos[side], dirArmLower[side]);
						upperShare = alongUpper < lenArmUpper[side] ? 1.0f : 0.0f;
						foreShare = (upperShare == 0.0f && alongLower < lenArmLower[side]) ? 1.0f : 0.0f;
						handShare = (upperShare == 0.0f && foreShare == 0.0f) ? 1.0f : 0.0f;
					}
					float tu = clamp(Dot(origP - shoulderPos[side], dirArmUpper[side]) / lenArmUpper[side], 0.0f, 1.0f);
					float tl = clamp(Dot(origP - elbowPos[side], dirArmLower[side]) / lenArmLower[side], 0.0f, 1.0f);
					Vec3 stretchUpper = dirArmUpper[side] * ((torsoLength - 1.0f) * lenArmUpper[side]);
					Vec3 stretchLower = dirArmLower[side] * ((torsoLength - 1.0f) * lenArmLower[side]);
					Vec3 delta = stretchUpper * tu * upperShare + (stretchUpper + stretchLower * tl) * foreShare + (stretchUpper + stretchLower) * handShare;
					delta.z += torsoRise(shoulderPos[side].z);
					return delta;
				};

				// Shoulder vertical band for arm size: lower shoulder line to upper shoulder line, derived model-agnostically from the skeleton.
				// Upper shoulder height is the base of the neck (where the trapezius meets the neck); lower shoulder height is the first ancestor
				// of the arm root bone that lies strictly below the shoulder joint (the upper-chest spine bone at the armpit line).
				float shoulderUpperZ = (hasHead && neckBaseZ > shoulderZ + 0.02f)
					? neckBaseZ
					: shoulderZ + max(0.05f, 0.16f * max(0.25f, shoulderZ - pelvisZ));
				float shoulderLowerZSum = 0.0f;
				int32 shoulderLowerCount = 0;
				for (int side = 0; side < 2; side++)
				{
					if (armChain[side].empty()) continue;
					int32 b = armChain[side][0];
					for (int32 guard = 0; guard < 16; guard++)
					{
						int32 parent = bodyOrigBones[(size_t)b].parentBoneId;
						if (parent < 0 || (size_t)parent >= nBodyBones || parent == b) break;
						b = parent;
						if (bodyOrigOrigin[(size_t)b].z < shoulderZ - 0.01f)
						{
							shoulderLowerZSum += bodyOrigOrigin[(size_t)b].z;
							shoulderLowerCount++;
							break;
						}
					}
				}
				float upperHalfSpan = max(0.03f, shoulderUpperZ - shoulderZ);
				float lowerHalfSpan = shoulderLowerCount > 0
					? clamp(shoulderZ - (shoulderLowerZSum / (float)shoulderLowerCount), 0.03f, 0.15f)
					: upperHalfSpan;
				float shoulderLowerZ = shoulderZ - lowerHalfSpan;
				float shoulderSpan = max(0.02f, shoulderUpperZ - shoulderLowerZ);

				// Vertical rise from scaling the lower-to-upper shoulder band by armSize upwards: 0 at/below lower shoulders,
				// C1 SmoothStep blend across [shoulderLowerZ, shoulderUpperZ], and rigid +shoulderSpan*(armSize - 1) above upper shoulders (neck and head)
				auto shoulderBandRise = [&](float z) -> float
				{
					if (z <= shoulderLowerZ) return 0.0f;
					float t = SmoothStep01((z - shoulderLowerZ) / shoulderSpan);
					return shoulderSpan * (armSize - 1.0f) * t;
				};

				// Arm width scaling perpendicular to the upper arm, forearm and wrist axes (zero change along the arm bones, so arm length is preserved).
				// Hands match the forearm width at the wrist and taper gently across the palm/fingers so the wrist stays joined without distorting the hand.
				auto armWidthDelta = [&](cr_vec3 origP, int side, float upperShare, float foreShare, float handShare) -> Vec3
				{
					if (!hasArm[side]) return Vec3{ 0, 0, 0 };
					float shareSum = upperShare + foreShare + handShare;
					if (shareSum > 1.0e-5f)
					{
						upperShare /= shareSum;
						foreShare /= shareSum;
						handShare /= shareSum;
					}
					else
					{
						float alongUpper = Dot(origP - shoulderPos[side], dirArmUpper[side]);
						float alongLower = Dot(origP - elbowPos[side], dirArmLower[side]);
						upperShare = alongUpper < lenArmUpper[side] ? 1.0f : 0.0f;
						foreShare = (upperShare == 0.0f && alongLower < lenArmLower[side]) ? 1.0f : 0.0f;
						handShare = (upperShare == 0.0f && foreShare == 0.0f) ? 1.0f : 0.0f;
					}
					Vec3 vU = origP - shoulderPos[side];
					Vec3 perpU = vU - dirArmUpper[side] * Dot(vU, dirArmUpper[side]);
					Vec3 vL = origP - elbowPos[side];
					Vec3 perpL = vL - dirArmLower[side] * Dot(vL, dirArmLower[side]);
					Vec3 vH = origP - wristPos[side];
					float alongH = Dot(vH, dirArmLower[side]);
					Vec3 perpH = vH - dirArmLower[side] * alongH;
					float handT = SmoothStep01(alongH / 0.10f);
					float handFactor = (armSize - 1.0f) * (1.0f - 0.5f * handT);
					return perpU * ((armSize - 1.0f) * upperShare)
						+ perpL * ((armSize - 1.0f) * foreShare)
						+ perpH * (handFactor * handShare);
				};

				// The position that the other morphs give a body point at rest position q, for points that are not stretched along a leg or an arm
				auto bodyShift = [&](cr_vec3 q) -> Vec3
				{
					Vec3 m = q;
					if (doLegs) m.z += liftZ;
					if (doArmSize) m.z += shoulderBandRise(q.z);
					if (doBulk)
					{
						float f = hasHead ? (q.z >= neckBaseZ ? neckBulk(q.z) : bulk) : bulk;
						m.x = torsoAxis.x + (m.x - torsoAxis.x) * f;
						m.y = torsoAxis.y + (m.y - torsoAxis.y) * f;
					}
					if (doTorso) m.z += torsoRise(q.z);
					return m;
				};

				// Head size: uniform scale about the (moved) base of the neck, from 1 at the shoulder height (the neck/torso join) to headSize at the base of the neck and above
				Vec3 neckPivot = hasHead ? bodyShift(bodyOrigOrigin[(size_t)neckBaseBone]) : Vec3{ 0, 0, 0 };
				float headJoinZ = shoulderZ;
				if (hasHead && neckBaseZ < headJoinZ + 0.02f) headJoinZ = neckBaseZ - 0.06f;
				auto headSizePoint = [&](cr_vec3 q, cr_vec3 m) -> Vec3
				{
					if (!hasHead) return m;
					float b = q.z >= neckBaseZ ? 1.0f : SmoothStep01((q.z - headJoinZ) / (neckBaseZ - headJoinZ));
					if (b <= 0.0f) return m;
					float f = 1.0f + (headSize - 1.0f) * b;
					return neckPivot + (m - neckPivot) * f;
				};

				// Leg size: radial scale about each leg's axis (hip, knee, ankle, moved by the other morphs), full from the hip down to the lower calf,
				// faded to 1 over 0.12 m above the hip into the pelvis, and tapered to 1 at the ankle so the foot keeps its size
				Vec3 legHip[2], legKnee[2], legAnkle[2];
				float legSideSign[2] = { 1.0f, -1.0f };
				for (int side = 0; side < 2; side++)
				{
					legHip[side] = hipPos[side];
					legKnee[side] = kneePos[side];
					legAnkle[side] = anklePos[side];
					if (!hasLeg[side]) continue;
					legHip[side] = hipPos[side] + Vec3{ 0, 0, liftZ };
					legKnee[side] = kneePos[side] + dUpper[side] + Vec3{ 0, 0, liftZ };
					legAnkle[side] = anklePos[side] + dUpper[side] + dLower[side] + Vec3{ 0, 0, liftZ };
					if (doBulk)
					{
						Vec3* joints[3] = { &legHip[side], &legKnee[side], &legAnkle[side] };
						for (int j = 0; j < 3; j++)
						{
							joints[j]->x = torsoAxis.x + (joints[j]->x - torsoAxis.x) * bulk;
							joints[j]->y = torsoAxis.y + (joints[j]->y - torsoAxis.y) * bulk;
						}
					}
					legSideSign[side] = Dot(legHip[side] - torsoAxis, leftAxis) >= 0.0f ? 1.0f : -1.0f;
				}

				auto legSizeDelta = [&](cr_vec3 q, cr_vec3 m, int side, float share) -> Vec3
				{
					if (!hasLeg[side] || share <= 1.0e-4f) return Vec3{ 0, 0, 0 };
					float hipZ0 = hipPos[side].z;
					float ankleZ0 = anklePos[side].z;
					float kneeZ0 = kneePos[side].z;
					float blend = 1.0f;
					if (q.z > hipZ0) blend = 1.0f - SmoothStep01((q.z - hipZ0) / 0.12f);
					float taperTop = ankleZ0 + 0.35f * max(0.05f, kneeZ0 - ankleZ0);
					if (q.z < taperTop) blend *= SmoothStep01((q.z - ankleZ0) / max(0.01f, taperTop - ankleZ0));
					blend *= share;
					if (blend <= 1.0e-4f) return Vec3{ 0, 0, 0 };

					// Closest point on the hip-knee-ankle polyline, with the thigh direction continued above the hip
					Vec3 c = legHip[side];
					Vec3 dir = dirUpper[side];
					float tu = Dot(m - legHip[side], dirUpper[side]);
					float tl = Dot(m - legKnee[side], dirLower[side]);
					if (tl > 0.0f)
					{
						c = legKnee[side] + dirLower[side] * min(tl, lenLower[side]);
						dir = dirLower[side];
					}
					else if (tu > 0.0f)
					{
						c = legHip[side] + dirUpper[side] * min(tu, lenUpper[side]);
					}
					else
					{
						c = legHip[side] + dirUpper[side] * tu;
					}
					Vec3 v = m - c;
					Vec3 radial = v - dir * Dot(v, dir);
					float k = 1.0f + (legSize - 1.0f) * blend;
					Vec3 scaled = radial * k;

					// Inner thigh limit: the inward growth stops 4 mm short of the midline. The growth it loses is dropped, not moved to the front and back:
					// moving it there pushed the buttock and the groin backwards and forwards past the thigh below, which folded the skin under the buttock and at the groin
					if (legSize > 1.0f)
					{
						Vec3 inward = leftAxis * (-legSideSign[side]);
						inward = inward - dir * Dot(inward, dir);
						float il = Length(inward);
						if (il > 1.0e-3f)
						{
							inward = inward * (1.0f / il);
							float inComp = Dot(radial, inward);
							float axisToMid = legSideSign[side] * Dot(c - torsoAxis, leftAxis);
							if (inComp > 0.0f && axisToMid > 0.0f)
							{
								float limit = max(inComp, (axisToMid - 0.004f) / il);
								float newIn = Dot(scaled, inward);
								if (newIn > limit)
								{
									scaled = scaled - inward * (newIn - limit);
								}
							}
						}
					}
					return scaled - radial;
				};

				// T shape: sideways widening about the torso axis, none at and below the waist, rising smoothly to tShape at the shoulders,
				// and fading out again from the shoulders to the base of the neck, so the neck and head keep their width and the waist and everything below stay where they are.
				// The arms are not widened: each arm moves sideways by as much as its shoulder does, so it stays joined to the shoulder and keeps its shape
				float tNeckZ = (hasHead && neckBaseZ > shoulderZ + 0.02f) ? neckBaseZ : shoulderZ + 0.12f;
				float tShoulderSpan = max(0.05f, shoulderZ - waistH);
				auto tShapeWeight = [&](float z) -> float
				{
					if (z <= waistH) return 0.0f;
					if (z < shoulderZ) return SmoothStep01((z - waistH) / tShoulderSpan);
					return 1.0f - SmoothStep01((z - shoulderZ) / (tNeckZ - shoulderZ));
				};

				// Sideways shift of each shoulder, measured on the shoulder as the other morphs leave it
				Vec3 tArmShift[2] = { Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 } };
				for (int side = 0; side < 2; side++)
				{
					if (!hasArm[side]) continue;
					Vec3 movedShoulder = bodyShift(shoulderPos[side]);
					float lat = Dot(movedShoulder - torsoAxis, leftAxis);
					tArmShift[side] = leftAxis * (lat * tShape * tShapeWeight(shoulderPos[side].z));
				}

				// armShare is the vertex's weight on either arm, from 0 on the torso to 1 on an arm
				auto tShapeDelta = [&](cr_vec3 q, cr_vec3 m, float armShareL, float armShareR) -> Vec3
				{
					float armShare = clamp(armShareL + armShareR, 0.0f, 1.0f);
					float lat = Dot(m - torsoAxis, leftAxis);
					Vec3 torsoDelta = leftAxis * (lat * tShape * tShapeWeight(q.z) * (1.0f - armShare));
					return torsoDelta + tArmShift[0] * armShareL + tArmShift[1] * armShareR;
				};

				// 1. Morph vertices of every submodel
				for (size_t s = 0; s < subModels.size(); s++)
				{
					SubModel& sm = subModels[s];
					bool isBody = (s == bodySubIdx);
					const auto& smBones = morphSnapshot[s].bones;
					size_t nSmBones = smBones.size();

					// Bone names are the same in every sub model, but their indices are not, so the regions are found again for this sub model
					std::vector<uint8> armMask[2], armUpperMask[2], armForeMask[2], armHandMask[2], legMask[2], headMask, neckMask;
					for (int side = 0; side < 2; side++)
					{
						armMask[side].assign(nSmBones, 0);
						armUpperMask[side].assign(nSmBones, 0);
						armForeMask[side].assign(nSmBones, 0);
						armHandMask[side].assign(nSmBones, 0);
						legMask[side].assign(nSmBones, 0);
						std::vector<int32> chain;
						ParseBoneChain(sm, side == 0 ? landmarks.leftArm : landmarks.rightArm, chain);
						if (!chain.empty())
						{
							MarkSubtree(smBones, chain[0], armMask[side]);
							armUpperMask[side] = armMask[side];
							if (chain.size() >= 2)
							{
								MarkSubtree(smBones, chain[1], armForeMask[side]);
								for (size_t i = 0; i < nSmBones; i++) if (armForeMask[side][i]) armUpperMask[side][i] = 0;
							}
							if (chain.size() >= 3)
							{
								MarkSubtree(smBones, chain[2], armHandMask[side]);
								for (size_t i = 0; i < nSmBones; i++) if (armHandMask[side][i]) armForeMask[side][i] = 0;
							}
						}
						chain.clear();
						ParseBoneChain(sm, side == 0 ? landmarks.leftLeg : landmarks.rightLeg, chain);
						if (!chain.empty()) MarkSubtree(smBones, chain[0], legMask[side]);
					}
					headMask.assign(nSmBones, 0);
					neckMask.assign(nSmBones, 0);
					if (hasHead)
					{
						int32 smHead = sm.GetBoneIndex(bodyOrigBones[(size_t)headBone].boneName);
						int32 smNeck = sm.GetBoneIndex(bodyOrigBones[(size_t)neckBaseBone].boneName);
						if (smHead >= 0) MarkSubtree(smBones, smHead, headMask);
						if (smNeck >= 0)
						{
							MarkSubtree(smBones, smNeck, neckMask);
							for (size_t i = 0; i < nSmBones; i++) if (headMask[i]) neckMask[i] = 0;
						}
					}

					for (size_t l = 0; l < sm.lods.size(); l++)
					{
						LOD& lod = sm.lods[l];
						const auto& origVerts = morphSnapshot[s].lodVertices[l];
						bool changed = false;
						for (size_t vi = 0; vi < lod.vertices.size(); vi++)
						{
							const Vec3& origP = origVerts[vi].position;
							Vec3 p = origP;

							float totalW = 0.0f;
							float armW = 0.0f;
							float armSideW[2] = { 0.0f, 0.0f };
							float armUpperW[2] = { 0.0f, 0.0f };
							float armForeW[2] = { 0.0f, 0.0f };
							float armHandW[2] = { 0.0f, 0.0f };
							float legW[2] = { 0.0f, 0.0f };
							float headW = 0.0f;
							float neckW = 0.0f;
							for (int k = 0; k < Vertex::MAX_INFLUENCES; k++)
							{
								int32 w = origVerts[vi].influences[k].weight;
								if (w <= 0) continue;
								int32 bi = origVerts[vi].influences[k].boneId;
								float fw = (float)w;
								totalW += fw;
								if (bi >= 0 && (size_t)bi < nSmBones)
								{
									size_t b = (size_t)bi;
									for (int side = 0; side < 2; side++)
									{
										if (armMask[side][b]) { armW += fw; armSideW[side] += fw; }
										if (armUpperMask[side][b]) armUpperW[side] += fw;
										if (armForeMask[side][b]) armForeW[side] += fw;
										if (armHandMask[side][b]) armHandW[side] += fw;
										if (legMask[side][b]) legW[side] += fw;
									}
									if (headMask[b]) headW += fw;
									if (neckMask[b]) neckW += fw;
								}
							}
							float invW = totalW > 0.0f ? 1.0f / totalW : 0.0f;
							float nonArmFrac = totalW > 0.0f ? clamp(1.0f - (armW / totalW), 0.0f, 1.0f) : 1.0f;
							float armFrac[2] = { armSideW[0] * invW, armSideW[1] * invW };
							float legFrac = (legW[0] + legW[1]) * invW;
							float headFrac = headW * invW;
							float neckFrac = neckW * invW;

							if (isBody)
							{
								// Waist nip: smooth C1 blend from 0 at [waistH - nipBelow, waistH + nipAbove] to nipFrac at waistH
								if (nipFrac > 1.0e-5f && nonArmFrac > 1.0e-4f)
								{
									float h = origP.z;
									float blend = 0.0f;
									if (h >= waistH && h < waistH + nipAbove)
									{
										blend = 1.0f - SmoothStep01((h - waistH) / nipAbove);
									}
									else if (h < waistH && h > waistH - nipBelow)
									{
										blend = 1.0f - SmoothStep01((waistH - h) / nipBelow);
									}
									if (blend > 0.0f)
									{
										Vec3 radial{ origP.x - torsoAxis.x, origP.y - torsoAxis.y, 0.0f };
										p = p - radial * (nipFrac * blend * nonArmFrac);
									}
								}

								// Leg lengthening + floor-preserving pelvis lift
								if (doLegs)
								{
									int side = (legW[0] > legW[1] + 1.0e-3f) ? 0
										: (legW[1] > legW[0] + 1.0e-3f) ? 1
										: (Dot(origP - torsoAxis, leftAxis) >= 0.0f ? 0 : 1);
									if (!hasLeg[side]) side = 1 - side;
									Vec3 legDelta = evalLegStretch(origP, side) * nonArmFrac;
									p = p + legDelta + Vec3{ 0.0f, 0.0f, liftZ };
									changed = true;
								}
								if (nipFrac > 1.0e-5f) changed = true;
							}
							else if (doLegs && liftZ > 1.0e-6f)
							{
								// The Face and the Hair ride up with the body when the legs lengthen
								p.z += liftZ;
							}

							// Arm size: widens the arms perpendicular to their bones (not length) and scales the lower-to-upper shoulder band vertically upward
							if (doArmSize)
							{
								float bodyFrac = clamp(1.0f - armFrac[0] - armFrac[1] - legFrac, 0.0f, 1.0f);
								float dz = shoulderBandRise(origP.z) * bodyFrac;
								Vec3 armDelta{ 0, 0, 0 };
								for (int side = 0; side < 2; side++)
								{
									if (armFrac[side] > 1.0e-5f)
									{
										Vec3 d = armWidthDelta(origP, side, armUpperW[side], armForeW[side], armHandW[side]);
										d.z += shoulderBandRise(hasArm[side] ? shoulderPos[side].z : shoulderZ);
										armDelta = armDelta + d * armFrac[side];
									}
								}
								p = p + armDelta;
								p.z += dz;
								changed = true;
							}

							// Bulk: girth in X and Y about the torso axis, full on the body, blended across the neck, none on the head
							if (doBulk)
							{
								float factor = bulk * (1.0f - headFrac - neckFrac) + neckBulk(origP.z) * neckFrac + 1.0f * headFrac;
								if (!hasHead && origP.z > shoulderZ)
								{
									// No head could be found: fade the bulk out above the shoulders instead
									factor = bulk + (1.0f - bulk) * SmoothStep01((origP.z - shoulderZ) / 0.12f);
								}
								p.x = torsoAxis.x + (p.x - torsoAxis.x) * factor;
								p.y = torsoAxis.y + (p.y - torsoAxis.y) * factor;
								changed = true;
							}

							// Torso length: the torso above the pelvis lengthens vertically, the head rises rigidly, the arms lengthen along their bones,
							// and the legs keep their length, so with the feet planted the upper body rises (or drops, below 1)
							if (doTorso)
							{
								float bodyFrac = clamp(1.0f - armFrac[0] - armFrac[1] - legFrac, 0.0f, 1.0f);
								float rise = torsoRise(origP.z);
								if (hasHead && headFrac + neckFrac > 0.0f)
								{
									float headShare = headFrac / (headFrac + neckFrac);
									rise = rise * (1.0f - headShare) + headRise * headShare;
								}
								else if (!hasHead && origP.z > shoulderZ)
								{
									float headShare = SmoothStep01((origP.z - shoulderZ) / 0.12f);
									rise = rise * (1.0f - headShare) + torsoRise(shoulderZ + 0.12f) * headShare;
								}
								float dz = rise * bodyFrac;
								Vec3 armDelta{ 0, 0, 0 };
								for (int side = 0; side < 2; side++)
								{
									if (armFrac[side] > 1.0e-5f)
									{
										armDelta = armDelta + armTorsoDelta(origP, side, armUpperW[side], armForeW[side], armHandW[side]) * armFrac[side];
									}
								}
								p = p + armDelta;
								p.z += dz;
								changed = true;
							}

							// Leg size: radial scale of each leg about its own axis, blended into the pelvis and tapered to the ankle
							if (doLegSize)
							{
								float armShare = clamp(armFrac[0] + armFrac[1], 0.0f, 1.0f);
								float lat = Dot(origP - torsoAxis, leftAxis);
								for (int side = 0; side < 2; side++)
								{
									if (!hasLeg[side]) continue;
									float sideLat = lat * legSideSign[side];
									float own = legW[side] * invW;
									float other = legW[1 - side] * invW;
									// Share of this side: its own leg weights, and for skin weighted to neither leg (pelvis, buttock, groin) the side of the midline it lies on
									float rest = clamp(1.0f - own - other - armShare - headFrac - neckFrac, 0.0f, 1.0f);
									// Across the midline the pelvis, groin and buttock skin is shared equally by both legs, so the two legs together move it once.
									// Giving each leg all of it on its own side of the midline moved the groin forwards and the cleft backwards twice, which pinched a groove there
									float sideOfMid = SmoothStep01((sideLat + 0.02f) / 0.04f);
									float share = clamp(own + rest * sideOfMid, 0.0f, 1.0f);
									p = p + legSizeDelta(origP, p, side, share);
								}
								changed = true;
							}

							// Head size: uniform scale of the head and neck about the base of the neck
							if (doHeadSize)
							{
								p = headSizePoint(origP, p);
								changed = true;
							}

							// T shape: widens the torso sideways from the waist up to the shoulders, and moves the arms out with the shoulders
							if (doTShape)
							{
								p = p + tShapeDelta(origP, p, armFrac[0], armFrac[1]);
								changed = true;
							}

							lod.vertices[vi].position = p;
						}
						if (changed && (doBulk || doTorso || doArmSize || doLegSize || doHeadSize || doTShape || isBody))
						{
							RecomputeSmoothNormals(lod, origVerts);
						}
					}
				}

				// 2. Update bind-pose bone translations for leg lengthening (and pelvis floor lift), arm size, bulk and torso length, so the skeleton follows the skin;
				// the waist nip alone leaves all bones untouched
				if (doLegs || doBulk || doTorso || doArmSize || doLegSize || doHeadSize || doTShape)
				{
					for (size_t s = 0; s < subModels.size(); s++)
					{
						SubModel& sm = subModels[s];
						const auto& origBones = morphSnapshot[s].bones;
						size_t nb = origBones.size();
						if (nb == 0) continue;

						std::vector<Matrix4x4> origWorld(nb, Matrix4x4::Identity());
						std::vector<Vec3> origOrig(nb, Vec3{ 0, 0, 0 });
						for (size_t i = 0; i < nb; i++)
						{
							int32 p = origBones[i].parentBoneId;
							Matrix4x4 local = MatrixFromTransform(origBones[i].transform);
							origWorld[i] = (p >= 0 && (size_t)p < i) ? (origWorld[(size_t)p] * local) : local;
							origOrig[i] = origWorld[i].GetPosition();
						}

						int32 pelvisIdx = (landmarks.pelvisBone && *landmarks.pelvisBone) ? sm.GetBoneIndex(landmarks.pelvisBone) : -1;
						if (pelvisIdx < 0)
						{
							for (size_t i = 0; i < nb; i++)
							{
								if (origBones[i].parentBoneId == 0 && origOrig[i].z > 0.1f) { pelvisIdx = (int32)i; break; }
							}
						}

						std::vector<uint8> pelvisMask(nb, 0);
						if (pelvisIdx >= 0) MarkSubtree(origBones, pelvisIdx, pelvisMask);

						std::vector<int32> smLeg[2];
						ParseBoneChain(sm, landmarks.leftLeg, smLeg[0]);
						ParseBoneChain(sm, landmarks.rightLeg, smLeg[1]);

						std::vector<uint8> smHipMask[2], smKneeMask[2], smAnkleMask[2];
						std::vector<uint8> smArmMask[2], smArmForeMask[2], smArmHandMask[2];
						for (int side = 0; side < 2; side++)
						{
							smHipMask[side].assign(nb, 0);
							smKneeMask[side].assign(nb, 0);
							smAnkleMask[side].assign(nb, 0);
							if (smLeg[side].size() >= 3)
							{
								MarkSubtree(origBones, smLeg[side][0], smHipMask[side]);
								MarkSubtree(origBones, smLeg[side][1], smKneeMask[side]);
								MarkSubtree(origBones, smLeg[side][2], smAnkleMask[side]);
							}
							smArmMask[side].assign(nb, 0);
							smArmForeMask[side].assign(nb, 0);
							smArmHandMask[side].assign(nb, 0);
							std::vector<int32> chain;
							ParseBoneChain(sm, side == 0 ? landmarks.leftArm : landmarks.rightArm, chain);
							if (!chain.empty()) MarkSubtree(origBones, chain[0], smArmMask[side]);
							if (chain.size() >= 2) MarkSubtree(origBones, chain[1], smArmForeMask[side]);
							if (chain.size() >= 3) MarkSubtree(origBones, chain[2], smArmHandMask[side]);
						}

						std::vector<uint8> smHeadMask(nb, 0), smNeckMask(nb, 0);
						if (hasHead)
						{
							int32 smHead = sm.GetBoneIndex(bodyOrigBones[(size_t)headBone].boneName);
							int32 smNeck = sm.GetBoneIndex(bodyOrigBones[(size_t)neckBaseBone].boneName);
							if (smHead >= 0) MarkSubtree(origBones, smHead, smHeadMask);
							if (smNeck >= 0)
							{
								MarkSubtree(origBones, smNeck, smNeckMask);
								for (size_t i = 0; i < nb; i++) if (smHeadMask[i]) smNeckMask[i] = 0;
							}
						}

						std::vector<Matrix4x4> newWorld(nb, Matrix4x4::Identity());
						for (size_t i = 0; i < nb; i++)
						{
							Vec3 delta{ 0, 0, 0 };
							if (doLegs && pelvisMask[i])
							{
								delta = Vec3{ 0.0f, 0.0f, liftZ };
								for (int side = 0; side < 2; side++)
								{
									if (!hasLeg[side] || !smHipMask[side][i]) continue;
									if (smAnkleMask[side][i])
									{
										delta = dUpper[side] + dLower[side] + Vec3{ 0.0f, 0.0f, liftZ };
									}
									else if (smKneeMask[side][i])
									{
										float tl = clamp(Dot(origOrig[i] - kneePos[side], dirLower[side]) / lenLower[side], 0.0f, 1.0f);
										delta = dUpper[side] + dLower[side] * tl + Vec3{ 0.0f, 0.0f, liftZ };
									}
									else
									{
										float tu = clamp(Dot(origOrig[i] - hipPos[side], dirUpper[side]) / lenUpper[side], 0.0f, 1.0f);
										delta = dUpper[side] * tu + Vec3{ 0.0f, 0.0f, liftZ };
									}
									break;
								}
							}

							Vec3 moved = origOrig[i] + delta;
							bool isLeg = smHipMask[0][i] || smHipMask[1][i];
							int armSide = smArmMask[0][i] ? 0 : (smArmMask[1][i] ? 1 : -1);

							if (doArmSize)
							{
								if (armSide >= 0)
								{
									float upperShare = smArmForeMask[armSide][i] ? 0.0f : 1.0f;
									float foreShare = (smArmForeMask[armSide][i] && !smArmHandMask[armSide][i]) ? 1.0f : 0.0f;
									float handShare = smArmHandMask[armSide][i] ? 1.0f : 0.0f;
									Vec3 d = armWidthDelta(origOrig[i], armSide, upperShare, foreShare, handShare);
									d.z += shoulderBandRise(hasArm[armSide] ? shoulderPos[armSide].z : shoulderZ);
									moved = moved + d;
								}
								else if (!isLeg)
								{
									moved.z += shoulderBandRise(origOrig[i].z);
								}
							}

							if (doBulk)
							{
								float factor = bulk;
								if (smHeadMask[i]) factor = 1.0f;
								else if (smNeckMask[i]) factor = neckBulk(origOrig[i].z);
								else if (!hasHead && origOrig[i].z > shoulderZ) factor = bulk + (1.0f - bulk) * SmoothStep01((origOrig[i].z - shoulderZ) / 0.12f);
								moved.x = torsoAxis.x + (moved.x - torsoAxis.x) * factor;
								moved.y = torsoAxis.y + (moved.y - torsoAxis.y) * factor;
							}

							if (doTorso)
							{
								if (armSide >= 0)
								{
									float upperShare = smArmForeMask[armSide][i] ? 0.0f : 1.0f;
									float foreShare = (smArmForeMask[armSide][i] && !smArmHandMask[armSide][i]) ? 1.0f : 0.0f;
									float handShare = smArmHandMask[armSide][i] ? 1.0f : 0.0f;
									moved = moved + armTorsoDelta(origOrig[i], armSide, upperShare, foreShare, handShare);
								}
								else if (!isLeg)
								{
									if (smHeadMask[i]) moved.z += headRise;
									else if (!hasHead && origOrig[i].z > shoulderZ) moved.z += torsoRise(shoulderZ + 0.12f) * SmoothStep01((origOrig[i].z - shoulderZ) / 0.12f) + torsoRise(origOrig[i].z) * (1.0f - SmoothStep01((origOrig[i].z - shoulderZ) / 0.12f));
									else moved.z += torsoRise(origOrig[i].z);
								}
							}

							if (doLegSize)
							{
								for (int side = 0; side < 2; side++)
								{
									if (!hasLeg[side]) continue;
									bool own = smHipMask[side][i];
									bool otherLeg = smHipMask[1 - side][i];
									float boneSideLat = Dot(origOrig[i] - torsoAxis, leftAxis) * legSideSign[side];
									float share = own ? 1.0f : ((otherLeg || armSide >= 0 || smHeadMask[i] || smNeckMask[i]) ? 0.0f : SmoothStep01((boneSideLat + 0.02f) / 0.04f));
									moved = moved + legSizeDelta(origOrig[i], moved, side, share);
								}
							}

							if (doHeadSize)
							{
								moved = headSizePoint(origOrig[i], moved);
							}

							// T shape: arm bones move out with their shoulder, the other bones move sideways as the skin at their height does
							if (doTShape)
							{
								if (armSide >= 0) moved = moved + tArmShift[armSide];
								else moved = moved + tShapeDelta(origOrig[i], moved, 0.0f, 0.0f);
							}

							Vec3 newOrigin = moved;
							int32 p = origBones[i].parentBoneId;
							if (p >= 0 && (size_t)p < i)
							{
								Matrix4x4 invParent = InvertMatrix(newWorld[(size_t)p]);
								Vec4 loc = invParent * Vec4{ newOrigin.x, newOrigin.y, newOrigin.z, 1.0f };
								sm.bones[i].transform.translation = Vec3{ loc.x, loc.y, loc.z };
								newWorld[i] = newWorld[(size_t)p] * MatrixFromTransform(sm.bones[i].transform);
							}
							else
							{
								sm.bones[i].transform.translation = newOrigin;
								newWorld[i] = MatrixFromTransform(sm.bones[i].transform);
							}
						}
					}
				}
			}

			// The doll that the binary cache fills in. ReadBinary adds the Hair if the payload has it
			explicit DollModel(IdDollModel _id) : id(_id)
			{
				subModels.resize(2);
				subModels[0].name = "Body";
				subModels[1].name = "Face";
			}

			// The sub models of a doll are Body and Face, in that order, then optionally Hair. The Hair is the hair cards of a groom, such as a MetaHuman's, exported as a sub model with its own skeleton:
			// the chain of bones from the root to the head, with the same names and bind transforms as in the Face, and every vertex bound rigidly to the head. So it is skinned and animated as the Face is,
			// sharing the chain with the Body, and the doll house draws and textures it by its name, as for the other sub models.
			enum { SUB_MODELS_WITHOUT_HAIR = 2, SUB_MODELS_WITH_HAIR = 3 };

			DollModel(IdDollModel _id, cr_sex sRoot): id(_id)
			{
				if (sRoot.NumberOfElements() != 1)
				{
					Throw(sRoot, "Expecting a DollModel to have one and only one child in its root expression");
				}

				cr_sex s = sRoot[0];

				AssertCompound(s);
				if (s.NumberOfElements() != 6 && s.NumberOfElements() != 7)
				{
					Throw(s, "Expecting 6 or 7 elements (Sexy.Doll (Version ...)(Units ...) (Space ...)(Body ...) (Face...) [(Hair ...)])");
				}

				AssertAtomicLiteral(s[0], "Sexy.Doll", "Expecting 'Sexy.Doll'");

				cr_sex sVersion = s[1];
				cr_sex sUnits = s[2];

				if (sVersion.NumberOfElements() != 2)
				{
					Throw(sVersion, "Expecting 2 elements (Version 1.0.0.0)");
				}
				AssertAtomicLiteral(sVersion[0], "Version", "Expecting 'Version'");
				AssertAtomicLiteral(sVersion[1], "1.0.0.0", "Expecting '1.0.0.0'");

				if (sUnits.NumberOfElements() != 2)
				{
					Throw(sUnits, "Expecting 2 elements (Units metres)");
				}
				AssertAtomicLiteral(sUnits[0], "Units", "Expecting 'Units'");
				AssertAtomicLiteral(sUnits[1], "metres", "Expecting 'metres'");

				cr_sex sSpace = s[3];
				if (sSpace.NumberOfElements() != 2)
				{
					Throw(sSpace, "Expecting 2 elements (Space <type>)");
				}

				AssertAtomicLiteral(sSpace[0], "Space", "Expecting 'Space'");
				AssertAtomicLiteral(sSpace[1], "local", "Expecting 'local'");

				cr_sex sBody = s[4];
				cr_sex sFace = s[5];

				if (sBody.NumberOfElements() < 1)
				{
					Throw(sBody, "Expecting at least 1 elements for (Body ...)");
				}

				if (sFace.NumberOfElements() < 1)
				{
					Throw(sFace, "Expecting at least 1 elements for (Face ...)");
				}

				AssertAtomicLiteral(sBody[0], "Body", "Expecting 'Body'");
				AssertAtomicLiteral(sFace[0], "Face", "Expecting 'Face'");

				if (s.NumberOfElements() == SUB_MODELS_WITH_HAIR + 4)
				{
					cr_sex sHair = s[6];
					if (sHair.NumberOfElements() < 1)
					{
						Throw(sHair, "Expecting at least 1 elements for (Hair ...)");
					}

					AssertAtomicLiteral(sHair[0], "Hair", "Expecting 'Hair'. The only sub model allowed after the Face is the Hair");
				}

				subModels.resize(s.NumberOfElements() - 4);

				subModels[0].name = "Body";
				subModels[1].name = "Face";
				LoadModel(sBody, subModels[0]);
				LoadModel(sFace, subModels[1]);

				if (subModels.size() == SUB_MODELS_WITH_HAIR)
				{
					subModels[2].name = "Hair";
					LoadModel(s[6], subModels[2]);
				}
			}

			void LoadModel(cr_sex s, SubModel& model)
			{
				if (s.NumberOfElements() != 3)
				{
					Throw(0, "Expecting 3 elements: (%s (Bones ...)(LODs ...))", s[0].c_str());
				}

				cr_sex sBones = s[1];
				cr_sex sLODs = s[2];

				LoadBones(sBones, model);
				LoadLODs(sLODs, model);
			}

			enum { MAX_BONES = 1024 };

			void LoadBones(cr_sex s, SubModel& model)
			{
				if (s.NumberOfElements() < 3)
				{
					// Note, this guarantees at least one boune in the bone array, so the bone array is NEVER empty post construct
					Throw(s, "Expecting at least three elements in a bones array defintion");
				}

				AssertAtomicLiteral(s[0], "Bones", "Expecting 'Bones'");

				int boneCount = AssertGetIndex(s[1], "bone-count");

				if (boneCount > MAX_BONES)
				{
					Throw(s[1], "Expecting (Bones <bone-count> ...), bone-count=%d > %d", boneCount, MAX_BONES);
				}

				// We have (Bones <bone-count> (Bone ...)(Bone ...) etc)
				if (s.NumberOfElements() != boneCount + 2)
				{
					Throw(s, "Expecting %d elements in Bones. Found %d", boneCount + 2, s.NumberOfElements());
				}

				model.bones.resize(boneCount);

				for (int32 i = 0; i < boneCount; i++)
				{
					LoadBone(s[i + 2], model.bones[i], model, i);
				}
			}

			void LoadBone(cr_sex s, Bone& bone, SubModel& model, int index)
			{
				// (Bone <id> <name> child-of <parent-bone-id> (Transform (Scale ...)(Rtn ...)(Tran ...)))
				if (s.NumberOfElements() != 6)
				{
					Throw(s, "Expecting 6 elements: (Bone <id> <name> child-of <parent-bone-id> (Transform ...))");
				}

				AssertAtomicLiteral(s[0], "Bone", "Expecting 'Bone'");

				int boneId = AssertGetIndex(s[1], "bone-id");
				if (boneId >= (int32) model.bones.size())
				{
					Throw(s[1], "<bone-id> must be < %llu", model.bones.size());
				}

				if (boneId != (int32)index)
				{
					Throw(s[1], "Expecting bone-id to be the index of the bone in s-expression bone list");
				}

				if (!IsAtomic(s[2]))
				{
					Throw(s[2], "Expecting bone-name atomic string");
				}

				cstr boneName = s[2].c_str();
				auto i = model.boneNameToIndex.insert(boneName, index);
				if (!i.second)
				{
					Throw(s[2], "Duplicate bone name. Previous index = %d", i.first->second);
				}

				AssertAtomicLiteral(s[3], "child-of", "Expecting 'child-of'");

				int parentBoneId = AssertGetIndex(s[4], "bone-id");
			
				if (parentBoneId < -1)
				{
					Throw(s[4], "<parent-bone-id> must be >= -1");
				}

				if (parentBoneId >= boneId)
				{
					Throw(s[4], "<parent-bone-id>=%d must not be >= <boneId>=%d", parentBoneId, boneId);
				}

				if (parentBoneId >= (int32)model.bones.size())
				{
					Throw(s[4], "<parent-bone-id> must be < %llu", model.bones.size());
				}

				bone.boneId = boneId;
				bone.parentBoneId = parentBoneId;
				bone.boneName = i.first->first;

				LoadTransform(s[5], bone.transform);
			}

			void LoadTransform(cr_sex s, Transform& transform)
			{
				// (Transform (Scale ...)(Rotn ...)(Tran ...))
				if (s.NumberOfElements() != 4)
				{
					Throw(s, "Expecting 4 elements: (Transform (Scale ...)(Rotn ...)(Tran ...))");
				}

				AssertAtomicLiteral(s[0], "Transform", "Expecting 'Transform'");

				LoadVec3("Scale", s[1], transform.scale);
				LoadQuat("Rotn", s[2], transform.rotation);
				LoadVec3("Tran", s[3], transform.translation);
			}

			void LoadVec3(cstr prefix, cr_sex s, Vec3& v)
			{
				LoadVector<float>(&v.x, 3, prefix, s);
			}

			void LoadQuat(cstr prefix, cr_sex s, Quat& q)
			{
				LoadVector<float>(&q.v.x, 4, prefix, s);
			}

			void LoadColour(cstr prefix, cr_sex s, RGBAb& colour)
			{
				if (s.NumberOfElements() != 5)
				{
					Throw(s, "Expecting 5 elements in a colour definition");
				}

				if (!IsAtomic(s[0]) || !Eq(prefix, s[0].c_str()))
				{
					Throw(s[0], "Expecting %s", prefix);
				}

				auto& sR = s[1];
				auto& sG = s[2];
				auto& sB = s[3];
				auto& sA = s[4];

				int R = AssertGetIndex(sR, "Expecting red component");
				int G = AssertGetIndex(sG, "Expecting green component");
				int B = AssertGetIndex(sB, "Expecting blue component");
				int A = AssertGetIndex(sA, "Expecting alpha component");

				// Components are not ranged checked. Bad values = bad colours, but not a DoS attack or buffer overflow, so safe
				colour = RGBAb((uint8)R, (uint8)G, (uint8)B, (uint8)A);
			}

			template<class T> void LoadVector(T* vectorComponents, int numberOfComponents, cstr prefix, cr_sex s)
			{
				if (numberOfComponents + 1 != s.NumberOfElements())
				{
					Throw(s, "Expecting %d elements in a %s", numberOfComponents, prefix);
				}

				if (!IsAtomic(s[0]) || !Eq(prefix, s[0].c_str()))
				{
					Throw(s[0], "Expecting %s", prefix);
				}

				for (int i = 0; i < numberOfComponents; i++)
				{
					auto& c = s[i + 1];
					if (!IsAtomic(c))
					{
						Throw(c, "Expecting floating point number for %s component %d", prefix, i);
					}

					T value = (T) atof(c.c_str());
					if (isnan(value))
					{
						Throw(c, "NAN read for %s component %d", prefix, i);
					}

					if (!isfinite(value))
					{
						Throw(c, "infinity read for %s component %d", prefix, i);
					}

					vectorComponents[i] = value;
				}
			}

			void LoadLODs(cr_sex s, SubModel& model)
			{
				if (s.NumberOfElements() < 3)
				{
					// Since there is always at least one LOD, then the lods array can never be empty post construct
					Throw(s, "Expecting at least 3 elements (LODs <nLods> (LOD ...)(LOD ...))");
				}

				AssertAtomicLiteral(s[0], "LODs", "Expecting 'LODs'");

				int nLods = AssertGetIndex(s[1], "Expecting <nLods>");
				if (nLods != s.NumberOfElements() - 2)
				{
					Throw(s, "Expecting <nLods>=%d to match LOD count %d", nLods, s.NumberOfElements() - 2);
				}

				model.lods.resize(nLods);

				for (int i = 2; i < s.NumberOfElements(); i++)
				{
					cr_sex sLOD = s[i];
					LoadLOD(sLOD, model.lods[i - 2], model, i - 2);					
				}
			}

			void LoadLOD(cr_sex s, LOD& lod, const SubModel& model, int index)
			{
				if (s.NumberOfElements() != 4)
				{
					Throw(s, "Expecting 4 elements for a LOD (LOD <index> (Vertices ...)(Sections ...)");
				}

				// Expecting (LOD (Vertices ...)(Sections ...))
				AssertAtomicLiteral(s[0], "LOD", "Expecting 'LOD'");

				int lodIndex = AssertGetIndex(s[1], "Expecting <lod-index>");
				if (lodIndex != index)
				{
					Throw(s[1], "Expecting <lod-index>=%d to match LOD index %d", lodIndex, index);
				}

				LoadVertices(s[2], lod, model);
				LoadSections(s[3], lod);
			}

			void LoadVertices(cr_sex s, LOD& lod, const SubModel& model)
			{
				if (s.NumberOfElements() < 3)
				{
					Throw(s, "Expecting >= 3 elements for Vertices (Vertices <n-vertices> (Vertex...)(Vertex...) etc)");
				}

				AssertAtomicLiteral(s[0], "Vertices", "Expecting 'Vertices'");

				int nVertices = AssertGetIndex(s[1], "n-vertices");
				if (nVertices != s.NumberOfElements() - 2)
				{
					Throw(s, "Expecting n-Vertices to match vertex s-expression count");
				}	

				lod.vertices.resize(nVertices);

				for (int i = 2; i < s.NumberOfElements(); i++)
				{
					cr_sex sVertex = s[i];
					LoadVertex(sVertex, lod.vertices[i - 2], i - 2, model);
				}
			}

			void LoadVertex(cr_sex s, Vertex& vertex, int32 index, const SubModel& model)
			{
				if (s.NumberOfElements() != 9)
				{
					Throw(s, "Expecting (Vertex <vertex-id> (Pos ...)(Tan ...)(BiT ...)(Nor ...)(UVs ...)(Influences ...)");
				}

				AssertAtomicLiteral(s[0], "Vertex", "Expecting 'Vertex'");

				int lodId = AssertGetIndex(s[1], "vertex-id");
				if (index != lodId)
				{
					Throw(s, "Expecting vertex-id to match vertex s-expression index");
				}

				LoadVector<float>(&vertex.position.x, 3, "Pos", s[2]);
				LoadVector<float>(&vertex.tangent.x, 3, "Tan", s[3]);
				LoadVector<float>(&vertex.bitangent.x, 3, "BiT", s[4]);
				LoadVector<float>(&vertex.normal.x, 3, "Nor", s[5]);

				LoadColour("RGBA", s[6], OUT vertex.colour);

				LoadVector<float>(&vertex.uv.x, 2, "UV", s[7]);

				cr_sex sInfluences = s[8];
				LoadInfluences(sInfluences, vertex, model);
			}

			void LoadInfluences(cr_sex s, Vertex& vertex, const SubModel& model)
			{
				// (Influeces (Id1 VertexIndex1) ... )
				if (s.NumberOfElements() < 2)
				{
					Throw(s, "Expecting at least 2 elements in an (Influences ...) definition");
				}

				AssertAtomicLiteral(s[0], "Influences", "Expecting 'Influences'");

				int nInfluences = s.NumberOfElements() - 1;
				if (nInfluences > Vertex::MAX_INFLUENCES)
				{
					Throw(s[0], "Maximum %d influences supported. %d were supplied", Vertex::MAX_INFLUENCES, nInfluences);
				}

				int weightSum = 0;

				for (int32 i = 1; i < s.NumberOfElements(); i++)
				{
					cr_sex sInfluence = s[i];
					if (sInfluence.NumberOfElements() != 2)
					{
						Throw(sInfluence, "Expecting 2 elements per influence");
					}
					int boneId = AssertGetIndex(sInfluence[0], "boneId");
					if (boneId < 0 || boneId >= (int32)model.bones.size())
					{
						Throw(sInfluence[0], "Bad bone Id %d. Cap is %llu", boneId, model.bones.size() - 1);
					}

					int weight = AssertGetIndex(sInfluence[1], "weight");

					if (weight < 0 || weight > 100'000)
					{
						Throw(sInfluence[1], "Bad influence weight %d. Cap is 100,000", weight);
					}

					weightSum += weight;

					vertex.influences[i - 1] = { boneId, weight };
				}

				if (weightSum == 0)
				{
					Throw(s, "Sum of weights was zero");
				}
			}

			void LoadSections(cr_sex s, LOD& lod)
			{
				//  (Sections <n-sections>	(Section ...) ...)

				if (s.NumberOfElements() < 3)
				{
					Throw(s, "Expecting (Sections <n-sections> ...");
				}

				AssertAtomicLiteral(s[0], "Sections", "Expecting 'Sections'");

				int32 nSections = AssertGetIndex(s[1], "n-sections");
				if (nSections != s.NumberOfElements() - 2)
				{
					Throw(s[1], "Expecting n-sections %d to match %d", nSections, s.NumberOfElements() - 2);
				}

				lod.sections.resize(s.NumberOfElements() - 2);

				for (int i = 2; i < s.NumberOfElements(); ++i)
				{
					cr_sex sSection = s[i];
					LoadSection(sSection, lod, lod.sections[i - 2], i -2);
				}
			}

			void LoadSection(cr_sex s, const LOD& lod, Section& section, int32 index)
			{
				// (Section 0 material 0 (Triangles ...))
				if (s.NumberOfElements() != 5)
				{
					Throw(s, "Expecting (Section 0 material 0 (Triangles ...))");
				}

				AssertAtomicLiteral(s[0], "Section", "Expecting 'Section'");

				int id = AssertGetIndex(s[1], "section-id");
				if (index != id)
				{
					Throw(s[1], "Expecting section-id %d to match Section index %d", id, index);
				}
				AssertAtomicLiteral(s[2], "material", "Expecting 'material'");

				int materialId = AssertGetIndex(s[3], "material-id");
				if (materialId < 0)
				{
					Throw(s[3], "Material id must be >= 0");
				}

				section.dollModelMaterialId = materialId;

				cr_sex sTriangles = s[4];
				LoadTriangles(sTriangles, lod, section);
			}

			void LoadTriangles(cr_sex s, const LOD& lod, Section& section)
			{
				if (s.NumberOfElements() < 2)
				{
					Throw(s, "Expecting (Triangles <n-triangles> (a b c) ...)");
				}

				AssertAtomicLiteral(s[0], "Triangles", "Expecting 'Triangles'");

				int32 nTriangles = AssertGetIndex(s[1], "n-triangles");
				if (nTriangles != s.NumberOfElements() - 2)
				{
					Throw(s[1], "Expecting n-triangles=%d to match sexpr sequence length %d", nTriangles, s.NumberOfElements() - 2);
				}

				section.triangles.resize(nTriangles);

				for (int i = 2; i < s.NumberOfElements(); i++)
				{
					cr_sex sTriangle = s[i];
					if (sTriangle.NumberOfElements() != 3)
					{
						Throw(sTriangle, "Expecting (A B C)");
					}

					int32 A = AssertGetIndex(sTriangle[0], "A");
					int32 B = AssertGetIndex(sTriangle[1], "B");
					int32 C = AssertGetIndex(sTriangle[2], "C");

					if (A < 0 || A >= (int32)lod.vertices.size())
					{
						Throw(sTriangle[0], "A=%d did not match a vertex id", A);
					}

					if (B < 0 || B >= (int32)lod.vertices.size())
					{
						Throw(sTriangle[1], "B=%d did not match a vertex id", B);
					}

					if (C < 0 || C >= (int32)lod.vertices.size())
					{
						Throw(sTriangle[2], "C=%d did not match a vertex id", C);
					}

					if (A == B || B == C || A == C)
					{
						Throw(sTriangle, "Degenerate triangle");
					}

					section.triangles[i - 2] = { A, B, C };
				}
			}

			// ---- Binary cache. The payload is: u32 subModelCount (2, or 3 with the Hair), then for each of Body, Face and, if there are 3, Hair:
			//   u32 boneCount, then for each bone: i32 parentBoneId, name, 10 floats (rotation xyzw, scale xyz, translation xyz)
			//   u32 lodCount, then for each LOD:
			//     u32 vertexCount, then for each vertex: 14 floats (position, uv, tangent, bitangent, normal), 4 bytes of colour, u8 influenceCount, then that many (i32 boneId, i32 weight)
			//     u32 sectionCount, then for each section: i32 material, u32 triangleCount, then that many (i32 a, i32 b, i32 c)
			// The loader enforces, with the same limits as the s-expression loader: 1 to MAX_BONES bones with unique names and parents that precede them, at least one LOD with at least one vertex and one section,
			// 1 to 12 influences per vertex with bone ids that exist and weights from 0 to 100,000 that are not all zero, material ids >= 0, triangle indices that exist, and finite floats.

			enum
			{
				MIN_BONE_BYTES = 4 + 2 + 1 + 40,
				MIN_VERTEX_BYTES = 56 + 4 + 1 + 8,
				MIN_LOD_BYTES = 4 + MIN_VERTEX_BYTES + 4 + 8,
				MIN_SECTION_BYTES = 8,
				MIN_TRIANGLE_BYTES = 12
			};

			static void ReadTransformBinary(IBinaryCacheReader& r, Transform& t)
			{
				r.Floats(&t.rotation.v.x, 4);
				r.Floats(&t.scale.x, 3);
				r.Floats(&t.translation.x, 3);
			}

			static void ReadSubModelBinary(IBinaryCacheReader& r, SubModel& model)
			{
				uint32 nBones = r.Count(MIN_BONE_BYTES, "bone count");
				if (nBones < 1 || nBones > MAX_BONES)
				{
					Throw(0, "Binary cache: bone count %u not in 1 to %d", nBones, (int32)MAX_BONES);
				}

				model.bones.resize(nBones);

				for (uint32 i = 0; i < nBones; i++)
				{
					Bone& bone = model.bones[i];

					int32 parentBoneId = r.I32();
					if (parentBoneId < -1 || parentBoneId >= (int32)i)
					{
						Throw(0, "Binary cache: parent of bone %u was %d", i, parentBoneId);
					}

					auto j = model.boneNameToIndex.insert(r.Name(), (int32)i);
					if (!j.second)
					{
						Throw(0, "Binary cache: bone %u has the same name as bone %d", i, j.first->second);
					}

					bone.boneId = (int32)i;
					bone.parentBoneId = parentBoneId;
					bone.boneName = j.first->first;
					ReadTransformBinary(r, bone.transform);
				}

				uint32 nLods = r.Count(MIN_LOD_BYTES, "LOD count");
				if (nLods < 1)
				{
					Throw(0, "Binary cache: no LODs");
				}

				model.lods.resize(nLods);

				for (uint32 i = 0; i < nLods; i++)
				{
					ReadLodBinary(r, model.lods[i], nBones);
				}
			}

			static void ReadLodBinary(IBinaryCacheReader& r, LOD& lod, uint32 nBones)
			{
				uint32 nVertices = r.Count(MIN_VERTEX_BYTES, "vertex count");
				if (nVertices < 1)
				{
					Throw(0, "Binary cache: no vertices");
				}

				lod.vertices.resize(nVertices);

				for (uint32 i = 0; i < nVertices; i++)
				{
					Vertex& v = lod.vertices[i];

					// One bulk read for the 14 floats, so as to avoid a virtual call per attribute
					float attributes[14];
					r.Floats(attributes, 14);
					v.position = { attributes[0], attributes[1], attributes[2] };
					v.uv = { attributes[3], attributes[4] };
					v.tangent = { attributes[5], attributes[6], attributes[7] };
					v.bitangent = { attributes[8], attributes[9], attributes[10] };
					v.normal = { attributes[11], attributes[12], attributes[13] };

					uint8 rgbaAndInfluenceCount[5];
					r.Bytes(rgbaAndInfluenceCount, 5);
					v.colour.red = rgbaAndInfluenceCount[0];
					v.colour.green = rgbaAndInfluenceCount[1];
					v.colour.blue = rgbaAndInfluenceCount[2];
					v.colour.alpha = rgbaAndInfluenceCount[3];

					uint32 nInfluences = rgbaAndInfluenceCount[4];
					if (nInfluences < 1 || nInfluences > (uint32)Vertex::MAX_INFLUENCES)
					{
						Throw(0, "Binary cache: %u influences in vertex %u", nInfluences, i);
					}

					// 12 influences of 8 bytes at most, so the sum cannot overflow an int32 when each weight is capped at 100,000
					int32 weightSum = 0;
					int32 pairs[2 * Vertex::MAX_INFLUENCES]; // nInfluences is no more than MAX_INFLUENCES, by the check above
					r.I32s(pairs, 2 * nInfluences);

					for (uint32 k = 0; k < nInfluences; k++)
					{
						int32 boneId = pairs[2 * k];
						int32 weight = pairs[2 * k + 1];
						if (boneId < 0 || (uint32)boneId >= nBones)
						{
							Throw(0, "Binary cache: bone %d in vertex %u", boneId, i);
						}
						if (weight < 0 || weight > 100'000)
						{
							Throw(0, "Binary cache: weight %d in vertex %u", weight, i);
						}
						weightSum += weight;
						v.influences[k] = { boneId, weight };
					}

					if (weightSum == 0)
					{
						Throw(0, "Binary cache: weights of vertex %u sum to zero", i);
					}
				}

				uint32 nSections = r.Count(MIN_SECTION_BYTES, "section count");
				if (nSections < 1)
				{
					Throw(0, "Binary cache: no sections");
				}

				lod.sections.resize(nSections);

				for (uint32 i = 0; i < nSections; i++)
				{
					Section& section = lod.sections[i];
					section.dollModelMaterialId = r.I32();
					if (section.dollModelMaterialId < 0)
					{
						Throw(0, "Binary cache: material %d in section %u", section.dollModelMaterialId, i);
					}

					uint32 nTriangles = r.Count(MIN_TRIANGLE_BYTES, "triangle count");
					section.triangles.resize(nTriangles);

					// Triangles are read in chunks, to avoid a virtual call per triangle
					enum { TRIANGLES_PER_CHUNK = 256 };
					int32 chunk[3 * TRIANGLES_PER_CHUNK];

					for (uint32 k = 0; k < nTriangles; )
					{
						uint32 nInChunk = nTriangles - k < (uint32)TRIANGLES_PER_CHUNK ? nTriangles - k : (uint32)TRIANGLES_PER_CHUNK;
						r.I32s(chunk, 3 * (size_t)nInChunk);

						for (uint32 m = 0; m < nInChunk; m++, k++)
						{
							int32 a = chunk[3 * m];
							int32 b = chunk[3 * m + 1];
							int32 c = chunk[3 * m + 2];
							if ((uint32)a >= nVertices || (uint32)b >= nVertices || (uint32)c >= nVertices)
							{
								Throw(0, "Binary cache: triangle %u of section %u has a vertex index out of range", k, i);
							}
							section.triangles[k] = { a, b, c };
						}
					}
				}
			}

			void ReadBinary(IBinaryCacheReader& r)
			{
				// The count was already in the format, and a binary of a doll without the Hair is as it was, so the Hair did not change the format version
				uint32 nSubModels = r.U32();
				if (nSubModels != SUB_MODELS_WITHOUT_HAIR && nSubModels != SUB_MODELS_WITH_HAIR)
				{
					Throw(0, "Binary cache: expecting %d or %d sub-models, found %u", (int32)SUB_MODELS_WITHOUT_HAIR, (int32)SUB_MODELS_WITH_HAIR, nSubModels);
				}

				if (nSubModels == SUB_MODELS_WITH_HAIR)
				{
					subModels.resize(SUB_MODELS_WITH_HAIR);
					subModels[2].name = "Hair";
				}

				for (SubModel& model : subModels)
				{
					ReadSubModelBinary(r, model);
				}
			}

			static void WriteTransformBinary(IBinaryCacheWriter& w, const Transform& t)
			{
				w.Floats(&t.rotation.v.x, 4);
				w.Floats(&t.scale.x, 3);
				w.Floats(&t.translation.x, 3);
			}

			static void WriteSubModelBinary(IBinaryCacheWriter& w, const SubModel& model)
			{
				w.Count(model.bones.size());
				for (const Bone& bone : model.bones)
				{
					w.I32(bone.parentBoneId);
					w.Name(bone.boneName, MAX_NAME_LENGTH);
					WriteTransformBinary(w, bone.transform);
				}

				w.Count(model.lods.size());
				for (const LOD& lod : model.lods)
				{
					w.Count(lod.vertices.size());
					for (const Vertex& v : lod.vertices)
					{
						w.Floats(&v.position.x, 3);
						w.Floats(&v.uv.x, 2);
						w.Floats(&v.tangent.x, 3);
						w.Floats(&v.bitangent.x, 3);
						w.Floats(&v.normal.x, 3);
						w.U8(v.colour.red);
						w.U8(v.colour.green);
						w.U8(v.colour.blue);
						w.U8(v.colour.alpha);

						// The influences in use are those up to the last that is not {0,0}, which are all that the s-expression loader fills in
						uint32 nInfluences = 1;
						for (uint32 k = 0; k < (uint32)Vertex::MAX_INFLUENCES; k++)
						{
							if (v.influences[k].boneId != 0 || v.influences[k].weight != 0)
							{
								nInfluences = k + 1;
							}
						}

						w.U8((uint8)nInfluences);
						for (uint32 k = 0; k < nInfluences; k++)
						{
							w.I32(v.influences[k].boneId);
							w.I32(v.influences[k].weight);
						}
					}

					w.Count(lod.sections.size());
					for (const Section& section : lod.sections)
					{
						w.I32(section.dollModelMaterialId);
						w.Count(section.triangles.size());
						for (const Triangle& t : section.triangles)
						{
							w.I32(t.A);
							w.I32(t.B);
							w.I32(t.C);
						}
					}
				}
			}

			void WriteBinary(IBinaryCacheWriter& w) const
			{
				w.U32((uint32)subModels.size());
				for (const SubModel& model : subModels)
				{
					WriteSubModelBinary(w, model);
				}
			}
		};

		struct DollLoader : IDollLoaderSupervisor
		{
			AutoFree<IAllocatorSupervisor> allocator = Memory::CreateBlockAllocator(32'000, 0, "DollLoader");
			Auto<ISParser> s_parser;

			stringmap<IDollModel*> nameToDollModel;
			std::vector<IDollModelSupervisor*> dollModels;

			DollLoader()
			{
				s_parser = Rococo::Sex::CreateSexParser_2_0(*allocator);
			}

			virtual ~DollLoader()
			{
				for (auto* d : dollModels)
				{
					d->Free();
				}
			}

			void Free() override
			{
				delete this;
			}

			DollModel* CreateNewDoll(fstring s_expression, cstr sourceName, IdDollModel id)
			{
				Auto<ISourceCode> src = s_parser->ProxySourceBuffer(s_expression, s_expression.length, { 1,1 }, sourceName);
				Auto<ISParserTree> tree;
				
				try
				{
					tree = s_parser->CreateTree(*src);
					return new DollModel(id, tree->Root());
				}
				catch (ParseException& ex)
				{
					// We zap the tree when we return, so we cannot reference it, and we are not persisting huge s-expression model files.
					Throw(0, "Error %s. Line %d Pos %d to Line %d Pos %d\n%s", sourceName, ex.Start().y, ex.Start().x, ex.End().y, ex.End().x, ex.Message());
				}
			}

			IDollModel& LoadFromSExprString(fstring s_expression, cstr sourceName, Rococo::Function<void(const IDollModel&)> onLoad) override
			{
				auto i = nameToDollModel.insert(sourceName, nullptr);
				if (i.second)
				{
					try
					{
						AutoFree<DollModel> doll = CreateNewDoll(s_expression, sourceName, IdDollModel((int32) (dollModels.size() + 1)));
						doll->name = i.first->first;
						i.first->second = doll;
						onLoad(*doll);
						dollModels.push_back(doll);				
						doll.Detach();
					}
					catch (...)
					{
						nameToDollModel.erase(i.first);
						throw;
					}
				}

				return *i.first->second;
			}

			AutoFree<IExpandingBuffer> ioBuffer;

			struct DollCodec : Cache::IAssetCodec
			{
				DollLoader& loader;
				cstr sourceName;
				IdDollModel id;
				AutoFree<DollModel> doll;

				DollCodec(DollLoader& _loader, cstr _sourceName, IdDollModel _id) : loader(_loader), sourceName(_sourceName), id(_id) {}

				void ParseText(fstring s_expression) override
				{
					doll = loader.CreateNewDoll(s_expression, sourceName, id);
				}

				void ReadBinary(IBinaryCacheReader& payload) override
				{
					doll = new DollModel(id);
					doll->ReadBinary(payload);
				}

				void WriteBinary(IBinaryCacheWriter& payload) override
				{
					doll->WriteBinary(payload);
				}

				void Discard() override
				{
					doll = nullptr;
				}
			};

			IDollModel& LoadFromPingPath(cstr pingPath, IO::IInstallation& installation, int64 maxSourceLength, Rococo::Function<void(const IDollModel&)> onLoad, CacheOutcome* outcome) override
			{
				if (pingPath == nullptr || *pingPath == 0)
				{
					Throw(0, "%s: blank pingPath supplied", __FUNCTION__);
				}

				auto i = nameToDollModel.insert(pingPath, nullptr);
				if (!i.second)
				{
					if (outcome) *outcome = CacheOutcome::AlreadyLoaded;
					return *i.first->second;
				}

				try
				{
					if (!ioBuffer)
					{
						ioBuffer = CreateExpandingBuffer(64_kilobytes);
					}

					static const Cache::AssetKind kind = { Cache::DOLL_MAGIC, L".doll.s" };
					DollCodec codec(*this, i.first->first, IdDollModel((int32)(dollModels.size() + 1)));
					CacheOutcome result = Cache::AcquireAsset(pingPath, installation, maxSourceLength, kind, *ioBuffer, codec);

					codec.doll->name = i.first->first;
					i.first->second = codec.doll;
					onLoad(*codec.doll);
					dollModels.push_back(codec.doll);
					codec.doll.Detach();

					if (outcome) *outcome = result;
				}
				catch (...)
				{
					nameToDollModel.erase(i.first);
					throw;
				}

				return *i.first->second;
			}

			IDollModel* Find(IdDollModel id) override
			{
				if (id.value == 0)
				{
					return nullptr;
				}

				size_t index = ((size_t) id.value) - 1;
				if (index >= dollModels.size())
				{
					Throw(0, "Invalid IdDollModel: %d", id.value);
				}

				return dollModels[index];
			}


			IDollModel* Find(cstr sourceName) override
			{
				if (sourceName == nullptr || *sourceName == 0)
				{
					Throw(0, "%s: blank sourceName supplied", __FUNCTION__);
				}

				auto i = nameToDollModel.find(sourceName);
				return i == nameToDollModel.end() ? nullptr : i->second;
			}

			IDollModel& DeriveFilteredDoll(IdDollModel sourceId, cstr derivedName, const FilteredDollSpec& spec, Rococo::Function<void(const IDollModel&)> onLoad) override
			{
				if (derivedName == nullptr || *derivedName == 0)
				{
					Throw(0, "%s: blank derivedName supplied", __FUNCTION__);
				}

				// Find throws for an id out of range, and returns nullptr for id 0
				IDollModel* source = Find(sourceId);
				if (!source)
				{
					Throw(0, "%s(%s): invalid source doll id %d", __FUNCTION__, derivedName, sourceId.value);
				}

				auto i = nameToDollModel.insert(derivedName, nullptr);
				if (!i.second)
				{
					return *i.first->second;
				}

				try
				{
					AutoFree<IDollModelSupervisor> doll = CreateFilteredDoll(*source, IdDollModel((int32)(dollModels.size() + 1)), i.first->first, spec);
					i.first->second = doll;
					onLoad(*doll);
					dollModels.push_back(doll);
					doll.Detach();
				}
				catch (...)
				{
					nameToDollModel.erase(i.first);
					throw;
				}

				return *i.first->second;
			}

			IDollModel& CloneUnmorphedDoll(IdDollModel sourceId, cstr cloneName, Rococo::Function<void(const IDollModel&)> onLoad) override
			{
				if (cloneName == nullptr || *cloneName == 0)
				{
					Throw(0, "%s: blank cloneName supplied", __FUNCTION__);
				}

				IDollModel* source = Find(sourceId);
				if (!source)
				{
					Throw(0, "%s(%s): invalid source doll id %d", __FUNCTION__, cloneName, sourceId.value);
				}

				auto i = nameToDollModel.insert(cloneName, nullptr);
				if (!i.second)
				{
					return *i.first->second;
				}

				try
				{
					IDollModelSupervisor* sourceSupervisor = nullptr;
					for (auto* d : dollModels)
					{
						if (d == source) sourceSupervisor = d;
					}
					if (!sourceSupervisor)
					{
						Throw(0, "%s(%s): the source doll is not held by the loader", __FUNCTION__, cloneName);
					}

					AutoFree<IDollModelSupervisor> doll = sourceSupervisor->CloneUnmorphed(IdDollModel((int32)(dollModels.size() + 1)), i.first->first);
					i.first->second = doll;
					onLoad(*doll);
					dollModels.push_back(doll);
					doll.Detach();
				}
				catch (...)
				{
					nameToDollModel.erase(i.first);
					throw;
				}

				return *i.first->second;
			}

			void ApplyDollMorph(IdDollModel id, const DollMorphLandmarks& landmarks, const DollMorphSettings& morph) override
			{
				if (!id || id.value < 1 || (size_t)id.value > dollModels.size())
				{
					Throw(0, "%s: invalid doll id %d", __FUNCTION__, id.value);
				}
				dollModels[(size_t)(id.value - 1)]->ApplyMorph(landmarks, morph);
			}
		};
	}

	ROCOCO_DOLLS_API IDollLoaderSupervisor* CreateDollLoader()
	{
		return new Impl::DollLoader();
	}
}
