# SPDX-License-Identifier: GPL-3.0-or-later
"""rFactor menu model built from UI.OSC.

Screens, buttons and pages come from the player's file. Navigation follows
Do_Page and the three main branches (Customize, Control, Connect).
"""

from __future__ import annotations

from dataclasses import dataclass, field

from .osc import Node, parse, parse_tuple


MENU_CODES = {
    "Select Menu One": 1,
    "Select Menu Two": 2,
    "Select Menu Three": 3,
}


@dataclass
class Frame:
    surface: str
    x: int
    y: int
    w: int
    h: int


@dataclass
class AttributeSet:
    name: str
    width: int = 0
    height: int = 0
    frames: list[Frame] = field(default_factory=list)


@dataclass
class Gizmo:
    kind: str
    x: int
    y: int
    w: int
    h: int
    attribute: str
    caption: str = ""
    caption_align: str = "l"
    tooltip: str = ""
    name: str = ""
    do_pages: list[str] = field(default_factory=list)
    run_codes: list[str] = field(default_factory=list)

    @property
    def menu_branch(self) -> int | None:
        for code in self.run_codes:
            if code in MENU_CODES:
                return MENU_CODES[code]
        return None


@dataclass
class Tab:
    label: str
    do_page: str | None
    run_code: str | None


@dataclass
class Navbar:
    x: int
    y: int
    tab_width: int
    tab_height: int
    tab_gap: int
    texture: str
    branches: dict[int, list[Tab]]


@dataclass
class Page:
    name: str
    surface: str
    x: int
    y: int
    w: int
    h: int
    gizmos: list[Gizmo]


@dataclass
class Layer:
    name: str
    gizmos: list[Gizmo]
    pages: dict[str, Page]
    navbar: Navbar | None


@dataclass
class MenuDefinition:
    source_mas: list[str]
    attributes: dict[str, AttributeSet]
    layers: dict[str, Layer]
    start_page: str


def load_menu(text: str) -> MenuDefinition:
    roots = parse(text)
    attributes: dict[str, AttributeSet] = {}
    layers: dict[str, Layer] = {}
    source_mas: list[str] = []
    start_page = "MAIN MENU"
    for node in roots:
        if node.key == "Source_MAS" and node.value:
            source_mas.append(node.value)
        elif node.key == "DoPage" and node.value:
            start_page = node.value
        elif node.key == "AttributeSet" and node.value:
            attributes[node.value] = _attribute(node)
        elif node.key == "Layer":
            layer = _layer(node)
            layers[layer.name] = layer
    return MenuDefinition(source_mas, attributes, layers, start_page)


def _attribute(node: Node) -> AttributeSet:
    size = parse_tuple(node.prop("Size"))
    frames = []
    for frame in node.all("Frame"):
        box = parse_tuple(frame.prop("Pos-w-h"))
        surface = frame.prop("Surface") or ""
        if len(box) >= 4 and surface:
            frames.append(Frame(surface, box[0], box[1], box[2], box[3]))
    width = size[0] if len(size) >= 2 else (frames[0].w if frames else 0)
    height = size[1] if len(size) >= 2 else (frames[0].h if frames else 0)
    return AttributeSet(node.value or "", width, height, frames)


def _gizmo(node: Node) -> Gizmo:
    pos = parse_tuple(node.prop("Position"))
    size = parse_tuple(node.prop("Width_Height"))
    do_pages: list[str] = []
    run_codes: list[str] = []
    for action in node.all("Actions"):
        for child in action.children:
            if child.key == "Do_Page" and child.value:
                do_pages.append(child.value)
            elif child.key == "Run_Code" and child.value:
                run_codes.append(child.value)
    return Gizmo(
        kind=node.value or "",
        x=pos[0] if len(pos) >= 2 else 0,
        y=pos[1] if len(pos) >= 2 else 0,
        w=size[0] if len(size) >= 2 else 0,
        h=size[1] if len(size) >= 2 else 0,
        attribute=node.prop("AttributeSet") or "",
        caption=node.prop("Caption1") or "",
        caption_align=(node.prop("Caption2") or "l")[:1].lower(),
        tooltip=node.prop("ToolTip") or "",
        name=node.prop("Name") or "",
        do_pages=do_pages,
        run_codes=run_codes,
    )


def _tabs(node: Node) -> list[Tab]:
    tabs: list[Tab] = []
    for child in node.all("Tab"):
        do_page = None
        run_code = None
        for item in child.children:
            if item.key == "Do page" and item.value:
                do_page = item.value
            elif item.key == "Run Code" and item.value:
                run_code = item.value
        label = (child.value or "").strip()
        if label and label != "Root":
            tabs.append(Tab(label, do_page, run_code))
        tabs.extend(_tabs(child))
    return tabs


def _navbar(gizmo: Node) -> Navbar | None:
    custom = gizmo.child("CUSTOMDATA")
    if custom is None:
        return None
    pos = parse_tuple(gizmo.prop("Position"))
    root = custom.child("Tab")
    branches: dict[int, list[Tab]] = {}
    if root is not None:
        # Customize, Control, Connect are the three top-level tabs, in order.
        for index, branch in enumerate(root.all("Tab"), start=1):
            branches[index] = [tab for tab in _tabs(branch) if tab.label != (branch.value or "").strip()]
    return Navbar(
        x=pos[0] if len(pos) >= 2 else 0,
        y=pos[1] if len(pos) >= 2 else 0,
        tab_width=int(float(custom.prop("TabWidth") or "165")),
        tab_height=int(float(custom.prop("TabHeight") or "30")),
        tab_gap=int(float(custom.prop("TabSpaceVertical") or "40")),
        texture=custom.prop("Texture") or "",
        branches=branches,
    )


def _page(node: Node) -> Page:
    box = parse_tuple(node.prop("Pos-w-h"))
    return Page(
        name=node.value or node.prop("Name") or "",
        surface=node.prop("Surface") or "",
        x=box[0] if len(box) >= 4 else 0,
        y=box[1] if len(box) >= 4 else 0,
        w=box[2] if len(box) >= 4 else 800,
        h=box[3] if len(box) >= 4 else 600,
        gizmos=[_gizmo(item) for item in node.all("Gizmo")],
    )


def _layer(node: Node) -> Layer:
    navbar = None
    for gizmo in node.all("Gizmo"):
        if gizmo.value == "APP_NAVBAR_VERTICAL":
            navbar = _navbar(gizmo)
            break
    pages = {page.name: page for page in (_page(item) for item in node.all("Page"))}
    return Layer(
        name=node.prop("Name") or node.value or "",
        gizmos=[_gizmo(item) for item in node.all("Gizmo") if item.value != "APP_NAVBAR_VERTICAL"],
        pages=pages,
        navbar=navbar,
    )


def find_page(menu: MenuDefinition, page_name: str) -> tuple[str, Page] | None:
    for layer_name, layer in menu.layers.items():
        page = layer.pages.get(page_name)
        if page is not None:
            return layer_name, page
    return None
