// Part of project: aiterm
// host_health.h
// Read-only infrastructure health snapshot and dashboard API
// By: Peter Talbott
// With assistance from OpenAI
// December 2026

#ifndef HOST_HEALTH_H
#define HOST_HEALTH_H

#include "appcontext.h"

HostHealthSnapshot *host_health_snapshot(AppContext *app);

void host_health_snapshot_free(HostHealthSnapshot *snapshot);
void host_health_manager_show(AppContext *app);
void host_health_manager_shutdown(AppContext *app);

gchar *host_health_summary(const HostHealthSnapshot *snapshot);
gchar *host_health_row_text(const HostHealthRow *row, time_t now);
gchar *host_health_format(AppContext *app,const char *pattern);


#endif
