// Part of the aiterm project
// appcontext.h
// Header file containing all substructures 
// And home of AppContext!
// By: Peter Talbott
// With assistance from Gemini and OpenAI
// October 2026

#ifndef APPCONTEXT_H
#define APPCONTEXT_H

#include <mariadb/mysql.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <gtk/gtk.h>
#include <gio/gio.h>
#include <vte/vte.h>
#include <stdbool.h>
#include <stdint.h>
#include <json-c/json.h>
#include <pthread.h>
#include <curl/curl.h>
#include <openssl/evp.h>
#include <time.h>

#include "idle.h"
#include "host_health_logic.h"

// define some static variables
#define APP_NAME			"aiterm"
#define MAX_TABS			32
#define MAX_DLG 			16
#define MAX_SNMP_HOSTS			1024

// Host Analysis static definisions
#define MAX_HOSTS			1024
#define HOST_SYSTEMD_MAX_FAILED 	32
#define HOST_SYSTEMD_UNIT_NAME_MAX 	256

#define AITERM_WM_CLASS 		"aiterm"
#define AITERM_WM_ROLE  		"terminal"

/* Host Analysis subsystem: all host records, runtime contexts and job types.
 * Persistent contexts are owned by AppContext; per-request jobs, snapshots,
 * baselines, events and trend series retain their original independent lifetimes. */

// Define different source collectors
typedef enum {
    HOST_SOURCE_LOCAL = 0,
    HOST_SOURCE_SNMP,
    HOST_SOURCE_SSH,
    HOST_SOURCE_DATABASE
} HostSource;

/* Independent source membership; a host can be populated by many collectors. */
typedef enum {
    HOST_COLLECTOR_LOCAL   = 1u << 0,
    HOST_COLLECTOR_SNMP    = 1u << 1,
    HOST_COLLECTOR_SYSTEMD = 1u << 2,
    HOST_COLLECTOR_SSH     = 1u << 3,
    HOST_COLLECTOR_DATABASE = 1u << 4
} HostCollectorFlags;

// Different states a host may be in
typedef enum {
    HOST_UNKNOWN = 0,
    HOST_ONLINE,
    HOST_OFFLINE,
    HOST_WARNING,
    HOST_CRITICAL
} HostState;

/* Gamma-2: remote SSH settings are metadata only; no remote execution yet. */
typedef enum {
    HOST_SSH_CONFIG = 0,
    HOST_SSH_KEY,
    HOST_SSH_PASSWORD
} HostSSHAuthMethod;

typedef struct {
    char hostname[256];
    char username[128];
    char identity_file[1024];
    guint port;
    HostSSHAuthMethod auth_method;
    gboolean enabled;
} HostSSHProfile;

typedef enum {
    HOST_COLLECT_NOT_RUN = 0,
    HOST_COLLECT_OK,
    HOST_COLLECT_ERROR
} HostCollectorResult;


// Delta-4: remote Linux telemetry, separate from local collector fields.
// Epsilon-3: adaptive SSH timing, protected by host_analysis.mutex.
// Runtime-only until SSH profile persistence is implemented.
typedef struct {
    int failed_services;
    int tcp_connections;

    double cpu_percent;
    double load_avg;
    double remote_linux_load;

    long memory_used;
    long memory_total;
    long disk_used;
    long disk_total;
    long swap_used;
    long swap_total;
    long uptime_seconds;

    long long remote_linux_uptime;
    long long remote_linux_mem_total;
    long long remote_linux_mem_available;
    long long remote_linux_swap_total;
    long long remote_linux_swap_free;
    long long remote_linux_disk_total;
    long long remote_linux_disk_used;

    char hostname[256];
    char description[256];
    char systemd_error[256];
    char systemd_failed_units[HOST_SYSTEMD_MAX_FAILED][HOST_SYSTEMD_UNIT_NAME_MAX];
    char remote_linux_kernel[128];
    char remote_linux_error[256];

    time_t local_collected_at; 			/* local-only live observation; never restored */
    time_t systemd_collected_at;
    time_t last_update;
    time_t remote_linux_last_success;
    time_t remote_linux_collected_at;

    HostCollectorResult systemd_result;
    HostCollectorResult remote_linux_result;
    HostSource source;				/* legacy primary source, retained for compatibility */
    HostState state;

    guint source_flags; 			/* authoritative multi-source membership */
    guint systemd_failed_stored;
    guint ssh_last_duration_ms;
    guint ssh_recent_max_ms;
    guint ssh_timeout_seconds;
    guint ssh_success_count;
    guint ssh_timeout_count;

    unsigned long journal_errors;

    gboolean remote_linux_live; 		/* latest SSH attempt occurred this process */
    gboolean remote_linux_in_flight;
    gboolean remote_linux_valid;
} HostDetails;

typedef struct {
    gboolean sample_valid;

    char target[64];
    char oid[128];
    char label[64];
    char value[256];
    
    time_t sampled_at;

    guint host_index;
    guint counter_bits;        			/* 0 (non-counter), 32 or 64 */
 
   guint64 counter_value;     			/* exact unsigned wire value */
} HostSnmpObservation;

/* Analyzer records: independently owned by the baseline table and event queue. */
typedef struct {
    time_t at;
    double value;
    gboolean alarm;
    char *text;
    gboolean restored;				/* never compute an SNMP rate across a restart */
} HostAnalyzerBaseline;

typedef struct {
    time_t at;
    guint64 sequence;
    char *host;
    char *metric;
    char *message;
    gboolean suppressed;			/* policy suppression; retained in history */
    gboolean operator_ack;			/* explicit per-event acknowledgement */
    gboolean restored;				/* persisted evidence is not a live correlation input */
    time_t observed_at;				/* collector timestamp, distinct from event creation */
    int correlation_kind;			/* explicit adverse transition; see host_correlation_logic.h */
} HostAnalyzerEvent;

/* Persistent reporting state: protected by host mutex except immutable path/fd.
 * The analyzer worker owns file writes; revision counters track concurrent edits. */
typedef struct {
    gchar *path;
    gchar *error;
    int lock_fd;

    gboolean opened;
    gboolean writable;
    gboolean evaluating;
    gboolean shutdown_requested;

    guint64 revision;
    guint64 saved_revision;
    guint64 event_revision;
    guint64 delivered_through;

    guint restored_baselines;
    guint restored_events;

    time_t last_success;
    time_t last_periodic;
} HostReportStoreContext;

/* Analyzer runtime: lifecycle, counters and events retain the host mutex.
 * Baseline entries remain exclusively owned by the analyzer thread. */
typedef struct {
    pthread_t thread;
    gboolean started, running, requested;
    GHashTable *baselines; 			/* HostAnalyzerBaseline values */
    GQueue *events;       			/* HostAnalyzerEvent values */
    guint64 runs, total_events;
    time_t last_run;
    guint interval;
    HostReportStoreContext store;
} HostAnalyzerContext;

/* Explicitly opted-in SSH schedule; GTK main-context owned. */
typedef struct {
    GPtrArray *hosts;
    guint source; 				/* GLib main-loop timer ID */
} HostSSHScheduleContext;

/* Host policy is independent of the shifting telemetry inventory. Protected by
 * host_analysis.mutex; edits occur on the main thread. */
typedef struct {
    GKeyFile *entries;
    gchar *path;
    gboolean readable;
} HostPolicyContext;

typedef struct {
    gchar role[32];
    gchar expectation[32];
} HostPolicy;

typedef struct {
    gint64 start, end; 				/* UTC epoch seconds, half-open [start,end) */
    gchar reason[256];
} HostMaintenance;


typedef struct {
    HostDetails hosts[MAX_HOSTS];
    HostSnmpObservation *snmp_observations;
    HostAnalyzerContext analyzer;
    HostPolicyContext policy;
    HostSSHScheduleContext ssh_schedule;

    guint refresh_interval;
    guint snmp_observation_count;

    int count;

    pthread_mutex_t mutex;
    pthread_cond_t condition;
    pthread_t collector_thread;

    gboolean initialized;
    gboolean running;
    gboolean collector_started;
} HostAnalysisContext;

/* Zeta-1: dedicated Host Analysis persistence worker; connection owned by worker. */
typedef struct {
    GThread *thread;
    GAsyncQueue *queue;
    GPtrArray *reply_sources;  			/* owned GSource references; mutex protected */
    GHashTable *schedule_overrides;		/* edits before initial restore applies */
    GMutex mutex;              			/* status, admission and main-context replies */

    MYSQL *connection;         			/* worker-thread exclusive */
    guint pending_jobs;        			/* admitted jobs, including deferred/in-flight */
    guint deferred_jobs;

    gboolean restore_submitted; 		/* worker-only */
    gboolean connection_lost;   		/* worker-only error latch */
    gboolean commit_attempted;  		/* worker-only, reset for each job */
    gboolean running;
    gboolean connected;
    gboolean restore_complete;

    guint64 jobs_rejected;
    guint64 jobs_retried;
    guint64 jobs_dropped;
    guint64 connect_attempts;
    guint64 connections_established;
    guint64  connection_losses;
    guint64 uncertain_commits;
    guint64 jobs_processed;
    guint64 jobs_failed;

    gint64 next_retry_us;      			/* monotonic deadline, protected by mutex */
    gchar last_error[256];
} HostDBContext;

/* Host persistence: worker-owned jobs and main-context replies. */
typedef void (*HostDBReportCallback)(AppContext *, const char *, gpointer);
/* Chart replies are borrowed for the callback; the GUI may ref the array. */
typedef struct HostChartResult HostChartResult;
typedef void (*HostDBChartCallback)(AppContext *, const HostChartResult *, const char *, gpointer);

typedef enum {
    DB_RESTORE,
    DB_SCHEDULE,
    DB_TIMING,
    DB_SAMPLE,
    DB_COLLECTION,
    DB_HISTORY_QUERY,
    DB_CLEANUP,
    DB_OBSERVATION,
    DB_TRENDS_QUERY,
    DB_SNMP_TRENDS_QUERY,
    DB_QUIT
} HostJobType;

typedef struct {
    HostJobType type;
    HostDetails host;
    HostDBReportCallback report_callback;
    HostDBChartCallback chart_callback;

    gboolean enabled;
    gboolean success;

    guint duration_ms;
    guint hours;
    guint limit;

    char error_message[256];
    char collector[24];
    char metric[192];

    gchar *payload;

    time_t sampled_at;

    gpointer callback_data;
} HostDBJob;

typedef struct {
    AppContext *app;
    GPtrArray *hosts;
    GPtrArray *timings;
    GPtrArray *snapshots; 				/* saved SSH samples, owned by restore result */
} HostDBRestoreResult;

typedef struct {
    AppContext *app;
    gchar *report;
    HostDBReportCallback callback;
    gpointer user_data;
} HostDBReport;

/* SSH transport and remote Linux collection: one allocation per request. */
typedef struct {
    gboolean success;
    gboolean timed_out;
    guint elapsed_ms;
    gint exit_status;
    gchar *stdout_text;
    gchar *stderr_text;
    gchar *error_message;
} HostSSHResult;

typedef void (*HostSSHCompletion) (
    AppContext *app,
    const HostSSHResult *result,
    gpointer user_data
);

typedef struct {
    AppContext *app;
    GSubprocess *process;
    GCancellable *cancellable;
    HostSSHCompletion completion;
    gpointer user_data;
    guint timeout_id;
    gboolean timed_out;
    gint64 started_us;
    gchar *hostname;
    guint timeout_seconds;
} HostSSHJob;

typedef struct {
    gchar *hostname;
    gboolean quiet;
} HostRemoteJob;

/* AI reporting: main-context scheduler and per-submission completion data. */
typedef enum {
    HOST_REPORT_PERIODIC,
    HOST_REPORT_EVENT,
    HOST_REPORT_MANUAL
} HostReportType;

typedef struct {
    HostReportType type;
    guint64 through;
    guint64 event_revision;
} HostReportJob;

/* Alpha-1e: independently owned report preparation; DB callbacks carry only
 * a generation number, so cancelled/late replies cannot dereference freed jobs. */
typedef struct {
    HostReportJob report;
    GPtrArray *patterns;
    GPtrArray *snapshots;
    GPtrArray *resource_history;
    GPtrArray *snmp_history;
    guint generation;
    guint next_query;
    gint64 started_us;
    gboolean ready;
} HostReportPreparation;

/* Main-context-owned reporting scheduler; no GTK calls from analyzer workers. */
typedef struct {
    guint timer;
    guint interval_minutes;

    gint64 periodic_due;
    gint64 retry_due;

    guint64 acknowledged;
    guint64 submitted;
    guint64 succeeded;
    guint64 failed;

    gboolean periodic_enabled;
    gboolean event_enabled;
    gboolean stopping;
    gboolean in_flight;

    gchar *manual_pattern;
    HostReportPreparation *preparing;
    guint preparation_generation;
    guint64 history_timeouts;

    time_t last_success;
} HostReportContext;

/* Historical telemetry: query-owned numerical series, no global scratch buffer. */
typedef struct {
    gint64 timestamp;
    double value;
    gint64 interval_start; /* SNMP rate interval; zero for resource samples */
    gboolean estimated;   /* plausible single counter rollover */
} HostTrendPoint;

typedef struct {
    GArray *points;

    gchar *host;
    gchar *collector;
    gchar *metric;
    gchar *label; /* optional SNMP display label */

    guint counter_bits;
    guint counter_samples;
    guint counter_wraps;
    guint counter_decreases;
    guint counter_gaps;
    guint counter_invalid;
    guint counter_type_changes;

    gint64 covered_seconds;
    double weighted_mean;
} HostTrendSeries;

struct HostChartResult {
    GPtrArray *series; /* owned HostTrendSeries objects */
    gint64 end;
    guint hours;
    gboolean row_cap, series_cap;
};

typedef struct {
    AppContext *app;
    HostChartResult *result;
    gchar *error;
    HostDBChartCallback callback;
    gpointer user_data;
} HostDBChartReply;

typedef struct {
    guint count;
    guint pressure_samples;

    double minimum;
    double maximum;
    double average;
    double latest;
    double slope_per_day;

    gint64 first;
    gint64 last;
    gint64 max_gap;
    gint64 longest_pressure;
} HostTrendStats;

/* Query-owned counter accumulator; rates use the same chart-ready series.
 * Raw counter arithmetic stays unsigned/integer until the division. */
typedef struct {
    HostTrendSeries *rates;
    char label[64];             /* most recent valid sample label */
    guint bits, samples, invalid, gaps, decreases, wraps, type_changes;
    gboolean have_previous;
    guint64 previous_value;
    gint64 previous_time, first, last, covered_seconds;
    double total_delta;
} HostCounterTrend;

/* Host Analysis Manager: GTK main-context-owned window state. */
typedef struct {
    AppContext *app;
    GtkWidget *window;
    GtkWidget *details;
    GtkWidget *summary;
    GtkListStore *store;
} HostManager;

/* Comparison entries borrow immutable series owned by the chart result. */
typedef struct {
    const HostTrendSeries *series;
    double axis_max;
    gboolean visible;
} HostChartSelection;

/* Host Trends Manager: main-context-owned, no worker holds widget pointers. */
typedef struct {
    GtkWidget *window, *pattern, *kind, *period, *series, *drawing;
    GtkWidget *status, *summary, *refresh, *hover;
    GtkWidget *mode, *metric, *legend, *legend_scroll, *plot_scroll;
    GArray *comparison; /* HostChartSelection; freed before data */
    GPtrArray *data;
    gint64 end;
    guint hours;
    gboolean loading;
} HostTrendsManager;

/* 6a: read-only dashboard snapshot and main-context window ownership. */
typedef struct {
    char hostname[256], role[32], expectation[32];
    guint sources, snmp_active, snmp_disabled, snmp_fresh, snmp_held, snmp_errors, snmp_stale;
    guint pending, acknowledged, suppressed, reported;
    gint failed_services;
    gboolean systemd_error, ssh_error, maintenance, monitoring;
    gboolean fresh_local, fresh_ssh;
    time_t last_live, resource_at;
    double memory, disk, swap;
    const char *resource_source; /* immutable literal */
    HostHealthState state;
} HostHealthRow;

typedef struct {
    GArray *rows; /* HostHealthRow values */
    time_t at;
    gboolean host_running, analyzer_running, snmp_running, policy_readable;
    const char *checkpoint_status, *forwarding_status; /* immutable literals */
    unsigned host_window, snmp_window;
    guint pending, acknowledged, suppressed, reported;
} HostHealthSnapshot;

typedef struct {
    AppContext *app;
    GtkWidget *window, *summary, *search, *filter, *tree, *details, *auto_refresh, *trends;
    GtkListStore *store;
    HostHealthSnapshot *snapshot;
    guint timer;
} HostHealthManager;

/* End Host Analysis subsystem types. */

// 0.9.13-omega
// moved from config.h
typedef struct {
    const char *config_name;
    char **key_ptr;
} ProviderKeyEntry;

// Added 0.9.11-gamma
// Structure for auto_chunk
typedef struct {
    gboolean enabled;
    gboolean initialized;

    /* Configuration */
    gsize max_chunk;
    gsize overlap;

    /* Current payload state */
    gsize original_size;
    gsize chunk_count;
    gsize current_chunk;
    gsize current_chunk_size;

    /* Runtime status */
    gboolean was_chunked;
    gboolean processing;
    gboolean complete;

    /* Statistics */
    gsize total_bytes;
    gsize bytes_processed;
} ChunkContext;

// Added 0.9.9-beta
// Structure for ansi colors to be used 
// for the debug output to a console TTY
typedef struct {
    const char *red;
    const char *yellow;
    const char *green;
    const char *blue;
    const char *purple;
    const char *orange;
    const char *cyan;
    const char *lt_red;
    const char *lt_green;
    const char *lt_blue;
    const char *lt_purple;
    const char *normal;
} ANSI_Color;

// Moved from ratelimit.h
typedef struct {
    gint64 last_request_time;
    int requests_per_minute;
    pthread_mutex_t lock;
} RateLimiter;

// Added 0.9.7-Delta
// this is where we start ai snmp monitoring!!
// I do believe this is a briliant idea!
// Individual OID / Target Definition
typedef struct SnmpMetric {
    int id;		      // Primary Key ID from snmp_targets table
    char label[64];           // e.g., "Edge-Router CPU Usage"
    char ip_address[64];      // Target IP / Hostname
    char community[64];       // SNMP v2c Community String (e.g., "public")
    char oid_str[128];        // Numerical OID string (e.g., "1.3.6.1.4.1.2021.10.1.3.1")
    char last_value[256];     // Last polled string representation
    gboolean is_active;       // Individual target toggle
    gboolean alert_flag;      // Set TRUE if value crosses threshold
    time_t last_updated;      // Unix timestamp of last successful poll
    gboolean sample_valid;
    guint counter_bits;
    guint64 counter_value;
    gboolean hold_skipped;       // No request attempted because of temporary hold
} SnmpHost;

// Shared runtime timeout state for an address/community, never persisted to SQL.
typedef struct {
    char address[64];
    char community[64];
    unsigned streak;
    int64_t retry_at;
    guint64 generation; // A manual reset invalidates only this identity
} SnmpTimeoutHold;
/* SNMP forwarding: the poller owns publication under SnmpContext.lock;
 * the GTK main thread owns scheduling, configuration and worker lifetime. */
typedef struct {
    struct AppContext *app;
    gchar *payload;
    gchar *response;
    gchar *history_uuid;
    gint done;
} SnmpForwardJob;

typedef struct {
    gchar *snapshot;             /* protected by SnmpContext.lock */
    guint64 generation;          /* protected by SnmpContext.lock */
    guint64 target_revision;     /* changed when target definitions change */
    gint64 snapshot_us;          /* monotonic completion time, same lock */
    gboolean automatic;
    gboolean pending;
    gint interval_sec;
    guint timer;
    guint64 last_generation;
    gint64 last_attempt_us;
    gint64 retry_after_us;
    guint64 started, completed, failed;
    GThread *worker;
    SnmpForwardJob *job;
} SnmpForwardContext;

// Master Subsystem Context
typedef struct SnmpContext {
    GList *metrics;              // Double-linked list of SnmpMetric pointers

    pthread_mutex_t lock;        // Mutex protecting metrics list & last_value reads
    pthread_t poller_thread;     // Background poller thread reference
    pthread_cond_t poller_cond;  // Wakes poller immediately during shutdown/config changes

    gboolean loop_running;       // Thread loop controller flag
    gboolean initialized;        // SNMP mutex/condition initialization complete
    gboolean enable_gemini_feed; // Legacy config name: provider-neutral forwarding master
    SnmpForwardContext forward;

    int poll_interval_sec;       // Global polling cycle interval (default: 10s)
    unsigned timeout_threshold; // 0 disables temporary suppression
    unsigned timeout_hold_sec;
    guint64 hold_generation;    // Ignore policy updates from an older in-flight request
    guint hold_count;
    SnmpTimeoutHold holds[MAX_SNMP_HOSTS];
    
    // Quick telemetry stats
    guint total_targets;
    guint active_alerts;

    char *payload;
} SnmpData;


//added 0.9.6-lambda
typedef struct {
    GtkWidget *dialog;
    GtkWidget *check_policy;
    GtkWidget *combo_action;
    char *command_text;
    gboolean active;
    int target_pane_id;
    int slot_id;
} exe_dlg;

typedef struct {
    struct ifaddrs *ifaddr;
    struct ifaddrs *ifa;
} NetworkConfig;

//Added 0.9.6-omega
/* Sub-structure dedicated to AI Retry configuration */
typedef struct {
    gboolean is_enabled;
    int max_retries;
    int delay_sec;
} AIRetryConfig;

// Added 0.9.6-omega
/* Sub-structure dedicated to AI Retry runtime state & metrics */
typedef struct {
    AIRetryConfig config;
    guint64 total_retries_executed;
} AIRetryState;

// Structure to govern opening and closing o tabs
// Added 0.9.6
typedef struct {
    // Identity & DB Sync
    char *tab_id;                // Stable UI identity; survives notebook reordering
    char *session_uuid;          // Unique session ID for this tab
    char *custom_title;          // Label title on the GTK notebook tab
    char *model_override;        // Per-tab AI model selection (NULL = use global default)

    // Session-specific booleans (Tab-level state)
    gboolean is_active;
    gboolean close_tab_button_enabled;
    gboolean load_from_session;
    gboolean double_click_new_tab;
    gboolean enable_auto_all;
    gboolean enable_autoreply;
    gboolean enable_autoexe;
    gboolean enable_debug;
    gboolean enable_tee;
    gboolean enable_noise_filter;
    gboolean enable_smart_cache;
    gboolean enable_ratelimit;
    gboolean enable_session_write_global;
    gboolean enable_session_read_global;
    gboolean enable_xml_payload_tagging;
    gboolean enable_snmp_ticker;

    // UI Widgets bound to this specific tab
    GtkWidget *vte;              // VTE Terminal widget
    GtkWidget *tab_label_box;    // Container for label + close button
    GtkWidget *label;            // GTK Label widget
    GtkWidget *close_btn;        // GTK Close Button
    GtkWidget *box_container;    // Outer box for this tab's layout
    GtkWidget *search_bar;       // Per-tab search bar
    GtkWidget *search_entry;     // Per-tab search entry field
} TabSettings;

// enum of supported AI APIs
typedef enum {
    /* OpenAI Chat Completions compatible APIs: OpenAI, Groq, OpenRouter,
     * Mistral, Ollama and other compatible endpoints. */
    PROVIDER_KIND_OPENAI_CHAT,
    PROVIDER_KIND_GEMINI_GENERATE
} ProviderKind;

// enum of all different tag types
typedef enum {
    TAG_NONE,       // Don't wrap in XML
    TAG_HISTORY,    // For DB-loaded Assistant context
    TAG_MEMORY,     // For DB-loaded User history
    TAG_LOG_DUMP,   // For real-time Tee data
    TAG_SYSTEM,	    // Meta-data. warninggs, system state
    TAG_STATUS,      // For UI labels/status bars (non-AI-fed)
    TAG_USER,        // Current user instruction/input
    TAG_SNMP,        // SNMP telemetry payload
    TAG_FILE         // Uploaded text, not terminal output
} TagType;

// Configuration of AI Provider
typedef struct {
    char *name;
    char *model;
    char *api_key;
    char *base_url;
    char *endpoint;
    char *auth_header;
    char *auth_scheme;
    char *query_key_name;
    char *provider;
    ProviderKind kind;
    gboolean api_key_in_query;
} ProviderConfig;

// Structure for XML Tag Payloads
typedef struct {
    TagType type;
    char *database_timestamp;
    gboolean tagging_enabled;
} TagPayload;

// SessionContext structure for session management
typedef struct {
    char *session_uuid;
    GtkListStore *session_list_store;

    GString *history_cache;
    GString *description;
    GString tagged_buffer;

    gboolean is_seeded;
    gboolean write_to_global;  // TRUE: writes history to GLOBAL 0000... UUID
    gboolean read_from_global; // TRUE: AI sees the 0000... UUID stream
    gboolean cfg_loaded_write_to_global;
    gboolean cfg_loaded_read_from_global;

    time_t last_sync;
    int last_sent_db_id;
} SessionContext;

// Local "Cache" storage for noise filtes stored in mysql
// Added 0.9.4
typedef struct {
    GtkListStore *filters;              // GTK/UI representation, main thread only
    long count;
    GPtrArray *patterns;                // Thread-safe immutable snapshots for workers
    GMutex patterns_mutex;
} NoiseFilter;

// Structure of GtkWidgets for the window, the vterm, and all the toggles
typedef struct {
    GtkWidget *window;
    GtkWidget *vterm;
    GtkWidget *notebook;

    // Unified Toggle Menu Item Pointers
    GtkWidget *toggle_auto_all;
    GtkWidget *toggle_autoreply;
    GtkWidget *toggle_autoexe;
    GtkWidget *toggle_debug;
    GtkWidget *toggle_idle;
    GtkWidget *toggle_tee;
    GtkWidget *toggle_noise_filter;
    GtkWidget *toggle_smart_cache;
    GtkWidget *toggle_ratelimit;
    GtkWidget *toggle_session_write_global;
    GtkWidget *toggle_session_read_global;
    GtkWidget *toggle_xml_payload_tagging;
    GtkWidget *toggle_session_config;
    GtkWidget *toggle_autoretry;
    GtkWidget *toggle_snmp_payload;
    GtkWidget *toggle_snmp_ticker;
    GtkWidget *toggle_host_analysis;
} UIComponents;

// Structure containing all GtkWidgets of Manager Windows
// Added 0.9.4
typedef struct {
    GtkWidget *policy;
    GtkWidget *session;
    GtkWidget *noise;
    GtkWidget *history;
    GtkWidget *snmp;
    GtkWidget *provider;

    HostManager *host_analysis; /* main-context owned; NULL when closed */
    HostTrendsManager *host_trends;
    HostHealthManager *host_health;
    guint host_trends_generation; /* survives window destruction/reopening */
} ManagerWindows;

// Structure containing Local Command History
// Added 0.9.4
typedef struct {
    GPtrArray *cmd_history;      	// Dynamic string array from GLib
    int history_index;          	// Current position in history cycle
    char *history_temp_entry;
} LocalCommand;

// Dedicated sub-structure for tracking API resource metrics
// Added 0.9.5
typedef struct {
    GtkWidget *bar;         		// The actual GTK progress bar widget pointer
    long current;           		// Accumulated session tokens currently active
    long max;               		// Absolute ceiling boundary for the active model
    long last;              		// Exact token weight consumed by the immediate last prompt
} TokenTracker;

// Dedicated sub-structure for Smart Cache
// Added 0.9.5-alpha
typedef struct {
    int ttl_seconds;           		// Lifetime duration
    int cached_token_count;    		// Tokens currently stored in cache
    int turn_count;            		// Number of historical db rows frozen in this cache
    int min_token_floor;       		// Threshold required before triggering cache

    char prefix_fingerprint[65]; 	// SHA-256 of the newest row frozen in the cache

    char *id;                  		// Active "cachedContents/xxxx" handle
    char *name;                		// Resource ID (e.g. "cachedContents/1234567890")
    char *system_instruction;  		// System prompt pinned to this cache session
    char *directive_interaction_id;
    char *directive_model;
    char *cache_model;         		// Model the cache was built for (caches are model-bound)

    time_t created_at;         		// Local creation timestamp
    time_t create_retry_after; 		// Do not retry a failed create before this time
    time_t directive_created_at;

    long min_token_threshold;  		// Minimum token count boundary

    gboolean is_valid;         		// Active valid cache flag
    gboolean directive_active;
} GeminiCacheState;


// Sub-structure for Export Configurations
// Added 0.9.7-alpha
typedef struct {
    char *console_export_path;
    char *ai_export_path;
    gboolean include_timestamps;
    gboolean format_as_json;
} ExportConfig;

// Sub-structure for Print Configurations
// Added 0.9.7-alpha
typedef struct {
    GtkPrintSettings *settings;
    GtkPageSetup *page_setup;
    gboolean print_selection_only;
} PrintConfig;

// Moved all system booleans to it's own structure
// Added 0.9.5-omega
typedef struct {
    gint ai_busy;
    gint is_processing;

    gboolean debug_mode;
    gboolean debug_mode_override;
    gboolean tee_enabled;
    gboolean autoreply_enabled;
    gboolean auto_execute_enabled;
    gboolean ratelimit_enabled;
    gboolean smart_cache_enabled;
    gboolean noise_filter_enabled;
    gboolean mysql_busy;
    gboolean db_initialized;
    gboolean is_initializing;
    gboolean xml_payload_tagging_enabled; // Added 0.9.7-alpha
    gboolean session_write_global;        // Added 0.9.7-alpha
    gboolean session_read_global;         // Added 0.9.7-alpha
    gboolean load_from_session; 	  // Added 0.9.7-alpha
    gboolean host_analysis_enabled;	  // Added 0.9.15-alpha	
    gboolean snmp_ticker_enabled;	  // Added 0.9.8-tau-5
    gboolean is_network_available;	  // Added 0.9.9-beta
    gboolean offline_override;		  // Added 0.9.9-beta
    gboolean debug_color;		  // Added 0.9.9-beta
    gboolean debug_tty;			  // Added 0.9.9-beta
    gboolean force_bw;			  // Added 0.9.12-beta-2
} SystemBooleans;

// All main GUI related variable structure
// Added 0.9.5-omega
typedef struct {
    GtkCssProvider *ai_css_provider;

    GtkWidget *window;
    GtkWidget *notebook;
    GtkWidget *terminal_view;
    GtkWidget *gemini_view;
    GtkWidget *entry;
    GtkWidget *status_label;
    GtkWidget *tee_menu_item;
    GtkWidget *autoreply_menu_item;
    GtkWidget *snmp_ticker_label;

    double transparency;
    double ai_transparency;

    char *terminal_font;
    char *ai_font;
    char *snmp_ticker_text;

    gunichar *snmp_ticker_chars;	// Cached UTF-8 -> UCS-4 ticker text
    glong snmp_ticker_len;         	// Cached Unicode character count
    size_t snmp_ticker_offset;
    guint snmp_ticker_timer_id;
    gboolean ai_scroll_pending;         // Coalesces redundant GTK scroll-idle callbacks
} SysWidgets;

// Structure for controlling what process has access to the database
// Added 0.9.5-omega
typedef struct {
    pthread_mutex_t db_mutex;
    pthread_mutex_t session_mutex;
    pthread_mutex_t db_init_mutex;
    pthread_cond_t db_init_cond;
    pthread_t db_init_thread;
    gboolean db_init_thread_started;
    GMutex buffer_mutex;

} ResourceControl;

// Global MySQL Database variables
// Added 0.9.5-omega
typedef struct {
    MYSQL *global_db_conn;

    char *db_host;
    char *db_user;
    char *db_pass;
    char *db_name;

    long last_row;
    long last_col;
    long last_processed_row;
    long last_sent_db_id;

    int sequence_id;
    int silence_ticks;

} SQL_DataBase;

// Misc runtime variables
// Added 0.9.5-omega
typedef struct {
    GString *tee_accumulator;
    char *untagged_text;
    char *cache;
    char *model;
    int active_dialog_count;
    GQueue *cmd_queue;      
    GQueue *pending_autoexec_queue;    			// Added 0.9.8-alpha Store chained commands safely
    gboolean is_command_running;       			// Added 0.9.8-alpha IS the terminal busy
    gboolean ticker_completed;         			// SNMP ticker: TRUE when full payload has completed one pass
} RunTimeVariables;

// Security configuration
// Added 0.9.5-omega
typedef struct {
    char *master_key;

    /* 0.9.11-alpha: every provider has its own credential slot.
     * These are the authoritative in-memory API credentials.  Keeping the
     * credentials as explicit AppContext fields makes provider switching
     * deterministic and prevents one provider's key from following another. */
    char *openai_key;
    char *gemini_key;
    char *groq_key;
    char *openrouter_key;
    char *mistral_key;
    char *claude_key;
    char *ollama_key;
    char *custom_key;
} SecurityConfig;

// AppContext the backbone of this entire application used by almost all functions
// Constantly being updated
// Completely modularized AppContext: 0.9.5-omega
// Gemini stated: `AppContext` root now exclusively acts as a "Table of Contents" for your sub-systems.
// Synchronization state for the active provider configuration.
// Reach it as app->provider_runtime.<member>.
typedef struct {
    GMutex   mutex;               			// Protects short provider-config snapshots only
    GCond    cond;                			// Coordinates worker-side directive ordering
    gboolean directives_pending;  			// A directive send is outstanding for this generation
    guint64  generation;          			// Changes whenever active provider configuration changes
} ProviderRuntime;

/* Main thread owns worker handle, timer and job lifetime; worker owns result
 * until done is published atomically. Cancellation/progress are atomic. */
typedef struct {
    struct AppContext *app;
    gchar *filename;
    gchar *result;
    gint cancelled, done, completed_chunks, total_chunks;
} FileUploadJob;

typedef struct {
    GThread *worker;
    FileUploadJob *job;
    GtkWidget *chooser; 				/* GTK main-thread ownership only */
    guint timer;
} FileUploadContext;

typedef struct AppContext {
    ANSI_Color		ansi;				// colorize the debug messages
    ChunkContext	chunk;				// autochunk for splitting large payloads
    ResourceControl	access;				// Control over multi-threaded DB resources
    RunTimeVariables	aiterm_runtime;			// Misc runtime buffers and command queues
    SQL_DataBase	database;			// MySQL database connection and counters
    exe_dlg		exec_dialog[MAX_DLG];		// Embedded execution dialog array
    ExportConfig	export_opts;			// Data export settings
    GeminiCacheState	gemini_cache;			// Smart Cache state and token tracking
    SysWidgets		gui;				// Core system GUI widgets and theme providers
    FileUploadContext   file_upload;			// Structure for handling uploading files
    HostDBContext	hostdb;		                // Dedicated Host Analysis MariaDB worker
    HostReportContext	host_report;			// Structure for host reports
    HostAnalysisContext host_analysis;			// Subsystem for storing multiple host statistics
    RateLimiter		limiter;			// API rate-limiting structures
    LocalCommand	local;				// Shell command history cache
    ManagerWindows	manager;			// Handles for various windows
    NetworkConfig	net;				// System interface network configuration
    NoiseFilter		noise;				// Active noise filter rules loaded from DB
    PrintConfig		print_opts;			// GTK printer configurations
    ProviderConfig	provider_config;		// AI backend API parameters (Gemini / OpenAI)
    ProviderRuntime	provider_runtime;		// Provider-config synchronization (mutex, cond, generation)
    AIRetryConfig	retry_config;			// Backoff/retry settings for API calls
    AIRetryState	retry_state;			// Runtime execution counters for API retries
    SecurityConfig	security;			// Encrypted keys and security master tokens
    SessionContext	session;			// Active UUID session parameters and log buffers
    SnmpData		SnmpContext;			// Master SNMP subsystem and thread controller
    SnmpHost 		SnmpMetric[MAX_SNMP_HOSTS];	// Array of target SNMP polling hosts
    SystemBooleans	sys;				// Global feature flags and system state booleans
    TabSettings		tabs[MAX_TABS];			// Notebook tab array and per-tab VTE instances
    TokenTracker	tokens;				// Active token consumption progress tracker
    UIComponents	ui;				// GTK menu item pointers and system toggles
    TagPayload		xml;				// XML tag wrapper configurations for AI feeds
    IdleState		idle;				// Idle detection / automatic toggle suspension
} AppContext;

// AIThreadData threaded sending data backbone
typedef struct {
    AppContext *app;
    char *prompt;
    char *original_prompt; /* User text before tab-awareness instructions are added. */
    char *terminal_context;
    long last_sent_db_id; // Added here for thread tracking
    guint investigation_step; /* Number of targeted inspections already performed. */
} AIThreadData;

// AIResponseData Threaded response data backbone
typedef struct {
    AppContext *app;
    char *response_text;
    char *original_prompt;
    char *requested_tab_id; /* Stable tab UUID requested by AI; NULL means no navigation. */
    char *requested_inspect_tab_id; /* Stable tab UUID for a targeted context follow-up. */
    char *terminal_context; /* Retained context for bounded multi-step investigation. */
    guint investigation_step;
    long last_sent_db_id; // Added here for thread tracking
} AIResponseData;

#endif
