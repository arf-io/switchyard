#include "visuals.h"
#include <math.h>
#include <nocturne/color.h>
#include <nocturne/text.h>
#include <string.h>

#define CHECK(expr) do { NtResult rc = (expr); if (rc != NT_RESULT_OK) return rc; } while (0)
static const guint dot[4][2] = {{1,8},{2,16},{4,32},{64,128}};
static const NtRgba clear = {0};
enum { SLIDE_US = 320000 };

static NtRgba ink(const Visuals *v, int column)
{
    int hue = (180 + (guint)round(52 * v->accent) + column * 4 + v->time / 90000) % 360;
    return v->spectrum[hue];
}

static NtResult dots(NtPaintContext *p, int x, int y, guint bits, NtCellStyle style)
{
    char glyph[6];
    int len = g_unichar_to_utf8(0x2800 + bits, glyph);
    return nt_paint_glyph(p, (NtCellPoint){x,y}, (NtByteView){glyph,len}, 1, style);
}

NtResult visuals_init(Visuals *v)
{
    nt_playback_init(&v->clock, g_get_monotonic_time());
    nt_spring_init(&v->cursor, (NtSpringTuning){64000, .015, .1}, 0, 0, 0, 0);
    for (int i = 0; i < 360; ++i) {
        NtColor color = {.space=NT_COLOR_OKLCH, .channel={.85,.125,i}, .alpha=1};
        CHECK(nt_color_to_rgba(color, NT_GAMUT_REDUCE_CHROMA, &v->spectrum[i]));
    }
    return NT_RESULT_OK;
}

static void forget_frame(Visuals *v)
{
    nt_frame_destroy(v->outgoing);
    v->outgoing = NULL;
}

NtResult visuals_select(Visuals *v, const NtTree *tree, guint view, gboolean fleet,
                        guint selected, const char *agent, const char *section)
{
    if (v->initialized && view != v->view) {
        forget_frame(v);
        const NtFrame *frame = nt_tree_frame(tree);
        if (frame && v->clock.state == NT_PLAYING) {
            NtCellSize size = nt_frame_size(frame);
            if (size.rows && size.columns) {
                NtSurfaceView surface;
                CHECK(nt_frame_create(NULL, size, &v->outgoing));
                CHECK(nt_surface_root(v->outgoing, &surface));
                NtSurfaceLayer layer = {.source=frame, .region={{0,0},size}, .opacity=1};
                CHECK(nt_surface_compose(&surface, &layer, 1));
                /* Empty source cells carry only a background. Give them a space
                 * on the sliding sheet so incoming letters cannot shine through
                 * the whitespace of an outgoing filename or review request. */
                for (guint y=5; y+1<size.rows; ++y) for (guint x=0; x<size.columns; ++x) {
                    NtCellPoint at={x,y};
                    NtCellView cell;
                    CHECK(nt_frame_cell(frame,at,&cell));
                    if (!cell.glyph.count && !cell.glyph_columns) {
                        NtCellStyle paper={cell.style.background,cell.style.background};
                        paper.foreground.alpha=255;
                        CHECK(nt_surface_glyph(&surface,at,(NtByteView){" ",1},1,paper,0));
                    }
                }
                v->changed = v->time;
                v->returning = fleet;
            }
        }
    }
    if (selected != v->selected || !v->initialized) {
        nt_spring_retarget(&v->cursor, v->time, selected,
                           v->clock.state == NT_PAUSED ? NT_RETARGET_SETTLE : NT_RETARGET_KEEP_VELOCITY);
    }
    if(v->clock.state==NT_PAUSED) v->accent=selected;
    v->initialized = TRUE;
    v->view = view;
    v->selected = selected;
    v->section = section;
    v->agent = agent;
    return NT_RESULT_OK;
}

gboolean visuals_tick(Visuals *v, NtTimeUs now)
{
    if (v->clock.state != NT_PLAYING) return FALSE;
    nt_playback_elapsed(&v->clock, now, &v->time);
    NtSpringSample sample;
    nt_spring_sample(&v->cursor, v->time, false, &sample);
    v->accent=MAX(0.,sample.value);
    if (v->sender && v->time-v->sent>=950000) v->sender=NULL;
    guint cadence = v->sender || v->outgoing || sample.phase == NT_RUNNING ? 30000 : 95000;
    if (v->time - v->last_frame < cadence) return FALSE;
    v->last_frame = v->time;
    return TRUE;
}

void visuals_toggle(Visuals *v)
{
    NtTimeUs now = g_get_monotonic_time();
    if (v->clock.state == NT_PLAYING) {
        nt_playback_pause(&v->clock, now);
        nt_playback_elapsed(&v->clock, now, &v->time);
        nt_spring_retarget(&v->cursor, v->time, v->selected, NT_RETARGET_SETTLE);
        forget_frame(v);
        v->accent=v->selected;
        v->sender=NULL;
    } else nt_playback_resume(&v->clock, now);
}

/* Several connected strands cross one another. Sample each strand in subcells
 * so resizing changes the composition without cutting the lines into dashes. */
NtResult visuals_field(void *user, NtPaintContext *p, NtCellSize size)
{
    Visuals *v = user;
    double t = v->time / 1e6;
    for (guint x = 0; x < size.columns; ++x) {
        double strands[2][5], crest = 0;
        for (int dx = 0; dx < 2; ++dx) {
            double u = (x + dx * .5) / MAX(1u,size.columns);
            double wave = .50 + .27*cos(5.7*u + .17*t) + .105*sin(10*u - .12*t);
            double spread = .045 + .04*cos(8*u - .14*t);
            for (int n = 0; n < 5; ++n)
                strands[dx][n] = (wave + (n-2)*spread) * size.rows*4;
            crest += wave * .5;
        }
        double side = (double)x / MAX(1u,size.columns);
        for (guint y = 0; y < size.rows; ++y) {
            double d = ((y+.5)/size.rows-crest) * 4.8;
            double glow = 1/(1+d*d*3);
            NtRgba base = {(guint8)(9+glow*(12+30*side)),(guint8)(13+glow*(23-13*side)),
                           (guint8)(27+glow*(19+31*side)),255};
            guint bits = 0;
            for (int dx = 0; dx < 2; ++dx) for (int n = 0; n < 5; ++n) {
                int sub = (int)floor(strands[dx][n]) - (int)y*4;
                if (sub >= 0 && sub < 4) bits |= dot[sub][dx];
            }
            if (bits) {
                NtRgba thread = {(guint8)(42+63*side),(guint8)(101-44*side),132,255};
                CHECK(dots(p,x,y,bits,(NtCellStyle){thread,base}));
            } else CHECK(nt_paint_fill(p,(NtCellRect){{x,y},{1,1}},base));
        }
    }
    if (size.columns && size.rows) {
        /* Two depths drift across the same view at different speeds. Fixed seeds
         * keep each star recognizable between frames and after a resize. */
        for (guint i=0; i<32; ++i) {
            guint seed=(i+1)*2654435761u;
            double u=fmod((seed >> 12)/1048576.0 + t*(i%3+1)*.0018,1.);
            double h=((seed ^ (seed >> 11))*2246822519u >> 12)/1048576.0;
            int px=(int)(u*size.columns*2), py=(int)(h*size.rows*4);
            NtRgba color=i%5 ? (NtRgba){64,84,115,255} : (NtRgba){108,131,161,255};
            CHECK(dots(p,px/2,py/4,dot[py%4][px%2],(NtCellStyle){color,clear}));
        }
    }
    return NT_RESULT_OK;
}

static NtResult caption(Visuals *v, NtPaintContext *p, int x, int y, int width, const char *s)
{
    NtGraphemeIterator it;
    CHECK(nt_grapheme_iterator_init(&it,(NtByteView){s,strlen(s)}));
    while (x<width) {
        NtByteSpan span;
        bool more;
        CHECK(nt_grapheme_iterator_next(&it,&span,&more));
        if (!more) break;
        NtByteView glyph={s+span.begin,span.end-span.begin};
        NtGlyphMetrics m;
        CHECK(nt_glyph_measure(glyph,(NtWidthPolicy){NT_WIDTH_ONE,NT_WIDTH_TWO},&m));
        if (!m.columns || x+m.columns>width) break;
        CHECK(nt_paint_glyph(p,(NtCellPoint){x,y},glyph,m.columns,(NtCellStyle){ink(v,x),clear}));
        x+=m.columns;
    }
    return NT_RESULT_OK;
}

/* The two-row ligature is a 29 x 7 pixel wordmark on a braille grid. */
NtResult visuals_title(void *user, NtPaintContext *p, NtCellSize size)
{
    Visuals *v=user;
    static const guint font[26][7]={
        ['A'-'A']={14,17,17,31,17,17,17}, ['D'-'A']={30,17,17,17,17,17,30},
        ['E'-'A']={31,16,16,30,16,16,31}, ['F'-'A']={31,16,16,30,16,16,16},
        ['I'-'A']={31,4,4,4,4,4,31}, ['L'-'A']={16,16,16,16,16,16,31},
        ['R'-'A']={30,17,17,30,20,18,17}, ['S'-'A']={15,16,16,14,1,1,30},
        ['V'-'A']={17,17,17,17,17,10,4}, ['T'-'A']={31,4,4,4,4,4,4}
    };
    int letters=(int)strlen(v->word);
    for (int x=0; x<letters*3 && x+1<(int)size.columns; ++x) {
        for (int y=0; y<2 && y<(int)size.rows; ++y) {
            guint mask=0;
            for(int dx=0;dx<2;dx++) for(int dy=0;dy<4;dy++) {
                int px=x*2+dx, py=y*4+dy;
                if (py<7 && px%6<5 && (font[v->word[px/6]-'A'][py] & (16u >> (px%6)))) mask |= dot[dy][dx];
            }
            if (mask) CHECK(dots(p,x+1,y,mask,(NtCellStyle){ink(v,x),clear}));
        }
    }
    if (size.rows) CHECK(caption(v,p,19,0,size.columns,"S W I T C H Y A R D"));
    if (size.rows>1) CHECK(caption(v,p,19,1,size.columns,v->section));
    if (size.columns>=56 && size.rows>1 && v->agent) {
        gboolean sending=v->sender!=NULL;
        const char *left=sending?v->sender:v->agent;
        const char *right=sending?v->recipient:v->peer;
        int x=MAX(40,(int)size.columns-26);
        CHECK(caption(v,p,x,0,size.columns,sending?"REVIEW HANDOFF":right?"SHARED PATH":"SELECTED BRANCH"));
        if (!right) return caption(v,p,x,1,size.columns,left);
        int start=x+MIN(8,(int)g_utf8_strlen(left,-1))+1;
        int end=MAX(start+2,(int)size.columns-10);
        CHECK(caption(v,p,x,1,start-1,left));
        CHECK(caption(v,p,end+2,1,size.columns,right));
        double travel=0;
        if(sending) nt_ease(NT_SMOOTH,MIN(1.,(v->time-v->sent)/720000.),&travel);
        int packet=start+(int)round((end-start)*travel);
        for(int col=start;col<=end && col<(int)size.columns;++col) {
            guint mark=dot[1][0]|dot[1][1];
            if(col==start||col==end) mark|=dot[0][0]|dot[2][0];
            NtRgba wire={95,126,163,255};
            if(sending&&abs(col-packet)<=1) {
                wire=ink(v,col);
                if(col==packet) mark=0x3f;
            }
            CHECK(dots(p,col,1,mark,(NtCellStyle){wire,clear}));
        }
    }
    return NT_RESULT_OK;
}

NtResult visuals_roster_ink(void *user, NtPaintCell *cell, bool *keep)
{
    Visuals *v=user;
    if (cell->lead.x < 3) { *keep=false; return NT_RESULT_OK; }
    if (cell->assigned.rows && cell->lead.y == (int)MIN(v->selected,cell->assigned.rows-1))
        cell->style.foreground=ink(v,cell->lead.x);
    return NT_RESULT_OK;
}

NtResult visuals_cursor(void *user, NtPaintContext *p, NtCellSize size)
{
    Visuals *v=user;
    if (size.columns<2 || !size.rows) return NT_RESULT_OK;
    NtSpringSample cursor;
    nt_spring_sample(&v->cursor,v->time,v->clock.state==NT_PAUSED,&cursor);
    int first=MAX(0,(int)v->selected-(int)size.rows+1);
    int center=(int)lround(4*CLAMP(cursor.value-first,0.,(double)size.rows-1))+2;
    for (guint y=0;y<size.rows;++y) {
        guint mask=0;
        for(int dy=0;dy<4;dy++) {
            int distance=abs((int)y*4+dy-center);
            if(distance<=1) mask|=dot[dy][0];
            if(!distance) mask|=dot[dy][1];
        }
        if(mask) CHECK(dots(p,1,y,mask,(NtCellStyle){ink(v,1),clear}));
    }
    return NT_RESULT_OK;
}

NtResult visuals_transition(void *user, NtFrame *frame, NtTimeUs now, NtMotionPolicy motion)
{
    (void)now;
    Visuals *v=user;
    if (!v->outgoing) return NT_RESULT_OK;
    NtCellSize size=nt_frame_size(frame), old=nt_frame_size(v->outgoing);
    guint64 age=v->time-v->changed;
    if (age>=SLIDE_US || motion!=NT_MOTION_FULL || size.rows!=old.rows ||
        size.columns!=old.columns || size.rows<=6) {
        forget_frame(v);
        return NT_RESULT_OK;
    }
    double p;
    nt_ease(NT_SMOOTHER,(double)age/SLIDE_US,&p);
    guint revealed=(guint)round(p*size.columns);
    if(revealed==size.columns) return NT_RESULT_OK;
    int shift=(int)round(4*p);
    guint w=size.columns-revealed;
    int target=v->returning?(int)revealed:0;
    int src=v->returning?MAX(0,target-shift):MIN((int)revealed,shift);
    NtSurfaceLayer layer={.source=v->outgoing,.region={{src,5},{w,size.rows-6}},
                          .position={target,5},.opacity=1-.32*p};
    NtSurfaceView surface;
    CHECK(nt_surface_root(frame,&surface));
    return nt_surface_compose(&surface,&layer,1);
}
