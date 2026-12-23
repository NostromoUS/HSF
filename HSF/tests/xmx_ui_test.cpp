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

void Transition(ID3D12GraphicsCommandList* list, ID3D12Resource* texture, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to) {
  D3D12_RESOURCE_BARRIER barrier{};
  barrier.Transition = {texture, 0, from, to};
  list->ResourceBarrier(1, &barrier);
}

void Transfer(ID3D12GraphicsCommandList* list, ID3D12Resource* texture, ID3D12Resource* buffer, UINT index, bool upload,
              D3D12_RESOURCE_STATES source_state = UI_WRITE) {
  D3D12_TEXTURE_COPY_LOCATION tex{texture, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}};
  D3D12_TEXTURE_COPY_LOCATION buf{buffer, D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, {}};
  buf.PlacedFootprint = {index * STRIDE, {texture->GetDesc().Format, W, H, 1, PITCH}};
  if (upload) {
    list->CopyTextureRegion(&tex, 0, 0, 0, &buf, nullptr);
    Transition(list, texture, D3D12_RESOURCE_STATE_COPY_DEST, UI_READ);
  } else {
    Transition(list, texture, source_state, D3D12_RESOURCE_STATE_COPY_SOURCE);
    list->CopyTextureRegion(&buf, 0, 0, 0, &tex, nullptr);
    Transition(list, texture, D3D12_RESOURCE_STATE_COPY_SOURCE, source_state);
  }
}

bool CheckRGBA8(const D3D12_RESOURCE_DESC& valid) {
  using hsf::xmx::controlui::CanUseRGBA8;
  if (!CanUseRGBA8(valid, W, H) || CanUseRGBA8(valid, W + 1, H) || CanUseRGBA8(valid, W, H + 1)) return false;
  const auto rejects = [&](auto change) {
    auto d = valid;
    change(d);
    return !CanUseRGBA8(d, W, H);
  };
  return rejects([](auto& d) { d.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB; }) &&
         rejects([](auto& d) { d.Format = DXGI_FORMAT_R8G8B8A8_TYPELESS; }) &&
         rejects([](auto& d) { d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; }) &&
         rejects([](auto& d) { d.Format = HDR; }) &&
         rejects([](auto& d) { d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE3D; }) &&
         rejects([](auto& d) { d.DepthOrArraySize = 2; }) &&
         rejects([](auto& d) { d.MipLevels = 2; }) &&
         rejects([](auto& d) { d.SampleDesc.Count = 4; }) &&
         rejects([](auto& d) { d.Flags = D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE; });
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
  if (!CheckRGBA8(ui->GetDesc())) {
    std::puts("FAIL RGBA8 input validation");
    return 1;
  }
  const auto raw_ui = Make(device.Get(), D3D12_HEAP_TYPE_DEFAULT, UI_READ, DXGI_FORMAT_R8G8B8A8_UNORM);
  const auto out = Make(device.Get(), D3D12_HEAP_TYPE_DEFAULT, UI_WRITE, HDR);
  const auto up = Make(device.Get(), D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
  const auto down = Make(device.Get(), D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
  // Straddle each rounding boundary of 2-bit alpha. UI RGB is deliberately unrelated to the display colours.
  constexpr UINT alpha[W] = {0, 42, 43, 127, 128, 212, 213, 255};
  const auto pixel = [&](UINT x, UINT y) {
    const UINT a = alpha[x];
    return (a / (2 + y)) | ((a / 4) << 8) | ((a - a / 5) << 16) | (a << 24);
  };
  void* data = nullptr;
  Check(up->Map(0, nullptr, &data));
  for (UINT y = 0; y < H; ++y) {
    auto* row = reinterpret_cast<uint32_t*>(static_cast<char*>(data) + y * PITCH);
    for (UINT x = 0; x < W; ++x) {
      row[x] = 750u | (480u << 10) | (240u << 20) | (3u << 30);
      row[STRIDE / 4 + x] = 300u | (570u << 10) | (900u << 20) | (3u << 30);
      row[2 * STRIDE / 4 + x] = pixel(x, y);
    }
  }
  up->Unmap(0, nullptr);
  Transfer(list.Get(), back.Get(), up.Get(), 0, true);
  Transfer(list.Get(), scene.Get(), up.Get(), 1, true);
  Transfer(list.Get(), ui.Get(), up.Get(), 2, true);
  // The native path copies every channel of the original texture without the A2 conversion.
  Transition(list.Get(), ui.Get(), UI_READ, D3D12_RESOURCE_STATE_COPY_SOURCE);
  Transition(list.Get(), raw_ui.Get(), UI_READ, D3D12_RESOURCE_STATE_COPY_DEST);
  list->CopyResource(raw_ui.Get(), ui.Get());
  Transition(list.Get(), raw_ui.Get(), D3D12_RESOURCE_STATE_COPY_DEST, UI_READ);
  Transition(list.Get(), ui.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, UI_READ);
  Transfer(list.Get(), raw_ui.Get(), down.Get(), 2, false, UI_READ);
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
  for (UINT y = 0; y < H; ++y) {
    const auto* row = reinterpret_cast<const uint32_t*>(static_cast<const char*>(data) + 2 * STRIDE + y * PITCH);
    for (UINT x = 0; x < W; ++x) {
      if (row[x] != pixel(x, y)) {
        std::printf("FAIL RGBA8 copy pixel %u,%u: got %08x expected %08x\n", x, y, row[x], pixel(x, y));
        ok = false;
      }
    }
  }
  if (ok) std::puts("Control-RR RGBA8 validation and exact colour and alpha copy passed");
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
