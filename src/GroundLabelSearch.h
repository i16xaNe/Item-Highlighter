#pragma once
#include "Inventory.h"
#include "Utf8.h"
#include <chrono>
#include <deque>
#include <unordered_set>

namespace items {
class GroundLabelSearch {
    using Clock = std::chrono::steady_clock;
    std::deque<uintptr_t> pending;
    std::unordered_set<uintptr_t> visited;
    std::map<std::string, std::vector<uintptr_t>> found;
    Clock::time_point nextPass{};

    static bool hasName(const std::string& text, const std::string& name) {
        if (name.empty() || text.size() < name.size() || text.size() > name.size() + 160)
            return false;
        if (auto split = text.find_first_of("\r\n"); split != text.npos) {
            const auto last = text.find_last_not_of("\r\n");
            if (last == text.npos)
                return false;
            if (last + 1 < text.size())
                return hasName(text.substr(0, last + 1), name);
            auto next = text.find_first_not_of("\r\n", split);
            if (next == text.npos || text.find_first_of("\r\n", next) != text.npos)
                return false;
            return hasName(text.substr(0, split), name) || hasName(text.substr(next), name);
        }
        if (text == name)
            return true;
        auto label = wide(text), base = wide(name);
        if (label.empty() || base.empty())
            return false;
        int pos = FindStringOrdinal(FIND_FROMSTART, label.data(), static_cast<int>(label.size()),
                                    base.data(), static_cast<int>(base.size()), TRUE);
        if (pos < 0)
            return false;
        auto word = [](wchar_t c) {
            WORD kind = 0;
            GetStringTypeW(CT_CTYPE1, &c, 1, &kind);
            return kind & (C1_ALPHA | C1_DIGIT);
        };
        auto end = pos + base.size();
        return (!pos || !word(label[pos - 1])) && (end == label.size() || !word(label[end]));
    }

  public:
    using Matches = std::map<std::string, std::vector<uintptr_t>>;
    static std::set<uintptr_t> wholeLabels(const PluginSDK::UiService& ui, const std::set<uintptr_t>& titles,
                                           const std::set<uintptr_t>& bases) {
        std::set<uintptr_t> labels;
        auto rect = [&](uintptr_t node) {
            Box b{};
            if (!node || !ui.ComputeScreenRect(node, b.x, b.y, b.w, b.h))
                return Box{};
            return b;
        };
        auto parents = [&](uintptr_t node) {
            auto p = ui.Read(node).ParentAddress;
            return std::array<uintptr_t, 2>{p, p ? ui.Read(p).ParentAddress : 0};
        };
        for (auto title : titles) {
            if (bases.contains(title)) {
                labels.insert(title);
                continue;
            }
            auto top = rect(title);
            if (top.h <= 0 || top.w <= 0)
                continue;
            auto ancestors = parents(title);
            for (auto base : bases) {
                auto bottom = rect(base);
                if (bottom.h <= 0 || bottom.w <= 0 || bottom.y <= top.y ||
                    bottom.y > top.y + top.h * 1.8f || top.x >= bottom.x + bottom.w || bottom.x >= top.x + top.w)
                    continue;
                auto others = parents(base);
                for (auto p : ancestors) {
                    if (!p || (p != others[0] && p != others[1]))
                        continue;
                    auto box = rect(p);
                    if (box.h <= (top.h + bottom.h) * 1.5f && box.w <= std::max(top.w, bottom.w) + top.h * 3 &&
                        box.x <= std::min(top.x, bottom.x) + 1 && box.x + box.w >= std::max(top.x + top.w, bottom.x + bottom.w) - 1 &&
                        box.y <= top.y + 1 && box.y + box.h >= bottom.y + bottom.h - 1) {
                        labels.insert(p);
                        break;
                    }
                }
            }
        }
        return labels;
    }
    void append(const PluginSDK::UiService& ui, const std::set<std::string>& names, Matches& exact) {
        if (names.empty())
            return;
        auto relevant = [&](uintptr_t address, const std::string& name) {
            return ui.IsVisible(address) && (hasName(ui.GetStringId(address), name) || hasName(ui.GetText(address), name));
        };
        std::erase_if(found, [&](const auto& pair) { return !names.contains(pair.first); });
        for (auto& [name, list] : found)
            std::erase_if(list, [&](uintptr_t a) { return !relevant(a, name); });
        auto enqueue = [&](uintptr_t address) {
            if (address && visited.size() < 6000 && visited.insert(address).second)
                pending.push_back(address);
        };
        const auto now = Clock::now();
        if (pending.empty() && now >= nextPass) {
            visited.clear();
            for (const auto& [name, nodes] : exact)
                for (auto a : nodes) {
                    auto parent = ui.Read(a).ParentAddress;
                    enqueue(ui.Read(parent).ParentAddress);
                    enqueue(parent);
                }
            enqueue(ui.GetGameUiRoot());
            enqueue(ui.GetUiRoot());
            nextPass = now + std::chrono::seconds(2);
        }
        for (int n = 0; !pending.empty() && n < 512 && Clock::now() - now < std::chrono::milliseconds(6); ++n) {
            auto a = pending.front();
            pending.pop_front();
            const auto node = ui.Read(a);
            if (!node.Valid || !node.IsVisible)
                continue;
            auto remember = [&](const std::string& value) {
                if (value.empty())
                    return;
                for (const auto& name : names)
                    if (hasName(value, name)) {
                        auto& list = found[name];
                        if (list.size() < 32 && std::find(list.begin(), list.end(), a) == list.end())
                            list.push_back(a);
                    }
            };
            if (node.StringIdAddress)
                remember(ui.GetStringId(a));
            if (node.ChildCount <= 4)
                remember(ui.GetText(a));
            if (node.ChildCount > 0)
                for (auto child : ui.GetChildren(a))
                    enqueue(child);
        }
        for (const auto& [name, list] : found) {
            auto& nodes = exact[name];
            nodes.insert(nodes.end(), list.begin(), list.end());
        }
    }
};
}
