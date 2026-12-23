// XeFG's BACKBUFFER_UITEXTURE needs a complete colour + alpha image for each
// real frame. The NGX resource is authoritative. A tag supplies its state only.
#pragma once
#include <windows.h>
#include <d3d12.h>

#include <array>
#include <cstdint>

namespace hsf::xmx::ui {

constexpr bool FullExtent(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t width, uint32_t height) {
  return !x && !y && ((!w && !h) || (w == width && h == height));
}
constexpr bool Pair(uint64_t previous, uint64_t next) { return previous && previous == next; }

inline DXGI_FORMAT ColourFormat(DXGI_FORMAT format) {
  switch (format) {
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:
    case DXGI_FORMAT_R8G8B8A8_UNORM: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:
    case DXGI_FORMAT_B8G8R8A8_UNORM: return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS:
    case DXGI_FORMAT_R10G10B10A2_UNORM: return DXGI_FORMAT_R10G10B10A2_UNORM;
    default: return DXGI_FORMAT_UNKNOWN;
  }
}
inline bool Compatible(const D3D12_RESOURCE_DESC& texture, const D3D12_RESOURCE_DESC& back, const D3D12_RESOURCE_DESC& output) {
  const auto full = [&](const D3D12_RESOURCE_DESC& d) {
    return d.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D && d.SampleDesc.Count == 1 && d.DepthOrArraySize == 1 && d.MipLevels == 1 &&
           d.Width == output.Width && d.Height == output.Height;
  };
  return output.Width > 1 && output.Height > 1 && full(texture) && full(back) && full(output) &&
         texture.Format == DXGI_FORMAT_R8G8B8A8_UNORM && !(texture.Flags & D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE) &&
         ColourFormat(output.Format) != DXGI_FORMAT_UNKNOWN && ColourFormat(back.Format) == ColourFormat(output.Format);
}

struct Source {
  uint64_t id = 0;
  uint32_t state = UINT32_MAX;
};
constexpr uint64_t kExternal = 1ull << 63;
constexpr uint64_t kLifetimeMs = 500;

// Do not issue a barrier using an unspecified or unsupported state.
constexpr bool KnownState(uint32_t state) {
  return state == D3D12_RESOURCE_STATE_COMMON || state == D3D12_RESOURCE_STATE_RENDER_TARGET ||
         state == D3D12_RESOURCE_STATE_UNORDERED_ACCESS || state == D3D12_RESOURCE_STATE_COPY_SOURCE ||
         state == D3D12_RESOURCE_STATE_COPY_DEST || state == D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE ||
         state == D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE || state == D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE;
}

// Match a game tag to the same texture once at Evaluate. No reference to the
// game texture is held. Several frames can be queued ahead of presentation.
class Tags {
  struct Tag {
    const void* resource{};
    uint32_t viewport{}, state{}, width{}, height{};
    uint64_t time{};
  };
  SRWLOCK lock_ = SRWLOCK_INIT;
  std::array<Tag, 8> entries_{};
  uint32_t next_ = 0;

 public:
  void Record(const void* resource, uint32_t viewport, uint32_t state, uint32_t width, uint32_t height, uint64_t now) {
    AcquireSRWLockExclusive(&lock_);
    for (auto& tag : entries_)
      if (resource ? tag.resource == resource : tag.viewport == viewport) tag = {};
    if (resource && KnownState(state)) entries_[next_++ % entries_.size()] = {resource, viewport, state, width, height, now};
    ReleaseSRWLockExclusive(&lock_);
  }
  Source Take(const void* resource, uint32_t width, uint32_t height, uint64_t now) {
    Source result{};
    AcquireSRWLockExclusive(&lock_);
    for (auto& tag : entries_) {
      if (!resource || tag.resource != resource) continue;
      if (tag.width == width && tag.height == height && now - tag.time <= kLifetimeMs)
        result = {1ull + tag.viewport, tag.state};
      tag = {};
    }
    ReleaseSRWLockExclusive(&lock_);
    return result;
  }
};
inline Tags tags;

}  // namespace hsf::xmx::ui
