#include "xmx_ui.h"

#include <d3dcompiler.h>

namespace hsf::xmx::controlui {
namespace {
// The packed fallback uses premultiplied UI in the final buffer's format and colour space.
// Only Control's UI alpha identifies HUD pixels. Differences introduced by NR
// outside that mask must never bring the real frame into a generated one.
// At partially covered pixels solve Final = UI + (1 - alpha) * Scene in PQ
// using the alpha that actually fits in A2. If no scene is available, retain
// the displayed colour at the supplied coverage as an approximation.
constexpr char SHADER[] = R"(
Texture2D<float4> Final : register(t0);
Texture2D<float4> Scene : register(t1);
Texture2D<float4> UI : register(t2);
RWTexture2D<float4> Out : register(u0);
cbuffer Params : register(b0) { uint HasScene; };

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
  uint w, h;
  Out.GetDimensions(w, h);
  if (id.x >= w || id.y >= h) return;
  float coverage = UI.Load(int3(id.xy, 0)).a;
  float a = (coverage > 0 && coverage <= 1) ? round(coverage * 3.f) / 3.f : 0.f;
  float3 rgb = 0;
  [branch] if (a > 0) {
    float3 finalColor = Final.Load(int3(id.xy, 0)).rgb;
    rgb = finalColor * a;
    [branch] if (HasScene && a < 1)
      rgb = clamp(finalColor - (1.f - a) * Scene.Load(int3(id.xy, 0)).rgb, 0.f, a);
  }
  Out[id.xy] = float4(rgb, a);
}
)";
}  // namespace

HRESULT Pass::Init(ID3D12Device* device) {
  device_ = device;
  const D3D12_DESCRIPTOR_RANGE ranges[] = {{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 3, 0, 0, 0},
                                            {D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, 3}};
  D3D12_ROOT_PARAMETER params[2]{};
  params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
  params[0].DescriptorTable = {2, ranges};
  params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
  params[1].Constants.Num32BitValues = 1;
  const D3D12_ROOT_SIGNATURE_DESC desc{2, params, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE};
  const auto serialize = reinterpret_cast<PFN_D3D12_SERIALIZE_ROOT_SIGNATURE>(
      GetProcAddress(GetModuleHandleW(L"d3d12.dll"), "D3D12SerializeRootSignature"));
  if (!serialize) return E_NOINTERFACE;
  Microsoft::WRL::ComPtr<ID3DBlob> signature, code;
  HRESULT hr = serialize(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &signature, nullptr);
  if (FAILED(hr)) return hr;
  hr = device->CreateRootSignature(0, signature->GetBufferPointer(), signature->GetBufferSize(), IID_PPV_ARGS(&root_));
  if (FAILED(hr)) return hr;
  hr = D3DCompile(SHADER, sizeof(SHADER) - 1, "hsf_control_ui", nullptr, nullptr, "main", "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, nullptr);
  if (FAILED(hr)) return hr;
  D3D12_COMPUTE_PIPELINE_STATE_DESC pso{};
  pso.pRootSignature = root_.Get();
  pso.CS = {code->GetBufferPointer(), code->GetBufferSize()};
  if (FAILED(hr = device->CreateComputePipelineState(&pso, IID_PPV_ARGS(&pipeline_)))) return hr;
  const D3D12_DESCRIPTOR_HEAP_DESC heap{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, SLOTS * VIEWS, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
  stride_ = device->GetDescriptorHandleIncrementSize(heap.Type);
  return device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&heap_));
}

void Pass::Record(ID3D12GraphicsCommandList* list, uint64_t frame, ID3D12Resource* back, ID3D12Resource* hudless,
                  ID3D12Resource* ui, ID3D12Resource* output) {
  const auto first = static_cast<UINT>(frame % SLOTS) * VIEWS;
  auto cpu = heap_->GetCPUDescriptorHandleForHeapStart();
  cpu.ptr += static_cast<SIZE_T>(first) * stride_;
  const auto read = [&](ID3D12Resource* resource, DXGI_FORMAT format) {
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Texture2D.MipLevels = 1;
    srv.Format = format;
    device_->CreateShaderResourceView(resource, &srv, cpu);
    cpu.ptr += stride_;
  };
  read(back, DXGI_FORMAT_R10G10B10A2_UNORM);
  read(hudless ? hudless : back, DXGI_FORMAT_R10G10B10A2_UNORM);
  read(ui, AlphaView(ui->GetDesc().Format));
  D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
  uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
  uav.Format = DXGI_FORMAT_R10G10B10A2_UNORM;
  device_->CreateUnorderedAccessView(output, nullptr, &uav, cpu);

  ID3D12DescriptorHeap* heaps[] = {heap_.Get()};
  list->SetDescriptorHeaps(1, heaps);
  list->SetComputeRootSignature(root_.Get());
  list->SetPipelineState(pipeline_.Get());
  auto gpu = heap_->GetGPUDescriptorHandleForHeapStart();
  gpu.ptr += static_cast<UINT64>(first) * stride_;
  list->SetComputeRootDescriptorTable(0, gpu);
  list->SetComputeRoot32BitConstant(1, hudless ? 1u : 0u, 0);
  const auto d = output->GetDesc();
  list->Dispatch((static_cast<UINT>(d.Width) + 7) / 8, (d.Height + 7) / 8, 1);
}
}  // namespace hsf::xmx::controlui
