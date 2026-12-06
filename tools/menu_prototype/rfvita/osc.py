# SPDX-License-Identifier: GPL-3.0-or-later
"""Brace-file reader for rFactor UI.OSC and the same syntax used by .scn files."""

from __future__ import annotations

from dataclasses import dataclass, field


@dataclass
class Node:
    key: str
    value: str | None = None
    children: list["Node"] = field(default_factory=list)

    def prop(self, key: str, default: str | None = None) -> str | None:
        for child in self.children:
            if child.key == key and child.value is not None and not child.children:
                return child.value
        return default

    def child(self, key: str) -> Node | None:
        for item in self.children:
            if item.key == key:
                return item
        return None

    def all(self, key: str) -> list[Node]:
        return [item for item in self.children if item.key == key]


class ParseError(Exception):
    pass


class _Cursor:
    def __init__(self, text: str) -> None:
        self.text = text
        self.n = len(text)
        self.i = 0

    def _skip(self) -> None:
        text, n = self.text, self.n
        i = self.i
        while i < n:
            ch = text[i]
            if ch in " \t\r\n":
                i += 1
                continue
            if ch == "/" and i + 1 < n and text[i + 1] == "/":
                i += 2
                while i < n and text[i] not in "\r\n":
                    i += 1
                continue
            break
        self.i = i

    def parse_list(self) -> list[Node]:
        nodes: list[Node] = []
        while True:
            self._skip()
            if self.i >= self.n or self.text[self.i] == "}":
                break
            nodes.append(self._parse_node())
        return nodes

    def _parse_node(self) -> Node:
        key = self._read_key()
        self._skip()
        value: str | None = None
        if self.i < self.n and self.text[self.i] == "=":
            self.i += 1
            value = self._read_value()
            self._skip()
        children: list[Node] = []
        if self.i < self.n and self.text[self.i] == "{":
            self.i += 1
            children = self.parse_list()
            self._skip()
            if self.i >= self.n or self.text[self.i] != "}":
                raise ParseError(f"missing closing brace after {key}")
            self.i += 1
        return Node(key, value, children)

    def _read_key(self) -> str:
        start = self.i
        text, n = self.text, self.n
        i = start
        while i < n:
            ch = text[i]
            if ch in "={}\r\n":
                break
            if ch == "/" and i + 1 < n and text[i + 1] == "/":
                break
            i += 1
        self.i = i
        key = text[start:i].strip()
        if not key:
            raise ParseError(f"expected a key at offset {start}")
        return key

    def _read_value(self) -> str:
        self._skip()
        text, n = self.text, self.n
        if self.i < n and text[self.i] == '"':
            self.i += 1
            start = self.i
            while self.i < n and text[self.i] != '"':
                self.i += 1
            value = text[start : self.i]
            if self.i < n and text[self.i] == '"':
                self.i += 1
            return value
        start = self.i
        while self.i < n and text[self.i] not in "\r\n":
            if text[self.i] == "/" and self.i + 1 < n and text[self.i + 1] == "/":
                break
            self.i += 1
        return text[start : self.i].strip()


def parse(text: str) -> list[Node]:
    cursor = _Cursor(text)
    nodes = cursor.parse_list()
    cursor._skip()
    if cursor.i < cursor.n and cursor.text[cursor.i] != "}":
        raise ParseError(f"trailing input at offset {cursor.i}")
    return nodes


def parse_tuple(value: str | None) -> tuple[int, ...]:
    if not value:
        return ()
    body = value.strip()
    if body.startswith("(") and body.endswith(")"):
        body = body[1:-1]
    if not body:
        return ()
    parts = []
    for piece in body.split(","):
        piece = piece.strip()
        if not piece:
            continue
        parts.append(int(float(piece)))
    return tuple(parts)
