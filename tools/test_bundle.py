"""Exercise the standalone source packer without executing image code."""
import importlib.util
import json
import sys
import tempfile
from pathlib import Path


def test(depth):
    spec = importlib.util.spec_from_file_location("embed_image", Path(depth) / "tools/embed_image.py")
    tool = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(tool)
    with tempfile.TemporaryDirectory(prefix="neo-bundle-") as directory:
        root = Path(directory)
        source, manifest, output = (root / name for name in ("source.neo", "bundle.json", "image.inc"))
        source.write_text("(warp 1 (entry app start) (object app (handler start 7)))", encoding="utf-8")
        def describe(images):
            manifest.write_text(json.dumps(dict(format="neo.bundle/1", images=images)), encoding="utf-8")
        def run():
            tool.embed(str(source), str(output), "app", "manager", str(manifest))
        describe([dict(name="second.neo", source="source.neo")])
        run()
        assert "neo_bundle_count = 2;" in output.read_text(encoding="utf-8")
        assert "second.neo" in output.read_text(encoding="utf-8")
        bad = [[dict(name="image.neo", source="source.neo")], [dict(name="../escape.neo", source="source.neo")],
               [dict(name=f"extra{i}.neo", source="source.neo") for i in range(8)]]
        for images in bad:
            describe(images)
            try:
                run()
            except ValueError:
                pass
            else:
                raise AssertionError("Invalid bundle accepted")
        describe([dict(name="binary.neo", source="source.neo")])
        for data in (b"\0", b"x" * 65537, b"\xff"):
            source.write_bytes(data)
            try:
                run()
            except ValueError:
                pass
            else:
                raise AssertionError("Invalid image bytes accepted")
    print("PASS bundle manifest: multiple sources, duplicate/name/count/size/NUL/UTF-8 rejection")


if __name__ == "__main__":
    test(sys.argv[1] if len(sys.argv) > 1 else "../depth")
