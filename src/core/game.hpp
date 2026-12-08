#pragma once
#include "core/contract.hpp"
#include "core/ghost.hpp"
#include "core/menu.hpp"
#include "core/settings.hpp"
#include "core/transition.hpp"
#include "player/player.hpp"
#include "raylib.h"
#include <deque>
#include <string>

enum class GameState {
    MainMenu, LevelSelect, Settings, Controls, Credits,   // menus (scene du niveau en fond)
    Playing, Paused, LevelComplete, Boss, Victory, Defeat,
};

class Game {
public:
    Game();
    ~Game();
    void update(float dt);
    void draw();
    bool shouldQuit() const { return quitRequested; }

    // Mode capture (outil de dev, variable MCM_CAPTURE, voir main.cpp) : niveau lance sans souris,
    // bugs actives, lutin et camera places ; screenshot() ecrit la prochaine image dessinee (PNG).
    struct CaptureSetup {
        int level = -1;              // < 0 : menu
        const char* menu = nullptr;  // main, levels, pause, complete, credits, controls, settings
        std::vector<int> bugs;       // touches 1 a 8 appuyees au debut
        bool hasPos = false;
        Vec3 pos;
        float yaw = -1000.f, pitch = -1000.f;   // radians, -1000 = valeur du jeu
        float fwd = 0.f, side = 0.f;            // commande de deplacement constante
        bool banner = true;
        bool jury = false;                      // mode jury (F9) deja actif
        bool complete = false;       // cheminees livrees (comme F5) : crash anime de fin de niveau
        bool intro = false;          // plan d'ensemble du debut de niveau (coupe en capture sinon)
        int crashes = 0;                        // plantages deja comptes (etoiles)
        bool hint = false;                      // indice affiche dans la pause
        bool delivered = false;                 // cheminees deja livrees (finale : phase 2)
        int from = -1;                          // niveau joue juste avant (lutin retourne) : passage de niveau
        // Transition lancee au debut, comme par le joueur : bouton de menu (next, replay, restart, main,
        // continue, new, ou numero de niveau de Choisir un niveau) ou hold (R maintenu)
        const char* go = nullptr;
    };
    void captureStart(const CaptureSetup& c);
    void screenshot(const std::string& path) { shotPath = path; }
    // ghostout= : ecrit la trajectoire de la partie en cours (fichier fantome) pour la rejouer ensuite
    void saveGhostRun(const std::string& path) const;

private:
    // Progression
    void startLevel(int index);
    void play(int index);          // demarre un niveau et passe en jeu
    void resume();
    void stopAllGlitches();
    void nextLevel();              // niveau suivant, avec le gros glitch de transition
    void goToNextLevel();          // change vraiment de niveau (au pic du glitch)
    // Changements d'ecran glitches (core/transition.hpp) : l'action attend le pic du glitch, ou le noir
    // d'un fondu si les flashs sont coupes. Level : lancer le niveau index depuis un menu ; Replay : Rejouer ;
    // Restart : R maintenu, Recommencer, Reessayer (tres court, sans plan d'ensemble)
    enum class Go { Level, Replay, Restart, NextLevel, MainMenu };
    void transitionTo(Go action, int index = 0);   // ignore si une action attend deja (double clic)
    void runTransition();                          // execute l'action en attente
    void captureTransition(const std::string& go); // mode capture : CaptureSetup::go
    void toggleGlitch(size_t glitchIndex);
    // Bandeau court (chute, bug refuse) ; alarm : flash rouge de plantage (faux pour un simple avertissement)
    void showBanner(const char* title, const char* text, bool alarm = true);
    void updateHeat(float dt);     // surchauffe du serveur : le cout des bugs cumules
    void crash(const char* title, const char* text);   // chute, piege, surchauffe : retour au depart, compte
    void completeLevel();          // niveau fini : confettis, etoiles, crash anime puis ecran bleu de fin
    void finishRun();              // niveau fini : etoiles, record, sauvegarde (ni en mode jury, ni apres F5)
    bool bossUnlocked() const;
    bool levelDone(int index) const;        // termine au moins une fois (record)
    bool isUnlocked(int index) const;       // jouable dans Choisir un niveau (finale apres le 8, histoire apres la finale)
    int continueLevel() const;              // niveau du bouton Continuer          // finale terminee (ou mode jury) : boss dans Choisir un niveau
    int bestStars(int index) const;     // record d'etoiles (sauvegarde ou session en cours)
    float bestTime(int index) const;    // meilleur temps (s), 0 si jamais termine
    void drawRunHud();             // en jeu : chrono, objectif et etoiles encore possibles, R maintenu
    // Fantome du record (core/ghost.hpp) : enregistre a chaque pas, rejoue au meme chrono, temps dans le HUD
    void recordGhost();
    void drawRecordGhost();        // dans BeginMode3D, apres le lutin
    void drawGhostHud(int x, int y);
    void bonusFx();                // fichier corrompu ramasse (level/bonus.hpp) : message, son, particules

    // Retours visuels : secousse de camera, flash, parasites a l'ecran (reglages en haut de game.cpp)
    // shakeMeters : amplitude de secousse voulue (m), glitch : parasites 0 a 1, flash : couleur et opacite
    void feedback(float shakeMeters, float glitch, Color flash, float flashAlpha);
    void updateFx(float dt);
    float glitchAmount() const;    // intensite des parasites cette frame (evenements + surchauffe)
    void drawScene(const Camera3D& cam);
    void drawGlitchedScene(float amount);
    bool isActive(const Glitch* g) const;
    int bugsAvailable() const;
    void updatePlaying(float dt);
    void stepPlaying(float h);      // un pas de physique fixe
    void savePrevPositions();
    Vec3 interpolated(Vec3 prev, Vec3 cur) const;
    void updateCamera(float dt, Vec3 focus);
    void orbitCamera(float dt);    // camera qui tourne lentement derriere les menus

    // Menus
    void openMenu(GameState s);
    void handleMenu(int id);
    void drawMenuScreen();
    void drawOverlay(Color bg);
    void drawLevelCompleteText(int y);
    void drawControlsText(int y);
    void drawCredits(int y);
    int creditUnderMouse(int y) const;   // auteur survole a l'ecran des credits, ou -1
    void drawGlitchPanel();
    int panelRows() const;         // lignes de bugs affichees (debloques, ou encore actifs)
    bool panelRowOpen(int i) const;   // ligne depliee (description) : bug actif ou tout juste debloque
    int panelHeight() const;       // hauteur du panneau des bugs en px (0 : pas de panneau)
    void drawBanner();
    void drawPlayingHud(bool banner = true);
    void drawNpcTalk();            // bulles des lutins PNJ (npc.cpp), estompees sur le HUD central
    void drawHeatGauge();          // surchauffe au-dessus du lutin : la ou le joueur regarde

    // Effets (particules, secousses, flash) : rendent le jeu plus vivant
    void playerFx(const PlayerEvents& ev);
    void glitchFx(Vector3 at, Color a, Color b);
    void deathFx(Vector3 at);
    void addShake(float amount);
    void drawScreenFx();
    void drawOffscreenMarkers();   // fleches au bord de l'ecran vers les objectifs hors champ
    void spawnFx();
    // Indice de la cheminee non livree la plus proche, si le joueur bloque (force : tout de suite)
    const char* currentHint(bool force = false) const;
    bool hintBarShown() const;   // barre d'indice en bas de l'ecran (pas quand une action E est proposee)
    void rollbackTrailFx();

    World world;
    GameState state = GameState::MainMenu;
    double creditsOpenTime = 0.0;   // pour l'apparition des noms
    GameState returnState = GameState::MainMenu;   // ou revenir depuis Parametres / Commandes / Niveaux
    Menu menu;
    int level = 0;
    bool debugAllBugs = false;   // F6 : tous les bugs disponibles
    bool captureMode = false;    // MCM_CAPTURE : pas de souris, commande forcee
    float captureFwd = 0.f, captureSide = 0.f;
    std::string shotPath;        // capture demandee pour la prochaine image
    bool juryMode = false;       // F9 (soutenance) : tous les niveaux ouverts, F5 passe le niveau ; non sauvegarde
    bool juryRun = false;        // niveau ouvert en mode jury : toujours non sauvegarde si F9 est coupe en cours de route
    int lastUnlocked() const;    // dernier niveau jouable (progression, ou tous en mode jury)
    bool quitRequested = false;
    Transition transit;              // transition en cours : l'action (goAction, goLevel) attend son pic
    Go goAction = Go::Level;
    int goLevel = 0;
    bool captureIntro = false;       // mode capture : plan d'ensemble garde (intro=1), aussi apres une transition

    // Bilan du niveau en cours (etoiles : fini, temps <= levelPar, zero plantage)
    int crashes = 0;              // chutes, pieges et surchauffes depuis le debut du niveau
    int bugUses = 0;              // bugs declenches (instantanes compris)
    bool skipped = false;         // F5 : niveau passe, ni etoile ni record
    int runStars = 0;             // etoiles de la partie qui vient de finir
    float prevBest = 0.f;         // record avant cette partie (0 : premier passage)
    bool newRecord = false;
    double completeTime = 0.0;    // ouverture de l'ecran de fin (les etoiles apparaissent une a une)
    int starsShown = 0;           // etoiles deja apparues (un son chacune)
    bool timeWarned = false;      // bandeau des 30 s deja montre
    float restartHold = 0.f;      // R maintenu (s) ; < 0 : attendre qu'il soit relache
    bool hintShown = false;       // indice demande depuis la pause
    float victoryFx = 0.f;        // prochain jet de confettis sur l'ecran de victoire
    int sessionStars[Settings::kMaxSavedLevels] = {};     // records de la session (comptent aussi en mode jury)
    float sessionBest[Settings::kMaxSavedLevels] = {};
    GhostRecorder ghostRec;       // trajectoire de la partie en cours (fantome si elle bat le record)

    std::vector<std::unique_ptr<Glitch>> glitches;
    std::vector<Glitch*> active;
    float heat = 0.f;   // 0 a 1 : charge du serveur, 1 = surchauffe (tous les bugs coupes, retour au depart)
    bool crashPhase = false;   // finale, phase 2 : cheminees livrees, la surchauffe fait gagner

    // Etat des retours visuels (tout decroit tout seul)
    float fxGlitch = 0.f;          // parasites declenches par un evenement (0 a 1)
    float fxFov = 0.f;             // degres ajoutes au champ de vision (gravite qui s'inverse)
    float lastGravitySign = 1.f;
    RenderTexture2D sceneTarget{}; // scene 3D, decoupee en bandes quand il y a des parasites

    // Bandeau d'information (debut de niveau, chute...)
    std::string bannerTitle;
    std::string bannerText;
    std::string bannerNote;             // ligne de plus sous le bandeau (contexte du village)
    float bannerTime = 0.f;
    float bannerDuration = 1.f;         // pour l'entree en glissement
    Color bannerColor = { 0, 0, 120, 255 };   // bleu : intro du niveau ; rouge : plantage

    // Message central quand on active / coupe un bug (ou touche verrouillee)
    void toast(const char* text, Color c);
    int playCenterX() const;            // centre de la zone de jeu (a gauche du panneau des bugs)
    std::string toastText;
    Color toastColor = WHITE;
    float toastTime = 0.f;
    bool toastLow = false;              // ne au-dessous d'un bandeau : y reste quand le bandeau s'efface
    float heatSmoke = 0.f;              // s avant la prochaine bouffee de fumee (surchauffe > 50 %)

    Camera3D camera{};
    float camYaw = 0.f;
    float camPitch = 0.35f;
    Vector3 camLead{};   // avance de la visee dans le sens de la course (lissee)
    float camUp = 1.f;   // 1 normal, -1 retourne (gravite inversee), interpole
    float camTargetY = 0.f;   // hauteur visee, lissee (sauts moins secs)
    float camRoll = 0.f;      // 0 normal, pi retourne : la camera roule pendant le retournement
    float camDist = 0.f;      // distance reelle (rapprochee par les murs, revient en douceur)
    float fallZoom = 0.f;     // recul pendant une grande chute
    bool camSnap = true;      // camera posee net a la prochaine image (debut de niveau)
    Vec3 camFocus;            // point suivi a l'image precedente (detecte les teleportations)
    float autoPitch = 0.f;    // tangage ajoute pour degager la vue (conduit, sol pendant la bascule)
    float autoPitchWant = 0.f;
    float camDip = 0.f, camDipVel = 0.f;   // plongeon amorti a l'atterrissage (camera de rendu seulement)
    float camZoom = 1.f;      // molette
    float recenter = 0.f;     // s restantes de recentrage derriere le lutin (clic droit)
    float introCam = 0.f;     // plan d'ensemble du debut de niveau : > 1 tenu, puis 1 -> 0 retour au lutin
    bool introSkip = false;   // une commande a ete donnee : retour rapide au lutin
    bool introBlend = false;  // camera melangee au plan d'ensemble : followPos / followTarget = camera de suivi
    Vector3 followPos{}, followTarget{};

    // Physique a pas fixe : meme ressenti quelle que soit la machine
    float accumulator = 0.f;
    float renderAlpha = 1.f;          // position affichee entre le pas precedent et le pas courant
    PlayerInput pendingInput;         // appuis lus a l'image, consommes au prochain pas
    Vec3 prevPlayerPos;
    std::vector<Vec3> prevMovers;     // objets mobiles, dans l'ordre des entites (jamais retires)

    float panelPulse[16] = {};    // ligne du panneau qui s'illumine quand on touche au bug
    float rowOpen[16] = {};       // ligne du panneau : 0 repliee (nom seul), 1 depliee (description)
    float newBugTime = 0.f;       // le bug tout juste debloque clignote au debut du niveau
    float hitStop = 0.f;          // micro-pause apres une livraison
    float completeDelay = 0.f;    // > 0 : animation de crash avant l'ecran de fin de niveau
    float playTime = 0.f;      // chrono de la partie (etoiles, record, fantome) : au niveau 0, part a la porte
    float aliveTime = 0.f;     // temps passe dans le niveau, village compris (trainee, aides a l'ecran)
    bool bossPaused = false;      // menu pause ouvert pendant le boss : Reprendre y retourne
    bool levelPaused() const { return state == GameState::Paused && !bossPaused; }   // pause d'un niveau (pas du boss)
    bool clockOn = true;          // compte a rebours lance (niveau 0 : quand le lutin entre dans l'atelier)
    float stuckTime = 0.f;        // s depuis le debut du niveau ou la derniere livraison (indice a kHintDelay)
    std::deque<std::pair<float, Vector3>> trail;   // positions recentes (trainee du retour en arriere)

    float shake = 0.f;        // 0 a 1, decroit ; secousse = shake^2
    float flash = 0.f;        // flash plein ecran (0 a 1)
    Color flashColor = WHITE;
    std::string popupText;    // "+1 cheminee" qui monte et s'efface
    float popupTime = 0.f;
    float rewindTime = 0.f;   // effet "cassette rembobinee" apres un retour en arriere
};
