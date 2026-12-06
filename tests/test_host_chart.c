/* Alpha-1f deterministic rendering and lookup tests; no display needed. */
#include "../host_chart.h"
#include "../host_trends.h"
#include <assert.h>
#include <stdio.h>
#include <math.h>

static double x_for(gint64 t,gint64 end)
{
    return 88.0+(double)(t-(end-3600))/3600.0*(800-88-18);
}
int main(void)
{
    const gint64 end=1700003600,start=end-3600;
    GdkRGBA dark={.red=.9,.green=.9,.blue=.9,.alpha=1};
    GdkRGBA light={.red=.1,.green=.1,.blue=.1,.alpha=1};
    cairo_surface_t *surface=cairo_image_surface_create(CAIRO_FORMAT_ARGB32,800,400);
    cairo_t *cr=cairo_create(surface);
    HostTrendSeries *s=host_trend_series_new("test","local","memory_pct");
    HostTrendPoint p;
    host_chart_draw(cr,s,end,1,800,400,&dark);
    assert(!host_chart_lookup(s,end,1,800,400,100,&p));
    assert(host_trend_add(s,start+60,40));
    assert(host_trend_add(s,start+360,50));
    assert(host_trend_add(s,start+2400,80));
    host_chart_draw(cr,s,end,1,800,400,&dark);
    assert(cairo_status(cr)==CAIRO_STATUS_SUCCESS);
    assert(host_chart_lookup(s,end,1,800,400,x_for(start+360,end),&p) && p.value==50);
    assert(!host_chart_lookup(s,end,1,800,400,x_for(start+1500,end),&p));
    assert(!host_chart_lookup(s,end,1,800,400,0,&p));
    assert(!host_chart_lookup(s,end,1,120,80,100,&p));
    host_trend_series_free(s);
    puts("PASS: empty chart, resource sample lookup, gap and plot bounds");

    HostCounterTrend *c=host_counter_trend_new("test","1.2.3");
    host_counter_trend_add(c,start+60,32,G_MAXUINT32-9,900);
    host_counter_trend_add(c,start+160,32,10,900);
    host_counter_trend_add(c,start+260,32,1010,900);
    host_counter_trend_add(c,start+360,32,1,900); /* reset */
    host_counter_trend_add(c,start+460,32,101,900);
    host_counter_trend_add(c,start+560,0,0,900); /* invalid */
    host_counter_trend_add(c,start+660,32,201,900);
    host_counter_trend_add(c,start+760,32,301,900);
    assert(c->rates->points->len==4);
    assert(host_chart_lookup(c->rates,end,1,800,400,x_for(start+100,end),&p));
    assert(p.estimated && p.interval_start==start+60 && fabs(p.value-.2)<1e-12);
    assert(!host_chart_lookup(c->rates,end,1,800,400,x_for(start+310,end),&p));
    assert(!host_chart_lookup(c->rates,end,1,800,400,x_for(start+600,end),&p));
    assert(host_chart_lookup(c->rates,end,1,800,400,x_for(start+710,end),&p) && !p.estimated && p.value==1);
    host_chart_draw(cr,c->rates,end,1,800,400,&light);
    assert(cairo_status(cr)==CAIRO_STATUS_SUCCESS);
    host_counter_trend_free(c);
    puts("PASS: rollover interval metadata, reset/invalid gaps, rate lookup and Cairo rendering");
    /* Same metric, different hosts, freshest valid collector wins, missing hosts omitted. */
    GPtrArray *data=g_ptr_array_new_with_free_func(host_trend_series_free);
    HostTrendSeries *a=host_trend_series_new("alpha","local","uptime_days");
    HostTrendSeries *a_old=host_trend_series_new("alpha","ssh","uptime_days");
    HostTrendSeries *b=host_trend_series_new("beta","ssh","uptime_days");
    HostTrendSeries *empty=host_trend_series_new("empty","local","uptime_days");
    HostTrendSeries *other=host_trend_series_new("gamma","local","memory_pct");
    assert(host_trend_add(a,start+600,10)); assert(host_trend_add(a,end-60,0.01)); /* reboot */
    assert(host_trend_add(a_old,end-120,100));
    assert(host_trend_add(b,start+600,20)); assert(host_trend_add(b,start+900,20.004));
    assert(host_trend_add(other,end-60,80));
    g_ptr_array_add(data,a_old);g_ptr_array_add(data,a);g_ptr_array_add(data,b);
    g_ptr_array_add(data,empty);g_ptr_array_add(data,other);
    GArray *group=host_chart_select(data,"uptime_days");
    assert(group->len==2 && host_chart_visible_count(group)==2);
    assert(g_array_index(group,HostChartSelection,0).series==a);
    host_chart_compare_draw(cr,group,end,1,800,400,&dark,FALSE);
    host_chart_compare_draw(cr,group,end,1,800,400,&dark,TRUE);
    assert(cairo_status(cr)==CAIRO_STATUS_SUCCESS);
    assert(host_chart_compare_lookup(group,end,1,800,400,250,HOST_CHART_BAR_TOP+1,TRUE,&p)==a);
    assert(fabs(p.value-0.01)<1e-12);
    assert(host_chart_compare_lookup(group,end,1,800,400,250,HOST_CHART_BAR_TOP+HOST_CHART_BAR_ROW+1,TRUE,&p)==b);
    assert(host_chart_compare_lookup(group,end,1,800,400,x_for(start+600,end),24+(1-20.0/50.0)*336,FALSE,&p)==b);
    g_array_index(group,HostChartSelection,0).visible=FALSE;
    assert(host_chart_visible_count(group)==1);
    assert(host_chart_compare_lookup(group,end,1,800,400,250,HOST_CHART_BAR_TOP+1,TRUE,&p)==b);
    assert(!host_chart_compare_lookup(group,end,1,800,400,250,HOST_CHART_BAR_TOP+HOST_CHART_BAR_ROW+1,TRUE,&p));
    g_array_index(group,HostChartSelection,1).visible=FALSE;
    host_chart_compare_draw(cr,group,end,1,800,400,&light,TRUE);
    assert(!host_chart_compare_lookup(group,end,1,800,400,250,50,TRUE,&p));
    g_array_unref(group);
    group=host_chart_select(data,"missing");assert(!group->len);g_array_unref(group);
    /* Tie breaks to local; no mixing of data points. */
    assert(host_trend_add(a_old,end-60,999));
    group=host_chart_select(data,"uptime_days");assert(g_array_index(group,HostChartSelection,0).series==a);g_array_unref(group);
    g_ptr_array_unref(data);
    puts("PASS: multi-host metric grouping, source deduplication, shared axes, latest bars, visibility and empty groups");
    cairo_destroy(cr); cairo_surface_destroy(surface);
    return 0;
}
