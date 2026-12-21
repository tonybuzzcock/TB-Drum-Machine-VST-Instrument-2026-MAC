// PluginCore.cpp

#include "PluginCore.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <pthread.h>
#include <unistd.h>
#include <vector>

namespace tbdmplug
{

using namespace tbdm;

std::string supportDirectory()
{
    const char* env = std::getenv ("TBDM_SUPPORT_DIR");
    if (env && *env) return env;
    const char* home = std::getenv ("HOME");
    return std::string (home ? home : "") + "/Library/Application Support/TB/TB Drum Machine";
}

namespace
{
    pthread_mutex_t gKitsLock = PTHREAD_MUTEX_INITIALIZER;
    bool gKitsLoaded = false;
    std::string gKitsDir;
    int gSamples = 0;

    void setStep (Pattern& P, int track, int k, int choice = 0, int flam = 0, int sub = 1)
    {
        Step& s = P.tracks[track].steps[k];
        s.on = 1;
        s.choice = (unsigned char) choice;
        s.flam = (unsigned char) flam;
        s.sub = (unsigned char) sub;
    }

    std::string tempPath()
    {
        const char* t = std::getenv ("TMPDIR");
        std::string dir = (t && *t) ? t : "/tmp";
        if (dir[dir.size() - 1] != '/') dir += "/";
        std::vector<char> name (dir.size() + 32);
        std::snprintf (&name[0], name.size(), "%stbdm-chunk-XXXXXX", dir.c_str());
        const int fd = mkstemp (&name[0]);
        if (fd < 0) return std::string();
        close (fd);
        return std::string (&name[0]);
    }
}

KitBank& sharedKits (std::string& dirOut, int& samplesOut)
{
    pthread_mutex_lock (&gKitsLock);
    static KitBank bank;            // lives as long as the plugin is loaded
    if (! gKitsLoaded)
    {
        gKitsLoaded = true;
        std::vector<std::string> places;
        const char* env = std::getenv ("TBDM_KITS_DIR");
        if (env && *env) places.push_back (env);
        places.push_back (supportDirectory() + "/Kits");
        gKitsDir = supportDirectory() + "/Kits";
        for (size_t i = 0; i < places.size(); ++i)
        {
            const int n = bank.load (places[i].c_str());
            if (n > 0) { gSamples = n; gKitsDir = places[i]; break; }
        }
    }
    dirOut = gKitsDir;
    samplesOut = gSamples;
    KitBank& k = bank;
    pthread_mutex_unlock (&gKitsLock);
    return k;
}

void makeDemo (Song& s)
{
    s.setDefaults();
    const char* names[3] = { "707 GROOVE", "CR-78 GROOVE", "LM-1 GROOVE" };
    for (int k = 0; k < 3; ++k)
    {
        Pattern& P = s.patterns[k];
        P.kit = k;
        std::strcpy (P.name, names[k]);
        setStep (P, 0, 0); setStep (P, 0, 6); setStep (P, 0, 10);
        setStep (P, 1, 4); setStep (P, 1, 12, k == 1 ? 0 : 1);
        for (int q = 0; q < 16; q += 2) setStep (P, 7, q, q == 14 ? 1 : 0);
        setStep (P, 7, 15, 0, 0, 2);
        setStep (P, kAccentTrack, 0);
        setStep (P, kAccentTrack, 12);
        if (k == 0) { setStep (P, 6, 12, 0); setStep (P, 2, 13, 0, 1); setStep (P, 3, 14); setStep (P, 4, 15); setStep (P, 8, 0); setStep (P, 5, 11, 1); }
        if (k == 1) { setStep (P, 2, 3); setStep (P, 2, 11); setStep (P, 4, 7); setStep (P, 4, 14); P.tracks[6].length = 3; setStep (P, 6, 1); }
        if (k == 2) { setStep (P, 2, 13); setStep (P, 3, 14); setStep (P, 4, 15); setStep (P, 9, 0); setStep (P, 9, 8); }
    }
    s.tempo = 112.0f;
}

bool sessionToText (const Song& song, const SessionState& st, std::string& out)
{
    out.clear();
    const std::string path = tempPath();
    if (path.empty()) return false;
    bool ok = saveSession (path.c_str(), song, st);
    if (ok)
    {
        FILE* f = std::fopen (path.c_str(), "rb");
        ok = f != 0;
        if (f)
        {
            char buf[4096];
            size_t n;
            while ((n = std::fread (buf, 1, sizeof (buf), f)) > 0) out.append (buf, n);
            std::fclose (f);
        }
    }
    std::remove (path.c_str());
    return ok && ! out.empty();
}

bool sessionFromText (const char* data, size_t size, Song& song, SessionState& st)
{
    if (! data || size == 0) return false;
    const std::string path = tempPath();
    if (path.empty()) return false;
    FILE* f = std::fopen (path.c_str(), "wb");
    if (! f) return false;
    const bool wrote = std::fwrite (data, 1, size, f) == size;
    std::fclose (f);
    bool ok = wrote && loadSession (path.c_str(), song, st);
    std::remove (path.c_str());
    return ok;
}

} // namespace tbdmplug
