"""Boots the kernel in QEMU, checks what it prints, and checks it can hear us.

Usage: boot_test.py <QEMU command line>   ("make test-boot" fills it in)
"""

import os
import select
import subprocess
import sys
import time

TIMEOUT_SECONDS = 10


def wait_for(qemu, output, expected, start=0):
    """Read from QEMU until `expected` appears at or after `start`."""
    deadline = time.monotonic() + TIMEOUT_SECONDS
    while expected not in output[start:]:
        remaining = deadline - time.monotonic()
        ready = remaining > 0 and select.select([qemu.stdout], [], [], remaining)[0]
        data = os.read(qemu.stdout.fileno(), 4096) if ready else b""
        if not data:
            reason = "QEMU exited" if ready else "timed out"
            sys.exit(
                f"FAIL: {reason} waiting for {expected!r}. Output so far:\n"
                + output.decode(errors="replace")
            )
        output += data
    print(f"ok: {expected!r}")


def main():
    qemu = subprocess.Popen(
        sys.argv[1:], stdin=subprocess.PIPE, stdout=subprocess.PIPE
    )
    output = bytearray()
    try:
        wait_for(qemu, output, b"rpi-bare-metal-ai\r\n")
        wait_for(qemu, output, b"cpu id  0x410fb767\r\n")  # ARM1176JZF-S r0p7
        wait_for(qemu, output, b"kernel  0x00008000 - ")
        wait_for(qemu, output, b"echoed back.\r\n")

        start = len(output)
        qemu.stdin.write(b"ping\r")
        qemu.stdin.flush()
        wait_for(qemu, output, b"ping\r\n", start)
    finally:
        qemu.kill()
        qemu.wait()
    print("PASS: boot test")


main()
