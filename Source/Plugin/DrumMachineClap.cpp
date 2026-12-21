// DrumMachineClap.cpp
// TB Drum Machine as a CLAP instrument: the stand-alone app's drum machine
// (kits, patterns, song, M-50 sidecar, panel) inside a DAW. clap-wrapper builds
// the VST3 and AU from this same code, so all three formats behave alike, and
// they behave as the Mountain Lion VST does.
//
// - SYNC at HOST (the default): the sequencer follows the DAW's transport: tempo,
//   play and stop, locates, loops and pre-roll, patterns on the DAW's bars.
//   SYNC at INT: PLAY on the panel runs it at its own TEMPO.
// - Note Ons (CLAP notes or MIDI, any channel) play the pads on the kit's General
//   MIDI drum notes, at their exact sample; with REC on they record.
// - Stereo out, the mix through the M-50 sidecar. No parameters: everything is
//   in the state (the app's Session.txt text, the same as the Mountain Lion
//   VST's chunk).
// - Kits from the app's Kits folder (~/Library/Application Support/TB/TB Drum Machine/Kits).
// - The panel scales: it opens at 80% (it is wide) and drags to any size in its
//   own proportions, 50% to 150%.
//
// Threads: process() runs on the audio thread and takes the engine's lock to
// render; the panel and state edit the song on the main thread under the same
// lock (as in the app).

#include <clap/clap.h>

#include "DrumMachineClap.h"
#include "Editor.h"
#include "PluginCore.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>

#if defined(__SSE__) || defined(__x86_64__) || defined(_M_X64)
  #include <xmmintrin.h>
  #define TBDM_HAVE_SSE 1
#endif

namespace
{

const char* const kPluginId = "com.tonybuzzcock.tb-drum-machine";

const char* const kFeatures[] = { CLAP_PLUGIN_FEATURE_INSTRUMENT, CLAP_PLUGIN_FEATURE_DRUM_MACHINE,
                                  CLAP_PLUGIN_FEATURE_SAMPLER, CLAP_PLUGIN_FEATURE_STEREO, nullptr };

const clap_plugin_descriptor_t kDescriptor = {
    CLAP_VERSION_INIT,
    kPluginId,
    "TB Drum Machine",
    "TB",
    "https://github.com/tonybuzzcock/TB-Drum-Machine-VST-Instrument-2026-MAC",
    "",
    "",
    "1.0.0",
    "The TB Drum Machine (707, CR-78, LM-1, 8 BIT, TVOD kits, patterns, song, M-50 sidecar) following the DAW",
    kFeatures
};

// The panel's full size and the range it can be dragged to
const double kFullW = 1492.0, kFullH = 828.0;
const double kStartScale = 0.8, kMinScale = 0.5, kMaxScale = 1.5;

//==============================================================================
class Plugin
{
public:
    explicit Plugin (const clap_host_t* h)
        : host (h), hostState (nullptr), active (false), sampleRate (44100.0), core (nullptr),
          editor (nullptr), guiCreated (false),
          guiW ((uint32_t) std::floor (kFullW * kStartScale + 0.5)), guiH ((uint32_t) std::floor (kFullH * kStartScale + 0.5))
    {
        std::memset (&plugin, 0, sizeof (plugin));
        plugin.desc = &kDescriptor;
        plugin.plugin_data = this;
        plugin.init = &sInit;
        plugin.destroy = &sDestroy;
        plugin.activate = &sActivate;
        plugin.deactivate = &sDeactivate;
        plugin.start_processing = &sStartProcessing;
        plugin.stop_processing = &sStopProcessing;
        plugin.reset = &sReset;
        plugin.process = &sProcess;
        plugin.get_extension = &sGetExtension;
        plugin.on_main_thread = &sOnMainThread;

        std::string dir;
        int samples = 0;
        tbdm::KitBank& kits = tbdmplug::sharedKits (dir, samples);
        core = new AppCore (kits);
        core->supportDir = tbdmplug::supportDirectory();
        core->kitsDir = dir;
        core->samplesLoaded = samples;
        core->engine.setSampleRate (sampleRate);
        tbdmplug::makeDemo (core->engine.song());
        core->engine.setExternalSync (true);          // follow the DAW
        core->dirtyHook = &sDirty;
        core->dirtyCtx = this;
        const char* testDir = std::getenv ("TBDM_TEST_EXPORT_DIR");    // offscreen tests: no dialogs
        if (testDir && *testDir) { core->testMode = true; core->testExportDir = testDir; }
    }

    ~Plugin()
    {
#if defined(__APPLE__)
        if (editor) editorClose (editor);
        editor = nullptr;
#endif
        delete core;
    }

    clap_plugin_t plugin;

private:
    static Plugin* self (const clap_plugin_t* p) { return (Plugin*) p->plugin_data; }

    static void sDirty (void* ctx)
    {
        Plugin* s = (Plugin*) ctx;
        if (s->hostState && s->hostState->mark_dirty) s->hostState->mark_dirty (s->host);
    }

    //--------------------------------------------------------------------------
    // Events: notes (CLAP or MIDI, any channel)
    void noteOn (int key, int vel7)
    {
        if (vel7 <= 0 || key < 0 || key > 127) return;
        core->engine.lock();
        core->engine.midiNote (key, vel7);
        core->engine.unlock();
    }

    void handleEvent (const clap_event_header_t* h)
    {
        if (! h || h->space_id != CLAP_CORE_EVENT_SPACE_ID) return;
        switch (h->type)
        {
            case CLAP_EVENT_NOTE_ON:
            {
                const clap_event_note_t* e = (const clap_event_note_t*) h;
                int vel = (int) std::floor (e->velocity * 127.0 + 0.5);
                if (vel < 1) vel = 1;
                if (vel > 127) vel = 127;
                noteOn (e->key, vel);
                break;
            }
            case CLAP_EVENT_MIDI:
            {
                const clap_event_midi_t* e = (const clap_event_midi_t*) h;
                if ((e->data[0] & 0xF0) == 0x90) noteOn (e->data[1] & 0x7F, e->data[2] & 0x7F);
                break;
            }
            default: break;       // Note Offs and the rest: nothing to do
        }
    }

    //--------------------------------------------------------------------------
    // clap_plugin
    static bool sInit (const clap_plugin_t* p)
    {
        Plugin* s = self (p);
        s->hostState = (const clap_host_state_t*) s->host->get_extension (s->host, CLAP_EXT_STATE);
        return true;
    }
    static void sDestroy (const clap_plugin_t* p) { delete self (p); }
    static bool sActivate (const clap_plugin_t* p, double sr, uint32_t, uint32_t)
    {
        Plugin* s = self (p);
        s->sampleRate = sr;
        s->core->engine.lock();
        s->core->engine.setSampleRate (sr);
        s->core->engine.unlock();
        s->active = true;
        return true;
    }
    static void sDeactivate (const clap_plugin_t* p) { self (p)->active = false; }
    static bool sStartProcessing (const clap_plugin_t*) { return true; }
    static void sStopProcessing (const clap_plugin_t*) {}
    static void sReset (const clap_plugin_t*) {}
    static void sOnMainThread (const clap_plugin_t*) {}

    static clap_process_status sProcess (const clap_plugin_t* p, const clap_process_t* proc)
    {
        Plugin* s = self (p);
        const uint32_t n = proc->frames_count;
        const clap_input_events_t* in = proc->in_events;
        const uint32_t nev = in ? in->size (in) : 0;
        float* outL = nullptr;
        float* outR = nullptr;
        if (proc->audio_outputs_count >= 1 && proc->audio_outputs[0].data32 && proc->audio_outputs[0].channel_count >= 1)
        {
            outL = proc->audio_outputs[0].data32[0];
            outR = proc->audio_outputs[0].channel_count > 1 ? proc->audio_outputs[0].data32[1] : nullptr;
        }

#if TBDM_HAVE_SSE
        const unsigned int oldCsr = _mm_getcsr();
        _mm_setcsr (oldCsr | 0x8040);   // flush denormals to zero
#endif
#if defined(__aarch64__)
        uint64_t oldFpcr;
        __asm__ __volatile__ ("mrs %0, fpcr" : "=r" (oldFpcr));
        __asm__ __volatile__ ("msr fpcr, %0" : : "r" (oldFpcr | (1ull << 24)));   // FZ: flush denormals to zero
#endif
        // where the DAW is
        bool playing = false, posValid = false;
        double beats = 0.0, bpm = 0.0;
        if (const clap_event_transport_t* t = proc->transport)
        {
            playing = (t->flags & CLAP_TRANSPORT_IS_PLAYING) != 0;
            posValid = (t->flags & CLAP_TRANSPORT_HAS_BEATS_TIMELINE) != 0;
            beats = (double) t->song_pos_beats / (double) CLAP_BEATTIME_FACTOR;
            if (t->flags & CLAP_TRANSPORT_HAS_TEMPO) bpm = t->tempo;
        }
        s->core->engine.hostTransport (playing, posValid, beats, bpm, (int) n);

        // each note at its own sample
        uint32_t pos = 0, ev = 0;
        while (pos < n || ev < nev)
        {
            while (ev < nev)
            {
                const clap_event_header_t* h = in->get (in, ev);
                if (h && h->time > pos && h->time < n) break;
                s->handleEvent (h);
                ++ev;
            }
            if (pos >= n) continue;
            uint32_t end = n;
            if (ev < nev)
            {
                const clap_event_header_t* h = in->get (in, ev);
                if (h && h->time < end) end = h->time;
            }
            if (end > pos + (uint32_t) kScratch) end = pos + (uint32_t) kScratch;
            const uint32_t len = end - pos;
            s->core->engine.render (s->scrL, s->scrR, (int) len);
            for (uint32_t i = 0; i < len; ++i)
            {
                float l = s->scrL[i], r = s->scrR[i];
                if (std::fabs (l) < 1e-30f) l = 0.0f;       // no subnormal samples out
                if (std::fabs (r) < 1e-30f) r = 0.0f;
                if (outL) outL[pos + i] = l;
                if (outR) outR[pos + i] = r;
            }
            pos = end;
        }

#if defined(__aarch64__)
        __asm__ __volatile__ ("msr fpcr, %0" : : "r" (oldFpcr));
#endif
#if TBDM_HAVE_SSE
        _mm_setcsr (oldCsr);
#endif
        return CLAP_PROCESS_CONTINUE;
    }

    //--------------------------------------------------------------------------
    // Extensions
    static const void* sGetExtension (const clap_plugin_t*, const char* id)
    {
        if (! std::strcmp (id, CLAP_EXT_AUDIO_PORTS)) return &audioPortsExt;
        if (! std::strcmp (id, CLAP_EXT_NOTE_PORTS))  return &notePortsExt;
        if (! std::strcmp (id, CLAP_EXT_STATE))       return &stateExt;
        if (! std::strcmp (id, CLAP_EXT_TAIL))        return &tailExt;
        if (! std::strcmp (id, CLAP_EXT_LATENCY))     return &latencyExt;
#if defined(__APPLE__)
        if (! std::strcmp (id, CLAP_EXT_GUI))         return &guiExt;
#endif
        return nullptr;
    }

    static uint32_t tGet (const clap_plugin_t* p) { return (uint32_t) (4.0 * self (p)->sampleRate); }
    static const clap_plugin_tail_t tailExt;

    static uint32_t lGet (const clap_plugin_t*) { return 0; }
    static const clap_plugin_latency_t latencyExt;

    // Audio ports: one stereo output, no inputs
    static uint32_t apCount (const clap_plugin_t*, bool isInput) { return isInput ? 0 : 1; }
    static bool apGet (const clap_plugin_t*, uint32_t index, bool isInput, clap_audio_port_info_t* info)
    {
        if (index != 0 || isInput) return false;
        info->id = 0;
        std::snprintf (info->name, sizeof (info->name), "%s", "Out");
        info->flags = CLAP_AUDIO_PORT_IS_MAIN;
        info->channel_count = 2;
        info->port_type = CLAP_PORT_STEREO;
        info->in_place_pair = CLAP_INVALID_ID;
        return true;
    }
    static const clap_plugin_audio_ports_t audioPortsExt;

    // Note ports: one input, CLAP notes or MIDI
    static uint32_t npCount (const clap_plugin_t*, bool isInput) { return isInput ? 1 : 0; }
    static bool npGet (const clap_plugin_t*, uint32_t index, bool isInput, clap_note_port_info_t* info)
    {
        if (index != 0 || ! isInput) return false;
        info->id = 0;
        info->supported_dialects = CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI;
        info->preferred_dialect = CLAP_NOTE_DIALECT_CLAP;
        std::snprintf (info->name, sizeof (info->name), "%s", "Notes");
        return true;
    }
    static const clap_plugin_note_ports_t notePortsExt;

    // State: the whole session as the app's Session.txt text
    static bool sSave (const clap_plugin_t* p, const clap_ostream_t* stream)
    {
        Plugin* s = self (p);
        tbdm::Engine& e = s->core->engine;
        tbdm::Song copy;
        tbdm::SessionState st;
        e.lock();
        copy = e.song();
        st.currentPattern = e.currentPattern();
        st.songMode = e.songMode();
        st.externalSync = e.externalSync();
        e.unlock();
#if defined(__APPLE__)
        if (s->editor) s->core->page = editorPage (s->editor);
#endif
        st.page = s->core->page;
        std::string text;
        if (! tbdmplug::sessionToText (copy, st, text)) return false;
        const char* data = text.data();
        int64_t left = (int64_t) text.size();
        while (left > 0)
        {
            const int64_t w = stream->write (stream, data, (uint64_t) left);
            if (w <= 0) return false;
            data += w;
            left -= w;
        }
        return true;
    }
    static bool sLoad (const clap_plugin_t* p, const clap_istream_t* stream)
    {
        Plugin* s = self (p);
        std::string text;
        char buf[4096];
        for (int guard = 0; guard < 65536; ++guard)
        {
            const int64_t r = stream->read (stream, buf, sizeof (buf));
            if (r < 0) return false;
            if (r == 0) break;
            text.append (buf, (size_t) r);
        }
        tbdm::Song song;
        tbdm::SessionState st;
        if (! tbdmplug::sessionFromText (text.data(), text.size(), song, st)) return false;
        tbdm::Engine& e = s->core->engine;
        e.lock();
        e.stop();
        e.song() = song;
        e.setExternalSync (st.externalSync);
        e.setSongMode (false);
        e.selectPattern (st.currentPattern);
        e.setSongMode (st.songMode);
        if (st.songMode && e.song().numEntries == 0) e.setSongMode (false);
        e.unlock();
        s->core->page = st.page;
        s->core->dirty = false;
#if defined(__APPLE__)
        if (s->editor) editorRefresh (s->editor, st.page);
#endif
        return true;
    }
    static const clap_plugin_state_t stateExt;

#if defined(__APPLE__)
    // GUI: the app's panel, scaling in its own proportions
    static bool gSupported (const clap_plugin_t*, const char* api, bool floating)
    {
        return ! floating && api && ! std::strcmp (api, CLAP_WINDOW_API_COCOA);
    }
    static bool gPreferred (const clap_plugin_t*, const char** api, bool* floating)
    {
        *api = CLAP_WINDOW_API_COCOA; *floating = false; return true;
    }
    static bool gCreate (const clap_plugin_t* p, const char* api, bool floating)
    {
        if (! gSupported (p, api, floating)) return false;
        self (p)->guiCreated = true;
        return true;
    }
    static void gDestroy (const clap_plugin_t* p)
    {
        Plugin* s = self (p);
        if (s->editor) { editorClose (s->editor); s->editor = nullptr; }
        s->guiCreated = false;
    }
    static bool gSetScale (const clap_plugin_t*, double) { return false; }   // Cocoa scales by itself
    static bool gGetSize (const clap_plugin_t* p, uint32_t* w, uint32_t* h)
    {
        *w = self (p)->guiW; *h = self (p)->guiH; return true;
    }
    static bool gCanResize (const clap_plugin_t*) { return true; }
    static bool gHints (const clap_plugin_t*, clap_gui_resize_hints_t* hints)
    {
        hints->can_resize_horizontally = true;
        hints->can_resize_vertically = true;
        hints->preserve_aspect_ratio = true;
        hints->aspect_ratio_width = (uint32_t) kFullW;
        hints->aspect_ratio_height = (uint32_t) kFullH;
        return true;
    }
    // Any size the host offers becomes the nearest one in the panel's proportions
    static void fit (uint32_t* w, uint32_t* h)
    {
        double sc = std::fmin ((double) *w / kFullW, (double) *h / kFullH);
        if (! (sc == sc)) sc = kStartScale;
        if (sc < kMinScale) sc = kMinScale;
        if (sc > kMaxScale) sc = kMaxScale;
        *w = (uint32_t) std::floor (kFullW * sc + 0.5);
        *h = (uint32_t) std::floor (kFullH * sc + 0.5);
    }
    static bool gAdjust (const clap_plugin_t*, uint32_t* w, uint32_t* h) { fit (w, h); return true; }
    static bool gSetSize (const clap_plugin_t* p, uint32_t w, uint32_t h)
    {
        Plugin* s = self (p);
        fit (&w, &h);
        s->guiW = w;
        s->guiH = h;
        if (s->editor) editorSetSize (s->editor, (int) w, (int) h);
        return true;
    }
    static bool gSetParent (const clap_plugin_t* p, const clap_window_t* win)
    {
        Plugin* s = self (p);
        if (! s->guiCreated || ! win || ! win->cocoa) return false;
        if (s->editor) { editorClose (s->editor); s->editor = nullptr; }
        s->editor = editorOpen (win->cocoa, s->core, (int) s->guiW, (int) s->guiH);
        return s->editor != nullptr;
    }
    static bool gTransient (const clap_plugin_t*, const clap_window_t*) { return false; }
    static void gTitle (const clap_plugin_t*, const char*) {}
    static bool gShow (const clap_plugin_t*) { return true; }
    static bool gHide (const clap_plugin_t*) { return true; }
    static const clap_plugin_gui_t guiExt;
#endif

    //--------------------------------------------------------------------------
    const clap_host_t* host;
    const clap_host_state_t* hostState;
    bool active;
    double sampleRate;
    AppCore* core;
    void* editor;
    bool guiCreated;
    uint32_t guiW, guiH;
    enum { kScratch = 512 };
    float scrL[kScratch], scrR[kScratch];
};

const clap_plugin_audio_ports_t Plugin::audioPortsExt = { &Plugin::apCount, &Plugin::apGet };
const clap_plugin_note_ports_t Plugin::notePortsExt = { &Plugin::npCount, &Plugin::npGet };
const clap_plugin_tail_t Plugin::tailExt = { &Plugin::tGet };
const clap_plugin_latency_t Plugin::latencyExt = { &Plugin::lGet };
const clap_plugin_state_t Plugin::stateExt = { &Plugin::sSave, &Plugin::sLoad };
#if defined(__APPLE__)
const clap_plugin_gui_t Plugin::guiExt = { &Plugin::gSupported, &Plugin::gPreferred, &Plugin::gCreate,
                                           &Plugin::gDestroy, &Plugin::gSetScale, &Plugin::gGetSize,
                                           &Plugin::gCanResize, &Plugin::gHints, &Plugin::gAdjust,
                                           &Plugin::gSetSize, &Plugin::gSetParent, &Plugin::gTransient,
                                           &Plugin::gTitle, &Plugin::gShow, &Plugin::gHide };
#endif

//==============================================================================
// Factory

uint32_t fCount (const clap_plugin_factory_t*) { return 1; }
const clap_plugin_descriptor_t* fDescriptor (const clap_plugin_factory_t*, uint32_t index)
{
    return index == 0 ? &kDescriptor : nullptr;
}
const clap_plugin_t* fCreate (const clap_plugin_factory_t*, const clap_host_t* host, const char* id)
{
    if (! host || ! id || std::strcmp (id, kPluginId) != 0) return nullptr;
    if (! clap_version_is_compatible (host->clap_version)) return nullptr;
    Plugin* p = new (std::nothrow) Plugin (host);
    return p ? &p->plugin : nullptr;
}
const clap_plugin_factory_t kClapFactory = { &fCount, &fDescriptor, &fCreate };

} // namespace

bool tbdm_entry_init (const char*) { return true; }
void tbdm_entry_deinit() {}
const void* tbdm_entry_get_factory (const char* factoryId)
{
    if (factoryId && ! std::strcmp (factoryId, CLAP_PLUGIN_FACTORY_ID)) return &kClapFactory;
    return nullptr;
}
