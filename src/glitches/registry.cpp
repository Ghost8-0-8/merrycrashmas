#include "glitches/registry.hpp"

std::unique_ptr<Glitch> makeInvertedGravity();
std::unique_ptr<Glitch> makeNoclip();
std::unique_ptr<Glitch> makeDuplicatedReindeer();
std::unique_ptr<Glitch> makeMissingTextures();

// Ordre = touches de debug 1, 2, 3, 4... dans le panneau des bugs
std::vector<std::unique_ptr<Glitch>> makeGlitches()
{
    std::vector<std::unique_ptr<Glitch>> glitches;
    glitches.push_back(makeInvertedGravity());
    glitches.push_back(makeNoclip());
    glitches.push_back(makeDuplicatedReindeer());
    glitches.push_back(makeMissingTextures());
    return glitches;
}
