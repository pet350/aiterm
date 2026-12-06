# AITerm 0.9.15-alpha-2b

Base: user-supplied alpha-2a archive, including colored DEBUG_PRINT changes.

## Operational policy

Exact per-host `.service` policies support critical/high/normal/low/ignored.
Normal is the default; low and ignored suppress event-triggered AI reports,
not the underlying events or telemetry. One UTC maintenance window per host
can start immediately or be scheduled, replaced, cleared or allowed to expire.
Service/maintenance policy groups extend the existing per-user
`host-policies.ini`; role removal is independent. No schema migration.

Host Analysis Manager adds Service Criticality and Maintenance editors; CLI
commands are documented in README and `man 7 aiterm-commands`. Failed units
are labeled in host dumps and manager details. Read-only AI reports include
policy context. Suppressed-only batches advance the report cursor without an
AI request; mixed batches retain normal success-only acknowledgement semantics.

## Evidence and boundaries

Only the existing local systemd collector provides service observations. A
failed query is not recovery; absence from an incomplete list is unknown;
absence from a complete list only means no longer listed failed. First
observed failed units are recorded; a still-failed unit can generate a new
eligible event on a fresh observation after suppression ends. A host's
maintenance window suppresses new analyzer events (including non-service
changes) classified during the window, but does not retrospectively cancel
already eligible events or in-flight reports. Periodic and manual reports
continue. Non-service events are not automatically replayed after expiration.
Severity labels inform AI interpretation but do not reorder the event queue.
The existing 512-event queue, two eligible events per batch, and retention
rules remain. Up to 256 tracked failed unit identities per host; a truncated
list can cause repeated observations when a previously omitted identity is
encountered again. Long unit names use a SHA-256 metric key to fit existing DB
limits, and the full name is included in the message. Policies remain local
to one user, concurrent instance edits are not coordinated.

## Validation targets

Clean rebuild required (AppContext changed). Run `make test-host-service`,
`make test-host-service-events`, `make test-host-policy`,
`make test-host-policy-store`, `make test-host-report`, and existing chart,
counter and AutoChunk regression targets. Desktop and live MariaDB integration
should be verified on the target environment before deployment.
