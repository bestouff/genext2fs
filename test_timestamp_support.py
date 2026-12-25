"""Capability checks for host timestamps used by the Python test fixtures."""

import errno
import os


def set_host_timestamp(path, nanoseconds, label):
    """Set exact atime/mtime, or skip this fixture if the host cannot store it.

    This probes Python's time_t conversion and the filesystem, not the image
    format. Call the generator and verify its output outside this helper.
    """
    def unavailable(error):
        print(f"SKIP {label}: host timestamp {nanoseconds} ns unavailable ({error})")
        return False

    try:
        # Integer nanoseconds avoid float rounding. With valid ns arguments
        # and no optional flags, EINVAL can mean an unsupported date range.
        os.utime(path, ns=(nanoseconds, nanoseconds))
    except (OverflowError, OSError) as error:
        if isinstance(error, OSError) and error.errno not in (errno.EOVERFLOW, errno.EINVAL):
            raise
        return unavailable(error)
    try:
        observed = os.stat(path)
    except (OverflowError, OSError) as error:
        if isinstance(error, OSError) and error.errno != errno.EOVERFLOW:
            raise
        return unavailable(error)
    if (observed.st_atime_ns, observed.st_mtime_ns) != (nanoseconds, nanoseconds):
        print(f"SKIP {label}: host filesystem rounds/clamps timestamp {nanoseconds} ns")
        return False
    return True
