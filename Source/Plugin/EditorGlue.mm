// EditorGlue.mm: puts the TB Drum Machine panel into the host's editor view,
// at the size the host asks for (the panel scales). macOS 11 and later;
// manual retain/release.

#import <Cocoa/Cocoa.h>
#import "MainView.h"
#include "AppCore.h"
#include "Editor.h"

// Tells the host when the panel changed the session, so it offers to save
@interface TBDrumMachine2026DirtyWatch : NSObject
{
@public
    AppCore* core;
    NSTimer* timer;
}
- (void) tick: (NSTimer*) t;
@end

@implementation TBDrumMachine2026DirtyWatch
- (void) tick: (NSTimer*) t
{
    (void) t;
    if (core && core->dirty && core->dirtyHook)
    {
        core->dirty = false;
        core->dirtyHook (core->dirtyCtx);
    }
}
@end

struct EditorHandle
{
    TBDrumMachine2026View* view;
    TBDrumMachine2026DirtyWatch* watch;
};

void* editorOpen (void* parent, AppCore* core, int w, int h)
{
    if (! parent || ! core || w <= 0 || h <= 0) return 0;
    NSAutoreleasePool* pool = [[NSAutoreleasePool alloc] init];
    EditorHandle* e = new EditorHandle();
    e->view = [[TBDrumMachine2026View alloc] initWithFrame: NSMakeRect (0, 0, w, h) core: core];
    [e->view setFrameSize: NSMakeSize (w, h)];
    [e->view setPage: core->page];
    [(NSView*) parent addSubview: e->view];
    e->watch = [[TBDrumMachine2026DirtyWatch alloc] init];
    e->watch->core = core;
    e->watch->timer = [[NSTimer timerWithTimeInterval: 0.5 target: e->watch selector: @selector (tick:) userInfo: nil repeats: YES] retain];
    [[NSRunLoop currentRunLoop] addTimer: e->watch->timer forMode: NSRunLoopCommonModes];
    [pool drain];
    return e;
}

void editorClose (void* editor)
{
    if (! editor) return;
    NSAutoreleasePool* pool = [[NSAutoreleasePool alloc] init];
    EditorHandle* e = (EditorHandle*) editor;
    [e->watch tick: nil];                         // pass on a last change
    [e->watch->timer invalidate];
    [e->watch->timer release];
    e->watch->core = 0;
    [e->watch release];
    if (e->view->core) e->view->core->page = [e->view page];
    [e->view shutdown];
    [e->view removeFromSuperview];
    [e->view release];
    delete e;
    [pool drain];
}

void editorSetSize (void* editor, int w, int h)
{
    if (! editor || w <= 0 || h <= 0) return;
    EditorHandle* e = (EditorHandle*) editor;
    [e->view setFrameSize: NSMakeSize (w, h)];
    [e->view setNeedsDisplay: YES];
}

int editorPage (void* editor)
{
    return editor ? [((EditorHandle*) editor)->view page] : 0;
}

void editorRefresh (void* editor, int page)
{
    if (! editor) return;
    NSAutoreleasePool* pool = [[NSAutoreleasePool alloc] init];
    EditorHandle* e = (EditorHandle*) editor;
    [e->view refreshAll];
    [e->view setPage: page];
    [pool drain];
}
