// Verify automatic UI selection, then copy all 256 alpha values through D3D12 WARP.
#include "../src/xmx_ui.h"

#include <dxgi1_6.h>
#include <wrl/client.h>

#include <cstdint>
#include <cstdio>

using Microsoft::WRL::ComPtr;

namespace {
constexpr UINT W = 64, H = 4, PITCH = D3D12_TEXTURE_DATA_PITCH_ALIGNMENT;
static_assert(W * sizeof(uint32_t) == PITCH && W * H == 256);
constexpr DXGI_FORMAT HDR = DXGI_FORMAT_R10G10B10A2_UNORM;
constexpr auto UI_READ = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;

void Check(HRESULT hr) {
  if (FAILED(hr)) throw hr;
}

ComPtr<ID3D12Resource> Make(ID3D12Device* device, D3D12_HEAP_TYPE heap, D3D12_RESOURCE_STATES state, DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN) {
  const bool buffer = format == DXGI_FORMAT_UNKNOWN;
  const D3D12_HEAP_PROPERTIES properties{heap};
  D3D12_RESOURCE_DESC d{};
  d.Dimension = buffer ? D3D12_RESOURCE_DIMENSION_BUFFER : D3D12_RESOURCE_DIMENSION_TEXTURE2D;
  d.Width = buffer ? PITCH * H : W;
  d.Height = buffer ? 1 : H;
  d.Format = format;
  d.DepthOrArraySize = d.MipLevels = 1;
  d.SampleDesc.Count = 1;
  d.Layout = buffer ? D3D12_TEXTURE_LAYOUT_ROW_MAJOR : D3D12_TEXTURE_LAYOUT_UNKNOWN;
  ComPtr<ID3D12Resource> resource;
  Check(device->CreateCommittedResource(&properties, D3D12_HEAP_FLAG_NONE, &d, state, nullptr, IID_PPV_ARGS(&resource)));
  return resource;
}

void Transition(ID3D12GraphicsCommandList* list, ID3D12Resource* texture, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to) {
  D3D12_RESOURCE_BARRIER barrier{};
  barrier.Transition = {texture, 0, from, to};
  list->ResourceBarrier(1, &barrier);
}

void Transfer(ID3D12GraphicsCommandList* list, ID3D12Resource* texture, ID3D12Resource* buffer, bool upload) {
  D3D12_TEXTURE_COPY_LOCATION tex{texture, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}};
  D3D12_TEXTURE_COPY_LOCATION buf{buffer, D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, {}};
  buf.PlacedFootprint = {0, {texture->GetDesc().Format, W, H, 1, PITCH}};
  if (upload) {
    list->CopyTextureRegion(&tex, 0, 0, 0, &buf, nullptr);
    Transition(list, texture, D3D12_RESOURCE_STATE_COPY_DEST, UI_READ);
  } else {
    Transition(list, texture, UI_READ, D3D12_RESOURCE_STATE_COPY_SOURCE);
    list->CopyTextureRegion(&buf, 0, 0, 0, &tex, nullptr);
    Transition(list, texture, D3D12_RESOURCE_STATE_COPY_SOURCE, UI_READ);
  }
}

bool CheckRGBA8(const D3D12_RESOURCE_DESC& valid) {
  using hsf::xmx::ui::Compatible;
  auto hdr = valid, bgra = valid;
  hdr.Format = HDR;
  bgra.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  if (!Compatible(valid, hdr, hdr) || !Compatible(valid, valid, valid) || !Compatible(valid, bgra, bgra)) return false;
  if (Compatible(valid, hdr, valid) || Compatible(valid, valid, bgra)) return false;
  auto other = hdr;
  other.Format = DXGI_FORMAT_R10G10B10A2_TYPELESS;
  if (!Compatible(valid, other, hdr)) return false;
  other.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
  if (Compatible(valid, other, other)) return false;
  other = valid;
  other.Width = other.Height = 1;
  if (Compatible(other, other, other)) return false;
  const auto rejects = [&](auto change) {
    auto d = valid;
    change(d);
    return !Compatible(d, hdr, hdr);
  };
  return rejects([](auto& d) { d.Width++; }) &&
         rejects([](auto& d) { d.Height++; }) &&
         rejects([](auto& d) { d.Format = DXGI_FORMAT_R8_UNORM; }) &&
         rejects([](auto& d) { d.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB; }) &&
         rejects([](auto& d) { d.Format = DXGI_FORMAT_R8G8B8A8_TYPELESS; }) &&
         rejects([](auto& d) { d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; }) &&
         rejects([](auto& d) { d.Format = HDR; }) &&
         rejects([](auto& d) { d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE3D; }) &&
         rejects([](auto& d) { d.DepthOrArraySize = 2; }) &&
         rejects([](auto& d) { d.MipLevels = 2; }) &&
         rejects([](auto& d) { d.SampleDesc.Count = 4; }) &&
         rejects([](auto& d) { d.Flags = D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE; });
}
bool CheckTags() {
  using namespace hsf::xmx::ui;
  if (!FullExtent(0, 0, W, H, W, H) || !FullExtent(0, 0, 0, 0, W, H) ||
      FullExtent(1, 0, W, H, W, H) || FullExtent(0, 1, W, H, W, H) ||
      FullExtent(0, 0, W - 1, H, W, H) || FullExtent(0, 0, W, 0, W, H)) return false;
  Tags tags;
  int a{}, b{};
  tags.Record(&a, 0, UI_READ, W, H, 100);
  tags.Record(&b, 0, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE, W, H, 102);
  const auto first = tags.Take(&a, W, H, 105);
  const auto second = tags.Take(&b, W, H, 106);
  if (!Pair(first.id, second.id) || first.state != UI_READ || second.state != D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE) return false;
  if (tags.Take(&a, W, H, 107).id || Pair(first.id, 0) || Pair(0, 0)) return false;

  tags.Record(&a, 0, UI_READ, W, H, 110);
  tags.Record(&b, 1, UI_READ, W, H, 111);
  tags.Record(nullptr, 0, 0, 0, 0, 112);
  const auto other = tags.Take(&b, W, H, 113);
  if (!other.id || Pair(first.id, other.id) || tags.Take(&a, W, H, 113).id) return false;

  tags.Record(&a, 0, UI_READ, W, H, 120);
  if (tags.Take(&a, W + 1, H, 121).id || tags.Take(&a, W, H, 122).id) return false;
  tags.Record(&a, 0, UI_READ, W, H, 123);
  tags.Record(&a, 0, UINT32_MAX, W, H, 124);
  if (tags.Take(&a, W, H, 125).id) return false;
  tags.Record(&a, 0, D3D12_RESOURCE_STATE_DEPTH_WRITE, W, H, 126);
  if (tags.Take(&a, W, H, 127).id) return false;
  tags.Record(&a, 0, UI_READ, W, H, 130);
  return !tags.Take(&a, W, H, 631).id;
}
}  // namespace

int wmain() try {
  if (!CheckTags()) {
    std::puts("FAIL UI tag lifetime, pairing or subrect");
    return 1;
  }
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
  const auto ui = Make(device.Get(), D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST, DXGI_FORMAT_R8G8B8A8_UNORM);
  if (!CheckRGBA8(ui->GetDesc())) {
    std::puts("FAIL RGBA8 input validation");
    return 1;
  }
  const auto raw_ui = Make(device.Get(), D3D12_HEAP_TYPE_DEFAULT, UI_READ, DXGI_FORMAT_R8G8B8A8_UNORM);
  const auto up = Make(device.Get(), D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
  const auto down = Make(device.Get(), D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
  const auto pixel = [](UINT x, UINT y) {
    const UINT a = y * W + x;
    return (a / (2 + y)) | ((a / 4) << 8) | ((a - a / 5) << 16) | (a << 24);
  };
  void* data = nullptr;
  Check(up->Map(0, nullptr, &data));
  for (UINT y = 0; y < H; ++y) {
    auto* row = reinterpret_cast<uint32_t*>(static_cast<char*>(data) + y * PITCH);
    for (UINT x = 0; x < W; ++x) row[x] = pixel(x, y);
  }
  up->Unmap(0, nullptr);
  Transfer(list.Get(), ui.Get(), up.Get(), true);
  // The native path copies every channel of the original texture without the A2 conversion.
  Transition(list.Get(), ui.Get(), UI_READ, D3D12_RESOURCE_STATE_COPY_SOURCE);
  Transition(list.Get(), raw_ui.Get(), UI_READ, D3D12_RESOURCE_STATE_COPY_DEST);
  list->CopyResource(raw_ui.Get(), ui.Get());
  Transition(list.Get(), raw_ui.Get(), D3D12_RESOURCE_STATE_COPY_DEST, UI_READ);
  Transition(list.Get(), ui.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, UI_READ);
  Transfer(list.Get(), raw_ui.Get(), down.Get(), false);
  Check(list->Close());
  ID3D12CommandList* lists[] = {list.Get()};
  queue->ExecuteCommandLists(1, lists);
  Check(queue->Signal(fence.Get(), 1));
  Check(fence->SetEventOnCompletion(1, nullptr));
  Check(device->GetDeviceRemovedReason());

  Check(down->Map(0, nullptr, &data));
  bool ok = true;
  for (UINT y = 0; y < H; ++y) {
    const auto* row = reinterpret_cast<const uint32_t*>(static_cast<const char*>(data) + y * PITCH);
    for (UINT x = 0; x < W; ++x) {
      if (row[x] != pixel(x, y)) {
        std::printf("FAIL RGBA8 copy pixel %u,%u: got %08x expected %08x\n", x, y, row[x], pixel(x, y));
        ok = false;
      }
    }
  }
  down->Unmap(0, nullptr);
  if (ok) std::puts("Automatic UI checks passed for SDR, HDR10, tag lifetime, pairing and exact RGBA8 copies (all 256 alpha values)");
  return ok ? 0 : 1;
} catch (HRESULT hr) {
  std::printf("FAIL D3D12 call: 0x%08lx\n", hr);
  return 1;
}
