#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <rococo.api.h>
#include <rococo.os.h>
#include <rococo.strings.h>
#include <rococo.auto-release.h>

#include "dx11.debug.names.h"

#ifdef _DEBUG

#include <d3d11sdklayers.h>
#include <d3d11.h>
#include <dxgi1_3.h>
#include <dxgidebug.h>

#include <cstring>

// WKPDID_D3DDebugObjectName and DXGI_DEBUG_ALL are DEFINE_GUIDs that live in dxguid.lib
#pragma comment(lib, "dxguid.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3d11.lib")

using namespace Rococo;

namespace
{
	// A failure to name an object is not worth stopping the game for in a headless run, otherwise we follow the usual rule that interactive mode throws
	void HandleNamingFailure(HRESULT hr, cstr name)
	{
		if (OS::IsHeadless())
		{
			OS::PrintDebug("DX11 SetPrivateData(WKPDID_D3DDebugObjectName) failed for %s. Error code 0x%X\n", name, (unsigned int) hr);
			return;
		}

		Throw(hr, "DX11 SetPrivateData(WKPDID_D3DDebugObjectName) failed for %s", name);
	}

	template<class T> void SetObjectName(T* object, cstr name)
	{
		if (object == nullptr || name == nullptr)
		{
			return;
		}

		// The device shares identical state objects, and some objects (class linkage) are handed out more than once, so keep the first name.
		// Renaming with a different length makes the debug layer warn SETPRIVATEDATA_CHANGINGPARAMS. This is creation time only, never per frame.
		UINT existingSize = 0;
		if (SUCCEEDED(object->GetPrivateData(WKPDID_D3DDebugObjectName, &existingSize, nullptr)) && existingSize > 0)
		{
			return;
		}

		size_t len = strlen(name);
		if (len > 255)
		{
			len = 255; // Debug names are for people. Long ones just clutter the output window
		}

		HRESULT hr = object->SetPrivateData(WKPDID_D3DDebugObjectName, (UINT)len, name);
		if FAILED(hr)
		{
			HandleNamingFailure(hr, name);
		}
	}
}

namespace Rococo::DX11
{
	void NameDX11Object(ID3D11DeviceChild* object, cstr name)
	{
		SetObjectName(object, name);
	}

	void NameDX11Object(ID3D11DeviceChild* object, cstr name, cstr suffix)
	{
		if (object == nullptr || name == nullptr)
		{
			return;
		}

		char fullName[256];
		Strings::SafeFormat(fullName, "%s.%s", name, suffix ? suffix : "");
		SetObjectName(object, fullName);
	}

	void NameDXGIObject(IDXGIObject* object, cstr name)
	{
		SetObjectName(object, name);
	}

	void ReportLiveDX11Objects(ID3D11Device& device)
	{
		// ID3D11Debug is only exposed when the device was created with D3D11_CREATE_DEVICE_DEBUG
		AutoRelease<ID3D11Debug> debug;
		HRESULT hr = device.QueryInterface(IID_PPV_ARGS(&debug));
		if FAILED(hr)
		{
			return;
		}

		OS::PrintDebug("\n--- DX11 live object report: anything listed other than the device and its immediate context has leaked ---\n");

		hr = debug->ReportLiveDeviceObjects((D3D11_RLDO_FLAGS)(D3D11_RLDO_DETAIL | D3D11_RLDO_IGNORE_INTERNAL));
		if FAILED(hr)
		{
			OS::PrintDebug("ID3D11Debug::ReportLiveDeviceObjects failed. Error code 0x%X\n", (unsigned int)hr);
		}

		// The debug interface is a reference to the device itself, so let go of it now rather than have it show up in the DXGI report
		debug = nullptr;
	}

	void ReportLiveDXGIObjects()
	{
		if (!OS::IsDebugging())
		{
			return; // The debug layer was not enabled, so there is nothing for DXGI to say
		}

		AutoRelease<IDXGIDebug1> dxgiDebug;
		HRESULT hr = DXGIGetDebugInterface1(0, IID_PPV_ARGS(&dxgiDebug));
		if FAILED(hr)
		{
			OS::PrintDebug("DXGIGetDebugInterface1 failed, so no DXGI live object report. Error code 0x%X. Are the Graphics Tools installed?\n", (unsigned int)hr);
			return;
		}

		OS::PrintDebug("\n--- DXGI live object report ---\n");

		hr = dxgiDebug->ReportLiveObjects(DXGI_DEBUG_ALL, (DXGI_DEBUG_RLO_FLAGS)(DXGI_DEBUG_RLO_DETAIL | DXGI_DEBUG_RLO_IGNORE_INTERNAL));
		if FAILED(hr)
		{
			OS::PrintDebug("IDXGIDebug::ReportLiveObjects failed. Error code 0x%X\n", (unsigned int)hr);
		}
	}
}

#endif
