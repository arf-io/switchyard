#include <stdbool.h>
#include <string.h>
#include "fleet.h"

static void record(Fleet *f,const char *who,const char *what){
    g_queue_push_head(&f->activity,g_strdup_printf("%s · %s",who,what));
    if(f->activity.length>12)g_free(g_queue_pop_tail(&f->activity));
}
void fleet_load(Fleet *f,const char *repo,History *h){
    f->repo=repo;f->history=h;
    for(guint i=0;i<h->count;i++)if(g_str_has_prefix(h->ref[i],"agent/")){
        Agent *a=&f->members[f->count++];a->commit=i;a->name=g_strdup(h->ref[i]+6);
        const char *args[]={"git","-C",repo,"merge-base","HEAD",h->hash[i],NULL};
        char *out=NULL;int status=0;
        if(g_spawn_sync(NULL,(char**)args,NULL,G_SPAWN_SEARCH_PATH,NULL,NULL,&out,NULL,&status,NULL)&&status==0)
            a->base=g_strchomp(out);
        else g_free(out);
    }
}
const char *fleet_state(const Agent *a){
    if(a->pending)return "checking";
    if(a->failure)return "error";
    return a->decision==HELD?"held":a->decision==APPROVED?"approved":"open";
}
typedef struct {Fleet *fleet;Agent *agent;} Check;
static void checked(GObject *source,GAsyncResult *result,gpointer context){
    Check *check=context;Fleet *f=check->fleet;Agent *a=check->agent;GError *e=NULL;
    char *out=NULL,*err=NULL;GSubprocess *process=G_SUBPROCESS(source);
    gboolean read=g_subprocess_communicate_utf8_finish(process,result,&out,&err,&e);
    if(read&&g_subprocess_get_successful(process)){
        g_free(a->stat);a->stat=g_steal_pointer(&out);
        guint files=0;guint64 added=0,removed=0;char **rows=g_strsplit(a->stat,"\n",-1);
        for(guint i=0;rows[i];i++){char **v=g_strsplit(rows[i],"\t",3);if(g_strv_length(v)==3){
            files++;added+=g_ascii_strtoull(v[0],NULL,10);removed+=g_ascii_strtoull(v[1],NULL,10);}g_strfreev(v);}
        g_strfreev(rows);char summary[80];g_snprintf(summary,sizeof summary,"%u %s  +%" G_GUINT64_FORMAT " −%" G_GUINT64_FORMAT,files,files==1?"file":"files",added,removed);
        record(f,a->name,summary);
    }
    else {a->failure=g_strdup(e?e->message:err&&*err?err:"Git check failed");record(f,a->name,"check failed");}
    a->pending=false;f->pending--;g_free(out);g_free(err);g_clear_error(&e);g_free(check);
    if(f->changed)f->changed(f->context);
}
void fleet_check(Fleet *f){
    if(f->pending)return;
    for(guint i=0;i<f->count;i++){
        Agent *a=&f->members[i];g_clear_pointer(&a->failure,g_free);
        if(!a->base){a->failure=g_strdup("No common base with HEAD");continue;}
        GError *error=NULL;GSubprocess *p=g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE|G_SUBPROCESS_FLAGS_STDERR_PIPE,
            &error,"git","-C",f->repo,"diff","--no-renames","--no-textconv","--no-ext-diff","--numstat",
            a->base,f->history->hash[a->commit],"--",NULL);
        if(!p){a->failure=g_strdup(error->message);g_clear_error(&error);continue;}
        Check *c=g_new(Check,1);*c=(Check){f,a};a->pending=true;f->pending++;
        g_subprocess_communicate_utf8_async(p,NULL,NULL,checked,c);g_object_unref(p);
    }
}
void fleet_decide(Fleet *f,Decision d){
    Agent *a=&f->members[f->index];if(a->pending||a->failure||!a->stat)return;
    a->decision=a->decision==d?NEEDS_REVIEW:d;
    record(f,a->name,a->decision==HELD?"review held":a->decision==APPROVED?"review approved":"review reopened");
}
static GHashTable *paths(const Agent *a){
    GHashTable *set=g_hash_table_new_full(g_str_hash,g_str_equal,g_free,NULL);
    if(!a->stat||a->pending||a->failure)return set;
    char **rows=g_strsplit(a->stat,"\n",-1);
    for(int i=0;rows[i];i++){char **v=g_strsplit(rows[i],"\t",3);if(g_strv_length(v)==3)g_hash_table_add(set,g_strdup(v[2]));g_strfreev(v);}
    g_strfreev(rows);return set;
}
static char *shared(const Agent *a,const Agent *b){
    GHashTable *one=paths(a),*two=paths(b);GList *keys=g_hash_table_get_keys(one);
    keys=g_list_sort(keys,(GCompareFunc)g_strcmp0);GString *out=g_string_new(NULL);
    for(GList *it=keys;it;it=it->next)if(g_hash_table_contains(two,it->data))g_string_append_printf(out,"  %s\n",(char*)it->data);
    g_list_free(keys);g_hash_table_unref(one);g_hash_table_unref(two);return g_string_free(out,false);
}
int fleet_peer(const Fleet *f,guint index){
    for(guint i=0;i<f->count;i++)if(i!=index){char *text=shared(&f->members[index],&f->members[i]);bool overlap=*text;g_free(text);if(overlap)return (int)i;}
    return -1;
}
void fleet_handoff(Fleet *f){
    if(f->count<2)return;
    Agent *from=&f->members[f->index];
    if(from->inbox){g_clear_pointer(&from->inbox,g_free);record(f,from->name,"request acknowledged");return;}
    int peer=fleet_peer(f,f->index);if(peer<0)peer=(f->index+1)%f->count;
    Agent *to=&f->members[peer];
    if(to->inbox){record(f,to->name,"inbox occupied");f->index=peer;return;}
    char *overlap=shared(from,to);g_strchomp(overlap);
    to->inbox=g_strdup_printf("FROM %s  ·  %.7s\n%s%s",from->name,f->history->hash[from->commit],
        *overlap?"Review shared path(s):\n":"Review this proposal. ",*overlap?overlap:f->history->subject[from->commit]);
    g_free(overlap);char *note=g_strdup_printf("request → %s",to->name);record(f,from->name,note);g_free(note);f->index=peer;
}
char *fleet_detail(const Fleet *f){
    const Agent *a=&f->members[f->index];guint n=a->commit;
    GString *s=g_string_new(NULL);
    g_string_append_printf(s,"%s\n%s  ·  %.7s\n\n",f->history->subject[n],f->history->ref[n],f->history->hash[n]);
    if(a->inbox)g_string_append_printf(s,"REVIEW REQUEST %s\n\n",a->inbox);
    if(a->pending)g_string_append(s,"Checking changed paths…");
    else if(a->failure)g_string_append(s,a->failure);
    else {
        char **entries=g_strsplit(a->stat?a->stat:"","\n",-1);
        g_string_append(s,"CHANGED FILES\n");
        if(!entries[0]||!*entries[0])g_string_append(s,"  No changes against the base.\n");
        for(guint i=0;entries[i];i++){char **v=g_strsplit(entries[i],"\t",3);
            if(g_strv_length(v)==3){
                if(!strcmp(v[0],"-"))g_string_append_printf(s,"  %s  binary\n",v[2]);
                else g_string_append_printf(s,"  %s  +%s −%s\n",v[2],v[0],v[1]);}
            g_strfreev(v);}
        g_strfreev(entries);
        for(guint i=0;i<f->count;i++)if(i!=f->index){
            char *same=shared(a,&f->members[i]);if(*same)g_string_append_printf(s,"\nSHARED WITH %s\n%s",f->members[i].name,same);
            g_free(same);}
    }
    return g_string_free(s,false);
}
void fleet_dispose(Fleet *f){
    f->changed=NULL;while(f->pending)g_main_context_iteration(NULL,true);
    for(guint i=0;i<f->count;i++){g_free(f->members[i].name);g_free(f->members[i].base);g_free(f->members[i].stat);g_free(f->members[i].failure);g_free(f->members[i].inbox);}
    g_queue_clear_full(&f->activity,g_free);
}
