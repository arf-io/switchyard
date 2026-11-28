#ifndef SWITCHYARD_FLEET_H
#define SWITCHYARD_FLEET_H
#include <stdbool.h>
#include <gio/gio.h>
#define HISTORY_LIMIT 120
typedef struct {
    char **hash, **subject, **ref;
    bool parent[HISTORY_LIMIT][HISTORY_LIMIT];
    guint count;
} History;
typedef enum { NEEDS_REVIEW, HELD, APPROVED } Decision;
typedef struct Agent {
    char *name, *base, *stat, *failure;
    guint commit; gboolean pending;
    Decision decision; char *inbox;
} Agent;
typedef struct {
    Agent members[HISTORY_LIMIT];
    guint count, index, pending;
    const char *repo; History *history;
    GQueue activity;
    void (*changed)(void *);void *context;
} Fleet;
void fleet_load(Fleet *f,const char *repo,History *history);
void fleet_check(Fleet *f);
void fleet_handoff(Fleet *f);
void fleet_decide(Fleet *f,Decision d);
const char *fleet_state(const Agent *a);
int fleet_peer(const Fleet *f,guint index);
char *fleet_detail(const Fleet *f);
void fleet_dispose(Fleet *f);
#endif
