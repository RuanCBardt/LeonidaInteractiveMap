#pragma once
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace lmap {

struct PlayerTelemetry {
    bool valid = false;
    double wx = 0.0;
    double wy = 0.0;
    double wz = 0.0;
    float pedHeadingRad = 0.0f;
    float camHeadingRad = 0.0f;
    float speedMs = 0.0f;
    bool inVehicle = false;
    bool screenFadedOut = false;
    bool waypointActive = false;
    float waypointX = 0.0f;
    float waypointY = 0.0f;
    uint64_t tickCount = 0;
};

struct WaypointRequest {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    bool preferMapSelection = false;
    bool hadWaypoint = false;
    float previousX = 0.0f;
    float previousY = 0.0f;
};

enum class WaypointStatus { None, Set, MapSelection, Unavailable, Unconfirmed };

struct NativePin {
    uint64_t id = 0;
    uint32_t style = 0;
    uint32_t sprite = 0;
    uint32_t modifier = 0;
    float scale = 1.0f;
    double wx = 0.0;
    double wy = 0.0;
    bool operator==(const NativePin&) const = default;
};

struct SharedBridge {
    void* gameBase = nullptr;
    uint32_t gameVersion = 0;

    std::mutex telemetryMtx;
    PlayerTelemetry telemetry;

    std::mutex mapMtx;
    std::optional<WaypointRequest> waypointRequest;
    std::atomic<WaypointStatus> waypointStatus{WaypointStatus::None};
    std::atomic<bool> nativePinsAvailable{false};
    std::vector<NativePin> desiredPins;
    uint64_t pinRevision = 0;
    std::unordered_set<uint64_t> registeredPins;

    std::atomic<bool> menuOpen{false};
    std::atomic<bool> nativeMapOpen{false};
    std::atomic<bool> toggleMenuRequested{false};
    std::atomic<bool> toggleOverlayRequested{false};
    std::atomic<bool> quickSourceRequested{false};
    std::atomic<int>  syncDelayNudge{0};  // +/- steps from '[' and ']' hotkeys
    std::atomic<bool> shutdownRequested{false};

    void updateTelemetry(const PlayerTelemetry& t) {
        std::lock_guard<std::mutex> lk(telemetryMtx);
        telemetry = t;
    }

    PlayerTelemetry readTelemetry() {
        std::lock_guard<std::mutex> lk(telemetryMtx);
        return telemetry;
    }

    void requestWaypoint(WaypointRequest request) {
        std::lock_guard lock(mapMtx);
        waypointStatus.store(WaypointStatus::None);
        waypointRequest = request;
    }

    std::optional<WaypointRequest> takeWaypoint() {
        std::lock_guard lock(mapMtx);
        auto request = waypointRequest;
        waypointRequest.reset();
        return request;
    }
};

}  // namespace lmap
