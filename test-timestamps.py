#!/usr/bin/env python3
"""Focused host-time capability regressions, including simulated time32."""

import contextlib
import datetime
import errno
import io
import os
from pathlib import Path
import runpy
import tempfile
from types import SimpleNamespace
import unittest
from unittest import mock

from test_timestamp_support import set_host_timestamp


SOURCE = Path(__file__).resolve().parent
FUTURE_NS = 0x80000000 * 10**9


@contextlib.contextmanager
def fixture_directory():
    previous = Path.cwd()
    with tempfile.TemporaryDirectory(prefix="timestamp-portability-", dir=previous) as work:
        os.chdir(work)
        try:
            yield
        finally:
            os.chdir(previous)


def signed_time32_utime(real_utime):
    """Model the reported conversion failure, delegating all in-range dates."""
    def limited(path, times=None, *, ns=None, **kwargs):
        if times is None and ns is None:
            return real_utime(path, times, **kwargs)
        seconds = times if ns is None else [value // 10**9 for value in ns]
        if any(value < -2**31 or value > 2**31 - 1 for value in seconds):
            raise OverflowError("timestamp out of range for platform time_t")
        if ns is not None:
            return real_utime(path, ns=ns, **kwargs)
        return real_utime(path, times, **kwargs)
    return limited


class HostTimestampTests(unittest.TestCase):
    def test_exact_future_readback_is_not_architecture_skipped(self):
        observed = SimpleNamespace(st_atime_ns=FUTURE_NS, st_mtime_ns=FUTURE_NS)
        with mock.patch("os.utime") as setter, mock.patch("os.stat", return_value=observed):
            self.assertTrue(set_host_timestamp("fixture", FUTURE_NS, "future"))
        setter.assert_called_once_with("fixture", ns=(FUTURE_NS, FUTURE_NS))

    def test_time32_exception_only_rejects_out_of_range_dates(self):
        native = os.utime
        with fixture_directory(), mock.patch("os.utime", new=signed_time32_utime(native)):
            Path("fixture").touch()
            with contextlib.redirect_stdout(io.StringIO()) as output:
                self.assertFalse(set_host_timestamp("fixture", FUTURE_NS, "future"))
            self.assertIn("SKIP future", output.getvalue())
            self.assertTrue(set_host_timestamp("fixture", 946684800 * 10**9, "portable date"))

    def test_rounding_or_clamping_is_not_exact_support(self):
        for atime, mtime in ((FUTURE_NS, FUTURE_NS - 1), (FUTURE_NS - 1, FUTURE_NS)):
            with self.subTest(atime=atime, mtime=mtime):
                observed = SimpleNamespace(st_atime_ns=atime, st_mtime_ns=mtime)
                with mock.patch("os.utime"), mock.patch("os.stat", return_value=observed):
                    with contextlib.redirect_stdout(io.StringIO()) as output:
                        self.assertFalse(set_host_timestamp("fixture", FUTURE_NS, "future"))
                self.assertIn("rounds/clamps", output.getvalue())

    def test_known_timestamp_errors_skip_only_the_fixture(self):
        for number in (errno.EOVERFLOW, errno.EINVAL):
            with self.subTest(errno=number), mock.patch("os.utime", side_effect=OSError(number, "date unsupported")):
                with contextlib.redirect_stdout(io.StringIO()) as output:
                    self.assertFalse(set_host_timestamp("fixture", FUTURE_NS, "future"))
                self.assertIn("SKIP future", output.getvalue())
        with mock.patch("os.utime"), mock.patch("os.stat", side_effect=OSError(errno.EOVERFLOW, "time_t")):
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertFalse(set_host_timestamp("fixture", FUTURE_NS, "future"))

    def test_unrelated_errors_propagate(self):
        for operation, numbers in (("os.utime", (errno.EACCES, errno.EPERM, errno.ENOENT, errno.EIO)),
                                   ("os.stat", (errno.EACCES, errno.ENOENT, errno.EIO, errno.EINVAL))):
            for number in numbers:
                error = OSError(number, "not a timestamp capability failure")
                with self.subTest(operation=operation, errno=number):
                    with mock.patch("os.utime"), mock.patch(operation, side_effect=error):
                        with self.assertRaises(OSError) as caught:
                            set_host_timestamp("fixture", FUTURE_NS, "future")
                    self.assertIs(caught.exception, error)

    def test_audit_output_failures_are_not_capability_skips(self):
        future = runpy.run_path(str(SOURCE / "test-audit.py"), run_name="fixture_library")["future_timestamp"]
        scenarios = ("success", "generator-overflow", "generator-oserror", "wrong-mtime", "checker-failure")
        for scenario in scenarios:
            generate = mock.Mock()
            debug = mock.Mock(return_value=b"Size: 12\nmtime: 0x80000000\n")
            check = mock.Mock()
            expected = None
            if scenario == "generator-overflow":
                expected = OverflowError
                generate.side_effect = OverflowError("generator failed")
            elif scenario == "generator-oserror":
                expected = OSError
                generate.side_effect = OSError(errno.EINVAL, "generator failed")
            elif scenario == "wrong-mtime":
                expected = AssertionError
                debug.return_value = b"Size: 12\nmtime: 0x7fffffff\n"
            elif scenario == "checker-failure":
                expected = AssertionError
                check.side_effect = AssertionError("checker failed")
            observed = SimpleNamespace(st_atime_ns=FUTURE_NS, st_mtime_ns=FUTURE_NS)
            with self.subTest(scenario=scenario), fixture_directory():
                with mock.patch.dict(future.__globals__, generate=generate, debug=debug, check=check):
                    with mock.patch("os.utime"), mock.patch("os.stat", return_value=observed):
                        with contextlib.redirect_stdout(io.StringIO()) as output:
                            if expected is None:
                                future()
                                generate.assert_called_once()
                                debug.assert_called_once()
                                check.assert_called_once()
                            else:
                                with self.assertRaises(expected):
                                    future()
                        self.assertNotIn("SKIP", output.getvalue())


class Time32IntegrationTests(unittest.TestCase):
    def test_wide_image_checks_continue_without_wide_host_dates(self):
        # A bounded timestamp-only subset, not a second run of all audit/ext4
        # fixtures. The binary and tools are those selected by make check.
        audit = runpy.run_path(str(SOURCE / "test-audit.py"), run_name="fixture_library")
        ext4 = runpy.run_path(str(SOURCE / "test-ext4.py"), run_name="fixture_library")
        future, timestamps = audit["future_timestamp"], ext4["test_timestamps"]
        native, commands, real_run = os.utime, [], ext4["run"]

        def recording_run(*args, **kwargs):
            commands.append((args, kwargs))
            return real_run(*args, **kwargs)

        generator = mock.Mock(side_effect=AssertionError("unsupported host fixture reached generator"))

        class Time32DateTime(datetime.datetime):
            @classmethod
            def fromtimestamp(cls, seconds, tz=None):
                if seconds < -2**31 or seconds >= 2**31:
                    raise OverflowError("timestamp out of range for platform time_t")
                return super().fromtimestamp(seconds, tz)

        with fixture_directory(), mock.patch("os.utime", new=signed_time32_utime(native)), \
                mock.patch("datetime.datetime", new=Time32DateTime):
            with contextlib.redirect_stdout(io.StringIO()) as output:
                with mock.patch.dict(future.__globals__, generate=generator):
                    future()
                generator.assert_not_called()
                Path("devices").write_text("/device c 600 0 0 1 3 0 0 -\n/fifo p 600 0 0 0 0 0 0 -\n")
                with mock.patch.dict(timestamps.__globals__, run=recording_run):
                    timestamps(1024)
            self.assertIn("SKIP ext2 future host import", output.getvalue())
            self.assertIn("SKIP ext4 wide host import", output.getvalue())
            values = {int(args[args.index("-t") + 1]) for args, kwargs in commands if "-t" in args}
            self.assertTrue({0x7fffffff, 0x80000000, 0xffffffff, 0x100000000, 0x37fffffff} <= values)
            self.assertTrue(any(kwargs.get("env", {}).get("SOURCE_DATE_EPOCH") == "4294967297"
                                and "-f" not in args for args, kwargs in commands))
            disk = ext4["Image"]("tar-time.img")
            self.assertEqual(ext4["inode_times"](disk.inode(ext4["ino"]("tar-time.img", "wide")))["mtime"],
                             (4294967297, 0))
            if ext4["LIBARCHIVE"]:
                disk = ext4["Image"]("pax-time.img")
                self.assertEqual(ext4["inode_times"](disk.inode(ext4["ino"]("pax-time.img", "precise")))["mtime"],
                                 (4294967297, 123456789))
        print(output.getvalue(), end="")
        generator_calls = sum(args[0] == ext4["EXE"] for args, kwargs in commands)
        print(f"Simulated time32: {generator_calls} generator calls; CLI boundaries, SOURCE_DATE_EPOCH, GNU archives, "
              + ("PAX nanoseconds, " if ext4["LIBARCHIVE"] else "")
              + "raw inode decoding, checksums, and e2fsck continued")


if __name__ == "__main__":
    unittest.main()
