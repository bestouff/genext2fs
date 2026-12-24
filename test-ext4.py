#!/usr/bin/env python3
"""Bounded fresh-image ext4 interoperability tests (no mount required)."""

import os
import io
import datetime
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tarfile
import tempfile


EXE = str(Path("genext2fs").resolve())
LIBARCHIVE = bool(re.search(r"^#define HAVE_LIBARCHIVE\b", Path("config.h").read_text(), re.M))


def run(*args, ok=True, env=None):
    result = subprocess.run(list(map(str, args)), stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE, timeout=90, env=env)
    if result.returncode != (0 if ok else 1):
        raise AssertionError((args, result.returncode, result.stdout.decode(),
                              result.stderr.decode()))
    return result.stdout


def debug(image, command):
    return run("debugfs", "-R", command, image)


def crc32c(crc, data):
    # Bitwise oracle, independent of the C writer's table implementation.
    for byte in data:
        crc ^= byte
        for bit in range(8):
            crc = (crc >> 1) ^ (0x82f63b78 if crc & 1 else 0)
    return crc


assert crc32c(0xffffffff, b"123456789") ^ 0xffffffff == 0xe3069283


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
        assert self.u32(1024 + 100) & ~2 == 0x441  # no GDT_CSUM, 64BIT or CSUM_SEED
        assert self.data[1024 + 0x175] == 1
        self.seed = crc32c(0xffffffff, self.data[1024 + 0x68:1024 + 0x78])
        self.check_metadata()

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

    def tree(self, root, seed=None):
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
                if seed is not None:
                    tail = 12 + struct.unpack_from("<H", child, 4)[0] * 12
                    assert struct.unpack_from("<I", child, tail)[0] == crc32c(seed, child[:tail])
                    assert child[tail + 4:] == bytes(self.bs - tail - 4)
                    if self.bs == 2048:
                        assert tail == 2040
                children, descendants = self.tree(child, seed)
                assert children[0][0] == logical
                runs += children
                nodes += 1 + descendants
            else:
                length, high, physical = struct.unpack_from("<HHI", root, entry + 4)
                assert 1 <= length <= 32768 and high == 0
                runs.append((logical, length, physical))
        return runs, nodes

    def check_metadata(self):
        first, blocks, bpg = self.u32(1024 + 20), self.u32(1024 + 4), self.u32(1024 + 32)
        groups = (blocks - first + bpg - 1) // bpg
        start = (2 if self.bs == 1024 else 1) * self.bs
        gdt_size = ((groups * 32 + self.bs - 1) // self.bs) * self.bs
        gdt = self.data[start:start + gdt_size]
        primary = self.data[1024:2048]
        for group in range(groups):
            has_super = group in (0, 1)
            for base in (3, 5, 7):
                power = base
                while power < group:
                    power *= base
                has_super |= power == group
            if has_super:
                offset = 1024 if group == 0 else (first + group * bpg) * self.bs
                sb = bytearray(self.data[offset:offset + 1024])
                assert struct.unpack_from("<H", sb, 0x5a)[0] == group
                assert struct.unpack_from("<I", sb, 1020)[0] == crc32c(0xffffffff, sb[:1020])
                if group:
                    assert self.data[offset + self.bs:offset + self.bs + gdt_size] == gdt
                sb[0x5a:0x5c], sb[1020:] = primary[0x5a:0x5c], primary[1020:]
                assert bytes(sb) == primary
            gd = bytearray(gdt[group * 32:(group + 1) * 32])
            expected = struct.unpack_from("<H", gd, 30)[0]
            gd[30:32] = bytes(2)
            assert expected == crc32c(self.seed, struct.pack("<I", group) + gd) & 0xffff
            bbm, ibm = struct.unpack_from("<II", gd)
            for physical, length, checksum_offset in ((bbm, bpg // 8, 24), (ibm, self.ipg // 8, 26)):
                bitmap = self.data[physical * self.bs:physical * self.bs + length]
                assert struct.unpack_from("<H", gd, checksum_offset)[0] == crc32c(self.seed, bitmap) & 0xffff
            bitmap = self.data[ibm * self.bs:(ibm + 1) * self.bs]
            for index in range(self.ipg):
                if not bitmap[index // 8] >> (index % 8) & 1:
                    continue
                number = group * self.ipg + index + 1
                record = bytearray(self.inode(number))
                generation = struct.unpack_from("<I", record, 100)[0]
                seed = crc32c(self.seed, struct.pack("<II", number, generation))
                expected = struct.unpack_from("<H", record, 0x7c)[0] | struct.unpack_from("<H", record, 0x82)[0] << 16
                record[0x7c:0x7e], record[0x82:0x84] = bytes(2), bytes(2)
                assert expected == crc32c(seed, record)
                mode = struct.unpack_from("<H", record)[0] & 0xf000
                if struct.unpack_from("<I", record, 32)[0] & 0x80000:
                    runs, nodes = self.tree(record[40:100], seed)
                    if mode == 0x4000:
                        assert sum(r[1] for r in runs) * self.bs == struct.unpack_from("<I", record, 4)[0]
                        for logical, length, physical in runs:
                            for block in range(physical, physical + length):
                                data = self.data[block * self.bs:(block + 1) * self.bs]
                                assert data[-12:-4] == b"\0\0\0\0\x0c\0\0\xde"
                                assert struct.unpack_from("<I", data, self.bs - 4)[0] == crc32c(seed, data[:-12])
                                pos = 0
                                while pos < self.bs - 12:
                                    rec_len = struct.unpack_from("<H", data, pos + 4)[0]
                                    assert rec_len >= 8 and rec_len % 4 == 0
                                    assert data[pos + 6] <= rec_len - 8
                                    pos += rec_len
                                assert pos == self.bs - 12
                acl = struct.unpack_from("<I", record, 104)[0]
                if acl:
                    data = bytearray(self.data[acl * self.bs:(acl + 1) * self.bs])
                    assert struct.unpack_from("<I", data)[0] == 0xea020000
                    expected = struct.unpack_from("<I", data, 16)[0]
                    data[16:20] = bytes(4)
                    assert expected == crc32c(crc32c(self.seed, struct.pack("<Q", acl)), data)
                if number == 8 and self.u32(1024 + 92) & 4:
                    physical = struct.unpack_from("<I", record, 40)[0]
                    journal = self.data[physical * self.bs:(physical + 1) * self.bs]
                    assert journal[28:32] == bytes(4) and journal[36:48] == bytes(12)


def ino(image, name):
    return int(re.search(rb"Inode:\s+(\d+)", debug(image, "stat /" + name))[1])


def fixture(bs):
    Path("tree/empty-dir").mkdir(parents=True)
    Path("tree/many").mkdir()
    for i in range(84):
        Path("tree/many", f"{i:03d}-" + "n" * 96).touch()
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
            os.setxattr("tree/many", "user.directory", b"directory attributes")
            xattrs = True
        except OSError:
            pass
        try:
            acl = struct.pack("<I", 2) + b"".join(struct.pack("<HHI", tag, permission, owner)
                for tag, permission, owner in ((1, 6, 0xffffffff), (2, 4, 12345),
                                               (4, 4, 0xffffffff), (16, 4, 0xffffffff), (32, 4, 0xffffffff)))
            os.setxattr("tree/packed", "system.posix_acl_access", acl)
        except OSError:
            pass  # Host ACL capability is optional; user.* remains covered.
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
    for name in ("", "empty-dir", "many"):
        node = disk.inode(2 if not name else ino(image, name))
        assert struct.unpack_from("<I", node, 32)[0] & 0x80000
        disk.tree(node[40:100])
        if name == "many":
            assert struct.unpack_from("<I", node, 4)[0] > bs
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
    assert run(EXE, *options, "-") == Path("dir.img").read_bytes()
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


def inode_times(record):
    result = {}
    for name, low_offset, extra_offset in (("atime", 8, 0x8c), ("ctime", 12, 0x84),
                                           ("mtime", 16, 0x88), ("crtime", 0x90, 0x94)):
        low = struct.unpack_from("<i", record, low_offset)[0]
        extra = struct.unpack_from("<I", record, extra_offset)[0]
        result[name] = (low + (extra & 3) * 2**32, extra >> 2)
    return result


def test_uuid():
    text = "00112233-4455-6677-8899-aabbccddeeff"
    expected = bytes.fromhex(text.replace("-", ""))
    for profile in ([], ["-4"]):
        options = [*profile, "-B", 1024, "-j", "-f", "--uuid", text]
        run(EXE, *options, "uuid.img")
        run("e2fsck", "-fn", "uuid.img")
        data = Path("uuid.img").read_bytes()
        assert data[1024 + 0x68:1024 + 0x78] == expected
        stride = struct.unpack_from("<H", data, 1024 + 88)[0]
        table = struct.unpack_from("<I", data, 2048 + 8)[0]
        journal = struct.unpack_from("<I", data, table * 1024 + 7 * stride + 40)[0]
        assert data[journal * 1024 + 48:journal * 1024 + 64] == expected
        run(EXE, *options, "uuid-repeat.img")
        assert data == Path("uuid-repeat.img").read_bytes()
        if profile:
            Image("uuid.img")
        run(EXE, *profile, "-B", 1024, "-f", "default-uuid.img")
        assert Path("default-uuid.img").read_bytes()[1024 + 0x68:1024 + 0x78] == bytes(16)
    Path("uuid-untouched").write_bytes(b"keep UUID destination")
    for text in ("", "0" * 32, "g0112233-4455-6677-8899-aabbccddeeff",
                 "00112233_4455-6677-8899-aabbccddeeff"):
        run(EXE, "--uuid", text, "uuid-untouched", ok=False)
        assert Path("uuid-untouched").read_bytes() == b"keep UUID destination"
    run(EXE, "--uuid", "00112233-4455-6677-8899-aabbccddeeff", "-x", "missing.img",
        "uuid-untouched", ok=False)
    assert Path("uuid-untouched").read_bytes() == b"keep UUID destination"


def test_source_preflight():
    Path("preflight-tree").mkdir()
    Path("preflight-tree/file").write_bytes(b"source time")
    Path("preflight-table").write_text("/node c 600 0 0 1 3 0 0 -\n")
    case = 0

    def rejected_before_output(options):
        nonlocal case
        case += 1
        destination = Path(f"preflight-existing-{case}")
        destination.write_bytes(b"preserve existing image")
        fresh = Path(f"preflight-new-{case}")
        for path in (destination, fresh):
            run(EXE, "-4", "-f", "-m", 0, *options, path, ok=False)
        assert destination.read_bytes() == b"preserve existing image"
        assert not fresh.exists()
        # Valid effective normalized times replace unrepresentable source dates.
        run(EXE, "-t", 0, "-4", "-m", 0, *options, "preflight-normalized.img")
        run("e2fsck", "-fn", "preflight-normalized.img")

    for seconds in (-2147483649, 15032385536):
        with tarfile.open("preflight.tar", "w", format=tarfile.GNU_FORMAT) as archive:
            entry = tarfile.TarInfo("outside")
            entry.size, entry.mtime = 1, seconds
            archive.addfile(entry, io.BytesIO(b"x"))
        rejected_before_output(["-a", "preflight.tar"])
        for source, options in ((Path("preflight-tree/file"), ["-d", "preflight-tree"]),
                                (Path("preflight-table"), ["-D", "preflight-table"])):
            nanos = seconds * 10**9
            try:
                os.utime(source, ns=(nanos, nanos))
            except (OSError, OverflowError):
                print("SKIP host source-time boundary: utime unavailable", seconds)
                continue
            if source.stat().st_mtime_ns != nanos:
                print("SKIP host source-time boundary: filesystem clamps", seconds)
                continue
            rejected_before_output(options)
        if LIBARCHIVE:
            # Test both independently meaningful archive ctime and mtime.
            for field in ("ctime", "mtime"):
                with tarfile.open("preflight-pax.tar", "w", format=tarfile.PAX_FORMAT) as archive:
                    entry = tarfile.TarInfo("outside")
                    entry.size, entry.mtime = 1, 0
                    entry.pax_headers = {field: str(seconds)}
                    archive.addfile(entry, io.BytesIO(b"x"))
                rejected_before_output(["-a", "preflight-pax.tar"])

    # Device-table source precision uses the same host capability check.
    desired = 4294967297 * 10**9 + 123456789
    try:
        os.utime("preflight-table", ns=(desired, desired))
        supported = Path("preflight-table").stat().st_mtime_ns == desired
    except (OSError, OverflowError):
        supported = False
    if supported:
        run(EXE, "-4", "-f", "-m", 0, "-D", "preflight-table", "table-wide.img")
        times = inode_times(Image("table-wide.img").inode(ino("table-wide.img", "node")))
        assert times["atime"] == times["mtime"] == (4294967297, 123456789)
        assert times["ctime"] == times["crtime"] == (0, 0)
    else:
        print("SKIP wide device-table time: host filesystem cannot represent it")


def test_unused_table_times():
    table = Path("unused-time-table")
    root = "/ d 710 12 34 0 0 0 0 -\n"
    cases = (("blank", "", None), ("comments", "\n  # ignored comment\n\t\n", None),
             ("bad-format", "/ignored\n", None), ("bad-type", "/ignored q 600\n", None),
             ("dot", "/. d 700\n/.. d 700\n", None),
             ("empty-ranges", "/node c 600 0 0 1 3 5 1 5\n/node c 600 0 0 1 3 6 1 5\n", None),
             ("ignored-root", "/ c 600 0 0 1 3 0 0 -\n", None),
             ("root", root, 16), ("repeated-root", root * 8, 24))
    for seconds in (-2147483649, 15032385536):
        table.write_text("")
        desired = seconds * 10**9
        try:
            os.utime(table, ns=(desired, desired))
        except (OSError, OverflowError):
            print("SKIP unused device-table timestamp: utime unavailable", seconds)
            continue
        if table.stat().st_mtime_ns != desired:
            print("SKIP unused device-table timestamp: filesystem clamps", seconds)
            continue
        for name, contents, inodes in cases:
            table.write_text(contents)
            os.utime(table, ns=(desired, desired))
            run(EXE, "-4", "-f", "-m", 0, "-D", table, "unused-time.img")
            run("e2fsck", "-fn", "unused-time.img")
            disk = Image("unused-time.img")
            record = disk.inode(2)
            assert disk.u32(1024) - disk.u32(1024 + 16) == 10
            assert all(value == (0, 0) for value in inode_times(record).values())
            if inodes:
                assert struct.unpack_from("<HH", record)[0] == 0x4000 | 0o710
                assert struct.unpack_from("<H", record, 2)[0] == 12
                assert struct.unpack_from("<H", record, 24)[0] == 34
                # Preserve historical stats accounting even for root rows.
                assert disk.u32(1024) == inodes
            else:
                assert struct.unpack_from("<H", record)[0] == 0x4000 | 0o755
        # A genuine creating entry still requires the source timestamp and
        # must fail before either truncating a destination or creating one.
        table.write_text("/created c 600 0 0 1 3 0 0 -\n")
        os.utime(table, ns=(desired, desired))
        target = Path(f"creating-table-{seconds}.img")
        absent = Path(f"creating-table-new-{seconds}.img")
        target.write_bytes(b"keep existing destination")
        for output in (target, absent):
            run(EXE, "-4", "-f", "-m", 0, "-D", table, output, ok=False)
        assert target.read_bytes() == b"keep existing destination" and not absent.exists()
        run(EXE, "-4", "-t", 0, "-m", 0, "-D", table, target)
        run("e2fsck", "-fn", target)
        assert inode_times(Image(target).inode(ino(target, "created")))["mtime"] == (0, 0)


def test_timestamps(bs):
    maximum = 0x37fffffff
    Path("times/subdir").mkdir(parents=True)
    Path("times/file").write_bytes(b"timestamp fixture")
    os.symlink("file", "times/link")
    os.utime("times/file", ns=(4294967297 * 10**9 + 123456789,) * 2)
    values = (0x7fffffff, 0x80000000, 0xffffffff, 0x100000000, maximum)
    for i, seconds in enumerate(values):
        # Format selection must not affect -t validation order; -t also wins
        # over a later -f, and imported source nanoseconds become zero.
        options = ["-t", seconds, "-f", "-4"] if i % 2 else ["-4", "-f", "-t", seconds]
        run(EXE, *options, "-B", bs, "-d", "times", "-d", "times:generated/path",
            "-D", "devices", "-m", 0, "-J", 1024, "-R", 2, "time.img")
        run("e2fsck", "-fn", "time.img")
        disk = Image("time.img")
        for number in (2, 7, 8, *(ino("time.img", name) for name in
                                 ("file", "subdir", "link", "device", "fifo", "generated", "generated/path"))):
            assert all(value == (seconds, 0) for value in inode_times(disk.inode(number)).values())
        # Inactive reserved records have an initialized extra-size field but
        # no invented change/access/birth times or adjacent-record damage.
        for number in (1, 3, 4, 5, 6, 9, 10):
            assert all(value == (0, 0) for value in inode_times(disk.inode(number)).values())
        for low_offset, high_offset in ((0x30, 0x274), (0x40, 0x277), (0x108, 0x276)):
            assert disk.u32(1024 + low_offset) + (disk.data[1024 + high_offset] << 32) == seconds
        assert disk.data[1024 + 0x275] == 0  # mount time is still unset
        low = seconds & 0xffffffff
        signed = low if low < 2**31 else low - 2**32
        epoch = (seconds - signed) // 2**32
        stat = debug("time.img", "stat <2>")
        assert f"0x{low:08x}:{epoch:08x}".encode() in stat
        # debugfs 1.47.4 renders high-bit low seconds as unsigned when epoch
        # bits are present (2038 becomes 2174). Check its exact stored words
        # above; our signed-base decoder checks every boundary independently.
        if low < 2**31:
            assert str(datetime.datetime.fromtimestamp(seconds, datetime.timezone.utc).year).encode() in stat
    Path("time-untouched").write_bytes(b"keep timestamp destination")
    for options in (("-4", "-t", maximum + 1), ("-t", maximum + 1, "-4"),
                    ("-t", -1, "-4"), ("-t", 0x100000000)):
        run(EXE, *options, "time-untouched", ok=False)
        assert Path("time-untouched").read_bytes() == b"keep timestamp destination"
    env = dict(os.environ, SOURCE_DATE_EPOCH="4294967297")
    run(EXE, "-4", "-B", bs, "-m", 0, "epoch.img", env=env)
    assert inode_times(Image("epoch.img").inode(2))["crtime"] == (4294967297, 0)
    run(EXE, "-4", "-B", bs, "-m", 0, "-f", "epoch.img", env=env)
    assert inode_times(Image("epoch.img").inode(2))["crtime"] == (0, 0)

    # Host mtime precision is copied; host ctime/atime policy is unchanged.
    Path("times/negative").touch()
    os.utime("times/negative", ns=(-10**9 + 987654321,) * 2)
    run(EXE, "-4", "-B", bs, "-f", "-m", 0, "-d", "times", "-D", "devices", "source-time.img")
    for name in ("file", "negative", "subdir", "link", "device", "fifo"):
        source = Path("devices") if name in ("device", "fifo") else Path("times", name)
        seconds, nanos = divmod(source.lstat().st_mtime_ns, 10**9)
        times = inode_times(Image("source-time.img").inode(ino("source-time.img", name)))
        assert times["atime"] == times["mtime"] == (seconds, nanos)
        assert times["ctime"] == times["crtime"] == (0, 0)
    run("e2fsck", "-fn", "source-time.img")

    # The built-in reader's GNU seconds must not narrow at UINT32_MAX.
    archive_times = (("wide", 4294967297), ("negative", -1),
                     ("maximum", maximum), ("minimum", -2**31))
    with tarfile.open("time-gnu.tar", "w", format=tarfile.GNU_FORMAT) as archive:
        for name, seconds in archive_times:
            entry = tarfile.TarInfo(name)
            entry.size, entry.mtime, entry.mode = 1, seconds, 0o600
            archive.addfile(entry, io.BytesIO(b"x"))
    run(EXE, "-4", "-B", bs, "-f", "-m", 0, "-a", "time-gnu.tar", "tar-time.img")
    for name, seconds in archive_times:
        times = inode_times(Image("tar-time.img").inode(ino("tar-time.img", name)))
        assert times["atime"] == times["mtime"] == (seconds, 0)
        assert times["crtime"] == (0, 0)
    run("e2fsck", "-fn", "tar-time.img")

    if LIBARCHIVE:
        with tarfile.open("time-pax.tar", "w", format=tarfile.PAX_FORMAT) as archive:
            entry = tarfile.TarInfo("precise")
            entry.size, entry.mode, entry.mtime = 1, 0o600, 4294967297
            entry.pax_headers = {"mtime": "4294967297.123456789", "ctime": "2200000000.987654321",
                                 "atime": "100.000000001"}
            archive.addfile(entry, io.BytesIO(b"x"))
        run(EXE, "-4", "-B", bs, "-f", "-m", 0, "-a", "time-pax.tar", "pax-time.img")
        times = inode_times(Image("pax-time.img").inode(ino("pax-time.img", "precise")))
        assert times["ctime"] == (2200000000, 987654321)
        assert times["mtime"] == times["atime"] == (4294967297, 123456789)
        assert times["crtime"] == (0, 0)
        run("e2fsck", "-fn", "pax-time.img")
        with tarfile.open("namespace-pax.tar", "w", format=tarfile.PAX_FORMAT) as archive:
            entry = tarfile.TarInfo("namespaces")
            entry.size, entry.mtime = 1, 0
            entry.pax_headers = {"SCHILY.xattr.user.test": "user value",
                                 "SCHILY.xattr.security.test": "security value",
                                 "SCHILY.xattr.trusted.test": "trusted value"}
            archive.addfile(entry, io.BytesIO(b"x"))
        run(EXE, "-4", "-B", bs, "-f", "-m", 0, "-X", "-a", "namespace-pax.tar", "namespace-pax.img")
        run("e2fsck", "-fn", "namespace-pax.img")
        Image("namespace-pax.img")
        attributes = debug("namespace-pax.img", "ea_list /namespaces")
        assert all(name in attributes for name in (b"user.test", b"security.test", b"trusted.test"))
        run(EXE, "-4", "-B", bs, "-t", maximum, "-m", 0, "-a", "time-pax.tar", "pax-normalized.img")
        times = inode_times(Image("pax-normalized.img").inode(ino("pax-normalized.img", "precise")))
        assert all(value == (maximum, 0) for value in times.values())
        for seconds, nanos in ((-2147483648, 123456789), (-1, 987654321), (maximum, 999999999)):
            # libarchive's PAX reader exposes the signed integer seconds and
            # positive fractional component separately; preserve that API pair.
            decimal = f"{seconds}.{nanos:09d}"
            with tarfile.open("boundary-pax.tar", "w", format=tarfile.PAX_FORMAT) as archive:
                entry = tarfile.TarInfo("boundary")
                entry.size, entry.mtime = 1, 0
                entry.pax_headers = {"mtime": decimal, "ctime": decimal}
                archive.addfile(entry, io.BytesIO(b"x"))
            run(EXE, "-4", "-B", bs, "-f", "-m", 0, "-a", "boundary-pax.tar", "boundary-pax.img")
            times = inode_times(Image("boundary-pax.img").inode(ino("boundary-pax.img", "boundary")))
            assert times["mtime"] == times["atime"] == times["ctime"] == (seconds, nanos)
            assert times["crtime"] == (0, 0)
            run("e2fsck", "-fn", "boundary-pax.img")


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
                    test_timestamps(blocksize)
                test_group_boundaries()
                test_uuid()
                test_source_preflight()
                test_unused_table_times()
            finally:
                os.chdir(original)
        print("Ext4 fresh-image interoperability tests passed")
