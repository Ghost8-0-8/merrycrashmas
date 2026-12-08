#include "core/ghost.hpp"
#include "core/settings.hpp"
#include "raylib.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace {
constexpr float kSnap = 1.5f;   // m entre deux echantillons : teleportation, pas d'interpolation
constexpr size_t kMaxFrames = (size_t)(kGhostMaxSeconds * kGhostRate) + 1;
constexpr float kMaxTime = 5999.f;   // 99:59, comme les records de settings.cfg
constexpr float kRecordMatch = 0.011f;   // s : settings.cfg garde le record au centieme pres
constexpr float kStartMatch = 1.5f;      // m entre le debut du fantome et le depart du niveau : sinon niveau modifie

// Fichier : en-tete puis echantillons, petit-boutiste (x86, x64 et ARM : l'ordre natif)
//   "MCMG", version, niveau, frequence (Hz), chrono (float), nombre d'echantillons
//   puis par echantillon : x, y, z, direction, taille (float), drapeaux (octet)
constexpr char kMagic[4] = { 'M', 'C', 'M', 'G' };
constexpr std::uint32_t kVersion = 1;
constexpr size_t kHeaderSize = 4 + 5 * 4;
constexpr size_t kFrameSize = 5 * 4 + 1;
static_assert(sizeof(float) == 4, "fichier fantome : float sur 4 octets");

constexpr int kSlots = Settings::kMaxSavedLevels;
GhostRun saved[kSlots];       // fantome de chaque niveau (session ou disque)
bool loaded[kSlots] = {};     // ghost<N>.dat deja lu (ou fantome de la session deja garde)

std::string ghostPath(int level) { return "ghost" + std::to_string(level) + ".dat"; }

template <class T> void put(std::vector<unsigned char>& b, T v)
{
    unsigned char raw[sizeof(T)];
    std::memcpy(raw, &v, sizeof(T));
    b.insert(b.end(), raw, raw + sizeof(T));
}

// Lecture bornee : false au-dela de la fin du fichier
struct Reader {
    const std::vector<unsigned char>& b;
    size_t at = 0;
    template <class T> bool get(T& v)
    {
        if (at + sizeof(T) > b.size()) return false;
        std::memcpy(&v, b.data() + at, sizeof(T));
        at += sizeof(T);
        return true;
    }
};

bool finite3(const Vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
}

GhostSample ghostAt(const GhostRun& run, float t)
{
    GhostSample s;
    const size_t n = run.frames.size();
    if (n == 0) return s;
    float x = std::max(0.f, t) * kGhostRate;
    if (x >= (float)(n - 1)) {
        // Fin de la trajectoire : le fantome reste a l'arrivee et s'efface
        s.frame = run.frames[n - 1];
        s.fade = std::clamp(1.f - (t - run.duration()) / kGhostFadeOut, 0.f, 1.f);
        return s;
    }
    size_t i = (size_t)x;
    float f = x - (float)i;
    const GhostFrame& a = run.frames[i];
    const GhostFrame& b = run.frames[i + 1];
    s.fade = 1.f;
    s.frame = f < 0.5f ? a : b;   // drapeaux de l'echantillon le plus proche
    float dx = b.pos.x - a.pos.x, dy = b.pos.y - a.pos.y, dz = b.pos.z - a.pos.z;
    if (dx * dx + dy * dy + dz * dz > kSnap * kSnap) return s;   // teleportation : saut net
    s.frame.pos = { a.pos.x + dx * f, a.pos.y + dy * f, a.pos.z + dz * f };
    s.frame.facing = a.facing + std::remainder(b.facing - a.facing, 2.f * PI) * f;
    s.frame.height = a.height + (b.height - a.height) * f;
    s.vy = dy * kGhostRate * ((s.frame.flags & kGhostInverted) ? -1.f : 1.f);
    return s;
}

void GhostRecorder::record(float playTime, const GhostFrame& f)
{
    // Echantillon i : le pas de physique (1/120 s) le plus proche de l'instant i / kGhostRate. Marge d'un
    // demi-pas : le chrono, somme de pas en float, derive un peu et tomberait sinon un pas trop tard
    constexpr float kHalfStep = 0.5f / 120.f;
    while (run.frames.size() < kMaxFrames && (float)run.frames.size() / kGhostRate <= playTime + kHalfStep)
        run.frames.push_back(f);
}

GhostRun GhostRecorder::finish(float time) const
{
    GhostRun r = run;
    r.time = time;
    return r;
}

const GhostRun* bestGhost(int level)
{
    if (level < 0 || level >= kSlots) return nullptr;
    if (!loaded[level]) {
        loaded[level] = true;
        std::string path = ghostPath(level);
        if (loadGhostFile(path.c_str(), level, saved[level])) {
            // Ecrit avec le record de settings.cfg : sans ce record (settings.cfg efface, abime ou remplace),
            // fantome perime, ignore. Mode capture : pris tel quel (fantome de test)
            float best = settings().bestTime[level];
            if (!settingsReadOnly() && std::fabs(saved[level].time - best) > kRecordMatch) {
                TraceLog(LOG_WARNING, "GHOST %s ignore : record de settings.cfg different (%.2f s)", path.c_str(), best);
                saved[level] = GhostRun{};
            } else {
                TraceLog(LOG_INFO, "GHOST niveau %d : fantome du record charge (%s)", level, path.c_str());
            }
        }
    }
    return saved[level].empty() ? nullptr : &saved[level];
}

void dropStaleGhost(int level, Vec3 start)
{
    const GhostRun* run = bestGhost(level);
    if (!run) return;
    const Vec3& p = run->frames.front().pos;
    float dx = p.x - start.x, dy = p.y - start.y, dz = p.z - start.z;
    if (dx * dx + dy * dy + dz * dz <= kStartMatch * kStartMatch) return;
    TraceLog(LOG_WARNING, "GHOST niveau %d ignore : il ne part pas du depart actuel (niveau modifie)", level);
    saved[level] = GhostRun{};
}

void keepGhost(int level, const GhostRun& run)
{
    if (level < 0 || level >= kSlots || run.empty()) return;
    saved[level] = run;
    loaded[level] = true;
}

bool saveGhost(int level, const GhostRun& run)
{
    if (settingsReadOnly() || level < 0 || level >= kSlots) return false;
    return saveGhostFile(ghostPath(level).c_str(), level, run);
}

bool saveGhostFile(const char* path, int level, const GhostRun& run)
{
    if (run.empty() || run.frames.size() > kMaxFrames || !(run.time > 0.f)) return false;
    std::vector<unsigned char> b;
    b.reserve(kHeaderSize + run.frames.size() * kFrameSize);
    b.insert(b.end(), kMagic, kMagic + 4);
    put(b, kVersion);
    put(b, (std::int32_t)level);
    put(b, (std::uint32_t)kGhostRate);
    put(b, std::min(run.time, kMaxTime));
    put(b, (std::uint32_t)run.frames.size());
    for (const GhostFrame& f : run.frames) {
        put(b, f.pos.x); put(b, f.pos.y); put(b, f.pos.z);
        put(b, f.facing);
        put(b, f.height);
        put(b, f.flags);
    }
    // Ecrit a cote puis remplace : un plantage en pleine ecriture ne laisse pas un fichier coupe
    std::string tmp = std::string(path) + ".tmp";
    FILE* out = std::fopen(tmp.c_str(), "wb");
    bool ok = out && std::fwrite(b.data(), 1, b.size(), out) == b.size();
    if (out) ok = std::fclose(out) == 0 && ok;
    if (ok) {
        std::remove(path);
        ok = std::rename(tmp.c_str(), path) == 0;
    }
    if (!ok) {
        std::remove(tmp.c_str());
        TraceLog(LOG_WARNING, "GHOST impossible d'ecrire %s", path);
        return false;
    }
    TraceLog(LOG_INFO, "GHOST niveau %d : nouveau fantome du record (%s, %d echantillons)", level, path,
             (int)run.frames.size());
    return true;
}

bool loadGhostFile(const char* path, int level, GhostRun& out)
{
    FILE* in = std::fopen(path, "rb");
    if (!in) return false;   // pas encore de record : pas de fantome
    std::vector<unsigned char> b;
    unsigned char chunk[4096];
    size_t got;
    const size_t limit = kHeaderSize + kMaxFrames * kFrameSize;
    while ((got = std::fread(chunk, 1, sizeof chunk, in)) > 0 && b.size() <= limit) b.insert(b.end(), chunk, chunk + got);
    std::fclose(in);

    // Tout est verifie avant de remplacer out : un fichier abime ou d'une autre version = pas de fantome
    auto bad = [&](const char* why) {
        TraceLog(LOG_WARNING, "GHOST %s ignore : %s", path, why);
        return false;
    };
    if (b.size() > limit) return bad("trop gros");
    Reader r{ b };
    char magic[4];
    std::uint32_t version = 0, rate = 0, count = 0;
    std::int32_t fileLevel = -1;
    float time = 0.f;
    if (!r.get(magic) || std::memcmp(magic, kMagic, 4)) return bad("pas un fichier fantome");
    if (!r.get(version) || version != kVersion) return bad("version inconnue");
    if (!r.get(fileLevel) || !r.get(rate) || !r.get(time) || !r.get(count)) return bad("en-tete coupe");
    if (fileLevel != level) return bad("autre niveau");
    if (rate != (std::uint32_t)kGhostRate) return bad("frequence inconnue");
    if (!std::isfinite(time) || time <= 0.f || time > kMaxTime) return bad("chrono invalide");
    if (count < 2 || count > kMaxFrames) return bad("nombre d'echantillons invalide");
    if (b.size() != kHeaderSize + count * kFrameSize) return bad("taille incoherente");
    GhostRun run;
    run.time = time;
    run.frames.resize(count);
    for (GhostFrame& f : run.frames) {
        r.get(f.pos.x); r.get(f.pos.y); r.get(f.pos.z);
        r.get(f.facing);
        r.get(f.height);
        r.get(f.flags);
        bool ok = finite3(f.pos) && std::fabs(f.pos.x) < 1e4f && std::fabs(f.pos.y) < 1e4f && std::fabs(f.pos.z) < 1e4f
               && std::isfinite(f.facing) && std::isfinite(f.height) && f.height > 0.01f && f.height < 20.f
               && (f.flags & ~(kGhostInverted | kGhostAirborne | kGhostRunning)) == 0;
        if (!ok) return bad("echantillon invalide");
    }
    out = std::move(run);
    return true;
}
