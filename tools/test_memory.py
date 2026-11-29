"""Inert ownership checks, also usable with ASan/UBSan builds.

These edits do not enter a native worker. Each candidate must release source,
values and workspace after success or a late quota failure.
"""
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path


def test(exe):
    environment = dict(os.environ, ASAN_OPTIONS="detect_leaks=1:halt_on_error=1", UBSAN_OPTIONS="halt_on_error=1")
    with tempfile.TemporaryDirectory(prefix="neo-memory-") as directory:
        path = Path(directory) / "case.neo"
        integers = "[" + ", ".join(["0"] * 128) + "]"
        decimals = "~" + integers
        graph = ('(warp 1 (entry app start) (object app (slot text "owned") (slot data #00ff) (slot values [1, 2]) '
                 f'(slot large {integers}) (slot decimals {decimals}) (handler start 0)))')
        live_bytes = 21 + len(integers) + 1 + len(decimals) + 1
        def run(command, source, input="", status=0):
            path.write_text(source, encoding="utf-8")
            result = subprocess.run([exe, command, str(path)], input=input.encode(), capture_output=True, env=environment, timeout=60)
            stdout, stderr = (data.decode("utf-8", errors="replace").replace("\r", "") for data in (result.stdout, result.stderr))
            assert result.returncode == status, stderr
            assert not re.search(r"AddressSanitizer|LeakSanitizer|runtime error:", stderr), stderr
            if not status:
                assert stderr == "", stderr
            return stdout
        commands = [f"limit-values {2 * live_bytes}"]
        for index in range(128):
            commands += [f"clone {1 + 2 * index} app twin", f"delete {2 + 2 * index} twin"]
        commands += [f"limit-values {live_bytes}", "clone 257 app blocked", "value-memory", "revision", "quit"]
        output = run("session", graph, "\n".join(commands) + "\n")
        assert len(output.strip().splitlines()) == 261
        assert "error live value memory limit exceeded" in output
        assert f"value-memory {live_bytes} {live_bytes}" in output
        assert output.strip().endswith("revision 257")
        for malformed in (graph[:-1], graph + " extra", '(warp 1 (entry app start) (object app (slot text "unterminated'):
            run("source", malformed, status=1)
        graph = graph.replace("(handler start 0)", "(knight number (+ 1 2)) (handler start 0)")
        transformed = run("session", graph, "transform 1 app number 1 123456789\nsnapshot\nquit\n")
        assert "(+ 123456789 2)" in transformed and "(knight number (+ 1 2))" in transformed
        info = run("compile-info", graph)
        fields = dict(line.split(" ", 1) for line in info.strip().splitlines())
        atom_bytes, runtime_bytes = int(fields["source-atom-bytes"]), int(fields["runtime-bytes"])
        assert runtime_bytes > atom_bytes > 0
        output = run("session", graph, f'limit-source {atom_bytes}\nclone 1 app twin\ntransform 1 app number 1 123456789\nsend-text app absent "x"\nsource-memory\nrevision\nquit\n')
        assert output.count("error source atom memory limit exceeded") == 3
        assert f"source-memory {atom_bytes} {atom_bytes}" in output
        assert output.strip().endswith("revision 1")
        commands = [f"limit-memory {runtime_bytes * 2 + 65537}"]
        for _ in range(32):
            commands += ["clone 1 app twin", "runtime-memory"]
        commands += ["revision", "limit-memory 33554432", "clone 1 app twin", "delete 2 twin", "runtime-memory", "quit"]
        output = run("session", graph, "\n".join(commands) + "\n")
        assert output.count("error runtime memory limit exceeded") == 32
        samples = re.findall(r"runtime-memory (\d+) (\d+) (\d+)", output)
        assert len(samples) == 33
        assert all(int(used) == runtime_bytes and int(peak) <= int(limit) for used, limit, peak in samples)
        assert "revision 1\nruntime-limit 33554432\nrevision 2\nrevision 3" in output
    print("PASS ownership: clone/delete, partial parsing, transformed atoms, late quota denial and recovery")


if __name__ == "__main__":
    test(str(Path(sys.argv[1]).resolve()))
