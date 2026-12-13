#include "map_pad.h"
#include <xinput.h>

namespace lmap {

namespace {

template <class Fn>
void bind(HMODULE dll, const char* name, Fn& out) {
    // GetProcAddress returns the generic Windows function-pointer type.
    out = reinterpret_cast<Fn>(GetProcAddress(dll, name));
}

} // namespace

void MapPad::bindSdl() {
    auto dll = GetModuleHandleW(L"SDL3.dll");
    if (!dll || dll == m_sdl) return;
    m_sdl = dll;
    bind(dll, "SDL_LockJoysticks", lockJoysticks);
    bind(dll, "SDL_UnlockJoysticks", unlockJoysticks);
    bind(dll, "SDL_GetGamepads", getGamepads);
    bind(dll, "SDL_GetGamepadFromID", getGamepadFromID);
    bind(dll, "SDL_GetGamepadButton", getGamepadButton);
    bind(dll, "SDL_free", sdlFree);
}

MapPadButtons MapPad::read() {
    bindSdl();
    MapPadButtons buttons;
    if (lockJoysticks && unlockJoysticks && getGamepads && getGamepadFromID && getGamepadButton && sdlFree) {
        const auto now = GetTickCount64();
        if (now >= m_nextScan) {
            int count = 0;
            uint32_t* ids = getGamepads(&count);
            m_ids.clear();
            if (ids && count > 0) m_ids.assign(ids, ids + count);
            sdlFree(ids);
            m_nextScan = now + 300;
        }
        // Borrow only the gamepads opened by the running layer and keep them valid while reading.
        lockJoysticks();
        for (uint32_t id : m_ids) {
            if (void* pad = getGamepadFromID(id)) {
                constexpr int south = 0; // SDL_GAMEPAD_BUTTON_SOUTH: Cross / A
                constexpr int north = 3; // SDL_GAMEPAD_BUTTON_NORTH: Triangle / Y
                buttons.connected = true;
                buttons.confirm |= getGamepadButton(pad, south);
                buttons.collect |= getGamepadButton(pad, north);
            }
        }
        unlockJoysticks();
    }
    if (buttons.connected) return buttons;

    for (DWORD i = 0; i < XUSER_MAX_COUNT; ++i) {
        XINPUT_STATE state{};
        if (XInputGetState(i, &state) != ERROR_SUCCESS) continue;
        buttons.connected = true;
        buttons.confirm |= (state.Gamepad.wButtons & XINPUT_GAMEPAD_A) != 0;
        buttons.collect |= (state.Gamepad.wButtons & XINPUT_GAMEPAD_Y) != 0;
    }
    return buttons;
}

} // namespace lmap
