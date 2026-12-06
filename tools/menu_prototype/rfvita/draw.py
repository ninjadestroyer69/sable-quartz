# SPDX-License-Identifier: GPL-3.0-or-later
"""Draw an 800x600 rFactor menu frame from parsed UI data and MAS images."""

from __future__ import annotations

from .images import Image, decode_image
from .mas import ContentLibrary
from .menu import Gizmo, MenuDefinition, Page

SCREEN_W = 800
SCREEN_H = 600

# 5x7 glyphs, public-domain style, rows stored as 5-bit patterns.
_GLYPHS = {
    " ": [0, 0, 0, 0, 0, 0, 0],
    "A": [14, 17, 17, 31, 17, 17, 17],
    "B": [30, 17, 17, 30, 17, 17, 30],
    "C": [14, 17, 16, 16, 16, 17, 14],
    "D": [30, 17, 17, 17, 17, 17, 30],
    "E": [31, 16, 16, 30, 16, 16, 31],
    "F": [31, 16, 16, 30, 16, 16, 16],
    "G": [14, 17, 16, 23, 17, 17, 14],
    "H": [17, 17, 17, 31, 17, 17, 17],
    "I": [14, 4, 4, 4, 4, 4, 14],
    "J": [7, 2, 2, 2, 2, 18, 12],
    "K": [17, 18, 20, 24, 20, 18, 17],
    "L": [16, 16, 16, 16, 16, 16, 31],
    "M": [17, 27, 21, 21, 17, 17, 17],
    "N": [17, 25, 21, 19, 17, 17, 17],
    "O": [14, 17, 17, 17, 17, 17, 14],
    "P": [30, 17, 17, 30, 16, 16, 16],
    "Q": [14, 17, 17, 17, 21, 18, 13],
    "R": [30, 17, 17, 30, 20, 18, 17],
    "S": [14, 17, 16, 14, 1, 17, 14],
    "T": [31, 4, 4, 4, 4, 4, 4],
    "U": [17, 17, 17, 17, 17, 17, 14],
    "V": [17, 17, 17, 17, 17, 10, 4],
    "W": [17, 17, 17, 21, 21, 21, 10],
    "X": [17, 17, 10, 4, 10, 17, 17],
    "Y": [17, 17, 10, 4, 4, 4, 4],
    "Z": [31, 1, 2, 4, 8, 16, 31],
    "0": [14, 17, 19, 21, 25, 17, 14],
    "1": [4, 12, 4, 4, 4, 4, 14],
    "2": [14, 17, 1, 6, 8, 16, 31],
    "3": [30, 1, 1, 14, 1, 1, 30],
    "4": [2, 6, 10, 18, 31, 2, 2],
    "5": [31, 16, 30, 1, 1, 17, 14],
    "6": [6, 8, 16, 30, 17, 17, 14],
    "7": [31, 1, 2, 4, 8, 8, 8],
    "8": [14, 17, 17, 14, 17, 17, 14],
    "9": [14, 17, 17, 15, 1, 2, 12],
    ":": [0, 4, 4, 0, 4, 4, 0],
    ".": [0, 0, 0, 0, 0, 12, 12],
    "-": [0, 0, 0, 31, 0, 0, 0],
    "/": [1, 2, 4, 4, 4, 8, 16],
}


class FrameBuffer:
    def __init__(self, width: int = SCREEN_W, height: int = SCREEN_H) -> None:
        self.width = width
        self.height = height
        self.pixels = bytearray(width * height * 4)
        self.pixels[:] = b"\x00\x00\x00\xff" * (width * height)

    def image(self) -> Image:
        return Image(self.width, self.height, bytes(self.pixels))

    def blit(self, image: Image, x: int, y: int, w: int | None = None, h: int | None = None) -> None:
        if image.width <= 0 or image.height <= 0:
            return
        w = image.width if w is None else w
        h = image.height if h is None else h
        opaque = _is_opaque(image)
        if w == image.width and h == image.height:
            self._blit_direct(image, x, y, opaque)
            return
        self._blit_scaled(image, x, y, w, h, opaque)

    def _blit_direct(self, image: Image, x: int, y: int, opaque: bool) -> None:
        src_w, src_h = image.width, image.height
        x0 = max(0, x)
        y0 = max(0, y)
        x1 = min(self.width, x + src_w)
        y1 = min(self.height, y + src_h)
        if x0 >= x1 or y0 >= y1:
            return
        dst = self.pixels
        src = image.rgba
        dw, sw = self.width, src_w
        for row in range(y0, y1):
            sy = row - y
            sx0 = x0 - x
            d = (row * dw + x0) * 4
            s = (sy * sw + sx0) * 4
            span = x1 - x0
            if opaque:
                dst[d : d + span * 4] = src[s : s + span * 4]
                continue
            for col in range(span):
                si = s + col * 4
                a = src[si + 3]
                if a == 0:
                    continue
                di = d + col * 4
                if a == 255:
                    dst[di : di + 4] = src[si : si + 4]
                    continue
                inv = 255 - a
                dst[di] = (src[si] * a + dst[di] * inv) // 255
                dst[di + 1] = (src[si + 1] * a + dst[di + 1] * inv) // 255
                dst[di + 2] = (src[si + 2] * a + dst[di + 2] * inv) // 255
                dst[di + 3] = 255

    def _blit_scaled(self, image: Image, x: int, y: int, w: int, h: int, opaque: bool) -> None:
        for dy in range(h):
            py = y + dy
            if py < 0 or py >= self.height:
                continue
            sy = min(image.height - 1, dy * image.height // h)
            for dx in range(w):
                px = x + dx
                if px < 0 or px >= self.width:
                    continue
                sx = min(image.width - 1, dx * image.width // w)
                si = (sy * image.width + sx) * 4
                r, g, b, a = image.rgba[si : si + 4]
                if a == 0:
                    continue
                di = (py * self.width + px) * 4
                if opaque or a == 255:
                    self.pixels[di : di + 4] = bytes((r, g, b, 255))
                else:
                    inv = 255 - a
                    self.pixels[di] = (r * a + self.pixels[di] * inv) // 255
                    self.pixels[di + 1] = (g * a + self.pixels[di + 1] * inv) // 255
                    self.pixels[di + 2] = (b * a + self.pixels[di + 2] * inv) // 255
                    self.pixels[di + 3] = 255

    def fill_rect(self, x: int, y: int, w: int, h: int, color: tuple[int, int, int, int]) -> None:
        x0 = max(0, x)
        y0 = max(0, y)
        x1 = min(self.width, x + w)
        y1 = min(self.height, y + h)
        pixel = bytes(color)
        for row in range(y0, y1):
            d = (row * self.width + x0) * 4
            span = (x1 - x0) * 4
            self.pixels[d : d + span] = pixel * (x1 - x0)

    def text(self, value: str, x: int, y: int, color: tuple[int, int, int], scale: int = 1) -> None:
        cursor = x
        glyph_w = 6 * scale
        for ch in value.upper():
            rows = _GLYPHS.get(ch, _GLYPHS.get(" ", [0] * 7))
            for ry, bits in enumerate(rows):
                for rx in range(5):
                    if bits & (1 << (4 - rx)):
                        self.fill_rect(cursor + rx * scale, y + ry * scale, scale, scale, (*color, 255))
            cursor += glyph_w


def _is_opaque(image: Image) -> bool:
    alphas = image.rgba[3::4]
    if not alphas:
        return True
    step = max(1, len(alphas) // 128)
    return all(alphas[i] == 255 for i in range(0, len(alphas), step))


class MenuRenderer:
    def __init__(self, menu: MenuDefinition, library: ContentLibrary) -> None:
        self.menu = menu
        self.library = library
        self.cache: dict[str, Image | None] = {}
        self.missing: set[str] = set()

    def surface(self, name: str) -> Image | None:
        key = name.lower()
        if key in self.cache:
            return self.cache[key]
        data = self.library.get(name)
        image = None
        if data is not None:
            try:
                image = decode_image(name, data)
            except ValueError:
                image = None
        if image is None and name:
            self.missing.add(name)
        self.cache[key] = image
        return image

    def render(self, layer_name: str, page_name: str, branch: int | None, hover: tuple[int, int] | None = None) -> FrameBuffer:
        frame = FrameBuffer()
        layer = self.menu.layers.get(layer_name)
        if layer is None:
            frame.text("MISSING LAYER", 24, 24, (255, 80, 40), 2)
            return frame
        page = layer.pages.get(page_name)
        if page is not None:
            self._draw_page_background(frame, page)
            for gizmo in page.gizmos:
                self._draw_gizmo(frame, gizmo, hover, selected=False)
        for gizmo in layer.gizmos:
            selected = gizmo.menu_branch is not None and gizmo.menu_branch == branch
            self._draw_gizmo(frame, gizmo, hover, selected)
        if branch and layer.navbar is not None:
            self._draw_tabs(frame, layer, branch, hover)
        return frame

    def hit(self, layer_name: str, page_name: str, branch: int | None, x: int, y: int) -> object | None:
        layer = self.menu.layers.get(layer_name)
        if layer is None:
            return None
        if branch and layer.navbar is not None:
            tabs = self._tab_boxes(layer, branch)
            for tab, box in reversed(tabs):
                if _inside(x, y, box):
                    return tab
        page = layer.pages.get(page_name)
        gizmos: list[Gizmo] = []
        if page is not None:
            gizmos.extend(page.gizmos)
        gizmos.extend(layer.gizmos)
        for gizmo in reversed(gizmos):
            box = self._box(gizmo)
            if _inside(x, y, box) and (gizmo.do_pages or gizmo.run_codes):
                return gizmo
        return None

    def _draw_page_background(self, frame: FrameBuffer, page: Page) -> None:
        image = self.surface(page.surface) if page.surface else None
        if image is not None:
            frame.blit(image, page.x, page.y, page.w or image.width, page.h or image.height)

    def _draw_gizmo(self, frame: FrameBuffer, gizmo: Gizmo, hover: tuple[int, int] | None, selected: bool) -> None:
        if gizmo.kind in {
            "GENERIC_TOOLTIPGIZMO",
            "APP_PICTURE_TEAMTHEMEMAINBINK",
            "APP_TEXTVALUE_GAMEMESSAGE",
        }:
            return
        attr = self.menu.attributes.get(gizmo.attribute)
        box = self._box(gizmo)
        image = None
        if attr is not None and attr.frames:
            index = 0
            if selected and len(attr.frames) > 2:
                index = 2
            elif hover is not None and _inside(hover[0], hover[1], box) and len(attr.frames) > 1:
                index = 1
            frame_info = attr.frames[index]
            image = self.surface(frame_info.surface)
            if image is not None:
                frame.blit(image, box[0] + frame_info.x, box[1] + frame_info.y, frame_info.w, frame_info.h)
        surface_name = ""
        if attr is not None and attr.frames:
            surface_name = attr.frames[0].surface
        if _wants_caption(gizmo, surface_name):
            self._draw_caption(frame, gizmo, box)

    def _draw_caption(self, frame: FrameBuffer, gizmo: Gizmo, box: tuple[int, int, int, int]) -> None:
        label = gizmo.caption.rstrip()
        if not label.strip():
            return
        color = (20, 20, 20) if "black" in gizmo.attribute.lower() else (255, 236, 210)
        if "orange" in gizmo.attribute.lower():
            color = (255, 140, 20)
        scale = 1
        text_w = len(label.strip()) * 6 * scale
        x, y, w, h = box
        if gizmo.caption_align == "c":
            tx = x + max(0, (w - text_w) // 2)
        elif gizmo.caption_align == "r":
            tx = x + max(0, w - text_w - 4)
        else:
            tx = x + 6
        ty = y + max(2, (h - 7) // 2)
        frame.text(label.strip(), tx, ty, color, scale)

    def _box(self, gizmo: Gizmo) -> tuple[int, int, int, int]:
        attr = self.menu.attributes.get(gizmo.attribute)
        w = gizmo.w or (attr.width if attr else 0) or (attr.frames[0].w if attr and attr.frames else 0)
        h = gizmo.h or (attr.height if attr else 0) or (attr.frames[0].h if attr and attr.frames else 0)
        return gizmo.x, gizmo.y, w, h

    def _tab_boxes(self, layer, branch: int) -> list[tuple[object, tuple[int, int, int, int]]]:
        navbar = layer.navbar
        tabs = navbar.branches.get(branch, [])
        anchor = _branch_anchor(layer, branch)
        boxes = []
        y = anchor[1] + 4
        x = 168
        for tab in tabs:
            boxes.append((tab, (x, y, navbar.tab_width, navbar.tab_height)))
            y += navbar.tab_gap
        return boxes

    def _draw_tabs(self, frame: FrameBuffer, layer, branch: int, hover: tuple[int, int] | None) -> None:
        navbar = layer.navbar
        texture = self.surface(navbar.texture) if navbar and navbar.texture else None
        for tab, box in self._tab_boxes(layer, branch):
            x, y, w, h = box
            hot = hover is not None and _inside(hover[0], hover[1], box)
            if texture is not None:
                frame.blit(texture, x, y, w, h)
            else:
                frame.fill_rect(x, y, w, h, (20, 20, 20, 220))
            color = (255, 170, 40) if hot else (255, 255, 255)
            frame.text(tab.label, x + 8, y + 11, color, 1)


def _branch_anchor(layer, branch: int) -> tuple[int, int]:
    for gizmo in layer.gizmos:
        if gizmo.menu_branch == branch:
            return gizmo.x, gizmo.y
    return 0, 150 + (branch - 1) * 70


def _inside(x: int, y: int, box: tuple[int, int, int, int]) -> bool:
    bx, by, bw, bh = box
    return bw > 0 and bh > 0 and bx <= x < bx + bw and by <= y < by + bh


def _wants_caption(gizmo: Gizmo, surface_name: str) -> bool:
    if not gizmo.caption or gizmo.caption.lower().endswith((".tga", ".bmp", ".bik", ".scn", ".dds")):
        return False
    folded = "".join(ch for ch in surface_name.lower() if ch.isalpha())
    label = "".join(ch for ch in gizmo.caption.lower() if ch.isalpha())
    if label and label in folded:
        return False
    kind = gizmo.kind.upper()
    if "TEXT" in kind:
        return True
    if "BUTTON" in kind and gizmo.menu_branch is None:
        return True
    return False
