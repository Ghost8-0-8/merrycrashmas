#include "raylib.h"
#include "core/game.hpp"
#include "ui/ui.hpp"
#include "player/player.hpp"
#include "level/level.hpp"

int main()
{
    // Les assets sont lus en relatif (assets/...). Si on ne lance pas depuis
    // la racine du repo (double-clic sur l'exe), on se place a cote de l'exe.
    if (!DirectoryExists("assets"))
        ChangeDirectory(GetApplicationDirectory());

    SetConfigFlags(FLAG_VSYNC_HINT | FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT);
    InitWindow(1280, 720, "Merry Crash Mass");
    InitAudioDevice();
    SetTargetFPS(60);
    loadAssets();
    loadPlayer();
    loadLevel();

    {
        Game game;   // detruit avant la fermeture de la fenetre (stoppe les glitchs)
        while (!WindowShouldClose()) {
            game.update(GetFrameTime());
            game.draw();
        }
    }

    unloadLevel();
    unloadPlayer();
    unloadAssets();
    CloseAudioDevice();
    CloseWindow();
    return 0;
}
