# AITerm 0.9.14-zeta-1 (source preview)

Based on Epsilon-3. Dedicated HostDBContext in AppContext, dedicated GLib worker thread,
GAsyncQueue, worker-owned MariaDB connection, automatic idempotent InnoDB table creation,
SSH schedule and adaptive timing persistence, and latest successful SSH/Linux sample upserts.

## Testing

Build on OpenSUSE with `make clean && make -j8` (GTK3/VTE dependencies are not
available in the packaging environment, so this is **not compile-verified**).

On first launch, check for `[HOSTDB] dedicated MariaDB connection ready` and
`[HOSTDB] restored ...`. Add a schedule and run SSH test and collect. Confirm:

```sql
SELECT * FROM host_analysis_hosts;
SELECT * FROM host_analysis_latest;
```

Restart AITerm, then `/hosts ssh schedule list` and `/hosts dump`.

## Known limitations

* Historical sample insertion and retention are planned for Zeta-2; the history table
  exists but is not populated yet.
* Only SSH/Linux latest samples are persisted; SNMP/local collectors are unchanged.
* On startup DB outage, collection continues but this first version does not reconnect.
* Pending restore callbacks are expected to complete during normal GTK startup;
  a shutdown immediately during restoration needs further lifecycle hardening.
* The existing DB initialization lifecycle remains unchanged; Host DB connection
  uses the same configured credentials but an independent connection.
