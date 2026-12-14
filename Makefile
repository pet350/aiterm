CC ?= gcc

# Auto-detect MariaDB / MySQL pkg-config module name
MARIADB_PKG := $(shell pkg-config --exists libmariadb && echo libmariadb || (pkg-config --exists mariadb && echo mariadb || echo mysqlclient))

# Base dependencies
PKGS = gtk+-3.0 glib-2.0 gio-2.0 vte-2.91 cairo libcurl json-c $(MARIADB_PKG)

# --- Install locations ---
# PREFIX only affects where the *binary* goes (standard convention for a
# locally-built install, e.g. /usr/local/bin). DATADIR/SQLDIR default to
# /usr/share/aiterm/db independently of PREFIX, matching the absolute system
# paths this app already uses elsewhere (e.g. /etc/aiterm.conf in
# get_config_filename(), utils.c) rather than being PREFIX-relative.
# Override either independently if you need to, e.g.:
#   make install PREFIX=/opt/aiterm
#   make install DATADIR=/opt/aiterm/share
# DESTDIR is a staging root for packaging (rpm/deb buildroots) and must NOT
# leak into the path compiled into the binary - it's only used in the
# install/uninstall recipes below, never in CFLAGS.
PREFIX  ?= /usr/local
DATADIR ?= /usr/share
BINDIR   = $(PREFIX)/bin
MANDIR  ?= $(PREFIX)/share/man
MAN1DIR  = $(MANDIR)/man1
MAN5DIR  = $(MANDIR)/man5
MAN7DIR  = $(MANDIR)/man7
SQLDIR   = $(DATADIR)/aiterm/db

MAN1_FILES = man/aiterm.1
MAN5_FILES = man/aiterm.conf.5
MAN7_FILES = man/aiterm-commands.7

CFLAGS += $(shell pkg-config --cflags $(PKGS)) -Wall -Wno-deprecated-declarations
# Bakes SQLDIR into the binary as the fallback init_db_from_directory() path
# (see get_sql_init_dir() / AITERM_SQL_DIR_DEFAULT in utils.c). Runtime
# override still works via the AITERM_SQL_DIR env var regardless of this.
CFLAGS += -DAITERM_SQL_DIR_DEFAULT='"$(SQLDIR)"'
LIBS   += $(shell pkg-config --libs $(PKGS)) -lpthread -lcurl -lcrypto -luuid -lnetsnmp -lm

OBJ = snmp_forward.o snmp_forward_logic.o file_upload_dialog.o file_upload.o chunk_budget.o ai_provider.o auto_chunk.o provider_manager_gui.o ai_retry.o autoexec.o commands.o config.o crypto.o export.o environment.o gemini.o gemini_cache.o gui.o help.o \
      history_manager_gui.o host_policy.o host_policy_logic.o host_correlation_logic.o host_db.o host_trends.o host_chart.o host_trends_gui.o host_analyzer.o host_report_store.o host_health_logic.o host_health.o host_health_gui.o host_report.o host_analysis.o host_analysis_gui.o host_ssh.o host_linux_remote.o idle.o main.o menu.o noise_filter_manager_gui.o noisefilter.o openai.o \
      policy_dao.o policy_manager_gui.o print.o provider_keys.o ratelimit.o resources.o session_manager_gui.o \
      session_manager.o snmp_hold_logic.o snmp_manager.o snmp_manager_gui.o status.o tee_handler.o terminal.o toggles.o \
      update.o utils.o xml_tagging.o 

TARGET = aiterm

# *.sql files to install, evaluated at parse time relative to this Makefile
SQL_FILES = $(wildcard db/*.sql)

.PHONY: test-host-correlation test-host-service-events test-host-service test-host-policy test-host-policy-store all clean install install-bin install-db install-man uninstall test-host-counter test-host-report test-host-chart test-auto-chunk test-file-upload test-file-upload-dialog

# 1. The DEFAULT target
all: build_id.h $(TARGET)

# 2. Generate the build ID header
build_id.h:
	@echo "Generating Build ID..."
	@echo '#ifndef BUILD_ID_H'			> build_id.h
	@echo '#define BUILD_ID_H'			>> build_id.h
	@echo "#define BUILD_ID \"$$(uuidgen)\""	>> build_id.h
	@echo "#define BUILD_TIME \"$$(date)\""		>> build_id.h
	@echo "#endif"					>> build_id.h

# 3. Rule for GLib resources (Ensures target exists for compilation)
resources.c: resources.xml aiterm-icon.png
	glib-compile-resources resources.xml --target=resources.c --generate-source

# 4. Link the binary
$(TARGET): $(OBJ)
	$(CC) $(LDFLAGS) $(EXTRA_LDFLAGS) -o $(TARGET) $(OBJ) $(LIBS)

# 5. Pattern rule for .c files
%.o: %.c build_id.h
	$(CC) $(CFLAGS) $(EXTRA_CFLAGS) -MMD -MP -c -o $@ $<

-include $(OBJ:.o=.d)

# Optional deterministic historical SNMP counter tests (no database or device).
test-host-counter: build_id.h
	$(CC) $(CFLAGS) -o tests/test_host_counter tests/test_host_counter.c host_trends.c $(shell pkg-config --libs glib-2.0) -lm
	./tests/test_host_counter

# Deterministic report scheduler tests with mocked DB/provider callbacks.
test-host-report: build_id.h
	$(CC) $(CFLAGS) -o tests/test_host_report tests/test_host_report.c $(shell pkg-config --libs glib-2.0) -lpthread
	./tests/test_host_report

# Cairo rendering and discontinuity/hover tests; no display or database needed.
test-host-chart: build_id.h
	$(CC) $(CFLAGS) -o tests/test_host_chart tests/test_host_chart.c host_chart.c host_trends.c $(shell pkg-config --libs glib-2.0 cairo) -lm
	./tests/test_host_chart

# Pure C chunk planning tests (no network or GTK needed).
test-auto-chunk:
	$(CC) -std=c11 -Wall -Wextra -Werror -o tests/test_auto_chunk tests/test_auto_chunk.c chunk_budget.c
	./tests/test_auto_chunk

# Worker lifecycle tests with mocked provider and GUI callbacks.
test-file-upload: build_id.h
	$(CC) $(CFLAGS) -o tests/test_file_upload tests/test_file_upload.c $(shell pkg-config --libs glib-2.0) -lpthread
	./tests/test_file_upload

# Real GTK file chooser smoke test; requires a display (or xvfb-run).
test-file-upload-dialog: build_id.h
	$(CC) $(CFLAGS) -o tests/test_file_upload_dialog tests/test_file_upload_dialog.c file_upload_dialog.c $(shell pkg-config --libs gtk+-3.0)
	./tests/test_file_upload_dialog

# Pure C availability rules; no GTK, GLib or MariaDB dependencies.
test-host-policy:
	$(CC) -std=c11 -Wall -Wextra -Werror -o tests/test_host_policy tests/test_host_policy.c host_policy_logic.c
	./tests/test_host_policy

# Pure C service/maintenance decision tests.
test-host-service:
	$(CC) -std=c11 -Wall -Wextra -Werror -o tests/test_host_service tests/test_host_service.c host_policy_logic.c
	./tests/test_host_service

# Real analyzer batch/transition test with mocked DB and policy callbacks.
test-host-service-events: build_id.h
	$(CC) $(CFLAGS) -o tests/test_host_service_events tests/test_host_service_events.c host_report_store.c host_policy_logic.c host_correlation_logic.c $(shell pkg-config --libs glib-2.0) -lpthread -lm
	./tests/test_host_service_events

# Real GLib persistence and evidence integration; temporary isolated config.
test-host-policy-store: build_id.h
	$(CC) $(CFLAGS) -o tests/test_host_policy_store tests/test_host_policy_store.c host_policy.c host_policy_logic.c $(shell pkg-config --libs glib-2.0) -lpthread
	./tests/test_host_policy_store

# Standalone bounded correlation tests (no GTK/DB/provider needed).
test-host-correlation:
	$(CC) -std=c11 -Wall -Wextra -Werror -o tests/test_host_correlation tests/test_host_correlation.c host_correlation_logic.c
	./tests/test_host_correlation

# Linux kernel-visible thread names (GLib and POSIX, no GTK or database).
.PHONY: test-thread-names
test-thread-names:
	$(CC) -std=c11 -Wall -Wextra -Werror $(shell pkg-config --cflags glib-2.0) -o tests/test_thread_names tests/test_thread_names.c $(shell pkg-config --libs glib-2.0) -pthread
	./tests/test_thread_names

# 6. Clean rule
.PHONY: test-snmp-hold
test-snmp-hold:
	$(CC) -std=c11 -Wall -Wextra -Werror -o tests/test_snmp_hold tests/test_snmp_hold.c snmp_hold_logic.c
	./tests/test_snmp_hold

clean:
	rm -fv tests/test_host_health_gui tests/test_host_health_snapshot tests/test_host_health tests/test_host_report_store tests/test_snmp_hold tests/test_snmp_forward tests/test_snmp_forward_runtime tests/test_thread_names tests/test_host_correlation tests/test_host_service_events tests/test_host_service tests/test_host_policy tests/test_host_policy_store *.o *.d $(TARGET) resources.c build_id.h tests/test_host_counter tests/test_host_report tests/test_host_chart tests/test_auto_chunk tests/test_file_upload tests/test_file_upload_dialog

# 7. Install the binary to $(DESTDIR)$(BINDIR)
install-bin: $(TARGET)
	install -D -m 0755 $(TARGET) $(DESTDIR)$(BINDIR)/$(TARGET)

# 8. Install schema init scripts to $(DESTDIR)$(SQLDIR). This must line up
# with the AITERM_SQL_DIR_DEFAULT baked into the binary above - if you
# override SQLDIR here, override it consistently for the build too, or set
# AITERM_SQL_DIR at runtime to point at wherever these actually ended up.
install-db:
	@if [ -z "$(SQL_FILES)" ]; then \
		echo "WARNING: no *.sql files found in ./db - skipping schema install."; \
	else \
		install -d $(DESTDIR)$(SQLDIR); \
		install -m 0644 $(SQL_FILES) $(DESTDIR)$(SQLDIR)/; \
	fi

# 9. Install manual pages into the conventional man sections.
install-man:
	@for f in $(MAN1_FILES); do install -D -m 0644 "$$f" "$(DESTDIR)$(MAN1DIR)/$$(basename $$f)"; done
	@for f in $(MAN5_FILES); do install -D -m 0644 "$$f" "$(DESTDIR)$(MAN5DIR)/$$(basename $$f)"; done
	@for f in $(MAN7_FILES); do install -D -m 0644 "$$f" "$(DESTDIR)$(MAN7DIR)/$$(basename $$f)"; done

# 10. Full install: binary, schema scripts, and manual pages.
install: all install-bin install-db install-man
	@echo "Installed $(TARGET) to $(DESTDIR)$(BINDIR)"
	@echo "Installed SQL init scripts to $(DESTDIR)$(SQLDIR)"
	@echo "Installed man pages under $(DESTDIR)$(MANDIR)"

# 11. Remove only files installed by these targets.
uninstall:
	rm -fv $(DESTDIR)$(BINDIR)/$(TARGET)
	@for f in $(SQL_FILES); do \
		rm -fv $(DESTDIR)$(SQLDIR)/$$(basename $$f); \
	done
	@for f in $(MAN1_FILES); do rm -fv "$(DESTDIR)$(MAN1DIR)/$$(basename $$f)"; done
	@for f in $(MAN5_FILES); do rm -fv "$(DESTDIR)$(MAN5DIR)/$$(basename $$f)"; done
	@for f in $(MAN7_FILES); do rm -fv "$(DESTDIR)$(MAN7DIR)/$$(basename $$f)"; done
	-rmdir $(DESTDIR)$(MAN1DIR) 2>/dev/null
	-rmdir $(DESTDIR)$(MAN5DIR) 2>/dev/null
	-rmdir $(DESTDIR)$(MAN7DIR) 2>/dev/null
	-rmdir $(DESTDIR)$(MANDIR) 2>/dev/null
	-rmdir $(DESTDIR)$(SQLDIR) 2>/dev/null
	-rmdir $(DESTDIR)$(DATADIR)/aiterm 2>/dev/null


# Diagnostic builds intentionally clean first to avoid mixing object flags.
# Run make clean && make before installing a normal release again.
.PHONY: analyzer asan
analyzer:
	$(MAKE) clean
	$(MAKE) all EXTRA_CFLAGS="-g -fanalyzer"

asan:
	$(MAKE) clean
	$(MAKE) all EXTRA_CFLAGS="-g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer" EXTRA_LDFLAGS="-fsanitize=address,undefined"

# Pure C SNMP forwarding admission and timing tests (no GTK or provider).
.PHONY: test-snmp-forward
test-snmp-forward:
	$(CC) -std=c11 -Wall -Wextra -Werror -o tests/test_snmp_forward tests/test_snmp_forward.c snmp_forward_logic.c
	./tests/test_snmp_forward

# Actual scheduler with mocked provider/UI/history; no live display or DB.
.PHONY: test-snmp-forward-runtime
test-snmp-forward-runtime: build_id.h
	$(CC) $(CFLAGS) -o tests/test_snmp_forward_runtime tests/test_snmp_forward_runtime.c snmp_forward_logic.c $(shell pkg-config --libs gtk+-3.0 glib-2.0) -lpthread
	./tests/test_snmp_forward_runtime

.PHONY: test-host-report-store
test-host-report-store: build_id.h
	$(CC) $(CFLAGS) -o tests/test_host_report_store tests/test_host_report_store.c host_report_store.c $(shell pkg-config --libs glib-2.0) -lpthread -lm
	./tests/test_host_report_store

# Pure dashboard health classification tests.
.PHONY: test-host-health
test-host-health:
	$(CC) -std=c11 -Wall -Wextra -Werror -o tests/test_host_health tests/test_host_health.c host_health_logic.c host_policy_logic.c -lm
	./tests/test_host_health

# Real snapshot aggregation with mocked policy callbacks; no GTK display or DB.
.PHONY: test-host-health-snapshot
test-host-health-snapshot: build_id.h
	$(CC) $(CFLAGS) -o tests/test_host_health_snapshot tests/test_host_health_snapshot.c host_health.c host_health_logic.c host_policy_logic.c $(shell pkg-config --libs glib-2.0) -lpthread -lm
	./tests/test_host_health_snapshot

# GTK dashboard smoke test, requires a display (or xvfb-run).
.PHONY: test-host-health-gui
test-host-health-gui: build_id.h
	$(CC) $(CFLAGS) -o tests/test_host_health_gui tests/test_host_health_gui.c host_health_gui.c host_health.c host_health_logic.c host_policy_logic.c $(shell pkg-config --libs gtk+-3.0 glib-2.0) -lpthread -lm
	./tests/test_host_health_gui
