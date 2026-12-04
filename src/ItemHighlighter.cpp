#include "Highlighter.h"
#define ITEM_HIGHLIGHTER_NAME "Item Highlighter"
POEFIXER_PLUGIN_INFO(
    "ItemHighlighter", ITEM_HIGHLIGHTER_NAME, "1.4.0", "Item Highlighter",
    "Highlight matching items in inventory, stash and shops, and track selected unique drops on the ground.")

namespace items {
namespace fs = std::filesystem;
void drawStar(ImDrawList* dl, ImVec2 center, float radius) {
    ImVec2 points[10];
    for (int i = 0; i < 10; ++i) {
        float angle = (i - 2.5f) * 0.62831853f;
        float r = i % 2 ? radius * .46f : radius;
        points[i] = {center.x + r * std::cos(angle), center.y + r * std::sin(angle)};
    }
    dl->AddCircleFilled(center, radius + 1, IM_COL32(23, 20, 16, 215));
    dl->AddConcavePolyFilled(points, 10, IM_COL32(255, 209, 71, 255));
}

const char* Highlighter::GetName() const {
    return ITEM_HIGHLIGHTER_NAME;
}
bool Highlighter::WantsOverlay() const {
    return true;
}
void Highlighter::OnEnable(bool) {
    basePicker = {};
    searchOptions.clear();
    scanner.stop();
    loaded = false;
    dirty = false;
    badConfig = false;
    failedSave = false;
    last = {};
    ruleIndex = 0;
    if (!HostCompatible())
        return;
    ru = ctx()->Lang.UiLanguage() == "ru";
    try {
        catalog = Catalog::load(DirectoryPath() / "catalog.json");
    } catch (const std::exception&) {
        ctx()->Log.Error("Item Highlighter: catalog.json missing or unreadable");
        return;
    }
    settings = Settings::example(ru);
    try {
        if (fs::exists(file())) {
            std::ifstream in(file());
            auto saved = json::parse(in).get<Settings>();
            saved.validate();
            for (auto& profile : saved.profiles)
                for (auto& rule : profile.rules)
                    catalog.migrateVariants(rule);
            settings = std::move(saved);
        }
    } catch (const std::exception&) {
        badConfig = true;
        ctx()->Log.Warn("Item Highlighter: invalid profiles.json; keeping original");
    }
    loaded = true;
    scanner.start(ctx(), catalog, profile());
}
void Highlighter::OnDisable() {
    stopAlertDrag();
    iconTextures.clear();
    iconDevice = nullptr;
    scanner.stop();
    SaveSettings();
    loaded = false;
    last = {};
}
void Highlighter::SaveSettings() {
    if (!loaded || !dirty)
        return;
    try {
        fs::create_directories(file().parent_path());
        if (badConfig) {
            auto backup = file();
            backup +=
                L".backup-" + std::to_wstring(std::chrono::system_clock::now().time_since_epoch().count());
            fs::copy_file(file(), backup);
            badConfig = false;
        }
        auto tmp = file();
        tmp += L".tmp";
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out.exceptions(std::ios::badbit | std::ios::failbit);
        out << json(settings).dump(2);
        out.close();
        if (!MoveFileExW(tmp.c_str(), file().c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error("replace failed");
        failedSave = false;
        dirty = false;
    } catch (const std::exception&) {
        failedSave = true;
    }
}
static void drawGroundBadge(ImDrawList* draw, ImVec2 a, ImVec2 b, const char* name, float fontSize) {
    const float radius = std::clamp(fontSize * .45f, 5.f, 16.f);
    constexpr int layers = 8;
    for (int layer = layers; layer > 0; --layer) {
        const float spread = radius * layer / layers;
        const int alpha = 3 + (layers - layer) * 3;
        draw->AddRectFilled({a.x - spread, a.y - spread}, {b.x + spread, b.y + spread},
                            IM_COL32(255, 157, 67, alpha), spread);
    }
    draw->AddRectFilled(a, b, IM_COL32(83, 43, 26, 255));
    draw->AddRect(a, b, IM_COL32(184, 116, 67, 255), 0.f, std::clamp(fontSize / 20.f, 1.f, 2.f));

    auto* font = ImGui::GetFont();
    const auto extent = font->CalcTextSizeA(fontSize, FLT_MAX, 0, name);
    const ImVec2 pos{std::floor((a.x + b.x - extent.x) * .5f), std::floor((a.y + b.y - extent.y) * .5f)};
    draw->AddText(font, fontSize, pos, IM_COL32(253, 237, 211, 255), name);
}

void Highlighter::setAlertInput(bool active) {
    if (active != alertInput) {
        ctx()->Overlay.SetWantsOverlayInput(active);
        alertInput = active;
    }
}
void Highlighter::stopAlertDrag() {
    if (draggingAlert)
        SaveSettings();
    draggingAlert = false;
    leftWasDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    setAlertInput(false);
}
void Highlighter::drawGroundDrops(ImDrawList* draw, ImVec2 origin, ImVec2 size, const Frame& frame) {
    if (frame.ground.empty()) {
        stopAlertDrag();
        return;
    }
    const float labelEm = ImGui::GetFontSize();
    const float em = labelEm * settings.alertScale / 100.f;
    const float pad = std::ceil(em * .38f), row = em + 2 * pad;
    const ImU32 copper = IM_COL32(206, 132, 76, 255), ivory = IM_COL32(253, 237, 211, 255);
    auto project = [&](DropPosition p, ImVec2& screen) {
        return ctx()->Render.WorldToScreen(p.x, p.y, p.z, screen.x, screen.y) &&
               std::isfinite(screen.x) && std::isfinite(screen.y);
    };
    ImVec2 player;
    bool havePlayer = frame.playerValid && project(frame.playerPosition, player);
    auto* font = ImGui::GetFont();
    float columnWidth = 0;
    for (const auto& drop : frame.ground)
        columnWidth = std::max(columnWidth, font->CalcTextSizeA(em, FLT_MAX, 0, drop.unique->name[ru].c_str()).x + 4 * pad + 2 * em);
    const float pitch = row + pad * .6f;
    const int rows = std::max(1, int((size.y - 2 * labelEm + pitch - row) / pitch));
    const int count = static_cast<int>(frame.ground.size());
    const int columns = (count + rows - 1) / rows;
    const float travelX = std::max(0.f, size.x - 2 * labelEm - columns * (columnWidth + pad) + pad);
    const float travelY = std::max(0.f, size.y - 2 * labelEm - (std::min(count, rows) - 1) * pitch - row);
    float startX = origin.x + labelEm + settings.alertX * travelX;
    float startY = origin.y + labelEm + settings.alertY * travelY;
    bool modifier = (GetAsyncKeyState(settings.dragKey) & 0x8000) != 0;
    RECT client{};
    POINT cursor{};
    HWND game = ctx()->Game.GetGameWindow();
    if (settings.showDropAlerts && modifier && !ctx()->Game.IsMenuVisible() && !PluginUi::IsCapturingHotkey() &&
        game && GetClientRect(game, &client) && client.right > 0 && client.bottom > 0 &&
        GetCursorPos(&cursor) && ScreenToClient(game, &cursor)) {
        const ImVec2 mouse{origin.x + cursor.x * size.x / client.right, origin.y + cursor.y * size.y / client.bottom};
        const bool down = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        bool hovered = false;
        for (int i = 0; i < count && !hovered; ++i) {
            const float x = startX + (i / rows) * (columnWidth + pad), y = startY + (i % rows) * pitch;
            const float width = font->CalcTextSizeA(em, FLT_MAX, 0, frame.ground[i].unique->name[ru].c_str()).x + 4 * pad + 2 * em;
            hovered = mouse.x >= x && mouse.x < x + width && mouse.y >= y && mouse.y < y + row;
        }
        if (down && !leftWasDown && hovered) {
            alertGrab = {mouse.x - startX, mouse.y - startY};
            draggingAlert = true;
        }
        if (draggingAlert && down) {
            if (travelX > 0) settings.alertX = std::clamp((mouse.x - alertGrab.x - origin.x - labelEm) / travelX, 0.f, 1.f);
            if (travelY > 0) settings.alertY = std::clamp((mouse.y - alertGrab.y - origin.y - labelEm) / travelY, 0.f, 1.f);
            startX = origin.x + labelEm + settings.alertX * travelX;
            startY = origin.y + labelEm + settings.alertY * travelY;
            dirty = true;
        } else if (draggingAlert) {
            stopAlertDrag();
        }
        setAlertInput(draggingAlert || (hovered && !down));
        leftWasDown = down;
    } else {
        stopAlertDrag();
    }
    struct Match { float distance; int index; uintptr_t address; bool whole; };
    std::vector<Match> matches;
    std::map<uintptr_t, Box> rects;
    std::vector<std::optional<ImVec2>> points(count);
    for (int i = 0; i < count; ++i) {
        const auto& d = frame.ground[i];
        ImVec2 p;
        if (!d.visible || !project(d.position, p) || p.x < 0 || p.x >= size.x || p.y < 0 || p.y >= size.y)
            continue;
        points[i] = p;
        for (auto address : d.labelWidgets) {
            auto [entry, added] = rects.try_emplace(address);
            auto& b = entry->second;
            if (added && ctx()->Ui.IsVisible(address) && !ctx()->Ui.ComputeScreenRect(address, b.x, b.y, b.w, b.h))
                b = {};
            if (!(b.w > labelEm && b.w < size.x && b.h >= 8 && b.h <= size.y * .12f &&
                  b.x < size.x && b.y < size.y && b.x + b.w > 0 && b.y + b.h > 0))
                continue;
            const float dx = b.x + b.w * .5f - p.x, dy = b.y + b.h * .5f - p.y;
            if (std::abs(dx) <= b.w * .5f + labelEm && dy >= -std::max(8 * labelEm, 3 * b.h) && dy <= 2 * labelEm)
                matches.push_back({std::hypot(dx, dy + b.h), i, address, d.wholeLabelWidgets.contains(address)});
        }
    }
    std::sort(matches.begin(), matches.end(), [](const Match& a, const Match& b) {
        return a.whole != b.whole ? a.whole : a.distance < b.distance;
    });
    std::vector<std::optional<Box>> native(count);
    std::vector<bool> twoLines(count);
    std::set<uintptr_t> used;
    for (const auto& m : matches)
        if (!native[m.index] && used.insert(m.address).second) {
            native[m.index] = rects.at(m.address);
            twoLines[m.index] = m.whole;
        }
    for (int i = 0; i < count; ++i) {
        const auto& drop = frame.ground[i];
        ImVec2 toast{startX + (i / rows) * (columnWidth + pad), startY + (i % rows) * pitch};
        const char* name = drop.unique->name[ru].c_str();
        const auto text = font->CalcTextSizeA(em, FLT_MAX, 0, name);
        const float width = 4 * pad + 2 * em + text.x;
        if (settings.showDropAlerts) {
            draw->AddRectFilled(toast, {toast.x + width, toast.y + row}, IM_COL32(18, 15, 13, 230), pad * .5f);
            if (drop.unique->sprite >= 0)
                drawModIcon("UniqueItems", {toast.x + pad, toast.y + pad * .5f}, em + pad, drop.unique->sprite, draw);
            draw->AddText(font, em, {toast.x + em + pad * 2.5f, toast.y + pad}, copper, name);

            if (havePlayer) {
                const auto& p = frame.playerPosition;
                const float dx = drop.position.x - p.x, dy = drop.position.y - p.y, dz = drop.position.z - p.z;
                const float fraction = std::min(1.f, 24.f / std::max(1.f, std::hypot(dx, dy, dz)));
                ImVec2 toward;
                ImVec2 center{toast.x + width - pad - em * .5f, toast.y + row * .5f};
                if (project({p.x + dx * fraction, p.y + dy * fraction, p.z + dz * fraction}, toward)) {
                    const float vx = toward.x - player.x, vy = toward.y - player.y;
                    const float len = std::hypot(vx, vy);
                    if (len > .1f) {
                        const float x = vx / len, y = vy / len, r = em * .42f;
                        ImVec2 tip{center.x + x * r, center.y + y * r};
                        const float stroke = std::max(1.5f, em * .12f);
                        draw->AddLine({center.x - x * r, center.y - y * r}, tip, ivory, stroke);
                        draw->AddLine(tip, {center.x - y * r * .7f, center.y + x * r * .7f}, ivory, stroke);
                        draw->AddLine(tip, {center.x + y * r * .7f, center.y - x * r * .7f}, ivory, stroke);
                    } else {
                        draw->AddCircleFilled(center, em * .13f, ivory);
                    }
                }
            }
        }
        if (!points[i])
            continue;
        auto box = native[i].value_or(Box{points[i]->x, points[i]->y, 0, 0});
        const float groundFont = native[i] ? std::clamp(box.h * (twoLines[i] ? .49f : .72f), .8f * labelEm, 2.7f * labelEm) : labelEm;
        const auto extent = font->CalcTextSizeA(groundFont, FLT_MAX, 0, name);
        const float w = std::max(box.w, extent.x + groundFont * 1.25f), h = std::max(box.h, extent.y + groundFont * .35f);
        ImVec2 a{origin.x + std::clamp(box.x + (box.w - w) * .5f, 0.f, std::max(0.f, size.x - w)),
                 origin.y + std::clamp(box.y + (box.h - h) * .5f, 0.f, std::max(0.f, size.y - h))};
        ImVec2 b{a.x + w, a.y + h};
        if (native[i])
            draw->AddRectFilled({origin.x + box.x, origin.y + box.y}, {origin.x + box.x + box.w, origin.y + box.y + box.h},
                                IM_COL32(23, 16, 15, 255));
        drawGroundBadge(draw, a, b, name, groundFont);
    }
}
void Highlighter::DrawUI() {
    if (!loaded || !ctx()->ImGuiContext)
        return;
    bind();
    if (!ctx()->Game.IsInGame() || !ctx()->Game.IsForeground() || ctx()->Game.IsHostAutomationActive()) {
        stopAlertDrag();
        return;
    }
    auto size = ImGui::GetIO().DisplaySize;
    auto next = scanner.tick(size.x, size.y, ctx()->Game.GetAreaChangeCounter());
    if (!next) {
        stopAlertDrag();
        return;
    }
    last = std::move(next);
    auto* dl = ctx()->Game.IsMenuVisible() ? ImGui::GetBackgroundDrawList() : ImGui::GetForegroundDrawList();
    auto origin = ImGui::GetMainViewport()->Pos;
    drawGroundDrops(dl, origin, size, *last);
    for (auto& box : last->boxes) {
        auto& b = box.rect;
        int color = box.color;
        ImVec2 a(origin.x + b.x + 1, origin.y + b.y + 1),
            end(origin.x + b.x + b.w - 1, origin.y + b.y + b.h - 1);
        dl->AddRectFilled(a, end, rgba(color, 28));
        dl->AddRect(a, end, rgba(color, 250), 2.f, 2.4f);
        if (box.best) {
            float radius = std::min({ImGui::GetFontSize() * .7f, b.w * .22f, b.h * .22f});
            drawStar(dl, {end.x - radius - 2, a.y + radius + 2}, radius);
        }
    }
}
void Highlighter::DrawSettings() {
    if (!ctx()->ImGuiContext)
        return;
    bind();
    ru = settings.language == 2 || (!settings.language && ctx()->Lang.UiLanguage() == "ru");
    if (!loaded) {
        ImGui::TextWrapped("%s",
                           tr("Place catalog.json beside ItemHighlighter.dll, then re-enable the plugin.",
                              "Поместите catalog.json рядом с ItemHighlighter.dll и включите плагин снова."));
        return;
    }
    if (badConfig)
        ImGui::TextWrapped("%s", tr("Could not read config/profiles.json. The original will be backed up "
                                    "when you save new settings.",
                                    "Не удалось прочитать config/profiles.json. При сохранении новых "
                                    "настроек плагин создаст копию исходного файла."));
    if (failedSave)
        ImGui::TextWrapped("%s", tr("Could not save profiles.json.", "Не удалось сохранить profiles.json."));
    profiles();
    ImGui::Spacing();
    if (ImGui::BeginTabBar("itemHighlighterTabs")) {
        if (ImGui::BeginTabItem(tr("Rules###rules", "Правила###rules"))) {
            bool columns = PluginUi::WideEnoughForTwoColumns() &&
                           ImGui::BeginTable("layout", 2, ImGuiTableFlags_Resizable);
            if (columns) {
                ImGui::TableSetupColumn("left", ImGuiTableColumnFlags_WidthStretch, .7f);
                ImGui::TableSetupColumn("right", ImGuiTableColumnFlags_WidthStretch, 1.8f);
                ImGui::TableNextColumn();
            }
            list();
            if (columns) {
                ImGui::Spacing();
                preview();
                ImGui::TableNextColumn();
            } else
                ImGui::Spacing();
            editor();
            if (!columns) {
                ImGui::Spacing();
                preview();
            }
            if (columns)
                ImGui::EndTable();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(tr("Ground uniques###ground", "Уники на земле###ground"))) {
            groundItems();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(tr("Display###display", "Отображение###display"))) {
            display();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
}
}
extern "C" PLUGIN_API PluginSDK::Plugin* CreatePlugin() {
    return new items::Highlighter();
}
extern "C" PLUGIN_API void DestroyPlugin(PluginSDK::Plugin* p) {
    delete p;
}
