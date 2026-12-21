// panel_test.mm
// Opens TB Drum Machine's panel offscreen through the CLAP GUI extension, the
// way a host does, drives it with synthetic mouse events while the "DAW" plays,
// checks the session the host would save, resizing, exports, and writes
// screenshots. macOS only.
//   panel_test "TB Drum Machine.clap/Contents/MacOS/TB Drum Machine" <png dir>

#import <Cocoa/Cocoa.h>
#import "../Source/Plugin/MainView.h"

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

static int dirtyMarks = 0;
static void hsMarkDirty (const clap_host_t*) { ++dirtyMarks; }
static const clap_host_state_t hostState = { hsMarkDirty };
static const void* hGetExt (const clap_host_t*, const char* id) { return ! std::strcmp (id, CLAP_EXT_STATE) ? &hostState : nullptr; }
static void hNoop (const clap_host_t*) {}
static const clap_host_t host = { CLAP_VERSION_INIT, nullptr, "panel_test", "TB", "", "1.0", hGetExt, hNoop, hNoop, hNoop };

struct OStream { std::string data; clap_ostream_t s; OStream() { s.ctx = this; s.write = &w; }
    static int64_t w (const clap_ostream_t* st, const void* b, uint64_t n) { ((OStream*) st->ctx)->data.append ((const char*) b, (size_t) n); return (int64_t) n; } };
struct IStream { std::string data; size_t at; clap_istream_t s; IStream (const std::string& d) : data (d), at (0) { s.ctx = this; s.read = &r; }
    static int64_t r (const clap_istream_t* st, void* b, uint64_t n)
    { IStream* i = (IStream*) st->ctx; size_t k = i->data.size() - i->at; if (k > n) k = (size_t) n; std::memcpy (b, i->data.data() + i->at, k); i->at += k; return (int64_t) k; } };

static const clap_plugin_t* gP = nullptr;
static const clap_plugin_state_t* gState = nullptr;
static std::string stateOf() { OStream o; gState->save (gP, &o.s); return o.data; }

static bool outPush (const clap_output_events_t*, const clap_event_header_t*) { return true; }
static const clap_output_events_t outEvents = { nullptr, outPush };
static uint32_t inSize (const clap_input_events_t*) { return 0; }
static const clap_event_header_t* inGet (const clap_input_events_t*, uint32_t) { return nullptr; }
static const clap_input_events_t inEvents = { nullptr, inSize, inGet };

static double play (double beats, double bpm, double seconds, bool playing = true)
{
    std::vector<float> L (512), R (512);
    float* chans[2] = { &L[0], &R[0] };
    clap_audio_buffer_t ob; std::memset (&ob, 0, sizeof (ob));
    ob.data32 = chans; ob.channel_count = 2;
    long n = (long) (seconds * 44100.0);
    while (n > 0)
    {
        const int b = (int) (n < 512 ? n : 512);
        clap_event_transport_t t; std::memset (&t, 0, sizeof (t));
        t.header.size = sizeof (t); t.header.type = CLAP_EVENT_TRANSPORT;
        t.flags = CLAP_TRANSPORT_HAS_BEATS_TIMELINE | CLAP_TRANSPORT_HAS_TEMPO | (playing ? CLAP_TRANSPORT_IS_PLAYING : 0);
        t.song_pos_beats = (clap_beattime) std::llround (beats * (double) CLAP_BEATTIME_FACTOR);
        t.tempo = bpm;
        clap_process_t pr; std::memset (&pr, 0, sizeof (pr));
        pr.frames_count = (uint32_t) b; pr.transport = &t;
        pr.audio_outputs = &ob; pr.audio_outputs_count = 1;
        pr.in_events = &inEvents; pr.out_events = &outEvents;
        gP->process (gP, &pr);
        if (playing) beats += b * bpm / 60.0 / 44100.0;
        n -= b;
    }
    return beats;
}

static void shot (NSView* v, const std::string& path)
{
    [v display];
    const NSRect b = [v bounds];
    NSBitmapImageRep* rep = [v bitmapImageRepForCachingDisplayInRect: b];
    [v cacheDisplayInRect: b toBitmapImageRep: rep];
    NSData* png = [rep representationUsingType: NSPNGFileType properties: [NSDictionary dictionary]];
    [png writeToFile: [NSString stringWithUTF8String: path.c_str()] atomically: YES];
    std::printf ("  wrote %s (%lu bytes)\n", path.c_str(), (unsigned long) [png length]);
}

static void mouse (NSWindow* w, NSView* v, NSEventType type, NSPoint p)
{
    const NSPoint wp = [v convertPoint: p toView: nil];
    NSEvent* e = [NSEvent mouseEventWithType: type location: wp modifierFlags: 0 timestamp: 0
                                windowNumber: [w windowNumber] context: nil eventNumber: 0
                                  clickCount: 1 pressure: 1.0f];
    if (type == NSLeftMouseDown) [v mouseDown: e];
    else [v mouseUp: e];
}
static void click (NSWindow* w, NSView* v, NSRect r)
{
    const NSPoint p = NSMakePoint (NSMidX (r), NSMidY (r));
    mouse (w, v, NSLeftMouseDown, p);
    mouse (w, v, NSLeftMouseUp, p);
}
static void pump (double secs) { [[NSRunLoop currentRunLoop] runUntilDate: [NSDate dateWithTimeIntervalSinceNow: secs]]; }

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


int main (int argc, char** argv)
{
    if (argc < 3) { std::printf ("usage: %s <plugin binary> <png dir>\n", argv[0]); return 2; }
    setvbuf (stdout, 0, _IONBF, 0);
    NSAutoreleasePool* pool = [[NSAutoreleasePool alloc] init];
    [NSApplication sharedApplication];
    const std::string dir = argv[2];
    const std::string kits = dir + "/test_kits", exp = dir + "/test_exports";
    writeKits (kits);
    if (std::system (("rm -rf '" + exp + "' && mkdir -p '" + exp + "'").c_str()) != 0) {}
    setenv ("TBDM_KITS_DIR", kits.c_str(), 1);
    setenv ("TBDM_SUPPORT_DIR", (dir + "/test_support").c_str(), 1);
    setenv ("TBDM_TEST_EXPORT_DIR", exp.c_str(), 1);

    void* lib = dlopen (argv[1], RTLD_NOW | RTLD_LOCAL);
    if (! lib) { std::printf ("dlopen failed: %s\n", dlerror()); return 1; }
    const clap_plugin_entry_t* entry = (const clap_plugin_entry_t*) dlsym (lib, "clap_entry");
    if (! entry || ! entry->init (argv[1])) { std::printf ("no clap_entry\n"); return 1; }
    const clap_plugin_factory_t* f = (const clap_plugin_factory_t*) entry->get_factory (CLAP_PLUGIN_FACTORY_ID);
    gP = f->create_plugin (f, &host, "com.tonybuzzcock.tb-drum-machine");
    gP->init (gP);
    gP->activate (gP, 44100.0, 1, 4096);
    gP->start_processing (gP);
    gState = (const clap_plugin_state_t*) gP->get_extension (gP, CLAP_EXT_STATE);
    const clap_plugin_gui_t* gui = (const clap_plugin_gui_t*) gP->get_extension (gP, CLAP_EXT_GUI);

    std::printf ("Panel\n");
    check (gui && gui->is_api_supported (gP, CLAP_WINDOW_API_COCOA, false), "Cocoa GUI");
    check (gui->create (gP, CLAP_WINDOW_API_COCOA, false), "GUI created");
    uint32_t W = 0, H = 0;
    gui->get_size (gP, &W, &H);
    char msg[160];
    std::snprintf (msg, sizeof (msg), "opens at 80%% of the app's panel, so it fits a MacBook screen (%u x %u)", W, H);
    check (W == 1194 && H == 662, msg);
    clap_gui_resize_hints_t hints;
    check (gui->can_resize (gP) && gui->get_resize_hints (gP, &hints) && hints.preserve_aspect_ratio
           && hints.aspect_ratio_width == 1492 && hints.aspect_ratio_height == 828, "resizable, keeping its proportions");
    uint32_t aw = 3000, ah = 400;
    gui->adjust_size (gP, &aw, &ah);
    check (aw == 746 && ah == 414, "a size too wide is fitted to the proportions (and not under 50%)");

    NSWindow* win = [[NSWindow alloc] initWithContentRect: NSMakeRect (0, 0, W, H) styleMask: NSBorderlessWindowMask
                                                  backing: NSBackingStoreBuffered defer: NO];
    NSView* content = [win contentView];
    clap_window_t cw; cw.api = CLAP_WINDOW_API_COCOA; cw.cocoa = content;
    check (gui->set_parent (gP, &cw) && [[content subviews] count] == 1, "panel opens in the host's view");
    gui->show (gP);
    TBDrumMachine2026View* v = (TBDrumMachine2026View*) [[content subviews] objectAtIndex: 0];
    check (std::fabs ([v bounds].size.width - kViewWidth) < 0.5 && std::fabs ([v frame].size.width - W) < 0.5, "the panel draws scaled to the view");
    pump (0.1);
    shot (v, dir + "/plugin_pads.png");

    click (win, v, [v rectForPlay]);
    check (std::strstr ([v readoutText], "HOST") != 0, "SYNC at HOST: PLAY says to start from the DAW");
    const std::string before = stateOf();
    check (before.find ("\nsync 1\n") != std::string::npos, "the host's saved session has SYNC at HOST");

    click (win, v, [v rectForTab: 1]);
    check ([v page] == kPageSteps, "STEPS page");
    dirtyMarks = 0;
    click (win, v, [v rectForStep: 3 row: 1]);
    const std::string after = stateOf();
    check (! after.empty() && after != before, "clicking a step changes the session the host saves");
    pump (0.7);
    check (dirtyMarks > 0, "the host is told the session changed (so it offers to save)");

    double beats = play (0.0, 112.0, 1.3);
    pump (0.15);
    shot (v, dir + "/plugin_steps_playing.png");
    play (beats, 112.0, 0.1, false);

    click (win, v, [v rectForTab: 2]);
    pump (0.05);
    shot (v, dir + "/plugin_mixer.png");

    // the host drags the window bigger: full size
    check (gui->set_size (gP, 1492, 828), "the host resizes it to full size");
    [win setContentSize: NSMakeSize (1492, 828)];
    check (std::fabs ([v frame].size.width - 1492.0) < 0.5 && std::fabs ([v bounds].size.width - kViewWidth) < 0.5, "...and the panel follows");
    click (win, v, [v rectForTab: 3]);
    pump (0.05);
    shot (v, dir + "/plugin_song_full_size.png");

    [v exportMidi: nil];
    [v exportWav: nil];
    FILE* m1 = std::fopen ((exp + "/pattern.mid").c_str(), "rb");
    FILE* m2 = std::fopen ((exp + "/song.mid").c_str(), "rb");
    check (m1 || m2, "EXPORT MIDI writes the MIDI file");
    if (m1) std::fclose (m1);
    if (m2) std::fclose (m2);
    FILE* w1 = std::fopen ((exp + "/pattern.wav").c_str(), "rb");
    FILE* w2 = std::fopen ((exp + "/song.wav").c_str(), "rb");
    check (w1 || w2, "EXPORT AUDIO writes the mix");
    if (w1) std::fclose (w1);
    if (w2) std::fclose (w2);

    // closing and reopening keeps the page and the size
    gui->destroy (gP);
    check ([[content subviews] count] == 0, "panel closes");
    check (stateOf().find ("\npage 3\n") != std::string::npos, "the page (SONG) is kept in the host's session");
    gui->create (gP, CLAP_WINDOW_API_COCOA, false);
    gui->get_size (gP, &W, &H);
    check (W == 1492 && H == 828, "reopens at the size it was left");
    gui->set_parent (gP, &cw);
    v = (TBDrumMachine2026View*) [[content subviews] objectAtIndex: 0];
    check ([v page] == kPageSong, "reopened on the page it was left on (SONG)");

    IStream is (before);
    check (gState->load (gP, &is.s), "host loads a session with the panel open");
    check ([v page] == kPagePads, "...and the panel shows it");
    pump (0.05);
    shot (v, dir + "/plugin_reloaded.png");
    gui->destroy (gP);

    gP->stop_processing (gP);
    gP->deactivate (gP);
    gP->destroy (gP);
    entry->deinit();
    [win release];
    [pool drain];
    pool = [[NSAutoreleasePool alloc] init];
    pump (0.05);
    [pool drain];
    std::printf (failures ? "\n%d FAILED\n" : "\nAll panel tests passed\n", failures);
    return failures ? 1 : 0;
}
