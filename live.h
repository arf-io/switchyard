#ifndef SWITCHYARD_LIVE_H
#define SWITCHYARD_LIVE_H
#include "visuals.h"
#include <nocturne/controls.h>
#include <json-glib/json-glib.h>

typedef struct {
    NtTree *tree; Visuals *visuals; NtControlStyle style;
    NtNodeId score, stream, foot, writer, prompt_label, actions[7], channels[8];
    NtEditor *draft;
    NtControlStyle navigation;
    const char *draft_op;
    NtDispatchPolicy policy;
    JsonObject *state,*display;
    int stream_first, tools_x;
    char *pressed_action,*pressed_instance;
    gchar **lines, *local_notice, *attach_target, *draft_target;
    gboolean typing, attach, ready, dirty;
    guint watch, width;
    struct {char pane[32]; int first, start, end;} hit[3];
    int channel;
    NtResult error;
} Live;
NtResult live_build(Live *live,NtTree *tree,NtNodeId root,Visuals *visuals,NtControlStyle style,
                    const char *repo,const char *agent,const char *model);
NtResult live_key(Live *live,guint key);
NtResult live_intent(Live *live,NtNodeId id,NtControlEvent ev);
void live_resize(Live *live);
void live_scroll(Live *live,int lines);
void live_dispose(Live *live);
#endif
