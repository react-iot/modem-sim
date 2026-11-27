"""Build a KiCad 9 schematic in which labels make all the connections.

Each pin gets a net label at its connection point, or a no-connect flag.
The result is not a drawing with wires, but it is a complete and correct
schematic: KiCad can check it (ERC) and can make the PCB from it.
"""
import uuid

import symlib
from sexpr import Sym, dump, find, first

S = Sym
NS = uuid.UUID("6f1d3c52-8f0a-4c56-9d57-6d6f64656d73")


class Schematic:
    def __init__(self, lib_dir, project, title, rev, paper="A3"):
        self.lib_dir = lib_dir
        self.project = project
        self.title = title
        self.rev = rev
        self.paper = paper
        self.root = self._uuid("root")
        self.lib_symbols = {}
        self.items = []
        self.nets = {}
        self.refs = set()
        self.points = {}  # (x, y) -> net name or None, to find conflicts

    def _uuid(self, *key):
        return str(uuid.uuid5(NS, self.project + "/" + "/".join(str(k) for k in key)))

    def add_symbol(self, lib_id, tree):
        """Use a symbol that is not from the KiCad libraries."""
        tree[1] = lib_id
        self.lib_symbols[lib_id] = tree

    def _symbol(self, lib_id):
        if lib_id not in self.lib_symbols:
            self.lib_symbols[lib_id] = symlib.load(self.lib_dir, lib_id)
        return self.lib_symbols[lib_id]

    def text(self, x, y, text, size=2.5):
        self.items.append([S("text"), text, [S("exclude_from_sim"), S("no")], [S("at"), x, y, 0],
                           [S("effects"), [S("font"), [S("size"), size, size], [S("bold"), S("yes")]],
                            [S("justify"), S("left"), S("bottom")]],
                           [S("uuid"), self._uuid("text", x, y, text)]])

    def part(self, ref, lib_id, value, x, y, nets, footprint="", lcsc="", dnp=False, in_bom=True):
        """Place a symbol. nets maps a pin number or a pin name to a net name.
        A pin that is not in nets gets a no-connect flag."""
        assert ref not in self.refs, ref
        self.refs.add(ref)
        sym = self._symbol(lib_id)
        pins = [p for p in symlib.pins(sym) if p["unit"] in (0, 1)]
        used = set()
        for pin in pins:
            key = pin["number"] if pin["number"] in nets else pin["name"]
            net = nets.get(key)
            if key in nets:
                used.add(key)
            px = round(x + pin["x"], 4)
            py = round(y - pin["y"], 4)
            if (px, py) in self.points:
                assert self.points[(px, py)] == net, (ref, pin, net, self.points[(px, py)])
                if net is not None:
                    self.nets[net].append((ref, pin["number"]))
                continue
            self.points[(px, py)] = net
            if net is None:
                if pin["type"] != "no_connect":
                    self.items.append([S("no_connect"), [S("at"), px, py],
                                       [S("uuid"), self._uuid(ref, pin["number"], "nc")]])
                continue
            self.nets.setdefault(net, []).append((ref, pin["number"]))
            angle = (pin["angle"] + 180) % 360
            justify = S("right") if angle in (180, 270) else S("left")
            self.items.append([S("label"), net, [S("at"), px, py, angle],
                               [S("effects"), [S("font"), [S("size"), 1.27, 1.27]],
                                [S("justify"), justify, S("bottom")]],
                               [S("uuid"), self._uuid(ref, pin["number"], "label")]])
        missing = set(nets) - used
        assert not missing, (ref, "no such pin", missing)

        xs = [p["x"] for p in pins]
        ys = [p["y"] for p in pins]
        small = len(pins) <= 3
        if small:
            ref_at, val_at = (x + 2.54, y - 1.27), (x + 2.54, y + 1.27)
        else:
            ref_at, val_at = (x + min(xs) + 5.08, y - max(ys) - 2.54), (x + min(xs) + 5.08, y - max(ys))

        def prop(name, text, at, hide):
            node = [S("property"), name, text, [S("at"), at[0], at[1], 0],
                    [S("effects"), [S("font"), [S("size"), 1.27, 1.27]], [S("justify"), S("left")]]]
            if hide:
                node[-1].append([S("hide"), S("yes")])
            return node

        lib_props = {p[1]: p[2] for p in find(sym, "property")}
        inst = [S("symbol"), [S("lib_id"), lib_id], [S("at"), x, y, 0], [S("unit"), 1],
                [S("exclude_from_sim"), S("no")], [S("in_bom"), S("yes" if in_bom else "no")],
                [S("on_board"), S("yes")], [S("dnp"), S("yes" if dnp else "no")],
                [S("uuid"), self._uuid(ref)],
                prop("Reference", ref, ref_at, False),
                prop("Value", value, val_at, False),
                prop("Footprint", footprint, (x, y), True),
                prop("Datasheet", lib_props.get("Datasheet", ""), (x, y), True),
                prop("Description", lib_props.get("Description", ""), (x, y), True)]
        if lcsc:
            inst.append(prop("LCSC", lcsc, (x, y), True))
        for pin in pins:
            inst.append([S("pin"), pin["number"], [S("uuid"), self._uuid(ref, "pin", pin["number"])]])
        inst.append([S("instances"), [S("project"), self.project,
                     [S("path"), "/" + self.root, [S("reference"), ref], [S("unit"), 1]]]])
        self.items.append(inst)

    def render(self):
        tree = [S("kicad_sch"), [S("version"), 20250114], [S("generator"), "eeschema"],
                [S("generator_version"), "9.0"], [S("uuid"), self.root], [S("paper"), self.paper],
                [S("title_block"), [S("title"), self.title], [S("rev"), self.rev],
                 [S("comment"), 1, "Generated by hardware/gen. Change the generator, not this file."]],
                [S("lib_symbols")] + list(self.lib_symbols.values())]
        tree += self.items
        tree.append([S("sheet_instances"), [S("path"), "/", [S("page"), "1"]]])
        tree.append([S("embedded_fonts"), S("no")])
        return dump(tree) + "\n"

    def check(self):
        """Each net must have two pins or more."""
        single = {n: p for n, p in self.nets.items() if len(p) < 2}
        assert not single, ("nets with one pin", single)
