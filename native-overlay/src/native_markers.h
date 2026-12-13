#pragma once
#include <string_view>
#include "app_state.h"

namespace lmap {

// This is only the registration budget. The full catalog remains available through search.
inline constexpr size_t nativeMarkerLimit = 192;

uint32_t nativeBlipHash(std::string_view name);
NativePin makeNativeMarker(const OverlayAppState& state, MarkerRef ref);
std::vector<NativePin> selectNativeMarkers(const OverlayAppState& state, const PlayerTelemetry& tel,
                                           const NativeMapSnapshot& view);
void projectNativeMarkerHitTargets(OverlayAppState& state);
MarkerRef pickNativeMarker(const OverlayAppState& state, float x, float y, float radius);
MarkerRef markerAtMapReticle(const OverlayAppState& state);

} // namespace lmap
