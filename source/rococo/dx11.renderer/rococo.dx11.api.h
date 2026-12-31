#ifndef ROCOCO_DX11_API_H
#define ROCOCO_DX11_API_H

#include <dxgi1_2.h>

namespace Rococo
{
   struct IExpandingBuffer;

   namespace DX11
   {
      D3D11_TEXTURE2D_DESC GetDepthDescription(HWND hWnd);
      DXGI_SWAP_CHAIN_DESC MakeSwapChainDescription(HWND hWnd);

      ID3D11DepthStencilState* CreateGuiDepthStencilState(ID3D11Device& device);
      ID3D11DepthStencilState* CreateObjectDepthStencilState(ID3D11Device& device);
	  ID3D11DepthStencilState* CreateObjectDepthStencilState_NoWrite(ID3D11Device& device);
	  ID3D11DepthStencilState* CreateNoDepthCheckOrWrite(ID3D11Device& device);

      const D3D11_INPUT_ELEMENT_DESC* const GetGuiVertexDesc();
      const uint32 NumberOfGuiVertexElements();

      const D3D11_INPUT_ELEMENT_DESC* const GetObjectVertexDesc();
      const uint32 NumberOfObjectVertexElements();

      const D3D11_INPUT_ELEMENT_DESC* const GetSkinnedObjectVertexDesc();
      const uint32 NumberOfSkinnedObjectVertexElements();

      const D3D11_INPUT_ELEMENT_DESC* GetPhongObjectVertexDesc();
      uint32 NumberOfPhongObjectVertexElements();

	  const D3D11_INPUT_ELEMENT_DESC* const GetParticleVertexDesc();
	  const uint32 NumberOfParticleVertexElements();

	  const D3D11_INPUT_ELEMENT_DESC* const GetSkyVertexDesc();
	  const uint32 NumberOfSkyVertexElements();

      ID3D11RasterizerState* CreateSpriteRasterizer(ID3D11Device& device);
      ID3D11RasterizerState* CreateObjectRasterizer(ID3D11Device& device);
	  ID3D11RasterizerState* CreateTwoSidedObjectRasterizer(ID3D11Device& device);
	  ID3D11RasterizerState* CreateParticleRasterizer(ID3D11Device& device);
	  ID3D11RasterizerState* CreateShadowRasterizer(ID3D11Device& device);
	  ID3D11RasterizerState* CreateShadowRasterizer(ID3D11Device& device, int32 depthBias, float slopeScaledBias, float depthBiasClamp, bool isTwoSided = false);
	  ID3D11RasterizerState* CreateSkyRasterizer(ID3D11Device& device);
	  ID3D11BlendState* CreateAlphaAdditiveBlend(ID3D11Device& device);
      ID3D11BlendState* CreateAlphaBlend(ID3D11Device& device);
      ID3D11BlendState* CreateNoBlend(ID3D11Device& device);
	  ID3D11BlendState* CreatePlasmaBlend(ID3D11Device& device);
	  ID3D11BlendState* CreateAdditiveBlend(ID3D11Device& device);

      ROCOCO_INTERFACE ICountdownConfirmationDialog
      {
         virtual DWORD DoModal(HWND owner /* the owner is greyed out during modal operation */, cstr title, cstr hint, int countdown) = 0;
         virtual void Free() = 0;
      };

      ICountdownConfirmationDialog* CreateCountdownConfirmationDialog();

      struct TextureBind
      {
         D3D11_TEXTURE2D_DESC desc = { 0 };
         ID3D11Texture2D* texture = nullptr;
         ID3D11ShaderResourceView* shaderView = nullptr;
		 ID3D11RenderTargetView* renderView = nullptr;
		 ID3D11DepthStencilView* depthView = nullptr;
		 ID3D11UnorderedAccessView* uav = nullptr;
      };

	  struct IColourBitmapLoadEvent
	  {
		  virtual void OnLoad(const RGBAb* pixels, const Vec2i& span) = 0;
	  };
   } // DX11
} // Rococo

#endif // ROCOCO_DX11_API_H
