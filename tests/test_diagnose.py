import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from diagnose import diagnose, STEPS

for n in range(6):
    lines = ["apple_startup=launcher_oncreate_returned"]
    lines += [key + ("=yes" if i < n else "=no") for i, (key, _) in enumerate(STEPS)]
    code, message = diagnose(lines)
    assert code == (0 if n == 5 else 3)
    if n < 5:
        assert STEPS[n][1] in message
assert diagnose(lines * 2)[0] == 2
assert diagnose(lines[:-1])[0] == 2
assert diagnose(["apple_startup=blocked_application_oncreate"] + lines[1:])[0] == 2
assert diagnose(["apple_startup=invalid_manifest"])[0] == 3
assert diagnose([])[0] == 2
lines[2] = "apple_created=no"
assert diagnose(lines)[0] == 2
print("PASS launch milestones, incomplete, duplicate and contradictory logs")
