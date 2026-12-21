// AppCore.h: what the plugin's panel and its audio side share (the panel is
// the stand-alone app's, so the names match the app's AppCore).

#ifndef TBDM_APPCORE_H
#define TBDM_APPCORE_H

#include "../Engine/Engine.h"
#include "../Engine/Export.h"

#include <string>

struct AppCore
{
    tbdm::KitBank& kits;          // one bank shared by every instance (read only once loaded)
    tbdm::Engine engine;
    std::string supportDir;       // ~/Library/Application Support/TB/TB Drum Machine
    std::string kitsDir;          // where the kits were found (or where they belong)
    int samplesLoaded;
    bool dirty;                   // something changed since the host last saved
    bool testMode;                // offscreen tests: no dialogs
    std::string testExportDir;    // test mode: exports go here without a save panel
    int page;                     // the panel's page, kept with the session
    void (*dirtyHook) (void* ctx);  // tells the host the session changed (main thread)
    void* dirtyCtx;

    explicit AppCore (tbdm::KitBank& k)
        : kits (k), engine (&k), samplesLoaded (0), dirty (false), testMode (false), page (0),
          dirtyHook (0), dirtyCtx (0) {}

private:
    AppCore (const AppCore&);
    AppCore& operator= (const AppCore&);
};

#endif
