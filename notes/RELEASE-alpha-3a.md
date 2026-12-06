# AITerm 0.9.15-alpha-3a

Cross-host event correlation, built on the tested alpha-2b source archive.

## Features

- Local, deterministic correlation over the existing 512-event buffer: a
  60-minute lookback, maximum 15-minute observation span, at least two distinct
  host names, newest qualifying candidate per family. Scope matches at least
  one participating host. Up to six representative events are printed per group.
- Connectivity symptoms (SSH collection failures, explicit IF-MIB operational
  down/lower-layer-down, IF-MIB error-rate alarms), separate memory/disk/swap
  pressure families, and possible reboots from decreasing uptime.
- Explicit observation timestamp and adverse-transition type on each analyzer
  event; recovery/unrelated transitions are not adverse evidence. Case and
  trailing-dot hostname variants count once. No alias or topology inference.
- Excludes events marked suppressed by the existing maintenance/service rules;
  skips invalid SNMP samples and restored/non-live SSH observations in analyzer
  evaluation. Local observations use local_collected_at. Non-service suppression
  checks both detection and observation time against the currently stored window.
- `/hosts correlate [hostname/glob]` and the Correlations button in the themed
  Host Analysis Manager details pane. The hostname search limits candidate
  inclusion but related hosts can be outside the filter. Source filter not used.
- Enriches existing manual, periodic and eligible event-triggered read-only AI
  reports. No synthetic events, no additional provider calls/history reads,
  no changes to the acknowledgement cursor or polling cadence.
- README and interactive command manpage updated. No new dependencies or schema.

## Limits

Correlation is historical temporal association, not an active incident or
confirmed root cause. First resource/SSH observations establish baselines;
only later adverse transitions participate. Prior adverse events may still
appear after a recovery. No replay from MariaDB, no cross-restart correlation,
no topology mapping, no remote systemd collector, no alias resolution, no
persistent incidents. Eviction, clearing events, slow polling or short-lived
changes can remove evidence. Policy changes do not retroactively reclassify
recorded events. Candidate context is subject to the existing AI report caps.

## Build and validate

```sh
make clean && make
make test-host-correlation
make test-host-service-events
make test-host-report
make test-host-policy
make test-host-service
make test-host-policy-store
make test-host-counter
make test-host-chart
make test-auto-chunk
```

Test with a known healthy baseline before a controlled, reversible collector
failure in a lab. Use `/hosts analyzer run` after new samples arrive and inspect
`/hosts events` and `/hosts correlate`. Confirm suppressed events remain visible
in event history without contributing to a candidate, and that the GUI and AI
reports agree within their scope and budget. Do not disrupt production services
just to generate test events.

Standalone correlation, availability, service and AutoChunk tests passed in the
release preparation environment. The analyzer/service-event integration suite
also passed with the real GLib runtime, a reduced AppContext declaration shim,
and mocked policy/DB callbacks. Full application/GTK, report scheduler suite,
and live DB/provider integration require target-system verification; development
headers are missing in the preparation environment. The source package includes
all tests and release notes, not compiled objects or generated dependency files.
