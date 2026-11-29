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


#define REPORT_INTERVAL ((gint64)3600 * G_USEC_PER_SEC)
#define REPORT_RETRY (60 * G_USEC_PER_SEC * (gint64)1)
#define REPORT_MAX_BYTES 48000U

typedef struct {
    HostReportType type;
    guint64 through;
} ReportJob;

void host_report_init(AppContext *app);
void host_report_shutdown(AppContext *app);
gboolean host_report_request(AppContext *app, const char *pattern);
gchar *host_report_status(AppContext *app);

#endif
