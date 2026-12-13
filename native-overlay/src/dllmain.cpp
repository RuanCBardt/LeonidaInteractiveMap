#include <windows.h>
#include <atomic>
#include <cmath>
#include <algorithm>
#include <filesystem>
#include <string>
#include <unordered_map>
#include "overlay_window.h"
#include "shared_state.h"
#include "vicehook_dyn.h"

namespace {

HMODULE g_module = nullptr;
lmap::SharedBridge g_bridge;
lmap::OverlayWindow g_overlay;
std::atomic<bool> g_registered{false};

std::filesystem::path resolvePluginDataDir(HMODULE mod) {
    wchar_t pathBuf[MAX_PATH * 2] = {};
    DWORD len = GetModuleFileNameW(mod, pathBuf, static_cast<DWORD>(std::size(pathBuf)));
    std::filesystem::path modPath = (len > 0) ? std::filesystem::path(pathBuf) : std::filesystem::current_path();
    // Share the LeonidaMap data/icons/progress folder beside the .asi!
    return modPath.parent_path() / "LeonidaMap";
}

void onViceHookKey(DWORD key, WORD /*repeats*/, BYTE /*scanCode*/, BOOL /*isExtended*/,
                   BOOL /*isWithAlt*/, BOOL wasDownBefore, BOOL isUpNow) {
    if (isUpNow || wasDownBefore) return;
    const auto& cfg = g_overlay.config();
    if (cfg.menuKey != 0 && key == cfg.menuKey) {
        g_bridge.toggleMenuRequested.store(true, std::memory_order_release);
    } else if (cfg.overlayToggleKey != 0 && key == cfg.overlayToggleKey) {
        g_bridge.toggleOverlayRequested.store(true, std::memory_order_release);
    } else if (g_bridge.nativeMapOpen.load(std::memory_order_relaxed) &&
               !g_bridge.menuOpen.load(std::memory_order_relaxed)) {
        if (key == VK_TAB) {
            g_bridge.quickSourceRequested.store(true, std::memory_order_release);
        } else if (key == VK_OEM_4) {
            g_bridge.syncDelayNudge.fetch_sub(1, std::memory_order_relaxed);
        } else if (key == VK_OEM_6) {
            g_bridge.syncDelayNudge.fetch_add(1, std::memory_order_relaxed);
        }
    }
}

class GameMapPins {
public:
    bool available() const {
        using namespace vh::natives;
        return vh::nativeAvailable(ID_BLIP_ADD_FOR_COORDS) &&
               vh::nativeAvailable(ID_DOES_BLIP_EXIST) && vh::nativeAvailable(ID_REMOVE_BLIP) &&
               vh::nativeAvailable(ID_SET_BLIP_SCALE) && vh::nativeAvailable(ID_SET_BLIP_SPRITE);
    }

    void update(bool clear = false) {
        using namespace vh::natives;
        {
            std::lock_guard lock(g_bridge.mapMtx);
            if (clear) {
                m_desired.clear();
                m_revision = 0;
            } else if (m_revision != g_bridge.pinRevision) {
                m_desired = g_bridge.desiredPins;
                m_revision = g_bridge.pinRevision;
            }
        }

        bool changed = false;
        for (auto it = m_live.begin(); it != m_live.end();) {
            if (std::ranges::find(m_desired, it->second.pin) != m_desired.end()) {
                ++it;
                continue;
            }
            removeBlip(it->second.handle);
            it = m_live.erase(it);
            changed = true;
        }

        int attempts = 0;
        for (const auto& pin : m_desired) {
            if (m_live.contains(pin.id) || (m_retryAt.contains(pin.id) && m_retryAt[pin.id] > m_tick)) continue;
            if (++attempts > 12) break;
            int handle = addBlipForCoords(pin.style, {static_cast<float>(pin.wx), static_cast<float>(pin.wy), 0.0f});
            if (handle == 0 || handle == -1 || !doesBlipExist(handle)) {
                if (handle != 0 && handle != -1) removeBlip(handle);
                m_retryAt[pin.id] = m_tick + 90;
                continue;
            }
            m_retryAt.erase(pin.id);
            setBlipSprite(handle, pin.sprite);
            if (vh::nativeAvailable(ID_BLIP_ADD_MODIFIER)) addBlipModifier(handle, pin.modifier);
            setBlipScale(handle, pin.scale);
            m_live.emplace(pin.id, LivePin{pin, handle});
            changed = true;
        }
        ++m_tick;
        if (m_desired.empty()) m_retryAt.clear();
        if (!changed) return;
        std::lock_guard lock(g_bridge.mapMtx);
        g_bridge.registeredPins.clear();
        for (const auto& [id, pin] : m_live) g_bridge.registeredPins.insert(id);
    }

private:
    struct LivePin {
        lmap::NativePin pin;
        int handle;
    };
    uint64_t m_revision = 0;
    uint64_t m_tick = 0;
    std::vector<lmap::NativePin> m_desired;
    std::unordered_map<uint64_t, LivePin> m_live;
    std::unordered_map<uint64_t, uint64_t> m_retryAt;
};

class GameWaypoint {
public:
    void update(uint64_t tick) {
        using namespace vh::natives;
        if (auto request = g_bridge.takeWaypoint()) {
            m_target.reset();
            if (g_bridge.gameVersion != 1794606036u ||
                !vh::nativeAvailable(ID_SET_NEW_WAYPOINT_AT_COORD) ||
                !vh::nativeAvailable(ID_GET_WAYPOINT_COORDS) || !vh::nativeAvailable(ID_IS_WAYPOINT_ACTIVE)) {
                g_bridge.waypointStatus.store(lmap::WaypointStatus::Unavailable);
                return;
            }
            if (request->preferMapSelection && isWaypointActive()) {
                const auto pos = getWaypointCoords();
                if (std::hypot(pos.x - request->x, pos.y - request->y) <= 20.0f) {
                    g_bridge.waypointStatus.store(lmap::WaypointStatus::Set);
                    vh::log("Waypoint selected by the game's map");
                    return;
                }
                if (!request->hadWaypoint ||
                    std::hypot(pos.x - request->previousX, pos.y - request->previousY) > 20.0f) {
                    g_bridge.waypointStatus.store(lmap::WaypointStatus::MapSelection);
                    vh::log("Kept the waypoint selected by the game's map");
                    return;
                }
            }
            vh::log("Setting GPS waypoint at %.1f, %.1f", request->x, request->y);
            setWaypointAtCoord(request->x, request->y, request->z);
            m_target = request;
            m_expires = tick + 60;
            return;
        }
        if (!m_target) return;
        if (isWaypointActive()) {
            const vh::Vector3 pos = getWaypointCoords();
            if (std::hypot(pos.x - m_target->x, pos.y - m_target->y) <= 20.0f) {
                m_target.reset();
                g_bridge.waypointStatus.store(lmap::WaypointStatus::Set);
                vh::log("GPS waypoint verified");
                return;
            }
        }
        if (tick >= m_expires) {
            m_target.reset();
            g_bridge.waypointStatus.store(lmap::WaypointStatus::Unconfirmed);
            vh::log("Game did not confirm the GPS waypoint");
        }
    }

private:
    std::optional<lmap::WaypointRequest> m_target;
    uint64_t m_expires = 0;
};

void scriptMain() {
    using namespace vh::natives;
    uint64_t ticks = 0;

    g_bridge.gameBase = vh::api().getGameBase ? vh::api().getGameBase() : nullptr;
    g_bridge.gameVersion = vh::api().getGameVersion ? vh::api().getGameVersion() : 0u;

    GameWaypoint waypoint;
    GameMapPins pins;
    const bool nativePins = g_bridge.gameVersion == 1794606036u && pins.available();
    g_bridge.nativePinsAvailable.store(nativePins);

    auto dataDir = resolvePluginDataDir(g_module);
    vh::log("Initializing LeonidaNativeMap v1.2 (native collectible style, base=0x%llX build=%u data=%s)",
            reinterpret_cast<unsigned long long>(g_bridge.gameBase),
            g_bridge.gameVersion,
            dataDir.string().c_str());
    vh::log("Native map blips available: %d", nativePins ? 1 : 0);
    g_overlay.start(g_module, dataDir, &g_bridge);

    bool hasCamRot = vh::nativeAvailable(ID_GET_GAMEPLAY_CAM_ROT);
    bool hasFade   = vh::nativeAvailable(ID_IS_SCREEN_FADED_OUT);
    bool hasSpeed  = vh::nativeAvailable(ID_GET_ENTITY_SPEED);
    bool hasInVeh  = vh::nativeAvailable(ID_IS_PED_SITTING_IN_ANY_VEHICLE);
    const bool readWaypoint = vh::nativeAvailable(ID_IS_WAYPOINT_ACTIVE) && vh::nativeAvailable(ID_GET_WAYPOINT_COORDS);

    while (!g_bridge.shutdownRequested.load(std::memory_order_relaxed)) {
        ++ticks;

        // 1. While Control Menu is open, block keyboard input to the game (controller untouched)
        if (g_bridge.menuOpen.load(std::memory_order_acquire)) {
            if (vh::api().blockGameInput) {
                vh::api().blockGameInput(vh::BLOCK_KEYBOARD);
            }
        }

        // ViceHook natives run on the game script fiber.
        waypoint.update(ticks);
        if (nativePins) pins.update();

        // 3. Read player telemetry
        lmap::PlayerTelemetry tel{};
        tel.tickCount = ticks;
        tel.screenFadedOut = hasFade ? (isScreenFadedOut() != FALSE) : false;
        if (readWaypoint && isWaypointActive()) {
            const auto pos = getWaypointCoords();
            tel.waypointActive = std::isfinite(pos.x) && std::isfinite(pos.y);
            tel.waypointX = pos.x;
            tel.waypointY = pos.y;
        }

        vh::Ped ped = playerPedId();
        if (ped.valid() && doesEntityExist(ped)) {
            vh::Vector3 pos = getEntityCoords(ped, FALSE);
            if (std::isfinite(pos.x) && std::isfinite(pos.y)) {
                tel.valid = true;
                tel.wx = pos.x;
                tel.wy = pos.y;
                tel.wz = pos.z;
                tel.pedHeadingRad = getEntityHeading(ped);
                tel.camHeadingRad = hasCamRot ? getGameplayCamRot(2).z : tel.pedHeadingRad;
                tel.speedMs = hasSpeed ? getEntitySpeed(ped) : 0.0f;
                tel.inVehicle = hasInVeh ? (isPedSittingInAnyVehicle(ped) != FALSE) : false;
            }
        }

        g_bridge.updateTelemetry(tel);
        vh::wait(0);
    }
    if (nativePins) pins.update(true);
}

}  // namespace

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID lpReserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        g_module = hModule;

        if (!vh::resolveViceHook()) {
            OutputDebugStringA("[LeonidaNativeMap] ViceHook.dll not found; plugin inactive.\n");
            return TRUE;
        }

        if (vh::api().keyboardHandlerRegister) {
            vh::api().keyboardHandlerRegister(onViceHookKey);
        }
        vh::api().scriptRegister(hModule, scriptMain);
        g_registered.store(true, std::memory_order_release);
    } else if (reason == DLL_PROCESS_DETACH) {
        g_bridge.shutdownRequested.store(true, std::memory_order_release);
        if (g_registered.exchange(false)) {
            if (vh::api().keyboardHandlerUnregister) {
                vh::api().keyboardHandlerUnregister(onViceHookKey);
            }
            if (vh::api().scriptUnregister) {
                vh::api().scriptUnregister(g_module);
            }
        }
        if (lpReserved == nullptr) {
            g_overlay.stop(true);
        }
    }
    return TRUE;
}
