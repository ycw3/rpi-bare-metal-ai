"""Boots the kernel in QEMU and checks the serial port and the screen.

The screen check takes a screenshot, turns it back into text using the kernel's
own font, and expects it to match everything the serial port printed.

Usage: boot_test.py <build directory> <QEMU command line>
("make test-boot" fills it in)
"""

import concurrent.futures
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
PROMPT = "What is your name? "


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
    def __init__(self, name, command, width=1280, height=720, card=None):
        """card is an SD card image, which the kernel may change."""
        self.name = name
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
            + ["-global", f"bcm2835-fb.yres={height}"]
            + (["-drive", f"file={card},if=sd,format=raw"] if card else []),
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
                    f"FAIL: {self.name}: {reason} waiting for {expected.pattern!r}. Output so far:\n"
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
                    f"FAIL: {self.name}: {what}: the screen should show:\n"
                    + "\n".join(expected)
                    + "\n\nbut it shows:\n"
                    + "\n".join(actual)
                )
        self.passed(what)

    def passed(self, what):
        print(f"ok: {self.name}: {what}")

    def stop(self):
        self.process.kill()
        self.process.wait()
        self.directory.cleanup()

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.stop()


def test_display(machine, font):
    size = f"{machine.width}x{machine.height} pixels"
    machine.wait_for("rpi-bare-metal-ai\r\n")
    machine.wait_for("cpu id  0x410fb767\r\n")  # ARM1176JZF-S r0p7
    machine.wait_for("kernel  0x00008000 - ")
    machine.wait_for(f"screen  {size}, {machine.columns}x{machine.rows} characters")
    machine.wait_for(re.compile(r"mmu     on, \d+ pages available\r\n"))
    machine.wait_for(PROMPT)
    machine.check_screen(font, "boot messages")

    # Every character, then a line that wraps, then one that exactly fits.
    start = len(machine.output)
    everything = "".join(chr(c) for c in range(ord(" "), ord("~") + 1))
    machine.type(everything + "\r")
    machine.type("w" * (machine.columns + 5) + "\r")
    machine.type("f" * (machine.columns - len(PROMPT)) + "\rping\r")
    machine.wait_for("Hello, ping!\r\n" + PROMPT, start)
    machine.check_screen(font, "typed text and line wrapping")

    start = len(machine.output)
    machine.type("".join(f"line {i}\r" for i in range(machine.rows)) + "end\r")
    machine.wait_for("Hello, end!\r\n" + PROMPT, start)
    machine.check_screen(font, "scrolling")


def test_programs(machine, font):
    machine.wait_for("tried to read address 0x00008000: not allowed (at 0x4000")
    machine.passed("a program can't read the kernel's memory")

    machine.wait_for(PROMPT)
    counts = re.findall(rb"process (\d+) counts (\d+)", machine.output)
    order = [pid for pid, _ in counts]
    assert len(order) == 10 and order != sorted(order), counts
    machine.passed("programs take turns")

    machine.type("Bob\x7f\x7fen\r")
    machine.wait_for("Hello, Ben!\r\n")
    machine.passed("backspace")
    machine.type("\x04")
    machine.wait_for("Goodbye!\r\n")
    machine.passed("end of file")


FILES_OUTPUT = """\
/ contains: dev/ sd/ bin/ tmp/ welcome.txt
/welcome.txt: Welcome! This file was built into the kernel.
/missing.txt: error 2
/tmp/demo/notes.txt: Hello, file!
notes.txt has 23 bytes
. contains:
"""


def test_files(machine, font):
    for line in FILES_OUTPUT.splitlines():
        machine.wait_for(line + "\r\n")
    machine.passed("files in memory")


def test_card(new_machine, build):
    """Uses two machines, one after the other, with the same card."""
    with tempfile.TemporaryDirectory() as directory:
        card = os.path.join(directory, "card.img")
        tool = os.path.join(build, "make_card")
        subprocess.check_call(
            [tool, "create", card, "readme.txt=user/card/readme.txt"]
        )
        for count in ("1 time", "2 times"):
            with new_machine("SD card", card=card) as machine:
                machine.wait_for("sd card mounted at /sd\r\n")
                machine.wait_for("/sd contains: readme.txt")
                machine.wait_for(f"This program has run {count}\r\n")
        printed = subprocess.check_output([tool, "print", card, "count.txt"])
        assert printed == b"2\n", printed
        machine.passed("files survive a restart")

    with new_machine("no SD card") as machine:
        machine.wait_for("sd card not available")
        machine.wait_for("Can't open the SD card: error 19\r\n")
        machine.passed("reports it and carries on")


KERNEL_CRASHES = {
    "!1": "undefined instruction 0xe7f000f0",
    "!2": "tried to read address 0x00000000: nothing is mapped there",
    "!3": re.compile(r"tried to write address 0x0000\w{4}: not allowed"),
}


def test_kernel_crash(keys):
    def test(machine, font):
        machine.wait_for(PROMPT)
        machine.type(keys + "\r")
        machine.wait_for("*** Kernel crash: ")
        machine.wait_for(KERNEL_CRASHES[keys])
        machine.wait_for(re.compile(r"make where ADDR=0x0000\w{4}\r\n"))
        machine.check_screen(font, "crash report")

    return test


def main():
    build, *command = sys.argv[1:]
    font = load_font()

    def new_machine(name, *arguments, **options):
        return Machine(name, command, *arguments, **options)

    def run(test, *arguments):
        with new_machine(*arguments) as machine:
            test(machine, font)

    with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool:
        tests = [
            pool.submit(run, test_display, f"{width}x{height} display", width, height)
            for width, height in DISPLAY_SIZES
        ]
        tests += [
            pool.submit(run, test_kernel_crash(keys), f"kernel crash {keys}")
            for keys in KERNEL_CRASHES
        ]
        tests.append(pool.submit(run, test_programs, "programs"))
        tests.append(pool.submit(run, test_files, "files"))
        tests.append(pool.submit(test_card, new_machine, build))
        for test in tests:
            test.result()
    print("PASS: boot test")


main()
