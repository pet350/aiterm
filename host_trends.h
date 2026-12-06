// part of the aiterm project
// host_trends.h
// Header file for AI Host Trend analysis
// By: Peter Talbott
// Assisted by: OpenAI
// aiterm The terminal emulator with an AI Pane
// October 2026, November 2026

#ifndef HOST_TRENDS_H
#define HOST_TRENDS_H

#include <glib.h>
#include "appcontext.h"

// Function Prototypes
HostTrendSeries *host_trend_series_new(const char *, const char *, const char *);

void host_trend_series_free(gpointer);

gboolean host_trend_add(HostTrendSeries *, gint64, double);
gboolean host_trend_stats(const HostTrendSeries *, HostTrendStats *);

gboolean host_trend_pressure(const HostTrendSeries *, double, gint64, HostTrendStats *);

/* Parse explicit Counter32/Counter64 types; never guess from gauges or labels. */
gboolean host_counter_parse(const char *, const char *, const char *, guint *, guint64 *);
HostCounterTrend *host_counter_trend_new(const char *, const char *);
void host_counter_trend_free(gpointer);
void host_counter_trend_add(HostCounterTrend *, gint64, guint, guint64, gint64);

#endif
