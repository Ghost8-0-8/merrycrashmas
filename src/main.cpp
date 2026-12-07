#include "raylib.h"
#include "core/contract.hpp"
#include "glitches/registry.hpp"
#include "ui/ui.hpp"
#include "boss/boss.hpp"

int main()
{
    // Les assets sont lus en relatif (assets/...). Si on ne lance pas depuis
    // la racine du repo (double-clic sur l'exe), on se place a cote de l'exe.
    if (!DirectoryExists("assets"))
        ChangeDirectory(GetApplicationDirectory());

    SetConfigFlags(FLAG_VSYNC_HINT | FLAG_WINDOW_RESIZABLE);
    InitWindow(1280, 720, "Merry Crash Mass");
    InitAudioDevice();
    SetTargetFPS(60);
    loadAssets();

    World world;
    auto glitches = makeGlitches();

    while (!WindowShouldClose()) {
        float dt = GetFrameTime();
        world.timeLeft -= dt;
        if (world.timeLeft < 0.f) world.timeLeft = 0.f;

        BeginDrawing();
        ClearBackground({ 20, 24, 40, 255 });
        DrawText("Merry Crash Mass", 440, 330, 48, RAYWHITE);
        drawHUD(world);
        EndDrawing();
    }

    unloadAssets();
    CloseAudioDevice();
    CloseWindow();
    return 0;
}
