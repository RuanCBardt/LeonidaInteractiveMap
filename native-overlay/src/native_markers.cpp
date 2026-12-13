#include "native_markers.h"
#include <algorithm>

namespace lmap {

uint32_t nativeBlipHash(std::string_view name) {
    uint32_t hash = 0;
    for (unsigned char c : name) {
        hash += c;
        hash += hash << 10;
        hash ^= hash >> 6;
    }
    hash += hash << 3;
    hash ^= hash >> 11;
    return hash + (hash << 15);
}

namespace {

struct SpriteMatch {
    std::string_view category;
    std::string_view sprite;
};

// Stock GTA VI sprite names. Match specific categories before more general ones.
constexpr SpriteMatch sprites[] = {
    {"flamingo", "blip_ambient_drugs_package"}, {"火烈鸟", "blip_ambient_drugs_package"},
    {"doubloon", "blip_ambient_collectible_doubloons"}, {"达布隆", "blip_ambient_collectible_doubloons"},
    {"kent", "blip_ambient_collectible_kentons_treasure"}, {"肯顿", "blip_ambient_collectible_kentons_treasure"},
    {"shipwreck", "blip_ambient_treasure_chest"}, {"沉船", "blip_ambient_treasure_chest"},
    {"underwater", "blip_ambient_collectible_underwater"}, {"水下", "blip_ambient_collectible_underwater"},
    {"meteorite", "blip_ambient_collectible_meteorite"}, {"陨石", "blip_ambient_collectible_meteorite"},
    {"playlist", "blip_ambient_collectible_playlist"}, {"歌单", "blip_ambient_collectible_playlist"},
    {"magazine", "blip_ambient_collectible_magazine"}, {"book", "blip_ambient_collectible_magazine"},
    {"书", "blip_ambient_collectible_magazine"}, {"杂志", "blip_ambient_collectible_magazine"},
    {"watch", "blip_collectible_watch"},
    {"sculpture", "blip_ambient_statue_antique"}, {"雕塑", "blip_ambient_statue_antique"},
    {"landmark", "blip_ambient_landmark"}, {"地标", "blip_ambient_landmark"},
    {"mural", "blip_ambient_photo"}, {"壁画", "blip_ambient_photo"},
    {"tag", "blip_ambient_photo"}, {"billboard", "blip_ambient_photo"},
    {"广告牌", "blip_ambient_photo"}, {"街头艺术", "blip_ambient_photo"},
    {"hoop", "blip_ambient_basketball_hoops"}, {"篮球", "blip_ambient_basketball_hoops"},
    {"meditation", "blip_ambient_meditation"}, {"冥想", "blip_ambient_meditation"},
    {"golf", "blip_ambient_golf_hole"}, {"高尔夫", "blip_ambient_golf_hole"},
    {"stunt", "blip_ambient_stunt_jumps"}, {"飞车特技", "blip_ambient_stunt_jumps"},
    {"base jump", "blip_ambient_base_jump"}, {"跳伞", "blip_ambient_base_jump"},
    {"knife flight", "blip_ambient_knife_flight"}, {"under the bridge", "blip_ambient_bridge_flight"},
    {"safehouse", "blip_ambient_house"}, {"藏身处", "blip_ambient_house"},
    {"ammu", "blip_ambient_store_gun"}, {"weapon", "blip_ambient_weapon"}, {"武器", "blip_ambient_weapon"},
    {"atm", "blip_ambient_atm"}, {"bank", "blip_ambient_location_bank"}, {"银行", "blip_ambient_location_bank"},
    {"gym", "blip_ambient_gym_dumbbells"}, {"健身", "blip_ambient_gym_dumbbells"},
    {"nightclub", "blip_ambient_location_nightclub"}, {"bar", "blip_ambient_bar"},
    {"酒吧", "blip_ambient_bar"}, {"club", "blip_ambient_location_nightclub"},
    {"fishing", "blip_ambient_fishing_rod"}, {"钓鱼", "blip_ambient_fishing_rod"},
    {"gas station", "blip_ambient_store_gas_station"}, {"加油站", "blip_ambient_store_gas_station"},
    {"garage", "blip_ambient_garage"}, {"车库", "blip_ambient_garage"},
    {"ferry", "blip_ambient_ferry"}, {"train", "blip_ambient_train_station"}, {"bus", "blip_ambient_bus_stop"},
    {"store", "blip_ambient_store_convenience"}, {"店", "blip_ambient_store_convenience"},
    {"vehicle", "blip_car"}, {"载具", "blip_car"},
};

std::string_view spriteFor(const OverlayAppState& state, MarkerRef ref) {
    const Category* category = state.data.getCategory(ref);
    if (!category) return "blip_ambient_collectible";
    const auto& dataset = state.data.datasetFor(ref.source);
    const std::string_view group = category->groupIndex >= 0 &&
        static_cast<size_t>(category->groupIndex) < dataset.groups.size() ?
        std::string_view(dataset.groups[category->groupIndex].name) : std::string_view{};
    if (group == "Collectible Cards" || group == "收藏卡") return "blip_ambient_collectible_card";
    const std::string name = MapDataStore::toLowerAscii(category->name);
    for (const auto& entry : sprites) {
        if (name.find(entry.category) != std::string::npos) return entry.sprite;
    }
    if (group == "Standout Vehicles" || group == "Vehicles") return "blip_car";
    if (group == "WAiNK Locations" || group.find("AHOL") != std::string::npos) return "blip_ambient_photo";
    return "blip_ambient_collectible";
}

} // namespace

NativePin makeNativeMarker(const OverlayAppState& state, MarkerRef ref) {
    const bool collected = state.data.isCollected(ref);
    NativePin pin;
    pin.id = pinId(ref);
    // The generic collectible style has the pause-map actions and no unselectable component.
    // Category-specific collectible styles inherit that component on build 1.0.2.1.
    pin.style = nativeBlipHash("blip_style_collectible");
    pin.sprite = nativeBlipHash(spriteFor(state, ref));
    // Stock color-only modifiers in blip_data.zmt, with no map action or sprite changes.
    constexpr uint32_t collectiblePink = 0x3B249995u;
    constexpr uint32_t collectedGrey = 0x4BDC0561u;
    pin.modifier = collected ? collectedGrey : collectiblePink;
    pin.scale = (collected ? 0.72f : 1.0f) * state.cfg.iconScale;
    state.markerWorldPos(*state.data.getMarker(ref), pin.wx, pin.wy);
    return pin;
}

std::vector<NativePin> selectNativeMarkers(const OverlayAppState& state, const PlayerTelemetry& tel,
                                           const NativeMapSnapshot& view) {
    if (!state.cfg.overlayEnabled || !view.supportedBuild || tel.screenFadedOut ||
        (!view.active && !tel.valid)) return {};

    struct Candidate {
        MarkerRef ref;
        double score;
    };
    std::vector<Candidate> candidates;
    for (MapSource source : {MapSource::MapGenie, MapSource::Gamersky}) {
        if (state.cfg.source != MapSource::Both && state.cfg.source != source) continue;
        const auto& data = state.data.datasetFor(source);
        for (int i = 0; i < static_cast<int>(data.markers.size()); ++i) {
            const MarkerRef ref{source, i};
            const Marker& marker = data.markers[i];
            if (!state.markerShown(ref) || (marker.catIndex >= 0 && !data.categories[marker.catIndex].enabled)) continue;
            double wx, wy;
            state.markerWorldPos(marker, wx, wy);
            const bool useView = view.active && !view.inInterior;
            const double dx = wx - (useView ? view.camCenterX : tel.wx);
            const double dy = wy - (useView ? view.camCenterY : tel.wy);
            double score = dx * dx + dy * dy;
            if (!std::isfinite(score)) continue;
            if (useView) {
                float x = 0, y = 0;
                if (view.projectWorldToNorm(wx, wy, view.zPlane, x, y) &&
                    x >= 0 && x <= 1 && y >= 0 && y <= 1) score *= 0.01;
            }
            if (ref == state.pinnedMarker) score = -1;
            candidates.push_back({ref, score});
        }
    }
    const size_t count = std::min(nativeMarkerLimit, candidates.size());
    std::partial_sort(candidates.begin(), candidates.begin() + count, candidates.end(),
        [](const Candidate& a, const Candidate& b) {
            if (a.score != b.score) return a.score < b.score;
            return pinId(a.ref) < pinId(b.ref);
        });
    std::vector<NativePin> selected;
    selected.reserve(count);
    for (size_t i = 0; i < count; ++i) selected.push_back(makeNativeMarker(state, candidates[i].ref));
    return selected;
}

void projectNativeMarkerHitTargets(OverlayAppState& state) {
    state.visiblePins.clear();
    if (!state.nativeMap.active || state.nativeMap.inInterior || !state.cfg.overlayEnabled) return;
    for (uint64_t id : state.registeredPins) {
        const MarkerRef ref{static_cast<MapSource>(id >> 32), static_cast<int>(id & 0xFFFFFFFFu)};
        const Marker* marker = state.data.getMarker(ref);
        if (!marker || !state.markerShown(ref)) continue;
        double wx, wy;
        state.markerWorldPos(*marker, wx, wy);
        float x, y;
        if (state.nativeMap.projectWorldToDip(wx, wy, state.viewW, state.viewH, x, y) &&
            x >= 0 && x <= state.viewW && y >= 0 && y <= state.viewH) {
            state.visiblePins.push_back({ref, x, y, state.data.isCollected(ref)});
        }
    }
}

MarkerRef pickNativeMarker(const OverlayAppState& state, float x, float y, float radius) {
    MarkerRef closest;
    float distanceSquared = radius * radius;
    for (const auto& pin : state.visiblePins) {
        if (!state.markerShown(pin.ref)) continue;
        const float dx = pin.sx - x, dy = pin.sy - y;
        const float next = dx * dx + dy * dy;
        if (next < distanceSquared ||
            (closest.valid() && next == distanceSquared && pinId(pin.ref) < pinId(closest))) {
            distanceSquared = next;
            closest = pin.ref;
        }
    }
    return closest;
}

MarkerRef markerAtMapReticle(const OverlayAppState& state) {
    // The gamepad pans the map under its fixed reticle. The desktop pointer does not follow it.
    return pickNativeMarker(state, state.viewW * 0.5f, state.viewH * 0.5f, 36.0f);
}

} // namespace lmap
