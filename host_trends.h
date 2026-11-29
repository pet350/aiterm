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

typedef struct {
    gint64 timestamp;
    double value; 
} HostTrendPoint;

typedef struct { 
    gchar *host;
    gchar *collector;
    gchar *metric;
    GArray *points; 
} HostTrendSeries;

typedef struct { 
    guint count; 
    double minimum;
    double maximum;
    double average;
    gint64 first;
    gint64 last;
    double latest;
    gint64 max_gap;
    double slope_per_day;
    gint64 longest_pressure;
    guint pressure_samples; 
} HostTrendStats;

// Function Prototypes
HostTrendSeries *host_trend_series_new(const char *, const char *, const char *);

void host_trend_series_free(gpointer);

gboolean host_trend_add(HostTrendSeries *, gint64, double);
gboolean host_trend_stats(const HostTrendSeries *, HostTrendStats *);

gboolean host_trend_pressure(const HostTrendSeries *, double, gint64, HostTrendStats *);

#endif
