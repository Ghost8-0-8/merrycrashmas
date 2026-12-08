#include "raylib.h"
#include "core/game.hpp"
#include "ui/ui.hpp"
#include "player/player.hpp"
#include "level/level.hpp"
#include "core/settings.hpp"
#include "glitches/screen_glitch.hpp"
#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>
#if defined(__linux__)
#define GLFW_INCLUDE_NONE
#include "GLFW/glfw3.h"   // GLFW de raylib : sonde de l'affichage avant InitWindow
#endif

namespace {
// Mode capture (outil de dev) : MCM_CAPTURE="level=9 t=1,3 out=C:/tmp/shot bugs=1,4 pos=x,y,z yaw=1.57
// pitch=0.4 move=1,0 banner=0 menu=pause jury=1 flashes=0 done=1 intro=1 crashes=N hint=1 delivered=1 light=0 from=N go=next". Lance le niveau, avance a pas fixe de 1/60 s, ecrit une
// image PNG par instant t (out_1.png, out_2.png...), puis quitte. Son coupe, sauvegarde intacte,
// fenetre sans focus (aucune touche ni souris du joueur n'y arrive). delivered=1 : cheminees deja livrees.
// light=0 : reglage "Eclairage" coupe. from=N : niveau N joue d'abord (lutin retourne), puis passage au niveau demande.
// ghostout=C:/tmp/g.dat : a la fin, ecrit la trajectoire de la partie (fichier fantome) ; copiee en
// ghost<N>.dat dans le dossier du jeu, une autre capture du niveau N la rejoue (fantome du record).
// ghost=0 : reglage "Fantome du record" coupe.
// go= : transition lancee a t = 0 comme par le joueur, bouton du menu ouvert (next, replay, restart, main,
// continue, new, ou numero de niveau de Choisir un niveau) ou hold (R maintenu en jeu).
struct Capture {
    bool on = false;
    Game::CaptureSetup setup;
    std::vector<float> times;
    std::string out = "capture";
    std::string menu;
    std::string go;        // transition lancee au debut (CaptureSetup::go)
    bool flashes = true;   // flashes=0 : reglage "Flashs et clignotements" coupe
    bool lighting = true;  // light=0 : reglage "Eclairage" coupe
    std::string ghostOut;  // ghostout= : fichier fantome de la partie capturee
    bool ghost = true;     // ghost=0 : reglage "Fantome du record" coupe
};

std::vector<float> floats(const std::string& s)
{
    std::vector<float> v;
    std::stringstream ss(s);
    std::string item;
    while (std::getline(ss, item, ',')) v.push_back(std::strtof(item.c_str(), nullptr));
    return v;
}

Capture readCapture()
{
    Capture c;
    const char* env = std::getenv("MCM_CAPTURE");
    if (!env || !*env) return c;
    c.on = true;
    std::stringstream ss(env);
    std::string tok;
    while (ss >> tok) {
        size_t eq = tok.find('=');
        if (eq == std::string::npos) continue;
        std::string k = tok.substr(0, eq), v = tok.substr(eq + 1);
        std::vector<float> f = floats(v);
        if (k == "level") c.setup.level = std::atoi(v.c_str());
        else if (k == "t") c.times = f;
        else if (k == "out") c.out = v;
        else if (k == "bugs") for (float x : f) c.setup.bugs.push_back((int)x);
        else if (k == "pos" && f.size() == 3) { c.setup.hasPos = true; c.setup.pos = { f[0], f[1], f[2] }; }
        else if (k == "yaw" && !f.empty()) c.setup.yaw = f[0];
        else if (k == "pitch" && !f.empty()) c.setup.pitch = f[0];
        else if (k == "move" && f.size() == 2) { c.setup.fwd = f[0]; c.setup.side = f[1]; }
        else if (k == "banner") c.setup.banner = v != "0";
        else if (k == "jury") c.setup.jury = v != "0";
        else if (k == "done") c.setup.complete = v != "0";
        else if (k == "intro") c.setup.intro = v != "0";
        else if (k == "menu") c.menu = v;
        else if (k == "flashes") c.flashes = v != "0";
        else if (k == "crashes") c.setup.crashes = std::atoi(v.c_str());
        else if (k == "hint") c.setup.hint = v != "0";
        else if (k == "delivered") c.setup.delivered = v != "0";
        else if (k == "light") c.lighting = v != "0";
        else if (k == "from") c.setup.from = std::atoi(v.c_str());
        else if (k == "ghostout") c.ghostOut = v;
        else if (k == "ghost") c.ghost = v != "0";
        else if (k == "go") c.go = v;
    }
    if (c.times.empty()) c.times.push_back(1.f);
    if (c.out.size() > 4 && c.out.substr(c.out.size() - 4) == ".png") c.out.resize(c.out.size() - 4);
    return c;
}
}   // namespace

int main()
{
    // Les assets sont lus en relatif (assets/...). Si on ne lance pas depuis
    // la racine du repo (double-clic sur l'exe), on se place a cote de l'exe.
    if (!DirectoryExists("assets"))
        ChangeDirectory(GetApplicationDirectory());

    Capture cap = readCapture();
    unsigned flags = FLAG_VSYNC_HINT | FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT;
    if (cap.on) flags |= FLAG_WINDOW_UNFOCUSED | FLAG_WINDOW_HIDDEN;   // capture : fenetre cachee, rien ne s'affiche
    SetConfigFlags(flags);
#if defined(__linux__)
    // Sans session graphique (console, SSH), raylib 5.5 continue apres l'echec de GLFW et plante dans
    // InitWindow : on quitte avant avec un message clair. Le GLFW de raylib est en X11 seul par defaut
    // (DISPLAY obligatoire, XWayland sous Wayland) ; WAYLAND_DISPLAY suffit si build -DGLFW_BUILD_WAYLAND=ON
    const char* x11 = std::getenv("DISPLAY");
    bool display = x11 && *x11;
#if defined(MCM_GLFW_WAYLAND)
    const char* wayland = std::getenv("WAYLAND_DISPLAY");
    display = display || (wayland && *wayland);
#endif
    if (!display) {
        TraceLog(LOG_ERROR, "Aucun affichage (DISPLAY vide) : lancer le jeu depuis une session graphique");
        return 1;
    }
    // DISPLAY renseigne mais injoignable (tunnel ssh -X ferme) ou pilote sans OpenGL 3.3 : meme plantage.
    // Sonde avec une fenetre invisible et le contexte d'InitWindow ; si tout va bien GLFW reste
    // initialise et InitWindow le reprend tel quel (son glfwInit ne refait rien)
    const char* why = nullptr;
    if (!glfwInit()) {
        glfwGetError(&why);
        TraceLog(LOG_ERROR, "Affichage injoignable (%s) : lancer le jeu depuis une session graphique", why ? why : "GLFW");
        return 1;
    }
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* probe = glfwCreateWindow(64, 64, "", nullptr, nullptr);
    if (!probe) {
        glfwGetError(&why);
        TraceLog(LOG_ERROR, "OpenGL 3.3 indisponible (%s) : pilote graphique trop ancien ou sans acceleration",
                 why ? why : "GLFW");
        glfwTerminate();
        return 1;
    }
    glfwDestroyWindow(probe);
    glfwDefaultWindowHints();
    glfwGetError(nullptr);   // pas d'erreur residuelle : InitWindow la prendrait pour un echec du contexte
#endif
    InitWindow(1280, 720, "Merry Crash Mass");
    InitAudioDevice();
    SetTargetFPS(60);
    SetExitKey(KEY_NULL);   // Echap ouvre le menu pause au lieu de quitter
    loadSettings();
    if (cap.on) {   // capture : ni son, ni plein ecran, ni ecriture de settings.cfg
        setSettingsReadOnly(true);
        settings().fullscreen = false;
        settings().masterVolume = 0.f;
        if (!cap.flashes) settings().screenFlashes = false;
        if (!cap.lighting) settings().lighting = false;
        if (!cap.ghost) settings().showGhost = false;
    }
    applySettings();
    // Sans peripherique audio (ni PulseAudio / PipeWire, ni ALSA), raylib charge les musiques sans tampon
    // et SeekMusicStream plante : on ne charge alors aucun son, le jeu tourne muet
    if (IsAudioDeviceReady()) loadAssets();
    else TraceLog(LOG_WARNING, "AUDIO: aucun peripherique audio, jeu sans son");
    loadPlayer();
    loadLevel();
    loadScreenGlitch();

    {
        Game game;   // detruit avant la fermeture de la fenetre (stoppe les glitchs)
        if (cap.on) {
            if (!cap.menu.empty()) cap.setup.menu = cap.menu.c_str();
            if (!cap.go.empty()) cap.setup.go = cap.go.c_str();
            game.captureStart(cap.setup);
            const float dt = 1.f / 60.f;
            float t = 0.f;
            size_t next = 0;
            while (!WindowShouldClose() && next < cap.times.size()) {
                game.update(dt);
                t += dt;
                if (t + 1e-4f >= cap.times[next]) {
                    std::string path = cap.times.size() == 1 ? cap.out + ".png"
                                                             : cap.out + "_" + std::to_string(next + 1) + ".png";
                    game.screenshot(path);
                    ++next;
                }
                game.draw();
            }
            if (!cap.ghostOut.empty()) game.saveGhostRun(cap.ghostOut);
        }
        while (!cap.on && !WindowShouldClose() && !game.shouldQuit()) {
            game.update(GetFrameTime());
            game.draw();
        }
    }

    unloadScreenGlitch();
    unloadLevel();
    unloadPlayer();
    saveSettings();
    unloadAssets();
    CloseAudioDevice();
    CloseWindow();
    return 0;
}
