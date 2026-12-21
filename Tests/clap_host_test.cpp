// clap_host_test.cpp
// A minimal CLAP host that plays TB Drum Machine like a DAW: transport and
// tempo in every process call, Note Ons (CLAP and MIDI) at their sample, the
// session through the state extension. Test kits are written to a temp folder
// first (TBDM_KITS_DIR).
//
//   clap_host_test <path to the .clap binary>
// On macOS pass the binary inside the bundle:
//   "TB Drum Machine.clap/Contents/MacOS/TB Drum Machine"

#include <clap/clap.h>

#include "../Source/Engine/Engine.h"
#include "../Source/Engine/Wav.h"

#include <dlfcn.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace tbdm;

static int failures = 0;
static void check (bool ok, const char* what)
{
    std::printf ("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (! ok) ++failures;
}

// ---- Host ----
static int dirtyMarks = 0;
static void hsMarkDirty (const clap_host_t*) { ++dirtyMarks; }
static const clap_host_state_t hostState = { hsMarkDirty };
static const void* hGetExt (const clap_host_t*, const char* id)
{
    return ! std::strcmp (id, CLAP_EXT_STATE) ? &hostState : nullptr;
}
static void hNoop (const clap_host_t*) {}
static const clap_host_t host = { CLAP_VERSION_INIT, nullptr, "clap_host_test", "TB", "", "1.0",
                                  hGetExt, hNoop, hNoop, hNoop };

// ---- Events ----
union AnyEvent { clap_event_header_t h; clap_event_note_t n; clap_event_midi_t m; };
struct InEvents
{
    std::vector<AnyEvent> ev;
    clap_input_events_t list;
    InEvents() { list.ctx = this; list.size = &sSize; list.get = &sGet; }
    static uint32_t sSize (const clap_input_events_t* l) { return (uint32_t) ((InEvents*) l->ctx)->ev.size(); }
    static const clap_event_header_t* sGet (const clap_input_events_t* l, uint32_t i) { return &((InEvents*) l->ctx)->ev[i].h; }
    void note (int key, double vel, uint32_t t)
    {
        AnyEvent a; std::memset (&a, 0, sizeof (a));
        clap_event_note_t& e = a.n;
        e.header.size = sizeof (e); e.header.time = t; e.header.space_id = CLAP_CORE_EVENT_SPACE_ID; e.header.type = CLAP_EVENT_NOTE_ON;
        e.note_id = -1; e.port_index = 0; e.channel = 9; e.key = (int16_t) key; e.velocity = vel;
        ev.push_back (a);
    }
    void midi (unsigned char s, unsigned char d1, unsigned char d2, uint32_t t)
    {
        AnyEvent a; std::memset (&a, 0, sizeof (a));
        clap_event_midi_t& e = a.m;
        e.header.size = sizeof (e); e.header.time = t; e.header.space_id = CLAP_CORE_EVENT_SPACE_ID; e.header.type = CLAP_EVENT_MIDI;
        e.port_index = 0; e.data[0] = s; e.data[1] = d1; e.data[2] = d2;
        ev.push_back (a);
    }
};
static bool outPush (const clap_output_events_t*, const clap_event_header_t*) { return true; }
static const clap_output_events_t outEvents = { nullptr, outPush };

// ---- Streams ----
struct OStream { std::string data; clap_ostream_t s; OStream() { s.ctx = this; s.write = &w; }
    static int64_t w (const clap_ostream_t* st, const void* b, uint64_t n) { ((OStream*) st->ctx)->data.append ((const char*) b, (size_t) n); return (int64_t) n; } };
struct IStream { std::string data; size_t at; size_t chunk; clap_istream_t s;
    IStream (const std::string& d, size_t c = 1000) : data (d), at (0), chunk (c) { s.ctx = this; s.read = &r; }
    static int64_t r (const clap_istream_t* st, void* b, uint64_t n)
    {
        IStream* i = (IStream*) st->ctx;
        size_t k = i->data.size() - i->at;
        if (k > n) k = (size_t) n;
        if (k > i->chunk) k = i->chunk;          // hosts may hand it over in small pieces
        std::memcpy (b, i->data.data() + i->at, k);
        i->at += k;
        return (int64_t) k;
    } };

static const clap_plugin_t* gP = nullptr;
static bool gGiveTransport = true;

// Plays `seconds` like a DAW, returns the left channel
static std::vector<float> daw (double seconds, bool playing, double& beats, double bpm, int block = 512,
                               double fs = 44100.0, InEvents* evs = nullptr)
{
    std::vector<float> out, L (block), R (block);
    float* chans[2] = { &L[0], &R[0] };
    clap_audio_buffer_t ob; std::memset (&ob, 0, sizeof (ob));
    ob.data32 = chans; ob.channel_count = 2;
    long n = (long) (seconds * fs);
    bool first = true;
    while (n > 0)
    {
        const int b = (int) (n < block ? n : block);
        clap_event_transport_t t; std::memset (&t, 0, sizeof (t));
        t.header.size = sizeof (t); t.header.space_id = CLAP_CORE_EVENT_SPACE_ID; t.header.type = CLAP_EVENT_TRANSPORT;
        t.flags = CLAP_TRANSPORT_HAS_BEATS_TIMELINE | CLAP_TRANSPORT_HAS_TEMPO | (playing ? CLAP_TRANSPORT_IS_PLAYING : 0);
        t.song_pos_beats = (clap_beattime) std::llround (beats * (double) CLAP_BEATTIME_FACTOR);
        t.tempo = bpm;
        InEvents none;
        clap_process_t pr; std::memset (&pr, 0, sizeof (pr));
        pr.frames_count = (uint32_t) b;
        pr.transport = gGiveTransport ? &t : nullptr;
        pr.audio_outputs = &ob; pr.audio_outputs_count = 1;
        pr.in_events = (first && evs) ? &evs->list : &none.list;
        pr.out_events = &outEvents;
        gP->process (gP, &pr);
        out.insert (out.end(), L.begin(), L.begin() + b);
        if (playing) beats += b * bpm / 60.0 / fs;
        n -= b;
        first = false;
    }
    return out;
}

static int firstSound (const std::vector<float>& v)
{
    for (size_t i = 0; i < v.size(); ++i) if (std::fabs (v[i]) > 1e-4f) return (int) i;
    return -1;
}
static double energy (const std::vector<float>& v) { double e = 0.0; for (size_t i = 0; i < v.size(); ++i) e += (double) v[i] * v[i]; return e; }
static double diffOf (const std::vector<float>& a, const std::vector<float>& b, size_t from = 0)
{
    double d = 0.0;
    for (size_t i = from; i < a.size() && i < b.size(); ++i) d += std::fabs (a[i] - b[i]);
    return d;
}

static void writeKits (const std::string& dir)
{
    std::string cmd = "rm -rf '" + dir + "' && mkdir -p '" + dir + "'";
    if (std::system (cmd.c_str()) != 0) return;
    std::vector<float> s (6000);
    for (int k = 0; k < kNumKits; ++k)
    {
        const std::string kd = dir + "/" + kitDef (k).folder;
        cmd = "mkdir -p '" + kd + "'";
        if (std::system (cmd.c_str()) != 0) return;
        for (int p = 0; p < kNumPads; ++p)
            for (int c = 0; c < 2; ++c)
                for (int f = 0; f < kNumFlams; ++f)
                {
                    const char* file = kitDef (k).pads[p].file[c][f];
                    if (! file) continue;
                    for (int i = 0; i < 6000; ++i)
                        s[i] = (float) (0.5 * std::sin (2.0 * M_PI * (120.0 + 30.0 * p) * i / 44100.0) * std::exp (-i / 1500.0));
                    writeWav24 ((kd + "/" + file).c_str(), &s[0], 0, 6000, 44100);
                }
    }
}

static const clap_plugin_t* makePlugin (const clap_plugin_factory_t* f, double fs = 44100.0)
{
    const clap_plugin_t* p = f->create_plugin (f, &host, "com.tonybuzzcock.tb-drum-machine");
    if (! p || ! p->init (p)) return nullptr;
    p->activate (p, fs, 1, 4096);
    p->start_processing (p);
    return p;
}
static void dropPlugin (const clap_plugin_t* p)
{
    p->stop_processing (p);
    p->deactivate (p);
    p->destroy (p);
}

int main (int argc, char** argv)
{
    if (argc < 2) { std::printf ("usage: clap_host_test plugin\n"); return 2; }
    const std::string kits = "/tmp/tbdm_clap_kits";
    writeKits (kits);
    setenv ("TBDM_KITS_DIR", kits.c_str(), 1);
    setenv ("TBDM_SUPPORT_DIR", "/tmp/tbdm_clap_support", 1);

    void* lib = dlopen (argv[1], RTLD_NOW | RTLD_LOCAL);
    if (! lib) { std::printf ("can't load %s: %s\n", argv[1], dlerror()); return 1; }
    const clap_plugin_entry_t* entry = (const clap_plugin_entry_t*) dlsym (lib, "clap_entry");
    if (! entry || ! entry->init (argv[1])) { std::printf ("no clap_entry\n"); return 1; }
    const clap_plugin_factory_t* f = (const clap_plugin_factory_t*) entry->get_factory (CLAP_PLUGIN_FACTORY_ID);

    std::printf ("Plugin\n");
    check (f && f->get_plugin_count (f) == 1, "one plugin in the factory");
    const clap_plugin_descriptor_t* d = f->get_plugin_descriptor (f, 0);
    check (d && ! std::strcmp (d->id, "com.tonybuzzcock.tb-drum-machine") && ! std::strcmp (d->name, "TB Drum Machine"),
           "id com.tonybuzzcock.tb-drum-machine, name TB Drum Machine");
    bool inst = false;
    for (const char* const* ft = d->features; ft && *ft; ++ft) inst = inst || ! std::strcmp (*ft, CLAP_PLUGIN_FEATURE_INSTRUMENT);
    check (inst, "an instrument");
    gP = makePlugin (f);
    check (gP != nullptr, "creates, inits and activates");
    if (! gP) return 1;
    const clap_plugin_audio_ports_t* ap = (const clap_plugin_audio_ports_t*) gP->get_extension (gP, CLAP_EXT_AUDIO_PORTS);
    clap_audio_port_info_t api;
    check (ap && ap->count (gP, true) == 0 && ap->count (gP, false) == 1 && ap->get (gP, 0, false, &api) && api.channel_count == 2,
           "no audio inputs, one stereo output");
    const clap_plugin_note_ports_t* np = (const clap_plugin_note_ports_t*) gP->get_extension (gP, CLAP_EXT_NOTE_PORTS);
    clap_note_port_info_t npi;
    check (np && np->count (gP, true) == 1 && np->get (gP, 0, true, &npi) && (npi.supported_dialects & CLAP_NOTE_DIALECT_MIDI),
           "one note input (CLAP notes and MIDI)");
    const clap_plugin_latency_t* lat = (const clap_plugin_latency_t*) gP->get_extension (gP, CLAP_EXT_LATENCY);
    check (lat && lat->get (gP) == 0, "no latency");

    std::printf ("Following the DAW\n");
    double beats = 0.0;
    std::vector<float> a = daw (1.0, false, beats, 120.0);
    check (energy (a) == 0.0, "DAW stopped, no notes: silence");
    beats = 0.0;
    a = daw (2.0, true, beats, 120.0);
    check (firstSound (a) >= 0 && firstSound (a) < 4 && energy (a) > 1.0, "DAW plays: the demo groove starts on bar 1, at once");
    daw (0.3, false, beats, 120.0);
    std::vector<float> s2 = daw (1.0, false, beats, 120.0);
    check (energy (s2) < 1e-6, "DAW stops: the groove stops");
    beats = 0.0;
    std::vector<float> b1 = daw (1.0, true, beats, 120.0);
    daw (0.5, false, beats, 120.0);
    beats = 0.0;
    std::vector<float> b2 = daw (1.0, true, beats, 120.0);
    check (diffOf (b1, b2) < 1e-3, "playing bar 1 again sounds exactly the same");
    // a loop: bar 2 locates back to bar 1 without stopping
    beats = 0.0;
    std::vector<float> l1 = daw (1.0, true, beats, 120.0);
    daw (0.9, true, beats, 120.0);
    beats = 0.0;
    std::vector<float> l2 = daw (1.0, true, beats, 120.0);
    check (diffOf (l1, l2, 8000) < 1e-3, "a DAW loop back to bar 1 plays bar 1 again, in step (past the old hits' tails)");
    daw (0.5, false, beats, 120.0);

    std::printf ("Notes\n");
    {
        InEvents ev;
        ev.note (36, 100.0 / 127.0, 300);
        double bt = 0.0;
        std::vector<float> m = daw (0.2, false, bt, 120.0, 512, 44100.0, &ev);
        const int at = firstSound (m);
        char msg[128];
        std::snprintf (msg, sizeof (msg), "a CLAP note (kick 36) plays at its sample (at %d, sent at 300)", at);
        check (at >= 300 && at <= 302, msg);
    }
    {
        InEvents ev;
        ev.midi (0x99, 38, 127, 100);
        double bt = 0.0;
        std::vector<float> m = daw (0.2, false, bt, 120.0, 512, 44100.0, &ev);
        check (firstSound (m) >= 100 && firstSound (m) <= 102, "a MIDI note (snare 38, channel 10) plays at its sample");
    }
    {
        InEvents ev;
        ev.midi (0x89, 38, 0, 0);       // Note Off
        double bt = 0.0;
        std::vector<float> m = daw (0.2, false, bt, 120.0, 512, 44100.0, &ev);
        check (energy (m) < 1e-6, "Note Offs do nothing");
    }

    std::printf ("State\n");
    const clap_plugin_state_t* st = (const clap_plugin_state_t*) gP->get_extension (gP, CLAP_EXT_STATE);
    OStream os;
    check (st && st->save (gP, &os.s) && os.data.compare (0, 15, "TB Drum Machine") == 0, "state is the app's session text");
    check (os.data.find ("707 GROOVE") != std::string::npos && os.data.find ("\nsync 1\n") != std::string::npos,
           "with the demo patterns, SYNC at HOST");
    {
        const clap_plugin_t* second = makePlugin (f);
        const clap_plugin_state_t* st2 = (const clap_plugin_state_t*) second->get_extension (second, CLAP_EXT_STATE);
        std::string edited = os.data;
        size_t k;
        while ((k = edited.find ("707 GROOVE")) != std::string::npos) edited.replace (k, 10, "EDITED  GR");
        IStream is1 (edited, 7);
        check (st2->load (second, &is1.s), "loads a state handed over in 7-byte pieces");
        OStream o2;
        st2->save (second, &o2.s);
        check (o2.data.find ("EDITED  GR") != std::string::npos, "...and saves it back");
        IStream is2 (os.data);
        st2->load (second, &is2.s);
        const clap_plugin_t* keep = gP;
        gP = second;
        beats = 0.0;
        std::vector<float> c1 = daw (1.0, true, beats, 120.0);
        daw (0.3, false, beats, 120.0);
        check (diffOf (c1, b1) < 1e-3, "a second instance opened from the state plays exactly the same");
        IStream junk ("not a session");
        check (! st2->load (second, &junk.s), "a foreign state is refused");
        gP = keep;
        dropPlugin (second);
    }

    std::printf ("Odd hosts\n");
    gGiveTransport = false;
    beats = 0.0;
    a = daw (0.5, true, beats, 120.0);
    check (energy (a) == 0.0, "no transport from the host: the sequencer waits");
    gGiveTransport = true;
    gP->stop_processing (gP);
    gP->deactivate (gP);
    gP->activate (gP, 96000.0, 1, 4096);
    gP->start_processing (gP);
    beats = 0.0;
    a = daw (1.0, true, beats, 120.0, 37, 96000.0);
    bool fine = true;
    for (size_t i = 0; i < a.size(); ++i) fine = fine && a[i] == a[i] && std::fabs (a[i]) < 4.0f
                                                && (a[i] == 0.0f || std::fabs (a[i]) >= 1e-30f);
    check (fine && energy (a) > 0.5, "96 kHz, odd 37-sample blocks: plays, nothing out of range or subnormal");
    daw (0.5, false, beats, 120.0, 512, 96000.0);

    dropPlugin (gP);
    entry->deinit();
    dlclose (lib);
    if (std::system ("rm -rf /tmp/tbdm_clap_kits /tmp/tbdm_clap_support") != 0) {}
    std::printf (failures ? "\n%d FAILED\n" : "\nAll CLAP host tests passed\n", failures);
    return failures ? 1 : 0;
}
