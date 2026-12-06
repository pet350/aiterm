# AITerm 0.9.15-alpha-2a

Baseline: user-uploaded `aiterm-0.9.15-alpha-1g.tar(1).gz` (verified version in main.h). Preserves 1g charts and upload fixes. Restores original 1g regression sources and release notes omitted from that upload.

## Host roles and expected availability

Select a host in Managers -> Host Analysis Manager and click **Host Policy**. Role and Expected columns show operator metadata; the details pane shows independent availability interpretation and live source timestamps. The existing State column is intentionally unchanged. Save or Reset persists the policy; Cancel has no effect.

```
/hosts policy list
/hosts policy set xen.gigaware.lan hypervisor always
/hosts policy set ciscorouter.gigaware.lan router always
/hosts policy set workstation.example workstation intermittent
/hosts policy show xen.gigaware.lan
/hosts policy remove workstation.example
```

Allowed roles: unspecified, server, workstation, router, switch, firewall,
hypervisor, storage, domain-controller, access-point, printer, other.
Allowed expectations: unspecified, always, intermittent, unmanaged.

Policies are exact hostname keys (case-insensitive, trailing dots stripped).
Aliases and addresses are not automatically reconciled. A host need not have
telemetry to configure it via command; `list` also shows policies for absent
hosts. No role or expectation is inferred automatically. `unmanaged` is only
metadata, not a collection or report toggle.

Persistence is an atomic, durable GLib key-file update at
`$XDG_CONFIG_HOME/aiterm/host-policies.ini` (default `~/.config/aiterm/host-policies.ini`).
New directories/files request mode 0700/0600. Failed writes retain the prior
in-memory policy. Unreadable or syntactically corrupt files prevent edits until
repaired and AITerm restarted. Unknown role/expectation values read as unspecified.
This is per local user, not shared across MariaDB clients. Concurrent AITerm
instances editing the same policy file are not coordinated; use one editor.

## Evidence semantics

Fresh means at most max(900 seconds, three local refresh intervals) old.
Local observations use a separate live collection timestamp. SSH observations
must originate in a live collection in this process; database-restored data
alone is not proof of present availability. Only valid SNMP samples are positive
evidence. A fresh success from any collector takes precedence over SSH failure.
Raw errors and timestamps remain visible. Paused/stopped collection, stale or
cached evidence, missing observations and failure are not confirmed outages.
An always-expected host without evidence is flagged for verification rather
than labeled offline. Existing analyzer events retain their triggers and include
role and expectation as recorded at event time. AI reports receive policy and
availability context through the existing snapshot mechanism. Policy context
may be sampled separately from resource snapshots. No alert suppression, new
polling, automatic actions, or service policy changes in this release.

All new named host structures live in appcontext.h. No schema changes, new
threads, or extra libraries. GLib's atomic file write API requires 2.66+, already
below the existing g_memdup2 requirement. Clean rebuild required.

## Tests

- `make test-host-policy`: pure C classification, 12 assertions, passed.
- `make test-auto-chunk`: existing original 1g test, passed.
- `make test-host-policy-store`: real GLib persistence and evidence integration.
  Passed in isolated test harness using minimal GLib declarations and host
  context extracted from the source; no full GTK integration in that harness.
- Full build attempted; environment lacks GTK/GLib/GIO/VTE/Cairo development
  headers and pkg-config modules. Target-system build, GUI and live DB tests pending.

On target: `make clean && make`, `make test-host-policy test-host-policy-store`,
then test UI save/cancel/reset, restart persistence, expected availability for
local, SNMP and SSH hosts, idle pause, report output, and existing chart/upload paths.

Next release: alpha-2b, service criticality and maintenance awareness.
