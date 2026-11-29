"""Resolve passive plugin manifests and emit the inputs consumed by Make.

Manifests are data, never imported modules or executable build fragments. Resolve
and validate the whole selection before writing any generated build input.
"""
import hashlib
import json
import re
import sys
from pathlib import Path


def require(condition, message):
    if not condition:
        raise ValueError(message)


def read(path):
    def unique(pairs):
        result = {}
        for key, value in pairs:
            require(key not in result, f"Duplicate JSON key: {key}")
            result[key] = value
        return result
    return json.loads(Path(path).read_text(encoding="utf-8-sig"), object_pairs_hook=unique)


def atom(value):
    return isinstance(value, str) and re.fullmatch(r"[A-Za-z_][A-Za-z0-9_.-]*", value)


def strings(value, label):
    require(isinstance(value, list) and all(isinstance(v, str) for v in value), f"Invalid {label}")
    return value


def local_file(root, value, directory=False):
    require(isinstance(value, str) and value and not Path(value).is_absolute()
            and "\\" not in value and ":" not in value, "Expected a relative bundle path")
    root = Path(root).resolve(strict=True)
    path = (root / value).resolve(strict=True)
    require(path.is_relative_to(root) and (directory or path != root), "Payload escapes its bundle")
    require(not re.search(r"[\s$#;\"'`]", str(path)), "Unsupported whitespace or shell/Make syntax in build path")
    # os.path.relpath permits sibling repositories, unlike Path.relative_to.
    import os
    result = Path(os.path.relpath(path)).as_posix()
    require(":" not in result and "__parent__" not in result.split("/"), "Unsupported or reserved build path")
    return result


def catalog(path):
    path = Path(path)
    document = read(path)
    require(document.get("format") == "neo.plugin-catalog/1", "Unsupported plugin catalog format")
    result = {}
    for name in strings(document.get("bundles"), "catalog bundles"):
        file = (path.parent / name).resolve()
        plugin = read(file)
        require(plugin.get("format") == "neo.plugin/1" and atom(plugin.get("id"))
                and type(plugin.get("version")) is int and plugin["version"] > 0, f"Invalid plugin identity in {file}")
        require(plugin["id"] not in result, f"Duplicate plugin {plugin['id']}")
        require(atom(plugin.get("collection")) and plugin.get("kind") in ("native", "data"), "Invalid plugin kind/collection")
        require(isinstance(plugin.get("targets"), dict), "Missing plugin targets")
        for dependency in strings(plugin.get("requires", []), "plugin dependencies"):
            require(atom(dependency), "Invalid dependency name")
        role = plugin.get("role")
        if plugin["kind"] == "native":
            require(role in ("platform", "language", "entry", "library"), "Unsupported native plugin role")
            if role != "library":
                require(isinstance(plugin.get("entry"), str) and re.fullmatch(r"[A-Za-z_]\w*", plugin["entry"], re.ASCII), "Invalid native entry symbol")
                require(plugin.get("abi") == {"platform": 6, "language": 10, "entry": 1}[role], "Unsupported plugin interface ABI")
        else:
            require(atom(role) and role not in ("platform", "language", "entry")
                    and isinstance(plugin.get("payload"), str), "Invalid data plugin")
        result[plugin["id"]] = dict(plugin, file=str(file), root=file.parent)
    return result


def plan(plugins, config, target):
    require(config.get("format") == "neo.vm-build/1" and type(config.get("depth")) is bool, "Unsupported VM configuration")
    requested = strings(config.get("requested"), "requested plugins")
    result, active, done, roles = [], set(), set(), set()

    def visit(identity):
        require(atom(identity), "Invalid selected plugin name")
        require(identity not in active, f"Plugin dependency cycle at {identity}")
        if identity in done:
            return
        require(identity in plugins, f"Missing plugin {identity}")
        plugin = plugins[identity]
        require(config["depth"] or plugin["collection"] != "depth", f"{identity} requires depth, but depth was disabled")
        require(target in plugin["targets"], f"{identity} does not support {target}")
        variant = plugin["targets"][target]
        require(isinstance(variant, dict), "Invalid target variant")
        if plugin["kind"] == "data":
            require(not any(node.get(key) for node in (plugin, variant)
                            for key in ("sources", "includes", "embeds_image", "assembly", "libraries")),
                    "Data plugins cannot add native code or compiler inputs")
        active.add(identity)
        for dependency in plugin.get("requires", []) + strings(variant.get("requires", []), "target dependencies"):
            visit(dependency)
        active.remove(identity)
        done.add(identity)
        if plugin["role"] in ("platform", "language", "entry", "image"):
            require(plugin["role"] not in roles, f"Conflicting plugins for role {plugin['role']}")
            roles.add(plugin["role"])
        root = plugin["root"]
        sources = [local_file(root, value) for value in strings(plugin.get("sources", []), "sources") + strings(variant.get("sources", []), "target sources")]
        assembly = [local_file(root, value) for value in strings(variant.get("assembly", []), "assembly")]
        libraries = strings(variant.get("libraries", []), "libraries")
        includes = [local_file(root, value, True) for value in strings(plugin.get("includes", []), "includes") + strings(variant.get("includes", []), "target includes")]
        embeds = [local_file(root, value) for value in strings(variant.get("embeds_image", []), "embedded-image sources")]
        require(all(value in sources for value in embeds), "Embedded-image source is not part of this plugin")
        require(all(re.fullmatch(r"-l[A-Za-z0-9_]+", value) or value == "-pthread" for value in libraries), "Invalid library option")
        require(all(value.endswith(".c") for value in sources) and all(value.endswith(".S") for value in assembly), "Invalid source kind")
        payload = local_file(root, plugin["payload"]) if plugin["kind"] == "data" else None
        result.append(dict(plugin, sources=sources, assembly=assembly, libraries=libraries, includes=includes, embeds=embeds, payload=payload))

    for identity in requested:
        visit(identity)
    require(target != "x86_64/x86_64" or "platform" in roles, "Standalone x86_64 needs a boot/platform plugin")
    return result


def save(path, text):
    path = Path(path)
    if path.exists() and path.read_bytes() == text.encode("utf-8"):
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name(path.name + ".tmp")
    temporary.write_bytes(text.encode("utf-8"))
    temporary.replace(path)


def emit(selected, target, out):
    fields = ("id", "version", "abi", "role", "entry", "sources", "assembly", "libraries", "includes", "embeds", "payload")
    fingerprint = hashlib.sha256(json.dumps({"target": target, "plugins": [
        {key: p.get(key) for key in fields} for p in selected]}, sort_keys=True).encode()).hexdigest()
    by_role = {p["role"]: p for p in selected}
    platform, language, entry = (by_role.get(role) for role in ("platform", "language", "entry"))
    quote = lambda value: json.dumps(value, ensure_ascii=False)
    code = '#include "selection.h"\n'
    if platform:
        code += f"extern const neo_depth_plugin *{platform['entry']}(void);\n"
    if language:
        code += f"extern const neo_language_plugin {language['entry']};\n"
    if entry:
        code += f"extern int {entry['entry']}(int,char **);\n"
    code += "const neo_vm_selection *neo_build_selection(void) {\n    static neo_vm_selection selection={"
    code += f'.target={quote(target)},.ids={quote(" ".join(p["id"] for p in selected) or "none")},'
    code += f'.language={"&" + language["entry"] if language else "NULL"},.entry={entry["entry"] if entry else "NULL"}' + '};\n'
    if platform:
        code += f"    selection.platform={platform['entry']}();\n"
    code += "    return &selection;\n}\n"
    out = Path(out)
    save(out / "selection.c", code)
    def flatten(key):
        return " ".join(dict.fromkeys(value for p in selected for value in p[key]))
    variables = {"PLUGIN_KEY": fingerprint, "PLUGIN_SOURCES": flatten("sources"), "PLUGIN_ASSEMBLY": flatten("assembly"),
                 "PLUGIN_LIBS": flatten("libraries"), "PLUGIN_ROLES": " ".join(p["role"] for p in selected),
                 "BUNDLE_IMAGE": by_role.get("image", {}).get("payload") or "", "PLUGIN_INCLUDE_DIRS": flatten("includes"), "PLUGIN_EMBED_SOURCES": flatten("embeds")}
    save(out / "plugins.mk", "# Generated selection; do not edit.\n" + "".join(f"{key} := {value}\n" for key, value in variables.items()))
    save(out / "selection.json", json.dumps({"format": "neo.vm-selection/1", "target": target, "plugins": [
        dict(id=p["id"], version=p["version"], manifest=p["file"], sources=p["sources"], payload=p["payload"])
        for p in selected]}, indent=2) + "\n")


def main(args):
    command, target, config_path, catalog_path, out, *options = args
    if command == "emit":
        config = read(config_path) if Path(config_path).exists() else {"format": "neo.vm-build/1", "depth": False, "requested": []}
        emit(plan(catalog(catalog_path) if config.get("requested") else {}, config, target), target, out)
        print("ok")
        return
    if command == "list":
        for p in catalog(catalog_path).values():
            print(f'{p["id"]} [{p["collection"]}/{p["kind"]}] {"available" if target in p["targets"] else "unsupported"}')
        return
    require(command == "configure", "Expected configure, list, or emit")
    require(not options or options == ["--no-depth"] or len(options) == 2 and options[0] == "--select", "Expected --no-depth or --select ID,ID")
    depth, requested, plugins = False, [], None
    if options == ["--no-depth"]:
        pass
    elif options:
        depth, requested = True, list(filter(None, options[1].split(",")))
    else:
        depth = input("Include depth components in this VM? [y/N] ").strip().lower() in ("y", "yes")
        if depth:
            plugins = catalog(catalog_path)
            available = [p for p in plugins.values() if target in p["targets"]]
            for index, p in enumerate(available, 1):
                print(f'{index}. {p["id"]} [{p["collection"]}/{p["kind"]}]')
            for word in input("Which plugins? Enter numbers or IDs, separated by commas: ").split(","):
                word = word.strip()
                if not word:
                    continue
                if word.isdigit():
                    require(1 <= int(word) <= len(available), "Invalid plugin number")
                    word = available[int(word) - 1]["id"]
                requested.append(word)
    config = {"format": "neo.vm-build/1", "depth": depth, "requested": requested}
    selected = plan(plugins if plugins is not None else catalog(catalog_path) if requested else {}, config, target)
    config["resolved"] = [{"id": p["id"], "version": p["version"]} for p in selected]
    save(config_path, json.dumps(config, indent=2) + "\n")
    print("Resolved inclusion: " + (", ".join(p["id"] for p in selected) or "none (bootstrap only)"))
    print("Saved " + config_path)


if __name__ == "__main__":
    try:
        main(sys.argv[1:])
    except (ValueError, OSError, EOFError, KeyboardInterrupt) as error:
        message = "Configuration cancelled before a selection was saved" if isinstance(error, (EOFError, KeyboardInterrupt)) else str(error)
        print("neo configure: " + message, file=sys.stderr)
        sys.exit(1)
