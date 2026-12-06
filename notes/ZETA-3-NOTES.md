# AITerm 0.9.14-zeta-3 source preview

Based on the user's updated Zeta-2 source, retaining custom DEBUG_PRINT output and headers.

## Changes
- Host Analysis Manager uses a 2-row, 6-column button grid (12 controls).
- Hostname, Sources, State columns sort by clicking GTK TreeView headers; hidden host index remains bound to the original registry index.
- New Host Analysis Manager buttons: History 24h, DB Status, DB Cleanup.
- `/hosts history <hostname> [hours]` queries up to 50 historical records asynchronously via the dedicated Host DB worker.
- `/hosts db status` displays worker status; `/hosts db cleanup` queues retention cleanup.
- Retention: successful SSH history 30 days, failed SSH history 90 days. Deletes are bounded to 1000 rows per run, at startup and every 288 worker jobs; manual cleanup is available. These defaults are currently hard-coded.
- No SQL on GTK thread. Query results are marshalled to main context.

## Important limitations
- Compile and runtime testing require GTK3/VTE/MariaDB development dependencies unavailable in packaging environment.
- History GUI is a textual 24-hour report, not a graph or full History Manager.
- DB Cleanup is queued, not an immediate confirmed completion. Database errors appear through existing logging.
- The DB worker does not currently reconnect automatically after a startup connection failure.
- The history report displays numeric bytes without human-readable formatting.

## Tests
1. `make clean && make -j8` on OpenSUSE.
2. Open Host Analysis Manager; verify exactly two rows of six buttons.
3. Click Hostname, Sources, State headers repeatedly and verify sorting direction and correct detail pane selection.
4. Collect SSH twice for Xen; select Xen, click History 24h, verify multiple samples.
5. `/hosts history xen.gigaware.lan 24`, `/hosts db status`, `/hosts db cleanup`.
6. Restart AITerm and verify persisted schedule and SSH adaptive timings still restore.
7. Confirm terminal/TEE, SNMP and existing AI DB worker remain functional.
