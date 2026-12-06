# AITerm 0.9.14-epsilon-3: Adaptive SSH timeouts (test candidate)

- SSH tests use a 60-second calibration timeout.
- Initial remote collections use 60 seconds until a successful SSH operation has been observed.
- Subsequent collection timeout = observed maximum duration (rounded up) + 5 seconds, bounded to 15..120 seconds.
- Successful SSH executions update a per-host high-water timing estimate; timeouts expand that estimate.
- All updates are protected by the existing Host Analysis mutex; no SSH operations run while holding the mutex.
- SSH completion logs elapsed milliseconds, configured timeout, exit status and timeout state.
- Timing is runtime-only; persistence and a rolling bounded history remain future work.
- Existing CLI, GUI, scheduling, SNMP and debug functionality retained.

## Test
`make clean && make -j8`

Run `/hosts ssh test xen.gigaware.lan`, then `/hosts ssh collect xen.gigaware.lan` and inspect debug logs.

Note: this release was not compiled against GTK3/VTE in the packaging environment.
