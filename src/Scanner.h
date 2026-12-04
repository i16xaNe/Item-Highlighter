#pragma once
#include "GroundDrops.h"
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

namespace items {
using Clock = std::chrono::steady_clock;
struct Highlight {
    Box rect;
    int color;
    size_t rule;
    uintptr_t address;
    Scope scope;
    Rank rank;
    std::string base;
    bool best = false;
};
inline void markWinners(std::vector<Highlight>& boxes, std::vector<uintptr_t>& previous, size_t ruleCount) {
    previous.resize(ruleCount);
    std::vector<Highlight*> winners(ruleCount, nullptr);
    for (auto& box : boxes) {
        box.best = false;
        if (box.rank.empty())
            continue;
        auto& winner = winners[box.rule];
        auto tieOrder = [&](const Highlight& h) {
            return std::tuple(h.address != previous[h.rule], h.address, h.rect.y, h.rect.x);
        };
        if (!winner || box.rank > winner->rank ||
            (box.rank == winner->rank && tieOrder(box) < tieOrder(*winner)))
            winner = &box;
    }
    for (size_t i = 0; i < ruleCount; ++i) {
        previous[i] = winners[i] ? winners[i]->address : 0;
        if (winners[i])
            winners[i]->best = true;
    }
}
struct Frame {
    uint64_t area = 0;
    std::vector<Highlight> boxes;
    std::vector<GroundDrop> ground;
    DropPosition playerPosition;
    bool playerValid = false;
    Clock::time_point at{};
};
class Scanner {
    const PluginSDK::Context* ctx = nullptr;
    const Catalog* catalog = nullptr;
    std::mutex mutex;
    std::condition_variable wake;
    std::thread worker;
    bool stopping = false;
    std::shared_ptr<const Profile> profile;
    uint64_t version = 0;
    float width = 0, height = 0;
    Clock::time_point heartbeat{};
    std::shared_ptr<const Frame> frame;
    struct Cached {
        std::string path;
        bool identified;
        int revision;
        ItemDetails details;
        Clock::time_point readAt;
    };
    std::unordered_map<uintptr_t, Cached> cache;
    GroundDrops groundDrops;
    uint64_t lastArea = 0;
    uint64_t selectionEpoch = 0, lastSelectionEpoch = 0;
    std::vector<uintptr_t> previousWinners;
    size_t cursor = 0;

    Frame scan(const Profile& p, uint64_t selection, float w, float h) {
        Frame out;
        if (!ctx->Game.IsInGame() || !ctx->Game.IsForeground() || ctx->Game.IsHostAutomationActive()) {
            cache.clear();
            return out;
        }
        out.area = ctx->Game.GetAreaChangeCounter();
        if (out.area != lastArea || lastSelectionEpoch != selection) {
            previousWinners.clear();
            lastSelectionEpoch = selection;
        }
        if (out.area != lastArea) {
            groundDrops.clear();
            cache.clear();
            lastArea = out.area;
        }
        auto player = ctx->Entities.GetPlayer();
        const int level =
            player.Components.Player ? ctx->Components.ReadPlayer(player.Components.Player).Level : 0;
        auto inventories = ctx->Inventory.GetAll();
        bool stash = p.scopes[Stash] && ctx->Game.EnumerateStashTabs(PluginSDK::StashDomain::Own).IsOpen();
        struct Visible {
            const PluginSDK::InventoryItem* item;
            const Category* cat;
            const std::string* key;
            std::string path;
            Box box;
            int revision;
            bool npc;
            Scope scope;
        };
        std::vector<Visible> visible;
        const auto all = catalog->categories.find(anyType);
        const bool includeUnknown = std::any_of(p.rules.begin(), p.rules.end(), [](const Rule& r) {
            return r.enabled && r.category == anyType && r.bases.empty();
        });
        auto collect = [&](const PluginSDK::Inventory& inv, Scope scope, bool npc) {
            if (scope == Other || !p.scopes[scope])
                return;
            for (const auto& it : inv.Items) {
                auto b = itemBox(inv, it, w, h);
                if (!b || !it.Address)
                    continue;
                std::string path = it.Path;
                auto found = catalog->categoryOfBase.find(path);
                if (npc && found == catalog->categoryOfBase.end() && !path.starts_with("Metadata/Items/")) {
                    auto entityPath = ctx->Inventory.ReadItemPath(it.Address);
                    if (!entityPath.empty()) {
                        path = std::move(entityPath);
                        found = catalog->categoryOfBase.find(path);
                    }
                }
                if (found == catalog->categoryOfBase.end()) {
                    auto byName = catalog->pathByDisplayName.find(it.BaseTypeName);
                    if (byName != catalog->pathByDisplayName.end())
                        found = catalog->categoryOfBase.find(byName->second);
                }
                if (found != catalog->categoryOfBase.end())
                    visible.push_back({&it, &catalog->categories.at(found->second), &found->second,
                                       found->first, *b, inv.ServerRequestCounter, npc, scope});
                else if (path.starts_with("Metadata/Items/")) {
                    const auto folder =
                        catalog->categoryByFolder.find(path.substr(0, path.find_last_of('/')));
                    const auto type = folder != catalog->categoryByFolder.end() && !folder->second.empty()
                                          ? catalog->categories.find(folder->second)
                                          : all;
                    if (type != all || includeUnknown)
                        visible.push_back({&it, &type->second, &type->first, std::move(path), *b,
                                           inv.ServerRequestCounter, npc, scope});
                }
            }
        };
        for (auto& inv : inventories) {
            if (inv.InventoryId == npcShopId || inv.Items.empty())
                continue;
            const char* raw = ctx->Inventory.GetName(inv.InventoryId);
            const char* name = raw ? raw : "";
            bool externalGrid = inv.TotalBoxesY >= 4 && inv.TotalBoxesX >= 4;
            Scope scope = scopeOf(inv.InventoryId, name, stash, externalGrid);
            collect(inv, scope, false);
        }
        ShopRead shop{};
        if (p.scopes[Shop]) {
            shop = readShop(*ctx, out.area);
            if (shop.published())
                collect(shop.stock, Shop, true);
        }
        std::vector<Highlight> shopMatches;
        MatchedShopItems matchedDetails;
        auto now = Clock::now();
        std::erase_if(cache, [&](auto& kv) { return now - kv.second.readAt > std::chrono::seconds(6); });
        std::vector<size_t> dangerRules;
        for (size_t i = 0; i < p.rules.size(); ++i) {
            const auto& r = p.rules[i];
            if (r.enabled && r.category == "Waystones" && r.minDangerous > 0 &&
                std::any_of(r.conditions.begin(), r.conditions.end(), [](const Condition& c) {
                    return c.enabled && c.role == ModRole::Dangerous;
                }))
                dangerRules.push_back(i);
        }
        size_t start = visible.empty() ? 0 : cursor % visible.size();
        int reads = 0;
        for (size_t step = 0; step < visible.size(); ++step) {
            const auto& v = visible[(start + step) % visible.size()];
            auto& item = *v.item;
            std::optional<ItemDetails> vendorDetails;
            const size_t dangerCount = *v.key == "Waystones" ? dangerRules.size() : 0;
            for (size_t pass = 0; pass < dangerCount + p.rules.size(); ++pass) {
                const bool checkDanger = pass < dangerCount;
                const size_t ri = checkDanger ? dangerRules[pass] : pass - dangerCount;
                const auto& r = p.rules[ri];
                if (!candidate(r, *v.key, v.path, level))
                    continue;
                const ItemDetails* details = nullptr;
                const int minItemLevel = r.usesLevelFilters() ? r.minItemLevel : 0;
                const bool checkInstilling = r.instilledPassive && catalog->offersInstilling(r);
                const bool needsDetails = checkDanger || checkInstilling || minItemLevel > 0 || r.rarity >= 0 || r.minFreePrefixes || r.minFreeSuffixes ||
                                          (!r.conditions.empty() && (r.minRequired || r.minAdditional ||
                                                                     (r.markBest && !r.criteria.empty())));
                if (v.npc && needsDetails) {
                    if (!vendorDetails)
                        vendorDetails = readDetails(*ctx, item);
                    details = &*vendorDetails;
                } else if (needsDetails) {
                    auto pos = cache.find(item.Address);
                    bool current = pos != cache.end() && pos->second.path == item.Path &&
                                   pos->second.identified == item.IsIdentified &&
                                   pos->second.revision == v.revision;
                    if (!current || now - pos->second.readAt >= std::chrono::seconds(2)) {
                        if (reads < 24) {
                            pos = cache
                                      .insert_or_assign(item.Address,
                                                        Cached{item.Path, item.IsIdentified, v.revision,
                                                               readDetails(*ctx, item), now})
                                      .first;
                            ++reads;
                            cursor = start + step + 1;
                        } else if (!current) {
                            if (checkDanger)
                                break;
                            continue;
                        }
                    }
                    details = &pos->second.details;
                }
                auto unique = catalog->selectedUnique(r);
                if (!r.uniqueItem.empty() && (!unique || !details || details->rarity != 3 ||
                                              !unique->matches(v.path, details->uniqueName)))
                    continue;
                const auto& mods = unique ? unique->modifiers : *v.cat;
                if (details && !checkDanger) {
                    if (checkInstilling && !hasInstilledPassive(details->rolls, r.instilledPassive))
                        continue;
                    if (minItemLevel > 0 && details->itemLevel < minItemLevel)
                        continue;
                    if (r.rarity >= 0 && r.rarity != details->rarity)
                        continue;
                    if (!fitsFreeSlots(r, *v.key, *v.cat, details->rarity, details->identified,
                                       details->rolls))
                        continue;
                }
                static const std::vector<Roll> noRolls;
                Rank rank;
                std::optional<int> color;
                if (checkDanger) {
                    if (matchesDanger(r, mods, details->rolls))
                        color = r.dangerColor;
                } else {
                    color = matchColor(r, mods, details ? details->rolls : noRolls,
                                       r.markBest && !r.criteria.empty() ? &rank : nullptr,
                                       !unique && r.category == anyType ? &all->second : &mods);
                }
                if (!color)
                    continue;
                auto& target = v.npc ? shopMatches : out.boxes;
                std::string base = rank.empty() ? std::string{} : v.path;
                target.push_back(
                    {v.box, *color, ri, item.Address, v.scope, std::move(rank), std::move(base)});
                if (v.npc && vendorDetails)
                    matchedDetails.emplace_back(&item, std::move(*vendorDetails));
                break;
            }
        }
        if (!shopMatches.empty()) {
            const bool stable = shopStillMatches(*ctx, out.area, shop, matchedDetails);
            if (stable) {
                out.boxes.insert(out.boxes.end(), std::make_move_iterator(shopMatches.begin()),
                                 std::make_move_iterator(shopMatches.end()));
            }
        }
        out.playerPosition = {player.WorldX, player.WorldY, player.WorldZ};
        out.playerValid = player.IsValid;
        out.ground = groundDrops.scan(*ctx, *catalog, p, player, inventories, w, h);
        if (out.area != ctx->Game.GetAreaChangeCounter())
            return {};
        if (p.scopes[Shop])
            ctx->Inventory.Scan(npcShopId);
        markWinners(out.boxes, previousWinners, p.rules.size());
        out.at = Clock::now();
        return out;
    }
    void run() {
        std::unique_lock lock(mutex);
        while (!stopping) {
            const auto generation = version;
            if (width > 0 && height > 0 && Clock::now() - heartbeat < std::chrono::seconds(1)) {
                auto p = profile;
                auto selection = selectionEpoch;
                float w = width, h = height;
                lock.unlock();
                Frame next;
                try {
                    if (ctx->Game.IsInGame() && ctx->Game.IsForeground() &&
                        !ctx->Game.IsHostAutomationActive()) {
                        auto area = ctx->Game.GetAreaChangeCounter();
                        ctx->Inventory.Scan(-1);
                        lock.lock();
                        if (wake.wait_for(lock, std::chrono::milliseconds(85),
                                          [&] { return stopping || version != generation; }))
                            continue;
                        lock.unlock();
                        if (area == ctx->Game.GetAreaChangeCounter())
                            next = scan(*p, selection, w, h);
                    }
                } catch (const std::exception&) {
                    cache.clear();
                }
                lock.lock();
                if (generation == version && !stopping)
                    frame = next.at == Clock::time_point{} ? nullptr
                                                           : std::make_shared<const Frame>(std::move(next));
            } else {
                frame = {};
                cache.clear();
            }
            wake.wait_for(lock, std::chrono::milliseconds(230),
                          [&] { return stopping || version != generation; });
        }
    }

  public:
    ~Scanner() {
        stop();
    }
    void start(const PluginSDK::Context* c, const Catalog& data, const Profile& p) {
        stop();
        ctx = c;
        catalog = &data;
        profile = std::make_shared<const Profile>(p);
        stopping = false;
        width = height = 0;
        worker = std::thread([this] { run(); });
    }
    void stop() {
        {
            std::lock_guard lock(mutex);
            stopping = true;
        }
        wake.notify_all();
        if (worker.joinable())
            worker.join();
        groundDrops.clear();
        cache.clear();
        previousWinners.clear();
        frame = {};
    }
    void update(const Profile& p, bool resetWinners) {
        std::lock_guard lock(mutex);
        if (resetWinners)
            ++selectionEpoch;
        profile = std::make_shared<const Profile>(p);
        ++version;
        frame = {};
        wake.notify_one();
    }
    std::shared_ptr<const Frame> tick(float w, float h, uint64_t area) {
        std::lock_guard lock(mutex);
        if (width != w || height != h) {
            frame = {};
            ++version;
            wake.notify_one();
        }
        width = w;
        height = h;
        heartbeat = Clock::now();
        if (!frame || frame->area != area || heartbeat - frame->at > std::chrono::seconds(1))
            return {};
        return frame;
    }
};
}
