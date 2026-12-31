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
blocked = ["apple_startup=blocked_application_oncreate"] + [
    k + ("=yes" if i == 0 else "=no") for i, (k, _) in enumerate(STEPS)]
blocked += ["dex_jni_status=-12", "dex_jni=a/b$C.setup result=returned"]
assert "setup devolvió -12" in diagnose(blocked)[1]
for outcome in ("blocked", "returned"):
    rc, msg = diagnose(blocked + ["dex_jni=a/b$C.start result=" + outcome])
    assert rc == 3 and "start" in msg and "-12" not in msg
print("PASS JNI results are scoped to individual calls")
partial = ["native_enter=a/b$C.setup", "dex_jni_status=0", "dex_jni=a/b$C.setup result=returned",
           "native_enter=a/b$C.start"]
code, msg = diagnose(partial)
assert code == 2 and "start" in msg and "tras 1" in msg
assert diagnose(partial + ["dex_jni=a/b$C.other result=returned"] + ready)[0] == 2
assert diagnose(partial[:-1] + ["jni_completed=0"] + blocked[:6])[0] == 2
assert diagnose(partial[:-1] + ["jni_completed=1"] + blocked[:6])[0] == 3
print("PASS interrupted JNI calls, mismatched methods and return counters")
from diagnose import compare
cancelled = ["apple_startup=cancelled", "boot_worker=joined", "boot_cancelled=yes"]
assert diagnose(cancelled)[0] == 3 and "Salida solicitada" in diagnose(cancelled)[1]
assert diagnose(cancelled[:-1])[0] == 2
assert "Coinciden" in compare(blocked + ["dex_jni_steps=12"], blocked)
assert "diferencia" in compare(["dex_jni_status=-1"], ["dex_jni_status=0"])
assert "termina" in compare([], blocked)
assert "adicionales" in compare(blocked, [])
print("PASS cancellation and ordered host/console milestone comparison")
fixture = ["load_library_request=nx2probe_missing result=not_installed"]
assert "Coinciden" in compare(fixture + blocked, blocked)
summary = blocked + ["dex_jni_steps=1234", "apple_loads_returned=2",
                     "boot_final_loads=2", "boot_final_jni=1", "boot_jni_steps=1234"]
assert diagnose(summary)[0] == 3 and "1.234" in diagnose(summary)[1]
assert diagnose(summary[:-1])[0] == 2
assert diagnose(summary[:-1] + ["boot_jni_steps=0"])[0] == 2
assert diagnose(summary + ["dex_jni_steps=bad"])[0] == 2
print("PASS final counters checked against boot events")
providers = ["provider_start=org/example/First", "provider_start=org/example/Second"] + [
    key + "=no" for key, _ in STEPS]
for status in ("isolated_provider_returned", "blocked_provider"):
    code, message = diagnose(providers + ["apple_startup=" + status])
    assert code == 3 and "Second" in message
assert diagnose(["apple_startup=blocked_provider"] + ready[1:] + ["window_presented=no"])[0] == 2
