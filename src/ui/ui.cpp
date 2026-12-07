#include "ui/ui.hpp"
#include "raylib.h"

// Stub Tache 3
bool loadAssets() { return true; }
void unloadAssets() {}

void drawHUD(const World& w)
{
    DrawText(TextFormat("Temps : %.0f", w.timeLeft), 10, 10, 20, RAYWHITE);
    DrawText(TextFormat("Stabilite : %.0f%%", w.stability * 100.f), 10, 34, 20, RAYWHITE);
}

void playSfx(int) {}
