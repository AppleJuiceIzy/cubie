"""Check every /cube-battery body the firmware built (out/battery.txt) against PROTOCOL.md."""
import json, sys
ERRS = {None, "no_wifi", "bad_key", "no_internet", "server_error", "no_clock"}
REQ = {"device", "event", "pct", "mv", "charging", "face", "since", "fw", "pending", "undated", "last_error", "net"}
fails = 0
for line in open("out/battery.txt"):
    try:
        b = json.loads(line)
    except ValueError as e:
        print(f"  FAIL not JSON ({e}): {line.strip()}"); fails += 1; continue
    problems = [f"missing {k}" for k in REQ - set(b)]
    problems += [f"unknown {k}" for k in set(b) - REQ - {"test"}]
    if b.get("last_error") not in ERRS: problems.append(f"last_error {b.get('last_error')!r}")
    if not isinstance(b.get("pending"), int) or not isinstance(b.get("undated"), int): problems.append("pending/undated not ints")
    if not isinstance(b.get("net"), str): problems.append("net not a string")
    print(f"  {'FAIL' if problems else 'PASS'} last_error={b.get('last_error')!r:15} net={b.get('net')!r} {problems or ''}")
    fails += bool(problems)
sys.exit(fails)
