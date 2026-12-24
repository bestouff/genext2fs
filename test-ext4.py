#!/usr/bin/env python3
"""Bounded fresh-image ext4 interoperability tests (no mount required)."""

import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tarfile
import tempfile


EXE = str(Path("genext2fs").resolve())


def run(*args, ok=True):
    result = subprocess.run(list(map(str, args)), stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE, timeout=90)
    if result.returncode != (0 if ok else 1):
        raise AssertionError((args, result.returncode, result.stdout.decode(),
                              result.stderr.decode()))
    return result.stdout


def debug(image, command):
    return run("debugfs", "-R", command, image)


class Image:
    """Independent little-endian decoder for the emitted extent subset."""

    def __init__(self, path):
        self.data = Path(path).read_bytes()
        self.bs = 1024 << self.u32(1024 + 24)
        self.ipg = self.u32(1024 + 40)
        self.stride = struct.unpack_from("<H", self.data, 1024 + 88)[0]
        assert self.stride == 256
        assert self.ipg % 8 == 0
        assert self.u32(1024 + 100) & 0x40  # EXTRA_ISIZE
        assert struct.unpack_from("<HH", self.data, 1024 + 0x15c) == (32, 32)
        assert self.u32(1024 + 96) == 0x42  # FILETYPE | EXTENTS only

    def u32(self, offset):
        return struct.unpack_from("<I", self.data, offset)[0]

    def inode(self, number):
        group, index = divmod(number - 1, self.ipg)
        gd = (2 if self.bs == 1024 else 1) * self.bs + group * 32
        offset = self.u32(gd + 8) * self.bs + index * self.stride
        record = self.data[offset:offset + self.stride]
        assert struct.unpack_from("<H", record, 128)[0] == 32
        assert record[160:] == bytes(96)
        return record

    def tree(self, root):
        magic, count, capacity, depth, generation = struct.unpack_from("<HHHHI", root)
        assert magic == 0xf30a and count <= capacity and depth <= 5
        assert capacity == (4 if len(root) == 60 else (self.bs - 12) // 12)
        runs, nodes = [], 0
        previous = -1
        for i in range(count):
            entry = 12 + i * 12
            logical = struct.unpack_from("<I", root, entry)[0]
            assert logical > previous
            previous = logical
            if depth:
                physical, high = struct.unpack_from("<IH", root, entry + 4)
                assert high == 0
                child = self.data[physical * self.bs:(physical + 1) * self.bs]
                assert struct.unpack_from("<H", child, 6)[0] == depth - 1
                children, descendants = self.tree(child)
                assert children[0][0] == logical
                runs += children
                nodes += 1 + descendants
            else:
                length, high, physical = struct.unpack_from("<HHI", root, entry + 4)
                assert 1 <= length <= 32768 and high == 0
                runs.append((logical, length, physical))
        return runs, nodes


def ino(image, name):
    return int(re.search(rb"Inode:\s+(\d+)", debug(image, "stat /" + name))[1])


def fixture(bs):
    Path("tree/empty-dir").mkdir(parents=True)
    Path("tree/empty").touch()
    Path("tree/packed").write_bytes(b"packed data!" * (bs * 40 // 12))
    os.link("tree/packed", "tree/hardlink")
    os.symlink("packed", "tree/fast")
    os.symlink("a" * 80, "tree/slow")
    capacity = (bs - 12) // 12
    # More than four full leaves force depth 2 even at 4 KiB. Leading,
    # alternating interior and trailing holes preserve logical positions.
    with open("tree/fragmented", "wb") as source:
        for i in range(4 * capacity + 8):
            source.seek((2 * i + 1) * bs)
            source.write(bytes([i % 251 + 1]) * bs)
        source.truncate((2 * (4 * capacity + 8) + 2) * bs)
    Path("tree/all-holes").write_bytes(bytes(7 * bs + 13))
    xattrs = False
    if hasattr(os, "setxattr"):
        try:
            os.setxattr("tree/fragmented", "user.ext4-test", b"extent attributes")
            xattrs = True
        except OSError:
            pass
    Path("devices").write_text("/device c 600 0 0 1 3 0 0 -\n/fifo p 600 0 0 0 0 0 0 -\n")
    return xattrs


def verify(image, bs, xattrs):
    run("e2fsck", "-fn", image)
    features = run("dumpe2fs", "-h", image)
    assert b"extent" in features and b"filetype" in features
    disk = Image(image)
    assert disk.bs == bs
    for name in ("packed", "fragmented", "empty", "all-holes"):
        output = "readback-" + name
        debug(image, f"dump /{name} {output}")
        assert Path(output).read_bytes() == Path("tree", name).read_bytes()
        node = disk.inode(ino(image, name))
        assert struct.unpack_from("<I", node, 32)[0] & 0x80000
        runs, nodes = disk.tree(node[40:100])
        acl = struct.unpack_from("<I", node, 104)[0]
        sectors = struct.unpack_from("<I", node, 28)[0]
        assert sectors == (sum(r[1] for r in runs) + nodes + bool(acl)) * (bs // 512)
        if name == "fragmented":
            assert struct.unpack_from("<H", node, 46)[0] >= 2
            assert len(runs) == 4 * ((bs - 12) // 12) + 8
            assert all(length == 1 and logical % 2 for logical, length, physical in runs)
            if xattrs:
                assert acl and b"extent attributes" in debug(image, "ea_list /fragmented")
    for name in ("", "empty-dir"):
        node = disk.inode(2 if not name else ino(image, name))
        assert struct.unpack_from("<I", node, 32)[0] & 0x80000
        disk.tree(node[40:100])
    for name in ("fast", "slow", "device", "fifo"):
        node = disk.inode(ino(image, name))
        assert not struct.unpack_from("<I", node, 32)[0] & 0x80000
    for number in (7, 8):
        assert not struct.unpack_from("<I", disk.inode(number), 32)[0] & 0x80000
    assert ino(image, "packed") == ino(image, "hardlink")


def test_block_size(bs):
    xattrs = fixture(bs)
    options = ["--ext4", "-B", bs, "-t", 1234567890, "-z", "-F", "-X",
               "-J", 1024, "-R", 2, "-N", 64, "-i", 8192, "-r", "5%",
               "-d", "tree", "-D", "devices"]
    run(EXE, *options, "-v", "-g", "fragmented", "dir.img")
    verify("dir.img", bs, xattrs)
    blocks = Path("fragmented.blk").read_text().split(":")[1].split()
    assert int(blocks[0]) == int(blocks[-1]) == 0
    run(EXE, *options, "repeat.img")
    assert Path("dir.img").read_bytes() == Path("repeat.img").read_bytes()
    with tarfile.open("input.tar", "w", format=tarfile.GNU_FORMAT) as archive:
        for path in sorted(Path("tree").iterdir()):
            archive.add(path, arcname=path.name)
    run(EXE, "-4", "-B", bs, "-t", 1234567890, "-z", "-a", "input.tar",
        "-D", "devices", "tar.img")
    verify("tar.img", bs, False)
    run(EXE, "-4", "-B", bs, "-j", "-m", 0, "-f", "default-journal.img")
    run("e2fsck", "-fn", "default-journal.img")
    assert b"has_journal" in run("dumpe2fs", "-h", "default-journal.img")
    for inodes in (17, 9001):
        run(EXE, "-4", "-B", bs, "-N", inodes, "-m", 0, "-f", "inode-geometry.img")
        run("e2fsck", "-fn", "inode-geometry.img")
        disk = Image("inode-geometry.img")
        assert disk.u32(1024) >= inodes
        for number in range(1, 11):
            disk.inode(number)
    # Loading remains deliberately separate from creation. Rejections must
    # preserve the destination, including when -x's input does not exist.
    Path("untouched").write_bytes(b"keep me")
    run(EXE, "-4", "-x", "missing.img", "untouched", ok=False)
    assert Path("untouched").read_bytes() == b"keep me"
    run(EXE, "-x", "dir.img", "untouched", ok=False)
    assert Path("untouched").read_bytes() == b"keep me"


def test_group_boundaries():
    Path("groups").mkdir()
    with open("groups/large", "wb") as source:
        for i in range(9000):
            source.write(bytes([i % 251 + 1]) * 1024)
    for sizing in ([], ["-b", 20000]):
        run(EXE, "-4", "-B", 1024, "-m", 0, "-f", "-j", "-R", 2,
            "-N", 128, "-d", "groups", *sizing, "groups.img")
        run("e2fsck", "-fn", "groups.img")
        disk = Image("groups.img")
        assert disk.u32(1024 + 4) > disk.u32(1024 + 32)
        node = disk.inode(ino("groups.img", "large"))
        runs, nodes = disk.tree(node[40:100])
        assert len(runs) > 1 and sum(r[1] for r in runs) == 9000
        assert struct.unpack_from("<I", node, 28)[0] == (9000 + nodes) * 2
        debug("groups.img", "dump /large groups-readback")
        assert Path("groups-readback").read_bytes() == Path("groups/large").read_bytes()


if __name__ == "__main__":
    if not all(shutil.which(tool) for tool in ("e2fsck", "dumpe2fs", "debugfs")):
        print("Skipping ext4 interoperability tests: e2fsprogs tools unavailable")
    else:
        with tempfile.TemporaryDirectory(prefix="genext2fs-ext4-") as temporary:
            original = Path.cwd()
            try:
                for blocksize in (1024, 2048, 4096):
                    directory = Path(temporary, str(blocksize))
                    directory.mkdir()
                    os.chdir(directory)
                    test_block_size(blocksize)
                test_group_boundaries()
            finally:
                os.chdir(original)
        print("Ext4 fresh-image interoperability tests passed")
