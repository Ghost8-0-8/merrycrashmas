#pragma once
#include <string>

// Transition entre deux ecrans : niveau suivant, lancement depuis un menu, recommencement, retour au
// menu principal. Flashs actives : gros glitch d'ecran (glitches/screen_glitch.hpp), l'action est
// executee au pic, cachee par l'effet. Flashs coupes (photosensibilite) : fondu au noir doux a la place,
// l'action au noir. Pendant l'effet, petite carte de titre facon demarrage de serveur (titre vide : rien).
//
// Utilisation : start() au clic, puis a chaque image update(dt) apres updateScreenGlitch(dt) : vrai une
// seule fois, c'est le moment d'executer l'action. Tant que waiting(), le reste du jeu attend (entrees
// ignorees, pas de double lancement). draw() en dernier, apres endScreenGlitch() : la carte reste lisible.
class Transition {
public:
    enum class Speed { Restart, Menu, Level };   // tres court pour rejouer vite (R, Reessayer), long pour un niveau

    // Faux si une action attend deja (double clic) : rien ne change
    bool start(Speed speed, const std::string& title = "", const std::string& subtitle = "");
    // Vrai une seule fois : au pic du glitch, au noir du fondu, ou au plus tard a la fin prevue de l'effet
    bool update(float dt);
    bool waiting() const { return pending; }            // action pas encore executee
    bool visible() const { return time < duration; }    // effet encore a l'ecran (avant ou apres l'action)
    void draw() const;                                  // fondu au noir et carte de titre, par-dessus tout

private:
    bool pending = false;
    bool glitch = false;           // gros glitch d'ecran (sinon fondu au noir)
    float time = 0.f, duration = 0.f;
    float actAt = 0.f;             // instant prevu de l'action : pic du glitch, ou fin du noir
    float fadeOut = 0.f, fadeIn = 0.f;   // fondu : s pour aller au noir, puis pour en revenir
    float pitchOut = 1.f;          // son joue a l'action (le nouvel ecran se recompose)
    std::string title, subtitle;
};
