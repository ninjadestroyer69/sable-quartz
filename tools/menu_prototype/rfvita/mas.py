# SPDX-License-Identifier: GPL-3.0-or-later
"""Reader for gMotor MAS 2 archives shipped with rFactor.

Directory entries are 256-byte records. Payloads are zlib streams stored
back-to-back. The compressed block starts four bytes before the end of the
directory, which is where the first zlib header sits in these archives.
"""

from __future__ import annotations

import struct
import zlib
from pathlib import Path


RECORD = 0x100
NAME_OFFSET = 0x20


class MasError(Exception):
    pass


def read_mas(path: Path) -> dict[str, bytes]:
    data = path.read_bytes()
    if len(data) < NAME_OFFSET + RECORD:
        raise MasError(f"{path} is too small to be a MAS archive")

    count = struct.unpack_from("<I", data, 20)[0]
    directory_end = NAME_OFFSET + count * RECORD
    if count <= 0 or directory_end > len(data):
        raise MasError(f"{path} has an invalid file count ({count})")

    entries: list[tuple[str, int]] = []
    for index in range(count):
        record = data[NAME_OFFSET + index * RECORD : NAME_OFFSET + (index + 1) * RECORD]
        raw_name = record.split(b"\x00", 1)[0]
        try:
            name = raw_name.decode("latin1")
        except UnicodeError:
            continue
        if not name:
            continue
        compressed = struct.unpack_from("<I", record, 0xF4)[0]
        entries.append((name, compressed))

    cursor = directory_end - 4
    if data[cursor : cursor + 2] not in (b"\x78\x9c", b"\x78\xda", b"\x78\x01"):
        found = data.find(b"\x78\x9c", directory_end - 16, directory_end + 16)
        if found < 0:
            raise MasError(f"{path} payload is not a zlib stream")
        cursor = found

    files: dict[str, bytes] = {}
    for name, compressed in entries:
        block = data[cursor : cursor + compressed]
        cursor += compressed
        try:
            files[name.lower()] = zlib.decompress(block)
        except zlib.error:
            files[name.lower()] = block
    return files


class ContentLibrary:
    """Case-insensitive lookup across loose files and MAS archives."""

    def __init__(self) -> None:
        self._files: dict[str, bytes] = {}
        self.archives: list[str] = []

    def add_mas(self, path: Path) -> int:
        packed = read_mas(path)
        self._files.update(packed)
        self.archives.append(path.name)
        return len(packed)

    def add_tree(self, folder: Path) -> None:
        if not folder.is_dir():
            return
        for path in folder.rglob("*"):
            if path.is_file() and path.suffix.lower() != ".mas":
                key = str(path.relative_to(folder)).replace("\\", "/").lower()
                self._files.setdefault(key, path.read_bytes())
                self._files.setdefault(path.name.lower(), path.read_bytes())

    def get(self, name: str) -> bytes | None:
        if not name:
            return None
        key = name.replace("\\", "/").lower()
        if key in self._files:
            return self._files[key]
        base = key.rsplit("/", 1)[-1]
        return self._files.get(base)

    def __contains__(self, name: str) -> bool:
        return self.get(name) is not None

    def __len__(self) -> int:
        return len(self._files)
