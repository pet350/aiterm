# AITerm 0.9.14-zeta-2: Host Analysis history foundation

Based directly on the user-provided 0.9.14-zeta-1 archive. Existing source headers,
ANSI-colored DEBUG_PRINT formatting, HostDBContext in AppContext, and the dedicated
MariaDB worker architecture are preserved.

## Implemented

- On HostDB startup, creates history with remote Linux telemetry columns for new databases.
- On existing Zeta-1 databases, adds missing history columns with MariaDB
  `ALTER TABLE ... ADD COLUMN IF NOT EXISTS` (no existing rows dropped).
- Every **completed SSH Linux collection** now queues one immutable result snapshot
  to the dedicated HostDB worker. A successful collection updates
  `host_analysis_latest` and inserts one `host_analysis_history` row in the same
  InnoDB transaction. A failed collection inserts a failure event without replacing
  last-good values in `host_analysis_latest`.
- Stores sample time (Unix seconds), execution duration (milliseconds), success,
  failure reason, kernel, load, uptime, memory, swap and root disk metrics.
- Formats floating-point load using `g_ascii_dtostr` for SQL locale independence.
- Version updated to 0.9.14-zeta-2.

## Test on OpenSUSE

    make clean && make -j8

Run `/hosts ssh collect xen.gigaware.lan` and verify:

    SELECT hostname,collector,collected_at,success,duration_ms,load_avg,
           mem_total,mem_available,disk_total,disk_used,error_message
    FROM host_analysis_history ORDER BY id DESC LIMIT 20;

    SELECT hostname,collector,collected_at,load_avg,mem_total
    FROM host_analysis_latest ORDER BY collected_at DESC;

Repeat collection and confirm history grows while latest remains one row per host
and collector. Deliberately collect a host that fails and confirm history receives
`success=0` without replacing the last successful latest sample.

## Limitations and next steps

- History collection is currently for SSH Linux **collection attempts** only,
  not standalone SSH connectivity tests, local, Systemd or SNMP samples.
- No automatic history retention, GUI history browser, or `/hosts history` command yet.
- Startup migrations require ALTER privilege for existing Zeta-1 tables.
- Zeta-1's initial database connection/reconnection behavior is unchanged.
- Not compiled in this packaging environment because GTK3/VTE development packages
  are unavailable; user OpenSUSE build is the compiler/runtime acceptance test.
