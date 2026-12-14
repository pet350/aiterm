// Part of the aiterm project
// host_report_store.h - durable local analyzer/report checkpoints
// By: Peter Talbott
// Assisted by: OpenAI
// December 2026

#ifndef HOST_REPORT_STORE_H
#define HOST_REPORT_STORE_H

#include "appcontext.h"

#define HOST_REPORT_BASELINE_MAX 16384u
#define HOST_REPORT_BASELINE_AGE (7 * 24 * 3600)

/* Caller owns the analyzer tables; only the analyzer worker writes checkpoints.
 * Opening/restoring occurs before the worker starts. */

void host_report_store_open(HostAnalyzerContext *a, const char *path);
void host_report_store_close(HostAnalyzerContext *a);
void host_report_store_baseline_free(gpointer data);
void host_report_store_event_free(gpointer data);

GKeyFile *host_report_store_snapshot(const HostAnalyzerContext *a);

gboolean host_report_store_write(const HostAnalyzerContext *a, GKeyFile *snapshot, GError **error);


#endif
