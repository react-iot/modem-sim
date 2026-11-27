"""Minimal S-expression reader and writer for KiCad files."""


class Sym(str):
    """An unquoted token. A plain str is a quoted string."""


def parse(text):
    pos = 0
    n = len(text)

    def read():
        nonlocal pos
        while text[pos].isspace():
            pos += 1
        ch = text[pos]
        if ch == "(":
            pos += 1
            items = []
            while True:
                while text[pos].isspace():
                    pos += 1
                if text[pos] == ")":
                    pos += 1
                    return items
                items.append(read())
        if ch == '"':
            pos += 1
            out = []
            while text[pos] != '"':
                if text[pos] == "\\":
                    pos += 1
                    out.append({"n": "\n", "t": "\t"}.get(text[pos], text[pos]))
                else:
                    out.append(text[pos])
                pos += 1
            pos += 1
            return "".join(out)
        start = pos
        while pos < n and not text[pos].isspace() and text[pos] not in "()":
            pos += 1
        return Sym(text[start:pos])

    return read()


def dump(node, indent=0):
    if isinstance(node, list):
        if all(not isinstance(x, list) for x in node):
            return "(" + " ".join(dump(x) for x in node) + ")"
        pad = "\t" * (indent + 1)
        head = []
        rest = list(node)
        while rest and not isinstance(rest[0], list):
            head.append(dump(rest.pop(0)))
        body = "".join("\n" + pad + dump(x, indent + 1) for x in rest)
        return "(" + " ".join(head) + body + "\n" + "\t" * indent + ")"
    if isinstance(node, Sym):
        return str(node)
    if isinstance(node, str):
        return '"' + node.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n") + '"'
    if isinstance(node, float):
        return ("%.4f" % node).rstrip("0").rstrip(".")
    return str(node)


def find(node, key):
    """All child lists of node that start with key."""
    return [x for x in node[1:] if isinstance(x, list) and x and x[0] == key]


def first(node, key):
    items = find(node, key)
    return items[0] if items else None
