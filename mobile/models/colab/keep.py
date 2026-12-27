"""Safe storage in Google Drive: a stop in the middle of writing never costs the last good copy.

Every name has two files that are written in turn, always over the old content. Replaced or deleted files would fill the bin
of Drive, which counts against its space. A checksum tells whether a file is complete.
"""
import hashlib
import io
import os
import struct

import torch

MARK = b'MILES-1\n'
HEAD = struct.Struct('<8s32sQQ')                              # mark, checksum, number of the copy, length


class Keeper:
    def __init__(self, folder):
        self.folder, self.last = folder, {}
        os.makedirs(folder, exist_ok=True)

    def _files(self, name):
        return [f'{self.folder}/{name}.{k}' for k in 'ab']

    @staticmethod
    def _read(path):
        """(number, content) or None if the file is missing, damaged or half written."""
        try:
            with open(path, 'rb') as f:
                mark, checksum, number, length = HEAD.unpack(f.read(HEAD.size))
                data = f.read(length)
        except (OSError, struct.error):
            return None
        good = mark == MARK and len(data) == length and hashlib.sha256(data).digest() == checksum
        return (number, data) if good else None

    @staticmethod
    def _number(path):
        """What stands at the beginning of the file, without reading the rest."""
        try:
            with open(path, 'rb') as f:
                return HEAD.unpack(f.read(HEAD.size))[2]
        except (OSError, struct.error):
            return 0

    def write(self, name, data):
        files = self._files(name)
        if name not in self.last or self.last[name][2] != [self._number(p) for p in files]:      # the first time, or another session has written since
            numbers = [c[0] if c else 0 for c in map(self._read, files)]
            self.last[name] = max(numbers), numbers.index(max(numbers)), None
        number, side, _ = self.last[name]
        number, side = number + 1, 1 - side                   # the newest good copy is never touched
        path = files[side]
        with open(path, 'r+b' if os.path.exists(path) else 'wb') as f:
            f.write(HEAD.pack(MARK, hashlib.sha256(data).digest(), number, len(data)))
            f.write(data)
            f.truncate()
            f.flush()
            os.fsync(f.fileno())
        self.last[name] = number, side, [self._number(p) for p in files]

    def read(self, name):
        copies = [c for c in map(self._read, self._files(name)) if c]
        return max(copies)[1] if copies else None

    def save(self, name, value):
        out = io.BytesIO()
        torch.save(value, out)
        self.write(name, out.getvalue())

    def load(self, name):
        data = self.read(name)
        return None if data is None else torch.load(io.BytesIO(data), map_location='cpu', weights_only=True)

    def clear(self, name):
        """Gives the space back; the files stay, empty."""
        for p in self._files(name):
            if os.path.exists(p):
                os.truncate(p, 0)
        self.last.pop(name, None)
