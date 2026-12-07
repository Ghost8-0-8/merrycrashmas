#include "glitches/registry.hpp"

std::unique_ptr<Glitch> makeInvertedGravity();
std::unique_ptr<Glitch> makeNoclip();
std::unique_ptr<Glitch> makeDuplicatedReindeer();
std::unique_ptr<Glitch> makeMissingTextures();
std::unique_ptr<Glitch> makeRollback();
std::unique_ptr<Glitch> makeWraparound();
std::unique_ptr<Glitch> makeScale();
std::unique_ptr<Glitch> makeDeadlock();

// Ordre = ordre de deblocage par les niveaux = touches 1, 2, 3...
std::vector<std::unique_ptr<Glitch>> makeGlitches()
{
    std::vector<std::unique_ptr<Glitch>> glitches;
    glitches.push_back(makeInvertedGravity());
    glitches.push_back(makeNoclip());
    glitches.push_back(makeDuplicatedReindeer());
    glitches.push_back(makeMissingTextures());
    glitches.push_back(makeRollback());
    glitches.push_back(makeWraparound());
    glitches.push_back(makeScale());
    glitches.push_back(makeDeadlock());
    return glitches;
}
