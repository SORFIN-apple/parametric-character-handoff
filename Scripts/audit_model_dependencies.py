"""Audit the model handoff via -run=pythonscript -script=<this file>.

Run with -unattended -nop4 -NullRHI -NoSound -stdout. Optionally point
MEDIEVAL_COOKED_PACKAGES at the cook's Metadata/ReferencedSet.txt.
"""
from collections import defaultdict, deque
import json
import os
from pathlib import Path
import re

import unreal


MODEL = "/Game/CharacterLab/MetaHuman"
DATA_FILES = ("CustomizationRegistry.json", "Textures/BodyVisibilityZones.bin",
              "Textures/WoundBoneUVAnchors.json")
GAME_MODULE_TYPES = {"Runtime", "RuntimeNoCommandlet", "RuntimeAndProgram",
                     "CookedOnly", "ClientOnly", "ClientOnlyNoCommandlet"}


def read_descriptor(path):
    # UE descriptors allow trailing commas.
    return json.loads(re.sub(r",(?=\s*[}\]])", "", path.read_text(encoding="utf-8-sig")))


def plugin_descriptors(root):
    for directory, subdirectories, filenames in os.walk(root):
        descriptors = [name for name in filenames if name.endswith(".uplugin")]
        if descriptors:
            subdirectories.clear()
            yield from (Path(directory) / name for name in descriptors)
        else:
            subdirectories[:] = [name for name in subdirectories
                                 if name not in {"Binaries", "Content", "Intermediate", "Saved", "Source"}]


def allows_linux_game(entry):
    for kind, value in (("Platform", "Linux"), ("Target", "Game"),
                        ("TargetConfiguration", "Development")):
        allowed = entry.get(f"{kind}AllowList", [])
        if (allowed and value not in allowed) or value in entry.get(f"{kind}DenyList", []):
            return False
    return not entry.get("HasExplicitPlatforms") or bool(entry.get("PlatformAllowList"))


def registry_paths(value):
    if isinstance(value, dict):
        for item in value.values():
            yield from registry_paths(item)
    elif isinstance(value, list):
        for item in value:
            yield from registry_paths(item)
    elif isinstance(value, str) and re.fullmatch(r"/[\w/]+(?:\.\w+)?", value):
        yield value


def mount(package):
    parts = package.split("/")
    return f"/Script/{parts[2]}" if parts[1] == "Script" else f"/{parts[1]}/"


def main():
    project = Path(unreal.Paths.convert_relative_path_to_full(unreal.Paths.get_project_file_path()))
    engine = Path(unreal.Paths.convert_relative_path_to_full(unreal.Paths.engine_dir()))
    content = project.parent / "Content" / MODEL.removeprefix("/Game/")
    issues = set()
    editor_imports = set()
    for name in DATA_FILES:
        if not (content / name).is_file():
            issues.add(f"Missing data file {name}")

    plugins = {path.stem: read_descriptor(path) for base in (engine, project.parent)
               for path in plugin_descriptors(base / "Plugins")}
    references = {entry["Name"]: entry for entry in read_descriptor(project).get("Plugins", [])}
    receipt = project.parent / "Binaries" / "Linux" / f"{project.stem}.target"
    built_plugins = set(read_descriptor(receipt)["BuildPlugins"]) if receipt.is_file() else None
    unreal.log(f"A1 plugin evidence: {receipt if built_plugins is not None else 'descriptors only'}")
    game_modules = {path.name.removesuffix(".Build.cs"): False
                    for path in (engine / "Source" / "Editor").rglob("*.Build.cs")}
    plugin_content = {}
    for name, plugin in plugins.items():
        platforms = plugin.get("SupportedTargetPlatforms", [])
        reference = references.get(name, {"Enabled": True})
        game_requested = reference.get("Enabled", False) and allows_linux_game(reference)
        game_enabled = name in built_plugins if built_plugins is not None else game_requested
        game_enabled = game_enabled and (not platforms or "Linux" in platforms)
        modules = plugin.get("Modules", [])
        available = [module for module in modules
                     if module["Type"] in GAME_MODULE_TYPES and allows_linux_game(module)]
        game_modules.update((module["Name"], game_enabled and module in available) for module in modules)
        has_content = plugin.get("CanContainContent", False)
        plugin_content[name] = has_content and game_enabled and (bool(available) or not modules)
        if name in references:
            types = ", ".join(f"{module['Name']}={module['Type']}" for module in modules) or "none"
            unreal.log(f"A1 plugin {name}: project requests Game={game_requested}, "
                       f"effective Game={game_enabled}, content={has_content}, "
                       f"runtime-content-candidate={plugin_content[name]}, modules [{types}]")
    issues.update(f"No descriptor for enabled plugin {name}" for name, entry in references.items()
                  if entry.get("Enabled") and name not in plugins)

    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    registry.search_all_assets(True)
    local = registry.get_assets_by_path("/Game/CharacterLab", True, True)
    seeds = {str(asset.package_name) for asset in local}
    for folder in ("Animations", "RetargetSource", "Outfits"):
        prefix = f"{MODEL}/{folder}/"
        inventory = defaultdict(int)
        for asset in local:
            if str(asset.package_name).startswith(prefix):
                inventory[str(asset.asset_class_path.asset_name)] += 1
        unreal.log(f"Model inventory {folder}: {dict(inventory)}")
    for mesh in ("SKM_ParametricFace", "SKM_ParametricBody"):
        if f"{MODEL}/{mesh}" not in seeds:
            issues.add(f"Missing required model {mesh}")
    paths = {"/MetaHumanCharacter/Lookdev_UHM/Skin/Textures/T_BakedGroomDefault.T_BakedGroomDefault"}
    if (content / DATA_FILES[0]).is_file():
        paths.update(registry_paths(json.loads((content / DATA_FILES[0]).read_text(encoding="utf-8"))))
    for path in paths:
        package, dot, name = path.partition(".")
        seeds.add(package)
        if dot and not any(str(asset.asset_name) == name
                           for asset in registry.get_assets_by_package_name(package, True) or []):
            issues.add(f"Missing registry object {path}")
    cooked_manifest = os.environ.get("MEDIEVAL_COOKED_PACKAGES")
    if cooked_manifest:
        cooked_packages = set(Path(cooked_manifest).read_text(encoding="utf-8").lower().splitlines())
        for package in {path.partition(".")[0] for path in paths}:
            if package.lower() not in cooked_packages:
                issues.add(f"Registry package omitted from cook: {package}")

    options = {
        (game, hard): unreal.AssetRegistryDependencyOptions(
            include_hard_package_references=hard, include_soft_package_references=not hard,
            include_game_package_references=game, include_editor_only_package_references=not game)
        for game in (True, False) for hard in (True, False)
    }
    external = defaultdict(lambda: defaultdict(set))
    visited = set()
    pending = deque((package, True, "handoff") for package in sorted(seeds))
    while pending:
        package, game, source = pending.popleft()
        if (package, game) in visited:
            continue
        visited.add((package, game))
        root = mount(package)
        if root.startswith("/Script/"):
            if game and game_modules.get(root.removeprefix("/Script/")) is False:
                # Registry edges describe the uncooked package. Inspect the cooked imports
                # to see whether UE stripped the editor objects from that package.
                editor_imports.add(f"{package} from {source}")
            continue
        assets = registry.get_assets_by_package_name(package, True) or []
        if not assets:
            message = f"Missing package {package} from {source}"
            if game:
                issues.add(message)
            else:
                unreal.log_warning(f"A1 editor-only edge: {message}")
            continue
        if game and plugin_content.get(root.strip("/")) is False:
            issues.add(f"Editor-only or disabled plugin package {package} from {source}")
        for asset in assets:
            class_package = str(asset.asset_class_path.package_name)
            if class_package.startswith("/Script/"):
                external[class_package]["class" if game else "editor"].add(class_package)
                pending.append((class_package, game, package))
        for (game_edge, hard), option in options.items():
            required = game and game_edge
            kind = ("hard" if hard else "soft") if required else "editor"
            for dependency in registry.get_dependencies(package, option) or []:
                dependency = str(dependency)
                if not dependency.startswith(f"{MODEL}/"):
                    external[mount(dependency)][kind].add(dependency)
                pending.append((dependency, required, package))

    for package in seeds:
        if not package.startswith(f"{MODEL}/"):
            external[mount(package)]["registry"].add(package)
    for root, kinds in sorted(external.items()):
        classification = ("Engine/project" if root in ("/Engine/", "/Game/") else
                          "Editor-only" if game_modules.get(root.rsplit("/", 1)[-1]) is False
                          or plugin_content.get(root.strip("/")) is False else
                          "Runtime" if game_modules.get(root.rsplit("/", 1)[-1])
                          or plugin_content.get(root.strip("/")) else
                          "Native engine" if root.startswith("/Script/") else "Unknown mount")
        counts = ", ".join(f"{kind}={len(packages)}" for kind, packages in sorted(kinds.items()))
        unreal.log(f"A1 dependency {root}: {classification}, {counts}")

    report = os.environ.get("MEDIEVAL_DEPENDENCY_REPORT")
    if report:
        Path(report).write_text(json.dumps({
            "seeds": sorted(seeds), "registry_paths": sorted(paths),
            "game_packages": sorted(package for package, game in visited
                                    if game and not package.startswith("/Script/")),
            "external": {root: {kind: sorted(packages) for kind, packages in kinds.items()}
                         for root, kinds in external.items()},
            "uncooked_editor_imports": sorted(editor_imports),
            "issues": sorted(issues),
        }, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    for issue in sorted(issues):
        unreal.log_error(f"A1 {issue}")
    for candidate in sorted(editor_imports):
        unreal.log_warning(f"A1 editor script on uncooked game edge: {candidate}")
    unreal.log(f"A1 audit: {len(seeds)} seed packages, {len(paths)} registry paths, "
               f"{len(visited)} package/scope pairs, {len(editor_imports)} editor import candidate(s), "
               f"{len(issues)} error(s)")
    if issues:
        raise RuntimeError("Model dependency audit failed")


if __name__ == "__main__":
    main()
