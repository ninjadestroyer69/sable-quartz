# SPDX-License-Identifier: GPL-3.0-or-later
"""Desktop preview of the rFactor menu, fed by a local install."""

from __future__ import annotations

import argparse
import os
import sys
from pathlib import Path

from .draw import MenuRenderer
from .images import encode_png
from .mas import ContentLibrary
from .menu import Gizmo, MenuDefinition, Tab, find_page, load_menu


def load_install(root: Path) -> tuple[MenuDefinition, ContentLibrary]:
    osc_path = root / "UIData" / "UI.OSC"
    if not osc_path.is_file():
        raise FileNotFoundError(f"UI.OSC introuvable dans {root}")
    menu = load_menu(osc_path.read_text(encoding="latin1"))
    library = ContentLibrary()
    ui = root / "UIData"
    for name in menu.source_mas:
        path = _find_file(ui, name)
        if path is None:
            continue
        library.add_mas(path)
    return menu, library


def _find_file(folder: Path, name: str) -> Path | None:
    direct = folder / name
    if direct.is_file():
        return direct
    target = name.lower()
    for path in folder.iterdir():
        if path.is_file() and path.name.lower() == target:
            return path
    return None


class MenuApp:
    def __init__(self, menu: MenuDefinition, library: ContentLibrary) -> None:
        self.menu = menu
        self.renderer = MenuRenderer(menu, library)
        located = find_page(menu, menu.start_page)
        if located is None:
            self.layer = "MAIN"
            self.page = menu.start_page
        else:
            self.layer, page = located
            self.page = page.name
        self.branch: int | None = None
        self.hover: tuple[int, int] | None = None
        self.status = ""

    def activate(self, target) -> None:
        if isinstance(target, Tab):
            if target.do_page:
                self._goto(target.do_page)
            elif target.run_code:
                self.status = target.run_code
            return
        if not isinstance(target, Gizmo):
            return
        branch = target.menu_branch
        if branch is not None:
            self.branch = None if self.branch == branch else branch
            self.status = ""
            return
        if target.do_pages:
            for name in reversed(target.do_pages):
                if name == "EXIT GAME" and find_page(self.menu, name) is None:
                    self.status = "EXIT GAME"
                    return
                if find_page(self.menu, name) is not None:
                    self._goto(name)
                    return
            self.status = target.do_pages[-1]
            return
        if target.run_codes:
            self.status = target.run_codes[-1]

    def _goto(self, page_name: str) -> None:
        located = find_page(self.menu, page_name)
        if located is None:
            self.status = page_name
            return
        self.layer, page = located
        self.page = page.name
        self.status = ""

    def render(self):
        frame = self.renderer.render(self.layer, self.page, self.branch, self.hover)
        if self.status:
            frame.text(self.status, 190, 578, (255, 170, 40), 1)
        return frame


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Affiche le menu rFactor depuis une installation locale.")
    parser.add_argument("--root", type=Path, default=Path(os.environ.get("RFACTOR_ROOT", ".")),
                        help="rFactor 1 installation (default: RFACTOR_ROOT)")
    parser.add_argument("--preview", type=Path, default=None, help="Ecrit un PNG et quitte.")
    parser.add_argument("--page", default=None)
    parser.add_argument("--branch", type=int, default=0)
    args = parser.parse_args(argv)

    menu, library = load_install(args.root)
    app = MenuApp(menu, library)
    if args.page:
        app._goto(args.page)
    if args.branch:
        app.branch = args.branch

    if args.preview is not None:
        png = encode_png(app.render().image())
        args.preview.parent.mkdir(parents=True, exist_ok=True)
        args.preview.write_bytes(png)
        print(f"page={app.page} layer={app.layer} archives={len(library.archives)} files={len(library)}")
        if app.renderer.missing:
            print("missing", ", ".join(sorted(app.renderer.missing)[:12]))
        return 0

    import tkinter as tk

    root = tk.Tk()
    root.title(f"rFactor — {app.page}")
    photo_holder: dict[str, tk.PhotoImage] = {}
    label = tk.Label(root, borderwidth=0)
    label.pack()

    def redraw() -> None:
        png = encode_png(app.render().image())
        photo_holder["img"] = tk.PhotoImage(data=png)
        label.configure(image=photo_holder["img"])
        root.title(f"rFactor — {app.layer} / {app.page}")

    def on_move(event) -> None:
        previous = app.hover
        app.hover = (event.x, event.y)
        before = app.renderer.hit(app.layer, app.page, app.branch, previous[0], previous[1]) if previous else None
        after = app.renderer.hit(app.layer, app.page, app.branch, event.x, event.y)
        if before is not after:
            redraw()

    def on_click(event) -> None:
        target = app.renderer.hit(app.layer, app.page, app.branch, event.x, event.y)
        if target is None:
            return
        app.activate(target)
        if app.status == "EXIT GAME":
            root.destroy()
            return
        redraw()

    def on_leave(_event) -> None:
        app.hover = None
        redraw()

    label.bind("<Motion>", on_move)
    label.bind("<Button-1>", on_click)
    label.bind("<Leave>", on_leave)
    root.bind("<Escape>", lambda _e: (app._goto(menu.start_page), setattr(app, "branch", None), redraw()))
    redraw()
    root.mainloop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
