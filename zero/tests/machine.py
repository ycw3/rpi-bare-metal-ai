"""A pretend Raspberry Pi: runs QEMU, types and moves the mouse, and looks at what comes out
of the serial port and what is on the screen. The tests use this.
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
CURSOR = "\u2588"
PROMPT = "/$ "

# What QEMU calls the keys, where that is not just the character.
PLAIN_KEYS = {
    "\r": "ret", "\t": "tab", "\x7f": "backspace", " ": "spc", "-": "minus",
    "=": "equal", "[": "bracket_left", "]": "bracket_right", "\\": "backslash",
    ";": "semicolon", "'": "apostrophe", "`": "grave_accent", ",": "comma", ".": "dot",
    "/": "slash", "\N{UPWARDS WHITE ARROW FROM BAR}": "caps_lock", "\x1b": "esc",
    "↑": "up", "↓": "down", "←": "left", "→": "right", "⌦": "delete", "⇱": "home", "⇲": "end",
}  # fmt: skip
SHIFTED_KEYS = {
    "!": "1", "@": "2", "#": "3", "$": "4", "%": "5", "^": "6", "&": "7", "*": "8",
    "(": "9", ")": "0", "_": "minus", "+": "equal", "{": "bracket_left",
    "}": "bracket_right", "|": "backslash", ":": "semicolon", '"': "apostrophe",
    "~": "grave_accent", "<": "comma", ">": "dot", "?": "slash",
}  # fmt: skip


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
    def __init__(self, name, command, width=1280, height=720, card=None, usb=()):
        """card is an SD card image, which the kernel may change. usb is a list of
        devices, as QEMU's -device option describes them."""
        self.name = name
        self.width, self.height = width, height
        self.scale = max(1, height // 540)
        self.columns = width // (8 * self.scale)
        self.rows = height // (16 * self.scale)
        self.directory = tempfile.TemporaryDirectory()
        self.screenshot_path = os.path.join(self.directory.name, "screen.ppm")
        self.output = bytearray()
        self.position = 0  # how much of it the test has dealt with

        socket_path = os.path.join(self.directory.name, "qmp")
        self.process = subprocess.Popen(
            command
            + ["-display", "none", "-qmp", f"unix:{socket_path},server=on,wait=off"]
            + ["-global", f"bcm2835-fb.xres={width}"]
            + ["-global", f"bcm2835-fb.yres={height}"]
            + (["-drive", f"file={card},if=sd,format=raw"] if card else [])
            + [argument for device in usb for argument in ("-device", device)],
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

    def press(self, text, hold_ms=20):
        """Type on the USB keyboard. A few characters stand for special keys."""
        for c in text:
            if c in SHIFTED_KEYS:
                keys = ["shift", SHIFTED_KEYS[c]]
            elif c.isupper():
                keys = ["shift", c.lower()]
            elif "\x01" <= c <= "\x1a" and c not in "\t\r":
                keys = ["ctrl", chr(ord(c) + 0x60)]
            else:
                keys = [PLAIN_KEYS.get(c, c)]
            self.command(
                "send-key",
                keys=[{"type": "qcode", "data": key} for key in keys],
                **{"hold-time": hold_ms},
            )
            # QEMU waits for this long after each key goes down, and again after it goes up.
            # Without waiting too, other things that a test does would overtake the keys.
            time.sleep(2 * len(keys) * hold_ms / 1000 + 0.005)

    def send_mouse(self, *events):
        self.command("input-send-event", events=list(events))
        time.sleep(0.03)  # each report only says which buttons are down at the moment

    def move_mouse(self, x, y):
        self.send_mouse(
            {"type": "rel", "data": {"axis": "x", "value": x}},
            {"type": "rel", "data": {"axis": "y", "value": y}},
        )

    def press_mouse(self, button):
        self.send_mouse({"type": "btn", "data": {"down": True, "button": button}})

    def release_mouse(self, button):
        self.send_mouse({"type": "btn", "data": {"down": False, "button": button}})

    def wait_for(self, expected, timeout=TIMEOUT_SECONDS):
        """Read serial output until `expected`, a string or a compiled regular
        expression, appears after the end of what the last call found. Returns the
        regular expression's match."""
        if isinstance(expected, str):
            expected = re.compile(re.escape(expected))
        pattern = re.compile(expected.pattern.encode())
        deadline = time.monotonic() + timeout
        stdout = self.process.stdout
        while not (match := pattern.search(self.output, self.position)):
            remaining = deadline - time.monotonic()
            ready = remaining > 0 and select.select([stdout], [], [], remaining)[0]
            data = os.read(stdout.fileno(), 4096) if ready else b""
            if not data:
                reason = "QEMU exited" if ready else "timed out"
                sys.exit(
                    f"FAIL: {self.name}: {reason} waiting for {expected.pattern!r}. Output so far:\n"
                    + self.output.decode(errors="replace")
                )
            self.output += data
        self.position = match.end()
        return match

    def expected_screen(self):
        """What a terminal of this size would show after the serial output."""
        lines = []
        for line in self.output.decode().split("\r\n"):
            chunks = range(0, max(len(line), 1), self.columns)
            lines += [line[i : i + self.columns] for i in chunks]
        lines[-1] += CURSOR
        return lines[-self.rows :]

    def take_screenshot(self):
        """Returns the pixels, with three bytes for each: red, green and blue."""
        self.command("screendump", filename=self.screenshot_path)
        with open(self.screenshot_path, "rb") as file:
            assert file.readline() == b"P6\n"
            size = file.readline().split()
            assert file.readline() == b"255\n"
            data = file.read()
        assert size == [b"%d" % self.width, b"%d" % self.height], size
        return data

    def wait_for_pixel(self, x, y, color):
        """color is a string such as "FF0000"."""
        deadline = time.monotonic() + TIMEOUT_SECONDS
        at = (y * self.width + x) * 3
        while (actual := self.take_screenshot()[at : at + 3].hex().upper()) != color:
            if time.monotonic() > deadline:
                sys.exit(f"FAIL: {self.name}: ({x}, {y}) is {actual} instead of {color}")

    def read_screen(self, font):
        data = self.take_screenshot()
        stride, scale = self.width * 3, self.scale
        lines = []
        for row in range(self.rows):
            glyph_rows = [[] for _ in range(self.columns)]
            for y in range(16):
                top = (row * 16 + y) * scale * stride
                # Every pixel of an enlarged font pixel should be the same, so
                # comparing the first and last ones catches scaling mistakes.
                bottom = top + (scale - 1) * stride
                first, last = [0] * (self.width // scale), None
                for color in range(3):  # text can be in any color
                    part = data[top + color : top + stride : 3 * scale]
                    last = data[bottom + 3 * (scale - 1) + color : bottom + stride : 3 * scale]
                    if part != last:
                        return ["(the pixels of an enlarged letter are uneven)"]
                    first = list(map(max, first, part))
                for column in range(self.columns):
                    bits = first[column * 8 : column * 8 + 8]
                    value = sum((bit > 127) << (7 - i) for i, bit in enumerate(bits))
                    glyph_rows[column].append(value)
            text = "".join(
                # The other way round if the cursor is there.
                font.get(tuple(glyph)) or font.get(tuple(255 - row for row in glyph), "\ufffd")
                for glyph in glyph_rows
            )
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
                    f"FAIL: {self.name}: {what}: the screen should show:\n"
                    + "\n".join(expected)
                    + "\n\nbut it shows:\n"
                    + "\n".join(actual)
                )
        self.passed(what)

    def passed(self, what):
        print(f"ok: {self.name}: {what}\n", end="")  # in one go, for the threads

    def stop(self):
        self.process.kill()
        self.process.wait()
        self.directory.cleanup()

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.stop()
