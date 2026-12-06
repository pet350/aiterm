# AITerm 0.9.15-alpha-1c-p1

Maintenance release based on the official, tested alpha-1c archive (including the SNMP Manager fix and updated README).

## Problem

The dedicated Host DB worker kept using a dead MariaDB connection after `mysql_ping()` failed. Each queued job was discarded, and the connected status was not cleared. The separate session database could remain operational, obscuring the telemetry outage.

## Changes

- Explicit worker-owned reconnect/disconnect; automatic connector reconnect is disabled to protect transactions. Startup connection failure is recoverable too.
- Retry backoff: 5, 10, 20, 40, then 60 seconds maximum. Connect/read/write timeouts: 5/15/10 seconds (connector-level, not a total operation deadline).
- A maximum of 1024 admitted jobs across the queue, deferred buffer and active job. Persistence writes are retained in memory while disconnected and processed FIFO after recovery. New jobs at the limit are rejected and counted. History/trend requests receive an explicit error when they cannot execute.
- Preflight failures never discard a write while capacity is available and the worker is running. Connection loss before SSH COMMIT permits transaction replay on a new connection. If an SSH history COMMIT may have succeeded, the worker does not replay it, because the existing history table has an auto-increment key. Observation writes are idempotent upserts. Non-connection SQL errors are not automatically retried.
- Status shows last known connection state, pending/deferred count, failures, rejections, retries, drops, connection attempts/losses/successes, uncertain SSH commits, next reconnect and last error. Loss and reconnect failures are logged per transition/attempt rather than for every queued observation.
- Restore schedules/timing/latest SSH snapshots once after successful startup connection; if startup fails, perform that initial restore upon recovery. Respect explicit schedule edits made before restore completes. Reconnection does not re-apply the startup snapshot.
- Main-context result callbacks are attached as idle sources and cancelled at worker shutdown. No database SQL is issued on the GUI thread. No indefinite reconnect loop at shutdown; offline deferred writes are counted and discarded.
- All persistent worker state is in `HostDBContext` in `appcontext.h`. No schema change or new dependency; collectors, main session database, SNMP Manager and trend engine are unchanged.

## Validation and limitations

A targeted test harness compiled the Host DB implementation against the installed GLib runtime with minimal compatibility declarations, a reduced AppContext using the real host structures, and mocked MariaDB/host-analysis functions. Test-only retry intervals were shortened. It passed startup outage recovery, deferred writes, explicit history failure on the main thread, stale connection recovery, loss before SSH COMMIT, unknown COMMIT handling, queue admission cap/rejection accounting, and offline shutdown. This is not a full application compilation or a live MariaDB test.

The environment lacks GTK3/VTE/GLib development headers and `uuidgen`; a clean build and live failure/recovery test on the target system remain required. Pending jobs are not a durable spool; shutdown, queue overflow and ambiguous commits can still cause history gaps. This patch cannot reconstruct previously discarded telemetry. Connected means last verified connection state; detection occurs on database activity. The first successful connection initializes schema and restores state; later reconnects assume the same database/schema.

## Suggested live test

1. `make clean && make`, start AITerm, check `/hosts db status` and `/hosts trends * 1h`.
2. From a separate privileged MariaDB session, identify the dedicated Host DB connection with `SHOW FULL PROCESSLIST;` and `KILL CONNECTION <id>;` (only after confirming the correct connection). Do not kill the main session connection.
3. Trigger/allow a Host Analysis collection. Observe one loss message, deferred jobs, then connection restored and pending count returning to zero. Verify trends/history include new observations.
4. On a disposable test database, simulate a longer outage and recovery. Verify bounded pending work, explicit history query failure, reconnect counters and replay. Confirm clean shutdown while disconnected. Avoid stopping production MariaDB solely to test this patch.

Alpha-1d remains reserved for SNMP historical counter rates, resets and rollovers.
