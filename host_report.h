// part of the aiterm project
// host_repord.h - additive host telemetry collection
// zeta-4e: GTK main-context scheduler; existing asynchronous provider worker.
// Responses deliberately bypass interactive response/command execution handlers. 
// GTK access is confined to the main thread; collector data is snapshotted.
// By: Peter Talbott
// Assisted by: OpenAI
// November 2026


#ifndef HOST_REPORT_H
#define HOST_REPORT_H

#include "appcontext.h"

typedef enum {
    HOST_REPORT_PERIODIC,
    HOST_REPORT_EVENT,
    HOST_REPORT_MANUAL
} HostReportType;


#define REPORT_RETRY ((gint64)60 * G_USEC_PER_SEC)
#define REPORT_MAX_BYTES 48000U

typedef struct {
    HostReportType type;
    guint64 through;
} ReportJob;

void host_report_defaults(AppContext *app);
gboolean host_report_configure(AppContext *app, gboolean periodic, gboolean events, guint minutes);
void host_report_init(AppContext *app);
void host_report_shutdown(AppContext *app);
gboolean host_report_request(AppContext *app, const char *pattern);
gchar *host_report_status(AppContext *app);

#endif
