// PluginCore.h: plain C++ helpers for the TB Drum Machine instrument plugin
// (shared kits, the demo session, session text for the host's chunk).

#ifndef TBDM_PLUGINCORE_H
#define TBDM_PLUGINCORE_H

#include "AppCore.h"
#include <string>

namespace tbdmplug
{

// ~/Library/Application Support/TB/TB Drum Machine (or $TBDM_SUPPORT_DIR):
// the same folder as the stand-alone app, so both use the same Kits folder
std::string supportDirectory();

// The kit bank every instance shares, loaded the first time (from
// $TBDM_KITS_DIR, else <support>/Kits). Fills where they came from and how
// many samples loaded.
tbdm::KitBank& sharedKits (std::string& dirOut, int& samplesOut);

// The three demo grooves a new instance starts with (as the app's New Session)
void makeDemo (tbdm::Song& s);

// The whole session as text (the app's Session.txt format) and back again
bool sessionToText (const tbdm::Song& song, const tbdm::SessionState& st, std::string& out);
bool sessionFromText (const char* data, size_t size, tbdm::Song& song, tbdm::SessionState& st);

} // namespace tbdmplug

#endif
