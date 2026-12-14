// part of the aiterm project
// host_chart.h
// header file for host chart
// AITerm native Cairo trend renderer (no database or AI dependencies).
// By: Peter Talbott
// Assisted by: OpenAI

#ifndef HOST_CHART_H
#define HOST_CHART_H

#include "appcontext.h"
#include <cairo.h>

void host_chart_draw(cairo_t *, const HostTrendSeries *, gint64, guint,
                     double, double, const GdkRGBA *);

gboolean host_chart_lookup(const HostTrendSeries *, gint64, guint,
                           double, double, double, HostTrendPoint *);

/* One freshest valid source per exact hostname, matching metric/OID. */
GArray *host_chart_select(const GPtrArray *, const char *);

void host_chart_color(guint, gboolean, double *, double *, double *);

guint host_chart_visible_count(const GArray *);

void host_chart_compare_draw(cairo_t *, const GArray *, gint64, guint,
                             double, double, const GdkRGBA *, gboolean);

const HostTrendSeries *host_chart_compare_lookup(const GArray *, gint64, guint,
                             double, double, double, double, gboolean, HostTrendPoint *);

#define HOST_CHART_BAR_ROW 30
#define HOST_CHART_BAR_TOP 30
#define HOST_CHART_BAR_BOTTOM 42

#endif
