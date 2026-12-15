#pragma once

// Debug-build helpers that make DX11 resource leaks traceable.
//
// 1. NameDX11Object / NameDXGIObject set WKPDID_D3DDebugObjectName on an object once, when it is created. The D3D debug layer then prints the name
//    instead of a bare address when it reports a live object (ID3D11Debug::ReportLiveDeviceObjects) or complains about a bad binding.
//    Nothing is done per frame, and in release builds every call is an empty inline function.
//
// 2. ReportLiveDX11Objects / ReportLiveDXGIObjects are called once, at renderer teardown, see DX11Factory in dx11.factory.cpp.
//    The output goes to the debugger output window through the debug layer. Both are no-ops unless the device was created with the debug layer (see OS::IsDebugging).

#include <rococo.types.h>

struct ID3D11DeviceChild;
struct ID3D11Device;
struct IDXGIObject;

namespace Rococo::DX11
{
#ifdef _DEBUG
	// Sets the debug name of a device child (texture, view, buffer, shader, input layout, state...). Ignores nullptr. The name is copied by the debug layer
	void NameDX11Object(ID3D11DeviceChild* object, cstr name);

	// Sets the debug name to "name.suffix", for example NameDX11Object(tx, "GBuffer normals", "srv") yields "GBuffer normals.srv"
	void NameDX11Object(ID3D11DeviceChild* object, cstr name, cstr suffix);

	// Same as NameDX11Object, but for DXGI objects such as swap chains
	void NameDXGIObject(IDXGIObject* object, cstr name);

	// Calls ID3D11Debug::ReportLiveDeviceObjects(D3D11_RLDO_DETAIL | D3D11_RLDO_IGNORE_INTERNAL).
	// Call it after the renderer has released its objects and the immediate context has been cleared and flushed. The debug interface is released before returning.
	// The device and its immediate context are always listed, as the caller still holds them. Anything else listed has leaked.
	// Never throws, as it is meant for destructors.
	void ReportLiveDX11Objects(ID3D11Device& device);

	// Calls IDXGIDebug::ReportLiveObjects(DXGI_DEBUG_ALL, DXGI_DEBUG_RLO_DETAIL | DXGI_DEBUG_RLO_IGNORE_INTERNAL). Call it after the device has been released. Never throws
	void ReportLiveDXGIObjects();
#else
	inline void NameDX11Object(ID3D11DeviceChild*, cstr) {}
	inline void NameDX11Object(ID3D11DeviceChild*, cstr, cstr) {}
	inline void NameDXGIObject(IDXGIObject*, cstr) {}
	inline void ReportLiveDX11Objects(ID3D11Device&) {}
	inline void ReportLiveDXGIObjects() {}
#endif
}
