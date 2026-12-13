#pragma once
#include <windows.h>
#include <cstdint>
#include <vector>

namespace lmap {

struct MapPadButtons {
    bool connected = false;
    bool confirm = false;
    bool collect = false;
};

class MapPad {
public:
    MapPadButtons read();

private:
    void bindSdl();

    HMODULE m_sdl = nullptr;
    void (*lockJoysticks)() = nullptr;
    void (*unlockJoysticks)() = nullptr;
    uint32_t* (*getGamepads)(int*) = nullptr;
    void* (*getGamepadFromID)(uint32_t) = nullptr;
    bool (*getGamepadButton)(void*, int) = nullptr;
    void (*sdlFree)(void*) = nullptr;
    std::vector<uint32_t> m_ids;
    ULONGLONG m_nextScan = 0;
};

} // namespace lmap
