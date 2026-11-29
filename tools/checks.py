"""Run fixed public CLI contract fixtures using only the Python standard library.

Expected responses and source bytes are checked in. Tests cannot record or bless
their own output. Paths are rebound to fresh temporary directories; source bytes
include malformed UTF-8 cases and must never pass through a text decoder.
"""
import base64
import json
import os
import queue
import subprocess
import tempfile
import threading
from pathlib import Path


def fixture_suite(exe, suite):
    root = Path(__file__).resolve().parent.parent
    profile = "Windows" if os.name == "nt" else "Linux"
    fixtures = root / "tools/fixtures"
    document = json.loads((fixtures / profile / (suite + ".json")).read_text(encoding="utf-8"))
    blobs = json.loads((fixtures / "sources.json").read_text(encoding="utf-8"))
    assert document["format"] == "neo.cli-contracts/1"
    with tempfile.TemporaryDirectory(prefix="neo-contracts-") as temporary:
        base = Path(temporary).resolve()
        replacements = {"@ROOT@": root.as_posix(), "@IMAGE@": (root.parent / "neo-image").as_posix(),
                        "@DEPTH@": (root.parent / "depth").as_posix()}
        for index in range(16):
            replacements[f"@T{index}@"] = (base / str(index)).as_posix()

        def expand(text):
            for token, path in replacements.items():
                text = text.replace(token, path)
            return text

        def normalize(text):
            # Native APIs may print the same Windows path with either separator,
            # or JSON-escape it. Normalize only roots, not the rest of a response.
            for token, path in sorted(replacements.items(), key=lambda pair: len(pair[1]), reverse=True):
                variants = (path, path.replace("/", "\\"))
                for variant in sorted(set(variants + tuple(json.dumps(p)[1:-1] for p in variants)), key=len, reverse=True):
                    text = text.replace(variant, token)
            return text.replace("\r", "")

        env = dict(os.environ, LOCALAPPDATA=str(base / "application-data"), XDG_CONFIG_HOME=str(base / "config"))
        if suite == "regression":
            env.update(NEO_TEST_RENDER_READBACK="1", NEO_AUDIO_DEVICE="null", NEO_TEST_PRIVATE_SELECTION="1", GIT_TERMINAL_PROMPT="0")
        previews = {}
        for index, case in enumerate(document["cases"], 1):
            for name in case.get("remove", []):
                path = Path(expand(name))
                assert path.resolve().is_relative_to(base) or path.resolve().is_relative_to(root / ".release"), path
                path.unlink(missing_ok=True)
            for name in case["dirs"]:
                path = Path(expand(name))
                assert path.resolve().is_relative_to(base), path
                path.mkdir(parents=True, exist_ok=True)
            for item in case["files"]:
                path = Path(expand(item["path"]))
                # A few old fixtures use .release. Keep those under this test's
                # sandbox too, rather than overwriting developer release files.
                assert path.resolve().is_relative_to(base) or path.resolve().is_relative_to(root / ".release"), path
                path.parent.mkdir(parents=True, exist_ok=True)
                raw = base64.b64decode(blobs[item["blob"]])
                for token, value in replacements.items():
                    raw = raw.replace(token.encode(), value.encode())
                path.write_bytes(raw)
            args = [expand(arg) for arg in case["args"]]
            case_env = dict(env, **{key: expand(value) for key, value in case.get("env", {}).items()})
            result = subprocess.run([str(exe), *args], input=expand(case["input"]).encode("utf-8"),
                                    capture_output=True, cwd=root, env=case_env, timeout=60)
            actual_out = normalize(result.stdout.decode("utf-8", errors="replace"))
            actual_err = normalize(result.stderr.decode("utf-8", errors="replace"))
            label = f"{suite} case {index}: {args[:2]}"
            assert result.returncode == case["status"], f"{label}\nstatus {result.returncode}, expected {case['status']}\n{actual_err}"
            assert actual_out == case["stdout"], f"{label}\nstdout expected:\n{case['stdout']}\nactual:\n{actual_out}"
            assert actual_err == case["stderr"], f"{label}\nstderr expected:\n{case['stderr']}\nactual:\n{actual_err}"
            if "--preview" in args:
                output = Path(args[args.index("--preview") + 1])
                assert output.read_bytes().startswith(b"P6\n"), "Missing portable preview framebuffer"
                if output.name in ("view-before.ppm", "view-after.ppm"):
                    previews[output.name] = output.read_bytes()
        if suite == "regression":
            assert previews["view-before.ppm"] == previews["view-after.ppm"], "Explicit view changed with source argument order"
    print(f"PASS {suite}: {len(document['cases'])} public CLI fixtures ({profile})")


def idle_timer(exe, image):
    child = subprocess.Popen([str(exe), "session", str(image)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    lines = queue.Queue()
    def read():
        for line in child.stdout:
            lines.put(line.decode("utf-8").rstrip("\r\n"))
    reader = threading.Thread(target=read, daemon=True)
    reader.start()
    try:
        child.stdin.write(b"after idle 30 instrument increment 7\n")
        child.stdin.flush()
        assert lines.get(timeout=5) == "queued idle"
        assert lines.get(timeout=5) == "event idle result 7"
        child.stdin.write(b"quit\n")
        child.stdin.close()
        assert child.wait(timeout=5) == 0
        assert child.stderr.read() == b""
    finally:
        if child.poll() is None:
            child.kill()
        child.wait()
        child.stdout.close()
        child.stderr.close()
    print("PASS idle delivery: timer completes without another input line")
