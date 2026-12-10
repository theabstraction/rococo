// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Tests of the null renderer: the command line and API resolution of the frame count, the null window, the resources, the present sequence,
// the frame limit, the GUI text spans, the GPU particle checks and the settings. Run with -mplat-host to also run mplat in process with the null renderer:
// the host asks for 3 frames through MPlatStartupOptions, so it expects 3 frames, or N when -frames:N is on the command line, and an exit code of 0
#include <rococo.mplat.dynamic.inl>
#include <rococo.mplat.startup.h>
#include <rococo.null.renderer.h>
#include <rococo.win32.rendering.h>
#include <rococo.renderer.h>
#include <rococo.renderer.textures.h>
#include <rococo.fonts.h>
#include <rococo.fonts.hq.h>
#include <rococo.io.h>
#include <rococo.os.h>
#include <rococo.strings.h>
#include <RAL/RAL.h>
#include <vector>
#include <functional>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

using namespace Rococo;
using namespace Rococo::Strings;
using namespace Rococo::Graphics;
using namespace Rococo::Graphics::NullRenderer;

namespace
{
	int failures = 0;
	int checks = 0;

	void Check(bool condition, cstr expression, cstr file, int line)
	{
		checks++;
		if (!condition)
		{
			failures++;
			printf("FAILED: %s at %s(%d)\n", expression, file, line);
		}
	}

#define VALIDATE(x) Check((x), #x, __FILE__, __LINE__)

	template<class LAMBDA> bool Throws(LAMBDA lambda)
	{
		try
		{
			lambda();
		}
		catch (IException&)
		{
			return true;
		}
		return false;
	}

	struct TestLogger : IGraphicsLogger
	{
		void Log(cstr message, ...) override
		{
			UNUSED(message);
		}

		void OnMessageException(IException& ex, uint32 uMsg) override
		{
			printf("Window message %u threw: %s\n", uMsg, ex.Message());
		}

		void Free() override
		{
		}
	};

	struct TestWindowEvents : IWindowEventHandler
	{
		int resizes = 0;
		Vec2i lastSpan{ 0,0 };

		void OnPostResize(bool isFullscreen, Vec2i span) override
		{
			UNUSED(isFullscreen);
			resizes++;
			lastSpan = span;
		}
	};

	WindowSpec MakeWindowSpec(int32 width, int32 height)
	{
		WindowSpec ws;
		memset(&ws, 0, sizeof(ws));
		ws.style = WS_OVERLAPPEDWINDOW | WS_VISIBLE;
		ws.X = 0;
		ws.Y = 0;
		ws.Width = width;
		ws.Height = height;
		ws.hInstance = GetModuleHandleA(nullptr);
		ws.minSpan = { 0,0 };
		return ws;
	}

	int CountQuitMessages()
	{
		int quits = 0;
		MSG msg;
		while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE))
		{
			if (msg.message == WM_QUIT)
			{
				quits++;
				continue;
			}
			TranslateMessage(&msg);
			DispatchMessageA(&msg);
		}
		return quits;
	}

	// What the tests share: the installation, the factory and the null main window
	struct TestRig
	{
		AutoFree<IO::IOSSupervisor> os;
		AutoFree<IO::IInstallationSupervisor> installation;
		TestLogger logger;
		TestWindowEvents windowEvents;
		AutoFree<INullGraphicsWindowFactory> factory;
		AutoFree<IGraphicsWindow> window;

		TestRig(int32 maxFrames, Vec2i screenSpan = { 0,0 })
		{
			os = IO::GetIOS();
			installation = CreateInstallation(L"content.indicator.txt", *os);

			FactorySpec factorySpec;
			factorySpec.hResourceInstance = GetModuleHandleA(nullptr);

			NullRendererSpec nullSpec;
			nullSpec.maxFrames = maxFrames;
			nullSpec.screenSpan = screenSpan;
			nullSpec.logResources = true;
			factory = CreateNullGraphicsWindowFactory(*installation, logger, factorySpec, nullSpec);

			WindowSpec ws = MakeWindowSpec(800, 600);
			window = factory->Factory().CreateGraphicsWindow(windowEvents, ws, true);
			window->MakeRenderTarget();
		}

		~TestRig()
		{
			window = nullptr;
			factory = nullptr;
			int quits = CountQuitMessages(); // Remove any WM_QUIT the rig posted, so the next test starts clean
			UNUSED(quits);
		}

		IRenderer& Renderer() { return window->Renderer(); }
		const NullRendererCounters& Counters() { return factory->Stats().Counters(); }
	};

	ObjectVertex MakeVertex(float x, float y)
	{
		ObjectVertex v;
		memset(&v, 0, sizeof(v));
		v.position = { x, y, 0 };
		v.normal = { 0, 0, 1 };
		return v;
	}

	// A scene that records the order of the renderer's calls
	struct RecordingScene : IScene
	{
		std::vector<HString> calls;
		LightConstantBuffer light;
		uint32 lightCount = 0;
		ID_SYS_MESH meshId;
		int drawsPerPass = 1;
		Vec2i lastResize{ 0,0 };
		std::vector<std::function<void(IGuiRenderContext&)>> guiActions;

		RecordingScene()
		{
			memset(&light, 0, sizeof(light));
			light.direction = { 0, 0, -1, 0 };
		}

		RGBA GetClearColour() const override
		{
			const_cast<RecordingScene*>(this)->calls.push_back(HString("GetClearColour"));
			return RGBA(0, 0, 0, 1);
		}

		void OnGuiResize(Vec2i screenSpan) override
		{
			lastResize = screenSpan;
			calls.push_back(HString("OnGuiResize"));
		}

		void RenderGui(IGuiRenderContext& grc) override
		{
			calls.push_back(HString("RenderGui"));
			for (auto& action : guiActions)
			{
				action(grc);
			}
		}

		void GetCamera(Matrix4x4& camera, Matrix4x4& world, Matrix4x4& proj, Vec4& eye, Vec4& viewDir) override
		{
			camera = Matrix4x4::Identity();
			world = Matrix4x4::Identity();
			proj = Matrix4x4::Identity();
			eye = { 0,0,0,1 };
			viewDir = { 0,1,0,0 };
			calls.push_back(HString("GetCamera"));
		}

		ID_CUBE_TEXTURE GetEnvironmentMap() const override
		{
			const_cast<RecordingScene*>(this)->calls.push_back(HString("GetEnvironmentMap"));
			return ID_CUBE_TEXTURE::Invalid();
		}

		ID_CUBE_TEXTURE GetSkyboxCubeId() const override
		{
			const_cast<RecordingScene*>(this)->calls.push_back(HString("GetSkyboxCubeId"));
			return ID_CUBE_TEXTURE::Invalid();
		}

		void RenderObjects(IRenderContext& rc, EShadowCasterFilter filter) override
		{
			calls.push_back(HString(filter == EShadowCasterFilter::SkinnedCastersOnly ? "RenderObjects.Skinned" : "RenderObjects.Unskinned"));

			if (meshId && filter == EShadowCasterFilter::UnskinnedCastersOnly)
			{
				ObjectInstance instance;
				memset(&instance, 0, sizeof(instance));
				instance.orientation = Matrix4x4::Identity();
				for (int i = 0; i < drawsPerPass; i++)
				{
					rc.Draw(meshId, &instance, 1);
				}
			}
		}

		Lights GetLights() const override
		{
			const_cast<RecordingScene*>(this)->calls.push_back(HString("GetLights"));
			return Lights{ lightCount > 0 ? &light : nullptr, lightCount, nullptr };
		}

		void RenderShadowPass(const DepthRenderData& drd, IRenderContext& rc, EShadowCasterFilter filter) override
		{
			UNUSED(drd);
			UNUSED(rc);
			calls.push_back(HString(filter == EShadowCasterFilter::SkinnedCastersOnly ? "RenderShadowPass.Skinned" : "RenderShadowPass.Unskinned"));
		}

		HString Joined() const
		{
			AutoFree<IDynamicStringBuilder> dsb = CreateDynamicStringBuilder(256);
			for (size_t i = 0; i < calls.size(); i++)
			{
				if (i > 0) dsb->Builder() << ",";
				dsb->Builder() << calls[i];
			}
			return HString((*dsb->Builder()).buffer);
		}
	};

	struct TextJob : Fonts::IDrawTextJob
	{
		cstr text;

		TextJob(cstr _text) : text(_text) {}

		void OnDraw(Fonts::IGlyphBuilder& builder) override
		{
			builder.SetTextColour(0xFFFFFFFF);
			for (cstr p = text; *p != 0; p++)
			{
				GuiRectf outputRect;
				builder.AppendChar(*p, outputRect);
			}
		}
	};

	struct AsciiGlyphs : Fonts::IArrayFontSet
	{
		void Populate(Fonts::IFontGlyphBuilder& builder) override
		{
			for (int c = 32; c < 127; c++)
			{
				builder.AddGlyph((unsigned char)c);
			}
		}
	};

	struct CountingEmitterSource : IGPUParticleEmitterSource
	{
		int updates = 0;

		void UpdateEmitters(float dt, IGPUParticles& particles) override
		{
			UNUSED(dt);
			updates++;
			GPUParticleEmitter emitter;
			memset(&emitter, 0, sizeof(emitter));
			emitter.emitCount = 10;
			particles.SetEmitter(0, emitter);
		}
	};

	///////////////////////////////////////////////////////////////////////////////////////////////////

	void TestFrameCountResolution()
	{
		NullRendererSpec spec;

		ResolveNullRendererSpec("mhost.exe", 0, false, 1, spec);
		VALIDATE(spec.maxFrames == 1); // Neither the command line nor the API: the default
		VALIDATE(!spec.printReportOnExit);
		VALIDATE(!spec.logResources);

		ResolveNullRendererSpec("mhost.exe", 5, false, 1, spec);
		VALIDATE(spec.maxFrames == 5); // The API

		ResolveNullRendererSpec("mhost.exe -null-renderer -frames:3", 5, false, 1, spec);
		VALIDATE(spec.maxFrames == 3); // The command line overrides the API

		ResolveNullRendererSpec("\"C:\\work\\mhost.exe\" -frames:12 -renderer-report", 0, false, 1, spec);
		VALIDATE(spec.maxFrames == 12);
		VALIDATE(spec.printReportOnExit);

		ResolveNullRendererSpec("mhost.exe -renderer-log", 0, true, 1, spec);
		VALIDATE(spec.printReportOnExit); // The API asks for the report
		VALIDATE(spec.logResources);

		ResolveNullRendererSpec("mhost.exe -renderer-reports x-frames:7", 0, false, 2, spec);
		VALIDATE(spec.maxFrames == 2); // x-frames: is not the -frames: option
		VALIDATE(!spec.printReportOnExit); // -renderer-reports is not -renderer-report

		VALIDATE(Throws([] { NullRendererSpec s; ResolveNullRendererSpec("mhost.exe -frames:0", 0, false, 1, s); }));
		VALIDATE(Throws([] { NullRendererSpec s; ResolveNullRendererSpec("mhost.exe -frames:abc", 0, false, 1, s); }));
		VALIDATE(Throws([] { NullRendererSpec s; ResolveNullRendererSpec("mhost.exe -frames:", 0, false, 1, s); }));
		VALIDATE(Throws([] { NullRendererSpec s; ResolveNullRendererSpec("mhost.exe -frames:3x", 0, false, 1, s); }));
		VALIDATE(Throws([] { NullRendererSpec s; ResolveNullRendererSpec("mhost.exe -frames:999999999999", 0, false, 1, s); }));
	}

	void TestNullWindow()
	{
		TestRig rig(1);

		HWND hWnd = rig.window->Window();
		VALIDATE(hWnd != nullptr);
		VALIDATE(IsWindow(hWnd));
		VALIDATE(!IsWindowVisible(hWnd)); // The null window is never shown, though the spec asked for WS_VISIBLE

		GuiMetrics metrics;
		rig.Renderer().GetGuiMetrics(metrics);
		VALIDATE(metrics.screenSpan.x > 0 && metrics.screenSpan.y > 0);
		VALIDATE(metrics.frameIndex == 0);

		VALIDATE((HWND)rig.Renderer().CurrentWindow() == hWnd);

		size_t modes = rig.Renderer().EnumerateScreenModes([](const ScreenMode& mode) { UNUSED(mode); });
		VALIDATE(modes == 1);

		// Key messages posted to the null window reach GetLastKeyEvent, as WM_INPUT does with DX11
		PostMessageA(hWnd, WM_KEYDOWN, 'A', 0);
		VALIDATE(CountQuitMessages() == 0);
		VALIDATE(rig.window->GetLastKeyEvent().VKey == 'A');
		VALIDATE(!rig.window->GetLastKeyEvent().IsUp());
	}

	void TestFixedScreenSpan()
	{
		TestRig rig(1, { 320, 200 });
		GuiMetrics metrics;
		rig.Renderer().GetGuiMetrics(metrics);
		VALIDATE((metrics.screenSpan == Vec2i{ 320, 200 }));
	}

	void TestMeshes()
	{
		TestRig rig(0);
		auto& meshes = rig.Renderer().Meshes();

		ObjectVertex v[6] = { MakeVertex(0,0), MakeVertex(1,0), MakeVertex(0,1), MakeVertex(1,1), MakeVertex(2,0), MakeVertex(2,1) };
		ID_SYS_MESH a = meshes.CreateTriangleMesh(v, 3, nullptr);
		ID_SYS_MESH b = meshes.CreateTriangleMesh(v, 6, nullptr);
		VALIDATE(a);
		VALIDATE(b);
		VALIDATE(a != b);
		VALIDATE(meshes.GetBuffer(b).numberOfVertices == 6);

		meshes.UpdateMesh(a, v, 6, nullptr);
		VALIDATE(meshes.GetBuffer(a).numberOfVertices == 6);

		RAL::RALMeshSection badSection;
		memset(&badSection, 0, sizeof(badSection));
		badSection.firstVertex = 3;
		badSection.vertexCount = 6; // Past the end of the mesh
		VALIDATE(Throws([&] { meshes.SetMeshSections(a, &badSection, 1); }));

		meshes.DeleteMesh(a);
		VALIDATE(Throws([&] { meshes.GetBuffer(a); }));

		ID_SYS_MESH c = meshes.CreateTriangleMesh(v, 3, nullptr);
		VALIDATE(c != a); // Ids are not reused, so a stale id cannot find a new mesh

		auto& counters = rig.Counters();
		VALIDATE(counters.meshesCreated == 3);
		VALIDATE(counters.meshesUpdated == 1);
		VALIDATE(counters.meshesDeleted == 1);
		VALIDATE(counters.meshesLive == 2);
	}

	void TestTexturesShadersMaterials()
	{
		TestRig rig(0);
		auto& textures = rig.Renderer().Textures();

		ID_TEXTURE rt = textures.CreateRenderTarget("test.target", 256, 128, TextureFormat::F_RGBA_32_BIT);
		VALIDATE(rt);
		VALIDATE(textures.FindTexture("test.target") == rt);
		VALIDATE(!textures.FindTexture("no.such.texture"));

		ID_TEXTURE depth = textures.CreateDepthTarget("test.depth", 64, 64);
		VALIDATE(depth);
		VALIDATE(depth != rt);
		VALIDATE(Throws([&] { textures.ResizeDepthTarget(rt, 32, 32); })); // Not a depth target

		VALIDATE(Throws([&] { auto id = textures.LoadDDSTexture("!no/such/file.dds"); UNUSED(id); }));

		auto& shaders = rig.Renderer().Shaders();
		ID_PIXEL_SHADER ps1 = shaders.CreatePixelShader("!shaders/compiled/gui.ps");
		ID_PIXEL_SHADER ps2 = shaders.CreatePixelShader("!shaders/compiled/gui.ps");
		ID_VERTEX_SHADER vs = shaders.CreateObjectVertexShader("!shaders/compiled/object.vs");
		VALIDATE(ps1 == ps2); // The same ping path is the same shader
		VALIDATE(ps1);
		VALIDATE(vs);
		VALIDATE(shaders.UseShaders(vs, ps1));

		auto& materials = rig.Renderer().Materials();
		MaterialId m1 = materials.GetMaterialId("!textures/test/stone.jpg");
		MaterialId m2 = materials.GetMaterialId("!textures/test/stone.jpg");
		VALIDATE(m1 == m2);
		VALIDATE(materials.IsDefined(m1));
		VALIDATE(!materials.IsDefined(MaterialId(-1)));

		auto& counters = rig.Counters();
		VALIDATE(counters.texturesCreated == 2);
		VALIDATE(counters.shadersCreated == 2);
		VALIDATE(counters.shaderBinds == 1);

		AutoFree<IDynamicStringBuilder> dsb = CreateDynamicStringBuilder(1024);
		rig.factory->Stats().BuildReport(dsb->Builder());
		cstr report = (*dsb->Builder()).buffer;
		VALIDATE(strstr(report, "textures created:         2") != nullptr);
		VALIDATE(strstr(report, "test.target") != nullptr); // The resource log, as the rig sets logResources
	}

	// Material files define their materials by name, as with DX11, so a script can find materials by category (wood, rock, marble...)
	void TestMaterialFilesDefineMaterials()
	{
		TestRig rig(1);
		auto& materials = rig.Renderer().Materials();

		materials.ClearMaterials();
		materials.LoadMaterialTextureFile("!textures/hv/materials/hi-rez/wood.sexml");
		materials.LoadMaterialTextureFile("!textures/hv/materials/hi-rez/rock.sexml");
		materials.CommitMaterials();

		int32 count = 0;
		bool foundWood2 = false;
		materials.ForEachMaterial([&count, &foundWood2, &materials](MaterialId id)
			{
				count++;
				cstr name = materials.GetMaterialTextureName(id);
				if (name && strcmp(name, "wood.planks.2") == 0) foundWood2 = true;
			});

		VALIDATE(count == 3);
		VALIDATE(foundWood2);

		MaterialId granite = materials.GetMaterialId("rock.granite.1");
		VALIDATE(materials.IsDefined(granite));
		VALIDATE(strcmp(materials.GetMaterialTextureName(granite), "rock.granite.1") == 0);

		MaterialArrayMetrics metrics;
		materials.GetMaterialArrayMetrics(metrics);
		VALIDATE(metrics.NumberOfElements == 3);

		VALIDATE(rig.Counters().materialFilesLoaded == 2);

		// As with DX11, loading the same file twice gives duplicate names
		VALIDATE(Throws([&materials] { materials.LoadMaterialTextureFile("!textures/hv/materials/hi-rez/rock.sexml"); }));

		materials.ClearMaterials();
		VALIDATE(!materials.IsDefined(granite));
	}

	void TestPresentSequenceAndFrameLimit()
	{
		TestRig rig(3);
		IRenderer& renderer = rig.Renderer();

		ObjectVertex v[3] = { MakeVertex(0,0), MakeVertex(1,0), MakeVertex(0,1) };

		RecordingScene scene;
		scene.meshId = renderer.Meshes().CreateTriangleMesh(v, 3, nullptr);
		scene.drawsPerPass = 2;
		scene.lightCount = 1;

		CountingEmitterSource source;
		renderer.GPUParticles().SetEmitterSource(&source);

		VALIDATE(CountQuitMessages() == 0);

		renderer.RenderToBackBufferAndPresent(scene);

		HString first = scene.Joined();
		VALIDATE(Eq(first, "GetCamera,GetLights,RenderShadowPass.Skinned,RenderShadowPass.Unskinned,GetClearColour,GetEnvironmentMap,GetSkyboxCubeId,RenderObjects.Unskinned,RenderObjects.Skinned,OnGuiResize,RenderGui"));
		if (!Eq(first, "GetCamera,GetLights,RenderShadowPass.Skinned,RenderShadowPass.Unskinned,GetClearColour,GetEnvironmentMap,GetSkyboxCubeId,RenderObjects.Unskinned,RenderObjects.Skinned,OnGuiResize,RenderGui"))
		{
			printf("  first frame: %s\n", first.c_str());
		}

		GuiMetrics metrics;
		renderer.GetGuiMetrics(metrics);
		VALIDATE(scene.lastResize == metrics.screenSpan);
		VALIDATE(metrics.frameIndex == 1);
		VALIDATE(CountQuitMessages() == 0); // One frame of three

		scene.calls.clear();
		scene.lightCount = 0;
		renderer.RenderToBackBufferAndPresent(scene);
		HString second = scene.Joined();
		VALIDATE(Eq(second, "GetCamera,GetLights,GetClearColour,GetEnvironmentMap,GetSkyboxCubeId,RenderObjects.Unskinned,RenderObjects.Skinned,RenderGui")); // No lights, no shadow pass. No resize
		VALIDATE(CountQuitMessages() == 0);

		renderer.RenderToBackBufferAndPresent(scene);
		VALIDATE(CountQuitMessages() == 1); // The third frame posts WM_QUIT

		renderer.RenderToBackBufferAndPresent(scene);
		VALIDATE(CountQuitMessages() == 0); // Once only

		auto& counters = rig.Counters();
		VALIDATE(counters.framesPresented == 4);
		VALIDATE(counters.drawCalls == 8);
		VALIDATE(counters.drawInstances == 8);
		VALIDATE(counters.shadowPasses == 2);
		VALIDATE(counters.objectPasses == 8);
		VALIDATE(counters.guiRenders == 4);
		VALIDATE(counters.guiResizes == 1);
		VALIDATE(source.updates == 4);
		VALIDATE(counters.gpuEmittersSet == 4);

		renderer.GPUParticles().SetEmitterSource(nullptr);
	}

	void TestGuiText()
	{
		TestRig rig(0);
		IRenderer& renderer = rig.Renderer();

		AsciiGlyphs asciiGlyphs;
		ID_FONT hqFont = renderer.GuiResources().HQFontsResources().CreateOSFont(asciiGlyphs, Fonts::FontSpec{ "Arial", 24, 400, 0, -1 });
		VALIDATE(hqFont.value >= 400);

		Vec2i hqSpan = renderer.GuiResources().HQFontsResources().EvalSpan(hqFont, "Hello World"_fstring);
		VALIDATE(hqSpan.x > 0 && hqSpan.y > 0);

		Vec2i shortSpan = renderer.GuiResources().HQFontsResources().EvalSpan(hqFont, "Hi"_fstring);
		VALIDATE(shortSpan.x > 0 && shortSpan.x < hqSpan.x);

		VALIDATE(renderer.GuiResources().GetFontMetrics(hqFont).height > 0);
		VALIDATE(renderer.GuiResources().HQFontsResources().FindSmallestFont() == hqFont);

		Vec2i basicSpan{ 0,0 };
		Vec2i basicShortSpan{ 0,0 };
		int guiTriangles = 0;

		RecordingScene scene;
		scene.guiActions.push_back([&](IGuiRenderContext& grc)
			{
				TextJob hello("Hello World");
				basicSpan = grc.EvalSpan({ 0,0 }, hello);
				TextJob hi("Hi");
				basicShortSpan = grc.EvalSpan({ 0,0 }, hi);
				grc.RenderText({ 10, 10 }, hello);

				GuiVertex tri[3];
				memset(tri, 0, sizeof(tri));
				grc.AddTriangle(tri);
				guiTriangles++;

				GuiScale scale = grc.GetGuiScale();
				VALIDATE(scale.OOScreenWidth > 0 && scale.OOScreenHeight > 0);
			});

		renderer.RenderToBackBufferAndPresent(scene);

		VALIDATE(basicSpan.x > 0 && basicSpan.y > 0);
		VALIDATE(basicShortSpan.x > 0 && basicShortSpan.x < basicSpan.x);

		auto& counters = rig.Counters();
		VALIDATE(counters.textSpanEvaluations == 2);
		VALIDATE(counters.textRenders == 1);
		VALIDATE(counters.guiTriangles >= (uint64)(1 + 2 * 10)); // The triangle and two per visible glyph of Hello World
		VALIDATE(counters.osFontsCreated == 1);
	}

	void TestGPUParticlesAndSettings()
	{
		TestRig rig(0);
		IRenderer& renderer = rig.Renderer();

		GPUParticleEmitter emitter;
		memset(&emitter, 0, sizeof(emitter));
		renderer.GPUParticles().SetEmitter(Maths::Particles::MAX_EMITTERS - 1, emitter);
		VALIDATE(Throws([&] { renderer.GPUParticles().SetEmitter(Maths::Particles::MAX_EMITTERS, emitter); }));

		Maths::Particles::ForceField field;
		memset(&field, 0, sizeof(field));
		renderer.GPUParticles().SetForceField(Maths::Particles::MAX_FORCE_FIELDS - 1, field);
		VALIDATE(Throws([&] { renderer.GPUParticles().SetForceField(Maths::Particles::MAX_FORCE_FIELDS, field); }));

		GPUParticleSettings particleSettings = renderer.GPUParticles().GetSettings();
		particleSettings.capacity = 4096;
		renderer.GPUParticles().SetSettings(particleSettings);
		VALIDATE(renderer.GPUParticles().GetSettings().capacity == 4096);

		PostProcessSettings post = renderer.GetPostProcessing();
		post.exposure = 2.0f;
		post.isBloomEnabled = false;
		renderer.SetPostProcessing(post);
		VALIDATE(renderer.GetPostProcessing().exposure == 2.0f);
		VALIDATE(!renderer.GetPostProcessing().isBloomEnabled);

		ShadowSettings shadows = renderer.GetShadows();
		shadows.mapSize = 1024;
		renderer.SetShadows(shadows);
		VALIDATE(renderer.GetShadows().mapSize == 1024);

		AntiAliasingSettings aa = renderer.GetAntiAliasing();
		aa.mode = EAntiAliasingMode::SMAA;
		renderer.SetAntiAliasing(aa);
		VALIDATE(renderer.GetAntiAliasing().mode == EAntiAliasingMode::SMAA);

		VALIDATE(rig.Counters().settingsChanges == 4);

		// The 3D render scale: Full until it is set, Half when set, and Full again for a value that is not a scale
		VALIDATE(renderer.GetRenderScale().scale == ERenderScale::Full);
		RenderScaleSettings renderScale;
		renderScale.scale = ERenderScale::Half;
		renderer.SetRenderScale(renderScale);
		VALIDATE(renderer.GetRenderScale().scale == ERenderScale::Half);
		renderScale.scale = (ERenderScale)99;
		renderer.SetRenderScale(renderScale);
		VALIDATE(renderer.GetRenderScale().scale == ERenderScale::Full);
		renderScale.scale = ERenderScale::Half;
		renderer.SetRenderScale(renderScale);
		VALIDATE(rig.Counters().settingsChanges == 7);

		Matrix4x4 bones[2] = { Matrix4x4::Identity(), Matrix4x4::Identity() };
		IRenderContext* rc = nullptr;
		struct : IScene
		{
			IRenderContext** rc;
			RGBA GetClearColour() const override { return RGBA(0,0,0,1); }
			void OnGuiResize(Vec2i) override {}
			void RenderGui(IGuiRenderContext&) override {}
			void GetCamera(Matrix4x4& camera, Matrix4x4& world, Matrix4x4& proj, Vec4& eye, Vec4& viewDir) override { camera = world = proj = Matrix4x4::Identity(); eye = { 0,0,0,1 }; viewDir = { 0,1,0,0 }; }
			ID_CUBE_TEXTURE GetEnvironmentMap() const override { return ID_CUBE_TEXTURE::Invalid(); }
			ID_CUBE_TEXTURE GetSkyboxCubeId() const override { return ID_CUBE_TEXTURE::Invalid(); }
			void RenderObjects(IRenderContext& context, EShadowCasterFilter) override { *rc = &context; }
			Lights GetLights() const override { return Lights{ nullptr, 0, nullptr }; }
			void RenderShadowPass(const DepthRenderData&, IRenderContext&, EShadowCasterFilter) override {}
		} captureScene;
		captureScene.rc = &rc;
		renderer.RenderToBackBufferAndPresent(captureScene);
		VALIDATE(rc != nullptr);
		if (rc)
		{
			rc->SetBonePalette(bones, 2);
			VALIDATE(Throws([&] { rc->SetBonePalette(bones, BoneMatrices::BONE_MATRIX_CAPACITY + 1); }));
			VALIDATE(Throws([&] { ObjectInstance instance; memset(&instance, 0, sizeof(instance)); rc->Draw(ID_SYS_MESH(12345), &instance, 1); }));
			VALIDATE(rig.Counters().bonePalettes == 1);
		}
	}

	///////////////////////////////////////////////////////////////////////////////////////////////////
	// mplat in process, with the null renderer selected through MPlatStartupOptions

	int hostFrames = 0;

	struct FrameCountingApp : IDirectApp
	{
		Platform& platform;
		IDirectAppControl& control;

		FrameCountingApp(Platform& _platform, IDirectAppControl& _control) : platform(_platform), control(_control)
		{
		}

		void Free() override
		{
			delete this;
		}

		void Run() override
		{
			// IRendererConfig reaches the renderer: the quality of the ambient occlusion sets its radius, intensity and sample count, and leaves the rest of its settings alone
			AmbientOcclusionSettings before = platform.graphics.renderer.GetAmbientOcclusion();
			platform.graphics.rendererConfig.SetAmbientOcclusionQuality(0.75f, 1.5f, 12);
			AmbientOcclusionSettings after = platform.graphics.renderer.GetAmbientOcclusion();
			VALIDATE(after.radius == 0.75f);
			VALIDATE(after.intensity == 1.5f);
			VALIDATE(after.sampleCount == 12);
			VALIDATE(after.mode == before.mode);
			VALIDATE(after.bias == before.bias);
			VALIDATE(after.maxDistance == before.maxDistance);

			// The frame loop of a direct app, as mhost's: route the system messages, then render and present, until WM_QUIT
			while (control.TryRouteSysMessages(0))
			{
				platform.graphics.renderer.RenderToBackBufferAndPresent(platform.graphics.scene);
				hostFrames++;

				if (hostFrames > 1000)
				{
					printf("The null renderer did not end the frame loop\n");
					break;
				}
			}
		}
	};

	struct FrameCountingAppFactory : IDirectAppFactory
	{
		IDirectApp* CreateApp(Platform& platform, IDirectAppControl& control) override
		{
			return new FrameCountingApp(platform, control);
		}
	};

	int ExpectedHostFrames(int apiFrames)
	{
		cstr cmd = GetCommandLineA();
		cstr arg = strstr(cmd, " -frames:");
		return arg ? atoi(arg + strlen(" -frames:")) : apiFrames;
	}

	void TestMPlatHostWithNullRenderer()
	{
		// The null renderer is selected through the startup API, not the command line, and the API asks for 3 frames
		MPlatStartupOptions options;
		options.useNullRenderer = true;
		options.nullRendererFrames = 3;
		options.printNullRendererReport = true;

		FrameCountingAppFactory appFactory;
		int exitCode = LoadPlatformDll_AndRun(GetModuleHandleA(nullptr), appFactory, "null-renderer-test", MPLAT_DLL, nullptr, nullptr, options);

		int expected = ExpectedHostFrames(options.nullRendererFrames);
		printf("mplat host: exit code %d, %d frames (expected %d)\n", exitCode, hostFrames, expected);
		VALIDATE(exitCode == 0);
		VALIDATE(hostFrames == expected);
	}

	// A script error in a headless run ends the script and the run, with a failing exit code. The interactive script debugger would wait forever for a user
	struct ScriptErrorApp : IDirectApp
	{
		Platform& platform;

		ScriptErrorApp(Platform& _platform) : platform(_platform)
		{
		}

		void Free() override
		{
			delete this;
		}

		void Run() override
		{
			struct : IScriptCompilationEventHandler
			{
				void OnInitSexyScript(ScriptCompileArgs&) override {}
				void OnAddedMainModuleBeforePartialCompile(ScriptCompileArgs&) override {}
				IScriptEnumerator* ImplicitIncludes() override { return nullptr; }
			} onCompile;

			platform.plumbing.utilities.RunEnvironmentScript(nullptr, onCompile, "!scripts/null-renderer-test/this-script-does-not-exist.sxy", true);
			printf("The script error did not end the run\n");
		}
	};

	struct ScriptErrorAppFactory : IDirectAppFactory
	{
		IDirectApp* CreateApp(Platform& platform, IDirectAppControl&) override
		{
			return new ScriptErrorApp(platform);
		}
	};

	void TestMPlatHostScriptErrorEndsTheRun()
	{
		MPlatStartupOptions options;
		options.useNullRenderer = true;
		options.nullRendererFrames = 3;

		ScriptErrorAppFactory appFactory;
		int exitCode = LoadPlatformDll_AndRun(GetModuleHandleA(nullptr), appFactory, "null-renderer-test", MPLAT_DLL, nullptr, nullptr, options);

		printf("mplat host with a script error: exit code %d\n", exitCode);
		VALIDATE(exitCode != 0);
	}

	typedef void (*FN_TEST)();

	struct TestEntry
	{
		cstr name;
		FN_TEST fn;
	};

	void RunTest(const TestEntry& test)
	{
		int failuresBefore = failures;
		try
		{
			test.fn();
		}
		catch (IException& ex)
		{
			failures++;
			printf("FAILED: %s threw: %s\n", test.name, ex.Message());
		}
		printf("%s %s\n", failures == failuresBefore ? "passed:" : "FAILED:", test.name);
	}
}

int main(int argc, char* argv[])
{
	UNUSED(argc);
	UNUSED(argv);

	const TestEntry tests[] =
	{
		{ "TestMaterialFilesDefineMaterials", TestMaterialFilesDefineMaterials },
		{ "TestFrameCountResolution", TestFrameCountResolution },
		{ "TestNullWindow", TestNullWindow },
		{ "TestFixedScreenSpan", TestFixedScreenSpan },
		{ "TestMeshes", TestMeshes },
		{ "TestTexturesShadersMaterials", TestTexturesShadersMaterials },
		{ "TestPresentSequenceAndFrameLimit", TestPresentSequenceAndFrameLimit },
		{ "TestGuiText", TestGuiText },
		{ "TestGPUParticlesAndSettings", TestGPUParticlesAndSettings },
	};

	for (auto& test : tests)
	{
		RunTest(test);
	}

	// One mplat run per process: mplat takes an instance lock
	if (strstr(GetCommandLineA(), "-mplat-script-error") != nullptr)
	{
		RunTest({ "TestMPlatHostScriptErrorEndsTheRun", TestMPlatHostScriptErrorEndsTheRun });
	}
	else if (strstr(GetCommandLineA(), "-mplat-host") != nullptr)
	{
		RunTest({ "TestMPlatHostWithNullRenderer", TestMPlatHostWithNullRenderer });
	}

	printf("%d checks, %d failures\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
