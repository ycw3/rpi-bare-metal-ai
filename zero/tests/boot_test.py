"""Boots the kernel in QEMU and checks the serial port and the screen.

The screen check takes a screenshot, turns it back into text using the kernel's
own font, and expects it to match everything the serial port printed.

Usage: boot_test.py <QEMU command line>   ("make test-boot" fills it in)
"""

import json
import os
import re
import select
import socket
import subprocess
import sys
import tempfile
import time

TIMEOUT_SECONDS = 10
DISPLAY_SIZES = [(640, 480), (1280, 720), (1920, 1080)]
CURSOR = "\u2588"


def load_font():
    """Returns {tuple of 16 row bytes: character}, plus the blank cursor."""
    path = os.path.join(os.path.dirname(__file__), "../kernel/font.c")
    with open(path) as file:
        rows = re.findall(r"0x([0-9a-f]{2}),", file.read())
    values = [int(value, 16) for value in rows]
    glyphs = {
        tuple(values[i : i + 16]): chr(ord(" ") + i // 16)
        for i in range(0, len(values), 16)
    }
    glyphs[(0xFF,) * 16] = CURSOR
    return glyphs


class Machine:
    def __init__(self, command, width, height):
        self.width, self.height = width, height
        self.scale = max(1, height // 540)
        self.columns = width // (8 * self.scale)
        self.rows = height // (16 * self.scale)
        self.directory = tempfile.TemporaryDirectory()
        self.screenshot_path = os.path.join(self.directory.name, "screen.ppm")
        self.output = bytearray()

        socket_path = os.path.join(self.directory.name, "qmp")
        self.process = subprocess.Popen(
            command
            + ["-display", "none", "-qmp", f"unix:{socket_path},server=on,wait=off"]
            + ["-global", f"bcm2835-fb.xres={width}"]
            + ["-global", f"bcm2835-fb.yres={height}"],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
        )
        self.control = self.connect(socket_path)
        self.control.readline()  # greeting
        self.command("qmp_capabilities")

    def connect(self, path):
        deadline = time.monotonic() + TIMEOUT_SECONDS
        while True:
            connection = socket.socket(socket.AF_UNIX)
            try:
                connection.connect(path)
                return connection.makefile("rw")
            except OSError:
                connection.close()
                if time.monotonic() > deadline or self.process.poll() is not None:
                    self.stop()
                    sys.exit("FAIL: could not connect to QEMU")
                time.sleep(0.02)

    def command(self, name, **arguments):
        self.control.write(json.dumps({"execute": name, "arguments": arguments}))
        self.control.flush()
        while True:  # skip events until the reply
            reply = json.loads(self.control.readline())
            if "error" in reply:
                sys.exit(f"FAIL: {name}: {reply['error']}")
            if "return" in reply:
                return

    def type(self, text):
        self.process.stdin.write(text.encode())
        self.process.stdin.flush()

    def wait_for(self, expected, start=0):
        """Read serial output until `expected`, a string or a compiled regular
        expression, appears at or after `start`. Returns the regular expression's
        match."""
        if isinstance(expected, str):
            expected = re.compile(re.escape(expected))
        pattern = re.compile(expected.pattern.encode())
        deadline = time.monotonic() + TIMEOUT_SECONDS
        stdout = self.process.stdout
        while not (match := pattern.search(self.output, start)):
            remaining = deadline - time.monotonic()
            ready = remaining > 0 and select.select([stdout], [], [], remaining)[0]
            data = os.read(stdout.fileno(), 4096) if ready else b""
            if not data:
                reason = "QEMU exited" if ready else "timed out"
                sys.exit(
                    f"FAIL: {reason} waiting for {expected.pattern!r}. Output so far:\n"
                    + self.output.decode(errors="replace")
                )
            self.output += data
        return match

    def expected_screen(self):
        """What a terminal of this size would show after the serial output."""
        lines = []
        for line in self.output.decode().split("\r\n"):
            chunks = range(0, max(len(line), 1), self.columns)
            lines += [line[i : i + self.columns] for i in chunks]
        lines[-1] += CURSOR
        return lines[-self.rows :]

    def read_screen(self, font):
        self.command("screendump", filename=self.screenshot_path)
        with open(self.screenshot_path, "rb") as file:
            assert file.readline() == b"P6\n"
            size = file.readline().split()
            assert file.readline() == b"255\n"
            data = file.read()
        assert size == [b"%d" % self.width, b"%d" % self.height], size

        stride, scale = self.width * 3, self.scale
        lines = []
        for row in range(self.rows):
            glyph_rows = [[] for _ in range(self.columns)]
            for y in range(16):
                top = (row * 16 + y) * scale * stride
                # Every pixel of an enlarged font pixel should be the same, so
                # comparing the first and last ones catches scaling mistakes.
                first = data[top : top + stride : 3 * scale]
                bottom = top + (scale - 1) * stride
                last = data[bottom + 3 * (scale - 1) : bottom + stride : 3 * scale]
                assert first == last, "enlarged pixels are uneven"
                for column in range(self.columns):
                    bits = first[column * 8 : column * 8 + 8]
                    value = sum((bit > 127) << (7 - i) for i, bit in enumerate(bits))
                    glyph_rows[column].append(value)
            text = "".join(font.get(tuple(glyph), "\ufffd") for glyph in glyph_rows)
            lines.append(text.rstrip())
        while lines and not lines[-1]:
            lines.pop()
        return lines

    def check_screen(self, font, what):
        # The serial port gets each character first, so the screen may be a
        # moment behind.
        expected = [line.rstrip() for line in self.expected_screen()]
        deadline = time.monotonic() + TIMEOUT_SECONDS
        while (actual := self.read_screen(font)) != expected:
            if time.monotonic() > deadline:
                sys.exit(
                    f"FAIL: {what}: the screen should show:\n"
                    + "\n".join(expected)
                    + "\n\nbut it shows:\n"
                    + "\n".join(actual)
                )
        print(f"  ok: {what}")

    def stop(self):
        self.process.kill()
        self.process.wait()
        self.directory.cleanup()

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.stop()


def test(machine, font):
    size = f"{machine.width}x{machine.height} pixels"
    machine.wait_for("rpi-bare-metal-ai\r\n")
    machine.wait_for("cpu id  0x410fb767\r\n")  # ARM1176JZF-S r0p7
    machine.wait_for("kernel  0x00008000 - ")
    machine.wait_for(f"screen  {size}, {machine.columns}x{machine.rows} characters")
    machine.wait_for("Ready.")
    machine.wait_for("on purpose.\r\n")
    print("  ok: boot messages on the serial port")
    machine.check_screen(font, "same text on the screen")

    # Every character, then a line that wraps, then one that exactly fits.
    start = len(machine.output)
    everything = "".join(chr(c) for c in range(ord(" "), ord("~") + 1))
    everything = everything.replace("!", "")  # that one crashes it
    machine.type(everything + "\r")
    machine.type("w" * (machine.columns + 5) + "\r")
    machine.type("f" * machine.columns + "\rping\r")
    machine.wait_for("ping\r\n", start)
    machine.check_screen(font, "typed text and line wrapping")

    start = len(machine.output)
    machine.type("".join(f"line {i}\r" for i in range(machine.rows + 10)) + "end")
    machine.wait_for("end", start)
    machine.check_screen(font, "scrolling")


CRASHES = {
    "!1": "undefined instruction 0xe7f000f0",
    "!2": "tried to read address 0x00000000: nothing is mapped there",
    "!3": re.compile(r"tried to write address 0x0000\w{4}: not allowed"),
}


def test_crashes(new_machine, font):
    for keys, report in CRASHES.items():
        with new_machine() as machine:
            machine.wait_for("on purpose.\r\n")
            machine.type(keys)
            machine.wait_for("*** Kernel crash: ")
            machine.wait_for(report)
            machine.wait_for(re.compile(r"make where ADDR=0x0000\w{4}\r\n"))
            machine.check_screen(font, f"crash report for {keys}")


def main():
    font = load_font()
    for width, height in DISPLAY_SIZES:
        print(f"{width}x{height} display:")
        with Machine(sys.argv[1:], width, height) as machine:
            test(machine, font)
    print("crashes:")
    test_crashes(lambda: Machine(sys.argv[1:], *DISPLAY_SIZES[1]), font)
    print("PASS: boot test")


main()
