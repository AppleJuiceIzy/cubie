"""Mock POST /cube-sessions, written from PROTOCOL.md (v1.2 + v1.4), not from the firmware.
Usage: server.py <request body file> <db file>. Prints the HTTP status, then the response body."""
import json, sys

body = open(sys.argv[1]).read()
try:
    req = json.loads(body)
except ValueError as e:
    print(400); print(json.dumps({"error": f"bad JSON: {e}"})); sys.exit()
try:
    db = json.load(open(sys.argv[2]))
except (OSError, ValueError):
    db = {}

ALLOWED = {"seq", "face", "start", "duration", "approx"}
errors, acked = [], 0
for e in req.get("entries", []):
    extra = set(e) - ALLOWED
    if extra: errors.append(f"seq {e.get('seq')}: unknown fields {extra}")
    if not all(isinstance(e.get(k), int) for k in ("seq", "face", "start", "duration")):
        errors.append(f"bad entry {e}"); continue
    if not 0 <= e["face"] <= 5: errors.append(f"seq {e['seq']}: face {e['face']} out of range"); continue
    if "approx" in e and e["approx"] is not True: errors.append(f"seq {e['seq']}: approx must be true or absent")
    acked = max(acked, e["seq"])
    if e["start"] == 0: continue          # older firmware: unknown start, acked but not stored
    db[f"{req['device']}/{e['seq']}"] = {**e, "approx": e.get("approx", False)}
if errors:
    print(400); print(json.dumps({"errors": errors})); sys.exit()
json.dump(db, open(sys.argv[2], "w"), indent=1)
print(200); print(json.dumps({"ok": True, "acked": acked}))
