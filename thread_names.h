// Part of the aiterm project
// chunk_budget.h header file
// AITerm: Linux task names for diagnostics (alpha-3a-r3).
// By: Peter Talbott
// Assisted by OpenAI

#ifndef AITERM_THREAD_NAMES_H
#define AITERM_THREAD_NAMES_H

#include <sys/prctl.h>

// Name the calling thread, not the thread that created it. Linux allows
// 15 visible bytes plus NUL. Naming is diagnostic only; a failure must not
// interrupt the worker. GLib workers receive these names at creation.

#define SET_THREAD_NAME(name) prctl(PR_SET_NAME, (name), 0L, 0L, 0L)

#define AITERM_THREAD_MAIN                 "aiterm"
#define AITERM_THREAD_SNMP                 "aiterm-snmp"
#define AITERM_THREAD_COLLECTOR            "aiterm-hostmon"
#define AITERM_THREAD_ANALYZER             "aiterm-hostana"
#define AITERM_THREAD_HOST_DB              "aiterm-hostdb"
#define AITERM_THREAD_DB_INIT              "aiterm-db-init"
#define AITERM_THREAD_DB_HISTORY           "aiterm-db-hist"
#define AITERM_THREAD_DB_TEE               "aiterm-db-tee"
#define AITERM_THREAD_AI                   "aiterm-ai"
#define AITERM_THREAD_AI_INVESTIGATE       "aiterm-ai-inv"
#define AITERM_THREAD_PROVIDER             "aiterm-ai-test"
#define AITERM_THREAD_DIRECTIVES           "aiterm-ai-dir"
#define AITERM_THREAD_REPORT               "aiterm-report"
#define AITERM_THREAD_TEE                  "aiterm-tee"
#define AITERM_THREAD_SNMP_AI              "aiterm-snmp-ai"
#define AITERM_THREAD_UPLOAD               "aiterm-upload"
#define AITERM_THREAD_SESSION_NEW          "aiterm-ses-new"
#define AITERM_THREAD_SESSION_LIST         "aiterm-ses-list"
#define AITERM_THREAD_SESSION_SHOW         "aiterm-ses-show"
#define AITERM_THREAD_SESSION_DESC         "aiterm-ses-desc"
#define AITERM_THREAD_SESSION_LOAD         "aiterm-ses-load"
#define AITERM_THREAD_SESSION_DELETE       "aiterm-ses-del"
#define AITERM_THREAD_SESSION_DEFAULT      "aiterm-ses-def"
#define AITERM_THREAD_SESSION_NO_DEFAULT   "aiterm-ses-ndef"
#define AITERM_THREAD_POLICY_GET           "aiterm-pol-get"
#define AITERM_THREAD_POLICY_SET           "aiterm-pol-set"
#define AITERM_THREAD_POLICY_DELETE        "aiterm-pol-del"
#define AITERM_THREAD_POLICY_LIST          "aiterm-pol-list"

#endif /* AITERM_THREAD_NAMES_H */
