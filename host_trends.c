// part of the aiterm project
// host_trends.c
// Header file for AI Host Trend analysis
// By: Peter Talbott
// Assisted by: OpenAI               
// aiterm The terminal emulator with an AI Pane
// October 2026, November 2026


#include "host_trends.h"
#include <math.h>

HostTrendSeries *host_trend_series_new(const char *h,const char *c,const char *m) {
    HostTrendSeries *s=g_new0(HostTrendSeries,1);
    s->host=g_strdup(h); s->collector=g_strdup(c); s->metric=g_strdup(m);
    s->points=g_array_new(FALSE,FALSE,sizeof(HostTrendPoint)); return s;
}
void host_trend_series_free(gpointer p) {
    HostTrendSeries *s=p; if(!s)return;
    g_free(s->host); g_free(s->collector); g_free(s->metric); g_array_unref(s->points); g_free(s);
}
gboolean host_trend_add(HostTrendSeries *s,gint64 t,double v) {
    if(!s || t<=0 || !isfinite(v))return FALSE;
    if(s->points->len && t<=g_array_index(s->points,HostTrendPoint,s->points->len-1).timestamp)return FALSE;
    HostTrendPoint p={t,v}; g_array_append_val(s->points,p); return TRUE;
}
gboolean host_trend_pressure(const HostTrendSeries *s, double threshold,
                             gint64 gap_limit, HostTrendStats *o) {
    if (!o) return FALSE;
    *o = (HostTrendStats){0};
    if (!s || !s->points->len) return FALSE;
    o->count = s->points->len;
    HostTrendPoint p = g_array_index(s->points, HostTrendPoint, 0), prev = p;
    o->first = p.timestamp;
    o->minimum = o->maximum = p.value;
    double mx=0, my=0, xx=0, xy=0;
    gint64 run=0;
    for (guint i=0; i<o->count; i++) {
        p = g_array_index(s->points, HostTrendPoint, i);
        double x=(p.timestamp-o->first)/86400.0, dx=x-mx, dy=p.value-my;
        mx += dx/(i+1); my += dy/(i+1);
        xx += dx*(x-mx); xy += dx*(p.value-my);
        o->minimum=MIN(o->minimum,p.value); o->maximum=MAX(o->maximum,p.value);
        gint64 gap=p.timestamp-prev.timestamp;
        o->max_gap=MAX(o->max_gap,gap);
        if (p.value>=threshold) {
            o->pressure_samples++;
            if (i && prev.value>=threshold && gap<=gap_limit) run+=gap;
            else run=0;
            o->longest_pressure=MAX(o->longest_pressure,run);
        } else run=0;
        prev=p;
    }
    o->average=my; o->last=p.timestamp; o->latest=p.value;
    o->slope_per_day=xx>0?xy/xx:0;
    return TRUE;
}

gboolean host_trend_stats(const HostTrendSeries *s, HostTrendStats *o) {
    return host_trend_pressure(s, INFINITY, 0, o);
}
