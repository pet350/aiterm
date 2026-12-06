/* ratelimit.c                                  */
/* Part of project: aiterm                      */
/* C Program file to hale AI ratelimiting       */
/* By: Peter Talbott                            */
/* With assistance from Gemini and OpenAI       */
/* April, May 2026                              */

#include "ratelimit.h"
#include "file_upload.h"
#include <unistd.h>
#include <stdio.h>
#include <pthread.h>
#include <stdlib.h>
#include <gtk/gtk.h>
#include "utils.h"
#include "update.h"
#include "tee_handler.h"

void ratelimit_init(RateLimiter *rl, int rpm) {
    rl->last_request_time = 0;
    rl->requests_per_minute = rpm;
    pthread_mutex_init(&rl->lock, NULL);
}

bool ratelimit_check(RateLimiter *rl) {
    pthread_mutex_lock(&rl->lock);
    DEBUG_PRINT("[%s DEBUG %s]: [%sRATELIMIT CHECK%s]: %sLocked mutex%s\n",
	global_app->ansi.lt_purple, global_app->ansi.normal, global_app->ansi.cyan, global_app->ansi.normal,
        global_app->ansi.lt_green, global_app->ansi.normal);

    // FIXED: Defensive Guard against divide-by-zero crashes
    if (rl->requests_per_minute <= 0) {
        pthread_mutex_unlock(&rl->lock);
        DEBUG_PRINT("[%s DEBUG %s]: [%sRATELIMIT CHECK%s]: %sUnlocked mutex (RPM is 0, passing through)%s\n",
	    global_app->ansi.lt_purple, global_app->ansi.normal, global_app->ansi.cyan, global_app->ansi.normal,
            global_app->ansi.lt_green, global_app->ansi.normal);
        return true; 
    }

    gint64 now = g_get_monotonic_time(); // Microseconds, monotonic
    gint64 interval = (60 * 1000000) / rl->requests_per_minute;

    if (now - rl->last_request_time < interval) {
        pthread_mutex_unlock(&rl->lock);
        DEBUG_PRINT("[%s DEBUG %s]: [%sRATELIMIT CHECK%s]: %sUnlocked mutex (Rate limited)%s\n",
	    global_app->ansi.lt_purple, global_app->ansi.normal, global_app->ansi.cyan, global_app->ansi.normal,
            global_app->ansi.lt_green, global_app->ansi.normal);
        return false;
    }

    rl->last_request_time = now;
    pthread_mutex_unlock(&rl->lock);
    DEBUG_PRINT("[%s DEBUG %s]: [%sRATELIMIT CHECK%s]: %sUnlocked mutex (Success)%s\n",
	global_app->ansi.lt_purple, global_app->ansi.normal, global_app->ansi.cyan, global_app->ansi.normal,
        global_app->ansi.lt_green, global_app->ansi.normal);
    return true;
}

void ratelimit_wait_if_needed(RateLimiter *rl) {
    // You can call this before making an API request
    while (!file_upload_cancelled() && !ratelimit_check(rl)) {
        if (file_upload_worker_active()) g_usleep(100000); else sleep(1); // Wait 1 second and try checking again
    }
}
