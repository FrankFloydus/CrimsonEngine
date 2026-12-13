from pathlib import Path


def can_build(env, platform):
    return not env["disable_3d"]


def configure(env):
    module = Path(__file__).resolve().parent
    for docs in sorted((module / "embedded").glob("*/doc_classes")):
        # Built-in docs follow the checkout passed to --doctool, even after a move.
        path = docs.relative_to(module.parents[1]) if module.parent.name == "modules" else docs
        for document in sorted(docs.glob("*.xml")):
            env.doc_class_path[document.stem] = path.as_posix()


def get_doc_classes():
    docs = Path(__file__).resolve().parent / "doc_classes"
    return sorted(document.stem for document in docs.glob("*.xml"))


def get_doc_path():
    return "doc_classes"
