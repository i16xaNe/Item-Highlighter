#pragma once
#include "GroundLabelSearch.h"
#include <cmath>

namespace items {
struct DropPosition {
    float x{}, y{}, z{};
};
struct GroundDrop {
    DropPosition position;
    const Catalog::UniqueItem* unique{};
    bool visible{};
    std::vector<uintptr_t> labelWidgets;
    std::set<uintptr_t> wholeLabelWidgets;
};

class GroundDrops {
    struct Tracked {
        GroundDrop drop;
        std::string path;
        uintptr_t itemAddress{};
        std::string baseName, uniqueName;
        float gridX{}, gridY{};
        unsigned missingNearby{};
    };
    using Key = std::pair<uint32_t, uintptr_t>;
    std::map<Key, Tracked> tracked;
    std::set<Key> picked;
    std::map<const Catalog::UniqueItem*, int> backpackCounts;
    bool haveBackpack = false;
    GroundLabelSearch labelSearch;

  public:
    void clear() {
        tracked.clear();
        picked.clear();
        backpackCounts.clear();
        haveBackpack = false;
        labelSearch = {};
    }

    std::vector<GroundDrop> scan(const PluginSDK::Context& ctx, const Catalog& catalog, const Profile& profile,
                                 const PluginSDK::Entity& player, const std::vector<PluginSDK::Inventory>& inventories,
                                 float screenWidth, float screenHeight) {
        auto onScreen = [&](DropPosition p) {
            float x, y;
            return ctx.Render.WorldToScreen(p.x, p.y, p.z, x, y) &&
                   x >= 0 && x < screenWidth && y >= 0 && y < screenHeight;
        };
        std::set<const Catalog::UniqueItem*> enabled;
        for (const auto& id : profile.groundUniques) {
            if (auto u = catalog.uniques.find(id); u != catalog.uniques.end())
                enabled.insert(&u->second);
        }
        if (enabled.empty()) {
            clear();
            return {};
        }
        std::erase_if(tracked, [&](const auto& entry) { return !enabled.contains(entry.second.drop.unique); });
        for (auto& [key, t] : tracked)
            t.drop.visible = false;

        struct Candidate {
            uint32_t id;
            uintptr_t address;
            DropPosition position;
            float gridX, gridY;
        };
        std::vector<Candidate> candidates;
        ctx.Entities.Enumerate([&](const PluginSDK::Entity& e) {
            if (e.IsValid && e.Address) {
                if (e.EntitySubtype == PluginSDK::EntitySubtype::WorldItem || e.Components.HasWorldItem() ||
                    e.Path == L"Metadata/MiscellaneousObjects/WorldItem")
                    candidates.push_back({e.Id, e.Address, {e.WorldX, e.WorldY, e.WorldZ}, e.GridPositionX, e.GridPositionY});
            }
            return true;
        });
        std::set<Key> stillListed;
        for (const auto& c : candidates) {
            Key key{c.id, c.id ? 0 : c.address};
            if (picked.contains(key)) {
                stillListed.insert(key);
                continue;
            }
            auto it = tracked.find(key);
            if (it == tracked.end()) {
                if (ctx.Inventory.ReadItemRarity(c.address) != 3)
                    continue;
                auto name = ctx.Inventory.ReadItemUniqueName(c.address);
                if (name.empty())
                    continue;
                auto path = ctx.Inventory.ReadItemPath(c.address);
                auto match = std::find_if(enabled.begin(), enabled.end(), [&](const auto& entry) {
                    return entry->matches(path, name);
                });
                if (match == enabled.end())
                    continue;
                it = tracked.try_emplace(key).first;
                it->second.drop.unique = *match;
                it->second.path = std::move(path);
                it->second.uniqueName = std::move(name);
                it->second.baseName = ctx.Inventory.ReadItemBaseTypeName(c.address);
            }
            auto& t = it->second;
            if (!t.itemAddress || onScreen(c.position) || (player.IsValid && std::hypot(player.GridPositionX - c.gridX, player.GridPositionY - c.gridY) <= 16.f)) {
                if (auto inner = ctx.Entities.GetWorldItemInner(c.address); inner && inner->Address) {
                    if (t.itemAddress && t.itemAddress != inner->Address) {
                        tracked.erase(it);
                        continue;
                    }
                    t.itemAddress = inner->Address;
                } else if (ctx.Inventory.ReadItemUniqueName(c.address).empty()) {
                    continue;
                }
            }
            t.drop.position = c.position;
            t.drop.visible = true;
            t.gridX = c.gridX;
            t.gridY = c.gridY;
            t.missingNearby = 0;
        }
        picked.swap(stillListed);
        std::set<uintptr_t> carried;
        std::map<int, const PluginSDK::Inventory*> personal;
        for (const auto& inv : inventories)
            if (inv.InventoryId >= 1 && inv.InventoryId <= 16)
                personal[inv.InventoryId] = &inv;
        auto snapshot = ctx.Inventory.ReadSnapshot(1);
        if (snapshot.Ready && snapshot.AreaChangeCounter == ctx.Game.GetAreaChangeCounter())
            personal[1] = &snapshot.Value;
        PluginSDK::Inventory direct;
        if (!personal.contains(1)) {
            direct.Items = ctx.Inventory.GetItems(1);
            if (!direct.Items.empty())
                personal[1] = &direct;
        }
        std::map<const Catalog::UniqueItem*, int> counts;
        for (const auto& entry : enabled)
            counts.emplace(entry, 0);
        for (const auto& [id, inv] : personal) {
            for (const auto& item : inv->Items) {
                if (!item.Address || !carried.insert(item.Address).second)
                    continue;
                auto path = item.Path.starts_with("Metadata/Items/") ? item.Path : ctx.Inventory.ReadItemPath(item.Address);
                std::optional<std::string> directName;
                for (const auto* u : enabled)
                    if (u->bases.contains(path)) {
                        if (!u->matches(path, item.UniqueName) && !directName)
                            directName = ctx.Inventory.ReadItemUniqueName(item.Address);
                        if (u->matches(path, item.UniqueName) || (directName && u->matches(path, *directName))) {
                            ++counts[u];
                            break;
                        }
                    }
            }
        }
        auto distance = [&](const Tracked& t) {
            return std::hypot(player.GridPositionX - t.gridX, player.GridPositionY - t.gridY);
        };
        std::map<const Catalog::UniqueItem*, int> confirmed;
        for (const auto& [key, t] : tracked)
            if (t.itemAddress && carried.contains(t.itemAddress)) {
                picked.insert(key);
                ++confirmed[t.drop.unique];
            }
        if (personal.contains(1) && haveBackpack) {
            for (const auto& [u, count] : counts) {
                auto previous = backpackCounts.find(u);
                if (previous == backpackCounts.end())
                    continue;
                int gained = count - previous->second - confirmed[u];
                while (gained-- > 0) {
                    auto best = tracked.end();
                    for (auto it = tracked.begin(); it != tracked.end(); ++it) {
                        const auto& t = it->second;
                        if (t.drop.unique != u || picked.contains(it->first) ||
                            (t.drop.visible && !onScreen(t.drop.position) && (!player.IsValid || distance(t) > 16.f)))
                            continue;
                        if (best == tracked.end() || std::pair{t.drop.visible, distance(t)} <
                                                      std::pair{best->second.drop.visible, distance(best->second)})
                            best = it;
                    }
                    if (best == tracked.end())
                        break;
                    picked.insert(best->first);
                }
            }
        }
        if (personal.contains(1)) {
            haveBackpack = true;
            backpackCounts = std::move(counts);
        }
        GroundLabelSearch::Matches widgets;
        std::set<std::string> visibleNames;
        std::vector<std::vector<std::string>> namesByDrop;
        std::vector<GroundDrop> result;
        for (auto it = tracked.begin(); it != tracked.end();) {
            auto& t = it->second;
            if (!t.drop.visible) {
                if (onScreen(t.drop.position) || (player.IsValid && distance(t) <= 12.f))
                    ++t.missingNearby;
                else
                    t.missingNearby = 0;
            }
            if (picked.contains(it->first) || t.missingNearby >= 3) {
                it = tracked.erase(it);
                continue;
            }
            result.push_back(t.drop);
            auto& names = namesByDrop.emplace_back();
            if (t.drop.visible && onScreen(t.drop.position)) {
                names = {t.uniqueName, t.drop.unique->name[0], t.drop.unique->name[1], t.baseName};
                auto cat = catalog.categories.find(anyType);
                if (cat != catalog.categories.end()) {
                    auto base = cat->second.bases.find(t.path);
                    if (base != cat->second.bases.end())
                        names.insert(names.end(), base->second.begin(), base->second.end());
                }
                for (const auto& text : names) {
                    if (text.empty()) continue;
                    visibleNames.insert(text);
                    auto [entry, added] = widgets.try_emplace(text);
                    if (added) {
                        entry->second = ctx.Ui.FindElements(0, text, PluginSDK::UiMatchKind::StringId, 32, true, 32);
                        if (entry->second.empty()) {
                            const auto root = ctx.Ui.GetUiRoot();
                            if (root && root != ctx.Ui.GetGameUiRoot())
                                entry->second = ctx.Ui.FindElements(root, text, PluginSDK::UiMatchKind::StringId, 32, true, 32);
                        }
                        if (text == t.baseName && !text.starts_with("Exceptional ")) {
                            auto nodes = ctx.Ui.FindElements(0, "Exceptional " + text, PluginSDK::UiMatchKind::StringId, 32, true, 32);
                            entry->second.insert(entry->second.end(), nodes.begin(), nodes.end());
                        }
                    }
                }
                if (!t.uniqueName.empty() && !t.baseName.empty()) {
                    auto combined = ctx.Ui.FindElements(0, t.uniqueName + "\n" + t.baseName,
                                                        PluginSDK::UiMatchKind::StringId, 32, true, 32);
                    result.back().wholeLabelWidgets.insert(combined.begin(), combined.end());
                }
            }
            ++it;
        }
        labelSearch.append(ctx.Ui, visibleNames, widgets);
        for (size_t i = 0; i < result.size(); ++i) {
            auto& nodes = result[i].labelWidgets;
            std::set<uintptr_t> titles, bases;
            const auto& names = namesByDrop[i];
            for (size_t j = 0; j < names.size(); ++j) {
                const auto& name = names[j];
                auto entry = widgets.find(name);
                if (entry != widgets.end()) {
                    nodes.insert(nodes.end(), entry->second.begin(), entry->second.end());
                    auto& lines = j < 3 ? titles : bases;
                    lines.insert(entry->second.begin(), entry->second.end());
                }
            }
            auto& whole = result[i].wholeLabelWidgets;
            auto grouped = GroundLabelSearch::wholeLabels(ctx.Ui, titles, bases);
            whole.insert(grouped.begin(), grouped.end());
            nodes.insert(nodes.end(), whole.begin(), whole.end());
            std::sort(nodes.begin(), nodes.end());
            nodes.erase(std::unique(nodes.begin(), nodes.end()), nodes.end());
        }
        return result;
    }
};
}
