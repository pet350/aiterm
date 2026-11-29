// part of the aiterm project
// host_analyzer.h
// aiterm The terminal emulator with an AI Pane
// AITerm zeta-4c: local, read-only change detection.   
// By: Peter Talbott
// Assisted by: OpenAI 
// November 2026

#ifndef HOST_ANALYZER_H
#define HOST_ANALYZER_H

#include "appcontext.h"

// host analyzer data structures
typedef struct {
    time_t at;
    double value;
    gboolean alarm;
    char *text;
} Baseline;

typedef struct {
    time_t at;
    guint64 sequence;
    char *host;
    char *metric;
    char *message;
} Event;

// Function Prototypes
gboolean host_analyzer_start(AppContext *app);
gboolean host_analyzer_run(AppContext *app);

void host_analyzer_clear(AppContext *app);
void host_analyzer_stop(AppContext *app);
void host_analyzer_destroy(AppContext *app);

gchar *host_analyzer_status(AppContext *app);
gchar *host_analyzer_events(AppContext *app, const char *pattern);
gchar *host_analyzer_report_batch(AppContext *app, guint64 after, guint64 *through, GPtrArray *hosts);

#endif
