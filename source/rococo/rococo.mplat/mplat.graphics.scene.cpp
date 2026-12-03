#include <rococo.mplat.h>
#include <rococo.animation.h>
#include <components/rococo.components.animation.h>
#include <components/rococo.components.skeleton.h>
#include <vector>
#include <algorithm>
#include <string.h>
#include <math.h>

#include <rococo.textures.h>
#include "mplat.components.h"

namespace
{
   using namespace Rococo;
   using namespace Rococo::Entities;
   using namespace Rococo::Graphics;
   using namespace Rococo::Components;

   typedef std::vector<VertexTriangle> TTriangles;

   class Scene : public ISceneSupervisor, public ISceneBuilderSupervisor
   {
	  IECS& ecs;
      std::vector<ID_ENTITY> entities;
	  std::vector<ID_ENTITY> debugEntities;
	  std::vector<ID_ENTITY> dynamics;
	  std::vector<ID_ENTITY> statics;
      std::vector<ObjectInstance> drawQueue;
	  std::vector<Matrix4x4> palette; // Scratch space for the skinning matrices of one entity
	  IBonePaletteProvider* paletteProvider = nullptr;
      Rococo::Graphics::ICameraSupervisor& camera;

	  GlobalState state;

      RGBA clearColour{ 0,0,0,1 };

	  // Each slot holds a light for the renderer, lights[i] with lightDescs[i] saying whether it is enabled, its model, priority and whether it may cast the shadow
	  enum { MAX_LIGHTS = MAX_SCENE_LIGHTS };
	  LightConstantBuffer lights[MAX_LIGHTS] = { 0 };
	  LightDesc lightDescs[MAX_LIGHTS];

	  IScenePopulator* populator = nullptr;

	  ID_CUBE_TEXTURE skyboxId;
	  ID_CUBE_TEXTURE environmentMap;

	  IRigs& rigs;

	  AutoFree<IRodTesselatorSupervisor> debugTesselator;
   public:
      Scene(IECS& _ecs, ICameraSupervisor& _camera, IRigs& _rigs) :
         ecs(_ecs), camera(_camera), rigs(_rigs),
		 debugTesselator(CreateIsolatedRodTesselator())
      {
		  debugTesselator->SetUVScale(1.0f);
      }
      
      ~Scene()
      {
      }

	  void SetEnvironmentMap(ID_CUBE_TEXTURE mapId) override
	  {
		  this->environmentMap = mapId;
	  }

	  void SetSkyBox(ID_CUBE_TEXTURE cubeId) override
	  {
		  this->skyboxId = cubeId;
	  }

	  void GetCamera(Matrix4x4& worldToScreen, Matrix4x4& worldToCamera, Matrix4x4& proj, Vec4& eye, Vec4& viewDir) override
	  {
		  camera.GetWorld(worldToCamera);
		  camera.GetWorldAndProj(worldToScreen);
		  camera.GetPosition(eye);
		  camera.GetProjection(proj);
		  eye.w = 1.0f;
		  viewDir = Vec4::FromVec3(worldToCamera.GetForwardDirection(), 0);
	  };

	  ID_CUBE_TEXTURE GetEnvironmentMap() const override
	  {
		  return environmentMap;
	  }

	  ID_CUBE_TEXTURE GetSkyboxCubeId() const override
	  {
		  return skyboxId;
	  }

	  Lights GetLights() const override
	  {
		  return { lights, MAX_LIGHTS, lightDescs };
	  }

	  void SetPopulator(IScenePopulator* populator) override
	  {
		  this->populator = populator;
	  }

	  void RenderShadowPass(const DepthRenderData& drd, IRenderContext& rc, EShadowCasterFilter filter) override
	  {
		  rc.Gui3D().Clear3DGuiTriangles();

		  if (populator)
		  {
			  populator->PopulateShadowCasters(*this, drd);
		  }

		  RenderEntities_InternalAnyPhase(rc, filter);
	  }

      void SetClearColour(float32 red, float32 green, float32 blue, float alpha) override
      {
         clearColour.red = red;
         clearColour.green = green;
         clearColour.blue = blue;
		 clearColour.alpha = alpha;
      }

	  void ClearLights() override
	  {
		  memset(lights, 0, sizeof(lights));

		  for (auto& desc : lightDescs)
		  {
			  desc = LightDesc();
		  }
	  }

	  void SetLight(const LightSpec& spec,  int index) override
	  {
		  if (index < 0 || index >= MAX_LIGHTS)
		  {
			  // Not enough lights, and so since index represents priority, request is silently ignored
			  return;
		  }

		  lights[index] = { 0 };
		  lights[index].colour = spec.diffuse;
		  lights[index].direction = Vec4::FromVec3(Normalize(spec.direction),0.0f);
		  lights[index].fov = spec.fov;
		  lights[index].cosHalfFov = cosf(lights[index].fov * 0.5f);
		  lights[index].position = Vec4::FromVec3(spec.position, 1.0f);
		  lights[index].nearPlane = spec.nearPlane;
		  lights[index].farPlane = spec.farPlane;
		  lights[index].attenuationRate = spec.attenuation;
		  lights[index].cutoffPower = spec.cutoffPower;
		  lights[index].cutoffCosAngle = Cos(spec.cutoffAngle);
		  lights[index].ambient = spec.ambience;
		  lights[index].fogConstant = spec.fogConstant;
		  lights[index].shadowFudge = spec.shadowFudge;

		  lightDescs[index] = LightDesc();
		  lightDescs[index].model = ELightModel::Legacy;
		  lightDescs[index].isEnabled = 1;
		  lightDescs[index].castsShadows = 1;
		  lightDescs[index].priority = -index; // The lower the index the higher the priority, as when the index was the priority
      }

	  void SetSpotlight(const SpotlightSpec& spec, int32 index) override
	  {
		  if (index < 0 || index >= MAX_LIGHTS)
		  {
			  return;
		  }

		  using namespace Rococo::Maths::Lighting;

		  float outer = spec.outerAngle.degrees;
		  outer = outer < 0.01f ? 0.01f : (outer > 180.0f ? 180.0f : outer);

		  SpotCosines cosines = GetSpotCosines(spec.innerAngle, Degrees{ outer });

		  Vec3 direction;
		  if (!TryNormalize(spec.direction, direction))
		  {
			  direction = Vec3{ 0, 0, -1.0f };
		  }

		  float range = spec.range > 0.01f ? (float)spec.range : 0.01f;
		  float intensity = spec.intensity > 0.0f ? spec.intensity : 0.0f;

		  LightConstantBuffer& light = lights[index];
		  memset(&light, 0, sizeof light);

		  light.position = Vec4::FromVec3(spec.position, 1.0f);
		  light.direction = Vec4::FromVec3(direction, 0.0f);
		  light.colour = RGBA(spec.colour.red * intensity, spec.colour.green * intensity, spec.colour.blue * intensity, 1.0f);
		  light.ambient = RGBA(0, 0, 0, 0);

		  // Should the light cast the shadow, its shadow frustum spans the cone, capped as the projection of a wide cone wastes the shadow map
		  float shadowFov = 2.0f * outer > 160.0f ? 160.0f : 2.0f * outer;
		  light.fov = Degrees{ shadowFov };
		  light.cosHalfFov = cosf(light.fov * 0.5f);
		  light.nearPlane = Metres{ 0.05f < range * 0.5f ? 0.05f : range * 0.5f };
		  light.farPlane = Metres{ range };
		  light.cutoffCosAngle = cosines.cosOuter;
		  light.cutoffPower = 1.0f;
		  light.attenuationRate = 0.0f;
		  light.fogConstant = 0.0f;
		  light.shadowFudge = 1.0f;
		  light.hasCone = 0;

		  LightDesc& desc = lightDescs[index];
		  desc = LightDesc();
		  desc.model = ELightModel::Cone;
		  desc.isEnabled = 1;
		  desc.castsShadows = spec.castsShadows ? 1 : 0;
		  desc.priority = spec.priority;
		  desc.range = range;
		  desc.cosInner = cosines.cosInner;
		  desc.cosOuter = cosines.cosOuter;
		  desc.attenuation = spec.attenuation > 0.0f ? spec.attenuation : 0.0f;
		  desc.outerAngle = Degrees{ outer };
	  }

	  void SetLightEnabled(int32 index, boolean32 isEnabled) override
	  {
		  if (index < 0 || index >= MAX_LIGHTS)
		  {
			  return;
		  }

		  if (isEnabled && LengthSq(lights[index].direction) == 0)
		  {
			  // The slot holds no light
			  return;
		  }

		  lightDescs[index].isEnabled = isEnabled ? 1 : 0;
	  }

	  void SetLightPriority(int32 index, int32 priority) override
	  {
		  if (index >= 0 && index < MAX_LIGHTS)
		  {
			  lightDescs[index].priority = priority;
		  }
	  }

	  void SetLightShadows(int32 index, boolean32 castsShadows) override
	  {
		  if (index >= 0 && index < MAX_LIGHTS)
		  {
			  lightDescs[index].castsShadows = castsShadows ? 1 : 0;
		  }
	  }

	  void SetLightFogIntensity(int32 index, float intensity) override
	  {
		  if (index >= 0 && index < MAX_LIGHTS)
		  {
			  lightDescs[index].fogIntensity = intensity > 0.0f ? intensity : 0.0f;
		  }
	  }

	  int32 LightCapacity() override
	  {
		  return MAX_LIGHTS;
	  }

      void Free() override
      {
         delete this;
      }

      ISceneBuilderSupervisor& Builder() override
      {
         return *this;
      }

	  void AdvanceAnimations(Seconds dt) override
	  {
		  if (paletteProvider)
		  {
			  paletteProvider->Update(dt);
		  }

		  auto& poses = rigs.Poses();
		  // auto& skeles = rigs.Skeles();

		  for (auto id : dynamics)
		  {
			  auto skeletonComponent = API::ForISkeletonComponent::Get(id);
			  auto animationComponent = API::ForIAnimationComponent::Get(id);
			  if (skeletonComponent && animationComponent)
			  {
				  auto* skele = skeletonComponent->Skeleton();
				  if (skele)
				  {
					  AnimationAdvanceArgs args
					  {
						  *skele,
						  poses,
						  dt
					  };
					  animationComponent->Advance(args);
				  }
			  }
		  }
	  }

      void Clear() override
      {
         entities.clear();
		 debugEntities.clear();
		 dynamics.clear();
		 statics.clear();
      }

      void AddStatics(ID_ENTITY id) override
      { 
		  if (!id)
		  {
			  Throw(0, "Scene.AddStatics: id was zero/invalid");
		  }
          entities.push_back(id);
		  statics.push_back(id);
      }

	  void AddDebugObject(ID_ENTITY id) override
	  {
		  if (!id)
		  {
			  Throw(0, "Scene.AddDebugMeshes: id was zero/invalid");
		  }
		  debugEntities.push_back(id);
	  }

	  void AddDynamicObject(ID_ENTITY id) override
	  {
		  if (!id)
		  {
			  Throw(0, "Scene.AddDynamicObject: id was zero/invalid");
		  }
		  entities.push_back(id);
		  dynamics.push_back(id);
	  }

	  void SetBonePaletteProvider(IBonePaletteProvider* provider) override
	  {
		  paletteProvider = provider;
	  }

	  void OnGuiResize(Vec2i) override
	  {

	  }

      void RenderGui(IGuiRenderContext&) override
      {
      }

      void RenderAndFlushDrawQueue(ID_SYS_MESH meshId, IRenderContext& rc)
      {
         if (drawQueue.empty()) return;
         rc.Draw(meshId, &drawQueue[0], (uint32)drawQueue.size());
         drawQueue.clear();
      }

	  void RenderAndFlushDrawQueue_NoTexture(ID_SYS_MESH meshId, IRenderContext& rc)
	  {
		  if (drawQueue.empty()) return;
		  rc.Draw(meshId, &drawQueue[0], (uint32)drawQueue.size());
		  drawQueue.clear();
	  }

	  // Appends the matrix for the bone, followed by the matrices of its descendants, to the palette
	  void AddBoneMatrix(cr_m4x4 parentMatrix, IBone& bone)
	  {
		  if (palette.size() >= BoneMatrices::BONE_MATRIX_CAPACITY)
		  {
			  BonePath bp;
			  bone.GetFullName(bp);
			  Throw(0, "Too many bones in bone: %s", bp.text);
		  }

		  Matrix4x4 boneMatrix = parentMatrix * bone.GetMatrix();
		  palette.push_back(boneMatrix);

		  for (auto* child : bone)
		  {
			  AddBoneMatrix(boneMatrix, *child);
		  }
	  }

	  void RenderEntities_InternalStatic(IRenderContext& r)
	  {
		  // Where some statics have a series bodies that share the same mesh, we want to render them as a batch using instancing.
		  for (auto i : statics)
		  {
			  auto body = API::ForIBodyComponent::Get(i);
			  if (!body)
			  {
				  Throw(0, "Scene: Unexpected missing entity with id #%llX", i.Value());
			  }

			  if (body->Mesh())
			  {
				  ObjectInstance instance{ body->Model(), body->Scale(), body->GetEmissive(), RGBA(0, 0, 0, 0) };
				  drawQueue.push_back(instance);
				  RenderAndFlushDrawQueue(body->Mesh(), r);
			  }
		  }
	  }

	  void RenderEntities_InternalDynamic(IRenderContext& r)
	  {
		  ID_SYS_MESH meshId;

		  for (auto i : debugEntities)
		  {
			  AddDebugBones(i, r, *debugTesselator);
		  }

		  for (auto i : dynamics)
		  {
			  auto body = API::ForIBodyComponent::Get(i);
			  if (!body)
			  {
				  Throw(0, "Scene: Unexpected missing entity with id #%lld", i.Value());
			  }

			  auto skeletonComponent = API::ForISkeletonComponent::Get(i);
			 
			  auto* skeleton = skeletonComponent ? skeletonComponent->Skeleton() : nullptr;

			  if (body->Mesh() != meshId)
			  {
				  RenderAndFlushDrawQueue(meshId, r);
				  meshId = body->Mesh();
			  }

			  // Entities without a skeleton component may have a palette from elsewhere, such as a doll
			  const Matrix4x4* providedPalette = nullptr;
			  uint32 nProvidedMatrices = 0;
			  bool hasProvidedPalette = !skeleton && paletteProvider && paletteProvider->TryGetBonePalette(i, OUT providedPalette, OUT nProvidedMatrices);

			  if (hasProvidedPalette)
			  {
				  if (nProvidedMatrices > BoneMatrices::BONE_MATRIX_CAPACITY)
				  {
					  Throw(0, "Scene: the bone palette provider gave %u matrices to entity #%lld. The maximum is %u", nProvidedMatrices, i.Value(), (uint32) BoneMatrices::BONE_MATRIX_CAPACITY);
				  }

				  // Anything queued was queued for an earlier palette
				  RenderAndFlushDrawQueue(meshId, r);
				  meshId = body->Mesh();
			  }

			  ObjectInstance instance{ body->Model(), Vec3 {1.0f, 1.0f, 1.0f}, body->GetEmissive(), RGBA(0, 0, 0, 0) };
			  drawQueue.push_back(instance);

			  if (hasProvidedPalette)
			  {
				  r.SetBonePalette(providedPalette, nProvidedMatrices);
				  RenderAndFlushDrawQueue(meshId, r);
				  meshId = ID_SYS_MESH::Invalid();
			  }
			  else if (skeleton)
			  {
				  auto* root = skeleton->Root();
				  if (root)
				  {
					  palette.clear();
					  for (auto* child : *root)
					  {
						  AddBoneMatrix(root->GetMatrix(), *child);
					  }

					  // The palette is uploaded immediately, so it has to be set after the previous entity's draw and before this entity's draw
					  r.SetBonePalette(palette.data(), (uint32) palette.size());
				  }
				  RenderAndFlushDrawQueue(meshId, r);
				  meshId = ID_SYS_MESH::Invalid();
			  }
		  }

		  RenderAndFlushDrawQueue(meshId, r);
	  }

	  void RenderEntities_InternalAnyPhase(IRenderContext& r, EShadowCasterFilter filter)
	  {
		  drawQueue.clear();

		  if (filter == EShadowCasterFilter::UnskinnedCastersOnly)
		  {
			  RenderEntities_InternalStatic(r);
		  }
		  else
		  {
			  RenderEntities_InternalDynamic(r);
		  }
	  }

      void RenderObjects(IRenderContext& rc, EShadowCasterFilter filter) override
      {
		  debugTesselator->Clear();

		  if (populator)
		  {
			  populator->PopulateScene(*this);
		  }

		  RenderEntities_InternalAnyPhase(rc, filter);
      }

      RGBA GetClearColour() const override
      {
         return clearColour;
      }
   };
}

namespace Rococo
{
   namespace Graphics
   {
      ISceneSupervisor* CreateScene(IECS& ecs, ICameraSupervisor& camera, IRigs& rigs)
      {
         return new Scene(ecs, camera, rigs);
      }
   }
}