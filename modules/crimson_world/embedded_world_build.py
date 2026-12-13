"""Build the two world systems against one static Godot 4.7 binding library."""

import importlib.util
import json
import sys
from functools import lru_cache
from pathlib import Path


SDK = Path(__file__).resolve().parents[2] / "thirdparty" / "godot-cpp"
SDK_GENERATORS = ("binding_generator.py", "build_profile.py", "make_interface_header.py")
SOURCE_API = SDK / "gdextension" / "extension_api-4-7.json"
INTERFACE = SDK / "gdextension" / "gdextension_interface.json"


def _import_sdk_script(name):
    spec = importlib.util.spec_from_file_location(name, SDK / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


@lru_cache(maxsize=1)
def _sdk_generators():
    # Godot's own build also imports a differently shaped make_interface_header.
    old_interface_generator = sys.modules.get("make_interface_header")
    sys.modules["make_interface_header"] = _import_sdk_script("make_interface_header")
    try:
        return _import_sdk_script("binding_generator"), _import_sdk_script("build_profile")
    finally:
        if old_interface_generator is None:
            del sys.modules["make_interface_header"]
        else:
            sys.modules["make_interface_header"] = old_interface_generator


def _read_profiled_api(profile_paths):
    binding_generator, build_profile = _sdk_generators()
    api = json.loads(SOURCE_API.read_text(encoding="utf-8"))
    enabled = set()
    for profile in profile_paths:
        enabled.update(build_profile.parse_build_profile(profile, api)["enabled_classes"])

    profile = {"enabled_classes": enabled, "disabled_classes": []}
    engine_types = {engine_class["name"]: engine_class["is_refcounted"] for engine_class in api["classes"]}
    engine_types.update({struct["name"]: False for struct in api["native_structures"] if struct["name"] != "ObjectID"})
    api["classes"] = [engine_class for engine_class in api["classes"] if engine_class["name"] in enabled]
    for engine_class in api["classes"]:
        if "methods" in engine_class:
            engine_class["methods"] = [
                method
                for method in engine_class["methods"]
                if build_profile.is_method_included(method, profile, engine_types)
            ]
    return binding_generator, api


def _generate_bindings(target, source, env):
    profile_paths = [str(file) for file in source if file.name == "build_profile.json"]
    generator, api = _read_profiled_api(profile_paths)
    bits = "32" if env["arch"] in ("x86_32", "arm32", "rv32", "wasm32") else "64"
    generator._generate_bindings(
        api,
        SOURCE_API,
        str(INTERFACE),
        True,
        bits,
        env["precision"],
        env["embedded_world_binding_dir"],
    )


def add_embedded_world_sources(env, sources):
    cave = env.Dir("embedded/cave")
    sky = env.Dir("embedded/dynamic_sky")
    profiles = [cave.File("build_profile.json"), sky.File("build_profile.json")]
    generator, api = _read_profiled_api([file.abspath for file in profiles])
    build_dir = env.Dir(f"#bin/obj/embedded_world/{env['platform']}/{env['arch']}/{env['precision']}")
    cpp = env.Clone(embedded_world_binding_dir=build_dir.abspath)
    cpp.Prepend(CPPPATH=[str(SDK / "include"), build_dir.Dir("gen/include")])
    cpp.AppendUnique(CPPDEFINES=["GDEXTENSION"])
    if env["disable_exceptions"]:
        if env.msvc:
            cpp.AppendUnique(CXXFLAGS=["/EHsc"])
        else:
            cpp.AppendUnique(CXXFLAGS=["-fexceptions"])

    generated_files = generator._get_file_list(api, build_dir.abspath, headers=True, sources=True)
    bindings = cpp.CommandNoCache(
        generated_files,
        profiles + [str(SOURCE_API), str(INTERFACE), __file__] + [str(SDK / file) for file in SDK_GENERATORS],
        cpp.Run(_generate_bindings),
    )
    binding_header = build_dir.File("gen/include/gdextension_interface.h")

    sdk = cpp.Clone()
    sdk.disable_warnings()
    sdk_dir = cpp.Dir(str(SDK))
    for folder in ("src", "src/classes", "src/core", "src/templates", "src/variant"):
        for file in sdk_dir.Dir(folder).glob("*.cpp"):
            obj = sdk.Object(file)
            sdk.Depends(obj, binding_header)
            sources.extend(obj)

    generated = sdk.Clone(redirect_build_objects=False)
    generated.add_source_files(sources, [file for file in bindings if str(file).endswith(".cpp")])

    embedded_sources = [cpp.File("embedded/world_library.cpp")]
    editor_only_cave = {"cave_edit_overlay", "cave_waypoint_edit", "cave_workshop_editor", "cave_workshop_gizmos"}
    for file in cave.Dir("src").glob("*.cpp"):
        if env.editor_build or not (file.name.startswith("cave_editor") or file.name[:-4] in editor_only_cave):
            embedded_sources.append(file)
    editor_only_sky = {"sky_editor_plugin.cpp", "sky_editor_inspector.cpp", "sky_editor_debugger.cpp"}
    for file in sky.Dir("src").glob("*.cpp"):
        if env.editor_build or file.name not in editor_only_sky:
            embedded_sources.append(file)
    for file in embedded_sources:
        obj = cpp.Object(file)
        cpp.Depends(obj, binding_header)
        sources.extend(obj)
