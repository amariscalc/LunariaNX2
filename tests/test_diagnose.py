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
ready = ["apple_startup=launcher_oncreate_returned"] + [k+"=yes" for k,_ in STEPS[:-1]]
for content, drawn, shown, expected in (
    ("no","no","no",3), ("yes","no","no",3), ("yes","yes","no",3),
    ("yes","yes","yes",0), ("no","yes","yes",2), ("yes","no","yes",2),
):
    assert diagnose(ready+["window_content="+content, "window_rendered="+drawn,
                           "window_presented="+shown])[0]==expected
print("PASS content, offscreen and presentation status consistency")
