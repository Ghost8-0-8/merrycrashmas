#include "core/menu.hpp"
#include <algorithm>
#include <cmath>

namespace {
constexpr int kItemH = 44;
constexpr int kItemW = 520;
constexpr int kFont = 26;
constexpr int kSliderW = 200;

bool pressedAny(std::initializer_list<int> keys)
{
    for (int k : keys) if (IsKeyPressed(k) || IsKeyPressedRepeat(k)) return true;
    return false;
}
}

void Menu::button(int id, const std::string& label, bool enabled)
{
    MenuItem it;
    it.id = id;
    it.label = label;
    it.enabled = enabled;
    items.push_back(it);
}

void Menu::slider(const std::string& label, float* value, float min, float max, float step, const char* format, float scale)
{
    MenuItem it;
    it.label = label;
    it.type = MenuItem::Type::Slider;
    it.value = value;
    it.min = min; it.max = max; it.step = step;
    it.format = format; it.scale = scale;
    items.push_back(it);
}

void Menu::toggle(const std::string& label, bool* flag)
{
    MenuItem it;
    it.label = label;
    it.type = MenuItem::Type::Toggle;
    it.flag = flag;
    items.push_back(it);
}

void Menu::moveSelection(int dir)
{
    if (items.empty()) return;
    int n = (int)items.size();
    for (int i = 0; i < n; ++i) {
        selected = (selected + dir + n) % n;
        if (items[selected].enabled) return;
    }
}

void Menu::adjust(MenuItem& it, int dir)
{
    if (it.type == MenuItem::Type::Slider) {
        float v = std::clamp(*it.value + dir * it.step, it.min, it.max);
        if (v != *it.value) { *it.value = v; valueChanged = true; }
    } else if (it.type == MenuItem::Type::Toggle) {
        *it.flag = !*it.flag;
        valueChanged = true;
    }
}

int Menu::update()
{
    valueChanged = false;
    if (items.empty()) return kNone;
    if (!items[selected].enabled) moveSelection(1);

    // Clavier
    if (pressedAny({ KEY_DOWN, KEY_S })) moveSelection(1);
    if (pressedAny({ KEY_UP, KEY_W })) moveSelection(-1);
    MenuItem& cur = items[selected];
    if (cur.type != MenuItem::Type::Button) {
        if (pressedAny({ KEY_RIGHT, KEY_D })) adjust(cur, 1);
        if (pressedAny({ KEY_LEFT, KEY_A })) adjust(cur, -1);
    }
    if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER) || IsKeyPressed(KEY_SPACE)) {
        if (cur.type == MenuItem::Type::Button) return cur.enabled ? cur.id : kNone;
        if (cur.type == MenuItem::Type::Toggle) adjust(cur, 1);
    }
    if (IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_BACKSPACE)) return kBack;

    // Souris : survol = selection, clic = activation, glisser = curseur
    if (rects.size() != items.size()) return kNone;   // pas encore dessine
    Vector2 m = GetMousePosition();
    bool moved = GetMouseDelta().x != 0 || GetMouseDelta().y != 0;
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) dragging = false;
    for (int i = 0; i < (int)items.size(); ++i) {
        if (!items[i].enabled || !CheckCollisionPointRec(m, rects[i])) continue;
        if (moved && !dragging) selected = i;
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            selected = i;
            if (items[i].type == MenuItem::Type::Button) return items[i].id;
            if (items[i].type == MenuItem::Type::Toggle) adjust(items[i], 1);
            if (items[i].type == MenuItem::Type::Slider) dragging = true;
        }
    }
    MenuItem& sel = items[selected];
    if (dragging && sel.type == MenuItem::Type::Slider) {
        const Rectangle& r = rects[selected];
        float x0 = r.x + r.width - kSliderW - 90;
        float t = std::clamp((m.x - x0) / kSliderW, 0.f, 1.f);
        float v = sel.min + t * (sel.max - sel.min);
        v = sel.min + std::round((v - sel.min) / sel.step) * sel.step;
        v = std::clamp(v, sel.min, sel.max);
        if (v != *sel.value) { *sel.value = v; valueChanged = true; }
    }
    return kNone;
}

void Menu::draw(int y)
{
    rects.clear();
    int x = (GetScreenWidth() - kItemW) / 2;
    for (int i = 0; i < (int)items.size(); ++i) {
        const MenuItem& it = items[i];
        Rectangle r = { (float)x, (float)(y + i * kItemH), (float)kItemW, (float)(kItemH - 6) };
        rects.push_back(r);
        bool sel = i == selected;
        Color bg = sel ? Color{ 200, 40, 40, 220 } : Color{ 0, 0, 0, 140 };
        Color fg = !it.enabled ? Color{ 110, 110, 120, 255 } : sel ? WHITE : Color{ 220, 220, 230, 255 };
        DrawRectangleRec(r, bg);
        if (sel) DrawRectangleLinesEx(r, 2, GOLD);

        int ty = (int)r.y + ((int)r.height - kFont) / 2;
        if (it.type == MenuItem::Type::Button) {
            DrawText(it.label.c_str(), x + (kItemW - MeasureText(it.label.c_str(), kFont)) / 2, ty, kFont, fg);
            continue;
        }
        DrawText(it.label.c_str(), x + 16, ty, kFont - 4, fg);
        if (it.type == MenuItem::Type::Toggle) {
            const char* v = *it.flag ? "OUI" : "NON";
            DrawText(v, x + kItemW - 16 - MeasureText(v, kFont - 4), ty, kFont - 4, *it.flag ? GREEN : GRAY);
        } else {
            int bx = x + kItemW - kSliderW - 90, by = (int)r.y + (int)r.height / 2 - 3;
            float t = (*it.value - it.min) / (it.max - it.min);
            DrawRectangle(bx, by, kSliderW, 6, { 80, 80, 90, 255 });
            DrawRectangle(bx, by, (int)(kSliderW * t), 6, sel ? GOLD : SKYBLUE);
            DrawCircle(bx + (int)(kSliderW * t), by + 3, 8, sel ? GOLD : RAYWHITE);
            const char* v = TextFormat(it.format, *it.value * it.scale);
            DrawText(v, x + kItemW - 16 - MeasureText(v, kFont - 6), ty + 2, kFont - 6, fg);
        }
    }
    DrawText("Fleches / souris : choisir    Entree : valider    Echap : retour",
             (GetScreenWidth() - MeasureText("Fleches / souris : choisir    Entree : valider    Echap : retour", 16)) / 2,
             y + (int)items.size() * kItemH + 14, 16, GRAY);
}
