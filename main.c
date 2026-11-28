#include <gtk/gtk.h>
#include "fleet.h"
#include "visuals.h"
#include "live.h"
#include <nocturne/material.h>
#include <math.h>
#include <unistd.h>
#include <nocturne/controls.h>
#include <nocturne/posix_host.h>

enum { PREV, NEXT, RAILS, DIFF, FILES, PIN, FLEET, COUNT };
static const char *const buttons[]={"Prev","Next","Rails","Diff","Files","Pin","Fleet"};
static const NtKeyChord keys[]={{'m',0},{'j',0},{'k',0},{'r',0},{'d',0},{'f',0},{'p',0},{'g',0},{'v',0},{'a',0},{'h',0},{'c',0},{'x',0},{'e',0},{'q',0},{'q',NT_MOD_CONTROL},
    {NT_KEY_PAGE_UP,0},{NT_KEY_PAGE_DOWN,0},{NT_KEY_UP,0},{NT_KEY_DOWN,0},{NT_KEY_LEFT,0},{NT_KEY_RIGHT,0}};
static const NtDispatchPolicy policy={keys,G_N_ELEMENTS(keys),true};
static const NtMountOptions passive={.enabled=true}, active={.enabled=true,.focusable=true,.hit_testable=true};
static const NtRgba night={12,17,28,255},mint={157,238,205,255},lilac={194,174,252,255},ink={215,223,240,255};
typedef struct {
    bool studio; Live live; const char *cli,*model;
    Visuals visuals; NtNodeId root; NtMaterialHook glass;
    NtTree *tree; NtEditor *doc; NtNodeId heading,selection,body,group,footer,action[COUNT];
    NtControlStyle style; NtPosixHost *tty; NtRgba palette[NT_XTERM256_COLORS];
    GtkWidget *window,*area; GMainLoop *loop;
    char *repo, **history, **ids; guint count,selected,view; int pinned,signal; bool quit;
    NtResult result; double sx,sy; guint lines,paint_offset; History revisions; Fleet fleet;
    const char *comparison_base; bool fleet_live; NtNodeId fleet_root,roster,feed,detail; char **line_text;
} App;
#define TRY(expr) do { NtResult rc_=(expr); if(rc_!=NT_RESULT_OK)return rc_; } while(0)
static NtByteView bytes(const char *s){return (NtByteView){s,strlen(s)};}
static NtLabelOptions label(App *a,const char *s,NtRgba color){
    return (NtLabelOptions){.text=bytes(s),.style={.width=a->style.width,.tab_stop=4,.ellipsis=true,.color={color,{0}}}};
}
static char *git(App *a,const char *const args[],bool *ok){
    GPtrArray *v=g_ptr_array_new();
    const char *prefix[]={"git","--no-pager","-c","color.ui=false","-C",a->repo};
    for(guint i=0;i<G_N_ELEMENTS(prefix);i++)g_ptr_array_add(v,(void*)prefix[i]);
    for(guint i=0;args[i];i++)g_ptr_array_add(v,(void*)args[i]);
    g_ptr_array_add(v,NULL);
    char *out=NULL,*err=NULL;int status=0;GError *error=NULL;
    *ok=g_spawn_sync(NULL,(char**)v->pdata,NULL,G_SPAWN_SEARCH_PATH,NULL,NULL,&out,&err,&status,&error)&&g_spawn_check_wait_status(status,NULL);
    char *clean=g_utf8_make_valid(*ok?out:error?error->message:err,-1);
    for(char *p=clean;*p;p++)if((guchar)*p<32&&*p!='\n'&&*p!='\t')*p=' ';
    g_free(out);g_free(err);g_clear_error(&error);g_ptr_array_free(v,true);return clean;
}
static bool load(App *a){
    bool ok;
    char *s=git(a,(const char*[]){"for-each-ref","--format=%(refname)","refs/heads/agent/","refs/remotes/*/agent/*",NULL},&ok);
    bool agents=ok&&*s;g_free(s);
    const char *args[]={"log","--topo-order","-n","120","--format=%H%x09%P%x09%D%x09%s","--all",NULL,NULL,NULL};
    if(agents){args[5]="HEAD";args[6]="--branches=agent/*";args[7]="--remotes=*/agent/*";}
    s=git(a,args,&ok);g_strchomp(s);
    if(!ok||!*s){g_printerr("Switchyard needs a Git repository with a commit. %s\n",s);g_free(s);return false;}
    a->history=g_strsplit(s,"\n",-1);g_free(s);a->count=g_strv_length(a->history);a->ids=g_new0(char*,a->count+1);
    History *o=&a->revisions;o->count=a->count;o->hash=a->ids;
    o->subject=g_new0(char*,o->count+1);o->ref=g_new0(char*,o->count+1);
    char **parents=g_new0(char*,o->count+1);
    for(guint i=0;i<o->count;i++){
        char **fields=g_strsplit(a->history[i],"\t",4);if(g_strv_length(fields)!=4){g_strfreev(fields);return false;}
        o->hash[i]=g_strdup(fields[0]);parents[i]=g_strdup(fields[1]);o->subject[i]=g_strdup(fields[3]);o->ref[i]=g_strdup("");
        char **refs=g_strsplit(fields[2],", ",-1);
        for(int j=0;refs[j];j++){const char *n=strstr(refs[j],"agent/");if(!n)n=g_str_has_prefix(refs[j],"HEAD -> ")?refs[j]+8:NULL;
            if(n){g_free(o->ref[i]);o->ref[i]=g_strdup(n);break;}}
        g_strfreev(refs);g_strfreev(fields);
    }
    for(guint i=0;i<o->count;i++){char **ids=g_strsplit(parents[i]," ",-1);
        for(int j=0;ids[j];j++)for(guint k=0;k<o->count;k++)if(!strcmp(ids[j],o->hash[k]))o->parent[i][k]=true;
        g_strfreev(ids);}
    g_strfreev(parents);
    return true;
}
static NtResult diff_ink(void *context,NtPaintCell *c,bool *keep){
    (void)keep;App *a=context;
    guint y=a->paint_offset+MAX(0,c->lead.y);
    if(!a->line_text||y>=a->lines)return NT_RESULT_OK;
    const char *line=a->line_text[y];
    if(a->view==FLEET){
        if(g_str_has_prefix(line,"REVIEW REQUEST"))c->style.foreground=lilac;
        else if(y==0)c->style.foreground=(NtRgba){234,231,214,255};
        else if(g_str_has_prefix(line,"SHARED WITH"))c->style.foreground=(NtRgba){238,183,135,255};
        else if(!strcmp(line,"CHANGED FILES"))c->style.foreground=mint;
        else if(y==1)c->style.foreground=lilac;
    }else if(a->view==DIFF){
        if(g_str_has_prefix(line,"diff --git")||g_str_has_prefix(line,"@@"))c->style.foreground=lilac;
        else if(*line=='+'){c->style.foreground=mint;c->style.background=(NtRgba){20,39,37,255};}
        else if(*line=='-'){c->style.foreground=(NtRgba){245,173,135,255};c->style.background=(NtRgba){42,28,32,255};}
    }else if(a->view==FILES&&c->glyph.count==1&&*(const char*)c->glyph.data=='/')c->style.foreground=lilac;
    return NT_RESULT_OK;
}
static NtResult fleet_layout(App *a){
    NtBoxItem columns[]={{.columns={.min=22,.max=22,.bounded=true},.grow_rows=true},{.grow_columns=true,.grow_rows=true}};
    NtBoxLayout across={.kind=NT_BOX_LAYOUT_ROW,.items=columns,.item_count=2,.gap=1};
    TRY(nt_box_layout_mount(a->tree,a->group,passive,&across,&a->fleet_root));
    NtNodeId left,agents,recent;
    NtBoxItem rows[]={{.rows={.min=5,.max=6,.bounded=true},.grow_columns=true},{.grow_columns=true,.grow_rows=true}};
    NtBoxLayout down={.kind=NT_BOX_LAYOUT_COLUMN,.items=rows,.item_count=2};
    TRY(nt_box_layout_mount(a->tree,a->fleet_root,passive,&down,&left));
    NtCellStyle border={{93,127,153,255},{0}};
    NtPanelOptions panel={.framed=true,.fill={20,30,53,154},.border=border,.glyphs=nt_border_glyphs(NT_BORDER_ROUNDED),.title=label(a," Agents ",mint)};
    TRY(nt_panel_mount(a->tree,left,passive,&panel,&agents));
    static const NtMaterialMix glass_mix={.fill={.ink=NT_MIX_INK_TINTED}};
    a->glass.mix=&glass_mix;
    NtPaintHook glass=nt_material_hook(&a->glass);
    glass.repaint_us=0;
    TRY(nt_tree_set_paint_hook(a->tree,agents,&glass));
    NtChoiceOptions options={.kind=NT_CHOICE_LIST,.selected=NT_CHOICE_NONE,.style=&a->style};
    TRY(nt_choice_mount(a->tree,agents,active,&options,&a->roster));
    NtPaintHook tracker={.glyph=visuals_roster_ink,.after=visuals_cursor,.user=&a->visuals};
    TRY(nt_tree_set_paint_hook(a->tree,a->roster,&tracker));
    panel.fill=(NtRgba){16,19,42,170};panel.title=label(a," Activity ",lilac);TRY(nt_panel_mount(a->tree,left,passive,&panel,&recent));
    TRY(nt_tree_set_paint_hook(a->tree,recent,&glass));
    NtLabelOptions empty=label(a,"",ink);TRY(nt_label_mount(a->tree,recent,passive,&empty,&a->feed));
    panel.fill=(NtRgba){20,22,48,177};panel.title=label(a," Proposal ",mint);panel.padding.left=1;panel.padding.right=1;
    TRY(nt_panel_mount(a->tree,a->fleet_root,passive,&panel,&a->detail));
    TRY(nt_tree_set_paint_hook(a->tree,a->detail,&glass));a->fleet_live=true;return NT_RESULT_OK;
}
static const char *fleet_buttons[]={"Check all","Hand off","Rails","Patch","Compare","Hold","Approve"};
static NtResult update_doc(App *a){
    bool ok;const char *id=a->ids[a->selected];char *s;
    History *o=&a->revisions;bool fleet=a->view==FLEET;
    int peer=fleet?fleet_peer(&a->fleet,a->fleet.index):-1;
    a->visuals.peer=peer<0?NULL:a->fleet.members[peer].name;
    a->visuals.word=fleet?"FLEET":a->view==DIFF?"DIFF":a->view==RAILS?"RAILS":"FILES";
    TRY(visuals_select(&a->visuals,a->tree,a->view,fleet,a->fleet.index,
        fleet?a->fleet.members[a->fleet.index].name:NULL,
        fleet?"Proposal review":a->view==DIFF?"Revision comparison":a->view==RAILS?"Revision graph":"Repository files"));
    if(fleet!=a->fleet_live&&(a->fleet_live||a->doc)){
        TRY(nt_tree_remove(a->tree,a->fleet_live?a->fleet_root:a->body));nt_editor_destroy(a->doc);a->doc=NULL;a->fleet_live=false;
    }
    if(fleet){
        if(!a->fleet_live)TRY(fleet_layout(a));
        NtChoiceEntry entries[HISTORY_LIMIT];char names[HISTORY_LIMIT][80];Fleet *f=&a->fleet;
        for(guint i=0;i<f->count;i++){
            g_snprintf(names[i],sizeof names[i],"%s%s  %s",f->members[i].inbox?"• ":"",f->members[i].name,fleet_state(&f->members[i]));
            entries[i]=(NtChoiceEntry){.label=bytes(names[i])};
        }
        NtChoiceOptions choices={.kind=NT_CHOICE_LIST,.entries=entries,.count=f->count,.selected=f->index,.style=&a->style};
        TRY(nt_choice_configure(a->tree,a->roster,&choices));
        GString *activity=g_string_new(NULL);int lines=0;
        for(GList *it=f->activity.head;it&&lines<4;it=it->next,lines++){
            char **parts=g_strsplit(it->data," · ",2);
            g_string_append_printf(activity,"%s%s\n%s",lines?"\n":"",parts[0],parts[1]?parts[1]:"");g_strfreev(parts);
        }
        NtLabelOptions log=label(a,activity->str,ink);log.style.wrap=NT_WRAP_WORD;
        NtResult rc=nt_label_set(a->tree,a->feed,&log);g_string_free(activity,true);TRY(rc);
        s=fleet_detail(f);
    }else     if(a->view==RAILS){
        const char *args[128]={"log","--graph","--topo-order","--format=%h  %s","--no-decorate","-n","120"};
        for(guint i=0;i<a->count;i++)args[7+i]=a->ids[i];
        s=git(a,args,&ok);
        char **lines=g_strsplit(s,"\n",-1);GString *marked=g_string_new(NULL);
        for(guint i=0;lines[i];i++){bool selected=false;char *star=strchr(lines[i],'*');
            if(star){char *hash=star+1;while(*hash&&!g_ascii_isxdigit(*hash))hash++;
                gsize len=strspn(hash,"0123456789abcdef");selected=len>=4&&!strncmp(id,hash,len);}
            g_string_append_printf(marked,"%s%s\n",selected?"› ":"  ",lines[i]);}
        g_strfreev(lines);g_free(s);s=g_string_free(marked,false);
    }else if(a->view==FILES)s=git(a,(const char*[]){"ls-tree","-r","--name-only",id,NULL},&ok);
    else if(a->pinned>=0||a->comparison_base)s=git(a,(const char*[]){"diff","--no-ext-diff","--no-textconv",a->comparison_base?a->comparison_base:a->ids[a->pinned],id,"--",NULL},&ok);
    else s=git(a,(const char*[]){"show","--format=","--no-ext-diff","--no-textconv","--patch",id,"--",NULL},&ok);
    if(!*s){g_free(s);s=g_strdup(a->view==DIFF?"No changes between these revisions.":"Empty tree.");}
    g_strfreev(a->line_text);a->line_text=g_strsplit(s,"\n",-1);a->lines=g_strv_length(a->line_text);
    NtEditor *doc=NULL;NtEditorOptions opts={.lines=NT_EDITOR_MULTILINE,.read_only=true};
    NtResult res=nt_editor_create(NULL,bytes(s),&opts,&doc);g_free(s);if(res!=NT_RESULT_OK)return res;
    NtEditorViewOptions view={.editor=doc,.style=&a->style,.wrap=NT_WRAP_NONE,.scroll_keys=true};
    if(a->doc)res=nt_editor_view_configure(a->tree,a->body,&view);
    else res=nt_editor_view_mount(a->tree,fleet?a->detail:a->group,active,&view,&a->body);
    if(res!=NT_RESULT_OK){nt_editor_destroy(doc);return res;}
    nt_editor_destroy(a->doc);a->doc=doc;
    TRY(nt_editor_view_scroll(a->tree,a->body,(NtCellSize){0}));a->paint_offset=0;
    NtPaintHook tint={.glyph=diff_ink,.user=a};TRY(nt_tree_set_paint_hook(a->tree,a->body,&tint));
    char desc[512];g_snprintf(desc,sizeof desc," %u/%u  %.8s   %s",a->selected+1,a->count,id,o->subject[a->selected]);
    char head[128];g_snprintf(head,sizeof head," %s  /  %s",buttons[a->view],a->pinned>=0?"comparing against pinned commit":"selected commit");
    if(a->pinned>=0)g_snprintf(head,sizeof head," %s  /  pinned %s %.7s → %s %.7s",buttons[a->view],
        o->ref[a->pinned],a->ids[a->pinned],o->ref[a->selected],id);
    if(a->comparison_base)g_snprintf(head,sizeof head," %s  /  base %.7s → %.7s",buttons[a->view],a->comparison_base,id);
    if(fleet){
        guint held=0,approved=0;for(guint i=0;i<a->fleet.count;i++){held+=a->fleet.members[i].decision==HELD;approved+=a->fleet.members[i].decision==APPROVED;}
        g_snprintf(desc,sizeof desc," Fleet review     %u agents   ·   %u open   %u held   %u approved",a->fleet.count,a->fleet.count-held-approved,held,approved);
        Agent *member=&a->fleet.members[a->fleet.index];
        g_snprintf(head,sizeof head," Base %.7s   /   %s",member->base?member->base:"unknown",a->fleet.pending?"checking proposals":"branch proposals");

    }
    const NtLabelOptions top=label(a,desc,mint),sub=label(a,head,lilac);
    TRY(nt_label_set(a->tree,a->selection,&top));TRY(nt_label_set(a->tree,a->heading,&sub));
    for(int i=0;i<COUNT;i++){
        const char *name=fleet?fleet_buttons[i]:buttons[i];
        if(fleet&&i==NEXT&&a->fleet.members[a->fleet.index].inbox)name="Ack";
        if(fleet&&i==PIN&&a->fleet.members[a->fleet.index].decision==HELD)name="Release";
        if(fleet&&i==FLEET&&a->fleet.members[a->fleet.index].decision==APPROVED)name="Reopen";
        if(!fleet&&i==PIN)name=a->pinned<0?"Pin":"Unpin";
        NtControlStyle nav=a->style;nav.custom_marks=true;
        nav.marks.button_open=nt_mark_text(" ");
        nav.marks.button_close=nt_mark_text(" ");
        nav.normal.background=(NtRgba){29,38,61,220};
        if(!fleet&&(guint)i==a->view)nav.normal=(NtCellStyle){night,mint};
        TRY(nt_button_configure(a->tree,a->action[i],bytes(name),&nav));
    }
    NtLabelOptions footer=label(a,fleet?" j/k agent  e handoff  c compare  m motion  g window  q quit":" v fleet  j/k commit  r/d/f view  arrows scroll  m motion  q quit",(NtRgba){157,164,178,255});
    return nt_label_set(a->tree,a->footer,&footer);
}
static NtResult build(App *a){
    a->style=nt_control_style_default();a->style.normal=(NtCellStyle){ink,{0}};
    a->style.focused=(NtCellStyle){ink,{44,64,87,220}};a->style.engaged=(NtCellStyle){ink,{47,45,87,207}};
    TRY(nt_tree_create(NULL,&a->tree));NtNodeId root,stack,bar,id;
    NtPanelOptions fill={.fill=night};TRY(nt_panel_mount(a->tree,(NtNodeId){0},passive,&fill,&root));
    a->root=root;
    TRY(visuals_init(&a->visuals));
    NtPaintHook field={.before=visuals_field,.replace=true,.user=&a->visuals};
    TRY(nt_tree_set_paint_hook(a->tree,root,&field));
    TRY(nt_tree_set_post_process(a->tree,visuals_transition,&a->visuals));
    if(a->studio)return live_build(&a->live,a->tree,root,&a->visuals,a->style,a->repo,a->cli,a->model);
    NtBoxItem slots[6];for(int i=0;i<6;i++)slots[i]=(NtBoxItem){.rows={.min=1,.max=1,.bounded=true},.grow_columns=true};
    slots[0].rows.min=slots[0].rows.max=2;
    slots[4]=(NtBoxItem){.rows={.min=1},.grow_rows=true,.grow_columns=true};
    NtBoxLayout col={.kind=NT_BOX_LAYOUT_COLUMN,.items=slots,.item_count=6};
    TRY(nt_box_layout_mount(a->tree,root,passive,&col,&stack));
    NtLabelOptions title=label(a," S W I T C H Y A R D    /    NOCTURNE",mint);
    TRY(nt_label_mount(a->tree,stack,passive,&title,&id));
    NtPaintHook mast={.before=visuals_title,.replace=true,.user=&a->visuals};
    TRY(nt_tree_set_paint_hook(a->tree,id,&mast));
    NtBoxItem cols[COUNT];for(int i=0;i<COUNT;i++)cols[i]=(NtBoxItem){.grow_columns=true,.grow_rows=true};
    NtBoxLayout row={.kind=NT_BOX_LAYOUT_ROW,.items=cols,.item_count=COUNT,.gap=1};
    TRY(nt_box_layout_mount(a->tree,stack,passive,&row,&bar));
    for(int i=0;i<COUNT;i++)TRY(nt_button_mount(a->tree,bar,active,bytes(buttons[i]),&a->style,&a->action[i]));
    TRY(nt_label_mount(a->tree,stack,passive,&title,&a->selection));
    TRY(nt_label_mount(a->tree,stack,passive,&title,&a->heading));
    NtPanelOptions panel={.fill={0}};
    TRY(nt_panel_mount(a->tree,stack,passive,&panel,&a->group));
    NtLabelOptions foot=label(a,"",ink);
    TRY(nt_label_mount(a->tree,stack,passive,&foot,&a->footer));return update_doc(a);
}
static NtResult open_fleet(App *a){
    if(!a->fleet.count)return NT_RESULT_OK;
    a->comparison_base=NULL;a->view=FLEET;a->selected=a->fleet.members[a->fleet.index].commit;return update_doc(a);
}
static NtResult handoff(App *a){
    Fleet *f=&a->fleet;
    guint from=f->index;
    int peer=fleet_peer(f,from);
    if (peer<0) peer=(from+1)%f->count;
    bool sending=f->count>1&&!f->members[from].inbox&&!f->members[peer].inbox;
    fleet_handoff(f);
    if(sending&&f->index!=from&&a->visuals.clock.state==NT_PLAYING){
        a->visuals.sent=a->visuals.time;
        a->visuals.sender=f->members[from].name;
        a->visuals.recipient=f->members[f->index].name;
    }else a->visuals.sender=NULL;
    return open_fleet(a);
}
static NtResult compare(App *a){
    Fleet *f=&a->fleet;Agent *agent=&f->members[f->index];int peer=fleet_peer(f,f->index);
    a->selected=agent->commit;a->pinned=peer>=0?(int)f->members[peer].commit:-1;a->comparison_base=peer>=0?NULL:agent->base;
    a->view=DIFF;return update_doc(a);
}
static NtResult action(App *a,int verb){
    if(a->view==FLEET){
        Fleet *f=&a->fleet;
        if(verb==PREV||verb==NEXT){f->index=(f->index+f->count+(verb==NEXT?1:-1))%f->count;return open_fleet(a);}
        if(verb==FILES)return compare(a);
        if(verb==PIN||verb==FLEET){fleet_decide(f,verb==PIN?HELD:APPROVED);return update_doc(a);}
        a->pinned=-1;a->comparison_base=verb==DIFF?f->members[f->index].base:NULL;a->view=verb;return update_doc(a);
    }
    if(verb==FLEET)return open_fleet(a);
    if(verb==PIN)a->comparison_base=NULL;
    if(verb==NEXT)a->selected=(a->selected+1)%a->count;
    else if(verb==PREV)a->selected=(a->selected+a->count-1)%a->count;
    else if(verb==PIN)a->pinned=a->pinned<0?(int)a->selected:-1;
    else a->view=verb;
    return update_doc(a);
}
static void fleet_changed(void *context){
    App *a=context;if(a->view==FLEET&&!a->quit){a->result=update_doc(a);if(a->area&&!a->tty)gtk_widget_queue_draw(a->area);}
}
static NtResult scroll_doc(App *a,int dx,int dy){
    NtCellSize offset;TRY(nt_editor_view_offset(a->tree,a->body,&offset));
    offset.rows=CLAMP((int)offset.rows+dy,0,(int)a->lines-1);
    offset.columns=MAX(0,(int)offset.columns+dx);
    NtResult r=nt_editor_view_scroll(a->tree,a->body,offset);if(r==NT_RESULT_OK)a->paint_offset=offset.rows;return r;
}
static bool window_open(App *a);
static NtResult key(void *ctx,const NtEvent *ev,NtByteView text){
    (void)text;App *a=ctx;if(ev->data.key.state==NT_KEY_RELEASE)return NT_RESULT_OK;
    guint pressed=ev->data.key.key;
    if(a->studio&&(a->live.typing||(pressed!='q'&&pressed!='m'&&pressed!='g')))return live_key(&a->live,pressed);
    switch(ev->data.key.key){
    case 'm':visuals_toggle(&a->visuals);return nt_tree_invalidate(a->tree,a->root,NT_INVALIDATE_PAINT);
    case 'q':a->quit=true;break;
    case 'v':return open_fleet(a);
    case 'e':if(a->view==FLEET)return handoff(a);break;
    case 'a':if(a->view==FLEET)return action(a,FLEET);break;
    case 'h':if(a->view==FLEET)return action(a,PIN);break;
    case 'c':if(a->view==FLEET)return compare(a);break;
    case 'x':if(a->view==FLEET){fleet_check(&a->fleet);return update_doc(a);}break;
    case 'g':
        if(!a->tty)break;
        if(a->window){if(gtk_widget_get_visible(a->window))gtk_widget_set_visible(a->window,false);
            else gtk_window_present(GTK_WINDOW(a->window));}
        else if(!window_open(a)){
            const NtLabelOptions note=label(a," Desktop display unavailable. The terminal is still active.",lilac);
            return nt_label_set(a->tree,a->footer,&note);}
        break;
    case 'j':return action(a,NEXT);case 'k':return action(a,PREV);case 'r':return action(a,RAILS);
    case 'd':return action(a,DIFF);case 'f':if(a->view==FLEET){a->view=FILES;return update_doc(a);}return action(a,FILES);case 'p':if(a->view!=FLEET)return action(a,PIN);break;
    case NT_KEY_PAGE_DOWN:case NT_KEY_PAGE_UP:{NtNodeGeometry g;TRY(nt_tree_geometry(a->tree,a->body,&g));
        return scroll_doc(a,0,MAX(1,(int)g.bounds.size.rows-1)*(ev->data.key.key==NT_KEY_PAGE_UP?-1:1));}
    case NT_KEY_UP:return scroll_doc(a,0,-1);case NT_KEY_DOWN:return scroll_doc(a,0,1);
    case NT_KEY_LEFT:return scroll_doc(a,-4,0);case NT_KEY_RIGHT:return scroll_doc(a,4,0);
    }
    return NT_RESULT_OK;
}
static NtResult intents(void *ctx,const NtDispatchResult *unused){
    (void)unused;App *a=ctx;NtIntentView intent;
    while(nt_tree_peek_intent(a->tree,&intent)){NtControlEvent ev;NtNodeId id=intent.source;
        NtResult res=nt_control_event_decode(intent,&ev);nt_tree_pop_intent(a->tree);
        if(res!=NT_RESULT_OK)continue;
        if(a->studio){TRY(live_intent(&a->live,id,ev));continue;}
        if(a->fleet_live&&id.slot==a->roster.slot&&ev.kind==NT_CONTROL_CHOICE_CHANGED&&ev.value<a->fleet.count){a->fleet.index=ev.value;TRY(open_fleet(a));continue;}
        if(ev.kind!=NT_CONTROL_ACTIVATED)continue;
        for(int i=0;i<COUNT;i++)if(a->action[i].slot==id.slot){
            if(a->view==FLEET&&i==PREV){fleet_check(&a->fleet);TRY(update_doc(a));}
            else if(a->view==FLEET&&i==NEXT)TRY(handoff(a));
            else TRY(action(a,i));
        }}
    if(a->studio&&!a->live.typing&&nt_tree_focus(a->tree).slot==a->live.writer.slot)
        TRY(live_key(&a->live,'i'));
    return NT_RESULT_OK;
}
static void color(cairo_t *cr,NtRgba c){cairo_set_source_rgba(cr,c.red/255.,c.green/255.,c.blue/255.,c.alpha/255.);}
static void paint(GtkDrawingArea *area,cairo_t *cr,int width,int height,gpointer data){
    (void)area;App *a=data;color(cr,night);cairo_paint(cr);
    if(!a->tty){
        NtCellSize size={MAX(1,width/9),MAX(1,height/19)};
        NtResult res=nt_tree_tick(a->tree,g_get_monotonic_time(),NT_MOTION_FULL);
        if(res==NT_RESULT_OK)res=nt_tree_publish(a->tree,size);
        if(res!=NT_RESULT_OK){a->result=res;return;}
    }
    const NtFrame *frame=nt_tree_frame(a->tree);if(!frame)return;
    NtCellSize sz=nt_frame_size(frame);if(!sz.columns||!sz.rows)return;
    a->sx=(double)width/sz.columns;a->sy=(double)height/sz.rows;
    cairo_scale(cr,a->sx/9.,a->sy/19.);
    PangoLayout *layout=pango_cairo_create_layout(cr);
    PangoFontDescription *font=pango_font_description_from_string("Monospace");
    pango_font_description_set_absolute_size(font,14*PANGO_SCALE);pango_layout_set_font_description(layout,font);
    for(int pass=0;pass<2;pass++)for(guint y=0;y<sz.rows;y++)for(guint x=0;x<sz.columns;x++){
        NtCellView cell;if(nt_frame_cell(frame,(NtCellPoint){x,y},&cell)!=NT_RESULT_OK)continue;
        if(pass==0){if(!cell.style.background.alpha||!memcmp(&cell.style.background,&night,sizeof night))continue;
            color(cr,cell.style.background);cairo_rectangle(cr,x*9,y*19,9,19);cairo_fill(cr);}
        else if(cell.glyph.count&&cell.lead.x==(int)x&&cell.lead.y==(int)y&&!(cell.glyph.count==1&&*(const char*)cell.glyph.data==' ')){
            color(cr,cell.style.foreground);
            if(cell.glyph.count==3&&!memcmp(cell.glyph.data,"▀",3)){cairo_rectangle(cr,x*9,y*19,9,9.5);cairo_fill(cr);continue;}
            pango_layout_set_text(layout,cell.glyph.data,cell.glyph.count);
            cairo_save(cr);cairo_rectangle(cr,x*9,y*19,cell.glyph_columns*9,19);cairo_clip(cr);
            cairo_move_to(cr,x*9,y*19);pango_cairo_show_layout(cr,layout);cairo_restore(cr);}
    }
    pango_font_description_free(font);g_object_unref(layout);
}
static void deliver(App *a,NtEvent ev){
    ev.at=g_get_monotonic_time();NtDispatchResult reply={0};
    char buf[8];NtByteView printable={0};
    if(a->studio&&ev.kind==NT_EVENT_KEY&&ev.data.key.key>=32&&ev.data.key.key<=0x10ffff&&!(ev.data.key.modifiers&(NT_MOD_CONTROL|NT_MOD_ALT)))
        printable=(NtByteView){buf,g_unichar_to_utf8(ev.data.key.key,buf)};
    a->result=nt_tree_dispatch(a->tree,&ev,printable,a->studio?&a->live.policy:&policy,&reply);
    if(a->result==NT_RESULT_OK&&reply.reserved)a->result=key(a,&ev,(NtByteView){0});
    if(a->result==NT_RESULT_OK)a->result=intents(a,&reply);
    if(!a->tty)gtk_widget_queue_draw(a->area);
}
static gboolean keypress(GtkEventControllerKey *c,guint sym,guint code,GdkModifierType mods,gpointer data){
    (void)c;(void)code;uint32_t k;
    switch(sym){
    case GDK_KEY_Escape:k=NT_KEY_ESCAPE;break;case GDK_KEY_BackSpace:k=NT_KEY_BACKSPACE;break;
    case GDK_KEY_Delete:k=NT_KEY_DELETE;break;case GDK_KEY_Home:k=NT_KEY_HOME;break;case GDK_KEY_End:k=NT_KEY_END;break;
    case GDK_KEY_Up:k=NT_KEY_UP;break;case GDK_KEY_Down:k=NT_KEY_DOWN;break;
    case GDK_KEY_Left:k=NT_KEY_LEFT;break;case GDK_KEY_Right:k=NT_KEY_RIGHT;break;
    case GDK_KEY_Page_Up:k=NT_KEY_PAGE_UP;break;case GDK_KEY_Page_Down:k=NT_KEY_PAGE_DOWN;break;
    case GDK_KEY_Tab:case GDK_KEY_ISO_Left_Tab:k=NT_KEY_TAB;break;
    case GDK_KEY_Return:case GDK_KEY_KP_Enter:k=NT_KEY_ENTER;break;
    default:k=gdk_keyval_to_unicode(sym);if(!k)return false;}
    uint32_t flags=(mods&GDK_CONTROL_MASK?NT_MOD_CONTROL:0)|(mods&GDK_SHIFT_MASK?NT_MOD_SHIFT:0)|(mods&GDK_ALT_MASK?NT_MOD_ALT:0);
    deliver(data,(NtEvent){.kind=NT_EVENT_KEY,.data.key={.key=k,.modifiers=flags,.state=NT_KEY_PRESS}});return true;
}
static void pointer(App *a,double x,double y,bool down){
    if(a->sx<=0||a->sy<=0)return;
    deliver(a,(NtEvent){.kind=down?NT_EVENT_POINTER_DOWN:NT_EVENT_POINTER_UP,
        .data.pointer={.id=1,.position={(int)(x/a->sx),(int)(y/a->sy)},.has_position=true,
                       .button=NT_BUTTON_PRIMARY,.pressed=down?NT_BUTTON_PRIMARY:0}});
}
static void press(GtkGestureClick *g,int n,double x,double y,gpointer a){(void)g;(void)n;pointer(a,x,y,true);}
static void release(GtkGestureClick *g,int n,double x,double y,gpointer a){(void)g;(void)n;pointer(a,x,y,false);}
static gboolean wheel(GtkEventControllerScroll *controller,double dx,double dy,gpointer data){
    (void)controller;App *a=data;if(a->studio)live_scroll(&a->live,(int)round(dy*3));
    else a->result=scroll_doc(a,(int)round(dx*3),(int)round(dy*3));
    if(!a->tty)gtk_widget_queue_draw(a->area);
    return true;
}
static gboolean close_window(GtkWindow *w,gpointer data){
    App *a=data;if(a->tty){gtk_widget_set_visible(GTK_WIDGET(w),false);}
    else a->quit=true;
    return true;
}
static bool window_open(App *a){
    if(!gtk_init_check()){g_printerr("No graphical display available.\n");return false;}
    a->window=gtk_window_new();gtk_window_set_title(GTK_WINDOW(a->window),"Nocturne · Switchyard");
    gtk_window_set_default_size(GTK_WINDOW(a->window),594,323);
    a->area=gtk_drawing_area_new();gtk_window_set_child(GTK_WINDOW(a->window),a->area);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(a->area),paint,a,NULL);
    GtkEventController *keyboard=gtk_event_controller_key_new();gtk_event_controller_set_propagation_phase(keyboard,GTK_PHASE_CAPTURE);
    g_signal_connect(keyboard,"key-pressed",G_CALLBACK(keypress),a);gtk_widget_add_controller(a->window,keyboard);
    GtkGesture *click=gtk_gesture_click_new();gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click),GDK_BUTTON_PRIMARY);
    g_signal_connect(click,"pressed",G_CALLBACK(press),a);g_signal_connect(click,"released",G_CALLBACK(release),a);
    gtk_widget_add_controller(a->area,GTK_EVENT_CONTROLLER(click));
    GtkEventController *scroll=gtk_event_controller_scroll_new(GTK_EVENT_CONTROLLER_SCROLL_BOTH_AXES|GTK_EVENT_CONTROLLER_SCROLL_DISCRETE);
    g_signal_connect(scroll,"scroll",G_CALLBACK(wheel),a);gtk_widget_add_controller(a->area,scroll);
    g_signal_connect(a->window,"close-request",G_CALLBACK(close_window),a);
    gtk_window_present(GTK_WINDOW(a->window));return true;
}
static NtResult open_tty(App *a);
static NtResult attach(App *a){
    Live *l=&a->live;l->attach=false;
    char *interactive[]={"tmux","-L","switchyard","attach-session","-t",l->attach_target,NULL};
    GError *err=NULL;
    if(a->tty){
        TRY(nt_posix_host_close(a->tty));nt_posix_host_destroy(a->tty);a->tty=NULL;
        char **env=g_get_environ();env=g_environ_unsetenv(env,"TMUX");
        gint status=0;
        gboolean ok=g_spawn_sync(NULL,interactive,env,G_SPAWN_SEARCH_PATH|G_SPAWN_CHILD_INHERITS_STDIN,NULL,NULL,NULL,NULL,&status,&err);
        g_strfreev(env);if(!ok||status)g_printerr("Could not attach: %s\n",err?err->message:"tmux exited");
        g_clear_error(&err);
        TRY(nt_tree_invalidate(a->tree,a->root,NT_INVALIDATE_PAINT));return open_tty(a);
    }
    char *gui[]={"xterm","-T","Switchyard · Agent terminal","-e","tmux","-L","switchyard","attach-session","-t",l->attach_target,NULL};
    if(!g_spawn_async(NULL,gui,NULL,G_SPAWN_SEARCH_PATH,NULL,NULL,NULL,&err)){
        g_free(l->local_notice);l->local_notice=g_strdup(err->message);g_clear_error(&err);
        NtLabelOptions note=label(a,l->local_notice,lilac);return nt_label_set(a->tree,l->foot,&note);
    }
    return NT_RESULT_OK;
}
static gboolean tick(gpointer data){
    App *a=data;
    if(a->studio)live_resize(&a->live);
    if(a->studio&&a->live.error)a->result=a->live.error;
    if(a->studio&&a->live.attach&&a->result==NT_RESULT_OK)a->result=attach(a);
    if(a->studio&&a->live.dirty){if(!a->tty&&a->area)gtk_widget_queue_draw(a->area);a->live.dirty=false;}
    if(a->result==NT_RESULT_OK&&visuals_tick(&a->visuals,g_get_monotonic_time())){
        a->result=nt_tree_invalidate(a->tree,a->root,NT_INVALIDATE_PAINT);
        if(!a->tty&&a->area)gtk_widget_queue_draw(a->area);
    }
    if(a->tty&&!a->quit&&a->result==NT_RESULT_OK){
        NtPosixStep step={0};a->result=nt_posix_host_step(a->tty,g_get_monotonic_time(),a->studio?&a->live.policy:&policy,&step);a->signal=step.signal_number;
        if(step.presented&&a->area)gtk_widget_queue_draw(a->area);
    }
    if(a->quit||a->signal||a->result!=NT_RESULT_OK){g_main_loop_quit(a->loop);return G_SOURCE_REMOVE;}
    return G_SOURCE_CONTINUE;
}
static NtResult open_tty(App *a){
    NtPosixTerminalReport r;TRY(nt_posix_terminal_probe(0,1,NULL,&r));if(!r.host_available)return NT_RESULT_UNSUPPORTED_CAPABILITY;
    NtPaletteView palette={0};if(r.capabilities.color==NT_COLOR_INDEXED){
        TRY(nt_xterm256_palette(a->palette,NT_XTERM256_COLORS));palette=(NtPaletteView){a->palette,NT_XTERM256_COLORS};}
    NtPosixHostOptions o={.input_fd=0,.output_fd=1,.capabilities=r.capabilities,.matte=night,.palette=palette,
        .output_timeout_ms=250,.alternate_screen=true,.hide_cursor=true,.catch_signals=true,.reserved_key=key,
        .reserved_context=a,.after_input=intents,.input_context=a};
    return nt_posix_host_open(a->tree,g_get_monotonic_time(),NULL,&o,&a->tty);
}
int main(int argc,char **argv){
    bool tty=isatty(0)&&isatty(1),gui=!tty;App a={.repo=".",.pinned=-1,.view=RAILS};
    const char *usage="Usage: switchyard [live|review] [--tui|--gui|--both] [--agent CLI] [--model MODEL] [DIRECTORY]\n";
    bool mode=false,hostflag=false,has_dir=false;
    a.studio=true;
    for(int i=1;i<argc;i++){
        const char *arg=argv[i];
        if(i==1&&(!strcmp(arg,"live")||!strcmp(arg,"review"))){a.studio=!strcmp(arg,"live");mode=true;}
        else if(!strcmp(arg,"--tui")||!strcmp(arg,"--gui")||!strcmp(arg,"--both")){
            tty=strcmp(arg,"--gui")!=0;gui=strcmp(arg,"--tui")!=0;hostflag=true;
        }else if(!strcmp(arg,"--agent")&&i+1<argc)a.cli=argv[++i];
        else if(!strcmp(arg,"--model")&&i+1<argc)a.model=argv[++i];
        else if(!strcmp(arg,"--help")||!strcmp(arg,"-h")){g_print("%s",usage);return 0;}
        else if(*arg!='-'&&!has_dir){a.repo=argv[i];has_dir=true;}
        else{g_printerr("%s",usage);return 2;}
    }
    if(!mode&&hostflag&&has_dir&&!a.cli)a.studio=false;
    if((!a.studio&&a.cli)||(a.model&&!a.cli)){g_printerr("%s",usage);return 2;}
    if(!g_file_test(a.repo,G_FILE_TEST_IS_DIR)){g_printerr("Directory unavailable: %s\n",a.repo);return 1;}
    if(!a.studio){
        if(!load(&a))return 1;
        fleet_load(&a.fleet,a.repo,&a.revisions);
        if(a.fleet.count){a.view=FLEET;a.selected=a.fleet.members[0].commit;fleet_check(&a.fleet);}
        a.fleet.changed=fleet_changed;a.fleet.context=&a;
    }
    a.result=build(&a);if(a.result==NT_RESULT_OK&&tty)a.result=open_tty(&a);
    if(a.result==NT_RESULT_OK&&gui&&!window_open(&a))a.result=NT_RESULT_TRANSPORT_FAILED;
    if(a.result==NT_RESULT_OK){a.loop=g_main_loop_new(NULL,false);g_timeout_add(32,tick,&a);g_main_loop_run(a.loop);g_main_loop_unref(a.loop);}
    fleet_dispose(&a.fleet);
    if(a.tty){NtResult r=nt_posix_host_close(a.tty);if(!a.result)a.result=r;nt_posix_host_destroy(a.tty);}
    if(a.window)gtk_window_destroy(GTK_WINDOW(a.window));
    nt_frame_destroy(a.visuals.outgoing);nt_tree_destroy(a.tree);if(a.studio)live_dispose(&a.live);nt_editor_destroy(a.doc);g_strfreev(a.revisions.subject);g_strfreev(a.revisions.ref);g_strfreev(a.line_text);g_strfreev(a.history);g_strfreev(a.ids);
    if(a.result)g_printerr("Switchyard: Nocturne status %d\n",a.result);
    return a.result?1:a.signal?128+a.signal:0;
}
