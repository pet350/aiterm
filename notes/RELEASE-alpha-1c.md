# 0.9.15-alpha-1c: Host Analysis architecture refactor

Baseline: 0.9.15-alpha-1b. This release is intentionally structural only.

All named host subsystem data types, enums and callback typedefs are centralized in the Host Analysis section of `appcontext.h`. Module headers retain their function declarations; local anonymous lookup tables and function-local constants remain in their implementing modules.

Persistent state:
- `app->host_analysis`: host registry, SNMP observations, collector lifecycle and shared mutex/condition.
- `app->host_analysis.analyzer`: `HostAnalyzerContext` (thread, baselines, events, counters, interval).
- `app->host_analysis.ssh_schedule`: `HostSSHScheduleContext` (opted-in hosts and timer source).
- `app->hostdb`: existing dedicated DB worker and queue.
- `app->host_report`: existing reporting scheduler.
- `app->manager.host_analysis`: main-context-owned `HostManager *`, cleared when the manager is destroyed.

Jobs, results, snapshots, events and historical trend series remain independently allocated where they were before; centralizing type definitions does not make those objects singleton buffers. Existing mutex ownership, queue ownership, GTK callbacks and free/join paths are retained. The generic names Baseline, Event, SSHJob, RemoteJob, RestoreResult and ReportJob now have host-specific names to avoid polluting the common header namespace.

No intended changes to algorithms, collection schedules, configuration, database schema, AI prompts, thresholds, command behavior or independent SNMP polling. `utils.c`, `gui.c`, `host_trends.c` and the user's ANSI debug changes are unchanged. No new library dependencies; GIO was already required by the Makefile.

Validation: source diff and stale member/type reference checks, archive integrity. Full build attempted but blocked by unavailable GTK3, GLib/GIO and VTE development packages and uuidgen. Runtime regression testing remains necessary on the target system. Clean rebuild required because AppContext layout changed.

Roadmap: alpha-1d SNMP rates/reset/rollover; alpha-1e historical AI reporting; alpha-1f native Cairo trends. Subsequent alpha-2 through alpha-6 milestones unchanged.
