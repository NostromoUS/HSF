// UI input for XeFG's BACKBUFFER_UITEXTURE mode on the Control-RR HDR10 bridge.
#pragma once

#include <d3d12.h>
#include <wrl/client.h>

#include <cstdint>

namespace hsf::xmx::controlui {

// The HDR10 packing fallback reads the alpha channel of Control's UI.
constexpr DXGI_FORMAT AlphaView(DXGI_FORMAT format) {
  switch (format) {
    case DXGI_FORMAT_R8G8B8A8_TYPELESS: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS: return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS: return DXGI_FORMAT_R10G10B10A2_UNORM;
    case DXGI_FORMAT_R16G16B16A16_TYPELESS: return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
    case DXGI_FORMAT_R10G10B10A2_UNORM:
    case DXGI_FORMAT_R16G16B16A16_FLOAT:
    case DXGI_FORMAT_R16G16B16A16_UNORM:
    case DXGI_FORMAT_R32G32B32A32_FLOAT: return format;
    default: return DXGI_FORMAT_UNKNOWN;
  }
}

inline bool Usable(const D3D12_RESOURCE_DESC& d, UINT width, UINT height) {
  return width > 1 && height > 1 && d.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D &&
         d.Width == width && d.Height == height && d.DepthOrArraySize == 1 && d.SampleDesc.Count == 1 &&
         !(d.Flags & D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE) && AlphaView(d.Format) != DXGI_FORMAT_UNKNOWN;
}

// Match only the exact Control-RR texture we observed at NGX. Capture uses
// CopyResource into a single-mip texture, preserving all four UNORM channels.
inline bool CanUseRGBA8(const D3D12_RESOURCE_DESC& d, UINT width, UINT height) {
  return d.Format == DXGI_FORMAT_R8G8B8A8_UNORM && d.MipLevels == 1 && d.SampleDesc.Quality == 0 &&
         Usable(d, width, height);
}

class Pass {
 public:
  HRESULT Init(ID3D12Device* device);
  // All inputs shader-readable, output R10G10B10A2_UNORM in UAV state.
  // One dispatch per real frame. No readback or extra passes on interpolated frames.
  void Record(ID3D12GraphicsCommandList* list, uint64_t frame, ID3D12Resource* back, ID3D12Resource* hudless,
              ID3D12Resource* ui, ID3D12Resource* output);

 private:
  static constexpr UINT SLOTS = 32, VIEWS = 4;
  Microsoft::WRL::ComPtr<ID3D12Device> device_;
  Microsoft::WRL::ComPtr<ID3D12RootSignature> root_;
  Microsoft::WRL::ComPtr<ID3D12PipelineState> pipeline_;
  Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> heap_;
  UINT stride_{};
};

}  // namespace hsf::xmx::controlui
