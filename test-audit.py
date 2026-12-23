#!/usr/bin/env python3
"""Regression fixtures for corrupt and sparse ext2 images and archive input."""

import os
from pathlib import Path
import struct
import subprocess
import tempfile


EXE = str(Path("genext2fs").resolve())


def run(*args, input=None, ok=True):
    result = subprocess.run(args, input=input, stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE, timeout=60)
    if ok and result.returncode != 0:
        raise AssertionError((args, result.returncode, result.stderr.decode()))
    if not ok and result.returncode != 1:
        raise AssertionError((args, "expected clean rejection", result.returncode,
                              result.stderr.decode()))
    return result.stdout


def generate(*args, ok=True, input=None):
    return run(EXE, *map(str, args), ok=ok, input=input)


def debug(image, command, write=False):
    return run("debugfs", *( ["-w"] if write else []), "-R", command, image)


def check(image):
    run("e2fsck", "-fn", image)


def block_map(image, name):
    generate("-x", image, "-g", name, "out.img")
    return list(map(int, Path(name + ".blk").read_text().split(":")[1].split()))


def sparse_walk():
    Path("tree").mkdir()
    Path("tree/file").write_bytes(b"data" * (409600 // 4))
    generate("-B", 1024, "-b", 2000, "-N", 64, "-m", 0, "-f",
             "-d", "tree", "base.img")
    debug("base.img", "punch /file 12 267", write=True)
    check("base.img")
    blocks = block_map("base.img", "file")
    assert len(blocks) == 400
    assert blocks[12:268] == [0] * 256
    assert blocks[-1] == int(debug("base.img", "bmap /file 399")) == 416
    check("out.img")

    # Missing indirect subtrees, interior holes, and trailing holes at every
    # depth. debugfs creates the independent sparse reference image.
    positions = [0, 11, 13, 267, 269, 524, 65803, 65805, 66062, 131342]
    length = positions[-1] + 4
    with open("sparse", "wb") as source:
        for pos in positions:
            source.seek(pos * 1024)
            source.write(b"S" * 1024)
        source.truncate(length * 1024)
    debug("base.img", "write sparse /sparse", write=True)
    debug("base.img", "punch /sparse 12 267", write=True)
    debug("base.img", "punch /sparse 268 65803", write=True)
    positions = [p for p in positions if p < 12 or p > 65803]
    check("base.img")
    expected = [0] * length
    for pos in positions:
        expected[pos] = int(debug("base.img", f"bmap /sparse {pos}"))
        assert expected[pos] != 0
    assert block_map("base.img", "sparse") == expected
    check("out.img")

    # An external attribute cannot account for more sectors than i_blocks.
    debug("base.img", "set_inode_field /file file_acl 100", write=True)
    debug("base.img", "set_inode_field /file blocks 0", write=True)
    generate("-x", "base.img", "-g", "file", "bad.img", ok=False)


if __name__ == "__main__":
    for test in (sparse_walk,):
        print("Testing audit regression:", test.__name__, flush=True)
        previous = os.getcwd()
        with tempfile.TemporaryDirectory(prefix="genext2fs-audit-", dir=".") as work:
            os.chdir(work)
            try:
                test()
            finally:
                os.chdir(previous)
