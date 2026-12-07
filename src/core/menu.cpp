#include "core/menu.hpp"
#include <algorithm>
#include <cmath>

namespace {
constexpr int kItemW = 520;
constexpr int kFont = 26;
constexpr int kSliderW = 200;
constexpr float kOpenTime = 0.22f;     // s de fondu a l'ouverture d'un menu
constexpr float kSlideSpeed = 18.f;    // vitesse du cadre de selection
constexpr float kHoverGrow = 8.f;      // px de grossissement du bouton selectionne

bool pressedAny(std::initializer_list<int> keys)
{
    for (int k : keys) if (IsKeyPressed(k) || IsKeyPressedRepeat(k)) return true;
    return false;
}

constexpr int kConfirmKeys[] = { KEY_ENTER, KEY_KP_ENTER, KEY_SPACE };
}

void Menu::fit(int height)
{
    itemH = std::min(kDefaultItemH, height / std::max(1, (int)items.size()));
}

bool Menu::confirmPressed()
{
    // Espace tenu ou appuye pour sauter au moment ou le menu s'ouvre (fin de niveau, defaite...) : ne valide
    // pas le premier bouton. Une touche ne compte qu'apres avoir ete vue relachee depuis clear() (le premier
    // update apres l'ouverture ne valide donc jamais), et pas pendant le fondu d'ouverture
    const bool opening = (float)GetTime() - openTime < kOpenTime;
    bool pressed = false;
    for (int i = 0; i < (int)(sizeof(kConfirmKeys) / sizeof(kConfirmKeys[0])); ++i) {
        const unsigned bit = 1u << i;
        if (!IsKeyDown(kConfirmKeys[i])) confirmReady |= bit;
        else if ((confirmReady & bit) && !opening && IsKeyPressed(kConfirmKeys[i])) pressed = true;
    }
    return pressed;
}

void Menu::button(int id, const std::string& label, bool enabled)
{
    MenuItem it;
    it.id = id;
    it.label = label;
    it.enabled = enabled;
    items.push_back(it);
}

void Menu::header(const std::string& label)
{
    MenuItem it;
    it.label = label;
    it.type = MenuItem::Type::Header;
    it.enabled = false;   // jamais selectionne (fleches et souris le sautent)
    items.push_back(it);
}

float Menu::openFade() const
{
    float open = std::clamp(((float)GetTime() - openTime) / kOpenTime, 0.f, 1.f);
    return 1.f - (1.f - open) * (1.f - open);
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
    int before = selected;
    int result = handleInput();
    selectionChanged = !fresh && selected != before && !items.empty();
    fresh = false;
    return result;
}

int Menu::handleInput()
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
    if (confirmPressed()) {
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
    float dt = GetFrameTime();
    // Ouverture : fondu et leger glissement vers le haut
    float open = std::clamp(((float)GetTime() - openTime) / kOpenTime, 0.f, 1.f);
    float ease = 1.f - (1.f - open) * (1.f - open);
    y += (int)((1.f - ease) * 24.f);
    auto fade = [ease](Color c) { c.a = (unsigned char)(c.a * ease); return c; };
    int x = (GetScreenWidth() - kItemW) / 2;
    if (hover.size() != items.size()) hover.assign(items.size(), 0.f);
    // Selection sur un en-tete (ou un bouton grise) a l'ouverture : on la pose sur le premier element
    // selectionnable avant le premier dessin (sinon le cadre glisse depuis l'en-tete, avec un son de survol)
    if (!items.empty() && !items[selected].enabled) moveSelection(1);

    // Cadre de selection qui glisse d'un element a l'autre
    float wantY = (float)(y + selected * itemH);
    if (selY < 0.f) selY = wantY;
    selY += (wantY - selY) * (1.f - std::exp(-kSlideSpeed * dt));
    for (int i = 0; i < (int)items.size(); ++i) {
        hover[i] += ((i == selected ? 1.f : 0.f) - hover[i]) * (1.f - std::exp(-kSlideSpeed * dt));
        Rectangle r = { (float)x, (float)(y + i * itemH), (float)kItemW, (float)(itemH - 6) };
        rects.push_back(r);
        if (items[i].type != MenuItem::Type::Header) DrawRectangleRec(r, fade({ 0, 0, 0, 140 }));
    }
    if (!items.empty()) {
        float grow = kHoverGrow * hover[selected];
        Rectangle s = { (float)x - grow, selY - grow / 3.f, (float)kItemW + 2.f * grow, (float)(itemH - 6) + 2.f * grow / 3.f };
        DrawRectangleRec(s, fade({ 200, 40, 40, 220 }));
        DrawRectangleLinesEx(s, 2, fade(GOLD));
    }

    for (int i = 0; i < (int)items.size(); ++i) {
        const MenuItem& it = items[i];
        Rectangle r = rects[i];
        bool sel = i == selected;
        Color fg = fade(!it.enabled ? Color{ 110, 110, 120, 255 } : sel ? WHITE : Color{ 220, 220, 230, 255 });

        int ty = (int)r.y + ((int)r.height - kFont) / 2;
        if (it.type == MenuItem::Type::Header) {   // titre de section : dore, aligne a gauche, souligne
            int hy = (int)r.y + (int)r.height - 22;
            DrawText(it.label.c_str(), x + 4, hy, 20, fade(GOLD));
            DrawRectangle(x + 4, hy + 21, kItemW - 8, 2, fade({ 255, 203, 0, 120 }));
            continue;
        }
        if (it.type == MenuItem::Type::Button) {
            DrawText(it.label.c_str(), x + (kItemW - MeasureText(it.label.c_str(), kFont)) / 2, ty, kFont, fg);
            continue;
        }
        DrawText(it.label.c_str(), x + 16, ty, kFont - 4, fg);
        if (it.type == MenuItem::Type::Toggle) {
            const char* v = *it.flag ? "OUI" : "NON";
            DrawText(v, x + kItemW - 16 - MeasureText(v, kFont - 4), ty, kFont - 4, fade(*it.flag ? GREEN : GRAY));
        } else {
            int bx = x + kItemW - kSliderW - 90, by = (int)r.y + (int)r.height / 2 - 3;
            float t = (*it.value - it.min) / (it.max - it.min);
            DrawRectangle(bx, by, kSliderW, 6, fade({ 80, 80, 90, 255 }));
            DrawRectangle(bx, by, (int)(kSliderW * t), 6, fade(sel ? GOLD : SKYBLUE));
            DrawCircle(bx + (int)(kSliderW * t), by + 3, 8, fade(sel ? GOLD : RAYWHITE));
            const char* v = TextFormat(it.format, *it.value * it.scale);
            DrawText(v, x + kItemW - 16 - MeasureText(v, kFont - 6), ty + 2, kFont - 6, fg);
        }
    }
    const char* help = backHint ? "Fleches / souris : choisir    Entree : valider    Echap : retour"
                                : "Fleches / souris : choisir    Entree : valider";
    DrawText(help, (GetScreenWidth() - MeasureText(help, 16)) / 2, y + (int)items.size() * itemH + 14, 16, fade(GRAY));
}
