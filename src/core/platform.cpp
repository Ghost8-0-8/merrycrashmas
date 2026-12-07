#include "core/platform.hpp"
#include "raylib.h"
#include <cstdlib>
#include <cstring>
#include <string>

void openLink(const char* url)
{
#if defined(__linux__)
    if (!url || std::strchr(url, '\'')) return;   // adresse passee au shell entre apostrophes
    // En arriere-plan : system() rend la main tout de suite
    std::string cmd = std::string("xdg-open '") + url + "' >/dev/null 2>&1 &";
    if (std::system(cmd.c_str()) != 0) TraceLog(LOG_WARNING, "Impossible d'ouvrir %s", url);
#else
    OpenURL(url);
#endif
}
