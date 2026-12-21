// Editor.h: the plugin's panel (the app's MainView) in the host's editor
// view. Implemented in EditorGlue.mm (Mac only). The panel scales to any size
// in the panel's own proportions (1492 x 828 at full size).

#ifndef TBDM_EDITOR_H
#define TBDM_EDITOR_H

struct AppCore;

#if defined(__APPLE__)
void* editorOpen (void* parentNSView, AppCore* core, int width, int height);
void editorClose (void* editor);
void editorSetSize (void* editor, int width, int height);
int editorPage (void* editor);
void editorRefresh (void* editor, int page);    // after the host loads a session
#endif

#endif
