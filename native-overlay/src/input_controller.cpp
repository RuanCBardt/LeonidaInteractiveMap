#include "input_controller.h"
#include "native_markers.h"
#include "vicehook_dyn.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace lmap {

namespace {
bool ptInRect(const D2D1_RECT_F& r, float x, float y) {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

inline bool isEn(const OverlayAppState& st) {
    return st.cfg.uiLanguage == UiLanguage::En;
}

inline const wchar_t* tr(const OverlayAppState& st, const wchar_t* en, const wchar_t* zh) {
    return isEn(st) ? en : zh;
}

constexpr float kRowH = 31.0f;

const wchar_t* kQuickSearchTagsZh[5] = {
    L"收藏卡", L"火烈鸟", L"改款武器", L"藏身处", L"出众载具"
};
const wchar_t* kQuickSearchTagsEn[5] = {
    L"Card", L"Mural", L"Stunt", L"Safehouse", L"ATM"
};
}  // namespace

void InputController::nudgeSyncDelay(OverlayAppState& st, int steps) {
    if (steps == 0) return;
    st.cfg.syncDelayMs = std::clamp(st.cfg.syncDelayMs + steps * 5, -50, 150);
    st.saveConfig();
    wchar_t buf[160];
    if (isEn(st)) {
        std::swprintf(buf, 160, L"Motion sync delay: %d ms (pins ahead: ], behind: [)", st.cfg.syncDelayMs);
    } else {
        std::swprintf(buf, 160, L"移动同步延迟补偿: %d ms（点位超前按 ]，落后按 [）", st.cfg.syncDelayMs);
    }
    st.showToast(buf, 2.4);
}

void InputController::performQuickCollect(OverlayAppState& st, MarkerRef target) {
    if (!target.valid()) target = st.menuOpen ? st.activeDetailMarker() : st.actionMarker();
    if (!target.valid()) return;
    auto collected = st.data.toggleCollected(target);
    if (!collected) {
        st.showToast(tr(st, L"Could not save collection progress", L"无法保存收集进度"));
        return;
    }
    st.searchDirty = true;
    if (*collected && st.cfg.hideCollected) {
        if (st.hoveredMarker == target) st.hoveredMarker = {};
        if (st.pinnedMarker == target) st.pinnedMarker = {};
    }
    const Marker* m = st.data.getMarker(target);
    std::wstring prefix = *collected ? tr(st, L"✓ Collected: ", L"✓ 已标记收集: ")
                                    : tr(st, L"Unmarked: ", L"已取消收集: ");
    std::wstring msg = prefix + (m ? m->wtitle : L"");
    st.showToast(msg, 2.2);
}

void InputController::performQuickWaypoint(OverlayAppState& st, SharedBridge& bridge, const PlayerTelemetry& tel,
                                          MarkerRef target, bool preferMapSelection) {
    if (!st.nativeMap.active) return;
    if (!target.valid()) target = st.menuOpen ? st.activeDetailMarker() : st.actionMarker();
    if (const Marker* m = st.data.getMarker(target)) {
        double wx = 0.0, wy = 0.0;
        st.markerWorldPos(*m, wx, wy);
        if (!std::isfinite(wx) || !std::isfinite(wy)) return;
        bridge.requestWaypoint({static_cast<float>(wx), static_cast<float>(wy), st.nativeMap.zPlane,
            preferMapSelection, tel.waypointActive, tel.waypointX, tel.waypointY});
        vh::log("Waypoint selected (%s): %s", preferMapSelection ? "map reticle" : "keyboard", m->progressKey.c_str());
        st.showToast(tr(st, L"Waypoint requested. GPS updates when the game resumes.", L"已请求设置导航点。恢复游戏后 GPS 更新。"));
    }
}

void InputController::updateMapPad(OverlayAppState& st, SharedBridge& bridge, const PlayerTelemetry& tel, bool foreground) {
    const bool inMap = foreground && st.nativeMap.active && !st.nativeMap.inInterior &&
                       st.cfg.overlayEnabled && !st.menuOpen;
    if (!inMap) {
        m_padWasInMap = false;
        m_lastPad = {};
        return;
    }

    const MapPadButtons buttons = m_pad.read();
    if (m_padWasInMap && m_lastPad.connected && buttons.connected) {
        const bool confirm = buttons.confirm && !m_lastPad.confirm;
        const bool collect = buttons.collect && !m_lastPad.collect;
        if (confirm || collect) {
            const MarkerRef target = markerAtMapReticle(st);
            if (target.valid()) {
                if (confirm) performQuickWaypoint(st, bridge, tel, target, true);
                if (collect) performQuickCollect(st, target);
            }
        }
    }
    if (buttons.connected && !m_lastPad.connected) vh::log("Controller detected in native map");
    m_lastPad = buttons;
    m_padWasInMap = true;
}

void InputController::executeButton(OverlayAppState& st, SharedBridge& bridge, const PlayerTelemetry& tel, int btnId, int dir) {
    switch (btnId) {
        case BTN_CLOSE_MENU:
            if (m_onToggleMenu) m_onToggleMenu(false);
            break;
        case BTN_LANG_TOGGLE:
        case SET_UI_LANGUAGE:
            st.cfg.uiLanguage = (st.cfg.uiLanguage == UiLanguage::En) ? UiLanguage::Zh : UiLanguage::En;
            st.saveConfig();
            st.showToast(isEn(st) ? L"UI Language: English" : L"界面语言: 简体中文");
            break;
        case BTN_TAB_FILTERS:
            st.activeTab = MenuTab::Filters;
            st.searchFocused = false;
            st.listScroll = 0.0f;
            st.listCursor = 0;
            break;
        case BTN_TAB_SEARCH:
            st.activeTab = MenuTab::Search;
            st.listScroll = 0.0f;
            st.listCursor = 0;
            break;
        case BTN_TAB_SETTINGS:
            st.activeTab = MenuTab::Settings;
            st.searchFocused = false;
            st.listScroll = 0.0f;
            st.listCursor = 0;
            break;
        case BTN_SRC_GAMERSKY:
            st.cfg.source = MapSource::Gamersky;
            st.searchDirty = true;
            st.listScroll = 0.0f;
            st.saveConfig();
            st.showToast(tr(st, L"Data Source: Gamersky (ZH)", L"已切换数据源: 游民星空 (中文)"));
            break;
        case BTN_SRC_MAPGENIE:
            st.cfg.source = MapSource::MapGenie;
            st.searchDirty = true;
            st.listScroll = 0.0f;
            st.saveConfig();
            st.showToast(tr(st, L"Data Source: MapGenie (EN)", L"已切换数据源: MapGenie (英文)"));
            break;
        case BTN_SRC_BOTH:
            st.cfg.source = MapSource::Both;
            st.searchDirty = true;
            st.listScroll = 0.0f;
            st.saveConfig();
            st.showToast(tr(st, L"Data Source: Gamersky + MapGenie (Merged)", L"已切换数据源: 游民星空 + MapGenie 双源合并"));
            break;
        case BTN_PRESET_CORE:
            st.data.gamersky.applyPresetCoreCollectibles();
            st.data.mapgenie.applyPresetCoreCollectibles();
            st.showToast(tr(st, L"Preset applied: Core Collectibles", L"已应用预设: 核心收集点位"));
            break;
        case BTN_PRESET_ALL:
            st.data.gamersky.setAllCategories(true);
            st.data.mapgenie.setAllCategories(true);
            st.showToast(tr(st, L"All marker categories enabled", L"已显示全部分类点位"));
            break;
        case BTN_PRESET_NONE:
            st.data.gamersky.setAllCategories(false);
            st.data.mapgenie.setAllCategories(false);
            st.showToast(tr(st, L"All markers hidden", L"已清空全部点位显示"));
            break;
        case BTN_HIDE_COLLECTED:
        case SET_HIDE_COLLECTED:
            st.cfg.hideCollected = !st.cfg.hideCollected;
            st.searchDirty = true;
            if (!st.markerShown(st.hoveredMarker)) st.hoveredMarker = {};
            if (!st.markerShown(st.pinnedMarker)) st.pinnedMarker = {};
            st.saveConfig();
            st.showToast(st.cfg.hideCollected
                ? tr(st, L"Hiding collected markers", L"已隐藏已收集点位")
                : tr(st, L"Showing collected markers", L"显示包含已收集点位"));
            break;
        case BTN_SEARCH_BOX:
            st.activeTab = MenuTab::Search;
            st.searchFocused = true;
            break;
        case BTN_SEARCH_CLEAR:
            st.searchW.clear();
            st.searchResults.clear();
            st.searchDirty = false;
            st.listScroll = 0.0f;
            break;
        case BTN_QUICK_TAG_0:
        case BTN_QUICK_TAG_1:
        case BTN_QUICK_TAG_2:
        case BTN_QUICK_TAG_3:
        case BTN_QUICK_TAG_4: {
            int idx = btnId - BTN_QUICK_TAG_0;
            bool useEnTags = (st.cfg.source == MapSource::MapGenie) || (st.cfg.source == MapSource::Both && isEn(st));
            st.searchW = useEnTags ? kQuickSearchTagsEn[idx] : kQuickSearchTagsZh[idx];
            st.searchDirty = true;
            st.listScroll = 0.0f;
            st.listCursor = 0;
            break;
        }
        case BTN_DETAIL_COLLECT:
            performQuickCollect(st);
            break;
        case BTN_DETAIL_WAYPOINT:
            performQuickWaypoint(st, bridge, tel);
            break;
        case BTN_DETAIL_UNPIN:
            st.pinnedMarker = {};
            break;
        case BTN_DETAIL_ALIGN_PLAYER: {
            MarkerRef target = st.activeDetailMarker();
            if (tel.valid && target.valid()) {
                if (const Marker* m = st.data.getMarker(target)) {
                    st.cfg.offsetWx = std::clamp(tel.wx - m->wx, -500.0, 500.0);
                    st.cfg.offsetWy = std::clamp(tel.wy - m->wy, -500.0, 500.0);
                    st.saveConfig();
                    st.showToast(tr(st, L"⊕ Offset aligned to current player position & saved",
                                        L"⊕ 已将点位偏移对齐至玩家当前坐标并保存"), 2.8);
                }
            } else {
                st.showToast(tr(st, L"Enter gameplay and select a marker first",
                                    L"请先进入游戏并选中一个点位"));
            }
            break;
        }
        case SET_OVERLAY_ENABLED:
            st.cfg.overlayEnabled = !st.cfg.overlayEnabled;
            st.saveConfig();
            st.showToast(st.cfg.overlayEnabled
                ? tr(st, L"Game Map Markers: ON", L"原生地图覆盖层: 已开启")
                : tr(st, L"Game Map Markers: HIDDEN", L"原生地图覆盖层: 已隐藏"));
            break;
        case SET_DETAIL_ON_HOVER:
            st.cfg.showDetailOnHover = !st.cfg.showDetailOnHover;
            st.saveConfig();
            break;
        case SET_SHOW_BANNER:
            st.cfg.showMapBanner = !st.cfg.showMapBanner;
            st.saveConfig();
            break;
        case SET_SYNC_DELAY_MINUS:
            nudgeSyncDelay(st, -1);
            break;
        case SET_SYNC_DELAY_PLUS:
            nudgeSyncDelay(st, dir >= 0 ? 1 : -1);
            break;
        case SET_ICON_SCALE: {
            const float vals[] = {0.75f, 1.0f, 1.25f, 1.5f};
            int cur = 1;
            for (int i = 0; i < 4; ++i) if (std::fabs(st.cfg.iconScale - vals[i]) < 0.1f) cur = i;
            cur = (cur + (dir >= 0 ? 1 : 3)) % 4;
            st.cfg.iconScale = vals[cur];
            st.saveConfig();
            break;
        }
        case SET_OFFSET_X_PLUS:
            st.cfg.offsetWx = std::clamp(st.cfg.offsetWx + (dir >= 0 ? 10.0 : -10.0), -500.0, 500.0);
            st.saveConfig();
            break;
        case SET_OFFSET_X_MINUS:
            st.cfg.offsetWx = std::clamp(st.cfg.offsetWx - 10.0, -500.0, 500.0);
            st.saveConfig();
            break;
        case SET_OFFSET_Y_PLUS:
            st.cfg.offsetWy = std::clamp(st.cfg.offsetWy + (dir >= 0 ? 10.0 : -10.0), -500.0, 500.0);
            st.saveConfig();
            break;
        case SET_OFFSET_Y_MINUS:
            st.cfg.offsetWy = std::clamp(st.cfg.offsetWy - 10.0, -500.0, 500.0);
            st.saveConfig();
            break;
        case SET_OFFSET_RESET:
            st.cfg.offsetWx = 0.0;
            st.cfg.offsetWy = 0.0;
            st.cfg.syncDelayMs = 40;
            st.saveConfig();
            st.showToast(tr(st, L"Reset world offset (0, 0) & sync delay (40ms)",
                                L"已重置世界坐标偏移 (0, 0) 与同步延迟 (40ms)"));
            break;
        default:
            break;
    }
}

void InputController::activateMenuRow(OverlayAppState& st, SharedBridge& bridge, const PlayerTelemetry& tel,
                                      int rowIdx, bool toggleGroupBox, int dir) {
    if (rowIdx < 0 || rowIdx >= static_cast<int>(st.menuRows.size())) return;
    const auto row = st.menuRows[rowIdx];

    if (row.kind == MenuListRow::Kind::Group) {
        auto& ds = st.data.datasetFor(row.source);
        if (toggleGroupBox) ds.toggleGroup(row.groupIdx);
        else ds.groups[row.groupIdx].expanded = !ds.groups[row.groupIdx].expanded;
    } else if (row.kind == MenuListRow::Kind::Category) {
        auto& ds = st.data.datasetFor(row.source);
        if (row.catIdx >= 0 && row.catIdx < static_cast<int>(ds.categories.size())) {
            ds.categories[row.catIdx].enabled = !ds.categories[row.catIdx].enabled;
        }
    } else if (row.kind == MenuListRow::Kind::SearchResult) {
        if (const Marker* m = st.data.getMarker(row.markerRef)) {
            auto& ds = st.data.datasetFor(row.source);
            if (m->catIndex >= 0 && m->catIndex < static_cast<int>(ds.categories.size())) {
                ds.categories[m->catIndex].enabled = true;
            }
            st.pinnedMarker = row.markerRef;
            st.detailScroll = 0.0f;
            st.showToast(std::wstring(tr(st, L"Pinned: ", L"已锁定点位: ")) + m->wtitle);
        }
    } else if (row.kind == MenuListRow::Kind::SettingItem) {
        executeButton(st, bridge, tel, row.settingId, dir);
    }
}

void InputController::updateFrame(OverlayAppState& st, SharedBridge& bridge, const PlayerTelemetry& tel,
                                  HWND gameHwnd, float dpi, double dt) {
    st.animTime += dt;
    if (st.toastTimer > 0.0) st.toastTimer = std::max(0.0, st.toastTimer - dt);
    if (m_vhDebounceMenu > 0.0) m_vhDebounceMenu = std::max(0.0, m_vhDebounceMenu - dt);
    if (m_vhDebounceOverlay > 0.0) m_vhDebounceOverlay = std::max(0.0, m_vhDebounceOverlay - dt);
    if (m_vhDebounceSync > 0.0) m_vhDebounceSync = std::max(0.0, m_vhDebounceSync - dt);

    // 1. Handle keyboard requests queued from ViceHook keyboard handler
    if (bridge.toggleMenuRequested.exchange(false)) {
        m_vhDebounceMenu = 0.15;
        if (m_onToggleMenu) m_onToggleMenu(!st.menuOpen);
    }
    if (bridge.toggleOverlayRequested.exchange(false)) {
        m_vhDebounceOverlay = 0.15;
        executeButton(st, bridge, tel, SET_OVERLAY_ENABLED);
    }
    switch (bridge.waypointStatus.exchange(WaypointStatus::None)) {
        case WaypointStatus::Set:
        case WaypointStatus::MapSelection:
            st.showToast(tr(st, L"GPS waypoint set", L"GPS 导航点已设置"));
            break;
        case WaypointStatus::Unavailable:
            st.showToast(tr(st, L"GPS waypoint is unavailable on this build", L"当前版本不支持设置 GPS 导航点"));
            break;
        case WaypointStatus::Unconfirmed:
            st.showToast(tr(st, L"The game did not confirm the waypoint", L"游戏未确认 GPS 导航点"));
            break;
        case WaypointStatus::None:
            break;
    }
    if (bridge.quickSourceRequested.exchange(false) && st.nativeMap.active && !st.menuOpen) {
        int next = (static_cast<int>(st.cfg.source) + 1) % 3;
        executeButton(st, bridge, tel, BTN_SRC_GAMERSKY + next);
    }
    int syncSteps = bridge.syncDelayNudge.exchange(0);
    if (syncSteps != 0 && st.nativeMap.active && !st.menuOpen) {
        m_vhDebounceSync = 0.15;
        nudgeSyncDelay(st, syncSteps);
    }

    DWORD fgPid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &fgPid);
    bool ourProcFg = (fgPid == GetCurrentProcessId());
    updateMapPad(st, bridge, tel, ourProcFg);

    // 2. Track live OS mouse hover over GTA VI's native world map EVEN WHILE CLICK-THROUGH!
    if (ourProcFg && st.nativeMap.active && st.cfg.overlayEnabled && !st.menuOpen && gameHwnd) {
        POINT pt{};
        if (GetCursorPos(&pt) && ScreenToClient(gameHwnd, &pt)) {
            st.mouseX = static_cast<float>(pt.x) * (96.0f / dpi);
            st.mouseY = static_cast<float>(pt.y) * (96.0f / dpi);
        }
        MarkerRef picked = pickNativeMarker(st, st.mouseX, st.mouseY, 20.0f);
        if (picked != st.hoveredMarker) {
            st.hoveredMarker = picked;
            st.detailScroll = 0.0f;
        }
    } else if (!st.menuOpen) {
        st.hoveredMarker = {};
    }

    // 3. Fallback keyboard edge-detection when game window is foreground and menu is closed
    if (ourProcFg && !st.menuOpen) {
        auto keyEdge = [](UINT vk, bool& prev) -> bool {
            bool now = (vk != 0) && ((GetAsyncKeyState(static_cast<int>(vk)) & 0x8000) != 0);
            bool fired = now && !prev;
            prev = now;
            return fired;
        };
        if (keyEdge(st.cfg.menuKey, m_prevMenuKey) && m_vhDebounceMenu <= 0.0) {
            if (m_onToggleMenu) m_onToggleMenu(true);
        }
        if (keyEdge(st.cfg.overlayToggleKey, m_prevOverlayKey) && m_vhDebounceOverlay <= 0.0) {
            executeButton(st, bridge, tel, SET_OVERLAY_ENABLED);
        }
        if (keyEdge(st.cfg.quickCollectKey, m_prevCollectKey) && st.nativeMap.active && st.cfg.overlayEnabled) {
            performQuickCollect(st);
        }
        if (keyEdge(st.cfg.quickWaypointKey, m_prevWaypointKey) && st.nativeMap.active && st.cfg.overlayEnabled) {
            performQuickWaypoint(st, bridge, tel);
        }
        if (keyEdge('H', m_prevHideCollectedKey) && st.nativeMap.active) {
            executeButton(st, bridge, tel, BTN_HIDE_COLLECTED);
        }
        if (st.nativeMap.active && keyEdge(VK_OEM_4, m_prevSyncMinusKey) && m_vhDebounceSync <= 0.0) {
            nudgeSyncDelay(st, -1);
        }
        if (st.nativeMap.active && keyEdge(VK_OEM_6, m_prevSyncPlusKey) && m_vhDebounceSync <= 0.0) {
            nudgeSyncDelay(st, +1);
        }
    } else {
        m_prevMenuKey = m_prevOverlayKey = m_prevCollectKey = m_prevWaypointKey = m_prevHideCollectedKey = false;
        m_prevSyncMinusKey = m_prevSyncPlusKey = false;
    }
}

void InputController::onMouseMove(OverlayAppState& st, float x, float y) {
    st.mouseX = x;
    st.mouseY = y;

    if (st.nativeMap.active && !ptInRect(st.menuRect, x, y) &&
        !(st.activeDetailMarker().valid() && ptInRect(st.detailRect, x, y))) {
        st.hoveredMarker = pickNativeMarker(st, x, y, 20.0f);
    }
}

void InputController::onLButtonDown(OverlayAppState& st, SharedBridge& bridge, const PlayerTelemetry& tel, float x, float y) {
    st.mouseX = x;
    st.mouseY = y;
    st.searchFocused = false;

    for (const auto& btn : st.buttons) {
        if (ptInRect(btn.rect, x, y)) {
            executeButton(st, bridge, tel, btn.id, +1);
            return;
        }
    }

    if (st.activeDetailMarker().valid() && ptInRect(st.detailRect, x, y)) {
        return;
    }

    if (ptInRect(st.listRect, x, y)) {
        float relY = (y - st.listRect.top) + st.listScroll;
        int rowIdx = static_cast<int>(relY / kRowH);
        if (rowIdx >= 0 && rowIdx < static_cast<int>(st.menuRows.size())) {
            st.listCursor = rowIdx;
            const auto& row = st.menuRows[rowIdx];
            bool clickedGroupBadge = (row.kind == MenuListRow::Kind::Group && x >= st.listRect.right - 66.0f);
            activateMenuRow(st, bridge, tel, rowIdx, clickedGroupBadge, +1);
        }
        return;
    }

    if (ptInRect(st.menuRect, x, y)) {
        return;
    }

    if (st.nativeMap.active) {
        MarkerRef picked = pickNativeMarker(st, x, y, 22.0f);
        if (picked.valid()) {
            st.pinnedMarker = picked;
            st.detailScroll = 0.0f;
            return;
        }
    }

    if (m_onToggleMenu) m_onToggleMenu(false);
}

void InputController::onMouseWheel(OverlayAppState& st, float x, float y, int delta) {
    float notches = static_cast<float>(delta) / 120.0f;

    if (st.activeDetailMarker().valid() && ptInRect(st.detailRect, x, y)) {
        st.detailScroll = std::max(0.0f, st.detailScroll - notches * 44.0f);
        return;
    }
    if (ptInRect(st.menuRect, x, y)) {
        st.listScroll = std::clamp(st.listScroll - notches * 68.0f, 0.0f, std::max(0.0f, st.listMaxScroll));
    }
}

void InputController::onKeyDown(OverlayAppState& st, SharedBridge& bridge, const PlayerTelemetry& tel, WPARAM vk) {
    if (st.searchFocused) {
        if (vk == VK_ESCAPE) {
            st.searchFocused = false;
            return;
        }
        if (vk == VK_RETURN) {
            st.searchFocused = false;
            if (!st.searchResults.empty()) {
                activateMenuRow(st, bridge, tel, 0, false, +1);
            }
            return;
        }
        if (vk == VK_BACK && !st.searchW.empty()) {
            st.searchW.pop_back();
            st.searchDirty = true;
            st.listScroll = 0.0f;
            return;
        }
        if (vk == 'V' && (GetKeyState(VK_CONTROL) & 0x8000)) {
            if (OpenClipboard(nullptr)) {
                if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
                    if (const wchar_t* txt = static_cast<const wchar_t*>(GlobalLock(h))) {
                        for (const wchar_t* p = txt; *p && st.searchW.size() < 48; ++p) {
                            if (*p >= 32 && *p != 127) st.searchW.push_back(*p);
                        }
                        GlobalUnlock(h);
                        st.searchDirty = true;
                        st.listScroll = 0.0f;
                    }
                }
                CloseClipboard();
            }
            return;
        }
        return;
    }

    if (vk == VK_ESCAPE || (st.cfg.menuKey != 0 && vk == st.cfg.menuKey)) {
        if (m_onToggleMenu) m_onToggleMenu(false);
        return;
    }
    if (st.cfg.overlayToggleKey != 0 && vk == st.cfg.overlayToggleKey) {
        executeButton(st, bridge, tel, SET_OVERLAY_ENABLED);
        return;
    }
    if (vk == VK_TAB) {
        int next = (static_cast<int>(st.cfg.source) + 1) % 3;
        executeButton(st, bridge, tel, BTN_SRC_GAMERSKY + next);
    } else if (vk == VK_OEM_2 || (vk == 'F' && (GetKeyState(VK_CONTROL) & 0x8000))) {
        st.activeTab = MenuTab::Search;
        st.searchFocused = true;
    } else if (vk == VK_OEM_4) {
        nudgeSyncDelay(st, -1);
    } else if (vk == VK_OEM_6) {
        nudgeSyncDelay(st, +1);
    } else if (vk == st.cfg.quickCollectKey) {
        performQuickCollect(st);
    } else if (vk == st.cfg.quickWaypointKey) {
        performQuickWaypoint(st, bridge, tel);
    } else if (vk == 'H') {
        executeButton(st, bridge, tel, BTN_HIDE_COLLECTED);
    }
}

void InputController::onChar(OverlayAppState& st, wchar_t ch) {
    if (!st.searchFocused) return;
    if (ch < 32 || ch == 127) return;
    if (st.searchW.size() < 48) {
        st.searchW.push_back(ch);
        st.searchDirty = true;
        st.listScroll = 0.0f;
    }
}

}  // namespace lmap
