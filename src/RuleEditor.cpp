#include "Highlighter.h"

namespace items {
namespace {
std::wstring wide(const std::string& value) {
    if (value.empty())
        return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0);
    std::wstring result(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), result.data(), n);
    return result;
}
bool contains(const std::string& value, const std::wstring& query) {
    if (query.empty())
        return true;
    auto label = wide(value);
    return !label.empty() &&
           FindNLSStringEx(LOCALE_NAME_INVARIANT, FIND_FROMSTART | NORM_IGNORECASE, label.data(),
                           static_cast<int>(label.size()), query.data(), static_cast<int>(query.size()),
                           nullptr, nullptr, nullptr, 0) >= 0;
}
}
std::string Highlighter::typeName(const std::string& key) const {
    auto pos = catalog.categories.find(key);
    return ru && pos != catalog.categories.end() ? pos->second.ru : key;
}
std::string Highlighter::shortPath(const std::string& path) {
    return path.substr(path.find_last_of('/') + 1);
}
std::string Highlighter::baseName(const Category& category, const std::string& path) const {
    auto found = category.bases.find(path);
    return found == category.bases.end() ? shortPath(path) : found->second[ru];
}
std::string Highlighter::baseSummary(const Category& category, const Rule& r) const {
    if (r.bases.empty())
        return tr("Any base", "Любая база");
    auto label = baseName(category, *r.bases.begin());
    if (r.bases.size() > 1)
        label += "  +" + std::to_string(r.bases.size() - 1);
    return label;
}
std::vector<Choice> Highlighter::baseChoices(const Category& c, const Rule& r) const {
    std::map<std::string, int> repeats;
    for (auto& [path, names] : c.bases)
        ++repeats[names[ru]];
    std::vector<Choice> options;
    for (auto& [path, names] : c.bases) {
        auto label = names[ru];
        if (repeats[label] > 1)
            label += " · " + shortPath(path);
        options.push_back({path, label});
    }
    for (auto& path : r.bases)
        if (!c.bases.contains(path))
            options.push_back({path, shortPath(path)});
    std::sort(options.begin(), options.end(), [](auto& a, auto& b) { return a.label < b.label; });
    return options;
}
void Highlighter::chooseBases(Rule& r, const Category& c) {
    const char* labels[] = {tr("Other", "Прочие"),
                            tr("Armour", "Броня"),
                            tr("Evasion", "Уклонение"),
                            tr("Armour / Evasion", "Броня / уклонение"),
                            tr("Energy Shield (ES)", "Энергетический щит"),
                            tr("Armour / ES", "Броня / энергощит"),
                            tr("Evasion / ES", "Уклонение / энергощит"),
                            tr("Armour / Evasion / ES", "Броня / уклонение / энергощит")};
    if (basePicker.category != &c || basePicker.russian != ru || basePicker.font != ImGui::GetFont() ||
        basePicker.fontSize != ImGui::GetFontSize()) {
        basePicker = {&c, ru, ImGui::GetFont(), ImGui::GetFontSize(), 0};
        for (const auto& opt : baseChoices(c, Rule{}))
            basePicker.labelWidth = std::max(basePicker.labelWidth, ImGui::CalcTextSize(opt.label.c_str()).x);
    }
    const auto& style = ImGui::GetStyle();
    float textWidth = std::max(basePicker.labelWidth, ImGui::CalcTextSize(tr("Any base", "Любая база")).x);
    for (const auto& path : r.bases)
        if (!c.bases.contains(path))
            textWidth = std::max(textWidth, ImGui::CalcTextSize(shortPath(path).c_str()).x);
    if (!c.defences.empty())
        for (auto label : labels)
            textWidth = std::max(textWidth, ImGui::CalcTextSize(label).x + ImGui::GetFrameHeight() + style.ItemSpacing.x);
    const auto viewport = ImGui::GetMainViewport()->WorkSize;
    const float width = textWidth + ImGui::GetFrameHeight() + style.ItemSpacing.x + style.ScrollbarSize
                        + 4 * style.FramePadding.x + 2 * style.WindowPadding.x;
    const float rows = std::min<float>(10, c.bases.size() + 2);
    ImVec2 size{std::min(std::max(width, ImGui::CalcItemWidth()), viewport.x - 2 * style.DisplaySafeAreaPadding.x),
                std::min(rows * ImGui::GetFrameHeightWithSpacing() + style.WindowPadding.y * 2 + style.ItemSpacing.y,
                         viewport.y * .55f)};
    ImGui::SetNextWindowSizeConstraints(size, size);
    if (!ImGui::BeginCombo("##bases", baseSummary(c, r).c_str()))
        return;
    if (ImGui::IsWindowAppearing()) {
        search.clear();
        ImGui::SetKeyboardFocusHere();
    }
    ImGui::SetNextItemWidth(-1);
    PluginUi::InputString("##search", tr("Search...", "Поиск..."), search);
    bool any = r.bases.empty();
    if (ImGui::Checkbox(tr("Any base", "Любая база"), &any) && any) {
        r.bases.clear();
        changed();
    }
    ImGui::Separator();
    if (!ImGui::BeginChild("##baseList", {0, 0}, 0, ImGuiWindowFlags_AlwaysVerticalScrollbar)) {
        ImGui::EndChild();
        ImGui::EndCombo();
        return;
    }
    auto query = wide(search);
    const auto options = baseChoices(c, r);
    auto drawBase = [&](const Choice& opt) {
        bool selected = r.bases.contains(opt.id);
        ImGui::PushID(opt.id.c_str());
        if (ImGui::Checkbox(opt.label.c_str(), &selected)) {
            if (selected)
                r.bases.insert(opt.id);
            else
                r.bases.erase(opt.id);
            changed();
        }
        ImGui::PopID();
    };
    auto matches = [&](const Choice& opt) { return contains(opt.label, query) || contains(opt.id, query); };
    if (c.defences.empty()) {
        for (const auto& opt : options)
            if (matches(opt))
                drawBase(opt);
    } else {
        std::array<std::vector<const Choice*>, 8> groups;
        for (const auto& opt : options) {
            auto it = c.defences.find(opt.id);
            int mask = it == c.defences.end() ? 0 : it->second;
            groups[mask >= 0 && mask < 8 ? mask : 0].push_back(&opt);
        }
        auto toggleGroup = [&](const std::string& id, const std::vector<const Choice*>& group) {
            const auto count = std::count_if(group.begin(), group.end(),
                                             [&](auto opt) { return r.bases.contains(opt->id); });
            bool all = count == static_cast<decltype(count)>(group.size());
            ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, count > 0 && !all);
            bool clicked = ImGui::Checkbox(id.c_str(), &all);
            ImGui::PopItemFlag();
            if (clicked) {
                for (auto opt : group) {
                    if (all)
                        r.bases.insert(opt->id);
                    else
                        r.bases.erase(opt->id);
                }
                changed();
            }
        };
        for (int mask : {1, 2, 4, 3, 5, 6, 7, 0}) {
            const auto& group = groups[mask];
            bool showAll = query.empty() || contains(labels[mask], query);
            if (group.empty() || (!showAll && std::none_of(group.begin(), group.end(),
                                                           [&](auto opt) { return matches(*opt); })))
                continue;
            auto id = std::to_string(mask);
            toggleGroup("###allBases" + id, group);
            PluginUi::Tip(tr("Select the entire group", "Выбрать всю группу"));
            ImGui::SameLine();
            if (!query.empty())
                ImGui::SetNextItemOpen(true);
            if (!ImGui::CollapsingHeader((std::string(labels[mask]) + "###defence" + id).c_str()))
                continue;
            for (auto opt : group)
                if (showAll || matches(*opt))
                    drawBase(*opt);
        }
    }
    ImGui::EndChild();
    ImGui::EndCombo();
}
bool Highlighter::select(const char* id, const std::string& preview, std::string& key,
                         const std::function<std::vector<Choice>()>& options) {
    bool edited = false;
    const ImVec2 size{ImGui::CalcItemWidth(),
                      std::min(ImGui::GetMainViewport()->WorkSize.y * 0.4f,
                               ImGui::GetFrameHeightWithSpacing() + 12 * ImGui::GetTextLineHeightWithSpacing())};
    ImGui::SetNextWindowSizeConstraints(size, size);
    if (ImGui::BeginCombo(id, preview.c_str())) {
        if (ImGui::IsWindowAppearing()) {
            search.clear();
            searchOptions = options();
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::SetNextItemWidth(-1);
        bool resetScroll = PluginUi::InputString("##search", tr("Search...", "Поиск..."), search);
        auto query = wide(search);
        if (ImGui::BeginChild("##results", {0, 0}, 0, ImGuiWindowFlags_AlwaysVerticalScrollbar)) {
            if (resetScroll || ImGui::IsWindowAppearing())
                ImGui::SetScrollY(0);
            bool found = false;
            for (const auto& option : searchOptions) {
                if (!contains(option.label, query) && !contains(option.id, query))
                    continue;
                found = true;
                ImGui::PushID(option.id.c_str());
                if (ImGui::Selectable(option.label.c_str(), key == option.id)) {
                    key = option.id;
                    edited = true;
                    ImGui::CloseCurrentPopup();
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal) &&
                    ImGui::CalcTextSize(option.label.c_str()).x > ImGui::GetContentRegionAvail().x)
                    ImGui::SetTooltip("%s", option.label.c_str());
                ImGui::PopID();
            }
            if (!found)
                ImGui::TextDisabled("%s", tr("No matches", "Нет совпадений"));
        }
        ImGui::EndChild();
        ImGui::EndCombo();
    }
    return edited;
}
void Highlighter::profiles() {
    PluginUi::BeginCard("profilesCard");
    PluginUi::Heading(ICON_FA_LAYER_GROUP, tr("Profiles", "Профили"));
    ImGui::SetNextItemWidth(std::min(300.f, ImGui::GetContentRegionAvail().x * .45f));
    if (ImGui::BeginCombo("##profiles", profile().name.c_str())) {
        for (int i = 0; i < static_cast<int>(settings.profiles.size()); ++i) {
            ImGui::PushID(i);
            if (ImGui::Selectable(settings.profiles[i].name.c_str(), i == settings.active)) {
                settings.active = i;
                ruleIndex = 0;
                changed(true);
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button(tr("+ New profile", "+ Новый профиль"))) {
        rename = false;
        nameInput.clear();
        ImGui::OpenPopup("profileName");
    }
    ImGui::SameLine();
    if (PluginUi::SubtleButton(tr("Rename", "Переименовать"))) {
        rename = true;
        nameInput = profile().name;
        ImGui::OpenPopup("profileName");
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(settings.profiles.size() < 2);
    if (PluginUi::SubtleButton(tr("Delete", "Удалить")))
        ImGui::OpenPopup("deleteProfile");
    ImGui::EndDisabled();
    if (PluginUi::ConfirmPopup(
            "deleteProfile",
            tr("Delete this profile and its rules?", "Удалить этот профиль со всеми правилами?"),
            tr("Delete", "Удалить"), tr("Cancel", "Отмена"))) {
        settings.profiles.erase(settings.profiles.begin() + settings.active);
        settings.active = 0;
        ruleIndex = 0;
        changed(true);
    }
    if (ImGui::BeginPopup("profileName")) {
        ImGui::TextUnformatted(tr("Profile name", "Название профиля"));
        if (ImGui::IsWindowAppearing())
            ImGui::SetKeyboardFocusHere();
        bool enter = PluginUi::InputString("##name", "", nameInput, ImGuiInputTextFlags_EnterReturnsTrue);
        bool valid = nameInput.find_first_not_of(" \t\r\n") != nameInput.npos;
        ImGui::BeginDisabled(!valid);
        if ((ImGui::Button(tr("Save", "Сохранить")) || enter) && valid) {
            if (rename)
                profile().name = nameInput;
            else {
                settings.profiles.push_back(Profile{nameInput});
                settings.active = static_cast<int>(settings.profiles.size()) - 1;
                ruleIndex = 0;
            }
            changed(!rename);
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::EndPopup();
    }
    PluginUi::EndCard();
}
void Highlighter::list() {
    PluginUi::BeginCard("rulesCard");
    PluginUi::Heading(ICON_FA_LIST, tr("Profile rules", "Правила профиля"));
    auto& rules = profile().rules;
    int remove = -1;
    const float side = ImGui::GetFrameHeight();
    for (int i = 0; i < static_cast<int>(rules.size()); ++i) {
        auto& r = rules[i];
        ImGui::PushID(i);
        if (ImGui::Checkbox("##enabled", &r.enabled))
            changed();
        ImGui::SameLine();
        if (ImGui::ColorButton("##ruleColor", rgbVector(r.color),
                               ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop,
                               ImVec2(side, side)))
            ruleIndex = i;
        ImGui::SameLine();
        std::string label = typeName(r.category);
        auto c = catalog.categories.find(r.category);
        if (!r.bases.empty() && c != catalog.categories.end())
            label += " · " + baseSummary(c->second, r);
        float labelWidth =
            std::max(1.f, ImGui::GetContentRegionAvail().x - side - ImGui::GetStyle().ItemSpacing.x);
        ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0, .5f));
        if (ImGui::Selectable(label.c_str(), ruleIndex == i, 0, {labelWidth, side}))
            ruleIndex = i;
        ImGui::PopStyleVar();
        if (ImGui::IsItemHovered() && ImGui::CalcTextSize(label.c_str()).x > labelWidth)
            ImGui::SetTooltip("%s", label.c_str());
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(143, 43, 49, 255));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(184, 52, 61, 255));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(113, 32, 40, 255));
        if (ImGui::Button(ICON_FA_TRASH_CAN "###delete", {side, side}))
            ImGui::OpenPopup("deleteRule");
        ImGui::PopStyleColor(3);
        PluginUi::Tip(tr("Delete rule", "Удалить правило"));
        auto message = std::string(tr("Delete this rule?", "Удалить это правило?")) + "\n" + label;
        if (PluginUi::ConfirmPopup("deleteRule", message.c_str(), tr("Delete", "Удалить"),
                                   tr("Cancel", "Отмена")))
            remove = i;
        ImGui::PopID();
    }
    if (remove >= 0) {
        rules.erase(rules.begin() + remove);
        if (remove < ruleIndex)
            --ruleIndex;
        ruleIndex = std::min(ruleIndex, std::max(0, static_cast<int>(rules.size()) - 1));
        changed(true);
    }
    if (ImGui::Button(tr("+ Add rule", "+ Добавить правило"))) {
        rules.emplace_back();
        ruleIndex = static_cast<int>(rules.size()) - 1;
        changed();
    }
    PluginUi::EndCard();
}
void Highlighter::ruleColors(Rule& r) {
    bool columns =
        ImGui::GetContentRegionAvail().x >= 40.f * ImGui::GetFontSize() && ImGui::BeginTable("ruleColors", 2);
    for (int i = 0; i < 2; ++i) {
        if (columns)
            ImGui::TableNextColumn();
        ImGui::PushID(i);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(i ? tr("With additional mods", "С дополнительными модами")
                                 : tr("Main colour", "Основной цвет"));
        ImGui::SameLine();
        int& color = i ? r.additionalColor : r.color;
        if (ruleColorPicker(color, ru))
            changed();
        ImGui::PopID();
    }
    if (columns)
        ImGui::EndTable();
}
void Highlighter::editor() {
    PluginUi::BeginCard("editorCard");
    PluginUi::Heading(ICON_FA_FILTER, tr("Item rule", "Правило предмета"));
    auto& rules = profile().rules;
    if (rules.empty()) {
        PluginUi::Hint(
            tr("Add a rule to choose an item type.", "Добавьте правило, чтобы выбрать тип предмета."));
        PluginUi::EndCard();
        return;
    }
    auto& r = rules.at(ruleIndex);
    bool showConditions = false, showRanking = false;
    if (ImGui::BeginTabBar("ruleTabs")) {
        if (ImGui::BeginTabItem(tr("Conditions###conditions", "Условия###conditions"))) {
            showConditions = true;
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(tr("Best item###ranking", "Лучший предмет###ranking"))) {
            showRanking = true;
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    if (showConditions)
        conditions(r);
    if (showRanking) {
        if (auto cat = catalog.categories.find(r.category); cat != catalog.categories.end())
            rankingEditor(r, cat->second);
    }
    PluginUi::EndCard();
}
void Highlighter::conditions(Rule& r) {
    PluginUi::LabelColumn col(
        {tr("Item type", "Тип предмета"), tr("Base types", "Базы предмета"),
         tr("Character level", "Уровень персонажа"), tr("Item level from", "Уровень предмета от"), tr("Item rarity", "Редкость предмета"),
         tr("Minimum required", "Минимум обязательных"), tr("Minimum additional", "Минимум дополнительных"),
         tr("Min. free prefixes", "Свободных префиксов от"),
         tr("Min. free suffixes", "Свободных суффиксов от")});
    col.Row(tr("Item type", "Тип предмета"));
    auto types = [&] {
        std::vector<Choice> choices{{anyType, typeName(anyType)}};
        for (const auto& [key, category] : catalog.categories)
            if (key != anyType)
                choices.push_back({key, typeName(key)});
        return choices;
    };
    auto oldType = r.category;
    if (select("##type", typeName(r.category), r.category, types) && oldType != r.category) {
        const auto& next = catalog.categories.at(r.category);
        if (oldType == anyType) {
            const auto& alternatives = catalog.categories.at(anyType).alternatives;
            auto localKey = [&](const std::string& id) {
                if (!next.mods.contains(id) && alternatives.contains(id))
                    for (const auto& alias : alternatives.at(id))
                        if (next.mods.contains(alias))
                            return alias;
                return id;
            };
            for (auto& cond : r.conditions)
                cond.mod = localKey(cond.mod);
            for (auto& key : r.criteria) {
                if (!key.group())
                    key.mod = localKey(key.mod);
                else {
                    std::set<std::string> members;
                    for (const auto& member : key.members)
                        members.insert(localKey(member));
                    key.members = std::move(members);
                }
            }
        }
        std::erase_if(r.bases, [&](const auto& path) { return !next.bases.contains(path); });
        std::erase_if(r.conditions, [&](const auto& cond) { return !next.mods.contains(cond.mod); });
        std::erase_if(r.criteria, [&](Criterion& key) {
            if (!key.group())
                return !next.mods.contains(key.mod);
            std::erase_if(key.members, [&](const auto& mod) { return !next.mods.contains(mod); });
            return key.members.empty();
        });
        changed();
    }
    auto cat = catalog.categories.find(r.category);
    if (cat != catalog.categories.end()) {
        auto& c = cat->second;
        col.Row(tr("Base types", "Базы предмета"));
        chooseBases(r, c);
        int rarity = r.rarity + 1;
        col.Row(tr("Item rarity", "Редкость предмета"));
        if (PluginUi::Combo("##rarity", rarity,
                            {tr("Any", "Любая"), tr("Normal", "Обычная"), tr("Magic", "Магическая"),
                             tr("Rare", "Редкая"), tr("Unique", "Уникальная")})) {
            r.rarity = rarity - 1;
            changed();
        }
        if (PluginUi::SliderIntRow(col, tr("Item level from", "Уровень предмета от"), "##minItemLevel",
                                   &r.minItemLevel, 0, Rule::itemLevelCap,
                                   r.minItemLevel ? "%d" : tr("0 · Any", "0 · Любой"),
                                   tr("Minimum item level (ilvl). Set to 0 to ignore item level.",
                                      "Минимальный ilvl включительно. При 0 уровень предмета не проверяется.")))
            changed();
        col.Row(tr("Character level", "Уровень персонажа"));
        if (ImGui::DragIntRange2("##levels", &r.level, &r.maxLevel, 1, 1, 100, tr("From %d", "От %d"),
                                 tr("To %d", "До %d"), ImGuiSliderFlags_AlwaysClamp))
            changed();
        if (PluginUi::SliderIntRow(
                col, tr("Minimum required", "Минимум обязательных"), "##minRequired", &r.minRequired, 0,
                Rule::maxMods, "%d",
                tr("Matches needed for the main colour. At 0, only the other filters apply.",
                   "Столько обязательных модов нужно для основного цвета. При 0 достаточно остальных "
                   "фильтров."))) {
            r.clampMinima();
            changed();
        }
        int additionalMax = Rule::maxMods - r.minRequired;
        ImGui::BeginDisabled(additionalMax == 0);
        if (PluginUi::SliderIntRow(col, tr("Minimum additional", "Минимум дополнительных"), "##minAdditional",
                                   &r.minAdditional, 0, additionalMax, "%d",
                                   tr("Matches needed for the second colour. 0 disables it. The two "
                                      "thresholds can total up to 6.",
                                      "Столько дополнительных модов нужно для второго цвета. 0 отключает "
                                      "этот цвет. Сумма двух минимумов — до 6.")))
            changed();
        ImGui::EndDisabled();
        const char* zeroFree = tr("%d · Any", "%d · Без проверки");
        if (PluginUi::SliderIntRow(
                col, tr("Min. free prefixes", "Свободных префиксов от"), "##minFreePrefixes",
                &r.minFreePrefixes, 0, Rule::maxFreePerSide, r.minFreePrefixes ? "%d" : zeroFree,
                tr("0 ignores free prefix slots. 1–3 requires at least that many free prefixes.",
                   "При 0 свободные префиксы не проверяются. При 1–3 нужно хотя бы столько свободных "
                   "префиксов.")))
            changed();
        if (PluginUi::SliderIntRow(
                col, tr("Min. free suffixes", "Свободных суффиксов от"), "##minFreeSuffixes",
                &r.minFreeSuffixes, 0, Rule::maxFreePerSide, r.minFreeSuffixes ? "%d" : zeroFree,
                tr("0 ignores free suffix slots. 1–3 requires at least that many free suffixes.",
                   "При 0 свободные суффиксы не проверяются. При 1–3 нужно хотя бы столько свободных "
                   "суффиксов.")))
            changed();
        modifierGroup(r, c, 1);
        modifierGroup(r, c, 2);
        if (std::any_of(r.conditions.begin(), r.conditions.end(),
                        [&](const Condition& cond) { return !c.mods.contains(cond.mod); }))
            modifierGroup(r, c, 0);
        ImGui::Separator();
        ImGui::PushID(settings.active);
        ImGui::PushID(ruleIndex);
        ruleColors(r);
        ImGui::PopID();
        ImGui::PopID();
    }
}
void Highlighter::modifierGroup(Rule& r, const Category& category, int side) {
    ImGui::PushID(side);
    PluginUi::Heading(
        nullptr,
        side == 1   ? tr("Prefixes", "Префиксы")
        : side == 2 ? tr("Suffixes", "Суффиксы")
                    : tr("Unavailable mods", "Недоступные моды"),
        tr("Each enabled mod counts once towards its role when its tier and value match.",
           "Каждый включённый мод учитывается один раз в своей роли, если совпали тир и значение."));
    auto inGroup = [&](const Condition& cond) {
        auto def = category.mods.find(cond.mod);
        return (def == category.mods.end() ? 0 : def->second.generation) == side;
    };
    int count = static_cast<int>(std::count_if(r.conditions.begin(), r.conditions.end(), inGroup));
    int remove = -1;
    bool compact = ImGui::GetContentRegionAvail().x < 37.f * ImGui::GetFontSize();
    if (count && ImGui::BeginTable("mods", compact ? 4 : 5,
                                   ImGuiTableFlags_Resizable | ImGuiTableFlags_RowBg |
                                       ImGuiTableFlags_BordersInnerH)) {
        ImGui::TableSetupColumn(compact ? tr("Mod / Role", "Мод / Роль") : tr("Mod", "Мод"),
                                ImGuiTableColumnFlags_WidthStretch, 2.4f);
        if (!compact)
            ImGui::TableSetupColumn(tr("Role", "Роль"), ImGuiTableColumnFlags_WidthFixed,
                                    ImGui::CalcTextSize(tr("Additional", "Дополнительный")).x +
                                        ImGui::GetFrameHeight() + 2 * ImGui::GetStyle().FramePadding.x);
        ImGui::TableSetupColumn(tr("Tier", "Тир"), ImGuiTableColumnFlags_WidthFixed,
                                ImGui::GetFontSize() * 5);
        ImGui::TableSetupColumn(tr("Minimum value", "Минимальное значение"),
                                ImGuiTableColumnFlags_WidthStretch, 1.5f);
        ImGui::TableSetupColumn(" ", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 2.2f);
        ImGui::TableHeadersRow();
        for (int i = 0; i < static_cast<int>(r.conditions.size()); ++i) {
            auto& cond = r.conditions[i];
            if (!inGroup(cond))
                continue;
            auto def = category.mods.find(cond.mod);
            ImGui::PushID(i);
            ImGui::TableNextColumn();
            if (ImGui::Checkbox("##enabledMod", &cond.enabled))
                changed();
            ImGui::SameLine();
            ImGui::TextWrapped("%s", def == category.mods.end() ? tr("Unavailable mod", "Мод недоступен")
                                                                : def->second.text[ru].c_str());
            if (!compact)
                ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-1);
            int role = cond.additional ? 1 : 0;
            if (PluginUi::Combo("##role", role,
                                {tr("Required", "Обязательный"), tr("Additional", "Дополнительный")})) {
                cond.additional = role == 1;
                changed();
            }
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-1);
            std::string tier = cond.tier ? "T" + std::to_string(cond.tier) : tr("Any", "Любой");
            if (ImGui::BeginCombo("##tier", tier.c_str())) {
                if (ImGui::Selectable(tr("Any", "Любой"), !cond.tier)) {
                    cond.tier = 0;
                    changed();
                }
                if (def != category.mods.end())
                    for (int t : def->second.tiers) {
                        if (ImGui::Selectable(("T" + std::to_string(t)).c_str(), t == cond.tier)) {
                            cond.tier = t;
                            changed();
                        }
                    }
                ImGui::EndCombo();
            }
            ImGui::TableNextColumn();
            if (ImGui::Checkbox("##minimumOn", &cond.useMin))
                changed();
            PluginUi::Tip(tr("Set a minimum roll", "Задать минимальное значение"));
            if (cond.useMin) {
                ImGui::SameLine();
                ImGui::SetNextItemWidth(-1);
                if (ImGui::InputFloat("##value", &cond.minimum, 0, 0, "%.2f"))
                    changed();
                if (def != category.mods.end() && def->second.values > 1) {
                    if (PluginUi::Combo(
                            "##component", cond.component,
                            {tr("First value", "Первое значение"), tr("Second value", "Второе значение")}))
                        changed();
                }
            }
            ImGui::TableNextColumn();
            if (ImGui::SmallButton("X"))
                remove = i;
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (remove >= 0) {
        const auto& id = r.conditions[remove].mod;
        std::erase_if(r.criteria, [&](Criterion& key) {
            if (!key.group())
                return key.mod == id;
            key.members.erase(id);
            return key.members.empty();
        });
        r.conditions.erase(r.conditions.begin() + remove);
        changed();
    }
    if (!side) {
        ImGui::PopID();
        return;
    }
    std::string addition;
    auto availableMods = [&] {
        std::vector<Choice> options;
        for (const auto& key : catalog.availableMods(r)) {
            const auto& def = category.mods.at(key);
            if (def.generation != side)
                continue;
            auto family = category.alternatives.find(key);
            if (std::none_of(r.conditions.begin(), r.conditions.end(), [&](const Condition& c) {
                    return c.mod == key || (family != category.alternatives.end() &&
                                            std::find(family->second.begin(), family->second.end(), c.mod) !=
                                                family->second.end());
                }))
                options.push_back({key, def.text[ru]});
        }
        std::sort(options.begin(), options.end(), [](auto& a, auto& b) { return a.label < b.label; });
        return options;
    };
    ImGui::SetNextItemWidth(-1);
    const char* add =
        side == 1 ? tr("+ Add prefix", "+ Добавить префикс") : tr("+ Add suffix", "+ Добавить суффикс");
    if (select("##newMod", add, addition, availableMods)) {
        if (r.category == anyType && r.conditions.empty() && !r.minRequired) {
            r.minRequired = 1;
            r.clampMinima();
        }
        r.conditions.push_back(Condition{addition});
        changed();
    }
    ImGui::PopID();
}
void Highlighter::preview() {
    const auto& rules = profile().rules;
    if (rules.empty())
        return;
    const auto& r = rules.at(ruleIndex);
    auto found = catalog.categories.find(r.category);
    if (found == catalog.categories.end())
        return;
    const auto& c = found->second;
    ImGui::PushStyleColor(ImGuiCol_Border, rgba(r.color, 235));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, PluginUi::Colors().Surface);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, std::max(1.f, ImGui::GetFontSize() * .12f));
    ImGui::BeginChild("rulePreview", {0, 0},
                      ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY |
                          ImGuiChildFlags_AlwaysUseWindowPadding);
    PluginUi::Heading(ICON_FA_EYE, tr("Item preview", "Предпросмотр предмета"));
    if (!r.bases.empty())
        ImGui::TextWrapped("%s", baseSummary(c, r).c_str());
    const char* rarities[] = {tr("Any rarity", "Любая редкость"), tr("Normal", "Обычная"),
                              tr("Magic", "Магическая"), tr("Rare", "Редкая"), tr("Unique", "Уникальная")};
    ImGui::TextWrapped("%s · %s", typeName(r.category).c_str(), rarities[r.rarity + 1]);
    if (r.minItemLevel)
        ImGui::TextWrapped(tr("Item level %d+", "Уровень предмета %d+"), r.minItemLevel);
    ImGui::TextWrapped(tr("Character level %d–%d", "Уровень персонажа %d–%d"), r.level, r.maxLevel);
    ImGui::TextWrapped(tr("Minimum required: %d", "Минимум обязательных: %d"), r.minRequired);
    ImGui::TextWrapped(tr("Minimum additional: %d", "Минимум дополнительных: %d"), r.minAdditional);
    if (r.minFreePrefixes)
        ImGui::TextWrapped(tr("Free prefixes ≥ %d", "Свободных префиксов ≥ %d"), r.minFreePrefixes);
    if (r.minFreeSuffixes)
        ImGui::TextWrapped(tr("Free suffixes ≥ %d", "Свободных суффиксов ≥ %d"), r.minFreeSuffixes);
    if (r.conditions.empty())
        PluginUi::Hint(tr("No mods selected", "Моды не выбраны"));
    else {
        for (int side : {1, 2, 0}) {
            bool heading = false;
            for (const auto& cond : r.conditions) {
                auto mod = c.mods.find(cond.mod);
                if ((mod == c.mods.end() ? 0 : mod->second.generation) != side)
                    continue;
                if (!heading) {
                    ImGui::Separator();
                    const char* group = side == 1   ? tr("Prefixes", "Префиксы")
                                        : side == 2 ? tr("Suffixes", "Суффиксы")
                                                    : tr("Unavailable mods", "Недоступные моды");
                    ImGui::TextUnformatted(group);
                    heading = true;
                }
                std::string line = mod == c.mods.end() ? cond.mod : mod->second.text[ru];
                line += cond.additional ? tr(" · additional", " · дополнительный")
                                        : tr(" · required", " · обязательный");
                if (!cond.enabled)
                    line += tr(" · off", " · выключен");
                if (cond.tier)
                    line += " · T" + std::to_string(cond.tier);
                if (cond.useMin) {
                    char value[48];
                    std::snprintf(value, sizeof(value), "%.7g", static_cast<double>(cond.minimum));
                    if (mod != c.mods.end() && mod->second.values > 1)
                        line += cond.component ? tr(" · second value", " · второе значение")
                                               : tr(" · first value", " · первое значение");
                    line += " ≥ " + std::string(value);
                }
                ImGui::TextWrapped("%s", line.c_str());
            }
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);
}
void Highlighter::display() {
    PluginUi::BeginCard("displayCard");
    PluginUi::Heading(ICON_FA_EYE, tr("Highlight in", "Где подсвечивать"));
    const char* labels[] = {tr("Inventory", "Инвентарь"), tr("Stash", "Тайник"), tr("Vendors", "Торговцы")};
    for (int i = 0; i < 3; ++i) {
        ImGui::PushID(i);
        if (PluginUi::Check(labels[i], "scope", &profile().scopes[i]))
            changed();
        ImGui::PopID();
    }
    PluginUi::EndCard();
    ImGui::Spacing();
    PluginUi::BeginCard("languageCard");
    PluginUi::Heading(ICON_FA_SLIDERS, tr("Menu language", "Язык меню"));
    if (PluginUi::Combo("##language", settings.language,
                        {tr("Follow Fixer", "Как в Fixer"), "English", "Русский"}))
        dirty = true;
    PluginUi::EndCard();
}

}
