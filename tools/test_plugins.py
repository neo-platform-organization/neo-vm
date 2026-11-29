"""Configuration must reject bad bundles before it emits compiler inputs."""
import copy
import json
import subprocess
import sys
import tempfile
from pathlib import Path
from plugins import catalog, emit, plan


def denied(action, reason):
    try:
        action()
    except (ValueError, OSError) as error:
        assert reason.lower() in str(error).lower(), str(error)
    else:
        raise AssertionError("Invalid plugin selection accepted: " + reason)


def test(make=None):
    test_root = Path(".release/plugin-tests").resolve()
    test_root.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="neo-plugin-", dir=test_root) as directory:
        root = Path(directory) / "bundle"
        root.mkdir()
        (root / "code.c").write_text("Inert build input.", encoding="utf-8")
        target = "x86_64/Windows"
        base = dict(format="neo.plugin/1", version=1, collection="depth", kind="native", sources=["code.c"], targets={target: {}})
        definitions = [dict(base, id="platform", abi=6, role="platform", entry="platform_entry", requires=[]),
                       dict(base, id="language", abi=10, role="language", entry="language_entry", requires=["platform"]),
                       dict(base, id="preos", abi=1, role="entry", entry="preos_entry", requires=["language"])]
        index = root / "catalog.json"
        def save_index(names):
            index.write_text(json.dumps(dict(format="neo.plugin-catalog/1", bundles=names)), encoding="utf-8")
        for definition in definitions:
            (root / (definition["id"] + ".json")).write_text(json.dumps(definition), encoding="utf-8")
        save_index([p["id"] + ".json" for p in definitions])
        plugins = catalog(index)
        config = lambda depth, requested: dict(format="neo.vm-build/1", depth=depth, requested=requested)
        assert plan(plugins, config(False, []), target) == []
        assert [p["id"] for p in plan(plugins, config(True, ["preos"]), target)] == ["platform", "language", "preos"]
        assert [p["id"] for p in plan(plugins, config(True, ["language"]), target)] == ["platform", "language"]
        denied(lambda: plan(plugins, config(False, ["preos"]), target), "depth was disabled")
        denied(lambda: plan(plugins, config(True, ["missing"]), target), "missing plugin")
        denied(lambda: plan(plugins, config(True, ["preos"]), "arm64/Linux"), "does not support")
        denied(lambda: plan(plugins, config(False, []), "x86_64/x86_64"), "needs a boot")
        modified = copy.deepcopy(plugins)
        modified["platform"]["requires"] = ["preos"]
        denied(lambda: plan(modified, config(True, ["preos"]), target), "cycle")
        modified = copy.deepcopy(plugins)
        modified["platform"]["sources"] = ["../outside.c"]
        (Path(directory) / "outside.c").write_text("outside", encoding="utf-8")
        denied(lambda: plan(modified, config(True, ["platform"]), target), "escapes")
        modified = copy.deepcopy(plugins)
        modified["platform"]["targets"][target]["libraries"] = ["-lm;echo unsafe"]
        denied(lambda: plan(modified, config(True, ["platform"]), target), "invalid library")
        modified = copy.deepcopy(plugins)
        modified["second"] = dict(modified["language"], id="second", requires=[])
        denied(lambda: plan(modified, config(True, ["language", "second"]), target), "conflicting")
        modified = copy.deepcopy(plugins)
        modified["asset"] = dict(modified["platform"], id="asset", kind="data", role="asset", collection="assets", payload="code.c")
        denied(lambda: plan(modified, config(False, ["asset"]), target), "data plugins cannot add")
        (root / "platform.json").write_text(json.dumps(dict(definitions[0], abi=99)), encoding="utf-8")
        denied(lambda: catalog(index), "interface ABI")
        (root / "platform.json").write_text(json.dumps(definitions[0]), encoding="utf-8")
        save_index(["platform.json", "platform.json"])
        denied(lambda: catalog(index), "duplicate plugin")
        save_index([p["id"] + ".json" for p in definitions])
        out = Path(directory) / "out"
        emit([], target, out)
        assert "extern " not in (out / "selection.c").read_text(encoding="utf-8")
        assert "PLUGIN_SOURCES := \n" in (out / "plugins.mk").read_text(encoding="utf-8")
        empty_key = (out / "plugins.mk").read_text(encoding="utf-8").splitlines()[1]
        emit(plan(plugins, config(True, ["platform"]), target), target, out)
        assert empty_key != (out / "plugins.mk").read_text(encoding="utf-8").splitlines()[1]
        settings = Path(directory) / "interactive.json"
        command = [sys.executable, "tools/plugins.py", "configure", target, str(settings), str(index), str(out)]
        # Python's buffered stdin retains the second answer while input() reads
        # the first. EOF must still fail before replacing an existing selection.
        interactive = subprocess.run(command, input="y\n3\n", text=True, capture_output=True, timeout=10)
        assert interactive.returncode == 0, interactive.stderr
        assert json.loads(settings.read_text(encoding="utf-8"))["requested"] == ["preos"]
        before = settings.read_bytes()
        cancelled = subprocess.run(command, input="", text=True, capture_output=True, timeout=10)
        assert cancelled.returncode == 1 and "cancelled" in cancelled.stderr.lower()
        assert settings.read_bytes() == before
        independent = subprocess.run([sys.executable, "tools/plugins.py", "configure", target,
                                     str(Path(directory) / "independent.json"), str(Path(directory) / "missing.json"), str(out), "--no-depth"],
                                    capture_output=True, timeout=10)
        assert independent.returncode == 0, independent.stderr
        if make:
            dry = subprocess.run([make, "-n", "CONFIG=" + str(Path(directory) / "dry.json"), "PYTHON=" + sys.executable],
                                 text=True, capture_output=True, timeout=10)
            assert dry.returncode == 0, dry.stderr
            assert dry.stdout.count("tools/plugins.py configure") == 1, dry.stdout
    print("PASS plugin builder: selection, ABI, dependencies, path confinement, inert inputs, prompts and cancellation")


if __name__ == "__main__":
    test(sys.argv[1] if len(sys.argv) > 1 else None)
