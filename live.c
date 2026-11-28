#include "live.h"
#include <nocturne/paint_mix.h>
#include <nocturne/prompt.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define TRY(call) do { NtResult status_=(call); if(status_!=NT_RESULT_OK)return status_; } while(0)
static const NtMountOptions passive={.enabled=true},active={.enabled=true,.focusable=true,.hit_testable=true};
static const char *const providers[]={"claude","codex","agy","gemini"};
static const char *const titles[]={"1 Claude","2 Codex","3 Agy","4 Gemini","Message","Attach","View"};
static const char *const views[]={"terminal","events","plan","usage","files","prose","tools","edits","policy","party","chief"};
static const guint channel_views[]={0,5,6,7,8,4,9,10};
static const char *const channels[]={"Live","Prose","Tools","Edits","Policy","Diff","Party","Chief"};
static const NtRgba fog={171,192,216,255},dim={96,129,159,255},jade={123,235,196,255},
    amber={247,187,121,255},iris={198,171,255,255},rose={255,155,155,255};
static const NtKeyChord shortcuts[]={
    {'1',0},{'2',0},{'3',0},{'4',0},{'j',0},{'k',0},{'i',0},{'t',0},{'q',0},{'m',0},{'g',0},
    {'e',0},{'p',0},{'u',0},{'d',0},{'s',0},{NT_KEY_TAB,0},{NT_KEY_PAGE_UP,0},{NT_KEY_PAGE_DOWN,0},
    {NT_KEY_UP,0},{NT_KEY_DOWN,0},{NT_KEY_LEFT,0},{NT_KEY_RIGHT,0},{NT_KEY_HOME,0},{NT_KEY_ESCAPE,0},
    {'l',0},{'o',0},{'w',0},{'y',0},{'h',0},{'c',0},{'a',0},{'b',0},{'x',0},{'[',0},{']',0},{NT_KEY_ENTER,0}};
static const NtKeyChord composing[]={{NT_KEY_ESCAPE,0},{NT_KEY_ENTER,0}};
static const char *field(JsonObject *o,const char *key){
    return o?json_object_get_string_member_with_default(o,key,""):"";
}
static gboolean terminal_input(JsonObject *state){
    return *field(state,"target")&&!strcmp(field(state,"view"),"terminal")&&
           !json_object_get_int_member(state,"scroll");
}
static void update_policy(Live *l){
    l->policy=l->typing?(NtDispatchPolicy){composing,G_N_ELEMENTS(composing),false}:
        (NtDispatchPolicy){shortcuts,G_N_ELEMENTS(shortcuts)-(terminal_input(l->state)?0:1),true};
}
static NtByteView bytes(const char *s){return (NtByteView){s,strlen(s)};}
static NtLabelOptions label(Live *l,const char *s,NtRgba c){
    return (NtLabelOptions){.text=bytes(s),.style={.color={c,{0}},.width=l->style.width,.ellipsis=true,.tab_stop=4}};
}
static void notice(Live *l,const char *s){
    g_free(l->local_notice);l->local_notice=g_strdup(s);
}
static gboolean command(Live *l,const char *op,const char *value,const char *model){
    if(!l->ready){notice(l,"Runtime disconnected. Reopen Switchyard to reconnect.");return FALSE;}
    JsonObject *object=json_object_new();
    json_object_set_string_member(object,"op",op);json_object_set_string_member(object,"value",value);
    if(model)json_object_set_string_member(object,"model",model);
    if(!strcmp(op,"appoint"))json_object_set_string_member(object,"target",field(l->display,"instance"));
    if(!strcmp(op,"send"))json_object_set_string_member(object,"target",l->draft_target?l->draft_target:"");
    if(!strcmp(op,"key")||!strcmp(op,"option")){
        json_object_set_string_member(object,"target",field(l->display,"instance"));
        if(!strcmp(op,"option"))
            json_object_set_array_member(object,"options",json_array_ref(json_object_get_array_member(l->display,"options")));
    }
    JsonNode *node=json_node_new(JSON_NODE_OBJECT);
    json_node_take_object(node,object);
    char *json=json_to_string(node,false),*line=g_strconcat(json,"\n",NULL);
    json_node_free(node);g_free(json);
    size_t n=strlen(line),sent=0;
    while(sent<n){
        ssize_t wrote=write(l->channel,line+sent,n-sent);
        if(wrote<0&&errno==EINTR)continue;
        if(wrote<=0)break;
        sent+=(size_t)wrote;
    }
    g_free(line);
    notice(l,sent==n?NULL:"The runtime could not receive this command.");
    return sent==n;
}

static NtResult paint_run(NtPaintContext *p,int *cursor,int y,int limit,const char *s,NtCellStyle style){
    int x=*cursor;
    NtGraphemeIterator it;
    TRY(nt_grapheme_iterator_init(&it,bytes(s)));
    while(x<limit){
        NtByteSpan span;bool more;
        TRY(nt_grapheme_iterator_next(&it,&span,&more));
        if(!more)break;
        NtByteView glyph={s+span.begin,span.end-span.begin};NtGlyphMetrics m;
        TRY(nt_glyph_measure(glyph,(NtWidthPolicy){NT_WIDTH_ONE,NT_WIDTH_TWO},&m));
        if(!m.columns)continue;
        if(x+m.columns>limit)break;
        TRY(nt_paint_glyph(p,(NtCellPoint){x,y},glyph,m.columns,style));
        x+=m.columns;
    }
    *cursor=x;
    return NT_RESULT_OK;
}
static NtResult write_text(NtPaintContext *p,int x,int y,int limit,const char *s,NtRgba ink){
    return paint_run(p,&x,y,limit,s,(NtCellStyle){ink,{0}});
}
static NtRgba terminal_color(gint64 rgb,NtRgba fallback){
    if(rgb<0)return fallback;
    return (NtRgba){(rgb>>16)&255,(rgb>>8)&255,rgb&255,255};
}

typedef struct {const char *kind,*mark;NtRgba color;} Signal;
static const Signal signals[]={
    {"tool","◆",{244,181,109,255}},{"result","◇",{232,194,148,255}},
    {"plan","╫",{209,158,251,255}},{"usage","▥",{131,223,185,255}},
    {"text","━",{128,205,247,255}},{"input","›",{239,179,188,255}},
    {"edit","▧",{217,169,251,255}},{"policy","!",{252,172,143,255}},
    {"life","●",{173,181,239,255}},{"screen","·",{126,158,205,255}}
};
static const Signal *signal_for(const char *kind){
    for(guint i=0;i<G_N_ELEMENTS(signals);i++)if(!strcmp(kind,signals[i].kind))return &signals[i];
    return &signals[G_N_ELEMENTS(signals)-1];
}
static NtResult score_measure(const void *state,NtMeasureContext *ctx,NtConstraints bounds,NtCellSize *out){
    (void)state;(void)ctx;
    *out=(NtCellSize){bounds.columns.min,bounds.rows.min};return NT_RESULT_OK;
}
static NtResult score_layout(const void *state,NtLayoutContext *ctx,NtCellSize size){
    (void)state;(void)ctx;(void)size;return NT_RESULT_OK;
}
static NtResult score(const void *user,NtPaintContext *p,NtCellSize size){
    Live *l=(Live*)user;int w=size.columns,h=size.rows;
    memset(l->hit,0,sizeof l->hit);
    if(!h||!w)return NT_RESULT_OK;
    JsonArray *lanes=l->state?json_object_get_array_member(l->state,"lanes"):NULL;
    guint count=lanes?json_array_get_length(lanes):0;
    if(!count){
        TRY(write_text(p,1,0,w,"Signal score",jade));
        if(h>1)TRY(write_text(p,1,1,w,"◆ tool    ◇ result    ╫ plan    ▥ usage    · screen",dim));
        return NT_RESULT_OK;
    }
    int selected=0;
    for(guint i=0;i<count;i++)
        if(!strcmp(field(json_array_get_object_element(lanes,i),"id"),field(l->state,"selected")))selected=i;
    int first=MAX(0,selected-h+1);
    for(int y=0;y<h&&first+y<(int)count;y++){
        JsonObject *lane=json_array_get_object_element(lanes,first+y);
        bool chosen=first+y==selected;
        if(chosen)TRY(nt_paint_fill(p,(NtCellRect){{0,y},{w,1}},(NtRgba){45,46,79,180}));
        TRY(write_text(p,1,y,w,chosen?"›":" ",jade));
        TRY(write_text(p,3,y,MIN(15,w),field(lane,"name"),chosen?jade:fog));
        JsonArray *marks=json_object_get_array_member(lane,"score");int n=json_array_get_length(marks);
        int columns=MAX(0,w-27),show=MIN(n,columns);
        int first_serial=(int)json_object_get_int_member(lane,"first")+n-show;
        if(y<3){
            g_strlcpy(l->hit[y].pane,field(lane,"id"),sizeof l->hit[y].pane);
            l->hit[y].first=first_serial;l->hit[y].start=15+columns-show;l->hit[y].end=15+columns;
        }
        int pin=(int)json_object_get_int_member(l->state,"pin");
        for(int x=0;x<columns;x++){
            const Signal *signal=x>=columns-show?signal_for(json_array_get_string_element(marks,n-columns+x)):NULL;
            if(signal&&chosen&&first_serial+x-columns+show==pin)
                TRY(nt_paint_fill(p,(NtCellRect){{15+x,y},{1,1}},(NtRgba){72,75,111,255}));
            TRY(write_text(p,15+x,y,w,signal?signal->mark:"─",signal?signal->color:(NtRgba){50,68,92,255}));
        }
        if(w>35){
            const char *last=n?json_array_get_string_element(marks,n-1):"life";
            TRY(write_text(p,w-10,y,w,json_object_get_boolean_member(lane,"dead")?"exited":last,signal_for(last)->color));
        }
    }
    return NT_RESULT_OK;
}

static NtResult score_event(void *user,NtEventContext *ctx,const NtEvent *ev,NtEventReply *reply){
    Live *l=user;NtCellPoint point;
    if(ev->kind!=NT_EVENT_POINTER_DOWN||ev->data.pointer.button!=NT_BUTTON_PRIMARY||
       nt_event_phase(ctx)!=NT_EVENT_TARGET||!nt_event_local_position(ctx,&point))return NT_RESULT_OK;
    if(point.y<0||point.y>=3||!l->hit[point.y].pane[0])return NT_RESULT_OK;
    int y=point.y,serial=0;
    if(point.x>=l->hit[y].start&&point.x<l->hit[y].end)serial=l->hit[y].first+point.x-l->hit[y].start;
    char target[64];g_snprintf(target,sizeof target,"%s|%d",l->hit[y].pane,serial);
    command(l,"pick",target,NULL);reply->consume=true;return NT_RESULT_OK;
}
static NtRgba line_color(const char *s){
    if(*s=='+')return jade;
    if(*s=='-')return rose;
    if(g_str_has_prefix(s,"@@")||g_str_has_prefix(s,"diff --git"))return iris;
    if(g_str_has_prefix(s,"??")||g_str_has_prefix(s,"WORKSPACE")||g_str_has_prefix(s,"STAGED"))return amber;
    for(guint i=0;i<G_N_ELEMENTS(signals);i++){
        if(strlen(s)>11&&s[2]==':'&&g_ascii_strncasecmp(s+10,signals[i].kind,strlen(signals[i].kind))==0)return signals[i].color;
    }
    return fog;
}
static NtResult stream(const void *user,NtPaintContext *p,NtCellSize size){
    Live *l=(Live*)user;
    if(l->display!=l->state){
        if(l->display)json_object_unref(l->display);
        l->display=l->state?json_object_ref(l->state):NULL;
    }
    l->tools_x=-1;
    int h=size.rows,w=size.columns;
    if(!h||w<2)return NT_RESULT_OK;
    const NtMixOptions glass={.ink=NT_MIX_INK_TINTED};
    TRY(nt_paint_mix_fill(p,(NtCellRect){{0,0},size},(NtRgba){16,23,42,255},.72,&glass));
    const char *name=field(l->state,"name"),*lens=field(l->state,"view");
    const char *owner=(!strcmp(lens,"files")||!strcmp(lens,"party")||!strcmp(lens,"chief"))?field(l->state,"directory"):name;
    char *head=g_strdup_printf(" %s   /   %s",*owner?owner:"Launchpad",*lens?field(l->state,"label"):"Connecting");
    if(terminal_input(l->display)&&w>=22)l->tools_x=w-16;
    NtResult status=write_text(p,0,0,l->tools_x<0?w:l->tools_x,head,jade);g_free(head);TRY(status);
    if(l->tools_x>=0){
        TRY(nt_paint_fill(p,(NtCellRect){{l->tools_x,0},{16,1}},(NtRgba){48,59,83,255}));
        TRY(write_text(p,l->tools_x,0,w," ↑   ↓   Enter  ",jade));
    }
    if(!l->lines)return NT_RESULT_OK;
    int n=g_strv_length(l->lines),height=h-1;
    int first=*name&&!strcmp(lens,"terminal")?MAX(0,n-height):0;
    if(terminal_input(l->display)){
        JsonArray *hits=json_object_get_array_member(l->display,"hits");
        for(guint row=0;row<json_array_get_length(hits);row++)
            if(json_array_get_int_element(hits,row)>=0){first=MIN(first,(int)row);break;}
    }
    l->stream_first=first;
    JsonArray *rows=l->state?json_object_get_array_member(l->state,"colors"):NULL;
    for(int y=0;y<height&&first+y<n;y++){
        if(rows&&(guint)(first+y)<json_array_get_length(rows)){
            JsonArray *row=json_array_get_array_element(rows,first+y);
            int x=1;
            for(guint i=0;i<json_array_get_length(row)&&x<w;i++){
                JsonArray *run=json_array_get_array_element(row,i);
                NtCellStyle style={terminal_color(json_array_get_int_element(run,1),fog),
                                   terminal_color(json_array_get_int_element(run,2),(NtRgba){0})};
                TRY(paint_run(p,&x,y+1,w,json_array_get_string_element(run,0),style));
            }
            continue;
        }
        const char *line=l->lines[first+y];
        TRY(write_text(p,1,y+1,w,line,line_color(line)));
    }
    return NT_RESULT_OK;
}
static NtResult stream_event(void *user,NtEventContext *ctx,const NtEvent *ev,NtEventReply *reply){
    Live *l=user;NtCellPoint at;
    if(nt_event_phase(ctx)!=NT_EVENT_TARGET||
       (ev->kind!=NT_EVENT_POINTER_DOWN&&ev->kind!=NT_EVENT_POINTER_UP)||
       ev->data.pointer.button!=NT_BUTTON_PRIMARY)return NT_RESULT_OK;
    const char *action=NULL,*option=NULL;
    if(!l->typing&&!l->visuals->outgoing&&terminal_input(l->display)&&nt_event_local_position(ctx,&at)){
        if(at.y==0&&l->tools_x>=0&&at.x>=l->tools_x){
            int col=at.x-l->tools_x;
            action=col<4?"Up":col<8?"Down":"Enter";
        }else if(at.y>0&&at.x>=1){
            JsonArray *hits=json_object_get_array_member(l->display,"hits");
            int row=l->stream_first+at.y-1;
            if((guint)row<json_array_get_length(hits)){
                int index=json_array_get_int_element(hits,row);
                if(index>=0){
                    JsonArray *options=json_object_get_array_member(l->display,"options");
                    option=json_array_get_string_element(options,index);
                }
            }
        }
    }
    const char *choice=option?option:action;
    const char *instance=field(l->display,"instance");
    if(ev->kind==NT_EVENT_POINTER_DOWN){
        g_free(l->pressed_action);l->pressed_action=g_strdup(choice);
        g_free(l->pressed_instance);l->pressed_instance=g_strdup(instance);
        if(choice){reply->focus=true;reply->consume=true;reply->capture=NT_CAPTURE_TAKE;}
    }else{
        if(choice&&!g_strcmp0(choice,l->pressed_action)&&!g_strcmp0(instance,l->pressed_instance)){
            command(l,option?"option":"key",choice,NULL);reply->consume=true;
        }
        g_clear_pointer(&l->pressed_action,g_free);
        g_clear_pointer(&l->pressed_instance,g_free);
        reply->capture=NT_CAPTURE_RELEASE;
    }
    return NT_RESULT_OK;
}
static NtResult footer(Live *l){
    const char *view=field(l->state,"view");
    const char *s=l->typing?(!strcmp(l->draft_op,"mandate")?" Enter save mandate   Esc cancel":" Enter send   Esc cancel"):l->local_notice?l->local_notice:field(l->state,"notice");
    if(!l->typing&&!l->local_notice&&terminal_input(l->state)){
        JsonArray *options=json_object_get_array_member(l->state,"options");
        if(json_array_get_length(options))s=" Click a choice or use ↑/↓   Enter confirms   t attach";
        else if(!strncmp(s,"j/k agent",9)||!strncmp(s,"1–4 launch",12))s=" Arrows / Enter to agent   [ ] signals   i write   t attach";
    }
    if(!l->typing&&!l->local_notice&&(!strcmp(view,"chief")||!strcmp(view,"party"))&&
       (!strncmp(s,"1–4",5)||!strncmp(s,"j/k",3)))
        s=!strcmp(view,"chief")?" j/k select    a appoint    i mandate    b brief":" i post    b invite selected agent    j/k select";
    NtLabelOptions opts=label(l,s,dim);
    TRY(nt_label_set(l->tree,l->foot,&opts));
    opts=label(l,l->typing?(!strcmp(l->draft_op,"party")?" Party ›":!strcmp(l->draft_op,"mandate")?" Chief ›":" Write ›"):" i  ›",l->typing?jade:dim);
    return nt_label_set(l->tree,l->prompt_label,&opts);
}
static NtResult refresh(Live *l){
    l->dirty=true;update_policy(l);
    g_strfreev(l->lines);l->lines=g_strsplit(field(l->state,"body"),"\n",-1);
    guint which=0;for(guint i=0;i<G_N_ELEMENTS(views);i++)if(!strcmp(field(l->state,"view"),views[i]))which=i;
    for(guint i=0;i<G_N_ELEMENTS(channels);i++){
        NtControlStyle style=l->navigation;
        if(which==channel_views[i])style.normal=(NtCellStyle){jade,{48,64,78,240}};
        TRY(nt_button_configure(l->tree,l->channels[i],bytes(channels[i]),&style));
    }
    gboolean chief=which==10,party=which==9;
    const char *context[]={chief?"Mandate":party?"Post":"Message",chief?"Appoint":"Attach",chief?"Brief":party?"Invite":"View"};
    for(guint i=0;i<3;i++)TRY(nt_button_configure(l->tree,l->actions[i+4],bytes(context[i]),&l->navigation));
    const char *section=field(l->state,"directory");
    JsonArray *lanes=json_object_get_array_member(l->state,"lanes");guint selected=0;
    for(guint i=0;i<json_array_get_length(lanes);i++)
        if(!strcmp(field(json_array_get_object_element(lanes,i),"id"),field(l->state,"selected")))selected=i;
    TRY(visuals_select(l->visuals,l->tree,30+which,false,selected,NULL,section));
    TRY(nt_tree_invalidate(l->tree,l->stream,NT_INVALIDATE_PAINT));
    TRY(nt_tree_invalidate(l->tree,l->score,NT_INVALIDATE_PAINT));
    return footer(l);
}
static gboolean incoming(GIOChannel *ch,GIOCondition flags,gpointer user){
    Live *l=user;
    while(TRUE){
        char *line=NULL;
        GIOStatus st=g_io_channel_read_line(ch,&line,NULL,NULL,NULL);
        if(st!=G_IO_STATUS_NORMAL)break;
        JsonNode *node=json_from_string(line,NULL);g_free(line);
        if(!node||!JSON_NODE_HOLDS_OBJECT(node)){if(node)json_node_free(node);continue;}
        JsonObject *old=l->state;l->state=json_node_dup_object(node);json_node_free(node);
        l->error=refresh(l);
        if(old)json_object_unref(old);
        if(l->error)break;
    }
    if(flags&(G_IO_HUP|G_IO_ERR)){
        l->watch=0;l->ready=false;notice(l,"Session runtime disconnected.");l->error=footer(l);
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

static NtResult writing(Live *l,bool enable){
    l->typing=enable;
    update_policy(l);
    if(enable){
        const char *view=field(l->state,"view");
        const char *previous=l->draft_op;
        l->draft_op=!strcmp(view,"party")?"party":!strcmp(view,"chief")?"mandate":"send";
        if(!g_strcmp0(l->draft_op,"mandate")||g_strcmp0(previous,l->draft_op)||
           g_strcmp0(l->draft_target,field(l->state,"selected"))){
            const char *initial=!strcmp(l->draft_op,"mandate")?field(l->state,"mandate"):"";
            TRY(nt_prompt_draft(l->tree,l->writer,bytes(initial),strlen(initial)));
        }
        g_free(l->draft_target);l->draft_target=g_strdup(field(l->state,"selected"));
        TRY(nt_tree_set_focus(l->tree,l->writer));
    }else TRY(nt_tree_set_focus(l->tree,(NtNodeId){0}));
    return footer(l);
}
void live_resize(Live *l){
    NtNodeGeometry geom;
    if(!l->ready||nt_tree_geometry(l->tree,l->stream,&geom)!=NT_RESULT_OK||!geom.bounds.size.columns)return;
    guint w=MAX(4u,geom.bounds.size.columns-1);
    if(w!=l->width){
        char val[20];g_snprintf(val,sizeof val,"%u",w);
        command(l,"width",val,NULL);l->width=w;
    }
}
void live_scroll(Live *l,int lines){
    int distance=!strcmp(field(l->state,"view"),"terminal")?-lines:lines;
    char val[20];g_snprintf(val,sizeof val,"%d",distance);command(l,"scroll",val,NULL);
}
NtResult live_key(Live *l,guint key){
    if(l->typing){
        if(key==NT_KEY_ESCAPE)return writing(l,false);
        if(key==NT_KEY_ENTER){
            NtByteView b=nt_text_bytes(nt_editor_text(l->draft));
            if(!b.count)return writing(l,false);
            char *msg=g_strndup(b.data,b.count);
            gboolean ok=command(l,l->draft_op,msg,NULL);g_free(msg);
            if(ok){
                TRY(nt_editor_move(l->draft,NT_EDITOR_DOCUMENT_START,false));
                TRY(nt_editor_move(l->draft,NT_EDITOR_DOCUMENT_END,true));
                TRY(nt_editor_replace_selection(l->draft,(NtByteView){0}));
                TRY(nt_tree_invalidate(l->tree,l->writer,NT_INVALIDATE_LAYOUT));
                return writing(l,false);
            }
        }
        return footer(l);
    }
    if(key>='1'&&key<='4')command(l,"launch",providers[key-'1'],NULL);
    else if(key=='j'||key=='k')command(l,"select",key=='j'?"1":"-1",NULL);
    else if(key=='i'){
        if(*field(l->state,"target")||!strcmp(field(l->state,"view"),"party")||!strcmp(field(l->state,"view"),"chief"))return writing(l,true);
        notice(l,"Launch or select a running agent to write a message.");
    }else if(key=='a'&&!strcmp(field(l->state,"view"),"chief"))command(l,"appoint","",NULL);
    else if(key=='x'&&!strcmp(field(l->state,"view"),"chief"))command(l,"pause","",NULL);
    else if(key=='b'&&!strcmp(field(l->state,"view"),"chief"))command(l,"brief","",NULL);
    else if(key=='b'&&!strcmp(field(l->state,"view"),"party"))command(l,"invite",field(l->display,"instance"),NULL);
    else if(key=='t'){
        const char *t=field(l->state,"target");
        if(*t){g_free(l->attach_target);l->attach_target=g_strdup(t);l->attach=true;}
        else notice(l,"Choose a running agent to attach.");
    }else if(terminal_input(l->display)&&(key==NT_KEY_UP||key==NT_KEY_DOWN||key==NT_KEY_LEFT||key==NT_KEY_RIGHT||key==NT_KEY_ENTER)){
        const char *name=key==NT_KEY_UP?"Up":key==NT_KEY_DOWN?"Down":key==NT_KEY_LEFT?"Left":key==NT_KEY_RIGHT?"Right":"Enter";
        command(l,"key",name,NULL);
    }else if(key=='['||key==']'||key==NT_KEY_LEFT||key==NT_KEY_RIGHT){
        command(l,"step",(key=='['||key==NT_KEY_LEFT)?"-1":"1",NULL);
    }else if(key==NT_KEY_UP||key==NT_KEY_DOWN||key==NT_KEY_PAGE_UP||key==NT_KEY_PAGE_DOWN){
        live_scroll(l,key==NT_KEY_UP?-1:key==NT_KEY_DOWN?1:key==NT_KEY_PAGE_UP?-8:8);
    }else if(key==NT_KEY_HOME)command(l,"latest","",NULL);
    else{
        guint view=0;
        if(key==NT_KEY_TAB){
            for(guint i=0;i<G_N_ELEMENTS(channel_views);i++)if(!strcmp(field(l->state,"view"),views[channel_views[i]]))view=channel_views[(i+1)%G_N_ELEMENTS(channel_views)];
        }else if(key=='e')view=1;else if(key=='p')view=2;else if(key=='u')view=3;else if(key=='d')view=4;
        else if(key=='l')view=5;else if(key=='o')view=6;else if(key=='w')view=7;
        else if(key=='y')view=8;else if(key=='h')view=9;else if(key=='c')view=10;
        else if(key!='s')return NT_RESULT_OK;
        command(l,"lens",views[view],NULL);
    }
    return footer(l);
}
NtResult live_intent(Live *l,NtNodeId id,NtControlEvent ev){
    if(ev.kind==NT_CONTROL_ACTIVATED){
        for(guint i=0;i<G_N_ELEMENTS(channels);i++)if(id.slot==l->channels[i].slot){
            if(l->typing)TRY(writing(l,false));
            command(l,"lens",views[channel_views[i]],NULL);
            return NT_RESULT_OK;
        }
        for(guint i=0;i<7;i++)if(id.slot==l->actions[i].slot){
            if(l->typing)TRY(writing(l,false));
            if(!strcmp(field(l->state,"view"),"chief")&&i>=5)return live_key(l,i==5?'a':'b');
            if(!strcmp(field(l->state,"view"),"party")&&i==6)return live_key(l,'b');
            return live_key(l,i<4?'1'+i:i==4?'i':i==5?'t':NT_KEY_TAB);
        }
    }
    return NT_RESULT_OK;
}
static NtResult prompt_ink(void *user,size_t cluster,NtTimeUs now,NtRgba *color){
    (void)now;
    Visuals *v=user;
    guint offset=(guint)(v->time/135000+v->selected*47);
    *color=v->spectrum[(offset+cluster*3)%360];
    return NT_RESULT_OK;
}
static NtResult prompt_caret(void *user,NtCaretState *caret){
    return prompt_ink(user,0,caret->now,&caret->color);
}
NtResult live_build(Live *l,NtTree *tree,NtNodeId root,Visuals *vis,NtControlStyle style,
                    const char *repo,const char *agent,const char *model){
    l->tree=tree;l->visuals=vis;l->style=style;l->channel=-1;
    update_policy(l);
    vis->word="LIVE";vis->section="Agent workspace";
    NtBoxItem rows[7];for(int i=0;i<7;i++)rows[i]=(NtBoxItem){.rows={.min=1,.max=1,.bounded=true},.grow_columns=true};
    rows[0].rows.min=rows[0].rows.max=2;rows[2].rows.min=rows[2].rows.max=3;
    rows[4]=(NtBoxItem){.rows={.min=2},.grow_rows=true,.grow_columns=true};
    NtBoxLayout stack={.kind=NT_BOX_LAYOUT_COLUMN,.items=rows,.item_count=7};
    NtNodeId col,head,bar,compose;
    TRY(nt_box_layout_mount(tree,root,passive,&stack,&col));
    NtLabelOptions empty=label(l,"",fog);
    TRY(nt_label_mount(tree,col,passive,&empty,&head));
    NtPaintHook hero={.before=visuals_title,.replace=true,.user=vis};TRY(nt_tree_set_paint_hook(tree,head,&hero));
    NtBoxItem cols[7];for(int i=0;i<7;i++)cols[i]=(NtBoxItem){.grow_rows=true,.grow_columns=true};
    NtBoxLayout row={.kind=NT_BOX_LAYOUT_ROW,.items=cols,.item_count=7,.gap=1};
    TRY(nt_box_layout_mount(tree,col,passive,&row,&bar));
    NtControlStyle nav=style;nav.custom_marks=true;nav.marks.button_open=nt_mark_text(" ");nav.marks.button_close=nt_mark_text("");
    nav.normal.background=(NtRgba){33,40,65,210};
    l->navigation=nav;
    for(guint i=0;i<7;i++)TRY(nt_button_mount(tree,bar,active,bytes(titles[i]),&nav,&l->actions[i]));
    static const NtComponentOps chart={.measure=score_measure,.layout=score_layout,.paint=score,.event=score_event};
    TRY(nt_tree_mount(tree,col,&chart,l,(NtMountOptions){.enabled=true,.hit_testable=true},&l->score));
    NtBoxItem tabs[8];
    for(guint i=0;i<G_N_ELEMENTS(tabs);i++)tabs[i]=(NtBoxItem){.grow_rows=true,.grow_columns=true};
    row=(NtBoxLayout){.kind=NT_BOX_LAYOUT_ROW,.items=tabs,.item_count=G_N_ELEMENTS(tabs),.gap=1};
    NtNodeId strip;
    TRY(nt_box_layout_mount(tree,col,passive,&row,&strip));
    for(guint i=0;i<G_N_ELEMENTS(tabs);i++)TRY(nt_button_mount(tree,strip,active,bytes(channels[i]),&nav,&l->channels[i]));
    static const NtComponentOps body={.measure=score_measure,.layout=score_layout,.paint=stream,.event=stream_event};
    TRY(nt_tree_mount(tree,col,&body,l,active,&l->stream));
    NtBoxItem entrycols[]={{.columns={.min=8,.max=8,.bounded=true},.grow_rows=true},{.grow_rows=true,.grow_columns=true}};
    row=(NtBoxLayout){.kind=NT_BOX_LAYOUT_ROW,.items=entrycols,.item_count=2};
    TRY(nt_box_layout_mount(tree,col,passive,&row,&compose));
    TRY(nt_label_mount(tree,compose,passive,&empty,&l->prompt_label));
    NtEditorOptions opt={.lines=NT_EDITOR_SINGLE_LINE};TRY(nt_editor_create(NULL,bytes(""),&opt,&l->draft));
    NtPromptOptions prompt=nt_prompt_options_default();
    prompt.editor=l->draft;prompt.keys=nt_editor_stock_keys();
    prompt.fill=(NtTint){{29,39,68,255},.73};
    prompt.selection=(NtTint){iris,.32};
    prompt.ink=prompt_ink;prompt.ink_user=vis;
    prompt.caret=(NtCaretOptions){.shape=NT_CARET_GLYPH_ON_SPACE,.color=jade,.style=prompt_caret,.user=vis};
    TRY(nt_prompt_mount(tree,compose,active,&prompt,&l->writer));
    TRY(nt_label_mount(tree,col,passive,&empty,&l->foot));
    char *exe=g_file_read_link("/proc/self/exe",NULL),*dir=g_path_get_dirname(exe?exe:".");
    char *script=g_build_filename(dir,"..","libexec","switchyard","studio.py",NULL);
    if(!g_file_test(script,G_FILE_TEST_IS_REGULAR)){
        g_free(script);script=g_build_filename(dir,"studio.py",NULL);
    }
    g_free(exe);g_free(dir);
    char *argv[]={"python3","-u",script,(char*)repo,NULL};
    int input,output;GError *err=NULL;
    gboolean ok=g_spawn_async_with_pipes(NULL,argv,NULL,G_SPAWN_SEARCH_PATH,NULL,NULL,NULL,&input,&output,NULL,&err);
    g_free(script);
    if(!ok){g_printerr("Switchyard runtime: %s\n",err->message);g_clear_error(&err);return NT_RESULT_TRANSPORT_FAILED;}
    l->channel=input;l->ready=true;
    GIOChannel *ch=g_io_channel_unix_new(output);g_io_channel_set_close_on_unref(ch,true);
    g_io_channel_set_flags(ch,g_io_channel_get_flags(ch)|G_IO_FLAG_NONBLOCK,NULL);
    l->watch=g_io_add_watch(ch,G_IO_IN|G_IO_HUP|G_IO_ERR,incoming,l);g_io_channel_unref(ch);
    signal(SIGPIPE,SIG_IGN);
    if(agent)command(l,"launch",agent,model);
    return footer(l);
}
void live_dispose(Live *l){
    if(l->watch)g_source_remove(l->watch);
    if(l->ready||l->channel>0)close(l->channel);
    if(l->state)json_object_unref(l->state);
    if(l->display)json_object_unref(l->display);
    g_free(l->pressed_action);g_free(l->pressed_instance);
    nt_editor_destroy(l->draft);g_strfreev(l->lines);
    g_free(l->local_notice);g_free(l->attach_target);g_free(l->draft_target);
}
