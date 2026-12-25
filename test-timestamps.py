#!/usr/bin/env python3
"""Focused host-time capability regressions, including simulated time32."""

import contextlib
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
    def test_audit_continues_after_unsupported_future_fixture(self):
        audit = runpy.run_path(str(SOURCE / "test-audit.py"), run_name="fixture_library")
        future = audit["future_timestamp"]
        native = os.utime
        generator = mock.Mock(side_effect=AssertionError("unsupported host fixture reached generator"))
        with fixture_directory(), mock.patch("os.utime", new=signed_time32_utime(native)):
            with contextlib.redirect_stdout(io.StringIO()) as output:
                with mock.patch.dict(future.__globals__, generate=generator):
                    future()
                generator.assert_not_called()
                Path("tree/portable").write_text("portable data\n")
                self.assertTrue(set_host_timestamp("tree/portable", 946684800 * 10**9, "portable date"))
                audit["generate"]("-b", 64, "-N", 32, "-m", 0, "-f", "-d", "tree", "portable.img")
                stat = audit["debug"]("portable.img", "stat /portable")
                self.assertIn(b"Size: 14", stat)
                self.assertRegex(stat, rb"mtime: 0x386d4380\b")
                audit["check"]("portable.img")
            self.assertIn("SKIP ext2 future host import", output.getvalue())
        print(output.getvalue(), end="")
        print("Simulated time32: only the future host import skipped; "
              "portable audit generation, raw mtime verification, and e2fsck continued")


if __name__ == "__main__":
    unittest.main()
