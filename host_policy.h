// part of the aiterm project
// host_policy.h
// Header File for host policies
// By: Peter Talbott
// Assisted by: OpenAI

#ifndef HOST_POLICY_H
#define HOST_POLICY_H

#include "appcontext.h"

extern const char *const host_policy_roles[];
extern const char *const host_policy_expectations[];
extern const char *const host_service_levels[];

gchar *host_policy_list(AppContext *app);
gchar *host_policy_describe(AppContext *app, const char *hostname);
gchar *host_service_list(AppContext *app, const char *host);
gchar *host_maintenance_list(AppContext *app, const char *host);

void host_policy_init(AppContext *app);
void host_policy_destroy(AppContext *app);
void host_policy_get(AppContext *app, const char *hostname, HostPolicy *out);
void host_service_get(AppContext *app, const char *host, const char *unit, char level[16]);
void host_maintenance_get(AppContext *app, const char *host, HostMaintenance *out);

gboolean host_service_set(AppContext *app, const char *host, const char *unit, const char *level, GError **error);
gboolean host_policy_set(AppContext *app, const char *hostname, const char *role, const char *expectation, GError **error);
gboolean host_policy_remove(AppContext *app, const char *hostname, GError **error);
gboolean host_maintenance_set(AppContext *app, const char *host, gint64 start, gint64 end, const char *reason, GError **error);
gboolean host_maintenance_clear(AppContext *app, const char *host, GError **error);
gboolean host_maintenance_parse_utc(const char *text, gint64 *out);

#endif
