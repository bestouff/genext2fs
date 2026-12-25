#!/usr/bin/env python3
"""Regression fixtures for corrupt and sparse ext2 images and archive input."""

import os
import io
from pathlib import Path
import struct
import subprocess
import tempfile
import tarfile
import shutil
import re
from test_timestamp_support import set_host_timestamp


EXE = str(Path("genext2fs").resolve())


def run(*args, input=None, ok=True, error=None):
    result = subprocess.run(args, input=input, stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE, timeout=60)
    for diagnostic in (b"ERROR: AddressSanitizer", b"runtime error:",
                       b"UndefinedBehaviorSanitizer", b"ERROR: LeakSanitizer"):
        if diagnostic in result.stderr:
            raise AssertionError((args, result.stderr.decode()))
    if ok and result.returncode != 0:
        raise AssertionError((args, result.returncode, result.stderr.decode()))
    if not ok and result.returncode != 1:
        raise AssertionError((args, "expected clean rejection", result.returncode,
                              result.stderr.decode()))
    if error is not None and error not in result.stderr:
        raise AssertionError((args, "missing diagnostic", error, result.stderr.decode()))
    return result.stdout


def generate(*args, ok=True, input=None, error=None):
    return run(EXE, *map(str, args), ok=ok, input=input, error=error)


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


def large_file_import():
    Path("tree").mkdir()
    generate("-b", 64, "-N", 32, "-m", 0, "-f", "base.img")
    for size in (1 << 31, (1 << 32) + 1):
        with open("tree/large", "wb") as source:
            source.truncate(size)
        # A tiny starting image avoids copying gigabytes. The file must be
        # imported until space runs out, not skipped after ftell() overflows.
        generate("-x", "base.img", "-d", "tree", "out.img", ok=False,
                 error=b"couldn't allocate a block")


def future_timestamp():
    Path("tree").mkdir()
    future = Path("tree/future")
    future.write_text("future data\n")
    if not set_host_timestamp(future, 0x80000000 * 10**9, "ext2 future host import"):
        return
    generate("-b", 64, "-N", 32, "-m", 0, "-f",
             "-d", "tree", "out.img")
    stat = debug("out.img", "stat /future")
    assert b"Size: 12" in stat
    # Some debugfs builds show this timestamp as 1901 with signed time_t.
    assert re.search(rb"mtime: 0x80000000\b", stat)
    check("out.img")


def large_image():
    # Use the largest block size to keep this sparse fixture small on disk.
    # The backup superblock lies beyond the signed 32-bit byte offset range.
    generate("-B", 4096, "-b", 786432, "-N", 32, "-m", 0, "-f", "out.img")
    assert Path("out.img").stat().st_size == 786432 * 4096
    image = Path("out.img")
    with image.open("rb") as source:
        source.seek(8192 * 4096 + 56)
        assert source.read(2) == b"\x53\xef"
    check("out.img")


def geometry():
    # These requests cannot hold their inode tables and reserved GDT blocks.
    # Previously they failed internally or silently grew past the requested size.
    for blocks, inodes in [(18000, 131072), (12000, 81921)]:
        generate("-b", blocks, "-N", inodes, "-R", 256, "-m", 0,
                 "-f", "bad.img", ok=False)
    generate("-b", 2147483520, "-N", 2147483520, "-m", 0,
             "bad.img", ok=False)
    for blocksize in (1024, 2048, 4096):
        for blocks in (200, 8193, 12000, 18000):
            for inodes, reserved in ((32, 0), (256, 8), (4096, 0)):
                if blocks == 200 and inodes == 4096:
                    continue
                resize = ["-R", reserved] if reserved else []
                generate("-B", blocksize, "-b", blocks, "-N", inodes,
                         *resize, "-m", 0, "-f", "matrix.img")
                with open("matrix.img", "rb") as image:
                    image.seek(1024 + 4)
                    assert struct.unpack("<I", image.read(4))[0] == blocks
                assert Path("matrix.img").stat().st_size == blocks * blocksize
                check("matrix.img")


def tar_pipe():
    with tarfile.open("input.tar", "w", format=tarfile.USTAR_FORMAT) as archive:
        for name, data in [("absent/large", b"x" * 100003),
                           ("one", b"first"), ("absent/next", b"y" * 8193),
                           ("two", b"second"), ("three", b"z" * 513)]:
            entry = tarfile.TarInfo(name)
            entry.size = len(data)
            entry.mode = 0o644
            archive.addfile(entry, io.BytesIO(data))
    options = ["-b", 256, "-N", 32, "-m", 0, "-f"]
    generate(*options, "-a", "input.tar", "regular.img")
    generate(*options, "-a", "-", "pipe.img", input=Path("input.tar").read_bytes())
    assert Path("regular.img").read_bytes() == Path("pipe.img").read_bytes()
    assert debug("pipe.img", "cat /two") == b"second"
    check("pipe.img")


def corrupt_groups():
    generate("-b", 64, "-N", 32, "-m", 0, "-f", "base.img")
    original = Path("base.img").read_bytes()
    for field in (0, 4, 8):
        for value in (64, 0xFFFFFFFF, 0xFFFFFFFE):
            data = bytearray(original)
            struct.pack_into("<I", data, 2048 + field, value)
            Path("bad.img").write_bytes(data)
            generate("-x", "bad.img", "out.img", ok=False)
    data = bytearray(original)
    struct.pack_into("<I", data, 2048 + 8, 63)  # Table crosses image end.
    Path("bad.img").write_bytes(data)
    generate("-x", "bad.img", "out.img", ok=False)

    Path("tree").mkdir()
    Path("tree/new").write_bytes(b"new data")
    for field in (0, 4):
        data = bytearray(original)
        bitmap = struct.unpack_from("<I", data, 2048 + field)[0]
        # All valid bits occupied, all padding bits free. Both block and inode
        # allocators must reject these false candidates without touching them.
        limit = 63 if field == 0 else 32
        data[bitmap * 1024:(bitmap + 1) * 1024] = bytes(1024)
        for bit in range(limit):
            data[bitmap * 1024 + bit // 8] |= 1 << (bit % 8)
        Path("bad.img").write_bytes(data)
        generate("-x", "bad.img", "-d", "tree", "out.img", ok=False)


def device_number_overflow():
    for field_text, label in (
            ("600 4294967296 0 1 3", b"invalid uid"),
            ("600 0 0 4294967297 3", b"invalid major"),
            ("600 0 0 1 0 4294967296 1 4294967297", b"invalid start")):
        Path("devices").write_text("/dev/wide c " + field_text + "\n")
        generate("-b", 64, "-N", 32, "-m", 0, "-f", "-D", "devices",
                 "out.img", ok=False, error=label)
        assert not Path("out.img").exists()


def device_read_error():
    # fopen/fstat on a directory succeed on Linux, but getline fails with
    # EISDIR. It must not be reported as a successful empty device table.
    Path("table-directory").mkdir()
    generate("-b", 64, "-N", 32, "-m", 0, "-f", "-D", "table-directory",
             "out.img", ok=False)


def revision_upgrade():
    if not shutil.which("mke2fs"):
        print("SKIP revision reference (mke2fs not found)")
        return
    options = ["-q", "-t", "ext2", "-I", "128", "-F", "-b", "1024", "-N", "32"]
    result = subprocess.run(["mke2fs", *options, "-E", "revision=0", "reference.img", "128"],
                            capture_output=True, timeout=60)
    if result.returncode:
        run("mke2fs", *options, "-r", "0", "reference.img", "128")
    for options in (["-F"], ["-L", "audit-label"], ["-F", "-L", "audit-label"]):
        generate("-x", "reference.img", *options, "out.img")
        data = Path("out.img").read_bytes()
        assert struct.unpack_from("<I", data, 1024 + 76)[0] == 1
        assert struct.unpack_from("<I", data, 1024 + 84)[0] == 11
        assert struct.unpack_from("<H", data, 1024 + 88)[0] == 128
        if "-L" in options:
            assert data[1024 + 120:1024 + 131] == b"audit-label"
        check("out.img")


def numeric_options():
    for option in ("-b", "-B", "-N", "-i", "-m"):
        for value in ("", "oops", "1junk", "nan", "inf", "-2", "1e9999"):
            generate(option, value, "out.img", ok=False)
    for option in ("-b", "-B", "-N"):
        for value in ("2147483648", "2Gi", "1.5"):
            generate(option, value, "out.img", ok=False)
    generate("-o", "typo", "out.img", ok=False)
    for value in ("25.01", "30", "100"):
        generate("-b", 2000, "-N", 64, "-m", value, "-f", "out.img", ok=False)
    generate("-b", 2000, "-N", 64, "-m", "25", "-f", "out.img")
    check("out.img")
    generate("-b", "1.5Ki", "-N", "32", "-m", "0.5", "-f", "out.img")
    assert Path("out.img").stat().st_size == 1536 * 1024
    check("out.img")


def verbose_output():
    Path("tree").mkdir()
    Path("tree/file").write_bytes(b"data")
    os.symlink("Y" * 59, "tree/link")
    generate("-b", 9000, "-N", 32, "-m", 0, "-f", "-d", "tree", "base.img")
    data = bytearray(Path("base.img").read_bytes())
    number = int(re.search(rb"Inode: (\d+)", debug("base.img", "stat /link"))[1])
    ipg = struct.unpack_from("<I", data, 1024 + 40)[0]
    group, local = divmod(number - 1, ipg)
    assert group > 0  # Exercise the group-local/global inode distinction.
    table = struct.unpack_from("<I", data, 2048 + group * 32 + 8)[0]
    inode_offset = table * 1024 + local * 128
    struct.pack_into("<I", data, inode_offset + 4, 60)
    data[inode_offset + 40:inode_offset + 100] = b"Y" * 60
    Path("inline.img").write_bytes(data)
    output = generate("-x", "inline.img", "-v", "out.img")
    assert f"inode {number} (normal".encode() in output
    assert b"links to '" + b"Y" * 60 + b"'\n" in output
    struct.pack_into("<I", data, inode_offset + 4, 61)
    Path("invalid.img").write_bytes(data)
    generate("-x", "invalid.img", "-v", "out.img", ok=False)


def large_tar():
    entry = tarfile.TarInfo("large")
    entry.size = 1 << 32
    with open("large.tar", "wb") as output:
        output.write(entry.tobuf(format=tarfile.USTAR_FORMAT))
        output.seek(512 + entry.size)
        output.write(bytes(1024))
    generate("-b", 64, "-N", 32, "-m", 0, "-f", "-a", "large.tar",
             "out.img", ok=False)
    assert not Path("out.img").exists()


def tar_numeric():
    def binary(value, width):
        return (value | (1 << (width * 8 - 1))).to_bytes(width, "big")

    entry = tarfile.TarInfo("file")
    entry.size = 13
    original = entry.tobuf(format=tarfile.USTAR_FORMAT)
    for offset, width, value in [(124, 12, (1 << 72) + 13),
                                 (108, 8, (1 << 32) + 7),
                                 (116, 8, (1 << 32) + 9)]:
        header = bytearray(original)
        header[offset:offset + width] = binary(value, width)
        header[148:156] = b" " * 8
        header[148:156] = f"{sum(header):06o}\0 ".encode()
        Path("bad.tar").write_bytes(header + b"x" * 13 + bytes(499 + 1024))
        generate("-b", 64, "-N", 32, "-m", 0, "-f", "-a", "bad.tar",
                 "out.img", ok=False)
    # A legitimate base-256 UID at the ext2 limit must retain its high bits.
    header = bytearray(original)
    header[108:116] = binary(0xFFFFFFFF, 8)
    header[148:156] = b" " * 8
    header[148:156] = f"{sum(header):06o}\0 ".encode()
    Path("good.tar").write_bytes(header + b"x" * 13 + bytes(499 + 1024))
    generate("-b", 64, "-N", 32, "-m", 0, "-f", "-a", "good.tar", "out.img")
    # Older debugfs versions print uid_t through a signed format.
    assert re.search(rb"User:\s+(4294967295|-1)\b", debug("out.img", "stat /file"))
    check("out.img")


if __name__ == "__main__":
    for test in (sparse_walk, large_file_import, future_timestamp, large_image, geometry, tar_pipe, corrupt_groups, device_read_error,
                 revision_upgrade, numeric_options, verbose_output, large_tar,
                 device_number_overflow, tar_numeric):
        print("Testing audit regression:", test.__name__, flush=True)
        previous = os.getcwd()
        with tempfile.TemporaryDirectory(prefix="genext2fs-audit-", dir=".") as work:
            os.chdir(work)
            try:
                test()
            finally:
                os.chdir(previous)
