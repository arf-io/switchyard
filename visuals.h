#ifndef SWITCHYARD_VISUALS_H
#define SWITCHYARD_VISUALS_H
#include <glib.h>
#include <nocturne/component.h>
#include <nocturne/animation.h>
#include <nocturne/surface.h>

typedef struct {
    NtPlayback clock;
    NtSpring cursor;
    NtRgba spectrum[360];
    NtTimeUs time, last_frame, changed, sent;
    double accent;
    const char *sender, *recipient;
    NtFrame *outgoing;
    guint view, selected;
    gboolean initialized, returning;
    const char *agent, *peer, *word;
    const char *section;
} Visuals;

NtResult visuals_init(Visuals *v);
NtResult visuals_select(Visuals *v, const NtTree *tree, guint view, gboolean fleet,
                        guint selected, const char *agent, const char *section);
gboolean visuals_tick(Visuals *v, NtTimeUs now);
void visuals_toggle(Visuals *v);
NtResult visuals_field(void *user, NtPaintContext *paint, NtCellSize size);
NtResult visuals_title(void *user, NtPaintContext *paint, NtCellSize size);
NtResult visuals_cursor(void *user, NtPaintContext *paint, NtCellSize size);
NtResult visuals_roster_ink(void *user, NtPaintCell *cell, bool *keep);
NtResult visuals_transition(void *user, NtFrame *frame, NtTimeUs now, NtMotionPolicy motion);
#endif
