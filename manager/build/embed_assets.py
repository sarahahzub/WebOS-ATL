"""Inline manager assets into the single entry point shipped on webOS."""
import ast
from pathlib import Path
import sys


def embed(folder):
    source = (folder / "nrmgr.py").read_text()
    lines = source.splitlines(keepends=True)
    assets = folder / "assets"
    for node in ast.parse(source).body:
        if isinstance(node, ast.FunctionDef) and node.name == "_asset":
            del lines[node.lineno - 1:node.end_lineno]
            break
    source = "".join(lines)
    for path in sorted(assets.iterdir()):
        if path.is_file():
            call = f'_asset("{path.name}")'
            if source.count(call) != 1:
                raise ValueError("Expected one reference to " + path.name)
            source = source.replace(call, repr(path.read_text(encoding="utf-8")))
    if "_asset(" in source:
        raise ValueError("Unresolved asset reference")
    compile(source, "nrmgr.py", "exec")
    return source


if __name__ == "__main__":
    Path(sys.argv[1]).write_text(embed(Path(__file__).parent / "manager"), encoding="utf-8")
