// The GPU particle system of the DX11 renderer. See IGPUParticles in rococo.renderer.h, particles.api.hlsl and Maths::Particles in rococo.maths.h.
// The pool is a structured buffer of particles with a dead list of free indices and two alive lists, all append/consume buffers. Each frame:
//   1. CopyStructureCount puts the dead count into the counts constant buffer, and particles.emit.cs moves up to that many indices from the dead list onto the current alive list
//   2. CopyStructureCount puts the alive count there, and particles.simulate.cs advances the current alive list, appending survivors to the next alive list, the dead to the dead list
//      and the draw data of the survivors to the draw list of their blend mode
//   3. CopyStructureCount puts the draw list counts into the instance counts of the indirect arguments, and DrawInstancedIndirect draws the alpha blended list, then the additive list
// The CPU never reads a count back, so nothing stalls. Compute and graphics bindings are cleared after use, so no view is bound as a UAV and an SRV at once
#include "dx11.renderer.h"
#include "rococo.renderer.h"
#include "dx11helpers.inl"
#include <rococo.io.h>
#include <rococo.time.h>
#include <rococo.maths.h>
#include <rococo.os.h>
#include <string.h>
#include <stddef.h>
#include <math.h>

using namespace Rococo;
using namespace Rococo::Graphics;
using namespace Rococo::RAL;
using namespace Rococo::Maths::Particles;

namespace ANON
{
	struct DrawInstancedArgs
	{
		UINT vertexCountPerInstance;
		UINT instanceCount;
		UINT startVertexLocation;
		UINT startInstanceLocation;
	};

	struct ParticleCounts
	{
		UINT deadCount;
		UINT aliveCount;
		UINT padding[2];
	};

	// A structured buffer with the views the pool needs: a UAV, append if asked, and an SRV if asked
	struct StructuredBuffer
	{
		AutoRelease<ID3D11Buffer> buffer;
		AutoRelease<ID3D11UnorderedAccessView> uav;
		AutoRelease<ID3D11ShaderResourceView> srv;

		void Create(ID3D11Device& device, UINT stride, UINT count, bool isAppend, bool hasSRV, cstr debugName)
		{
			Release();

			D3D11_BUFFER_DESC desc;
			ZeroMemory(&desc, sizeof desc);
			desc.ByteWidth = stride * count;
			desc.Usage = D3D11_USAGE_DEFAULT;
			desc.BindFlags = D3D11_BIND_UNORDERED_ACCESS | (hasSRV ? D3D11_BIND_SHADER_RESOURCE : 0);
			desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
			desc.StructureByteStride = stride;
			VALIDATEDX11(device.CreateBuffer(&desc, nullptr, &buffer));
			DX11::NameDX11Object(buffer, debugName);

			D3D11_UNORDERED_ACCESS_VIEW_DESC uavDesc;
			ZeroMemory(&uavDesc, sizeof uavDesc);
			uavDesc.Format = DXGI_FORMAT_UNKNOWN;
			uavDesc.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
			uavDesc.Buffer.FirstElement = 0;
			uavDesc.Buffer.NumElements = count;
			uavDesc.Buffer.Flags = isAppend ? D3D11_BUFFER_UAV_FLAG_APPEND : 0;
			VALIDATEDX11(device.CreateUnorderedAccessView(buffer, &uavDesc, &uav));
			DX11::NameDX11Object(uav, debugName, "uav");

			if (hasSRV)
			{
				D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc;
				ZeroMemory(&srvDesc, sizeof srvDesc);
				srvDesc.Format = DXGI_FORMAT_UNKNOWN;
				srvDesc.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
				srvDesc.Buffer.FirstElement = 0;
				srvDesc.Buffer.NumElements = count;
				VALIDATEDX11(device.CreateShaderResourceView(buffer, &srvDesc, &srv));
				DX11::NameDX11Object(srv, debugName, "srv");
			}
		}

		void Release()
		{
			srv = nullptr;
			uav = nullptr;
			buffer = nullptr;
		}
	};

	const UINT KEEP_COUNTER = (UINT)-1;

	struct GPUParticles : DX11::IDX11GPUParticles
	{
		ID3D11Device& device;
		ID3D11DeviceContext& dc;
		IO::IInstallation& installation;

		GPUParticleSettings settings;
		uint32 capacity = 0;		// Of the buffers, 0 until they are made
		bool needsInit = true;		// Run particles.init.cs before the next frame
		bool isAvailable = true;	// False if the shaders or buffers could not be made, in which case nothing is drawn
		char lastError[256] = { 0 };

		StructuredBuffer particles;
		StructuredBuffer deadList;
		StructuredBuffer aliveLists[2];
		StructuredBuffer drawAlpha;
		StructuredBuffer drawAdditive;
		uint32 currentAlive = 0;

		AutoRelease<ID3D11Buffer> drawArgs;		// Two DrawInstancedArgs: the alpha list, then the additive list
		AutoRelease<ID3D11Buffer> countsBuffer;	// ParticleCounts, written by CopyStructureCount
		AutoRelease<ID3D11Buffer> frameBuffer;	// GPUParticleFrame
		AutoRelease<ID3D11Buffer> emitterBuffer;	// GPUParticleEmitter[MAX_EMITTERS]

		AutoRelease<ID3D11ComputeShader> initCS;
		AutoRelease<ID3D11ComputeShader> emitCS;
		AutoRelease<ID3D11ComputeShader> simulateCS;
		AutoRelease<ID3D11VertexShader> particleVS;
		AutoRelease<ID3D11PixelShader> particlePS;
		AutoRelease<ID3D11BlendState> premultipliedBlend;

		GPUParticleEmitter emitters[MAX_EMITTERS];
		bool isSlotUsed[MAX_EMITTERS] = { false };
		ForceField fields[MAX_FORCE_FIELDS];

		IGPUParticleEmitterSource* source = nullptr;

		Time::ticks lastTick = 0;
		double simulationTime = 0;
		uint32 frameCount = 0;

		AutoFree<IExpandingBuffer> loaderBuffer;

		GPUParticles(ID3D11Device& _device, ID3D11DeviceContext& _dc, IO::IInstallation& _installation) : device(_device), dc(_dc), installation(_installation)
		{
			memset(emitters, 0, sizeof emitters);
			memset(fields, 0, sizeof fields);
			loaderBuffer = CreateExpandingBuffer(64_kilobytes);
		}

		void Free() override
		{
			delete this;
		}

		void SetSettings(const GPUParticleSettings& newSettings) override
		{
			settings.capacity = (int32) GetParticleCapacity(newSettings.capacity);
			settings.isEnabled = newSettings.isEnabled ? 1 : 0;
			settings.depthThickness = newSettings.depthThickness < 0 ? 0 : (newSettings.depthThickness > 10.0f ? 10.0f : newSettings.depthThickness);
		}

		GPUParticleSettings GetSettings() const override
		{
			return settings;
		}

		void SetEmitter(uint32 slot, const GPUParticleEmitter& emitter) override
		{
			if (slot >= MAX_EMITTERS)
			{
				Throw(0, "%s: slot %u was not less than %u", __ROCOCO_FUNCTION__, slot, (uint32) MAX_EMITTERS);
			}

			emitters[slot] = emitter;
			if (emitters[slot].numberOfKeys > MAX_SPECTRUM_KEYS) emitters[slot].numberOfKeys = MAX_SPECTRUM_KEYS;
			isSlotUsed[slot] = true;
		}

		void ClearEmitter(uint32 slot) override
		{
			if (slot < MAX_EMITTERS)
			{
				emitters[slot].emitCount = 0;
			}
		}

		void SetForceField(uint32 index, const ForceField& field) override
		{
			if (index >= MAX_FORCE_FIELDS)
			{
				Throw(0, "%s: index %u was not less than %u", __ROCOCO_FUNCTION__, index, (uint32) MAX_FORCE_FIELDS);
			}

			fields[index] = field;
		}

		void KillAll() override
		{
			needsInit = true;
		}

		void SetEmitterSource(IGPUParticleEmitterSource* newSource) override
		{
			source = newSource;
		}

		void LoadShaderCode(cstr pingPath)
		{
			installation.LoadResource(pingPath, *loaderBuffer, 256_kilobytes);
			if (loaderBuffer->Length() == 0)
			{
				Throw(0, "%s: %s was empty", __ROCOCO_FUNCTION__, pingPath);
			}
		}

		void CreateShaders()
		{
			LoadShaderCode("!shaders/compiled/particles.init.cs");
			VALIDATEDX11(device.CreateComputeShader(loaderBuffer->GetData(), loaderBuffer->Length(), nullptr, &initCS));
			DX11::NameDX11Object(initCS, "!shaders/compiled/particles.init.cs");

			LoadShaderCode("!shaders/compiled/particles.emit.cs");
			VALIDATEDX11(device.CreateComputeShader(loaderBuffer->GetData(), loaderBuffer->Length(), nullptr, &emitCS));
			DX11::NameDX11Object(emitCS, "!shaders/compiled/particles.emit.cs");

			LoadShaderCode("!shaders/compiled/particles.simulate.cs");
			VALIDATEDX11(device.CreateComputeShader(loaderBuffer->GetData(), loaderBuffer->Length(), nullptr, &simulateCS));
			DX11::NameDX11Object(simulateCS, "!shaders/compiled/particles.simulate.cs");

			LoadShaderCode("!shaders/compiled/particles.vs");
			VALIDATEDX11(device.CreateVertexShader(loaderBuffer->GetData(), loaderBuffer->Length(), nullptr, &particleVS));
			DX11::NameDX11Object(particleVS, "!shaders/compiled/particles.vs");

			LoadShaderCode("!shaders/compiled/particles.ps");
			VALIDATEDX11(device.CreatePixelShader(loaderBuffer->GetData(), loaderBuffer->Length(), nullptr, &particlePS));
			DX11::NameDX11Object(particlePS, "!shaders/compiled/particles.ps");

			// Premultiplied alpha: additive particles give alpha 0 and add, alpha blended particles cover the scene by their alpha. See particles.ps
			D3D11_BLEND_DESC blendDesc;
			ZeroMemory(&blendDesc, sizeof blendDesc);
			auto& rt = blendDesc.RenderTarget[0];
			rt.BlendEnable = TRUE;
			rt.SrcBlend = D3D11_BLEND_ONE;
			rt.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
			rt.BlendOp = D3D11_BLEND_OP_ADD;
			rt.SrcBlendAlpha = D3D11_BLEND_ONE;
			rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
			rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
			rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
			VALIDATEDX11(device.CreateBlendState(&blendDesc, &premultipliedBlend));
			DX11::NameDX11Object(premultipliedBlend, "GPU particles premultiplied blend");
		}

		static ID3D11Buffer* CreateDynamicConstantBuffer(ID3D11Device& device, UINT sizeofBuffer, cstr debugName)
		{
			D3D11_BUFFER_DESC desc;
			ZeroMemory(&desc, sizeof desc);
			desc.ByteWidth = sizeofBuffer;
			desc.Usage = D3D11_USAGE_DYNAMIC;
			desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
			desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
			ID3D11Buffer* buffer = nullptr;
			VALIDATEDX11(device.CreateBuffer(&desc, nullptr, &buffer));
			DX11::NameDX11Object(buffer, debugName);
			return buffer;
		}

		void CreateFixedBuffers()
		{
			frameBuffer = CreateDynamicConstantBuffer(device, sizeof(GPUParticleFrame), "GPU particles frame constants");
			emitterBuffer = CreateDynamicConstantBuffer(device, sizeof(GPUParticleEmitter) * MAX_EMITTERS, "GPU particles emitter constants");

			// The target of CopyStructureCount, so default usage
			D3D11_BUFFER_DESC countsDesc;
			ZeroMemory(&countsDesc, sizeof countsDesc);
			countsDesc.ByteWidth = sizeof(ParticleCounts);
			countsDesc.Usage = D3D11_USAGE_DEFAULT;
			countsDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
			ParticleCounts zeroCounts = { 0, 0, { 0, 0 } };
			D3D11_SUBRESOURCE_DATA countsData = { &zeroCounts, 0, 0 };
			VALIDATEDX11(device.CreateBuffer(&countsDesc, &countsData, &countsBuffer));
			DX11::NameDX11Object(countsBuffer, "GPU particles counts");

			DrawInstancedArgs args[2] = { { 6, 0, 0, 0 }, { 6, 0, 0, 0 } };
			D3D11_BUFFER_DESC argsDesc;
			ZeroMemory(&argsDesc, sizeof argsDesc);
			argsDesc.ByteWidth = sizeof args;
			argsDesc.Usage = D3D11_USAGE_DEFAULT;
			argsDesc.BindFlags = 0;
			argsDesc.MiscFlags = D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS;
			D3D11_SUBRESOURCE_DATA argsData = { args, 0, 0 };
			VALIDATEDX11(device.CreateBuffer(&argsDesc, &argsData, &drawArgs));
			DX11::NameDX11Object(drawArgs, "GPU particles draw args");
		}

		void CreatePool(uint32 newCapacity)
		{
			particles.Create(device, sizeof(ParticleState), newCapacity, false, false, "GPU particles state");
			deadList.Create(device, sizeof(uint32), newCapacity, true, false, "GPU particles dead list");
			aliveLists[0].Create(device, sizeof(uint32), newCapacity, true, true, "GPU particles alive list 0");
			aliveLists[1].Create(device, sizeof(uint32), newCapacity, true, true, "GPU particles alive list 1");
			drawAlpha.Create(device, 32, newCapacity, true, true, "GPU particles draw list alpha");
			drawAdditive.Create(device, 32, newCapacity, true, true, "GPU particles draw list additive");
			capacity = newCapacity;
			currentAlive = 0;
			needsInit = true;
		}

		void ClearComputeBindings()
		{
			ID3D11UnorderedAccessView* nullUAVs[5] = { nullptr, nullptr, nullptr, nullptr, nullptr };
			UINT counts[5] = { KEEP_COUNTER, KEEP_COUNTER, KEEP_COUNTER, KEEP_COUNTER, KEEP_COUNTER };
			dc.CSSetUnorderedAccessViews(0, 5, nullUAVs, counts);

			ID3D11ShaderResourceView* nullSRVs[4] = { nullptr, nullptr, nullptr, nullptr };
			dc.CSSetShaderResources(0, 4, nullSRVs);
			dc.CSSetShader(nullptr, nullptr, 0);
		}

		bool TryPrepare()
		{
			if (!isAvailable)
			{
				return false;
			}

			try
			{
				if (!initCS)
				{
					CreateShaders();
					CreateFixedBuffers();
				}

				uint32 wanted = GetParticleCapacity(settings.capacity);
				if (wanted != capacity)
				{
					CreatePool(wanted);
				}

				return true;
			}
			catch (IException& ex)
			{
				// Most likely the compiled shaders are missing, as the shader compiler has not yet run on the .cs.hlsl files. The rest of the scene still renders
				Strings::SafeFormat(lastError, "GPU particles disabled: %s", ex.Message());
				OS::PrintDebug("%s\n", lastError);
				isAvailable = false;
				return false;
			}
		}

		void UploadConstants(const GPUParticleFrame& frame, uint32 numberOfEmitters)
		{
			D3D11_MAPPED_SUBRESOURCE m;
			VALIDATEDX11(dc.Map(frameBuffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &m));
			memcpy(m.pData, &frame, sizeof frame);
			dc.Unmap(frameBuffer, 0);

			VALIDATEDX11(dc.Map(emitterBuffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &m));
			memcpy(m.pData, emitters, sizeof(GPUParticleEmitter) * numberOfEmitters);
			dc.Unmap(emitterBuffer, 0);
		}

		void RunInit(const GPUParticleFrame& frame)
		{
			UploadConstants(frame, 0);

			ID3D11Buffer* cbs[1] = { frameBuffer };
			dc.CSSetConstantBuffers(0, 1, cbs);

			// Binding sets the hidden counters: the dead list and both alive lists start empty
			ID3D11UnorderedAccessView* uavs[4] = { particles.uav, deadList.uav, aliveLists[0].uav, aliveLists[1].uav };
			UINT counts[4] = { 0, 0, 0, 0 };
			dc.CSSetUnorderedAccessViews(0, 4, uavs, counts);
			dc.CSSetShader(initCS, nullptr, 0);
			dc.Dispatch(GetThreadGroupCount(capacity, THREAD_GROUP_SIZE), 1, 1);
			ClearComputeBindings();

			currentAlive = 0;
			needsInit = false;
		}

		static ID3D11ShaderResourceView* GetView(IGBuffers& g, size_t index)
		{
			return g.GetTarget(index).SysShaderView().GetShaderView();
		}

		void Render(IGBuffers* G, const Matrix4x4& worldToScreen) override
		{
			Time::ticks now = Time::TickCount();
			float dt = lastTick == 0 ? 0.0f : (float)((now - lastTick) / (double)Time::TickHz());
			lastTick = now;
			if (dt > 0.1f) dt = 0.1f; // A long stall is a short step, not a leap
			if (dt < 0) dt = 0;

			if (!settings.isEnabled || !TryPrepare())
			{
				return;
			}

			if (source)
			{
				source->UpdateEmitters(dt, *this);
			}

			simulationTime += dt;
			frameCount++;

			bool hasDepth = G != nullptr && G->NumberOfTargets() >= 4;

			GPUParticleFrame frame;
			memset(&frame, 0, sizeof frame);
			frame.worldToScreen = worldToScreen;
			frame.time = (float)fmod(simulationTime, 3600.0);
			frame.dt = dt;
			frame.capacity = capacity;
			frame.numberOfFields = MAX_FORCE_FIELDS;
			frame.frameSeed = ParticleHash(frameCount);
			frame.hasDepth = hasDepth ? 1 : 0;
			frame.depthThickness = settings.depthThickness;
			memcpy(frame.fields, fields, sizeof fields);

			if (hasDepth)
			{
				AutoRelease<ID3D11Resource> depthResource;
				GetView(*G, 1)->GetResource(&depthResource);
				AutoRelease<ID3D11Texture2D> depthTexture;
				if (SUCCEEDED(depthResource->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&depthTexture)))
				{
					D3D11_TEXTURE2D_DESC desc;
					depthTexture->GetDesc(&desc);
					frame.span = Vec2{ (float)desc.Width, (float)desc.Height };
				}
			}

			if (needsInit)
			{
				RunInit(frame);
			}

			// The emitters own consecutive runs of the threads of the emit dispatch
			uint32 numberOfEmitters = 0;
			uint32 totalEmit = 0;
			for (uint32 i = 0; i < MAX_EMITTERS; i++)
			{
				if (isSlotUsed[i])
				{
					numberOfEmitters = i + 1;
					emitters[i].emitFirst = totalEmit;
					totalEmit += emitters[i].emitCount;
				}
				else
				{
					emitters[i].emitCount = 0;
				}
			}

			frame.totalEmit = totalEmit;
			frame.numberOfEmitters = numberOfEmitters;

			UploadConstants(frame, numberOfEmitters > 0 ? numberOfEmitters : 1);

			// Emission is per frame: the source sets the counts again next frame
			for (uint32 i = 0; i < MAX_EMITTERS; i++)
			{
				emitters[i].emitCount = 0;
			}

			ID3D11Buffer* cbs[3] = { frameBuffer, emitterBuffer, countsBuffer };
			dc.CSSetConstantBuffers(0, 3, cbs);

			auto& current = aliveLists[currentAlive];
			auto& next = aliveLists[1 - currentAlive];

			if (totalEmit > 0)
			{
				dc.CopyStructureCount(countsBuffer, offsetof(ParticleCounts, deadCount), deadList.uav);

				ID3D11UnorderedAccessView* uavs[3] = { particles.uav, deadList.uav, current.uav };
				UINT counts[3] = { KEEP_COUNTER, KEEP_COUNTER, KEEP_COUNTER };
				dc.CSSetUnorderedAccessViews(0, 3, uavs, counts);
				dc.CSSetShader(emitCS, nullptr, 0);
				dc.Dispatch(GetThreadGroupCount(totalEmit, THREAD_GROUP_SIZE), 1, 1);
				ClearComputeBindings();
				dc.CSSetConstantBuffers(0, 3, cbs);
			}

			dc.CopyStructureCount(countsBuffer, offsetof(ParticleCounts, aliveCount), current.uav);

			{
				ID3D11ShaderResourceView* srvs[4] = { current.srv, nullptr, nullptr, nullptr };
				if (hasDepth)
				{
					srvs[1] = GetView(*G, 1);
					srvs[2] = GetView(*G, 2);
					srvs[3] = GetView(*G, 3);
				}

				dc.CSSetShaderResources(0, 4, srvs);

				// The next alive list and the draw lists start empty, the dead list keeps its count
				ID3D11UnorderedAccessView* uavs[5] = { particles.uav, deadList.uav, next.uav, drawAlpha.uav, drawAdditive.uav };
				UINT counts[5] = { KEEP_COUNTER, KEEP_COUNTER, 0, 0, 0 };
				dc.CSSetUnorderedAccessViews(0, 5, uavs, counts);
				dc.CSSetShader(simulateCS, nullptr, 0);
				dc.Dispatch(GetThreadGroupCount(capacity, THREAD_GROUP_SIZE), 1, 1);
				ClearComputeBindings();
			}

			currentAlive = 1 - currentAlive;

			dc.CopyStructureCount(drawArgs, offsetof(DrawInstancedArgs, instanceCount), drawAlpha.uav);
			dc.CopyStructureCount(drawArgs, sizeof(DrawInstancedArgs) + offsetof(DrawInstancedArgs, instanceCount), drawAdditive.uav);

			// Draw. The pipeline has set the depth test without writes and the rasterizer without culling. Global state is in b0 of the vertex shader
			dc.IASetInputLayout(nullptr);
			dc.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
			dc.VSSetShader(particleVS, nullptr, 0);
			dc.GSSetShader(nullptr, nullptr, 0);
			dc.PSSetShader(particlePS, nullptr, 0);

			FLOAT blendFactorUnused[] = { 0,0,0,0 };
			dc.OMSetBlendState(premultipliedBlend, blendFactorUnused, 0xffffffff);

			ID3D11ShaderResourceView* depthView = hasDepth ? GetView(*G, 1) : nullptr;
			dc.PSSetShaderResources(TXUNIT_GBUFFER_START + 1, 1, &depthView);

			// Smoke and dust first, so fire and sparks add over them. See IGPUParticles for why there is no sort
			ID3D11ShaderResourceView* alphaView = drawAlpha.srv;
			dc.VSSetShaderResources(TXUNIT_PARTICLE_DRAW_LIST, 1, &alphaView);
			dc.DrawInstancedIndirect(drawArgs, 0);

			ID3D11ShaderResourceView* additiveView = drawAdditive.srv;
			dc.VSSetShaderResources(TXUNIT_PARTICLE_DRAW_LIST, 1, &additiveView);
			dc.DrawInstancedIndirect(drawArgs, sizeof(DrawInstancedArgs));

			ID3D11ShaderResourceView* nullView = nullptr;
			dc.VSSetShaderResources(TXUNIT_PARTICLE_DRAW_LIST, 1, &nullView);
			dc.PSSetShaderResources(TXUNIT_GBUFFER_START + 1, 1, &nullView);
		}
	};
}

namespace Rococo::DX11
{
	IDX11GPUParticles* CreateGPUParticles(ID3D11Device& device, ID3D11DeviceContext& dc, IO::IInstallation& installation)
	{
		return new ANON::GPUParticles(device, dc, installation);
	}
}
