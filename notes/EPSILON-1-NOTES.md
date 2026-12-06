# AITerm 0.9.14-epsilon-1

Built on the user's Delta-4 archive, preserving colored DEBUG_PRINT changes.

## New commands

- `/hosts ssh schedule add xen.gigaware.lan`
- `/hosts ssh schedule remove xen.gigaware.lan`
- `/hosts ssh schedule list`

SSH collection runs every 300 seconds, only for explicitly opted-in hosts.
No automatic SSH probing of SNMP-discovered hosts. Scheduled runs log to GLib
logging rather than flooding the AI pane. Manual `/hosts ssh collect` still reports.
An in-flight guard prevents concurrent SSH collection for the same host.
Last successful collection time is separate from last attempt.

**Scope**: Scheduled host configuration is runtime-only, not yet persisted.
The master enable/disable/status toggle and GUI checkbox are planned for Epsilon
feature #6. No new SSH jobs are started after Host Analysis is stopped.

**Validation**: Source-level implementation only; GTK/VTE development headers
are unavailable in the build environment. Compile and test on OpenSUSE.
