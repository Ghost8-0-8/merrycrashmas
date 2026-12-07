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
    world.player.pos = { 0.f, 0.5f, 0.f };
    world.player.size = { 0.6f, 1.f, 0.6f };
    auto glitches = makeGlitches();

    Camera3D camera{};
    camera.position = { 6.f, 6.f, 8.f };
    camera.target = { 0.f, 0.5f, 0.f };
    camera.up = { 0.f, 1.f, 0.f };
    camera.fovy = 50.f;
    camera.projection = CAMERA_PERSPECTIVE;

    while (!WindowShouldClose()) {
        float dt = GetFrameTime();
        world.timeLeft -= dt;
        if (world.timeLeft < 0.f) world.timeLeft = 0.f;

        BeginDrawing();
        ClearBackground({ 20, 24, 40, 255 });

        BeginMode3D(camera);
        DrawGrid(20, 1.f);
        const Entity& p = world.player;
        DrawCube({ p.pos.x, p.pos.y, p.pos.z }, p.size.x, p.size.y, p.size.z, RED);
        for (auto& g : glitches) g->draw(world);
        bossDraw(world);
        EndMode3D();

        DrawText("Merry Crash Mass", 10, GetScreenHeight() - 40, 30, RAYWHITE);
        drawHUD(world);
        EndDrawing();
    }

    unloadAssets();
    CloseAudioDevice();
    CloseWindow();
    return 0;
}
