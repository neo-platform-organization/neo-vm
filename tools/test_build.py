"""Public acceptance entry point invoked by Make, never a compiler wrapper."""
import json
import subprocess
import sys
from pathlib import Path
from checks import fixture_suite, idle_timer
from test_bundle import test as bundle_test
from test_memory import test as memory_test


def main(exe, image, depth, *roles):
    exe, image = Path(exe).resolve(), Path(image).resolve()
    selection = json.loads((exe.parent / "selection.json").read_text(encoding="utf-8"))
    info = subprocess.run([str(exe), "--build-info"], capture_output=True, timeout=15)
    assert info.returncode == 0, info.stderr
    identities = " ".join(p["id"] for p in selection["plugins"]) or "none"
    assert "included " + identities + "\n" in info.stdout.decode().replace("\r", "")
    if "entry" in roles:
        fixture_suite(exe, "conformance")
        bundle_test(depth)
        fixture_suite(exe, "regression")
        idle_timer(exe, image)
        memory_test(str(exe))
    else:
        result = subprocess.run([str(exe)], capture_output=True, timeout=15)
        assert result.returncode == 0 and b"no execution frontend selected" in result.stdout
        print("PASS VM build without an execution frontend")


if __name__ == "__main__":
    main(*sys.argv[1:])
