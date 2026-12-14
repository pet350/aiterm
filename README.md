# AITerm

## The AI-Augmented Terminal Emulator

**aiterm** is a Linux desktop terminal emulator written in C using GTK 3
and VTE, with a dedicated AI pane alongside the terminal. It combines
normal shell work, persistent MariaDB-backed sessions, AI-assisted
terminal analysis, optional automatic command execution, SNMP telemetry,
a provider abstraction, caching, noise filtering, rate limiting,
export/printing, session-aware configuration, infrastructure monitoring,
historical resource analysis, cross-host event correlation, read-only AI-assisted host reporting, and a unified infrastructure health dashboard.

> **Current source tree:** 0.9.15-alpha-6a (Infrastructure Health Dashboard) / December 2026\
> **Primary build system:** GNU Make\
> **Configuration file:** searched in several locations, falling back to
> `/etc/aiterm.conf` (see [Configuration](#configuration))

### Alpha-6a: Infrastructure Health Dashboard

Open **Managers → Infrastructure Health Dashboard**, **Health Dashboard** in the
Host Analysis Manager, or `/hosts dashboard`. `/hosts health [hostname/glob]`
prints a local summary to the AI pane without invoking a provider. The summary
counts the entire inventory; the optional case-insensitive glob filters detail
rows (up to 200 per text output). The GTK view provides hostname search, health
state, maintenance, held-OID and pending-event filters, sortable non-resource
columns, selected-host details, and links to existing historical charts and the
Host Analysis Manager. Auto-refresh is every 15 seconds while mapped, can be
turned off, and never initiates a collection; the timer is removed on close.

- **Observed:** a fresh successful observation with no current dashboard warning.
  This is not a guarantee of service health.
- **Attention:** a fresh resource/service concern, relevant collection failure or
  hold, or an always-expected host with no fresh evidence. A host with successful
  SSH and an SNMP failure can be observed by one source but still need attention.
- **Unknown:** no fresh success and no applicable attention condition. Expected
  intermittent/unmanaged absence alone does not raise attention.
- **Paused:** no currently enabled collection path for that row.

The dashboard combines known host records, configured SNMP targets (including
never-polled and administratively disabled targets), and buffered event hosts.
Names match case-insensitively with trailing dots removed; IP/hostname aliases
are not resolved. It snapshots host and SNMP state under separate locks, so
cross-source data may reflect slightly different collection instants. Freshness
is the greater of 900 seconds and three configured collection intervals, with
SNMP using its own polling interval. Restored SSH data is not live evidence.
Held and skipped OIDs cannot count as fresh successes. An invalid last SNMP
attempt is displayed as such; its exact failure time is not recorded by the
poller. Maintenance is displayed separately and does not hide measured faults.
Pending/reported/acknowledged/suppressed are buffered event delivery counts, not
counts of currently active faults. Resource columns use the newest fresh local
or live SSH sample (local on ties); unsupported/missing metrics show `n/a`.
Dashboard thresholds are instantaneous (memory/disk 90%, swap 50%) and do not
alter analyzer hysteresis, service policies or acknowledgements. No generic
SNMP OID-to-resource conversion is attempted. Checkpoint and direct SNMP AI
mode are also shown. No schema migration, provider requests, extra polls or
permanent worker threads. Historical chart navigation retains the existing
asynchronous database query behavior.

Tests: `make test-host-health`, `make test-host-health-snapshot`, and
`make test-host-health-gui` (requires a display, or `xvfb-run -a make test-host-health-gui`).

The project is built around one principle:

> The terminal remains a normal terminal. AI assistance is an additional
> layer that can observe selected terminal activity, analyze it,
> maintain context, and optionally act on explicitly enabled workflows.

------------------------------------------------------------------------

## Alpha-5a: persistent reporting baselines and event acknowledgements

The change detector and read-only report scheduler now share a private local
checkpoint. It contains the last analyzer baselines (resource hysteresis,
uptime, kernel, SSH visibility, service failure/suppression state and SNMP
link/counter observations), the bounded event queue, monotonically increasing
event IDs, explicit operator acknowledgements, the automatic event delivery
cursor and timestamps of successful reports. Successful periodic reports also
restore the schedule on restart; an overdue periodic report is eligible once,
not replayed for every missed interval. Manual reports do not advance the
periodic schedule or acknowledge event batches.

The checkpoint is a versioned, mode-0600 INI file in
`$XDG_CONFIG_HOME/aiterm/host-report-state-<scope-hash>.ini` (normally
`~/.config/aiterm/`). The scope hashes the effective UID, local hostname,
configured database host and database name. It is independent of the current AI
session. Database credentials, SNMP community strings and AI keys are not
stored. MariaDB remains the historical telemetry/event store, unchanged.
`/hosts report status` displays the actual file path and durability state.

The existing analyzer worker writes atomic, durable replacements after each
analysis pass and after report progress or operator edits, including while
analysis is idle, disabled or explicitly stopped. It retries failed writes
at 60-second intervals and makes a final attempt on shutdown. The worker
serializes a consistent snapshot under the host mutex, then performs file I/O
outside it. No new permanent threads or database migrations are needed.
An exclusive advisory lock prevents two instances from overwriting the same
checkpoint. An inaccessible, invalid or locked checkpoint is preserved;
monitoring can continue with runtime-only state and a visible warning/status.
Do not rely on acknowledgement persistence in that mode. A crash before a
queued checkpoint completes can replay an event, or lose recent edits;
this is not an exactly-once delivery system. Back up the local state along
with your configuration if you want to retain it across OS rebuilds.

The baseline table is limited to 16,384 entries; observations older than
seven days or dated in the future are discarded. A restored baseline is
comparison context, not fresh telemetry. The first fresh SNMP error-counter
sample after restart re-establishes the rate baseline without computing a
cross-restart rate. The most recent 512 events are retained. Restored events
are historical evidence and excluded from live cross-host correlation.
Buffered eligible events not successfully delivered or operator-acknowledged
remain pending after restart. MariaDB history is unaffected by eviction.

```
/hosts events
/hosts events xen*
/hosts events pending
/hosts events pending xen*
/hosts events ack 42
/hosts events clear
/hosts report status
```

Each event lists its ID, state (`pending`, `reported`, `operator-ack` or
`policy-suppressed`) and whether it was restored. `ack ID` affects only that
buffered event; it does not resolve the fault, change its severity or suppress
future transitions. `clear` intentionally discards the entire local queue and
advances past the cleared IDs, but keeps baselines and MariaDB history. The
**Host Events** button in Host Analysis Manager provides a scrollable list,
a pending-only filter (apply with Refresh), and an acknowledgement ID entry.
An acknowledgement invalidates any event report still in preparation;
already dispatched requests may finish. Periodic/manual reports can still
mention current conditions associated with acknowledged events.

Successful event reports advance the delivery cursor only after a successful
provider response. Policy-suppressed and operator-acknowledged entries can be
skipped locally without an API request. A batch too large for the provider's
context budget is left pending, rather than acknowledged after truncation.
The report scheduler status distinguishes the runtime sequence backlog from
eligible buffered pending events and durable checkpoint state.

See [alpha-5a release notes](RELEASE-alpha-5a.md) and
`make test-host-report-store`, `make test-host-report`, and
`make test-host-service-events` for restart and scheduler regressions.

## Alpha-4a: independent SNMP-to-AI forwarding

SNMP collection, the scrolling ticker and direct SNMP AI analysis are now
separate paths. The poller publishes a completed snapshot; the GTK scheduler
submits it to the selected provider only when the forwarding policy allows.
The existing master `send_snmp_payload` preference is retained, and two new
preferences select automatic versus manual-only operation and the minimum
interval between automatic submissions.

- Automatic mode forwards only new completed snapshots; a busy provider
  defers the latest eligible snapshot instead of losing it or queuing every
  poll. The first eligible snapshot can be sent immediately.
- Manual-only mode accepts `/snmp force` or `/snmp ai send`, bypassing the
  automatic interval, without starting another polling cycle. Repeated
  requests coalesce into one pending manual send.
- Master off or idle suspension clears pending manual requests and prevents
  new direct SNMP sends. A request already submitted is allowed to finish.
- The local `/snmp dump` shows the latest completed snapshot even if the
  ticker and forwarding are disabled. Snapshots exclude community strings,
  escape XML text, identify failed measurements and last-success times, and explicitly mark temporary holds.
- A named `aiterm-snmp-ai` worker owns each in-flight request; the GTK
  scheduler joins it before shutdown. Results are read-only and retain the
  SNMP history role. History persistence is skipped if the destination
  session changed during the request.
- Managers → SNMP Manager → **AI Forwarding Settings** provides the master
  switch, automatic checkbox, minimum interval, status and Apply and Send.
  The existing Toggles menu master switch and `/snmp enable` remain valid.

```text
/snmp ai status
/snmp ai on
/snmp ai auto off
/snmp ai interval 300
/snmp ai send
/snmp ai cancel
/snmp ai settings
/save config
```

```ini
send_snmp_payload=0
snmp_ai_auto=1
snmp_ai_interval_sec=300
```

The interval is in seconds (10–86400). It is a minimum between submissions,
not a polling period: unchanged snapshots are not automatically resent.
Manual sends can intentionally resend the same snapshot and restart the
minimum automatic interval. On a provider failure the same batch is not
replayed automatically; explicitly resend or wait for a new batch. The
scheduler uses monotonic time. Target-definition edits invalidate the
snapshot until a full cycle with stable target definitions completes.

This switch controls direct SNMP analysis, not all possible disclosure of
SNMP-derived evidence: independent Host Analysis reports and existing AI
conversation history may still contain SNMP observations. Configure those
separately. There is no schema migration or new runtime dependency.

See [alpha-4a release notes](RELEASE-alpha-4a.md), `make test-snmp-forward`
and `make test-snmp-forward-runtime`.

## Alpha-3a-r4: temporary SNMP timeout protection

This timeout protection originated in alpha-3a-r4 and is retained in alpha-4a.
Administrative target `is_active` remains independent of runtime polling
eligibility. By default, three consecutive timed-out GET requests to the same
configured address (case-insensitive) and SNMP community (case-sensitive)
trigger a 900-second hold for all of that polling identity's OIDs. The timeout
count includes completed Net-SNMP requests, not individual internal retries.
A real SNMP reply resets the streak even if the OID is unsupported. Local
configuration or transport errors other than `STAT_TIMEOUT` neither count nor
clear the streak. Different address aliases and communities are independent.

The hold skips subsequent matching OIDs in the current cycle and subsequent
cycles until the deadline has passed at the beginning of a cycle. The first
eligible request after expiry serves as the recovery probe. A timeout reopens
the hold immediately; an SNMP response restores normal polling. Other hosts
continue normally. Skipped rows retain their last actual result and timestamp,
are not treated as valid new samples, and are not written again to the target
value cache. The ticker and direct SNMP payload distinguish temporary holds
from administrative enable/disable.

The SNMP Manager includes **Poll state**, **Timeout Protection** settings and
**Resume Selected Host(s)**. The state column is refreshed with the existing
Refresh action. Clearing a hold (or reaching its expiry) makes the host
eligible on the next ordinary polling cycle, not an immediate network request.

```text
/snmp hold status
/snmp hold threshold 3
/snmp hold duration 900
/snmp hold resume hoth.gigaware.lan
/snmp hold resume *
/save config
```

Configuration keys: `snmp_timeout_threshold` (0–100, 0 disables protection)
and `snmp_timeout_hold_sec` (10–86400 seconds). Changing either setting clears
runtime timeout state. Holds survive an ordinary target reload for identities
that still have an enabled OID, but reset at application restart. No database
schema change or extra thread is required. See
[release notes](RELEASE-alpha-3a-r4.md) and `make test-snmp-hold`.

## Alpha-3a-r3: human-readable Linux thread names

AITerm-owned threads now have descriptive kernel-visible names, defined in
`thread_names.h`. Linux limits names to 15 visible bytes; the main thread
remains `aiterm` so existing `pgrep -x aiterm` and `ps -C aiterm` workflows
continue to work. POSIX workers use the existing `SET_THREAD_NAME()` helper
on entry; GLib workers are named at creation. No CPU affinity, priority,
worker count or scheduling changes are introduced.

```sh
ps -T -p "$(pgrep -n -x aiterm)" -o pid,tid,psr,pcpu,stat,comm
top -H -p "$(pgrep -n -x aiterm)"
make test-thread-names
```

Names include `aiterm-hostmon`, `aiterm-hostana`, `aiterm-hostdb`,
`aiterm-snmp`, `aiterm-ai`, `aiterm-ai-inv`, `aiterm-report`, `aiterm-tee`,
`aiterm-snmp-ai` and `aiterm-upload`. Short-lived database, session, policy
and directive workers also have role-specific names. GTK/GLib/GIO, graphics
and other library-owned workers retain their own names. OpenSSH is a child
process, not an AITerm-owned thread. See [r3 release notes](RELEASE-alpha-3a-r3.md)
for the complete mapping and validation scope.

## Alpha-3a-r2: memory hygiene and pointer safety

This maintenance revision preserves the GitHub alpha-3a-r1 code-scanning fixes
and all alpha-3a infrastructure features. ANSI debug formatting now uses
immutable palette strings, borrowed local references and bounded stack buffers.
The disabled SNMP ticker reuses its cached text and Unicode buffer instead of
allocating them every animation tick. Temporary formatting buffers and an
ANSI-stripped SSH result are also released or avoided.

Optional GCC diagnostic builds (not required for a normal build):

```sh
make analyzer    # clean build with GCC -fanalyzer
make asan        # clean build with AddressSanitizer and UndefinedBehaviorSanitizer
ASAN_OPTIONS=detect_leaks=1 ./aiterm
make clean && make  # restore normal executable before installation
```

These builds replace the local executable; do not install an instrumented
binary as the normal release. Toolkit/driver allocations and analyzer warnings
require individual investigation. See [r2 release notes](RELEASE-alpha-3a-r2.md)
for validation scope and outstanding target-system tests.

## What's New in 0.9.15-alpha-3a

AITerm now correlates recent adverse observations across distinct host names
before asking an AI provider to interpret them. It does not require an AI
provider, new polling, or a database migration to identify candidates.

- **Connectivity and interface symptoms:** SSH collection failure transitions,
  explicit SNMP operational-down/lower-layer-down transitions, and rising
  IF-MIB interface error-rate alarms.
- **Concurrent resource pressure:** separate groups for memory, root disk and
  swap threshold crossings. Uptime decreases form a separate possible-reboot
  group; a decrease does not establish the cause of a reboot.
- A candidate requires at least two distinct host names with observations in
  the same fixed 15-minute window, among events observed in the last 60 minutes.
  Observation timestamps, rather than analyzer execution timestamps, determine
  the grouping. Host names are compared case-insensitively with trailing dots
  ignored; short names, FQDNs and IP aliases are not resolved to a common identity.
- A maximum of one recent qualifying group per symptom family is shown, with
  up to six representative events per group and an omitted-host count. Results
  are based on the existing 512-event in-memory buffer and are not a complete
  incident history. A recovery is not counted as an adverse event, but an earlier
  adverse observation can still appear until it ages out; this is retrospective
  correlation, not a live incident state machine.
- Suppressed events (including maintenance observations) do not contribute to
  candidates. Failed SNMP polls and database-restored SSH samples do not create
  analyzer transitions. Local thresholds use the local collector timestamp.
  Non-service maintenance suppression now also considers observation time when
  the relevant window is still present in the policy store.
- Use **Managers → Host Analysis Manager → Correlations** to show a snapshot
  in the existing details pane. The hostname search filters which candidates
  qualify, not their peers; the collector-source selector does not filter the
  correlation calculation. Select a host or refresh to return to host details.
- Manual, periodic and event-driven read-only AI reports include the relevant
  candidate context within the existing request budget. Event reports still
  acknowledge the original event sequence only after a successful response;
  correlation creates no synthetic event or additional provider request or
  historical query. The same candidate may appear in multiple existing reports.

```text
/hosts correlate
/hosts correlate xen*
/hosts correlate *.example.net
```

An empty result means insufficient matching buffered evidence, not proof of
infrastructure health. An SSH collection failure does not prove a host outage;
co-occurring interface alarms do not prove that the device caused other failures.
Validate topology, shared dependencies, administrative state and collector
health independently. No topology discovery or automated remediation is added
by 3a. Service criticality and maintenance behavior from alpha-2b are retained.

Run `make test-host-correlation` for the standalone C regression suite.
For analyzer/report integration use `make test-host-service-events` and
`make test-host-report` on a system with the build dependencies installed.
See [alpha-3a release notes](RELEASE-alpha-3a.md). A clean rebuild is required.
Source packages now retain regression test sources and release notes. Generated
`.o`, `.d`, build ID and resource files are excluded from this release archive.

## Alpha-2b: Service criticality and maintenance awareness

- Per-host exact systemd unit criticality: critical, high, normal (default),
  low, ignored. Low and ignored observations are recorded but do not trigger
  event-driven AI reports. Severity informs the report, not queue ordering.
- One persistent maintenance window per host, immediate or scheduled in UTC.
  Windows expire automatically (start inclusive, end exclusive). New events
  classified during maintenance are retained but excluded from automatic event
  reports. Existing queued/in-flight alerts are not retroactively canceled;
  manual and periodic reporting, telemetry and persistence continue.
- Service events identify individual failed units and re-alert on a later fresh
  observation if a unit remains failed after suppression ends. No recovery is
  inferred from incomplete failed-unit lists; disappearance from a complete
  list does not establish that the unit is running. First observed failures
  can generate events. Only the existing local systemd collector supplies unit
  evidence; remote policies are metadata until a future remote collector exists.
- Service Criticality and Maintenance buttons use the manager CSS theme. Both
  policies use the existing local user's host-policies.ini with atomic writes;
  no new MariaDB schema, polling requests or dependencies.

```text
/hosts service list [HOST]
/hosts service set HOST UNIT critical|high|normal|low|ignored
/hosts service remove HOST UNIT
/hosts maintenance list
/hosts maintenance show HOST
/hosts maintenance start HOST MINUTES ["reason"]
/hosts maintenance schedule HOST YYYY-MM-DDTHH:MM:SSZ YYYY-MM-DDTHH:MM:SSZ ["reason"]
/hosts maintenance clear HOST
```

Maintenance duration: 1 minute to 30 days for immediate windows; scheduled
windows must end in the future and last no more than 30 days. Saving a window
replaces the previous window for that host. Removing a host role does not
remove independent service rules or maintenance windows. Other event types
retain change-driven behavior and are not replayed automatically after a window.
A clean rebuild is required. See `RELEASE-alpha-2b.md`.

## Alpha-2a: Host roles and expected availability

Host policies assign a role and an availability expectation to an exact hostname.
The Host Analysis Manager has Role and Expected columns and a **Host Policy**
button for the selected host. The same policies are available in dumps, event
messages and read-only AI reports. Policy edits are local operations, not AI
requests. Policies persist in `$XDG_CONFIG_HOME/aiterm/host-policies.ini`
(default `~/.config/aiterm/host-policies.ini`), independently of MariaDB.

```text
/hosts policy list
/hosts policy set xen.gigaware.lan hypervisor always
/hosts policy set workstation.example workstation intermittent
/hosts policy show xen.gigaware.lan
/hosts policy remove workstation.example
```

Roles: `unspecified`, `server`, `workstation`, `router`, `switch`, `firewall`,
`hypervisor`, `storage`, `domain-controller`, `access-point`, `printer`, `other`.
Expectations: `unspecified` (default), `always`, `intermittent`, `unmanaged`.
Hostnames are case-insensitive; trailing dots are normalized. Policies are exact,
not wildcards, and can be set before a collector discovers the host. Different
names/IP addresses are not automatically merged. Unmanaged is an expectation
label, not a switch to disable collectors or notifications.

Availability is a separate interpretation of recent successful local, live SSH
or valid SNMP evidence (freshness window: max of 900 seconds and three local
refresh intervals). Cached SSH database restores do not establish current
availability. An SSH failure, stale data, and paused monitoring remain unknown,
not proof of an outage. Fresh successful evidence from another source takes
precedence over a failed collection; the timestamps and raw collector errors
remain visible. Alpha-2b adds separate service and maintenance policy controls.

See `RELEASE-alpha-2a.md` and `make test-host-policy`.

## What's New in 0.9.15-alpha-1g

The 0.9.15 series focuses on **infrastructure intelligence**: collect and
retain observations locally, calculate trends without AI requests, and use
AI to interpret selected infrastructure evidence.

### Alpha-1g: Multi-host comparative charts and historical uptime

- Open **Managers → Host Trends Manager** or `/hosts charts *`. Choose
  **Compare hosts: history** for a shared-axis time series, or **Compare hosts:
  latest values** for horizontal bars. The original individual host mode remains.
- Select a common resource metric (uptime in days, load, memory, disk or swap)
  or, in the SNMP counter category, an exact OID. Only hosts with valid returned
  samples for the metric participate; matching OIDs do not prove that interface
  instances are semantically equivalent on different devices.
- The color-coded host checklist controls visibility in both comparison views.
  Hover to inspect timestamps and source identity. Latest values are observations
  within the chosen window, not synchronized measurements or extrapolations.
  Stale bars are dimmed and the legend marks samples older than 15 minutes at query time.
- Uptime is retrieved from the existing local JSON and SSH history; no migration.
  Older local zero uptime values are omitted because they cannot be distinguished
  from an unsuccessful uptime read. Historical gaps remain visible.
- One series per exact hostname and selected metric: freshest valid source wins,
  with local preferred on ties. Sources are not stitched together. Host aliases
  are not resolved. All series remain available in individual mode.
- Comparison counts describe the returned history, not the full configured
  inventory. The existing 200,000-row and 256-series limits remain explicit.
  Visibility resets on metric changes or a refreshed query.
- No new dependencies, AI calls, collection jobs, or database threads.
  Run `make test-host-chart` for individual and comparative rendering and lookup tests.
  See [alpha-1g release notes](RELEASE-alpha-1g.md).

### Alpha-1f-p1-r4: File chooser theme

- Apply the shared `session-dialog` manager-window CSS to the upload chooser.
- Style the file browser, sidebar, header and action controls with the same dark, amber and green palette; keep the extra rules scoped to the upload dialog.
- Preserve the flat paperclip, button position, File menu entry, text commands and asynchronous worker.

### Alpha-1f-p1-r3: Paperclip appearance

- Restore the original icon-only symbolic paperclip with the same flat GTK style as the Send and Copy buttons.
- Retain the working r2 layout, button diagnostics, File menu entry, and `/upload file` command.
- No changes to the chooser, upload worker, or AutoChunk logic. Desktop verification of the restored appearance and click behavior remains necessary.

### Alpha-1f-p1-r2: Upload control revision

- Preserve `/upload file`, the working command-based file chooser entry point.
- Add **File → Analyze File…** and an ordinary labeled **Upload** button at the left of the input bar, with mapping, signal, press and release diagnostics.
- Bound the status label width and show its full progress message in a tooltip.
- No changes to the live-tested background worker or AutoChunk planner. The original missing mouse-event cause remains unconfirmed; verify the new control on the affected desktop.

### Alpha-1f-p1-r1: File chooser revision

- Explicitly show and present a nonmodal GTK file chooser; dispatch on its response instead of running a nested dialog loop.
- Trace paperclip clicks, chooser creation, mapping and selection in debug mode.
- Track chooser ownership in `AppContext` and generated header dependencies in the Makefile.
- Run `make test-file-upload-dialog` in a graphical session for the chooser smoke test.

### Alpha-1f-p1: Background file analysis and AutoChunk resilience

- The paperclip reads selected UTF-8 text files in a dedicated, joinable
  `aiterm-upload` worker. No terminal capture or file reading on GTK's thread.
- File contents are separate source data (`TAG_FILE`), not repeated user prompts.
  The response is read-only, isolated from conversation history and automatic
  command execution. No file or result is automatically saved to MariaDB.
- One active AI job at a time. Local commands, terminals and managers remain
  available; new AI requests wait until the upload ends. Use `/upload status`
  and `/upload cancel` to inspect progress and cooperatively cancel it.
- Shared bounded chunk planning reserves instruction and markup space, limits
  ingestion to 32 passes and checks complete source coverage before synthesis.
  Oversized inputs are rejected explicitly. No secondary provider-side splitting.
- See [alpha-1f-p1 release notes](RELEASE-alpha-1f-p1.md) and run
  `make test-auto-chunk`, `make test-file-upload`.

### Alpha-1f: Native Host Trends Manager

- Open **Managers → Host Trends Manager**, the **Trends** button in the Host
  Analysis Manager, or `/hosts charts [hostname/glob]`.
- Choose resources or SNMP counter rates, a host pattern and a 1h/6h/24h/7d/30d
  historical window; click **Load / Refresh**, then select an individual series.
- Native Cairo plotting uses actual timestamps, fixed 0–100% axes for utilization,
  automatic axes for load/rates, sample statistics and mouse inspection.
- Missing resource observations beyond 15 minutes break lines. SNMP rates are
  independent intervals, with dashed amber for estimated rollovers, and no
  interpolation across excluded intervals. Counter rates remain raw increments/s.
- Uses the existing asynchronous Host DB queries and structured trend engine;
  no additional collector, thread, database schema or AI request. Stale replies
  are ignored after refreshing or closing the window. Row and series caps are shown.
- `make test-host-chart` exercises the Cairo renderer and interval lookup without
  a display, database or SNMP device. See [alpha-1f release notes](RELEASE-alpha-1f.md).

### Alpha-1e: Historical intelligence in AI host reports

- Manual, periodic and significant-event reports now combine current snapshots
  with seven days of resource trends and 24 hours of SNMP counter rates.
- Historical queries run on the existing Host DB worker, scoped to the manual
  pattern, full inventory, or affected event hosts. The GTK scheduler prepares
  evidence asynchronously without reserving the AI processing slot until submission.
- A 45-second preparation deadline permits snapshot-only or partial-history
  reports if the database is slow or unavailable. Missing and shortened evidence
  is explicitly identified. Existing SQL queries may still finish after that deadline.
- Provider-specific byte budgets are partitioned between current observations,
  resource history and SNMP history; large sections are shortened at line boundaries.
- The existing read-only response path, event acknowledgement and automatic
  reporting controls remain in use. One provider request per submitted report.
- `strip_blank_lines()` releases its intermediate result and ANSI debug color
  allocation, retaining the final ANSI stripping and returning its owned buffer.
  `strip_ansi()` also avoids leaking debug color allocations on allocation failure.
- Regression tests: `make test-host-counter` and `make test-host-report`.
  See [alpha-1e release notes](RELEASE-alpha-1e.md).

### Alpha-1d: Historical SNMP counter rates

- Query stored SNMP Counter32 and Counter64 readings with `/hosts trends snmp`.
- Preserve exact unsigned counter values and width in existing JSON history;
  older explicitly typed Net-SNMP text remains readable.
- Calculate min/max/latest and time-weighted mean increments per second,
  with sample freshness and rate coverage. Infer possible single wraps near
  counter boundaries; exclude other decreases, invalid samples, type changes
  and intervals longer than 15 minutes.
- Avoid writing failed polls over previous successful observations. Clear
  cached readings when a target's identity changes on reload.
- No schema migration, new dependencies or AI calls. See
  [alpha-1d release notes](RELEASE-alpha-1d.md).

### Alpha-1c-p1: Host DB connection recovery

- Dedicated worker explicitly reconnects after lost connections, including
  an unavailable database at startup; no transparent reconnect within a transaction.
- Connection retries use 5, 10, 20, 40 and 60-second backoff, capped at 60 seconds.
- Up to 1,024 outstanding jobs are admitted, including deferred writes and the
  active job. Writes waiting for a connection are retained in memory and replayed
  in FIFO order. New jobs are rejected when the cap is reached.
- SSH history transactions with an unknown COMMIT outcome are not replayed;
  the status counters identify these cases. Other writes may be replayed on
  connection loss where safe. Non-connection SQL errors are not retried.
- Historical queries receive an explicit failure response while disconnected.
  `/hosts db status` shows the last known connection state, reconnect counts,
  deferred work, rejections, failures and the last error.
- A clean shutdown cancels undelivered Host DB replies, and does not wait for
  an unavailable server to return. Deferred jobs are not durable across restarts.
- No new dependencies or database schema changes. See
  [alpha-1c-p1 release notes](RELEASE-alpha-1c-p1.md).

### Alpha-1c: architecture and SNMP Manager fix

- Centralized named Host Analysis structures, enumerations and callback
  types in `appcontext.h`, leaving module headers focused on their APIs.
- Grouped analyzer state under `app->host_analysis.analyzer` and scheduled
  SSH collection under `app->host_analysis.ssh_schedule`.
- Registered the Host Analysis Manager under `app->manager.host_analysis`.
- Preserved independently allocated asynchronous jobs and trend series;
  no singleton job buffers or intended changes to collection/reporting logic.
- Fixed SNMP Manager Edit and Delete in GTK multiple-selection mode.
  Edit requires one selected row; Delete supports confirmed bulk deletion,
  with Cancel as the default. Toggle Active remains multi-select capable.
- No new dependencies or database schema changes in alpha-1c. A clean
  rebuild is required because the `AppContext` layout changed.

### Alpha-1a / alpha-1b: historical resource trends

- Historical load, memory, swap and root-disk statistics from successful
  local and SSH samples, with independent collector series.
- Selectable 1-hour, 6-hour, 24-hour, 7-day and 30-day windows; hostname
  glob filtering and sample freshness information.
- Sustained threshold pressure and disk growth projections calculated
  locally, without consuming AI tokens.
- Corrected ANSI escape stripping for plain-text AI pane output.

### 0.9.14: Host Analysis foundation

- Local Linux and systemd collection, imported SNMP observations, and
  opt-in remote Linux collection through OpenSSH.
- Dedicated MariaDB worker for inventory, latest observations, historical
  telemetry and retention cleanup.
- Local change detection, event history, periodic and event-driven
  read-only AI reports, and independent automatic reporting controls.
- Host Analysis Manager with hostname/source filtering, SSH collection
  controls and reporting settings.
- Host Analysis master toggle integrated with idle suspension; standalone
  SNMP polling remains independent.

See [Host Analysis and Historical Trends](#host-analysis-and-historical-trends)
for details, including the alpha-1c SNMP Manager selection fix.
Alpha-1c and its SNMP hotfix were built, tested and published by the maintainer.
Alpha-1c-p1 passed initial maintainer runtime testing; deliberate outage/recovery testing remains outstanding. Alpha-1d requires target-system build and validation.

## Earlier Release Highlights

### 0.9.13-epsilon-fix1

- Fixed Auto Execute dispatch ordering for AI-directed tab navigation. Commands are now queued only after a requested tab switch succeeds, so they target the selected terminal. Responses requesting another targeted inspection remain non-executable intermediate steps.

- **Targeted tab inspection.** When a bounded initial tab snapshot is insufficient, the AI can request a larger recent-output snapshot from one specific tab using its stable UUID. The GTK main thread resolves the UUID at inspection time; a closed or unknown tab cannot silently redirect the request.
- **Bounded multi-step investigation.** The AI can continue the original question with the additional evidence and its previous findings. At most two targeted inspections are allowed per user request, limiting recursive requests and context growth.
- **Source-aware evidence.** Targeted context includes the selected tab's current index, stable UUID, title, active status, and recent output. The AI is instructed to attribute findings to their source and distinguish observation from inference.
- **Execution remains separate.** Inspection and tab-navigation markers do not grant command-execution rights. Responses requesting either action are excluded from Auto Execute processing.
- **Retained initial context.** The follow-up includes the original multi-tab snapshot and appends the targeted evidence, allowing the AI to correlate it with other sessions rather than replacing the original context.

### 0.9.13-delta

- **AI-aware multi-tab context.** Manual AI requests include a bounded snapshot of each open terminal tab, labeled by tab number, title, and active status, while preserving the focused-tab context path.
- **AI-directed tab navigation.** Each tab receives a stable UUID, included in the tab snapshot. The AI may request a visible tab switch using that UUID; the GTK main thread resolves it against the current tab list, so tab reordering or closure cannot silently redirect the action. The marker is stripped from the displayed and saved answer. This does not grant command-execution capability.
- **Per-tab snapshots are bounded.** Each tab contributes at most 5,000 bytes from a recent 180-row window to limit request growth. Stable tab UUIDs are generated at creation and survive notebook reordering; requests targeting a tab that has since closed are rejected.
- **Tab navigation is intentionally limited.** This release permits AI-initiated switching only. It does not let the AI open or close tabs or execute commands through the navigation mechanism.

### 0.9.12-gamma

- **Per-tab Tee capture.** Terminal capture now works in every open tab,
  not just the newest one. Each VTE keeps its own row counters and its
  own 250 ms watcher timer. Captures are stamped `[tab pts/N]`, and a
  manual AI question uses only the focused tab's text (see
  [Tee Capture and Tabs](#tee-capture-and-tabs)).
- Provider-specific encrypted API keys (`OPENAI_KEY`, `GEMINI_KEY`, ...)
  and an **API Keys** reference window (`Tools → Open api keys window`).
- `--provider` and `--bw` command-line options.
- Config file lookup across several locations, plus the `AITERM_CONFIG`
  environment variable.
- Environment overrides for provider, model, and transport settings.
- `make install` / `make uninstall` targets and SQL-script-driven schema
  initialization.

### 0.9.12-alpha / beta

- **AutoChunk** reworked around a provider-aware single-request context
  budget (see [AutoChunk and Context Budget](#autochunk-and-context-budget)).
- History loading obeys the same request budget instead of always loading
  up to 100 records.
- OpenAI-compatible and Gemini requests no longer append every terminal
  chunk into one oversized request. Large captures stay preserved in
  MariaDB; only the bounded portion is sent in the current stateless API
  request.
- Final serialized JSON payload diagnostics for troubleshooting provider
  limits.
- Fresh terminal output is harvested before a manual AI request, so
  output that arrived between Tee timer cycles is available immediately.
- API conversation history includes only non-TEE `user` and `assistant`
  rows and excludes `API_ERROR:` responses, so terminal/SNMP telemetry
  and provider failures cannot masquerade as conversation turns.
- Opening the Provider Manager synchronizes pending terminal output and
  persists the Tee accumulator without launching an AI request.
- Fixed a NULL dereference and an early-return allocation leak in
  AutoChunk.

------------------------------------------------------------------------

## Table of Contents

1. [Architecture at a Glance](#architecture-at-a-glance)
2. [Major Features](#major-features)
3. [System Requirements](#system-requirements)
4. [Build Dependencies](#build-dependencies)
5. [Building from Source](#building-from-source)
6. [Installing](#installing)
7. [Configuration](#configuration)
8. [Encrypted Credentials](#encrypted-credentials)
9. [AI Providers](#ai-providers)
10. [Provider Manager and API Keys Window](#provider-manager-and-api-keys-window)
11. [AutoChunk and Context Budget](#autochunk-and-context-budget)
12. [MariaDB Database](#mariadb-database)
13. [Terminal and AI Workflow](#terminal-and-ai-workflow)
14. [Tee Capture and Tabs](#tee-capture-and-tabs)
15. [Menus](#menus)
16. [System Toggles](#system-toggles)
17. [Idle Suspension](#idle-suspension)
18. [Automatic Execution and Policies](#automatic-execution-and-policies)
19. [Noise Filtering](#noise-filtering)
20. [Smart Cache](#smart-cache)
21. [Rate Limiting](#rate-limiting)
22. [AI Retry](#ai-retry)
23. [SNMP Monitoring](#snmp-monitoring)
24. [Host Analysis and Historical Trends](#host-analysis-and-historical-trends)
25. [Sessions and Persistent Context](#sessions-and-persistent-context)
26. [History Manager](#history-manager)
27. [Exporting Sessions](#exporting-sessions)
28. [Printing](#printing)
29. [Multi-Tab Terminal](#multi-tab-terminal)
30. [Other GUI Features](#other-gui-features)
31. [XML Payload Tagging](#xml-payload-tagging)
32. [Debugging](#debugging)
33. [Command Reference](#command-reference)
34. [Command-Line Options](#command-line-options)
35. [Environment Variables](#environment-variables)
36. [Configuration Reference](#configuration-reference)
37. [Troubleshooting](#troubleshooting)
38. [Development Notes](#development-notes)
39. [Project File Map](#project-file-map)
40. [Security Notes](#security-notes)
41. [Known Limitations and Source-Tree Caveats](#known-limitations-and-source-tree-caveats)
42. [Recommended First-Run Procedure](#recommended-first-run-procedure)
43. [License](#license)
44. [Man Pages](#man-pages)
45. [Development Roadmap](#development-roadmap)

------------------------------------------------------------------------

# Architecture at a Glance

``` text
                    +----------------------+
                    |      aiterm GUI      |
                    |       GTK 3          |
                    +----------+-----------+
                               |
                 +-------------+-------------+
                 |                           |
        +--------v--------+         +--------v--------+
        | Terminal / VTE  |         |     AI Pane     |
        | Multi-tab shell |         | GTK Text View   |
        +--------+--------+         +--------+--------+
                 |                           |
        +--------v---------------------------v--------+
        |            Application Context              |
        |                 AppContext                  |
        +----+-----------+-----------+-----------+----+
             |           |           |           |
        +----v---+   +---v----+  +---v----+  +---v----+
        |  Tee   |   | Session|  |  SNMP  |  | Auto   |
        | Engine |   | / DB   |  | Poller |  | Exec   |
        +----+---+   +---+----+  +---+----+  +---+----+
             |           |           |           |
             +-----------+-----------+-----------+
                         |
                   +-----v------+
                   | AutoChunk  |
                   | (budget)   |
                   +-----+------+
                         |
                   +-----v------+
                   | AI Provider|
                   | Abstraction|
                   +-----+------+
                         |
             +-----------+-----------+
             |                       |
       +-----v------+          +-----v------+
       |   Gemini   |          | OpenAI-    |
       | generate   |          | compatible |
       | Content    |          | providers  |
       +------------+          +------------+
```

The provider abstraction distinguishes Gemini's `generateContent`
protocol from OpenAI-compatible Chat Completions providers.

GTK is event-driven, and aiterm uses GTK/GLib timers, signals, and event
handlers for the GUI, the per-tab Tee watchers, the SNMP ticker, the idle
watchdog, and other asynchronous operations. All AI and SQL transactions
run on worker threads and report back to the GTK main thread.

------------------------------------------------------------------------

# Major Features

## Dual-pane interface

-   A VTE-backed terminal pane with multi-tab support.
-   An AI conversation/output pane with an input line.
-   A token/status area.
-   An optional SNMP ticker.

The terminal remains a normal shell while AI features are selectively
enabled.

## AI provider abstraction

The request layer is centralized in `ai_provider.c`. Built-in provider
names:

``` text
openai   gemini   groq   openrouter   mistral   claude   ollama   custom
```

Gemini uses its own `generateContent` protocol. All other providers use
the OpenAI-compatible Chat Completions path. Each provider has its own
encrypted API key.

## Persistent sessions

Sessions use UUIDs and are stored in MariaDB. Sessions can be created,
listed, loaded, described, deleted, marked as the default session, and
used to restore selected configuration values.

## Terminal capture / Tee

Tee captures terminal activity for AI analysis and for the database
history. It works with Auto Reply so captured output can be analyzed
automatically. Capture runs per tab.

## Automatic execution

AI-generated commands can be placed in an execution queue. A policy
system (ALLOW / BLOCK / APPROVE per command) and confirmation dialogs
govern what actually runs.

## SNMP telemetry

Polls configured targets and OIDs, shows a scrolling ticker, optionally
sends telemetry to the AI, and provides a GUI and command interface for
managing targets.

## Infrastructure monitoring and intelligence

Host Analysis combines local Linux, systemd, SNMP and explicitly opted-in
SSH observations into a host inventory. Historical data and significant
changes are retained in MariaDB. The local trend engine provides numerical
statistics and cross-host correlation candidates without contacting an AI provider,
while optional read-only AI reports interpret current and historical host evidence.

## AutoChunk

Provider-aware context budgeting keeps each stateless API request within
a safe size while the full capture history stays in MariaDB.

## Smart Cache, noise filtering, rate limiting, AI Retry

Described in their own sections below.

## Export and printing

Export the active session as Plain Text, HTML, JSON, or XML. A GTK print
workflow is also provided.

## Encrypted credentials

Provider API keys and the MariaDB password are encrypted in the config
file with AES-256-CBC (OpenSSL).

------------------------------------------------------------------------

# System Requirements

Linux only. A graphical session is required (aiterm is a GTK desktop
application). The program also requires at least one non-loopback IPv4
network interface at startup; otherwise it exits (see
[Known Limitations](#known-limitations-and-source-tree-caveats)).

Required to build:

-   GCC or a compatible C compiler, GNU Make, `pkg-config`
-   GTK 3, VTE 2.91, GLib 2.x (including GIO)
-   libcurl, json-c
-   MariaDB/MySQL client development libraries
-   OpenSSL (libcrypto), libuuid, Net-SNMP
-   `glib-compile-resources` (GLib tools)
-   `uuidgen` (used to generate the build ID)

A running MariaDB/MySQL server is needed for sessions, history, noise
filters, policies, SNMP targets, and historical Host Analysis data.
The OpenSSH client (`ssh`) is required for remote host collection.

------------------------------------------------------------------------

# Build Dependencies

## Debian / Ubuntu

``` bash
sudo apt update

sudo apt install \
    build-essential \
    pkg-config \
    uuid-runtime \
    uuid-dev \
    libgtk-3-dev \
    libvte-2.91-dev \
    libglib2.0-dev \
    libcurl4-openssl-dev \
    libjson-c-dev \
    libssl-dev \
    libmariadb-dev \
    libmariadb-dev-compat \
    libsnmp-dev
```

The Makefile auto-detects the MariaDB pkg-config module
(`libmariadb`, then `mariadb`, then `mysqlclient`). Check what your
system provides:

``` bash
pkg-config --list-all | grep -Ei 'mariadb|mysql'
```

Verify the main dependencies:

``` bash
pkg-config --modversion gtk+-3.0
pkg-config --modversion glib-2.0
pkg-config --modversion gio-2.0
pkg-config --modversion vte-2.91
pkg-config --modversion libcurl
pkg-config --modversion json-c
```

The Makefile links with: `pthread curl crypto uuid netsnmp`.

## openSUSE

Install the development packages for: `gtk3`, `vte`, `glib2`, `libcurl`,
`json-c`, `mariadb-connector-c`, `openssl`, `libuuid`, `net-snmp`,
`pkg-config`, `make`, `gcc`. Install the GLib resource compiler and `uuidgen` as well.
Use OpenSSH for remote collection.

The code includes `<mariadb/mysql.h>` and the Makefile may add
`-I/usr/include/mysql/` on some distributions. If `mysql.h` cannot be
found, confirm the MariaDB Connector/C development package is installed.

------------------------------------------------------------------------

# Building from Source

``` bash
cd /path/to/aiterm
make
```

Clean rebuild:

``` bash
make clean
make -j"$(nproc)"
```

`make clean` removes the objects, the `aiterm` binary, the generated
`resources.c`, and the generated `build_id.h`.

The build generates:

-   `resources.c`, from `resources.xml` and `aiterm-icon.png`, using
    `glib-compile-resources`.
-   `build_id.h`, containing a UUID build ID (`uuidgen`) and a build
    timestamp.

If `uuidgen` is missing on Debian/Ubuntu: `sudo apt install uuid-runtime`.

> **Clock skew:** if `make` warns that a file has "a modification time in
> the future", your system clock is behind the file timestamps (common in
> VMs). Run `make clean && make`, or `touch *.c *.h`, or fix the clock.

## Verify the build

``` bash
./aiterm --version
./aiterm --features
./aiterm --help
./aiterm --provider
```

------------------------------------------------------------------------

# Installing

The Makefile provides install targets:

``` bash
sudo make install
```

| Target            | Action                                                       |
|-------------------|--------------------------------------------------------------|
| `make install`    | Builds, then runs `install-bin`, `install-db` and `install-man`             |
| `make install-bin`| Installs `aiterm` to `$(DESTDIR)$(PREFIX)/bin` (mode 0755)   |
| `make install-db` | Installs `db/*.sql` to `$(DESTDIR)$(DATADIR)/aiterm/db`      |
| `make install-man`| Installs the three bundled man pages                         |
| `make uninstall`  | Removes only what install placed                             |

Defaults: `PREFIX=/usr/local`, `DATADIR=/usr/share`, so the binary goes to
`/usr/local/bin/aiterm` and the SQL scripts to `/usr/share/aiterm/db`.

``` bash
make install PREFIX=/opt/aiterm            # relocate the binary
make install DATADIR=/opt/aiterm/share     # relocate the SQL scripts
make install DESTDIR=/tmp/stage            # staging root for packaging
```

`DESTDIR` is used only by the install/uninstall recipes. It is *not*
compiled into the binary. The final `SQLDIR` is baked into the binary as
`AITERM_SQL_DIR_DEFAULT`, so if you override `DATADIR` you must build with
the same value. You can also override the location at run time with
`AITERM_SQL_DIR`.

> **Note:** `install-db` copies `db/*.sql`. If there is no `db/` directory
> it prints a warning and skips the schema install. This release includes
> `db/001_...sql` through `db/008_host_analysis_zeta.sql`. See
> [MariaDB Database](#mariadb-database) for schema requirements.

For development you can also run `./aiterm` directly from the build
directory.

------------------------------------------------------------------------

# Configuration

## Config file location

At startup aiterm looks for its configuration file in this order and uses
the first one that exists:

1.  The path in the `AITERM_CONFIG` environment variable
2.  `/etc/.<UID>.aiterm.conf` (per-user file in `/etc`, where `<UID>` is
    the numeric user id)
3.  `~/.config/aiterm.conf`
4.  `~/.aiterm.conf`
5.  `/etc/aiterm.conf` (default if nothing else is found)

Run with `--debug` to see which file was chosen.

When aiterm runs as root it forces `HOME=/root` and related XDG variables
to `/root/...` before the lookup.

The repository contains `aiterm.conf.example`, a minimal starting file.
The running application's `save_config()` writes the full format.

## Important configuration behavior

Saved configuration begins with:

``` text
# WARNING: Any changes made to this file will be overwritten
```

-   Manual edits can be overwritten whenever the app saves its config
    (for example `Configuration → Save to Conf File` or `/save config`).
-   Prefer the Provider Manager and the toggle menus where practical.
-   Back up the file before major changes.
-   `save_config()` rewrites the file in its own format; comments you add
    are lost.
-   `save_config()` does not write the legacy `api_key=` line any more.

## Creating the initial configuration

``` bash
cp aiterm.conf.example ~/.config/aiterm.conf     # or /etc/aiterm.conf
chmod 600 ~/.config/aiterm.conf
```

Then edit the values:

``` ini
provider=gemini
model=gemini-flash-latest

GEMINI_KEY=<encrypted Gemini key>

db_host=127.0.0.1
db_user=aiterm
db_pass=<encrypted DB password>
db_name=aiterm_db
```

Do **not** put plaintext API keys or database passwords in the file. The
loader expects encrypted values.

If `provider=` is absent from the file, the loader defaults to `openai`.

------------------------------------------------------------------------

# Encrypted Credentials

aiterm encrypts, using AES-256-CBC with a master key:

-   Each provider's API key (`OPENAI_KEY`, `GEMINI_KEY`, `GROQ_KEY`,
    `OPENROUTER_KEY`, `MISTRAL_KEY`, `CLAUDE_KEY`, `OLLAMA_KEY`,
    `CUSTOM_KEY`).
-   The MariaDB password (`db_pass`).

## Supply the master key

``` bash
./aiterm --master='YOUR_MASTER_KEY'
```

or

``` bash
export AITERM_MASTER_KEY='YOUR_MASTER_KEY'
./aiterm
```

If neither is supplied, the application prompts for it
(`Enter Master Encryption Key:`).

## Encrypt a key or password

``` bash
./aiterm --master='YOUR_MASTER_KEY' --crypt-pw='PLAINTEXT_SECRET'
```

The program prints the encrypted string. Put it in the matching field:

``` ini
GEMINI_KEY=ENCRYPTED_VALUE
db_pass=ENCRYPTED_VALUE
```

## Inspect decrypted credentials

``` bash
./aiterm --master='YOUR_MASTER_KEY' --decrypt-pw
```

This prints the decrypted value of every provider key
(`OPENAI_KEY` ... `CUSTOM_KEY`) and the database password.

**Use this command carefully.** The output is plaintext. Do not redirect
it to logs, shell history, screenshots, or shared terminal recordings.

## Legacy single-key configs

Older 0.9.x files with a single `api_key=` line are still accepted. The
value is migrated into the configured provider's key slot after the file
is parsed. New configurations should use the provider-specific keys.

------------------------------------------------------------------------

# AI Providers

Implemented in `ai_provider.c`, `gemini.c`, `openai.c`, and
`provider_manager_gui.c`.

| Provider     | Protocol                  | Default base URL                                 | Default model                |
|--------------|---------------------------|--------------------------------------------------|------------------------------|
| `gemini`     | Gemini `generateContent`  | `https://generativelanguage.googleapis.com/v1beta` | `gemini-flash-latest`      |
| `openai`     | OpenAI Chat Completions   | `https://api.openai.com/v1`                      | `gpt-5-nano`                 |
| `groq`       | OpenAI-compatible         | `https://api.groq.com/openai/v1`                 | `openai/gpt-oss-120b`        |
| `openrouter` | OpenAI-compatible         | `https://openrouter.ai/api/v1`                   | `openai/gpt-oss-20b:free`    |
| `mistral`    | OpenAI-compatible         | `https://api.mistral.ai/v1`                      | `mistral-small-latest`       |
| `claude`     | OpenAI-compatible         | `https://api.anthropic.com/v1`                   | `claude-haiku-5-5`           |
| `ollama`     | OpenAI-compatible (local) | `http://127.0.0.1:11434/v1`                      | `llama3.2`                   |
| `custom`     | OpenAI-compatible         | OpenAI defaults, overridden by saved/ENV values  | as configured                |

Notes:

-   Gemini supplies its API key as a query parameter (`key`) against
    `models/<model>:generateContent`.
-   OpenAI-compatible providers use `chat/completions` with an
    `Authorization: Bearer <key>` header.
-   Ollama sends no auth header (no API key required).
-   `claude` uses Anthropic's OpenAI SDK compatibility layer (Chat
    Completions at `https://api.anthropic.com/v1/chat/completions`,
    `Authorization: Bearer <key>`). Anthropic describes this layer as
    intended mainly for testing and comparison. Prompt caching is not
    available through it and Claude's thinking output is not returned.
    Create a key in the Claude Console and store it as `CLAUDE_KEY`.
    Use `claude-sonnet-5-5` in the model field for a stronger model.
-   Values saved by the Provider Manager (base URL, endpoint, auth header
    and scheme, query key, key-in-query flag) override these defaults.
-   Each provider uses only its own key. aiterm does **not** fall back
    from one provider's credential to another's.

------------------------------------------------------------------------

# Provider Manager and API Keys Window

## Provider Manager

Open `Managers → AI Provider Manager`, or:

``` text
/open provider manager
```

It configures: provider name, model, base URL, endpoint, authentication
header and scheme, API key, query-string key name, whether the key is sent
in the query, and the protocol. Built-in templates fill sensible
defaults.

Opening the manager first captures pending terminal output and persists
the Tee accumulator (without sending anything to the AI).

### Test the provider

The manager includes a test operation that sends a small request and
reports whether the provider returned assistant text. It is a quick check
of connectivity, endpoint, model name, key, and protocol.

## API Keys window

`Tools → Open api keys window`, or:

``` text
/open provider api keys
```

Shows a reference window of provider key-signup links (implemented in
`provider_keys.c`). **Key values are never displayed** in this window.

------------------------------------------------------------------------

# AutoChunk and Context Budget

`auto_chunk.c` / `auto_chunk.h` keep each stateless API request inside a
provider-appropriate size.

**Per-request context budgets** (bytes of context, chosen by provider):

| Provider                     | Budget  |
|------------------------------|---------|
| Gemini (or Gemini protocol)  | 32768   |
| OpenAI                       | 16000   |
| Groq                         | 6000    |
| Everything else              | 16000   |

**How the budget is split:**

-   Subtract the prompt and 1536 bytes of conservative protocol/markup allowance.
-   Ordinary interactive requests reserve approximately a quarter of the remaining
    context for history (capped at 12000 bytes). Read-only ingestion and file
    analysis do not load conversational history.
-   Oversized source context is planned before network requests, allowing extra
    room for ingestion and synthesis prompts. At most 32 ingestion passes plus
    one synthesis pass are allowed, with a minimum viable per-pass capacity.
-   Source chunks cover contiguous, non-overlapping bytes and prefer UTF-8-safe
    boundaries near a newline. The configured maximum chunk size is honored.
    Digest size is bounded and shortened digests are explicitly marked. Failed
    ingestion stops the analysis rather than silently skipping source content.
-   Direct provider requests reject oversized contexts rather than splitting
    them again. Budgets are logical text-byte estimates, not exact token or
    serialized HTTP-body limits. Provider-side limits can still reject a request.

Debug mode (`--debug`) prints the budget calculation and the final
serialized JSON payload size for troubleshooting provider limits.

------------------------------------------------------------------------

# MariaDB Database

AITerm uses the MariaDB/MySQL C client. The main application connection
is mutex-protected; Host Analysis has its own dedicated database worker,
queue and connection.

## What the application creates

At startup, on a background thread, aiterm:

1.  Connects to `db_host` as `db_user` (with `CLIENT_MULTI_STATEMENTS`).
2.  Runs `CREATE DATABASE IF NOT EXISTS <db_name>` and selects it.
3.  Executes every `*.sql` file in the SQL directory, in filename order
    (`001_...sql`, `002_...sql`, ...). It stops at the first failing
    script.

## Where the SQL directory is

-   `AITERM_SQL_DIR` environment variable, if set and it exists;
    otherwise
-   `AITERM_SQL_DIR_DEFAULT`, normally `/usr/share/aiterm/db`
    (see [Installing](#installing)).

## Tables used by the code

The core application uses the bundled SQL scripts and prerequisite tables.
The dedicated Host DB worker initializes its own Host Analysis tables
with idempotent DDL in `host_db.c`:

| Table                | Used for                                           |
|----------------------|----------------------------------------------------|
| `aiterm_history`     | Conversation turns, TEE captures, SNMP rows        |
| `sessions`           | Session UUIDs, descriptions, saved toggle states   |
| `snmp_targets`       | SNMP target definitions                            |
| `noise_filters`      | Noise filter patterns                              |
| `command_policy`     | Auto-execute policies (`command_name`, `policy_type`, `risk_level`) |
| `relevance_triggers` | Relevance trigger data                             |
| `host_analysis_hosts` | Host inventory, SSH scheduling and collection statistics |
| `host_analysis_latest` | Latest successful SSH Linux observations |
| `host_analysis_history` | Historical SSH collection results |
| `host_analysis_observation_latest` | Latest successful local, systemd, SNMP and analyzer observations |
| `host_analysis_observation_history` | Historical observation payloads and outcomes |

`aiterm_history` rows include at least: role, content, tee flag
(`is_tee`), session UUID, sequence id, and a creation timestamp. Roles
used include `user`, `assistant`, `terminal`, `snmp`, and `tab` (a
tab-report note saved with `is_tee = 1`; `role` is `VARCHAR(20)`).

> **Important:** `db/` ships scripts `001`-`008` (008 documents the Host DB worker initialization). They create and migrate
> `aiterm_history`, `relevance_triggers`, and `command_policy`, add the
> toggle columns to `sessions`, and index `aiterm_history`. They do **not**
> create `sessions` itself (nor the columns `uuid`, `description`,
> `created_at`, `is_default` the code reads), `snmp_targets`, or
> `noise_filters`. All scripts run alphabetically on every startup, so each
> statement must be idempotent.

## Database permissions

The configured account must be able to connect, create/select the
database (or you create it manually), run the schema scripts, and
insert/update/delete/select rows in the application tables. If the account
cannot create databases, create `aiterm_db` yourself and grant access:

``` sql
CREATE DATABASE aiterm_db;
GRANT ALL PRIVILEGES ON aiterm_db.* TO 'aiterm'@'%' IDENTIFIED BY '...';
```

## Connection behavior

Operations are mutex-protected. If the connection drops, run:

``` text
/reset db
```

and check the debug output.

------------------------------------------------------------------------

# Terminal and AI Workflow

``` text
Shell command
     |
     v
VTE terminal (one per tab)
     |
     +---- normal terminal use
     |
     +---- Tee capture, if enabled
                |
                v
        Noise filtering
                |
                v
        Context / session logic
                |
                v
          AutoChunk budget
                |
                v
           AI provider
                |
                v
             AI pane
```

You can type to the AI pane input while independently using the terminal.

## Tee mode

``` text
/tee on
/tee off
/tee status
```

or use the Toggles menu. `Tools → Flush Tee Buffer` forces a flush.

## Auto Reply

Auto Reply enables real-time analysis of captured terminal output:

``` text
/autoreply on
/autoreply off
/autoreply status
```

## Tee and Auto Reply together

Tee and Auto Reply are separate functions:

-   **Tee ON, Auto Reply OFF:** terminal data is captured and saved to
    the database only.
-   **Tee ON, Auto Reply ON:** captured data is saved *and* sent to the
    AI for analysis.

In the GUI, turning Tee off also turns Auto Reply off, and turning Auto
Reply on also turns Tee on.

------------------------------------------------------------------------

# Tee Capture and Tabs

Capture is **per tab** as of 0.9.12-gamma.

## How it works

-   Every terminal tab keeps its own capture state: last cursor row/column,
    last processed row, and a silence counter.
-   Every tab has its own timer (250 ms). After about 2 seconds with no
    cursor movement in that tab (8 ticks), its new output is appended to
    the shared accumulator and flushed.
-   A tab's timer stops automatically when the tab is closed.
-   Each capture is stamped with its source tab, e.g.:

    ``` text
    [tab pts/3]
    <captured text>
    ```

    The `pts/N` name matches the tab label.
-   The accumulator is capped at 64 KB (oldest data is dropped).
-   Flushed captures are saved to `aiterm_history` as `terminal` rows
    (tee flag set). With Auto Reply on, they are also sent to the AI.

## When you ask the AI a question

1.  Output not yet harvested from the **focused tab** is captured first.
2.  If the accumulator has pending data, that is used as terminal context
    (source: pending-tee).
3.  Otherwise the newest saved TEE row **for the focused tab** is used
    (source: latest-db-tee). Rows are matched by their `[tab pts/N]`
    stamp, so another tab's newest row is never substituted.

If the focused tab has nothing saved, no TEE row is attached.

## Things to know

-   `--debug` output goes to stderr. If you start aiterm from a terminal
    that is itself a tab inside another aiterm instance, that tab will
    contain aiterm's own debug log and capturing it will send that log to
    the AI.
-   TEE rows saved before the `[tab ...]` stamp existed carry no tab tag
    and will not be found by the per-tab lookup. Use fresh output when
    testing.
-   Background-tab captures are saved under whichever session UUID is
    current when they flush (see
    [Known Limitations](#known-limitations-and-source-tree-caveats)).

------------------------------------------------------------------------

# Menus

## File
System Status, Clear AI History, Print…, Export Session…, Exit

## Edit
Copy Terminal, Paste Terminal

## Managers
Session Manager, History Manager, Noise Filter Manager, Policy Manager,
SNMP Manager, AI Provider Manager, Host Analysis Manager, Host Trends Manager, Infrastructure Health Dashboard

## Tools
Flush Tee Buffer, Open api keys window, Preferences

## AI Controls
-   **System & Help:** Standard Help, Extended Help, Operational Status,
    Feature Changelog, Hardware Analysis, Database History Logs,
    Application Version, Clear AI Response Pane, Force Reset AI Async
    States
-   **Configuration:** Show Active Provider Info, Query Available Remote
    Models, Reload from Conf File, Save to Conf File, Configure Requests
    Per Minute (RPM), Force Re-establish Database Sockets
-   **Toggles:** see [System Toggles](#system-toggles)
-   **Sessions:** session commands (new, list, show, load, description,
    default, no default, delete, read/write global)
-   **Noise Filters:** List, Add, Delete
-   **AI Retry Options:** Enable Auto-Retry, Set Max Retry Attempts…, Set
    Retry Delay (Sec)…

## Help
Help Content, About

Every menu action that runs a local command goes through the same command
registry as the AI input line.

------------------------------------------------------------------------

# System Toggles

`AI Controls → Toggles` contains:

| Toggle                                       | Purpose                                              |
|----------------------------------------------|------------------------------------------------------|
| Real-Time Prompt Analysis                    | Auto Reply: analyze captured terminal output         |
| AI Payload Auto-Execution                    | Allow AI command payloads into the execution queue   |
| Immediate Terminal Capturing (Tee)           | Capture terminal output                              |
| Debug mode                                   | Verbose diagnostics on stderr                        |
| XML Payload Tagging                          | Wrap payload sections in XML-style tags              |
| Mitigation Noise Filters                     | Apply configured noise-filter patterns               |
| Semantic Local Caching                       | Smart Cache                                          |
| Active Rate Limiting Protection              | Requests-per-minute limiter                          |
| Read from global database                    | Allow reading the global history/context             |
| Write to global database                     | Write context to the global stream                   |
| Send SNMP Payload to AI                      | Allow SNMP telemetry to reach the AI                 |
| SNMP Ticker                                  | Scrolling SNMP display                               |
| AI retry                                     | Automatic retry on failure                           |
| Session config                               | Load saved settings per session                      |
| Toggle Host Analysis                         | Suspend/resume host collection, analysis and reporting |

`/auto all on|off|status` toggles Tee, Auto Reply, and Auto Execute
together. It exists as a command; the Toggles menu has no separate
"Auto All" item.

------------------------------------------------------------------------

# Idle Suspension

Implemented in `idle.c` / `idle.h`. It stops unattended runtime features
from running indefinitely.

After the configured period without user activity, aiterm:

1.  Saves the state of the managed toggles.
2.  Turns them off and updates the GUI check items.
3.  Stops the SNMP ticker timer if it was active.
4.  Keeps the application running.
5.  Does not persist the temporary idle-off state as your configuration
    (the state is restored before the final database sync at exit).

When activity resumes, the prior toggle states are restored and the
ticker timer is recreated if it had been on. Host Analysis also saves and
restores its previous enabled state. Its collector, analyzer, scheduled
SSH work and automatic reporting are suspended while idle; standalone
SNMP polling remains independent. In-flight work may finish.

## Configure the timeout

``` ini
idle_timeout_minutes=10
```

The loader accepts 0 through 1440. In the current code a value of **0 is
replaced by the default of 10 minutes**, so 0 does *not* disable idle
suspension. Use a positive value.

## What counts as activity

Keyboard input, mouse button presses (including double/triple click),
pointer motion, scrolling, touch events, and focus changes. Background
work (SNMP polling, AI responses, timers) does not reset the clock.

------------------------------------------------------------------------

# Automatic Execution and Policies

Implemented in `autoexec.c`, `policy_dao.c`, and `policy_manager_gui.c`.

## Flow

1.  AI-generated command lines are placed in a FIFO queue.
2.  For each line the binary name is extracted and validated as an
    executable.
3.  The policy for that binary is looked up in `command_policy`; if there
    is none, the wildcard policy `*` is tried; if there is still none, the
    result is **APPROVE**.
4.  Action by policy type:
    -   **ALLOW:** the command runs immediately and an
        `[Auto-Execute ALLOW]` banner is shown.
    -   **BLOCK** (or `DENY`): the command is refused.
    -   **APPROVE:** the queue pauses and a confirmation dialog appears.
5.  The dialog offers **ALLOW (Execute Command)** or **BLOCK (Deny
    Execution)** and a checkbox *Remember policy choice for this binary*,
    which writes the choice as a policy.
6.  The next queued command is dispatched when the previous one finishes
    (queue is advanced on VTE child exit).

Up to 16 confirmation dialogs (`MAX_DLG`) can be open; further commands are
dropped.

## Enable

``` text
/autoexe on
```

or the Toggles menu. Show the pending queue:

``` text
/show queue
```

## Policy Manager and commands

Open `Managers → Policy Manager` or `/open policy manager`.

``` text
policy list
policy find <command>
policy add <command|*> <ALLOW|BLOCK|APPROVE> <LOW|MEDIUM|HIGH|CRITICAL>
policy delete <command>
```

The verb is case-insensitive. Policies live in the `command_policy`
table (columns `command_name`, `policy_type`, `risk_level`).

> Auto Execute lets AI-generated text reach a real shell. Treat it as a
> privileged feature. See [Security Notes](#security-notes).

------------------------------------------------------------------------

# Noise Filtering

Noise filtering keeps repetitive terminal chatter out of the Tee data and
AI context.

-   Patterns are stored in the `noise_filters` table and cached in memory.
-   A line is dropped when it **contains** a stored pattern as a literal
    substring. Patterns are *not* treated as regular expressions, even
    though one menu label says "Regex".
-   Typical targets: repeated prompts, shell redraw noise, status lines,
    known log chatter.

## GUI

`Managers → Noise Filter Manager`, or `/open noise manager`. The manager
lists, adds, and deletes patterns.

## Commands

``` text
/noise filter on|off|status
/noise add <pattern>
/noise list
/noise reload
/noise delete <pattern>     (placeholder - not implemented yet)
```

`/noise delete` currently prints a "to be announced" message. Delete
patterns from the Noise Filter Manager instead.

------------------------------------------------------------------------

# Smart Cache

Implemented in `gemini_cache.c`. It provides cache-aware handling of AI
context for Gemini and can be invalidated or rebuilt on demand.

``` text
/smart cache on|off|status
/invalidate cache
```

The cache is initialized at startup.

------------------------------------------------------------------------

# Rate Limiting

Implemented in `ratelimit.c`. The default is 20 requests per minute.

``` ini
rpm=20
```

``` text
/ratelimit on|off|status
/rpm 10
```

Useful with providers or tiers that enforce request limits.

------------------------------------------------------------------------

# AI Retry

Implemented in `ai_retry.c`.

``` ini
ai_retry_enabled=0
ai_retry_max_retries=3
ai_retry_delay_sec=5
```

``` text
/autoretry on|off|status
/retry times <number>
/retry delay <seconds>
```

The GUI offers `AI Controls → AI Retry Options` with an enable item and
dialogs for max attempts (1-10) and delay (1-60 seconds).

------------------------------------------------------------------------

# SNMP Monitoring

Implemented in `snmp_manager.c` and `snmp_manager_gui.c` using Net-SNMP.

## SNMP Target Manager

`Managers → SNMP Manager`, or `/open snmp manager`. Supports add, edit,
delete, toggle active state, refresh, multi-row selection, column sorting,
and poll-delay adjustment. Each target has an ID, label, IP address,
community, OID string, last value, and active state.

Edit requires exactly one selected row. Delete accepts one or more rows
and prompts for confirmation before removing them; Cancel is the default.
Toggle Active supports multiple selected rows.

## Poll interval

The GUI slider covers roughly 10 to 3600 seconds.

``` ini
snmp_poll_interval=60
```

## Commands

``` text
/snmp cmd list
/snmp cmd add <label> <ip> <community> <oid>
/snmp cmd edit <id> <label> <ip> <community> <oid>
/snmp cmd delete <id>

/snmp poller start
/snmp poller restart

/snmp enable on|off|status      (master forwarding switch)
/snmp ai on|off|status
/snmp ai auto on|off
/snmp ai interval <seconds>
/snmp ai send|cancel|settings
/snmp hold status
/snmp hold threshold <0-100>
/snmp hold duration <10-86400>
/snmp hold resume <HOST|*>
/snmp force                     (queue latest completed snapshot; no extra poll)
/snmp dump                      (local completed snapshot; no AI request)
/snmp ticker on|off|status
```

`/snmp poller stop` has been removed from the source (the old stop path
was disabled as unreliable). `restart` only starts the poller if it is not
already running.

SNMP polling and direct AI forwarding are independent. Direct forwarding
requires the master enabled and an available completed snapshot. The
poller and ticker do not require AI forwarding. See Alpha-4a above.

------------------------------------------------------------------------

# Host Analysis and Historical Trends

Open **Managers → Host Analysis Manager** to inspect host snapshots,
filter by hostname or collector source, test SSH connectivity, manage
opt-in remote collection, and access report controls.

## Collection and local analysis

- Local Linux collection and import of existing SNMP samples: every 300
  seconds by default. SNMP OID samples are not equivalent to host counts.
- Local analyzer: every 600 seconds by default. Detects changes such as
  resource pressure, reboot, kernel changes, failed services, SSH
  collection failures/recoveries and SNMP interface changes.
- Remote Linux collection: explicitly opt in to scheduled hosts. OpenSSH
  uses the local user's key/config authentication; interactive prompts are
  disabled and remote host keys must already be trusted.
- Historical storage: successful observations retained for 30 days and
  failures for 90 days, with bounded cleanup batches. Latest successful
  observations are retained separately; failed attempts do not replace them.

Local commands in the AI input pane (no AI provider call):

```text
/hosts status
/hosts on
/hosts off
/hosts toggle
/hosts refresh
/hosts dump
/hosts dump source:ssh xen*
/hosts dump source:snmp
/hosts ssh test xen.example.net
/hosts ssh collect xen.example.net
/hosts ssh schedule add xen.example.net
/hosts ssh schedule list
/hosts ssh schedule remove xen.example.net
/hosts db status
/hosts db cleanup
/hosts history xen.example.net 24
/hosts analyzer status
/hosts analyzer run
/hosts analyzer start
/hosts analyzer stop
/hosts events xen*
/hosts events pending
/hosts events ack 42
/hosts events clear
/hosts correlate
/hosts correlate xen*
```

Use hostnames configured in your own environment. Dump source filters are
`local`, `snmp`, `ssh`, `systemd` and `database`. Clearing analyzer events
clears the local event buffer and checkpoints the cleared delivery cursor, including removal of buffered correlation candidates, not the database history.
The correlate command reads the existing event buffer without changing it; see
[alpha-3a](#whats-new-in-0915-alpha-3a) for the grouping rules.

## Historical resource trends

```text
/hosts trends
/hosts trends xen*
/hosts trends xen* 1h
/hosts trends xen* 6h
/hosts trends xen* 24h
/hosts trends xen* 7d
/hosts trends * 30d
```

The default is 24 hours. Results are delivered asynchronously to the AI
pane, with no AI API request. Local and SSH series remain separate.

| Metric | Pressure threshold | Statistics |
|---|---:|---|
| Load average | 2.0 | Min, max, mean, latest, pressure runs |
| Memory utilization | 90% | Min, max, mean, latest, pressure runs |
| Root disk utilization | 90% | Statistics, growth and capacity projections |
| Swap utilization | 50% | Min, max, mean, latest, pressure runs |

Results also include valid sample counts, time span, latest sample age and
maximum gap. Averages are sample-weighted; gaps over 15 minutes break a
pressure run. Thresholds are fixed for this release and load is not
CPU-normalized. Zero swap capacity is omitted. Disk projections require
at least three samples spanning 24 hours and a positive slope above 0.01
percentage points per day. Projections are estimates, not guarantees.
Host glob filtering precedes the 200,000-row historical query cap.

## Historical SNMP counter trends

```text
/hosts trends snmp
/hosts trends snmp ciscorouter* 1h
/hosts trends snmp procurve* 7d
/hosts trends snmp * 30d
```

Default window: 24 hours. Counter types come from wire metadata or explicitly
typed historical strings; ordinary numbers, gauges and timeticks are not
counters. Rates use stored sample timestamps, not configured poll intervals.
Counter32 can wrap multiple times between archived samples, even without a
visible decrease. Near-boundary decreases are only plausible single wraps;
other decreases are excluded as reset/discontinuity candidates. Reset and
wrap confirmation needs independent device evidence and is not implemented.
Failed polls are not archived by the historical snapshot collector; short
missing-poll intervals can therefore be bridged.
Units are raw counter increments/s (octets/s for octet counters). Newest
200,000 matching history rows and up to 256 counter series are shown. Reports
are local calculations delivered through the existing asynchronous Host DB
worker; no AI request is made.

## Read-only AI host reporting

The reporting engine can send periodic summaries and significant-event
reports to the selected provider. It uses a dedicated read-only response
path that does not invoke Auto Execute, even if Auto Execute is enabled
for interactive requests. Manual reports are also available.

```text
/hosts report status
/hosts report now
/hosts analyze xen*
/hosts report on
/hosts report off
/hosts report periodic on
/hosts report events off
/hosts report interval 30
/save config
```

`/hosts report off` disables both automatic modes, not manual analysis
or local data collection. `/hosts off` suspends the Host Analysis subsystem.
The Host Analysis Manager offers Report Settings, Report Status,
Analyze Selected and Analyze All. Report intervals are 1–1440 minutes.

Alpha-1e automatically includes historical evidence using the existing trend
engine. Resource summaries use a seven-day window to permit disk-growth
estimates, and SNMP counter summaries use a 24-hour window. Manual reports
honor the requested host pattern; event reports use the affected host names
from the event batch. Resource and SNMP queries retain the existing case-sensitive
SQL pattern matching, row caps and counter-series cap.

`/hosts report status` includes `Historical preparation` (none, querying or
ready) and `History preparation timeouts`. The history preparation deadline
is 45 seconds, checked on the existing five-second scheduler. Missing history
is identified in the report; a late query result is ignored rather than sent
in another AI request. A prepared report waits for the provider to become
available, but is discarded and reconsidered if it reaches 120 seconds of age.
The master toggle, idle suspension and mode-specific automatic-report toggles
can cancel preparation. Historical reads already queued are not interrupted.

Report context reserves 50% of its byte budget for current state/events, 30%
for resource history and 20% for SNMP history. The existing historical output
is sorted by host/metric; a shortened inventory report is not comprehensive
or severity-ranked. Use a host-specific report when more detail is needed.
Historical summary data is sent to the selected AI provider only when a report
is submitted. Local statistical calculations do not themselves consume AI tokens.

Default configuration:

```ini
host_analysis_enabled=1
host_report_periodic=1
host_report_events=1
host_report_interval_minutes=60
```

**Privacy and costs:** automatic and manual AI reports can send hostnames,
current and historical telemetry and service information to the configured AI provider and consume
API tokens. Disable automatic reporting if you want local-only monitoring;
raw SNMP-to-AI forwarding and Tee/Auto Reply are separate controls. Local
historical queries and the analyzer do not require AI requests.

## Host subsystem architecture

```text
Local Linux / systemd / SNMP / opt-in SSH
                  |
             Host Analysis
                  |
          Dedicated Host DB worker
                  |
          MariaDB historical data
                  |
              Host Trends ---> /hosts trends

Host Analysis ---> Local analyzer ---> Events
       |                                 |
       +------> Host Report <------------+
                     |
             Read-only AI response
```

`appcontext.h` defines host subsystem types and shared ownership:

| Context | Responsibility |
|---|---|
| `app->host_analysis` | Host inventory, SNMP observations, collector lifecycle |
| `app->host_analysis.analyzer` | Baselines, events, analyzer thread and interval |
| `app->host_analysis.ssh_schedule` | Opt-in host schedule and timer |
| `app->hostdb` | Database worker, queue and connection |
| `app->host_report` | Reporting settings, scheduler and counters |
| `app->manager.host_analysis` | Host Analysis Manager window state |
| `app->manager.host_trends` | Host Trends Manager window state |
| `app->manager.host_health` | Infrastructure Health Dashboard window state |

Historical trend points and series are structured timestamped numerical
data, independent of GTK rendering. Future Cairo charts and historical
AI reporting will reuse this foundation. Jobs and snapshots retain their
independent allocation and existing ownership rules.

------------------------------------------------------------------------

# Sessions and Persistent Context

Implemented in `session_manager.c` and `session_manager_gui.c`. Each
session has a UUID.

``` text
/session new
/session list
/session show
/session load <UUID>
/session default <UUID>
/session no default
/session description <text>
/session delete <UUID>
/session sync
/session config on|off|status
/session read from global on|off|status
/session write to global on|off|status
```

## Session Manager GUI

`Managers → Session Manager`: create, load, set default, delete,
rename/describe, refresh.

## Session-stored settings

Saved to the `sessions` row: debug, Tee, Auto Reply, Auto Execute, rate
limiting, Smart Cache, noise filtering, XML payload tagging, global
read/write, and session-config loading. `/session sync` writes the current
values; they are also synced on exit.

## Global vs strict session context

When global reading is off, only the current session's context is used.
When global writing is off, the session's context is not written to the
global (all-zero UUID) stream.

------------------------------------------------------------------------

# History Manager

`Managers → History Manager`. Displays stored history, can filter to the
current session, and can delete or clear rows. Table: `aiterm_history`.

You can also print recent history with `/history` or
`AI Controls → System & Help → Database History Logs`.

------------------------------------------------------------------------

# Exporting Sessions

`File → Export Session…` offers a content choice (AI pane, terminal, or
both) and four formats:

``` text
Plain Text (.txt)   HTML (.html)   JSON (.json)   XML (.xml)
```

The export reads the active tab's VTE scrollback and the AI text buffer.

------------------------------------------------------------------------

# Printing

`File → Print…` prepares the current session content for GTK printing
(`print.c`).

------------------------------------------------------------------------

# Multi-Tab Terminal

A `GtkNotebook` holds up to **32** terminal tabs (`MAX_TABS`).

-   New tabs are labelled `pts/1`, `pts/2`, ... in creation order.
-   Each tab has a **×** close button.
-   **Double-clicking** the tab bar opens a new tab.
-   **Right-click** in a terminal shows **New Tab / Copy / Paste**.
-   Ctrl+Tab moves focus: AI input → active terminal → AI view.
-   Fonts and transparency are applied to the newly selected tab.
-   If you close the last tab, a fresh one is created.
-   Each tab runs its own `/bin/bash`, and Tee captures each tab
    separately (see [Tee Capture and Tabs](#tee-capture-and-tabs)).

## Not wired up yet

-   The per-tab flag array (`TabSettings`) exists, but the handler that
    would copy a tab's toggles into the active settings when you switch
    tabs is **disabled** in `gui.c`. Toggles such as Tee, Auto Reply, and
    Auto Execute are effectively global across tabs.
-   *Rename Tab* and *Close Tab* context-menu items are defined, but their
    popup hook is not connected, and tab rename is still a TODO.
-   Per-tab session UUIDs are not assigned.

------------------------------------------------------------------------

# Other GUI Features

-   **Command recall:** Up/Down arrows in the AI input recall earlier
    local commands.
-   **File analysis:** the Upload button, File → Analyze File… or `/upload file` opens a file chooser and sends
    the file's text to the selected AI in a background worker. File analysis
    accepts nonempty UTF-8 text up to 1 MiB, subject to the smaller provider
    pass limit. Use `/upload status` or `/upload cancel`. Responses are read-only
    and are not automatically inserted into conversation history.
-   **Copy button:** copies the full AI string contents.
-   **Preferences** (`Tools → Preferences`): terminal and AI pane
    transparency and fonts.

``` ini
term_transparency=0.800000
ai_transparency=0.800000
terminal_font=Monospace 10
ai_font=Monospace 10
```

-   A dark GTK theme is forced for all windows.
-   Token usage/status area and Operational Status (`/status`).

------------------------------------------------------------------------

# XML Payload Tagging

Wraps payload sections in XML-style tags (for example `<tee>`,
`<history>`, SNMP, user text) so the AI can tell sources apart.

``` text
/xml tagging on|off|status
```

``` ini
xml_tagging=1
```

This is independent of XML *export*.

------------------------------------------------------------------------

# Debugging

``` bash
./aiterm --debug
./aiterm --debug 2>aiterm-debug.log
```

or at run time:

``` text
/debug on|off|status
```

Color control:

``` bash
./aiterm --color
./aiterm --bw
```

``` text
/color on|off|status
```

Color is used only when stderr is a TTY. Debug output goes to stderr.

------------------------------------------------------------------------

# Command Reference

Commands are typed in the AI input line. The leading `/` is optional.
Matching is case-insensitive and by prefix against the command registry
(first match wins), so keep the exact command words.

## Core

``` text
/help
/legacy help
/extended help
/features
/version
/status
/hw
/history
/clear
/directives
/command line help
/exit
```

## Toggles

``` text
/tee on|off|status
/autoreply on|off|status
/autoexe on|off|status
/auto all on|off|status
/autoretry on|off|status
/debug on|off|status
/color on|off|status
/smart cache on|off|status
/ratelimit on|off|status
/rpm <number>
/xml tagging on|off|status
```

## Provider and configuration

``` text
/provider
/list models
/load config
/save config
/open provider manager
/close provider manager
/open provider api keys
```

## Cache, state, database

``` text
/invalidate cache
/reset state
/reset db
```

## Sessions

``` text
/session new | list | show | sync
/session load <UUID>
/session description <text>
/session default <UUID>
/session no default
/session delete <UUID>
/session config on|off|status
/session read from global on|off|status
/session write to global on|off|status
```

## Managers

``` text
/open session manager    /close session manager
/open history manager    /close history manager
/open noise manager      /close noise manager
/open policy manager     /close policy manager
/open snmp manager       /close snmp manager
/open provider manager   /close provider manager
```

## Noise

``` text
/noise filter on|off|status
/noise add <pattern>
/noise list
/noise reload
/noise delete <pattern>      (not implemented)
```

## Policy

``` text
policy list
policy find <command>
policy add <command|*> <ALLOW|BLOCK|APPROVE> <LOW|MEDIUM|HIGH|CRITICAL>
policy delete <command>
```

## SNMP

``` text
/snmp cmd list|add|edit|delete ...
/snmp enable on|off|status
/snmp ai on|off|status
/snmp ai auto on|off
/snmp ai interval <seconds>
/snmp ai send|cancel|settings
/snmp hold status
/snmp hold threshold <0-100>
/snmp hold duration <10-86400>
/snmp hold resume <HOST|*>
/snmp force
/snmp dump
/snmp poller start|restart
/snmp ticker on|off|status
```

## Host Analysis

See [Host Analysis and Historical Trends](#host-analysis-and-historical-trends)
for collection, inventory, SSH scheduling, historical queries, analyzer
and read-only reporting commands. Use `/help` for the runtime registry.

## AI retry

``` text
/retry times <number>
/retry delay <seconds>
```

## Execution queue

``` text
/show queue
```

------------------------------------------------------------------------

# Command-Line Options

| Option                | Purpose                                                    |
|-----------------------|------------------------------------------------------------|
| `--help`              | Show command-line help                                     |
| `--version`           | Print version, build ID, build time                        |
| `--debug`             | Verbose logging to stderr                                  |
| `--color`             | Colorize debug output (if stderr is a TTY)                 |
| `--bw`                | Force black-and-white debug output                         |
| `--features`          | Show feature/changelog text                                |
| `--highlights`        | Show application highlights                                |
| `--directives`        | Show the AI directives                                     |
| `--provider`          | Print the active provider, model, protocol, URL, endpoint  |
| `--list-models`       | List available Gemini models (needs master key)            |
| `--master=<key>`      | Supply the config-encryption master key                    |
| `--crypt-pw=<text>`   | Encrypt a plaintext secret and print it                    |
| `--decrypt-pw`        | Print all decrypted provider keys and the DB password      |

Examples:

``` bash
./aiterm --version
./aiterm --provider
./aiterm --master='secret' --debug
./aiterm --master='secret' --crypt-pw='database-password'
```

Options are processed in order and several (`--version`, `--help`,
`--provider`, `--features`, `--crypt-pw`, `--decrypt-pw`) exit
immediately after printing.

------------------------------------------------------------------------

# Environment Variables

| Variable                        | Purpose                                                       |
|---------------------------------|---------------------------------------------------------------|
| `AITERM_MASTER_KEY`             | Master key (fallback when `--master` is not given)            |
| `AITERM_CONFIG`                 | Path of the config file (checked first)                       |
| `AITERM_SQL_DIR`                | Directory of schema `*.sql` scripts                           |
| `AITERM_DEBUG`                  | `1`/`0` - enable debug mode                                   |
| `AITERM_COLOR`                  | `1`/`0` - colorized debug output                              |
| `AITERM_PROVIDER`               | Override the provider name                                    |
| `AITERM_MODEL`                  | Override the model                                            |
| `AITERM_PROVIDER_BASE_URL`      | Provider transport override                                   |
| `AITERM_PROVIDER_ENDPOINT`      | Provider transport override                                   |
| `AITERM_PROVIDER_AUTH_HEADER`   | Provider transport override                                   |
| `AITERM_PROVIDER_AUTH_SCHEME`   | Provider transport override                                   |
| `AITERM_PROVIDER_QUERY_KEY`     | Provider transport override                                   |
| `<NAME>_KEY` / `<NAME>_API_KEY` | API key fallback when the config has no key for that provider (e.g. `GEMINI_KEY` or `GEMINI_API_KEY`) |

Saved Provider Manager values override the built-in defaults.

------------------------------------------------------------------------

# Configuration Reference

Keys written by `save_config()`:

## General

``` ini
color=0
provider=gemini
model=gemini-flash-latest
```

## Provider transport

``` ini
provider_base_url=
provider_endpoint=
provider_auth_header=
provider_auth_scheme=
provider_query_key=
provider_api_key_in_query=0
```

## Encrypted credentials

``` ini
OPENAI_KEY=<AES-256-CBC hex>
GEMINI_KEY=<AES-256-CBC hex>
GROQ_KEY=<AES-256-CBC hex>
OPENROUTER_KEY=<AES-256-CBC hex>
MISTRAL_KEY=<AES-256-CBC hex>
CLAUDE_KEY=<AES-256-CBC hex>
OLLAMA_KEY=<AES-256-CBC hex>
CUSTOM_KEY=<AES-256-CBC hex>
db_pass=<AES-256-CBC hex>
```

A legacy `api_key=` line is read but never written.

## Database

``` ini
db_host=localhost
db_user=root
db_name=aiterm_db
```

## GUI

``` ini
term_transparency=0.800000
ai_transparency=0.800000
terminal_font=Monospace 10
ai_font=Monospace 10
```

## Runtime toggles

``` ini
tee_enabled=0
autoreply_enabled=0
auto_execute_enabled=0
ratelimit_enabled=0
smart_cache_enabled=0
write_to_global=0
read_from_global=1
noise_filter_enabled=0
debug_mode=0
send_snmp_payload=0
snmp_ai_auto=1
snmp_ai_interval_sec=300
snmp_ticker_enabled=1
xml_tagging=0
load_from_session=0
```

## Rate limit, SNMP, retry, idle

``` ini
rpm=20
snmp_timeout_threshold=3
snmp_timeout_hold_sec=900
snmp_poll_interval=60
ai_retry_enabled=0
ai_retry_max_retries=3
ai_retry_delay_sec=5
idle_timeout_minutes=10
```

------------------------------------------------------------------------

## Host Analysis and reports

```ini
host_analysis_enabled=1
host_report_periodic=1
host_report_events=1
host_report_interval_minutes=60
```

------------------------------------------------------------------------

# Troubleshooting

## `pkg-config` cannot find GTK / VTE

``` bash
sudo apt install libgtk-3-dev libvte-2.91-dev
pkg-config --modversion gtk+-3.0
pkg-config --modversion vte-2.91
```

## `uuidgen: command not found`

``` bash
sudo apt install uuid-runtime
```

## Net-SNMP headers missing

``` bash
sudo apt install libsnmp-dev
```

## Build error: implicit declaration of a function

Usually a stale or mismatched header. Run `make clean && make`. If a
`make` warning mentions file timestamps in the future, fix the clock or
`touch *.c *.h` first.

## aiterm exits immediately at startup

The startup network check requires a non-loopback IPv4 interface. With
only `lo` configured, aiterm exits. Bring up a network interface (a
virtual one is fine).

## API key errors

``` bash
./aiterm --master='YOUR_MASTER_KEY' --decrypt-pw
./aiterm --master='YOUR_MASTER_KEY' --provider
```

Check that: the master key is correct, the key for the *selected*
provider (e.g. `GEMINI_KEY`) exists, the model name is valid, and the
endpoint is reachable. Use the Provider Manager's test button.

## Database errors

``` bash
./aiterm --debug 2>aiterm-debug.log
```

Look for `[DB]` lines. Confirm the host, user, encrypted password and
database name, that the schema scripts exist in the SQL directory
(`AITERM_SQL_DIR` or `/usr/share/aiterm/db`), and try `/reset db`.

## Tee does not capture a tab

-   Confirm `/tee status` is ON.
-   Output is flushed after about 2 seconds of silence in that tab.
-   Use `Tools → Flush Tee Buffer` to force it.
-   Remember a manual question uses the **focused** tab's data.

## AI describes aiterm's own debug logs

Debug output (stderr) is appearing in a terminal tab that Tee is
capturing. Redirect it (`2>file`) or ask from a different tab.

## SNMP does not produce AI traffic

Check that the poller is running, targets are administratively enabled and
not temporarily held, and the forwarding master is on. Automatic mode
requires a new completed snapshot and an elapsed minimum interval; manual
mode requires `/snmp ai send`.

``` text
/snmp cmd list
/snmp hold status
/snmp ai status
/snmp ticker status
/snmp poller start
```

## Idle mode too aggressive / does not wake

Raise `idle_timeout_minutes` (a positive number; 0 means the 10-minute
default). With `--debug`, look for `aiterm IDLE` messages.

------------------------------------------------------------------------

# Development Notes

-   Written in C with GTK 3, GLib, POSIX threads, libcurl, and json-c.
-   UI updates are scheduled back onto the GTK main thread; AI and SQL
    work runs on worker threads.
-   A mutex-protected main MariaDB connection and a separate Host DB worker.
-   Centralized `AppContext` types in `appcontext.h`; host modules expose
    their APIs through separate headers and retain their own implementation.
-   Provider selection is centralized so Tee, SNMP, and the AI worker do
    not each need provider-specific dispatch.
-   The idle subsystem changes runtime booleans directly (not through the
    menu-command pipeline) so that suspension is never persisted as a
    user choice.
-   Tee capture state lives on each VTE widget (`g_object_set_data`), and
    each tab's watcher timer holds a `GWeakRef` to its terminal so closing
    a tab ends the timer safely.
-   `mkpkg.sh` creates a source `.tar.gz` named from the parent directory
    layout (`<project>-<version>.tar.gz`).
-   `show-source.sh`, `aiterm-test.py`, and `aiterm-test2.py` are
    development helpers.

------------------------------------------------------------------------

# Project File Map

| File                                         | Purpose                                         |
|----------------------------------------------|-------------------------------------------------|
| `main.c` / `main.h`                          | Startup, shutdown, version string               |
| `gui.c` / `gui.h`                            | Main GTK window and tabs                        |
| `appcontext.h`                              | Shared types and application/subsystem contexts |
| `terminal.c` / `terminal.h`                  | VTE setup, per-tab Tee capture and timers       |
| `menu.c` / `menu.h`                          | Menu bar, preferences, file dialogs             |
| `toggles.c` / `toggles.h`                    | Toggle routing                                  |
| `commands.c` / `commands.h`                  | Command registry, CLI option parsing            |
| `update.c` / `update.h`                      | AI request path, local commands, policy cmds    |
| `ai_provider.c` / `.h`                       | Provider abstraction                            |
| `provider_manager_gui.c` / `.h`              | Provider Manager window                         |
| `provider_keys.c` / `.h`                     | API keys reference window                       |
| `gemini.c` / `.h`                            | Gemini `generateContent` client                 |
| `openai.c` / `.h`                            | OpenAI-compatible client                        |
| `auto_chunk.c` / `.h`, `chunk_budget.c` / `.h` | Context budgeting and bounded chunk planning    |
| `file_upload.c` / `.h`                       | Dedicated background file analysis worker       |
| `gemini_cache.c` / `.h`                      | Smart Cache                                     |
| `ai_retry.c` / `.h`                          | AI retry engine                                 |
| `ratelimit.c` / `.h`                         | Request limiter                                 |
| `tee_handler.c` / `.h`                       | Tee accumulator, flush, AI dispatch             |
| `noisefilter.c` / `.h`                       | Noise filtering engine                          |
| `noise_filter_manager_gui.c` / `.h`          | Noise Filter Manager                            |
| `autoexec.c` / `.h`                          | Execution queue and confirmation dialogs        |
| `policy_dao.c` / `.h`                        | Policy database access                          |
| `policy_manager_gui.c` / `.h`                | Policy Manager                                  |
| `snmp_manager.c` / `.h`                      | SNMP engine                                     |
| `snmp_manager_gui.c` / `.h`                  | SNMP Target Manager                             |
| `snmp_forward.c` / `.h`                      | Independent snapshot forwarding and controls    |
| `snmp_forward_logic.c` / `.h`                | Portable forwarding admission rules              |
| `host_analysis.c` / `.h`                    | Host inventory, local collection and SNMP import |
| `host_analysis_gui.c` / `.h`                | Host Analysis Manager                           |
| `host_ssh.c` / `.h`                         | Asynchronous OpenSSH transport                  |
| `host_linux_remote.c` / `.h`                | Remote Linux collection and scheduling          |
| `host_db.c` / `.h`                          | Host persistence, retention and historical queries |
| `host_analyzer.c` / `.h`                    | Local change detection, event buffer and correlation context |
| `host_correlation_logic.c` / `.h`           | Portable, bounded cross-host correlation rules |
| `host_trends.c` / `.h`                      | Historical numerical series and resource statistics |
| `host_chart.c` / `.h` | Native Cairo plot renderer and interval lookup |
| `host_trends_gui.c` / `.h` | GTK3 Host Trends Manager |
| `host_health.c` / `.h`, `host_health_logic.c` / `.h`, `host_health_gui.c` | Read-only health snapshots, classification and GTK dashboard |
| `host_report.c` / `.h`                      | Asynchronous historical evidence and read-only AI reporting |
| `host_report_store.c` / `.h`                | Private atomic checkpoint and restart validation |
| `session_manager.c` / `.h`                   | Session persistence                             |
| `session_manager_gui.c` / `.h`               | Session Manager                                 |
| `history_manager_gui.c` / `.h`               | History Manager                                 |
| `idle.c` / `idle.h`                          | Idle watchdog                                   |
| `export.c` / `.h`                            | Session export                                  |
| `print.c` / `.h`                             | GTK printing                                    |
| `crypto.c` / `.h`                            | AES-256-CBC credential encryption               |
| `config.c` / `.h`                            | Config load/save                                |
| `status.c` / `.h`                            | Runtime status report                           |
| `xml_tagging.c` / `.h`                       | Payload tagging                                 |
| `help.c` / `.h`                              | Help, features, CLI help text                   |
| `utils.c` / `.h`                             | Utilities, DB init, provider config             |
| `resources.xml`, `aiterm-icon.png`           | GResource definition and icon                   |
| `build_id.h`, `resources.c`                  | Generated at build time                         |
| `Makefile`                                   | Build and install                               |
| `aiterm.conf.example`                        | Minimal config template                         |
| `mkpkg.sh`, `show-source.sh`                 | Packaging / source listing helpers              |
| `aiterm-test.py`, `aiterm-test2.py`          | Test/helper scripts                             |

------------------------------------------------------------------------

# Security Notes

## Protect your config file

Encryption is not a substitute for permissions.

``` bash
chmod 600 ~/.config/aiterm.conf     # or /etc/aiterm.conf
```

aiterm does not set the mode when it saves; set it yourself.

## Protect the master key

Avoid putting the key on the command line where shell history records it.
Instead:

``` bash
export AITERM_MASTER_KEY='secret'
./aiterm
unset AITERM_MASTER_KEY
```

Shell history behavior varies, so use what suits your environment.

## Auto Execute

Commands generated by an AI can enter a real shell. Use the Policy Manager
and the confirmation dialog, prefer `BLOCK`/`APPROVE` as the default
posture, and think twice about wildcard `*` ALLOW rules.

## Terminal capture

Tee sends terminal text (including anything you type or display, such as
secrets in command output) to the configured AI provider and stores it in
the database. Disable Tee before handling sensitive data, and use noise
filters where appropriate.

## SNMP community strings

They are credentials, stored in `snmp_targets`. Restrict database access.

## `--decrypt-pw`

Never run it in a shared terminal, recorded session, CI log, or screenshot
workflow.

------------------------------------------------------------------------

# Known Limitations and Source-Tree Caveats

This README documents the source as it exists rather than claiming
functionality that is not present.

## Core schema prerequisites

The bundled SQL scripts do not create `sessions`, `snmp_targets`, or
`noise_filters`; these must already exist. The dedicated Host DB worker
initializes its own tables. See [MariaDB Database](#mariadb-database).

## Host Analysis limitations

Historical trends currently cover local and SSH resource observations;
SNMP counter rate analysis, historical trend context in AI reports and
native charts are future milestones. Analyzer baselines and report cursors are now checkpointed locally (alpha-5a); older baselines expire and a failed checkpoint can lose recent progress. Pressure thresholds are fixed,
and disk projections depend on sample coverage and observed growth.

## Per-tab settings are not wired

Tee *capture* is per tab, but the toggle flags are global (the
tab-switch handler that would swap them is disabled), per-tab session
UUIDs are not assigned, and background-tab captures are saved under the
session that is current when they flush. Captures from several tabs share
one accumulator, distinguished only by the `[tab pts/N]` stamp.

## Tab rename and tab context-menu items

*Rename Tab* is a TODO and the *Rename/Close Tab* popup items are not
connected. Use the × button to close a tab.

## `/noise delete`

A placeholder. Use the Noise Filter Manager.

## Noise patterns are substrings

The menu text mentions "Regex", but matching is a plain substring test.

## SNMP poller cannot be stopped from a command

`/snmp poller stop` was removed; only `start`/`restart` (which starts the
poller if it is not already running) exist.

## Idle timeout zero

`idle_timeout_minutes=0` is accepted by the loader but replaced with the
10-minute default.

## Auto All

A command (`/auto all`) but not a separate GUI toggle.

## Network requirement at startup

aiterm exits at startup if no non-loopback IPv4 interface is found; there
is no command-line option to override this.

## Distribution-specific Makefiles

Only the single `Makefile` is present. The old `Makefile.debian` and
`Makefile.opensuse` are no longer part of the tree.

## Build verification

Build on the target Linux system; the GTK/VTE/MariaDB/Net-SNMP
development environment is external to the repository.

------------------------------------------------------------------------

# Recommended First-Run Procedure

### 1. Install development dependencies

(See [Build Dependencies](#build-dependencies).)

### 2. Build

``` bash
make clean
make -j"$(nproc)"
```

### 3. Prepare the database

Create the MariaDB database/user and make sure your schema `*.sql` scripts
are in `/usr/share/aiterm/db` (or point `AITERM_SQL_DIR` at them).

### 4. Create the configuration

``` bash
cp aiterm.conf.example ~/.config/aiterm.conf
chmod 600 ~/.config/aiterm.conf
```

### 5. Generate encrypted credentials

``` bash
./aiterm --master='YOUR_MASTER_KEY' --crypt-pw='YOUR_API_KEY'
./aiterm --master='YOUR_MASTER_KEY' --crypt-pw='YOUR_DB_PASSWORD'
```

### 6. Edit the config

``` ini
provider=gemini
model=gemini-flash-latest
GEMINI_KEY=<encrypted API key>

db_host=127.0.0.1
db_user=aiterm
db_pass=<encrypted DB password>
db_name=aiterm_db
```

### 7. Start aiterm

``` bash
./aiterm --master='YOUR_MASTER_KEY'
# or
export AITERM_MASTER_KEY='YOUR_MASTER_KEY'
./aiterm
```

### 8. Verify the provider

Open `Managers → AI Provider Manager` and use the test operation, or run
`./aiterm --provider`.

### 9. Verify the database

``` text
/session new
/session show
/session list
```

### 10. Verify the toggles

``` text
/tee status
/autoreply status
/autoexe status
/snmp enable status
/snmp ticker status
/autoretry status
/ratelimit status
```

### Epsilon: Test targeted cross-tab investigation

1. Open at least two terminal tabs with clearly different output, such as a remote SSH session and local system logs.
2. Ask the AI to investigate a question that requires details beyond the initial tab snapshots.
3. Confirm that it requests a targeted inspection using the correct stable tab UUID and that the returned evidence is labeled with the correct tab title and identity.
4. Confirm the AI correlates the additional evidence with the original tabs and does not fabricate unseen output.
5. Close a tab before a targeted inspection is fulfilled, where practical. The request should report that the tab is unavailable rather than inspecting a different tab.
6. Verify the AI stops requesting further targeted inspections after two rounds for one user request.
7. With Auto Execute enabled, verify that an inspection/navigation response does not execute any command block.

### 11. Test AI awareness across tabs

1. Open at least three terminal tabs and run different diagnostic commands in each.
2. Ask the AI to identify which tab contains a distinctive error or hostname.
3. Ask it to switch to the tab that contains the relevant evidence.
4. Confirm the selected tab is correct and no shell command was executed by the navigation action.
5. Close or reorder a tab while a request is in flight and confirm navigation still targets the matching stable tab ID or is safely rejected if that tab was closed.

The AI sees bounded recent snapshots from all tabs on ordinary manual AI requests. Background tab snapshots are read on the GTK thread; AI networking remains in the worker thread.

### 12. Test Tee across tabs

1.  `/tee on`
2.  Open a second tab and run a command; wait about 2 seconds or use
    `Tools → Flush Tee Buffer`.
3.  Switch back to the first tab, run another command, and ask the AI
    "what do you see". It should describe the focused tab's output.

------------------------------------------------------------------------

# License

See `LICENSE` for the license applicable to this project.

------------------------------------------------------------------------

## Project Status

This README documents the **0.9.15-alpha-6a** source tree, including host roles, service criticality, maintenance windows, cross-host correlation, comparative historical charts, background file analysis, Host DB recovery, historical SNMP counter analysis and read-only AI reporting. The source tree is the authoritative reference for behavior when this document and older historical notes disagree.

Project author: Peter Talbott. Source: <https://github.com/pet350/aiterm>


## Environment variable configuration overrides (0.9.13-beta and later)

Every ordinary `aiterm.conf` option can be overridden with an environment variable named `AITERM_` followed by the option name in uppercase. For example, `term_transparency` becomes `AITERM_TERM_TRANSPARENCY`, and `idle_timeout_minutes` becomes `AITERM_IDLE_TIMEOUT_MINUTES`. When an override is set, it takes precedence over the value in `aiterm.conf`; the override is runtime-only and is not written back to the file. Existing dedicated environment variables for provider settings and API credentials remain supported.

Examples:

```sh
AITERM_IDLE_ENABLED=1 AITERM_IDLE_TIMEOUT_MINUTES=15 aiterm
AITERM_TERM_TRANSPARENCY=0.85 AITERM_AI_TRANSPARENCY=0.75 aiterm
AITERM_PROVIDER=gemini AITERM_MODEL=gemini-flash-lite-latest aiterm
```

The database password may be supplied as `AITERM_DB_PASS` in plaintext in the process environment; prefer a protected service environment file or secret manager rather than embedding secrets in shell history.

------------------------------------------------------------------------

# Man Pages

AITerm installs manual pages for the application, configuration file, and
interactive command reference:

```sh
man aiterm
man 5 aiterm.conf
man 7 aiterm-commands
```

Build and install the application, SQL initialization scripts, and man pages
with the usual command:

```sh
sudo make install
```

The man pages can be installed separately with `make install-man`. The
installation prefix defaults to `/usr/local`, so manual pages are placed under
`/usr/local/share/man` by default. Override `PREFIX` or `MANDIR` when packaging
or installing elsewhere. `DESTDIR` is supported for staged package builds, for
example:

```sh
make install-man PREFIX=/usr MANDIR=/usr/share/man DESTDIR=/tmp/aiterm-stage
```

Remove the installed binary, SQL files, and man pages with `sudo make uninstall`
using the same `PREFIX`, `DATADIR`, and `MANDIR` values used for installation.


# Development Roadmap

The following milestone remains after alpha-5a. Alpha-2a (host roles
and expected availability), alpha-2b (service criticality and maintenance),
alpha-3a (cross-host event correlation), alpha-3a-r4 (SNMP timeout protection), and alpha-4a (independent SNMP AI
forwarding), and alpha-5a (persistent reporting state) are implemented in this source tree.

| Release | Focus |
|---|---|
| 0.9.15-alpha-6a | Infrastructure health dashboard |

The project aims to keep the terminal fully usable as a normal terminal,
with modular infrastructure collection and analysis alongside optional
AI assistance. Historical calculations should remain useful even when
an AI provider is unavailable.
