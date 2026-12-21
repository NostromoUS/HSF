// Exercise the Control-RR UI pass on D3D12 WARP, including pixels where NR changed the scene but the UI is transparent.
#include "../src/xmx_ui.h"

#include <dxgi1_6.h>
#include <wrl/client.h>

#include <cstdint>
#include <cstdio>

using Microsoft::WRL::ComPtr;

namespace {
constexpr UINT W = 8, H = 2, PITCH = D3D12_TEXTURE_DATA_PITCH_ALIGNMENT, STRIDE = PITCH * H;
static_assert(STRIDE % D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT == 0);
constexpr DXGI_FORMAT HDR = DXGI_FORMAT_R10G10B10A2_UNORM;
constexpr auto UI_READ = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
constexpr auto UI_WRITE = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
static_assert(hsf::xmx::controlui::AlphaView(DXGI_FORMAT_R8_UNORM) == DXGI_FORMAT_UNKNOWN);
static_assert(hsf::xmx::controlui::AlphaView(DXGI_FORMAT_R16G16B16A16_TYPELESS) == DXGI_FORMAT_R16G16B16A16_FLOAT);

void Check(HRESULT hr) {
  if (FAILED(hr)) throw hr;
}

ComPtr<ID3D12Resource> Make(ID3D12Device* device, D3D12_HEAP_TYPE heap, D3D12_RESOURCE_STATES state, DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN) {
  const bool buffer = format == DXGI_FORMAT_UNKNOWN;
  const D3D12_HEAP_PROPERTIES properties{heap};
  D3D12_RESOURCE_DESC d{};
  d.Dimension = buffer ? D3D12_RESOURCE_DIMENSION_BUFFER : D3D12_RESOURCE_DIMENSION_TEXTURE2D;
  d.Width = buffer ? 3 * STRIDE : W;
  d.Height = buffer ? 1 : H;
  d.Format = format;
  d.DepthOrArraySize = d.MipLevels = 1;
  d.SampleDesc.Count = 1;
  d.Layout = buffer ? D3D12_TEXTURE_LAYOUT_ROW_MAJOR : D3D12_TEXTURE_LAYOUT_UNKNOWN;
  if (state == UI_WRITE) d.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
  ComPtr<ID3D12Resource> resource;
  Check(device->CreateCommittedResource(&properties, D3D12_HEAP_FLAG_NONE, &d, state, nullptr, IID_PPV_ARGS(&resource)));
  return resource;
}

void Transfer(ID3D12GraphicsCommandList* list, ID3D12Resource* texture, ID3D12Resource* buffer, UINT index, bool upload) {
  D3D12_TEXTURE_COPY_LOCATION tex{texture, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}};
  D3D12_TEXTURE_COPY_LOCATION buf{buffer, D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, {}};
  buf.PlacedFootprint = {index * STRIDE, {texture->GetDesc().Format, W, H, 1, PITCH}};
  D3D12_RESOURCE_BARRIER barrier{};
  barrier.Transition = {texture, 0, UI_WRITE, D3D12_RESOURCE_STATE_COPY_SOURCE};
  if (upload) {
    list->CopyTextureRegion(&tex, 0, 0, 0, &buf, nullptr);
    barrier.Transition = {texture, 0, D3D12_RESOURCE_STATE_COPY_DEST, UI_READ};
  } else {
    list->ResourceBarrier(1, &barrier);
    list->CopyTextureRegion(&buf, 0, 0, 0, &tex, nullptr);
    barrier.Transition = {texture, 0, D3D12_RESOURCE_STATE_COPY_SOURCE, UI_WRITE};
  }
  list->ResourceBarrier(1, &barrier);
}
}  // namespace

int wmain() try {
  ComPtr<IDXGIFactory4> factory;
  ComPtr<IDXGIAdapter> warp;
  ComPtr<ID3D12Device> device;
  if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory))) || FAILED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp))) ||
      FAILED(D3D12CreateDevice(warp.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)))) {
    std::puts("no D3D12 WARP device");
    return 2;
  }
  ComPtr<ID3D12CommandQueue> queue;
  ComPtr<ID3D12CommandAllocator> allocator;
  ComPtr<ID3D12GraphicsCommandList> list;
  ComPtr<ID3D12Fence> fence;
  D3D12_COMMAND_QUEUE_DESC queue_desc{};
  Check(device->CreateCommandQueue(&queue_desc, IID_PPV_ARGS(&queue)));
  Check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)));
  Check(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(&list)));
  Check(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)));
  hsf::xmx::controlui::Pass pass;
  Check(pass.Init(device.Get()));

  const auto back = Make(device.Get(), D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST, HDR);
  const auto scene = Make(device.Get(), D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST, HDR);
  const auto ui = Make(device.Get(), D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST, DXGI_FORMAT_R8G8B8A8_UNORM);
  const auto out = Make(device.Get(), D3D12_HEAP_TYPE_DEFAULT, UI_WRITE, HDR);
  const auto up = Make(device.Get(), D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
  const auto down = Make(device.Get(), D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
  // Straddle each rounding boundary of 2-bit alpha. UI RGB is deliberately unrelated to the display colours.
  constexpr UINT alpha[W] = {0, 42, 43, 127, 128, 212, 213, 255};
  void* data = nullptr;
  Check(up->Map(0, nullptr, &data));
  for (UINT y = 0; y < H; ++y) {
    auto* row = reinterpret_cast<uint32_t*>(static_cast<char*>(data) + y * PITCH);
    for (UINT x = 0; x < W; ++x) {
      row[x] = 750u | (480u << 10) | (240u << 20) | (3u << 30);
      row[STRIDE / 4 + x] = 300u | (570u << 10) | (900u << 20) | (3u << 30);
      row[2 * STRIDE / 4 + x] = 0x0000ff00u | (alpha[x] << 24);
    }
  }
  up->Unmap(0, nullptr);
  Transfer(list.Get(), back.Get(), up.Get(), 0, true);
  Transfer(list.Get(), scene.Get(), up.Get(), 1, true);
  Transfer(list.Get(), ui.Get(), up.Get(), 2, true);
  for (UINT i = 0; i < 2; ++i) {
    pass.Record(list.Get(), i, back.Get(), i ? nullptr : scene.Get(), ui.Get(), out.Get());
    Transfer(list.Get(), out.Get(), down.Get(), i, false);
  }
  Check(list->Close());
  ID3D12CommandList* lists[] = {list.Get()};
  queue->ExecuteCommandLists(1, lists);
  Check(queue->Signal(fence.Get(), 1));
  Check(fence->SetEventOnCompletion(1, nullptr));
  Check(device->GetDeviceRemovedReason());

  // With the scene, intermediate alpha exercises both ends of the premultiplied clamp. Without it, scale final colour by alpha.
  constexpr UINT expected[2][4][3] = {{{0, 0, 0}, {341, 100, 0}, {650, 290, 0}, {750, 480, 240}},
                                     {{0, 0, 0}, {250, 160, 80}, {500, 320, 160}, {750, 480, 240}}};
  Check(down->Map(0, nullptr, &data));
  bool ok = true;
  for (UINT i = 0; i < 2; ++i) {
    for (UINT y = 0; y < H; ++y) {
      const auto* row = reinterpret_cast<const uint32_t*>(static_cast<const char*>(data) + i * STRIDE + y * PITCH);
      for (UINT x = 0; x < W; ++x) {
        const UINT a = x / 2;
        const auto& rgb = expected[i][a];
        const UINT want = rgb[0] | (rgb[1] << 10) | (rgb[2] << 20) | (a << 30);
        if (row[x] != want) {
          std::printf("FAIL pass %u pixel %u,%u: got %08x expected %08x\n", i, x, y, row[x], want);
          ok = false;
        }
      }
    }
  }
  down->Unmap(0, nullptr);
  if (ok) std::puts("Control-RR XeFG UI conversion passed with and without the HUD-less image");
  return ok ? 0 : 1;
} catch (HRESULT hr) {
  std::printf("FAIL D3D12 call: 0x%08lx\n", hr);
  return 1;
}
