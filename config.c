// part of aiterm project
// config.c
// Various utilities used in this project
// By: Peter Talbott
// Assisted by: Gemini
// May 2026, june 2026, july 2026, August 2026

#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <json-c/json.h>
#include <vte/vte.h>
#include <mariadb/mysql.h>

#include "utils.h"
#include "gui.h"
#include "openai.h"
#include "crypto.h" // Add this include
#include "update.h"
#include "tee_handler.h"
#include "ratelimit.h"
#include "commands.h"
#include "noisefilter.h"
#include "config.h"
#include "menu.h"
#include "environment.h"
#include "host_analysis.h"
#include "host_report.h"
#include "snmp_manager.h"
#include "snmp_hold_logic.h"
#include "snmp_forward.h"

static const char *CONFIG_FILE_VERSION="1.3";

/* Each expansion owns a separate stack buffer for its enclosing block.
 * No heap allocation or shared static scratch buffer is needed. */
static char *format_loaded_prefix(AppContext *app, char *out, size_t len) {
    snprintf(out, len, "[%s DEBUG %s]: [%sLoaded%s]%s",
        app->ansi.lt_purple, app->ansi.normal, app->ansi.cyan, app->ansi.normal, app->ansi.yellow);
    return out;
}

// Return ansi colored debug and decrypted
static char *format_decrypted_prefix(AppContext *app, char *out, size_t len) {
    snprintf(out, len, "[%s DEBUG %s]: [%sDECRYPTED%s]  [%sAES_256_CBC%s] %s",
        app->ansi.lt_purple, app->ansi.normal, app->ansi.cyan, app->ansi.normal, app->ansi.lt_red, app->ansi.normal, app->ansi.yellow);
    return out;
}

// Return ansi colored debug override
static char *format_override_prefix(AppContext *app, char *out, size_t len) {
    snprintf(out, len, "[%s DEBUG %s]: [%sOVERRIDE%s] %s",
        app->ansi.lt_purple, app->ansi.normal, app->ansi.lt_red, app->ansi.normal, app->ansi.yellow); 
    return out;
}

// Return ansi green "On"
static char *format_on_val(AppContext *app, char *out, size_t len) {
    snprintf(out, len, "%sOn%s", app->ansi.green, app->ansi.yellow);
    return out;
}

// Return ansi red "Off"
static char *format_off_val(AppContext *app, char *out, size_t len) {
    snprintf(out, len, "%sOff%s", app->ansi.red, app->ansi.yellow);
    return out;
}

static char *format_skip_val(AppContext *app, char *out, size_t len) {
    snprintf(out, len, "[%s DEBUG %s]: [%sSKIP%s] %s",
	app->ansi.lt_purple, app->ansi.normal, app->ansi.cyan, app->ansi.normal, app->ansi.yellow);
    return out;
}

#define LOADED_PREFIX(app) format_loaded_prefix((app), (char[64]){0}, 64)
#define DECRYPTED_PREFIX(app) format_decrypted_prefix((app), (char[128]){0}, 128)
#define OVERRIDE_PREFIX(app) format_override_prefix((app), (char[128]){0}, 128)
#define ON_VAL(app) format_on_val((app), (char[32]){0}, 32)
#define OFF_VAL(app) format_off_val((app), (char[32]){0}, 32)
#define SKIP_VAL(app) format_skip_val((app), (char[128]){0}, 128)

// Function to save config file
void save_config(AppContext *app) {
    const char *lt_pl G_GNUC_UNUSED = app->ansi.lt_purple;
    const char *cy G_GNUC_UNUSED = app->ansi.cyan;
    const char *yl G_GNUC_UNUSED = app->ansi.yellow;
    const char *gr G_GNUC_UNUSED = app->ansi.green;
    const char *red G_GNUC_UNUSED = app->ansi.red;
    const char *nml G_GNUC_UNUSED = app->ansi.normal;

    FILE *fp = fopen(CONFIG_FILE, "w");

    if (!fp) {
        DEBUG_PRINT("[ %sDEBUG%s ]: [%sConfig%s] %sError%s opening config file for writing%s\n",
		lt_pl, nml, cy, nml, red, yl, nml);
        return;
    }

    fprintf(fp, "# part of aiterm project\n");
    fprintf(fp, "# aiterm.conf version: %s\n", CONFIG_FILE_VERSION);
    fprintf(fp, "# Configuration file for aiterm\n");
    fprintf(fp, "# WARNING: Any changes made to this file will be overwritten\n\n");
    fprintf(fp, "color=%d\n", app->sys.debug_color);
    fprintf(fp, "provider=%s\n", app->provider_config.provider ? app->provider_config.provider : "gemini");
    fprintf(fp, "model=%s\n", app->aiterm_runtime.model ? app->aiterm_runtime.model : "gemini-flash-latest");
    fprintf(fp, "provider_base_url=%s\n", app->provider_config.base_url ? app->provider_config.base_url : "");
    fprintf(fp, "provider_endpoint=%s\n", app->provider_config.endpoint ? app->provider_config.endpoint : "");
    fprintf(fp, "provider_auth_header=%s\n", app->provider_config.auth_header ? app->provider_config.auth_header : "");
    fprintf(fp, "provider_auth_scheme=%s\n", app->provider_config.auth_scheme ? app->provider_config.auth_scheme : "");
    fprintf(fp, "provider_query_key=%s\n", app->provider_config.query_key_name ? app->provider_config.query_key_name : "");
    fprintf(fp, "provider_api_key_in_query=%d\n", app->provider_config.api_key_in_query);

    /* 0.9.11-alpha: persist one encrypted key per provider.  These names
     * map directly to AppContext.security fields. */
    const char *known_providers[] = {
        "openai", "gemini", "groq", "openrouter", "mistral", "claude", "ollama", "custom", NULL
    };
    for (int i = 0; known_providers[i]; ++i) {
        const char *key = get_provider_api_key(app, known_providers[i]);
        char *config_name = provider_key_env_name(known_providers[i]);
        char *encrypted = crypt_to_hex(key ? key : "", app->security.master_key);
        fprintf(fp, "%s=%s\n", config_name, encrypted ? encrypted : "");
        g_free(config_name);
        g_free(encrypted);
    }

    /* Legacy api_key= is intentionally no longer written.  load_config still
     * understands it so older 0.9.x configuration files continue to work. */
    fprintf(fp, "db_host=%s\n", app->database.db_host ? app->database.db_host : "localhost");
    fprintf(fp, "db_user=%s\n", app->database.db_user ? app->database.db_user : "root");

    // NEW: Encrypt the in-memory plaintext password before writing to file
    char *encrypted_pass = crypt_to_hex(app->database.db_pass ? app->database.db_pass : "", app->security.master_key);
    if (encrypted_pass) {
        fprintf(fp, "db_pass=%s\n", encrypted_pass);
        free(encrypted_pass);
    } else {
        fprintf(fp, "db_pass=\n");
    }

    fprintf(fp, "db_name=%s\n", app->database.db_name ? app->database.db_name : "aiterm_db");
    fprintf(fp, "term_transparency=%f\n", app->gui.transparency);
    fprintf(fp, "ai_transparency=%f\n", app->gui.ai_transparency);
    fprintf(fp, "terminal_font=%s\n", app->gui.terminal_font);
    fprintf(fp, "ai_font=%s\n", app->gui.ai_font);
    fprintf(fp, "tee_enabled=%d\n", app->sys.tee_enabled);
    fprintf(fp, "autoreply_enabled=%d\n", app->sys.autoreply_enabled);
    fprintf(fp, "auto_execute_enabled=%d\n", app->sys.auto_execute_enabled);
    fprintf(fp, "ratelimit_enabled=%d\n", app->sys.ratelimit_enabled);
    fprintf(fp, "rpm=%d\n", app->limiter.requests_per_minute);
    fprintf(fp, "smart_cache_enabled=%d\n", app->sys.smart_cache_enabled);
    fprintf(fp, "write_to_global=%d\n", app->session.write_to_global);
    fprintf(fp, "read_from_global=%d\n", app->session.read_from_global);
    fprintf(fp, "noise_filter_enabled=%d\n", app->sys.noise_filter_enabled);
    fprintf(fp, "debug_mode=%d\n", app->sys.debug_mode);
    fprintf(fp, "send_snmp_payload=%d\n", app->idle.suspended ? app->idle.saved_snmp_payload : app->SnmpContext.enable_gemini_feed);
    fprintf(fp, "snmp_ai_auto=%d\nsnmp_ai_interval_sec=%d\n", app->SnmpContext.forward.automatic, app->SnmpContext.forward.interval_sec);
    fprintf(fp, "host_report_periodic=%d\nhost_report_events=%d\nhost_report_interval_minutes=%u\n", app->host_report.periodic_enabled, app->host_report.event_enabled, app->host_report.interval_minutes);
    fprintf(fp, "host_analysis_enabled=%d\n", app->idle.suspended ? app->idle.saved_host_analysis : host_analysis_is_enabled(app));
    fprintf(fp, "snmp_ticker_enabled=%d\n", app->sys.snmp_ticker_enabled);
    fprintf(fp, "snmp_poll_interval=%d\n",app->SnmpContext.poll_interval_sec);
    unsigned hold_threshold, hold_seconds;
    snmp_hold_get_config(app, &hold_threshold, &hold_seconds);
    fprintf(fp, "snmp_timeout_threshold=%u\nsnmp_timeout_hold_sec=%u\n", hold_threshold, hold_seconds);
    fprintf(fp, "xml_tagging=%d\n", app->xml.tagging_enabled);
    fprintf(fp, "ai_retry_enabled=%d\n", app->retry_config.is_enabled);
    fprintf(fp, "ai_retry_max_retries=%d\n", app->retry_config.max_retries);
    fprintf(fp, "ai_retry_delay_sec=%d\n", app->retry_config.delay_sec);
    fprintf(fp, "load_from_session=%d\n", app->sys.load_from_session);
    fprintf(fp, "idle_enabled=%d\n", app->idle.enabled);
    fprintf(fp, "idle_timeout_minutes=%u\n", idle_get_timeout_minutes(app));
    fprintf(fp, "# End of Config file.\n\n");

    fclose(fp);
    DEBUG_PRINT("[ %sDEBUG%s ]: [%sConfig%s] %sSettings saved to aiterm.conf%s\n",
	lt_pl, nml, cy, nml, gr, nml);


}

static gboolean parse_provider_key_line(AppContext *app, const char *line) {
    if (!app || !line) return FALSE;
    const char *eq = strchr(line, '=');
    if (!eq || eq <= line + 4) return FALSE;

    size_t name_len = (size_t)(eq - line);
    if (name_len < 5 || strcmp(eq - 4, "_KEY") != 0) return FALSE;

    for (size_t i = 0; i < name_len; ++i) {
        unsigned char c = (unsigned char)line[i];
        if (!(g_ascii_isupper(c) || g_ascii_isdigit(c) || c == '_')) return FALSE;
    }

    char *provider_name = g_strndup(line, (gsize)name_len - 4);
    char *decrypted = hex_to_decrypt(eq + 1, app->security.master_key);
    set_provider_api_key(app, provider_name, decrypted ? decrypted : "");
    DEBUG_PRINT("%s Provider key loaded: [%s_KEY]%s\n", LOADED_PREFIX(app),
                provider_name, app->ansi.normal);
    g_free(provider_name);
    g_free(decrypted);
    return TRUE;
}

void load_config(AppContext *app) {
    if (!app) return;

    init_config_pointer(app);
    /* load_config can be called again from the command layer. */
    clear_provider_key_store(app);
    char *legacy_api_key = NULL;

    ProviderKeyEntry provider_keys[] = {
        { "OPENAI_KEY",       &app->security.openai_key },
        { "GEMINI_KEY",       &app->security.gemini_key },
        { "GROQ_KEY",         &app->security.groq_key },
        { "OPENROUTER_KEY",   &app->security.openrouter_key },
        { "MISTRAL_KEY",      &app->security.mistral_key },
        { "CLAUDE_KEY",       &app->security.claude_key },
        { "OLLAMA_KEY",       &app->security.ollama_key },
        { "CUSTOM_KEY",       &app->security.custom_key },
    };

    g_clear_pointer(&app->provider_config.provider, g_free);
    app->provider_config.provider = g_strdup("openai");

    g_clear_pointer(&app->gui.terminal_font, g_free);
    g_clear_pointer(&app->gui.ai_font, g_free);
    app->gui.terminal_font = g_strdup("Monospace 10");
    app->gui.ai_font = g_strdup("Monospace 10");

    FILE *fp = fopen(CONFIG_FILE, "r");
    if (!fp) {
        DEBUG_PRINT("[ DEBUG ]: Config file %s not found\n", CONFIG_FILE);
        return;
    }
    DEBUG_PRINT("%s config file: %s\n", LOADED_PREFIX(app), CONFIG_FILE);

    char line[1024];
    while (fgets(line, sizeof(line), fp)) {
	line[strcspn(line, "\r\n")] = 0;
        /* Environment overrides use AITERM_<UPPERCASE_CONFIG_KEY>. */
        environment_apply_config_override(line, sizeof(line));
        for (size_t i = 0; i < G_N_ELEMENTS(provider_keys); i++) {
            char prefix[128];

            snprintf(prefix, sizeof(prefix), "%s=", provider_keys[i].config_name);

            if (strncmp(line, prefix, strlen(prefix)) == 0) {
                char *val = strchr(line, '=') + 1;

                if (*provider_keys[i].key_ptr) {
                    free(*provider_keys[i].key_ptr);
                    *provider_keys[i].key_ptr = NULL;
                }

                *provider_keys[i].key_ptr =
                    hex_to_decrypt(val, app->security.master_key);

                DEBUG_PRINT(
                    "%s %s%s%s\n",
                    DECRYPTED_PREFIX(app),
                    provider_keys[i].config_name,
                    app->ansi.normal,
                    app->ansi.normal
                );

                break;
            }
        } 
        if (*line == '#') {
                // Do nothing this line starts with #
                DEBUG_PRINT("%s Skipping commented line %s\n", SKIP_VAL(app), app->ansi.normal);
        } else if (strstr(line, "color=")) {
		app->sys.debug_color = atoi(strchr(line, '=') + 1);
		init_colors(app);
		char *color_val = app->sys.debug_color ? ON_VAL(app) : OFF_VAL(app);
		DEBUG_PRINT("%s  debug color enabled: [%s]%s\n", LOADED_PREFIX(app),
			color_val, app->ansi.normal);
	} else if (strcmp(line, "api_key=") == 0 || strncmp(line, "api_key=", 8) == 0) {
		/* Legacy 0.9.x single-key format.  Hold it temporarily and migrate
		 * it into the configured provider's explicit credential field after
		 * the complete file has been parsed. */
		char *val = strchr(line, '=') + 1;
		g_free(legacy_api_key);
		legacy_api_key = hex_to_decrypt(val, app->security.master_key);
		DEBUG_PRINT("%s Legacy API Key loaded for migration%s\n", DECRYPTED_PREFIX(app), app->ansi.normal);
	} else if (strstr(line, "provider=")) {
	    	char *val = strchr(line, '=') + 1;
		if (app->provider_config.provider) free(app->provider_config.provider);
		app->provider_config.provider = strdup(val);
		DEBUG_PRINT("%s  Provider: [%s%s%s]%s\n", LOADED_PREFIX(app),
			app->ansi.cyan, app->provider_config.provider, app->ansi.yellow, app->ansi.normal);
	} else if (strstr(line, "model=")) {
		char *val = strchr(line, '=') + 1;
		if (app->aiterm_runtime.model) {
			free(app->aiterm_runtime.model);
		}
		app->aiterm_runtime.model = strdup(val);
		DEBUG_PRINT("%s  Model: [%s%s%s]%s\n", LOADED_PREFIX(app),
                        app->ansi.cyan, app->aiterm_runtime.model, app->ansi.yellow, app->ansi.normal);
	} else if (strstr(line, "provider_base_url=")) {
            char *val = strchr(line, '=') + 1;
            g_free(app->provider_config.base_url);
            app->provider_config.base_url = g_strdup(val);
        } else if (strstr(line, "provider_endpoint=")) {
            char *val = strchr(line, '=') + 1;
            g_free(app->provider_config.endpoint);
            app->provider_config.endpoint = g_strdup(val);
        } else if (strstr(line, "provider_auth_header=")) {
            char *val = strchr(line, '=') + 1;
            g_free(app->provider_config.auth_header);
            app->provider_config.auth_header = g_strdup(val);
        } else if (strstr(line, "provider_auth_scheme=")) {
            char *val = strchr(line, '=') + 1;
            g_free(app->provider_config.auth_scheme);
            app->provider_config.auth_scheme = g_strdup(val);
        } else if (strstr(line, "provider_query_key=")) {
            char *val = strchr(line, '=') + 1;
            g_free(app->provider_config.query_key_name);
            app->provider_config.query_key_name = g_strdup(val);
        } else if (strstr(line, "provider_api_key_in_query=")) {
            app->provider_config.api_key_in_query = atoi(strchr(line, '=') + 1) != 0;
        } else if (parse_provider_key_line(app, line)) {
            /* Provider-specific encrypted key handled above. */
        } else if (strstr(line, "db_host=")) {
		char *val = strchr(line, '=') + 1;
		if (app->database.db_host) {
			free(app->database.db_host);
		}
		app->database.db_host = strdup(val);
		DEBUG_PRINT("%s  DB Host: [%s%s%s]%s\n",  LOADED_PREFIX(app),
                        app->ansi.cyan, app->database.db_host, app->ansi.yellow, app->ansi.normal);
	} else if (strstr(line, "db_user=")) {
		char *val = strchr(line, '=') + 1;
		if (app->database.db_user) {
			free(app->database.db_user);
		}
		app->database.db_user = strdup(val);
		DEBUG_PRINT("%s  DB User: [%s%s%s]%s\n",  LOADED_PREFIX(app),
                        app->ansi.cyan, app->database.db_user, app->ansi.yellow, app->ansi.normal);
	} else if (strstr(line, "db_pass=")) {
		char *val = strchr(line, '=') + 1;
		if (app->database.db_pass) free(app->database.db_pass);
        const char *environment_password = environment_get_config_override("db_pass");
        app->database.db_pass = environment_password ? strdup(environment_password)
                                                     : hex_to_decrypt(val, app->security.master_key);
		DEBUG_PRINT("%s DB Password: [%sxxxxxx%s]%s\n", DECRYPTED_PREFIX(app), 
			app->ansi.yellow, app->ansi.yellow, app->ansi.normal);
	} else if (strstr(line, "db_name")) {
		char *val = strchr(line, '=') + 1;
		if (app->database.db_name) {
			free(app->database.db_name);
		}
		app->database.db_name = strdup(val);
		DEBUG_PRINT("%s  DB Name: [%s%s%s]%s\n",  LOADED_PREFIX(app),
                        app->ansi.cyan, app->database.db_name, app->ansi.yellow, app->ansi.normal);
	} else if (strstr(line, "ai_transparency=")) {
		char *val = strchr(line, '=') + 1;
		app->gui.ai_transparency = atof(val);
		if (app->gui.ai_transparency < 0.1) app->gui.ai_transparency = 0.8;
		DEBUG_PRINT("%s  AI transparency: [%s%f%s]%s\n",  LOADED_PREFIX(app),
                        app->ansi.cyan, app->gui.ai_transparency, app->ansi.yellow, app->ansi.normal);
	} else if (strstr(line, "term_transparency=")) {
		char *val = strchr(line, '=') + 1;
		app->gui.transparency = atof(val);
		if (app->gui.transparency < 0.1) app->gui.transparency = 0.8;
		DEBUG_PRINT("%s  terminal transparency: [%s%f%s]%s\n",  LOADED_PREFIX(app),
                        app->ansi.cyan, app->gui.transparency, app->ansi.yellow, app->ansi.normal);
        } else if (strstr(line, "terminal_font=")) {
		char *val = strchr(line, '=') + 1;
		if (app->gui.terminal_font) {
			free(app->gui.terminal_font);
		}
		app->gui.terminal_font = strdup(val);
		DEBUG_PRINT("%s  terminal font: [%s%s%s]%s\n", LOADED_PREFIX(app),
			app->ansi.cyan, app->gui.terminal_font, app->ansi.yellow, app->ansi.normal);
	} else if (strstr(line, "ai_font=")) {
		char *val = strchr(line, '=') + 1;
		char *new_ai_font = strdup(val);
		if (new_ai_font) {
			if (app->gui.ai_font) {
				free(app->gui.ai_font);
			}
			app->gui.ai_font = new_ai_font;
			DEBUG_PRINT("%s  AI font: [%s%s%s] %s\n", LOADED_PREFIX(app),
				app->ansi.cyan, app->gui.ai_font, app->ansi.yellow, app->ansi.normal);
		} else {
			DEBUG_PRINT("%s  AI font: [allocation failed]%s\n", LOADED_PREFIX(app),
				app->ansi.normal);
		}
	} else if (strstr(line, "tee_enabled=")) {
		app->sys.tee_enabled = atoi(strchr(line, '=') + 1);
		char *tee_val = app->sys.tee_enabled ? ON_VAL(app) : OFF_VAL(app);
		DEBUG_PRINT("%s  default tee enabled: [%s]%s\n", LOADED_PREFIX(app),
			tee_val, app->ansi.normal);
	} else if (strstr(line, "autoreply_enabled=")) {
		app->sys.autoreply_enabled = atoi(strchr(line, '=') + 1);
		const char *auto_val = app->sys.autoreply_enabled ? ON_VAL(app) : OFF_VAL(app);
		DEBUG_PRINT("%s  default auto reply enabled: [%s]%s\n", LOADED_PREFIX(app),
			auto_val, app->ansi.normal);
	} else if (strstr(line, "auto_execute_enabled=")) {
		app->sys.auto_execute_enabled = atoi(strchr(line, '=') + 1);
		const char *auto_exec_val = app->sys.auto_execute_enabled ? ON_VAL(app) : OFF_VAL(app);
		DEBUG_PRINT("%s  Default auto execute enabled: [%s]%s\n", LOADED_PREFIX(app),
			auto_exec_val, app->ansi.normal);
	} else if (strstr(line, "ratelimit_enabled=")) {
        	app->sys.ratelimit_enabled = atoi(strchr(line, '=') + 1);
                const char *ratelimit_enabled_val = app->sys.ratelimit_enabled ? ON_VAL(app) : OFF_VAL(app);
        	DEBUG_PRINT("%s  Rate limit enabled: [%s]%s\n", LOADED_PREFIX(app),
			ratelimit_enabled_val, app->ansi.normal);
        } else if (strstr(line, "send_snmp_payload=")) {
                gboolean enabled = atoi(strchr(line, '=') + 1) != 0;
                if (app->idle.suspended) app->idle.saved_snmp_payload = enabled;
                else snmp_forward_set_enabled(app, enabled);
                const char *SnmpContext_enable_gemini_feed_val = app->SnmpContext.enable_gemini_feed  ? ON_VAL(app) : OFF_VAL(app);
                DEBUG_PRINT("%s  Send SNMP Payload: [%s]%s\n", LOADED_PREFIX(app),
			SnmpContext_enable_gemini_feed_val, app->ansi.normal);
        } else if (g_str_has_prefix(line, "snmp_ai_auto=")) {
                const char *value = strchr(line, '=') + 1;
                if (!strcmp(value, "0") || !strcmp(value, "1"))
                    snmp_forward_set_auto(app, *value == '1');
                else DEBUG_PRINT("[ DEBUG ]: [SNMP Forward] Invalid snmp_ai_auto; use 0 or 1.\n");
        } else if (g_str_has_prefix(line, "snmp_ai_interval_sec=")) {
                int seconds;
                if (snmp_forward_parse_interval(strchr(line, '=') + 1, &seconds))
                    snmp_forward_set_interval(app, seconds);
                else DEBUG_PRINT("[ DEBUG ]: [SNMP Forward] Invalid interval; use 10-86400 seconds.\n");
        } else if (g_str_has_prefix(line, "host_report_periodic=")) {
                host_report_configure(app, atoi(strchr(line, '=')+1)!=0, app->host_report.event_enabled, app->host_report.interval_minutes);
        } else if (g_str_has_prefix(line, "host_report_events=")) {
                host_report_configure(app, app->host_report.periodic_enabled, atoi(strchr(line, '=')+1)!=0, app->host_report.interval_minutes);
        } else if (g_str_has_prefix(line, "host_report_interval_minutes=")) {
                host_report_configure(app, app->host_report.periodic_enabled, app->host_report.event_enabled, atoi(strchr(line, '=')+1));
        } else if (strstr(line, "host_analysis_enabled=")) {
                gboolean enabled = atoi(strchr(line, '=') + 1) != 0;
                if (app->idle.suspended) app->idle.saved_host_analysis = enabled;
                else host_analysis_set_enabled(app, enabled);
        } else if (strstr(line, "snmp_ticker_enabled=")) {
                app->sys.snmp_ticker_enabled = atoi(strchr(line, '=') + 1);
                const char *snmp_ticker_enabled_val = app->sys.snmp_ticker_enabled ? ON_VAL(app) : OFF_VAL(app);
                DEBUG_PRINT("%s  SNMP Ticker Enabled: [%s]%s\n", LOADED_PREFIX(app), 
			snmp_ticker_enabled_val, app->ansi.normal);
        } else if (g_str_has_prefix(line, "snmp_timeout_threshold=") ||
                   g_str_has_prefix(line, "snmp_timeout_hold_sec=")) {
                unsigned threshold, seconds, n;
                snmp_hold_get_config(app, &threshold, &seconds);
                gboolean is_threshold = g_str_has_prefix(line, "snmp_timeout_threshold=");
                if (snmp_hold_parse(strchr(line, '=') + 1,
                        is_threshold ? 0 : SNMP_HOLD_MIN_SECONDS,
                        is_threshold ? SNMP_HOLD_MAX_THRESHOLD : SNMP_HOLD_MAX_SECONDS, &n)) {
                    snmp_hold_configure(app, is_threshold ? n : threshold,
                                        is_threshold ? seconds : n);
                    DEBUG_PRINT("%s  SNMP timeout protection: [%u timeouts / %us]%s\n",
                                LOADED_PREFIX(app), is_threshold ? n : threshold,
                                is_threshold ? seconds : n, app->ansi.normal);
                } else {
                    DEBUG_PRINT("%s  Invalid SNMP timeout protection setting; keeping previous value.%s\n",
                                LOADED_PREFIX(app), app->ansi.normal);
                }
        } else if (strstr(line, "snmp_poll_interval=")) {
                app->SnmpContext.poll_interval_sec = atoi(strchr(line, '=') + 1);
                char poll_interval_val[32];
                snprintf(poll_interval_val, sizeof(poll_interval_val), "%s%d%s", app->ansi.cyan, app->SnmpContext.poll_interval_sec, app->ansi.yellow); 
                DEBUG_PRINT("%s  SNMP Poll Interval: [%s]%s\n", LOADED_PREFIX(app), 
			poll_interval_val, app->ansi.normal);
        } else if (strstr(line, "rpm=")) {
                app->limiter.requests_per_minute = atoi(strchr(line, '=') + 1);
                DEBUG_PRINT("%s  Requests Per Minute (RPM): [%s%d%s]%s\n", LOADED_PREFIX(app),
			app->ansi.cyan, app->limiter.requests_per_minute, app->ansi.yellow, app->ansi.normal);
        } else if (strstr(line, "smart_cache_enabled=")) {
                app->sys.smart_cache_enabled = atoi(strchr(line, '=') + 1);
                const char *smart_cache_val = app->sys.smart_cache_enabled ? ON_VAL(app) : OFF_VAL(app);
                DEBUG_PRINT("%s  Smart Cache enabled: [%s]%s\n", LOADED_PREFIX(app), 
			smart_cache_val, app->ansi.normal);
        } else if (strstr(line, "write_to_global=")) {
                app->session.write_to_global = atoi(strchr(line, '=') + 1);
                app->session.cfg_loaded_write_to_global = TRUE;
                const char *write_to_global_val = app->session.write_to_global ? "GLOBAL session" : "STRICT session";
                DEBUG_PRINT("%s  Write to database [%s%s%s]%s\n", LOADED_PREFIX(app),
			app->ansi.cyan,  write_to_global_val, app->ansi.yellow, app->ansi.normal);
        } else if (strstr(line, "read_from_global=")) {
                app->session.read_from_global = atoi(strchr(line, '=') + 1);
                app->session.cfg_loaded_read_from_global = TRUE;
                const char *read_from_global_val = app->session.read_from_global ? "GLOBAL session" : "STRICT session";
                DEBUG_PRINT("%s  Read from database [%s%s%s]%s\n", LOADED_PREFIX(app),
			app->ansi.cyan,  read_from_global_val, app->ansi.yellow, app->ansi.normal);
        } else if (strstr(line, "noise_filter_enabled=")) {
                app->sys.noise_filter_enabled = atoi(strchr(line, '=') + 1);
                const char *noise_filter_enabled_val = app->sys.noise_filter_enabled ? ON_VAL(app) : OFF_VAL(app);
                DEBUG_PRINT("%s  Noise Filter Enabled [%s]%s\n", LOADED_PREFIX(app),
			noise_filter_enabled_val, app->ansi.normal);
        } else if (strstr(line, "debug_mode=")) {
                if (app->sys.debug_mode_override) {
                    DEBUG_PRINT("%s Loading debug mode override from command line%s\n", OVERRIDE_PREFIX(app), app->ansi.normal);
                } else {
                    app->sys.debug_mode = atoi(strchr(line, '=') + 1);
                    const char *debug_mode_val = app->sys.debug_mode ? ON_VAL(app) : OFF_VAL(app);
                    DEBUG_PRINT("%s  Debug Mode Enabled [%s]%s\n", LOADED_PREFIX(app),
			debug_mode_val, app->ansi.normal);
                }
        } else if (strstr(line, "xml_tagging=")) {
                app->xml.tagging_enabled = atoi(strchr(line, '=') + 1);
                const char *xml_tagging_enabled_val = app->xml.tagging_enabled ? ON_VAL(app) : OFF_VAL(app);
                DEBUG_PRINT("%s  XML Payload Tagging Enabled [%s]%s\n", LOADED_PREFIX(app),
			xml_tagging_enabled_val, app->ansi.normal);
        } else if (strstr(line, "ai_retry_enabled=")) {
                app->retry_config.is_enabled = atoi(strchr(line, '=') + 1);
                app->retry_state.config.is_enabled = app->retry_config.is_enabled;
                const char *retry_is_enabled_val = app->retry_state.config.is_enabled ? ON_VAL(app) : OFF_VAL(app);
                DEBUG_PRINT("%s  AI Retry Enabled [%s]%s\n", LOADED_PREFIX(app), 
			retry_is_enabled_val, app->ansi.normal);
        } else if (strstr(line, "ai_retry_max_retries=")) {
                app->retry_config.max_retries = atoi(strchr(line, '=') + 1);
                app->retry_state.config.max_retries = app->retry_config.max_retries;
		char MAX_RETRY_VAL[64];
                snprintf(MAX_RETRY_VAL, sizeof(MAX_RETRY_VAL), "%s%d%s", app->ansi.cyan, 
			app->retry_config.max_retries, app->ansi.yellow);
                DEBUG_PRINT("%s  AI Retry Max Attempts [%s] %s\n", LOADED_PREFIX(app), 
			MAX_RETRY_VAL, app->ansi.normal);
        } else if (strstr(line, "ai_retry_delay_sec=")) {
                app->retry_config.delay_sec = atoi(strchr(line, '=') + 1);
                app->retry_state.config.delay_sec = app->retry_config.delay_sec;
                DEBUG_PRINT("%s  AI Retry Delay [%d sec]%s\n", LOADED_PREFIX(app), 
			app->retry_config.delay_sec, app->ansi.normal);
        } else if (strstr(line, "load_from_session=")) {
                app->sys.load_from_session = atoi(strchr(line, '=') + 1);
                const char *load_from_session_val = app->sys.load_from_session ? ON_VAL(app) : OFF_VAL(app);
                DEBUG_PRINT("%s  Session based config enabled: [%s]%s\n", LOADED_PREFIX(app), load_from_session_val, app->ansi.normal);
        } else if (strncmp(line, "idle_enabled=", 13) == 0) {
            app->idle.enabled = atoi(strchr(line, '=') + 1) != 0;
            app->idle.initialized = TRUE;
        } else if (strstr(line, "idle_timeout_minutes=")) {
                long idle_minutes = strtol(strchr(line, '=') + 1, NULL, 10);
                if (idle_minutes >= 0 && idle_minutes <= 1440) {
                    app->idle.timeout_minutes = (guint)idle_minutes;
                    app->idle.timeout_configured = TRUE;
                    DEBUG_PRINT("%s  Idle timeout: [%u minutes]%s\n",
                        LOADED_PREFIX(app), app->idle.timeout_minutes, app->ansi.normal);
                }
        }
    }

    /* Migrate an old single api_key only when the active provider does not
     * already have an explicit credential. */
    if (legacy_api_key && *legacy_api_key) {
        const char *active_key = get_provider_api_key(app, app->provider_config.provider);
        if (!active_key || !*active_key) {
            set_provider_api_key(app, app->provider_config.provider, legacy_api_key);
            DEBUG_PRINT("%s Legacy API key migrated to [%s_KEY]%s\n",
                        LOADED_PREFIX(app), app->provider_config.provider, app->ansi.normal);
        }
    }
    g_free(legacy_api_key);
    fclose(fp);
    const char *snmp_auto_env = environment_get_config_override("snmp_ai_auto");
    const char *snmp_interval_env = environment_get_config_override("snmp_ai_interval_sec");
    if (snmp_auto_env && (!strcmp(snmp_auto_env, "0") || !strcmp(snmp_auto_env, "1")))
        snmp_forward_set_auto(app, *snmp_auto_env == '1');
    int snmp_seconds;
    if (snmp_interval_env && snmp_forward_parse_interval(snmp_interval_env, &snmp_seconds))
        snmp_forward_set_interval(app, snmp_seconds);
    sync_toggle_ui_elements(app);
}
