"""Read symbols from KiCad symbol libraries."""
import copy
import os

from sexpr import Sym, find, first, parse

_cache = {}


def _library(lib_dir, lib):
    if lib not in _cache:
        with open(os.path.join(lib_dir, lib + ".kicad_sym"), encoding="utf-8") as f:
            tree = parse(f.read())
        _cache[lib] = {s[1]: s for s in find(tree, "symbol")}
    return _cache[lib]


def load(lib_dir, lib_id):
    """Return the symbol 'Lib:Name' as a tree for the lib_symbols section.

    A symbol that extends another symbol is made complete: the graphics and
    pins come from the parent, the properties from the child.
    """
    lib, name = lib_id.split(":")
    symbols = _library(lib_dir, lib)
    sym = copy.deepcopy(symbols[name])
    ext = first(sym, "extends")
    if ext is not None:
        parent = copy.deepcopy(symbols[ext[1]])
        assert first(parent, "extends") is None, "nested extends: " + lib_id
        props = {p[1]: p for p in find(sym, "property")}
        out = []
        for item in parent[2:]:
            if isinstance(item, list) and item[0] == "property":
                out.append(props.pop(item[1], item))
            elif isinstance(item, list) and item[0] == "symbol":
                item[1] = name + item[1][len(ext[1]):]
                out.append(item)
            else:
                out.append(item)
        out[0:0] = []
        sym = [Sym("symbol"), name] + out + list(props.values())
    sym[1] = lib_id
    return sym


def rename(sym, old, new):
    """Give the symbol and its units a new name (without the library)."""
    for sub in find(sym, "symbol"):
        assert sub[1].startswith(old + "_"), sub[1]
        sub[1] = new + sub[1][len(old):]
    return sym


def pins(sym):
    """List of pins: dict(number, name, x, y, angle, type, unit)."""
    result = []
    for sub in find(sym, "symbol"):
        unit = int(sub[1].rsplit("_", 2)[1])
        for pin in find(sub, "pin"):
            at = first(pin, "at")
            result.append({
                "number": first(pin, "number")[1],
                "name": first(pin, "name")[1],
                "x": float(at[1]),
                "y": float(at[2]),
                "angle": int(float(at[3])) if len(at) > 3 else 0,
                "type": str(pin[1]),
                "unit": unit,
                "hidden": any(isinstance(x, list) and x[0] == "hide" and x[-1] == "yes" for x in pin) or "hide" in pin,
            })
    return result
