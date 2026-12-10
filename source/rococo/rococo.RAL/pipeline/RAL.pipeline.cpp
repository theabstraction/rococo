#include <rococo.types.h>

// #define RAL_PIPELINE_API ROCOCO_API_EXPORT

#include <RAL/ral.h>
#include <RAL/RAL.pipeline.h>
#include <rococo.renderer.types.h>
#include <rococo.renderer.h>
#include <rococo.renderer.textures.h>
#include <rococo.maths.h>
#include <rococo.time.h>
#include <rococo.visitors.h>
#include <rococo.reflector.h>
#include <rococo.subsystems.h>
#include <vector>

using namespace Rococo;
using namespace Rococo::Reflection;
using namespace Rococo::Graphics;
using namespace Rococo::Graphics::Samplers;

namespace Rococo::RAL::Anon
{
	// The scene of a face of the reflection cube. It has the camera of the face, and its objects are those the reflection source draws for the face. The rest is the view's scene
	struct ReflectionFaceScene : IScene
	{
		IScene* viewScene = nullptr;
		IReflectionSource* source = nullptr;
		ReflectionFaceCamera face;

		RGBA GetClearColour() const override
		{
			return viewScene->GetClearColour();
		}

		void OnGuiResize(Vec2i) override
		{
		}

		void RenderGui(IGuiRenderContext&) override
		{
		}

		void GetCamera(Matrix4x4& worldToScreen, Matrix4x4& worldToCamera, Matrix4x4& proj, Vec4& eye, Vec4& viewDir) override
		{
			worldToScreen = face.worldToScreen;
			worldToCamera = face.worldToCamera;
			proj = face.cameraToScreen;
			eye = Vec4::FromVec3(face.eye, 1.0f);
			viewDir = Vec4::FromVec3(face.forward, 0.0f);
		}

		ID_CUBE_TEXTURE GetEnvironmentMap() const override
		{
			return viewScene->GetEnvironmentMap();
		}

		ID_CUBE_TEXTURE GetSkyboxCubeId() const override
		{
			return viewScene->GetSkyboxCubeId();
		}

		void RenderObjects(IRenderContext& rc, EShadowCasterFilter filter) override
		{
			source->RenderReflectionObjects(face, rc, filter);
		}

		Lights GetLights() const override
		{
			return viewScene->GetLights();
		}

		void RenderShadowPass(const DepthRenderData&, IRenderContext&, EShadowCasterFilter) override
		{
			// The reflection renderer renders no shadow map
		}
	};

	struct RALPipeline: IPipelineSupervisor, IRenderPhases, ISubsystem, IReflectionTarget
	{
		IRAL& ral;
		IRenderStates& renderStates;

		AutoFree<IParticlesSupervisor> particles;
		AutoFree<IGui3DSupervisor> gui3D;
		AutoFree<IRAL_LightCones> lightCones;
		AutoFree<IRAL_Skybox> skybox;
		AutoFree<IRAL_3D_Object_RendererSupervisor> objectRenderer;
		AutoFree<IRAL_BoneStateBufferSupervisor> boneBuffer;

		AutoFree<IRALConstantDataBuffer> globalStateBuffer;
		AutoFree<IRALConstantDataBuffer> sunlightStateBuffer;
		AutoFree<IRALConstantDataBuffer> ambientBuffer;

		GlobalState currentGlobalState;

		Graphics::RenderOutputTargets outputTargets;

		Time::Timer guiRenderTimer = "guiRenderTimer";
		Time::Timer plasmaRenderTimer = "plasmaRenderTimer";
		Time::Timer gpuParticleTimer = "gpuParticleTimer";
		Time::Timer postProcessTimer = "postProcessTimer";
		Time::Timer objectRenderTimer = "objectRenderTimer";
		Time::Timer objectRendererInitTime = "objectRendererInitTime";

		ID_TEXTURE noisePermutationTextureId;
		ID_TEXTURE noiseGradientTextureId;

		// The dynamic reflection cube, see ReflectionCubeSettings and IReflectionSource. The reflection renderer is created when the cube is first rendered
		AutoFree<IRAL_3D_Object_RendererSupervisor> reflectionRenderer;
		ReflectionCubeSettings reflectionSettings;
		IReflectionSource* reflectionSource = nullptr;
		CubeRenderTarget reflectionCube;
		ReflectionFaceScene reflectionScene;
		int64 reflectionFrameIndex = 0;

		// The fluid surfaces, see FluidSettings. The constants go to the shaders in GlobalState, with the time since the pipeline was created
		FluidSettings fluidSettings;
		FluidConstants fluidConstants;
		Time::ticks startTicks = Time::TickCount();
		uint32 reflectionFacesRendered = 0; // Bit i is set once face i of reflectionCube has been rendered. The cube is reflected once all six are
		Time::Timer reflectionRenderTimer = "reflectionRenderTimer";

		// The renderer that DrawViaObjectRenderer draws with. It is the reflection renderer while the faces of the reflection cube are rendered
		IRAL_3D_Object_Renderer* activeObjectRenderer = nullptr;

		RALPipeline(IRenderStates& _renderStates, IRAL& _ral): 
			renderStates(_renderStates), ral(_ral)
		{
			globalStateBuffer = ral.CreateConstantBuffer(sizeof GlobalState, 1);
			sunlightStateBuffer = ral.CreateConstantBuffer(sizeof Vec4, 1);
			ambientBuffer = ral.CreateConstantBuffer(sizeof AmbientData, 1);
			Maths::Fluid::GetConstants(fluidSettings, OUT fluidConstants);

			SetSamplerDefaults();

			particles = CreateParticleSystem(_ral, _renderStates);
			lightCones = CreateLightCones(_ral, _renderStates, *this);
			skybox = CreateRALSkybox(_ral, _renderStates);
			gui3D = CreateGui3D(_ral, _renderStates, *this);
			TIME_FUNCTION_CALL(objectRendererInitTime, objectRenderer = CreateRAL_3D_Object_G_Buffer_Renderer(_ral, _renderStates, *this, *this));
			boneBuffer = CreateRALBoneStateBuffer(_ral, _renderStates);
			activeObjectRenderer = objectRenderer;

			// Comment out InitResources(1) to force some initialization during the first frame. This allows initialization to be profiles in graphics debuggers.
		//	InitResources(1);
		}

		IReflectionVisitation* Visitation() override
		{
			return nullptr;
		}

		Rococo::Graphics::IGui3D& Gui3D() override
		{
			return *gui3D;
		}

		Rococo::Graphics::IParticles& Particles() override
		{
			return *particles;
		}

		void Free() override
		{
			delete this;
		}

		~RALPipeline()
		{
			ReleaseReflectionCube();
		}

		void ReleaseReflectionCube()
		{
			if (reflectionCube.cube)
			{
				objectRenderer->SetReflectionMap(ID_CUBE_TEXTURE::Invalid());
				ral.RALTextures().ReleaseCubeRenderTarget(reflectionCube);
				reflectionCube = CubeRenderTarget();
			}

			reflectionFacesRendered = 0;
		}

		void SetReflectionCube(const ReflectionCubeSettings& settings) override
		{
			ReflectionCubeSettings s = settings;
			Maths::ReflectionCube::ClampSettings(IN OUT s);

			if (!s.isEnabled || s.faceSpan != reflectionCube.faceSpan || s.isMipChainEnabled != reflectionCube.hasMips)
			{
				ReleaseReflectionCube();
			}

			reflectionSettings = s;
		}

		ReflectionCubeSettings GetReflectionCube() const override
		{
			return reflectionSettings;
		}

		void SetFluid(const FluidSettings& settings) override
		{
			fluidSettings = settings;
			Maths::Fluid::ClampSettings(IN OUT fluidSettings);
			Maths::Fluid::GetConstants(fluidSettings, OUT fluidConstants);
		}

		FluidSettings GetFluid() const override
		{
			return fluidSettings;
		}

		void SetReflectionSource(IReflectionSource* source) override
		{
			if (source != reflectionSource)
			{
				// The faces of the old source are not those of the new one
				reflectionFacesRendered = 0;
				objectRenderer->SetReflectionMap(ID_CUBE_TEXTURE::Invalid());
			}

			reflectionSource = source;
		}

		// Renders the faces of the reflection cube due this frame, then has the object renderer reflect the cube if all six faces have been rendered. Each face is a G-buffer pass, sky box and final pass,
		// without shadows, AO, fog or post processing, at the span of a face, of the objects the reflection source draws for it
		void RenderReflectionCube(const GuiMetrics& metrics, IScene& scene)
		{
			if (!reflectionSettings.isEnabled || !reflectionSource)
			{
				objectRenderer->SetReflectionMap(ID_CUBE_TEXTURE::Invalid());
				return;
			}

			int32 faces[Maths::ReflectionCube::FACE_COUNT];
			int32 nFaces = Maths::ReflectionCube::GetFacesToDraw(reflectionFrameIndex++, reflectionSettings.facesPerFrame, reflectionSettings.framesPerUpdate, OUT faces);

			Vec3 origin;
			if (nFaces > 0 && reflectionSource->TryGetReflectionOrigin(OUT origin))
			{
				if (!reflectionCube.cube)
				{
					reflectionCube = ral.RALTextures().CreateCubeRenderTarget("ReflectionCube", reflectionSettings.faceSpan, reflectionSettings.isMipChainEnabled);
					reflectionFacesRendered = 0;
				}

				if (!reflectionRenderer)
				{
					reflectionRenderer = CreateRAL_3D_Object_Reflection_Renderer(ral, renderStates, *this, *this);
				}

				// The cube must not be bound to a shader while its faces are render targets
				objectRenderer->SetReflectionMap(ID_CUBE_TEXTURE::Invalid());

				GuiMetrics faceMetrics = metrics;
				faceMetrics.screenSpan = { reflectionCube.faceSpan, reflectionCube.faceSpan };

				reflectionScene.viewScene = &scene;
				reflectionScene.source = reflectionSource;

				activeObjectRenderer = reflectionRenderer;

				try
				{
					for (int32 i = 0; i < nFaces; i++)
					{
						int32 faceIndex = faces[i];
						Maths::ReflectionCube::GetFaceCamera(faceIndex, origin, reflectionSettings.nearPlane, reflectionSettings.farPlane, OUT reflectionScene.face);

						RenderOutputTargets faceTargets;
						faceTargets.renderTarget = reflectionCube.faces[faceIndex];
						faceTargets.depthTarget = reflectionCube.depth;

						ral.ExpandViewportToEntireSpan(faceMetrics.screenSpan);
						renderStates.SetAndClearCurrentRenderBuffers(scene.GetClearColour(), faceTargets);
						UpdateGlobalState(faceMetrics, reflectionScene);
						renderStates.ResetSamplersToDefaults();
						renderStates.AssignGuiShaderResources();
						InitResources(metrics.frameIndex);

						reflectionRenderer->Render3DObjects(reflectionScene, faceTargets, *skybox);

						reflectionFacesRendered |= 1u << faceIndex;
					}
				}
				catch (...)
				{
					activeObjectRenderer = objectRenderer;
					throw;
				}

				activeObjectRenderer = objectRenderer;

				if (reflectionCube.hasMips)
				{
					ral.RALTextures().GenerateCubeMips(reflectionCube);
				}
			}

			constexpr uint32 ALL_FACES = (1u << Maths::ReflectionCube::FACE_COUNT) - 1;
			objectRenderer->SetReflectionMap(reflectionFacesRendered == ALL_FACES ? reflectionCube.cube : ID_CUBE_TEXTURE::Invalid());
		}

		void InitResources(int64 frameIndex)
		{
			// We init some stuff here, between Present calls, to allow graphics debuggers analyis of initialization calls as part of the frame capture.
			if (frameIndex > 0 && !noisePermutationTextureId)
			{
				noisePermutationTextureId = RAL::GeneratePermuationTexture(ral);
				noiseGradientTextureId = RAL::GenerateGradientTexture(ral);
			}
			
			if (noisePermutationTextureId) ral.RALTextures().AssignToPS(TXUNIT_NOISE_PERMUTATION, noisePermutationTextureId);
			if (noiseGradientTextureId) ral.RALTextures().AssignToPS(TXUNIT_NOISE_GRADIENT_LOOKUP, noiseGradientTextureId);
		}

		void SetSamplerDefaults()
		{
			RGBA red{ 1.0f, 0, 0, 1.0f };
			RGBA transparent{ 0.0f, 0, 0, 0.0f };
			renderStates.SetSamplerDefaults(TXUNIT_FONT, Filter::Linear, AddressMode::Border, AddressMode::Border, AddressMode::Border, red);
			renderStates.SetSamplerDefaults(TXUNIT_SHADOW, Filter::Linear, AddressMode::Border, AddressMode::Border, AddressMode::Border, red);
			renderStates.SetSamplerDefaults(TXUNIT_ENV_MAP, Filter::Anisotropic, AddressMode::Wrap, AddressMode::Wrap, AddressMode::Wrap, red);
			renderStates.SetSamplerDefaults(TXUNIT_SELECT, Filter::Linear, AddressMode::Wrap, AddressMode::Wrap, AddressMode::Wrap, red);
			renderStates.SetSamplerDefaults(TXUNIT_MATERIALS_COLOUR, Filter::Linear, AddressMode::Wrap, AddressMode::Wrap, AddressMode::Wrap, red);
			renderStates.SetSamplerDefaults(TXUNIT_SPRITES, Filter::Point, AddressMode::Border, AddressMode::Border, AddressMode::Border, red);
			renderStates.SetSamplerDefaults(TXUNIT_GENERIC_TXARRAY, Filter::Point, AddressMode::Border, AddressMode::Border, AddressMode::Border, transparent);
			renderStates.SetSamplerDefaults(TXUNIT_NOISE_PERMUTATION, Filter::Point, AddressMode::Wrap, AddressMode::Wrap, AddressMode::Clamp, RGBA(0, 0, 0, 1.0f));
			renderStates.SetSamplerDefaults(TXUNIT_NOISE_GRADIENT_LOOKUP, Filter::Point, AddressMode::Wrap, AddressMode::Clamp, AddressMode::Clamp, RGBA(0, 0, 0, 1.0f));
			renderStates.SetSamplerDefaults(TXUNIT_MATERIALS_NORMAL, Filter::Linear, AddressMode::Wrap, AddressMode::Wrap, AddressMode::Wrap, red);

			// The bloom and tonemap passes filter their inputs bilinearly and must not wrap or read a border at the edges of the screen
			renderStates.SetSamplerDefaults(SAMPLER_INDEX_POST_PROCESS, Filter::Linear, AddressMode::Clamp, AddressMode::Clamp, AddressMode::Clamp, transparent);
		}

		void AssignGlobalStateBufferToShaders()
		{
			globalStateBuffer->AssignToGS(CBUFFER_INDEX_GLOBAL_STATE);
			globalStateBuffer->AssignToPS(CBUFFER_INDEX_GLOBAL_STATE);
			globalStateBuffer->AssignToVS(CBUFFER_INDEX_GLOBAL_STATE);
		}

		void AssignAmbientLightToShaders(const Rococo::Graphics::LightConstantBuffer& ambientLight)
		{
			AmbientData ad;
			ad.localLight = ambientLight.ambient;
			ad.fogConstant = ambientLight.fogConstant;
			ambientBuffer->CopyDataToBuffer(&ad, sizeof ad);
			ambientBuffer->AssignToPS(CBUFFER_INDEX_AMBIENT_LIGHT);
		}

		void UpdateGlobalState(const GuiMetrics& metrics, IScene& scene)
		{
			GlobalState g;
			scene.GetCamera(g.worldMatrixAndProj, g.worldMatrix, g.projMatrix, g.eye, g.viewDir);

			float aspectRatio = metrics.screenSpan.y / (float)metrics.screenSpan.x;
			g.aspect = { aspectRatio,0,0,0 };
			g.guiScale = renderStates.Gui().GetGuiScale();

			g.time = { Maths::Fluid::WrapShaderTime((double)(Time::TickCount() - startTicks) / (double)Time::TickHz()), 0, 0, 0 };
			g.fluid = fluidConstants;

			globalStateBuffer->CopyDataToBuffer(&g, sizeof g);

			currentGlobalState = g;

			AssignGlobalStateBufferToShaders();
			UpdateSunlight();
		}

		void UpdateSunlight()
		{
			// Used in landscape.ps
			Vec4 sunlight = { Sin(45_degrees), 0, Cos(45_degrees), 0 };
			sunlightStateBuffer->CopyDataToBuffer(&sunlight, sizeof sunlight);
			sunlightStateBuffer->AssignToGS(CBUFFER_INDEX_SUNLIGHT);
			sunlightStateBuffer->AssignToPS(CBUFFER_INDEX_SUNLIGHT);
			sunlightStateBuffer->AssignToVS(CBUFFER_INDEX_SUNLIGHT);
		}

		void DrawViaObjectRenderer(RALMeshBuffer& m, const ObjectInstance* instances, uint32 nInstances) override
		{
			activeObjectRenderer->Draw(m, instances, nInstances);
		}

		void RenderIlluminatedEntites(IScene& scene)
		{
			renderStates.UseObjectRasterizer();

			scene.RenderObjects(ral.RenderContext(), EShadowCasterFilter::UnskinnedCastersOnly);
			scene.RenderObjects(ral.RenderContext(), EShadowCasterFilter::SkinnedCastersOnly);

			gui3D->Render3DGui();
			particles->RenderFogWithSpotlight();
		}

		void RenderAmbientPhase(IScene& scene, const LightConstantBuffer& ambientLight) override
		{
			AssignAmbientLightToShaders(ambientLight);
			RenderIlluminatedEntites(scene);
		}

		void RenderToGBuffers(Rococo::Graphics::IScene& scene)
		{
			renderStates.UseObjectRasterizer();



			scene.RenderObjects(ral.RenderContext(), EShadowCasterFilter::UnskinnedCastersOnly);
			scene.RenderObjects(ral.RenderContext(), EShadowCasterFilter::SkinnedCastersOnly);

			gui3D->Render3DGui();
		}

		void RenderSpotlightPhase(IScene& scene)
		{
			RenderIlluminatedEntites(scene);
		}

		bool IsRenderingToWindow() const
		{
			return !outputTargets.renderTarget;
		}

		// Entry point for rendering
		void RenderLayers(const Rococo::Graphics::GuiMetrics& metrics, Rococo::Graphics::IScene& scene) override
		{
			outputTargets.depthTarget = ral.GetWindowDepthBufferId();

			ID_CUBE_TEXTURE envId = scene.GetEnvironmentMap();
			ral.SetEnvironmentMap(envId);

			TIME_FUNCTION_CALL(reflectionRenderTimer, RenderReflectionCube(metrics, scene));

			TextureDesc desc;
			ral.RALTextures().TryGetTextureDesc(OUT desc, outputTargets.depthTarget);

			ral.ExpandViewportToEntireSpan({ (int)desc.width, (int)desc.height });

			renderStates.SetAndClearCurrentRenderBuffers(scene.GetClearColour(), outputTargets);

			UpdateGlobalState(metrics, scene);

			renderStates.ResetSamplersToDefaults();
			renderStates.AssignGuiShaderResources();

			InitResources(metrics.frameIndex);

			TIME_FUNCTION_CALL(objectRenderTimer, objectRenderer->Render3DObjects(scene, outputTargets, *skybox));

			renderStates.AssignGuiShaderResources();
			renderStates.ResetSamplersToDefaults();

			lightCones->DrawLightCones(scene);

			TIME_FUNCTION_CALL(plasmaRenderTimer, particles->RenderPlasma());

			// The GPU particles: emitted, simulated and drawn into the HDR target, softened against and bouncing off the G-buffer of the frame. See IGPUParticles in rococo.renderer.h
			renderStates.DisableWritesOnDepthState();
			renderStates.UseParticleRasterizer();
			TIME_FUNCTION_CALL(gpuParticleTimer, ral.RenderGPUParticles(objectRenderer->GetSceneGBuffers(), currentGlobalState.worldMatrixAndProj));

			// The light cones, plasma and GPU particles were drawn into the HDR target of the object renderer, if it has one. This blooms and tonemaps it into the output targets, which it leaves bound for the GUI
			TIME_FUNCTION_CALL(postProcessTimer, objectRenderer->RenderPostProcessing(outputTargets));

			if (IsRenderingToWindow())
			{
				TIME_FUNCTION_CALL(guiRenderTimer, renderStates.Gui().RenderGui(scene, metrics));
			}
		}

		void ShowVenue(IMathsVisitor& visitor)
		{
			objectRenderer->ShowVenue(visitor);

			const auto& r = reflectionSettings;
			visitor.ShowString("Reflection cube", "%s%s. %d x %d faces%s, %d face(s) every %d frame(s). Planes %g to %g. Faces rendered 0x%X", r.isEnabled ? "On" : "Off", reflectionSource ? "" : " (no source)",
				r.faceSpan, r.faceSpan, r.isMipChainEnabled ? " with mips" : "", r.facesPerFrame, r.framesPerUpdate, r.nearPlane, r.farPlane, reflectionFacesRendered);
		}

		void SetBonePalette(const Matrix4x4* matrices, uint32 count) override
		{
			boneBuffer->SetBonePalette(matrices, count);
		}

		void SetAmbientOcclusion(const AmbientOcclusionSettings& settings) override
		{
			objectRenderer->SetAmbientOcclusion(settings);
		}

		AmbientOcclusionSettings GetAmbientOcclusion() const override
		{
			return objectRenderer->GetAmbientOcclusion();
		}

		void SetPostProcessing(const PostProcessSettings& settings) override
		{
			objectRenderer->SetPostProcessing(settings);
		}

		PostProcessSettings GetPostProcessing() const override
		{
			return objectRenderer->GetPostProcessing();
		}

		void SetLighting(const LightingSettings& settings) override
		{
			objectRenderer->SetLighting(settings);
		}

		LightingSettings GetLighting() const override
		{
			return objectRenderer->GetLighting();
		}

		void SetFog(const FogSettings& settings) override
		{
			objectRenderer->SetFog(settings);
		}

		FogSettings GetFog() const override
		{
			return objectRenderer->GetFog();
		}

		void SetAntiAliasing(const AntiAliasingSettings& settings) override
		{
			objectRenderer->SetAntiAliasing(settings);
		}

		AntiAliasingSettings GetAntiAliasing() const override
		{
			return objectRenderer->GetAntiAliasing();
		}

		void SetRenderScale(const RenderScaleSettings& settings) override
		{
			objectRenderer->SetRenderScale(settings);
		}

		RenderScaleSettings GetRenderScale() const override
		{
			return objectRenderer->GetRenderScale();
		}

		void SetShadows(const ShadowSettings& settings) override
		{
			objectRenderer->SetShadows(settings);
		}

		ShadowSettings GetShadows() const override
		{
			return objectRenderer->GetShadows();
		}

		void RegisterSubsystem(ISubsystemMonitor&, ID_SUBSYSTEM) override
		{
			
		}

		cstr SubsystemName() const override
		{
			return "RALPipeline";
		}

		IReflectionTarget* ReflectionTarget() override
		{
			return this;
		}

		void Visit(IReflectionVisitor&) override
		{

		}
	};
}

namespace Rococo::RAL
{
	RAL_PIPELINE_API IPipelineSupervisor* CreatePipeline(IRenderStates& renderStates, IRAL& ral)
	{
		return new Anon::RALPipeline(renderStates, ral);
	}

	RAL_PIPELINE_API const VertexElement* GetObjectVertexElements()
	{
		static const VertexElement objectVertexElements[] =
		{
			// struct VertexElement	{ cstr SemanticName; uint32 semanticIndex; VertexElementFormat format; uint32 slot;	};
			VertexElement { "position", 0, VertexElementFormat::Float3, 0 },
			VertexElement { "normal",   0, VertexElementFormat::Float3, 0 },
			VertexElement { "texcoord", 0, VertexElementFormat::Float2, 0 },
			VertexElement { "color",	0, VertexElementFormat::RGBA8U, 0 },
			VertexElement { "texcoord",	1, VertexElementFormat::Float2, 0 },
			VertexElement { nullptr,    0 ,VertexElementFormat::Float3, 0 }
		};

		return objectVertexElements;
	}
}