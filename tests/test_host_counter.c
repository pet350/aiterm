/* Alpha-1d: deterministic counter parsing and rate regression tests. */
#include "../host_trends.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

static void near(double actual, double expected)
{
    assert(fabs(actual-expected)<1e-9);
}

int main(void)
{
    guint bits;
    guint64 v;
    assert(host_counter_parse(NULL,NULL,"Counter32: 4294967295",&bits,&v));
    assert(bits==32 && v==G_MAXUINT32);
    assert(host_counter_parse(NULL,NULL,"Counter64: 18446744073709551615",&bits,&v));
    assert(bits==64 && v==G_MAXUINT64);
    assert(host_counter_parse("64","9007199254740993","untyped",&bits,&v));
    assert(v==G_GUINT64_CONSTANT(9007199254740993));
    assert(host_counter_parse(NULL,NULL,"Counter: 0",&bits,&v) && bits==32 && v==0);
    assert(!host_counter_parse(NULL,NULL,"Counter32: 4294967296",&bits,&v));
    assert(!host_counter_parse(NULL,NULL,"Counter64: 18446744073709551616",&bits,&v));
    assert(!host_counter_parse(NULL,NULL,"Counter32: -1",&bits,&v));
    assert(!host_counter_parse(NULL,NULL,"Counter32: 123xyz",&bits,&v));
    assert(!host_counter_parse(NULL,NULL,"Gauge32: 42",&bits,&v));
    assert(!host_counter_parse(NULL,NULL,"Timeticks: (100) 0:00:01.00",&bits,&v));
    assert(!host_counter_parse(NULL,NULL,"123",&bits,&v));
    assert(!host_counter_parse("0",NULL,"Counter32: 123",&bits,&v));
    puts("PASS: typed parsing, exact unsigned values, overflow and non-counter rejection");

    HostCounterTrend *c=host_counter_trend_new("test","1.2.3");
    HostTrendStats st;
    host_counter_trend_add(c,100,64,G_GUINT64_CONSTANT(9007199254740993),900);
    host_counter_trend_add(c,110,64,G_GUINT64_CONSTANT(9007199254741003),900);
    host_counter_trend_add(c,140,64,G_GUINT64_CONSTANT(9007199254741063),900);
    assert(host_trend_stats(c->rates,&st));
    assert(st.count==2 && c->covered_seconds==40);
    near(st.minimum,1); near(st.maximum,2); near(c->total_delta/c->covered_seconds,1.75);
    host_counter_trend_add(c,140,64,123,900);
    host_counter_trend_add(c,139,64,123,900);
    assert(c->samples==3 && c->rates->points->len==2);
    puts("PASS: exact deltas above 2^53, irregular interval weighting, duplicate/out-of-order rejection");
    host_counter_trend_free(c);

    c=host_counter_trend_new("test","wrap32");
    host_counter_trend_add(c,100,32,G_MAXUINT32-9,900);
    host_counter_trend_add(c,110,32,10,900);
    assert(c->wraps==1 && c->decreases==0);
    assert(host_trend_stats(c->rates,&st)); near(st.latest,2);
    host_counter_trend_add(c,120,32,5,900);
    assert(c->decreases==1 && c->rates->points->len==1);
    host_counter_trend_add(c,130,32,15,900);
    assert(host_trend_stats(c->rates,&st)); near(st.latest,1);
    puts("PASS: probable Counter32 rollover, reset candidate, recovery after discontinuity");
    host_counter_trend_free(c);

    c=host_counter_trend_new("test","wrap64");
    host_counter_trend_add(c,100,64,G_MAXUINT64-9,900);
    host_counter_trend_add(c,110,64,10,900);
    assert(c->wraps==1 && host_trend_stats(c->rates,&st)); near(st.latest,2);
    host_counter_trend_add(c,120,0,0,900);
    host_counter_trend_add(c,130,64,20,900);
    host_counter_trend_add(c,1040,64,30,900);
    host_counter_trend_add(c,1050,32,40,900);
    host_counter_trend_add(c,1060,32,40,900);
    assert(c->invalid==1 && c->gaps==1 && c->type_changes==1);
    assert(host_trend_stats(c->rates,&st) && st.count==2); near(st.latest,0);
    puts("PASS: Counter64 rollover, invalid sample, long gap, width change, zero rate");
    host_counter_trend_free(c);

    c=host_counter_trend_new("test","single");
    host_counter_trend_add(c,100,32,12,900);
    assert(!host_trend_stats(c->rates,&st));
    host_counter_trend_free(c);
    puts("PASS: insufficient samples");
    return 0;
}
