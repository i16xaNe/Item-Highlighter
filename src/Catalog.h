#pragma once
#include "Profile.h"
#include <array>
#include <filesystem>
#include <fstream>
#include <map>
#include <unordered_map>

namespace items {
using Text = std::array<std::string, 2>;

struct ModType {
    Text text;
    std::map<std::string, int> byId;
    std::unordered_map<uint32_t, int> byHash;
    std::set<int> tiers;
    std::string primaryStat;
    std::unordered_map<std::string, std::set<int>> byAffix;
    struct Range {
        int tier;
        std::vector<std::array<float, 2>> limits;
    };
    std::vector<Range> ranges;
    int generation = 0;
    int values = 1;
};
struct Category {
    std::string ru;
    std::vector<size_t> poolIds;
    std::map<std::string, Text> bases;
    std::map<std::string, int> defences;
    std::map<std::string, ModType> mods;
    std::unordered_map<std::string, std::vector<std::string>> groupsByStat;
    std::map<std::string, std::vector<std::string>> alternatives;
    std::unordered_map<std::string, int> sidesById;
    std::unordered_map<uint32_t, int> sidesByHash;
};
struct Catalog {
    std::map<std::string, Category> categories;
    std::unordered_map<std::string, std::string> categoryOfBase;
    std::unordered_map<std::string, std::string> categoryByFolder;
    std::unordered_map<std::string, std::string> pathByDisplayName;
    std::vector<std::set<std::string>> modPools;
    std::unordered_map<std::string, size_t> poolByBase;

    std::set<std::string> availableMods(const Rule& rule) const {
        const auto& category = categories.at(rule.category);
        std::set<size_t> pools;
        if (rule.bases.empty())
            pools.insert(category.poolIds.begin(), category.poolIds.end());
        else
            for (const auto& path : rule.bases) {
                auto it = poolByBase.find(path);
                if (it != poolByBase.end() && category.bases.contains(path))
                    pools.insert(it->second);
            }
        std::set<std::string> result;
        for (auto pool : pools)
            for (const auto& id : modPools[pool]) {
                auto family = category.alternatives.find(id);
                result.insert(family == category.alternatives.end() ? id : family->second.front());
            }
        return result;
    }

    static Catalog load(const std::filesystem::path& path) {
        std::ifstream input(path);
        auto file = json::parse(input);
        if (file.at("format") != 2)
            throw std::runtime_error("catalog format");
        Catalog result;
        for (auto& [key, data] : file.at("categories").items()) {
            auto& category = result.categories[key];
            data.at("ru").get_to(category.ru);
            data.at("bases").get_to(category.bases);
            for (const auto& pool : data.at("pools")) {
                auto index = result.modPools.size();
                category.poolIds.push_back(index);
                for (const auto& base : pool.at("bases"))
                    result.poolByBase.emplace(base.get<std::string>(), index);
                result.modPools.push_back(pool.at("mods").get<std::set<std::string>>());
            }
            if (data.contains("defences"))
                data.at("defences").get_to(category.defences);
            for (auto& [pathId, names] : category.bases) {
                result.categoryOfBase.emplace(pathId, key);
                auto folder = pathId.substr(0, pathId.find_last_of('/'));
                auto [it, added] = result.categoryByFolder.emplace(folder, key);
                if (!added && it->second != key)
                    it->second.clear();
                for (auto& name : names) {
                    if (name.empty())
                        continue;
                    auto [it, fresh] = result.pathByDisplayName.emplace(name, pathId);
                    if (!fresh && it->second != pathId)
                        it->second.clear();
                }
            }
            for (auto& [modId, def] : data.at("mods").items()) {
                auto& mod = category.mods[modId];
                def.at("text").get_to(mod.text);
                mod.values = std::clamp(static_cast<int>(def.at("stats").size()), 1, 2);
                mod.generation = def.value("affix", "") == "prefix" ? 1 : 2;
                if (!def.at("stats").empty()) {
                    mod.primaryStat = def.at("stats")[0].get<std::string>();
                    category.groupsByStat[mod.primaryStat].push_back(modId);
                }
                for (auto& [id, row] : def.at("tiers").items()) {
                    int tier = row.at(0).get<int>();
                    mod.byId[id] = tier;
                    auto hash = row.at(1).get<uint32_t>();
                    mod.byHash[hash] = tier;
                    category.sidesById[id] |= mod.generation;
                    category.sidesByHash[hash] |= mod.generation;
                    mod.tiers.insert(tier);
                    if (row.size() >= 4) {
                        for (const auto& text : row[2]) {
                            std::string name = text.get<std::string>();
                            if (!name.empty())
                                mod.byAffix[name].insert(tier);
                        }
                        ModType::Range range{tier};
                        for (const auto& pair : row[3])
                            if (pair.size() == 2 && pair[0].is_number() && pair[1].is_number())
                                range.limits.push_back({pair[0].get<float>(), pair[1].get<float>()});
                        if (!range.limits.empty())
                            mod.ranges.push_back(std::move(range));
                    }
                }
            }
        }
        if (result.categories.empty())
            throw std::runtime_error("empty catalog");
        Category all;
        all.ru = "Любой тип";
        for (const auto& [key, cat] : result.categories) {
            all.poolIds.insert(all.poolIds.end(), cat.poolIds.begin(), cat.poolIds.end());
            all.bases.insert(cat.bases.begin(), cat.bases.end());
            all.defences.insert(cat.defences.begin(), cat.defences.end());
            for (const auto& [hash, sides] : cat.sidesByHash)
                all.sidesByHash[hash] |= sides;
            for (const auto& [id, mod] : cat.mods) {
                auto [it, fresh] = all.mods.try_emplace(id, mod);
                if (fresh) {
                    if (!mod.primaryStat.empty())
                        all.groupsByStat[mod.primaryStat].push_back(id);
                    continue;
                }
                auto& combined = it->second;
                combined.tiers.insert(mod.tiers.begin(), mod.tiers.end());
                auto mergeTiers = [](auto& dst, const auto& src) {
                    for (const auto& [key, tier] : src) {
                        auto [entry, added] = dst.emplace(key, tier);
                        if (!added && entry->second != tier)
                            entry->second = 0;
                    }
                };
                mergeTiers(combined.byId, mod.byId);
                mergeTiers(combined.byHash, mod.byHash);
                for (const auto& [name, tiers] : mod.byAffix)
                    combined.byAffix[name].insert(tiers.begin(), tiers.end());
                for (const auto& range : mod.ranges)
                    if (std::none_of(combined.ranges.begin(), combined.ranges.end(), [&](const auto& other) {
                            return other.tier == range.tier && other.limits == range.limits;
                        }))
                        combined.ranges.push_back(range);
            }
        }
        std::map<std::pair<int, std::string>, std::vector<std::string>> families;
        for (auto& [id, mod] : all.mods) {
            std::string label = mod.text[0];
            std::string suffix = mod.generation == 1 ? " · prefix" : " · suffix";
            if (label.ends_with(suffix))
                label.resize(label.size() - suffix.size());
            families[{mod.generation, label}].push_back(id);
        }
        for (const auto& [label, ids] : families) {
            if (ids.size() < 2)
                continue;
            std::set<int> tiers;
            for (const auto& id : ids) {
                const auto& mod = all.mods.at(id);
                tiers.insert(mod.tiers.begin(), mod.tiers.end());
            }
            for (const auto& id : ids) {
                all.alternatives.emplace(id, ids);
                all.mods.at(id).tiers = tiers;
            }
        }
        result.categories.emplace(anyType, std::move(all));
        return result;
    }
};

}
