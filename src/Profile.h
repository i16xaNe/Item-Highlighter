#pragma once
#include "json.hpp"
#include <algorithm>
#include <array>
#include <set>
#include <string>
#include <vector>

namespace items {
using json = nlohmann::json;
inline constexpr char anyType[] = "Any";
struct Condition {
    std::string mod;
    int tier = 0;
    bool useMin = false;
    float minimum = 0;
    int component = 0;
    bool additional = false, enabled = true;
    NLOHMANN_DEFINE_TYPE_INTRUSIVE_WITH_DEFAULT(Condition, mod, tier, useMin, minimum, component, additional,
                                                enabled)
};
struct Criterion {
    std::string mod;
    bool byTier = false;
    std::set<std::string> members;
    std::string name;
    bool group() const {
        return mod.empty();
    }
    bool uses(const std::string& id) const {
        return group() ? members.contains(id) : mod == id;
    }
    NLOHMANN_DEFINE_TYPE_INTRUSIVE_WITH_DEFAULT(Criterion, mod, byTier, members, name)
};
struct Rule {
    static constexpr int maxMods = 6, maxFreePerSide = 3;
    std::string category = anyType;
    std::set<std::string> bases;
    int level = 1, minRequired = 0, minAdditional = 1;
    bool enabled = true;
    std::vector<Condition> conditions;
    int maxLevel = 100, rarity = -1;
    static constexpr int itemLevelCap = 100;
    int minItemLevel = 0;
    int minFreePrefixes = 0, minFreeSuffixes = 0;
    int color = 0x5BB1FF;
    int additionalColor = 0xFFB020;
    bool markBest = false;
    std::vector<Criterion> criteria;
    void clampMinima() {
        minRequired = std::clamp(minRequired, 0, maxMods);
        minAdditional = std::clamp(minAdditional, 0, maxMods - minRequired);
        minFreePrefixes = std::clamp(minFreePrefixes, 0, maxFreePerSide);
        minFreeSuffixes = std::clamp(minFreeSuffixes, 0, maxFreePerSide);
    }
    NLOHMANN_DEFINE_TYPE_INTRUSIVE_ONLY_SERIALIZE(Rule, category, bases, level, minRequired, minAdditional,
                                                  enabled, conditions, maxLevel, rarity, minItemLevel, minFreePrefixes,
                                                  minFreeSuffixes, color, additionalColor, markBest, criteria)
    friend void from_json(const json& j, Rule& rule) {
        Rule r;
        r.category = j.value("category", std::string("Boots"));
        if (j.contains("bases"))
            j.at("bases").get_to(r.bases);
        else if (auto legacy = j.value("base", std::string{}); !legacy.empty())
            r.bases.insert(legacy);
        r.bases.erase("");
        r.level = j.value("level", r.level);
        r.minItemLevel = std::clamp(j.value("minItemLevel", 0), 0, itemLevelCap);
        r.maxLevel = j.value("maxLevel", r.maxLevel);
        r.enabled = j.value("enabled", r.enabled);
        r.conditions = j.value("conditions", r.conditions);
        if (j.contains("minRequired"))
            j.at("minRequired").get_to(r.minRequired);
        else if (!r.conditions.empty())
            r.minRequired = std::clamp(j.value("needed", 1), 1, static_cast<int>(r.conditions.size()));
        r.minAdditional = j.value("minAdditional", r.minAdditional);
        r.rarity = j.value("rarity", r.rarity);
        r.minFreePrefixes = j.value("minFreePrefixes", 0);
        r.minFreeSuffixes = j.value("minFreeSuffixes", 0);
        r.color = j.value("color", r.color);
        r.additionalColor = j.value("additionalColor", r.additionalColor);
        r.markBest = j.value("markBest", false);
        r.criteria = j.value("criteria", r.criteria);
        rule = std::move(r);
    }
};
struct Profile {
    std::string name;
    std::vector<Rule> rules;
    std::array<bool, 3> scopes{true, true, true};
    NLOHMANN_DEFINE_TYPE_INTRUSIVE_WITH_DEFAULT(Profile, name, rules, scopes)
};
struct Settings {
    int version = 2, active = 0, language = 0;
    std::vector<Profile> profiles;
    NLOHMANN_DEFINE_TYPE_INTRUSIVE_WITH_DEFAULT(Settings, version, active, language, profiles)
    static Settings example(bool ru) {
        Rule boots;
        boots.category = "Boots";
        boots.level = 85;
        boots.minRequired = 2;
        boots.conditions = {
            {"2820036dfd3555722e49", 2}, {"422fc325c9dfed8751c9", 1, true, 100}, {"fd89623805956aeacfcd"}};
        boots.conditions.back().additional = true;
        return {2, 0, 0, {{ru ? "Эндгейм" : "Endgame", {boots}}}};
    }
    void validate() {
        if ((version != 1 && version != 2) || profiles.empty())
            throw std::runtime_error("invalid settings");
        version = 2;
        active = std::clamp(active, 0, static_cast<int>(profiles.size()) - 1);
        language = std::clamp(language, 0, 2);
        for (auto& p : profiles)
            for (auto& r : p.rules) {
                r.level = std::clamp(r.level, 1, 100);
                r.maxLevel = std::clamp(r.maxLevel, r.level, 100);
                if (r.rarity < -1 || r.rarity > 3)
                    r.rarity = -1;
                if (r.color < 0 || r.color > 0xFFFFFF)
                    r.color = Rule{}.color;
                if (r.additionalColor < 0 || r.additionalColor > 0xFFFFFF)
                    r.additionalColor = Rule{}.additionalColor;
                std::set<std::string> keys;
                std::erase_if(r.conditions, [&](const Condition& c) { return !keys.insert(c.mod).second; });
                std::set<std::string> seen;
                std::erase_if(r.criteria, [&](Criterion& c) {
                    if (c.group()) {
                        std::erase_if(c.members, [&](const std::string& k) { return !keys.contains(k); });
                        return c.members.empty();
                    }
                    return !keys.contains(c.mod) || !seen.insert(c.mod).second;
                });
                r.clampMinima();
                for (auto& c : r.conditions)
                    c.component = std::clamp(c.component, 0, 1);
            }
    }
};

}
