#pragma once
#include "raylib.h"
#include <string>
#include <vector>

// Menu vertical generique, clavier (fleches / ZQSD, Entree, Echap) et souris.
// Un element est un bouton, un curseur (float), une case a cocher (bool) ou un en-tete de section
// (non selectionnable, dore, aligne a gauche).
struct MenuItem {
    enum class Type { Button, Slider, Toggle, Header };
    int id = 0;                 // renvoye par update() quand un bouton est active
    std::string label;
    Type type = Type::Button;
    bool enabled = true;
    float* value = nullptr;     // Slider
    float min = 0.f, max = 1.f, step = 0.1f;
    const char* format = "%.0f %%";   // Slider : affichage de value * scale
    float scale = 100.f;
    bool* flag = nullptr;       // Toggle
};

class Menu {
public:
    static constexpr int kBack = -2;   // Echap / Retour arriere
    static constexpr int kNone = -1;

    static constexpr int kDefaultItemH = 44, kCompactItemH = 36, kTightItemH = 34;   // px par element
    void clear()
    {
        items.clear(); selected = 0; openTime = (float)GetTime(); selY = -1.f; hover.clear(); itemH = kDefaultItemH;
        fresh = true;
        confirmReady = 0;   // Entree / Espace : a relacher avant de valider (voir confirmPressed)
    }
    // Elements plus serres (longues listes, ex. choix du niveau)
    void compact(int h = kCompactItemH) { itemH = h; }
    // Lignes resserrees si besoin (jamais plus que kDefaultItemH) : tous les elements tiennent en height px
    void fit(int height);
    void button(int id, const std::string& label, bool enabled = true);
    void header(const std::string& label);   // titre de section, saute par la selection
    // Zone d'un element au dernier draw (pour dessiner a cote : etoiles, cadenas...), vide avant le premier draw
    Rectangle itemRect(int i) const { return i >= 0 && i < (int)rects.size() ? rects[i] : Rectangle{ 0, 0, 0, 0 }; }
    // Opacite du fondu d'ouverture (0 a 1), pour ce qu'on dessine a cote du menu
    float openFade() const;
    void slider(const std::string& label, float* value, float min, float max, float step,
                const char* format = "%.0f %%", float scale = 100.f);
    void toggle(const std::string& label, bool* flag);

    // Gere les entrees. Renvoie l'id du bouton active, kBack, ou kNone.
    // changed() est vrai si un curseur ou une case a change pendant cet appel.
    int update();
    bool changed() const { return valueChanged; }
    // Vrai si la selection a change pendant cet appel (survol souris ou fleches), pas a l'ouverture
    bool hovered() const { return selectionChanged; }
    // Dessine le menu centre horizontalement, premier element a la hauteur y.
    void draw(int y);
    // Aide du bas : "Echap : retour" seulement si Echap fait quelque chose sur cet ecran
    void showBackHint(bool on) { backHint = on; }

private:
    int handleInput();              // entrees clavier / souris, appele par update()
    bool confirmPressed();          // Entree ou Espace vient d'etre appuye (et relache depuis l'ouverture)
    void adjust(MenuItem& it, int dir);
    void moveSelection(int dir);

    std::vector<MenuItem> items;
    std::vector<Rectangle> rects;   // zones cliquables (calculees au dernier draw)
    int itemH = kDefaultItemH;
    int selected = 0;
    bool valueChanged = false;
    bool selectionChanged = false;
    bool fresh = true;              // premier update apres clear() : pas de son de survol
    bool dragging = false;
    bool backHint = true;
    unsigned confirmReady = 0;      // un bit par touche de validation, vue relachee depuis clear()
    // Animation : fondu a l'ouverture, cadre de selection qui glisse, bouton survole qui grossit
    float openTime = 0.f;
    float selY = -1.f;
    std::vector<float> hover;
};
