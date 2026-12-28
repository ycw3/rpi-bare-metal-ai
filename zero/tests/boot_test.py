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
PROMPT = "/$ "

# What QEMU calls the keys, where that is not just the character.
PLAIN_KEYS = {
    "\r": "ret", "\t": "tab", "\x7f": "backspace", " ": "spc", "-": "minus",
    "=": "equal", "[": "bracket_left", "]": "bracket_right", "\\": "backslash",
    ";": "semicolon", "'": "apostrophe", "`": "grave_accent", ",": "comma", ".": "dot",
    "/": "slash", "\N{UPWARDS WHITE ARROW FROM BAR}": "caps_lock", "\x1b": "esc",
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

    def press(self, text, hold_ms=30):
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
            time.sleep(hold_ms / 1000 + 0.025)  # QEMU's keyboard has only a small buffer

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

    def wait_for(self, expected):
        """Read serial output until `expected`, a string or a compiled regular
        expression, appears after the end of what the last call found. Returns the
        regular expression's match."""
        if isinstance(expected, str):
            expected = re.compile(re.escape(expected))
        pattern = re.compile(expected.pattern.encode())
        deadline = time.monotonic() + TIMEOUT_SECONDS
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
                first = data[top : top + stride : 3 * scale]
                bottom = top + (scale - 1) * stride
                last = data[bottom + 3 * (scale - 1) : bottom + stride : 3 * scale]
                if first != last:
                    return ["(the pixels of an enlarged letter are uneven)"]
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
        print(f"ok: {self.name}: {what}\n", end="")  # in one go, for the threads

    def stop(self):
        self.process.kill()
        self.process.wait()
        self.directory.cleanup()

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.stop()


def test_display(machine, font):
    machine.wait_for("rpi-bare-metal-ai\r\n")
    machine.wait_for("cpu id  0x410fb767\r\n")  # ARM1176JZF-S r0p7
    machine.wait_for("kernel  0x00008000 - ")
    machine.wait_for(f"screen  {machine.columns}x{machine.rows} characters\r\n")
    machine.wait_for(re.compile(r"mmu     on, \d+ pages available\r\n"))
    machine.wait_for(PROMPT)
    machine.check_screen(font, "boot messages")

    # cat repeats every line. Try every character, then a line that wraps, then one
    # that exactly fits.
    machine.type("cat\r")
    everything = "".join(chr(c) for c in range(ord(" "), ord("~") + 1))
    machine.type(everything + "\r")
    machine.type("w" * (machine.columns + 5) + "\r")
    machine.type("f" * machine.columns + "\rping\r")
    machine.wait_for("ping\r\nping\r\n")
    machine.check_screen(font, "typed text and line wrapping")

    machine.type("".join(f"line {i}\r" for i in range(machine.rows)) + "end\r")
    machine.wait_for("end\r\nend\r\n")
    machine.check_screen(font, "scrolling")


# What the shell should print for each command, exactly.
SHELL = [
    ("echo hello   world", "hello world\n"),
    ("""echo "a  b" 'c $?' d\\ e""", "a  b c $? d e\n"),
    ("nosuch", "nosuch: not found\n"),
    ("echo $?", "127\n"),
    ("cat /nosuch", "cat: /nosuch: No such file or directory\n"),
    ("echo $? ; echo $?", "1\n0\n"),
    ("ls /", "dev/\nsd/\nbin/\ntmp/\nwelcome.txt\n"),
    ("echo one > /tmp/a; echo two >> /tmp/a; cat /tmp/a", "one\ntwo\n"),
    ("wc < /tmp/a", "      2       2       8\n"),
    ("echo three > /tmp/a; cat < /tmp/a | cat | cat", "three\n"),
    ("cat /nosuch | wc",
     "cat: /nosuch: No such file or directory\n      0       0       0\n"),
    ("echo echo from a script > /tmp/s; sh /tmp/s", "from a script\n"),
    ("sh -c 'echo $?; exit 7'; echo $?", "0\n7\n"),
    ("cd /tmp; ls; cd ..", "a\ns\n"),
    ("cd /nosuch", "cd: /nosuch: No such file or directory\n"),
    ("ls |", "sh: a command is missing\n"),
    ("| ls", "sh: a command is missing\n"),
    ("nosuch; echo $?; ; echo no", "nosuch: not found\n127\nsh: a command is missing\n"),
    ("echo >", "sh: a file name is missing after >\n"),
    ("echo 'a", "sh: missing '\n"),
    ("# nothing", ""),
    ("echo no > /dev/null", ""),
    # count is stopped as soon as it writes to a pipe that nobody reads.
    ("count 1000 | echo done", "done\n"),
    ("echo b > /tmp/b; echo c >> /tmp/b; echo a >> /tmp/b; sort < /tmp/b", "a\nb\nc\n"),
    ("sort < /tmp/b | head 1", "a\n"),
    ("ls /bin | grep cat", "cat\ncatch\n"),
    ("mkdir /tmp/d; cp /tmp/b /tmp/d/e; mv /tmp/d/e /tmp/f; cat /tmp/f", "b\nc\na\n"),
    ("rm /tmp/b /tmp/f /tmp/d /nosuch", "/nosuch: No such file or directory\n"),
]

CRASHES = {
    "crash": "tried to read address 0x00008000: not allowed",
    "crash null": "tried to read address 0x00000000: nothing is mapped there",
    "crash code": "tried to write address 0x4000",
    "crash stack": "tried to run code at 0x7f",
}


def run_command(machine, command, expected):
    machine.type(command + "\r")
    machine.wait_for(f"{command}\n{expected}{PROMPT}".replace("\n", "\r\n"))


def run_checks(machine, command):
    """Runs one of the programs that check many things and then report the result."""
    machine.type(command + "\r")
    result = machine.wait_for(re.compile(r"(PASS|FAIL): (\d+) checks, (\d+) failed\r\n"))
    if result[1] != b"PASS":
        sys.exit(f"FAIL: {command}:\n{machine.output.decode()}")
    machine.wait_for(PROMPT)
    machine.passed(f"{command}, {result[2].decode()} checks")


def test_signals(machine, font):
    machine.wait_for(PROMPT)
    run_checks(machine, "signaltest")


def test_working_together(machine, font):
    machine.wait_for(PROMPT)
    run_checks(machine, "ipctest")
    run_checks(machine, "ipctest")


def test_threads(machine, font):
    machine.wait_for(PROMPT)
    run_checks(machine, "threadtest")
    run_checks(machine, "threadtest")  # nothing is left over from the first time


def test_shell(machine, font):
    machine.wait_for(PROMPT)
    for command, expected in SHELL:
        run_command(machine, command, expected)
    machine.passed("commands")

    for command, report in CRASHES.items():
        machine.type(command + "\r")
        machine.wait_for(report)
        machine.wait_for(PROMPT)
        run_command(machine, "echo $?", "139\n")  # 128 + SIGSEGV
    machine.passed("programs that crash")


def test_big_files(build, machine, font):
    """Moves a file of many pages through pipes, files, and both filesystems."""
    machine.wait_for(PROMPT)
    size = os.path.getsize(os.path.join(build, "user/sh.elf"))
    for path in ("/tmp/big", "/sd/big"):
        run_command(machine, f"cat /bin/sh | cat | cat > {path}", "")
        run_command(machine, f"cat {path} {path} > {path}2", "")
        run_command(machine, f"ls -l {path} {path}2", "".join(
            f"{name}:\n{length:8}  {name}\n"
            for name, length in ((path, size), (path + "2", 2 * size))
        ))
    # The copy still works as a program.
    run_command(machine, "/sd/big -c 'echo still works'", "still works\n")
    run_command(machine, "rm /tmp/big /tmp/big2 /sd/big /sd/big2", "")
    machine.passed("big files")

    for directory in ("/tmp", "/sd"):
        run_checks(machine, f"posixtest {directory}")
        run_command(machine, f"ls {directory}", "")


def test_control_keys(machine, font):
    machine.wait_for(PROMPT)
    # A program that is busy, one that is asleep, and one that is waiting for input.
    for command in ("count 1000", "sleep 1000", "cat", "cat | cat"):
        machine.type(command + "\r")
        machine.wait_for(command + "\r\n")
        time.sleep(0.3)
        machine.type("\x03")
        machine.wait_for("^C\r\n" + PROMPT)
        run_command(machine, "echo $?", "130\n")  # 128 + SIGINT
    machine.type("half a comm\x03")
    machine.wait_for("half a comm^C\r\n" + PROMPT)
    machine.passed("Ctrl-C")

    # Programs can catch it, and a half-finished line doesn't survive it.
    machine.type("catch\r")
    machine.wait_for("Press Ctrl-C three times.\r\n")
    for count in range(1, 4):
        machine.type("\x03")
        machine.wait_for(f"Caught it! ({count})\r\n")
    machine.wait_for(PROMPT)
    machine.type("cat\rabc")
    machine.wait_for("cat\r\nabc")
    machine.type("\x03")
    machine.wait_for("^C\r\n" + PROMPT)
    run_command(machine, "echo def", "def\n")
    # Other signals don't disturb the user.
    machine.type("signaltest read\r")
    machine.wait_for("signaltest read\r\n")
    for part in ("one ", "two ", "thrre\x7f\x7fee\r"):
        machine.type(part)
        time.sleep(0.1)
    machine.wait_for("\r\none two three\r\n")
    run_command(machine, "echo $?", "0\n")
    machine.passed("signals that a program catches")

    machine.type("echo Bob\x7f\x7fen\r")
    machine.wait_for("\r\nBen\r\n")
    machine.passed("backspace")

    machine.type("hello\r")
    machine.wait_for("What is your name? ")
    machine.type("\x04")
    machine.wait_for("Goodbye!\r\n" + PROMPT)
    machine.type("\x04")
    machine.wait_for("exit\r\nThe shell has ended. Starting a new one.\r\n" + PROMPT)
    machine.passed("end of input")


def test_processes(machine, font):
    machine.wait_for(PROMPT)
    machine.type("count & count\r")
    # The shell only reports the first one when it is about to show a prompt.
    machine.wait_for(re.compile(r"counts 5\r\n[\s\S]*counts 5\r\n"))
    time.sleep(0.1)  # they only end when they get their turn
    machine.type("\r")
    machine.wait_for("finished")
    order = [pid for pid in re.findall(rb"process (\d+) counts", machine.output)]
    assert len(order) == 10 and order != sorted(order), order
    machine.passed("programs take turns")

    machine.type("sleep 1000 &\r")
    pid = machine.wait_for(re.compile(r"\[(\d+)\]\r\n"))[1].decode()
    time.sleep(0.3)  # until then, it may still be a copy of the shell
    machine.type("ps\r")
    machine.wait_for(re.compile(rf" {pid} +\d+ +{pid} +1 (waiting|running) +sleep\r\n"))
    # That can be the next prompt or the one after it.
    machine.type(f"kill {pid}\r")
    if not machine.wait_for(re.compile(rf"kill {pid}\r\n(.*finished\r\n)?/\$ "))[1]:
        time.sleep(0.1)
        machine.type("\r")
        machine.wait_for(f"[{pid}] finished\r\n" + PROMPT)
    machine.passed("background processes")

    # A process whose parent has ended goes to init. Starting it also takes away its
    # chance to be waited for by the shell.
    machine.type("sh -c 'sleep 1 &'\r")
    machine.wait_for(re.compile(r"\[\d+\]\r\n/\$ "))
    for _ in range(TIMEOUT_SECONDS):
        time.sleep(1)
        machine.type("ps\r")
        listing = machine.wait_for(re.compile(r"  pid parent(.*\r\n)*/\$ "))[0]
        if b"sleep" not in listing:
            break
    else:
        sys.exit(f"FAIL: {machine.name}: an orphan is still there: {listing}")
    machine.passed("orphans")

    def available():
        machine.type("free\r")
        return machine.wait_for(re.compile(r"(\d+) pages of"))[1]

    before = available()
    for i in range(20):
        machine.type("cat /bin/sh | cat | wc; crash; nosuch; ls /bin > /tmp/x\r")
        machine.wait_for("nosuch: not found\r\n" + PROMPT)
    machine.type("count 1000 | cat\r")
    machine.wait_for("counts 2\r\n")
    machine.type("\x03")
    machine.wait_for("^C\r\n" + PROMPT)
    after = available()
    # /tmp/x itself takes two pages: one that describes it and one for its contents.
    assert int(before) - int(after) == 2, (before, after)
    machine.passed("no memory leaks")


def test_fuzz(machine, font):
    machine.wait_for(PROMPT)
    machine.type("fuzz 1 3000\r")
    machine.wait_for("3000 random calls in 60 processes")
    machine.wait_for(PROMPT)
    run_command(machine, "echo still here", "still here\n")
    machine.passed("random system calls")


def test_card(new_machine, build):
    """Uses two machines, one after the other, with the same card."""
    with tempfile.TemporaryDirectory() as directory:
        card = os.path.join(directory, "card.img")
        tool = os.path.join(build, "make_card")
        subprocess.check_call(
            [tool, "create", card, "readme.txt=user/card/readme.txt"]
            + [f"bin/greet={build}/user/echo.elf"]
        )
        for count in ("1 time", "2 times"):
            with new_machine("SD card", card=card) as machine:
                machine.wait_for("sd card mounted at /sd\r\n")
                machine.wait_for(PROMPT)
                machine.type("card\r")
                machine.wait_for("/sd contains: readme.txt bin/")
                machine.wait_for(f"This program has run {count}\r\n")
                machine.wait_for(PROMPT)
                run_command(machine, "greet from the card", "from the card\n")
        printed = subprocess.check_output([tool, "print", card, "count.txt"])
        assert printed == b"2\n", printed
        machine.passed("files survive a restart")
        machine.passed("programs run from the card")

    with new_machine("no SD card") as machine:
        machine.wait_for("sd card not available")
        machine.wait_for(PROMPT)
        run_command(machine, "ls /sd", "ls: /sd: No such device\n")
        machine.passed("reports it and carries on")


def test_files(machine, font):
    machine.wait_for(PROMPT)
    run_command(machine, "files", """\
/ contains: dev/ sd/ bin/ tmp/ welcome.txt
/welcome.txt: Welcome! This file was built into the kernel.
/missing.txt: No such file or directory
/tmp/demo/notes.txt: Hello, file!
notes.txt has 23 bytes
. contains:
""")
    machine.passed("files in memory")


CAPS_LOCK = "\N{UPWARDS WHITE ARROW FROM BAR}"


def test_keyboard(machine, font):
    machine.wait_for(re.compile(r"usb     keyboard connected \(\w+:\w+, \w+ speed\)\r\n"))
    machine.wait_for(PROMPT)
    machine.press("echo 'Hello, USB!' | wc\r")
    machine.wait_for("      1       2      12\r\n" + PROMPT)

    machine.press("cat\r")
    machine.wait_for("cat\r\n")
    everything = "".join(chr(c) for c in range(ord(" "), ord("~") + 1))
    machine.press(everything + "\r")
    machine.wait_for(f"{everything}\r\n{everything}\r\n")
    machine.press("abd\x7fc" + CAPS_LOCK + "abc1" + CAPS_LOCK + "c\r")
    machine.wait_for("\r\nabcABC1c\r\n")
    machine.passed("every character")

    machine.press("x", hold_ms=1000)
    machine.press("\r")
    count = len(machine.wait_for(re.compile(r"\r\n(x+)\r\n"))[1])
    assert 5 <= count <= 40, count
    machine.passed("holding a key")

    machine.press("\x03")
    machine.wait_for("^C\r\n" + PROMPT)
    machine.passed("Ctrl-C")


def test_picture(machine, font):
    machine.wait_for(PROMPT)
    machine.type("picture\r")
    machine.wait_for("Press any key.\r\n")
    for x, y, color in [
        (30, 30, "000000"), (630, 470, "008080"), (246, 30, "FF0000"),  # colors
        (21, 60, "FFFFFF"), (418, 288, "808080"), (100, 200, "C0C0C0"),  # edges
        (315, 211, "C0C0C0"), (404, 241, "00FF00"), (406, 241, "C0C0C0"),  # clipping
    ]:  # fmt: skip
        machine.wait_for_pixel(x, y, color)
    machine.passed("drawing on the screen")

    machine.press("x")
    machine.wait_for(PROMPT)
    machine.check_screen(font, "the text comes back")
    run_command(machine, "ls /dev", "console\nnull\ninput\nscreen\n")

    # A crash of the kernel is more important than the picture.
    machine.type("picture &\r")
    machine.wait_for("Press any key.\r\n")
    machine.wait_for_pixel(630, 470, "008080")
    machine.type("picture; crash kernel 2\r")
    machine.wait_for("/dev/screen: Resource busy\r\n")  # it has only one user at a time
    machine.wait_for(re.compile(r"make where ADDR=0x000\w{5}\r\n"))
    machine.check_screen(font, "a crash while a program has the screen")


def test_mouse(machine, font):
    machine.wait_for(re.compile(r"usb     keyboard connected"))
    machine.wait_for(re.compile(r"usb     mouse connected \(\w+:\w+, \w+ speed\)\r\n"))
    machine.wait_for(PROMPT)
    machine.type("events\r")
    machine.wait_for("Press Escape to stop.\r\n")

    # Large movements arrive in several pieces.
    machine.move_mouse(300, -20)
    machine.wait_for("mouse at 300,-20\r\n")
    machine.press_mouse("left")
    machine.wait_for("mouse at 300,-20 left\r\n")
    machine.move_mouse(-5, 40)
    machine.wait_for("mouse at 295,20 left\r\n")
    machine.release_mouse("left")
    machine.wait_for("mouse at 295,20\r\n")
    machine.press_mouse("right")
    machine.wait_for("mouse at 295,20 right\r\n")
    machine.release_mouse("right")
    machine.press_mouse("wheel-down")
    machine.wait_for("wheel 1\r\n")
    machine.release_mouse("wheel-down")

    # Keys go to the program too, not to the terminal.
    machine.press("A")
    machine.wait_for(re.compile(
        r"key e1 down\r\nkey 04 down 'A'\r\nkey (04|e1) up\r\nkey (04|e1) up\r\n"
    ))
    machine.press("\x1b")
    machine.wait_for("key 29 down\r\n" + PROMPT)
    machine.press("echo back\r")
    machine.wait_for("echo back\r\nback\r\n" + PROMPT)
    machine.passed("events")


def test_plugging(machine, font):
    machine.wait_for("usb     nothing is plugged in\r\n")
    machine.wait_for(PROMPT)
    for port, name in ("1", "first"), ("1", "second"):
        machine.command("device_add", driver="usb-kbd", id=name, port=port, usb_version=1)
        machine.wait_for("[kernel] usb     keyboard connected")
        machine.press(f"echo {name}\r")
        machine.wait_for(f"echo {name}\r\n{name}\r\n" + PROMPT)
        machine.command("device_del", id=name)
        machine.wait_for("[kernel] usb     keyboard disconnected")
    machine.passed("in and out again")

    machine.command("device_add", driver="usb-hub", id="hub", port="1")
    machine.wait_for("[kernel] usb     hub with 8 ports")
    machine.command("device_add", driver="usb-kbd", id="third", port="1.4", usb_version=1)
    machine.wait_for("[kernel] usb     keyboard connected")
    machine.press("echo third\r")
    machine.wait_for("echo third\r\nthird\r\n" + PROMPT)
    machine.command("device_del", id="third")
    machine.wait_for("[kernel] usb     keyboard disconnected")
    machine.command("device_add", driver="usb-kbd", id="fourth", port="1.2", usb_version=1)
    machine.wait_for("[kernel] usb     keyboard connected")
    machine.press("ps\r")
    machine.wait_for(re.compile(r" 2 +0 +2 +1 \w+ +usb\r\n"))
    machine.wait_for(PROMPT)
    machine.passed("behind a hub")

    # A second device, while the first one keeps working.
    machine.command("device_add", driver="usb-mouse", id="mouse", port="1.5", usb_version=1)
    machine.wait_for("[kernel] usb     mouse connected")
    machine.press("echo both\r")
    machine.wait_for("echo both\r\nboth\r\n" + PROMPT)
    machine.command("device_del", id="mouse")
    machine.wait_for("[kernel] usb     mouse disconnected")
    machine.press("echo one\r")
    machine.wait_for("echo one\r\none\r\n" + PROMPT)
    machine.passed("two devices")

    # The process that watches for changes can't be stopped.
    run_command(machine, "kill 2", "")
    machine.type("ps\r")
    machine.wait_for(re.compile(r" 2 +0 +2 +1 \w+ +usb\r\n"))
    machine.passed("kernel processes can't be stopped")


USB_SETUPS = {
    "USB keyboard": ["usb-kbd,port=1,usb_version=1"],
    "USB keyboard at high speed": ["usb-kbd,port=1"],
    "USB keyboard behind two hubs": [
        "usb-hub,port=1",
        "usb-hub,port=1.2",
        "usb-mouse,port=1.1,usb_version=1",
        "usb-kbd,port=1.2.4,usb_version=1",
    ],
}

KERNEL_CRASHES = {
    "1": "undefined instruction 0xe7f000f0",
    "2": "tried to read address 0x00000000: nothing is mapped there",
    "3": re.compile(r"tried to write address 0x000\w{5}: not allowed"),
}


def test_kernel_crash(number):
    def test(machine, font):
        machine.wait_for(PROMPT)
        machine.type(f"crash kernel {number}\r")
        machine.wait_for("*** Kernel crash: ")
        machine.wait_for(KERNEL_CRASHES[number])
        machine.wait_for(re.compile(r"make where ADDR=0x000\w{5}\r\n"))
        machine.check_screen(font, "crash report")

    return test


def test_with_card(new_machine, build, font):
    with tempfile.TemporaryDirectory() as directory:
        card = os.path.join(directory, "card.img")
        subprocess.check_call([os.path.join(build, "make_card"), "create", card])
        with new_machine("SD card and memory", card=card) as machine:
            test_big_files(build, machine, font)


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
            pool.submit(run, test_kernel_crash(number), f"kernel crash {number}")
            for number in KERNEL_CRASHES
        ]
        tests.append(pool.submit(run, test_shell, "shell"))
        tests.append(pool.submit(run, test_control_keys, "control keys"))
        tests.append(pool.submit(run, test_processes, "processes"))
        tests.append(pool.submit(run, test_files, "files"))
        tests.append(pool.submit(run, test_signals, "signals"))
        tests.append(pool.submit(run, test_threads, "threads"))
        tests.append(pool.submit(run, test_working_together, "processes that work together"))
        tests.append(pool.submit(run, test_fuzz, "fuzz"))
        tests.append(pool.submit(run, test_plugging, "plugging in"))
        tests += [
            pool.submit(run, test_keyboard, name, 1280, 720, None, devices)
            for name, devices in USB_SETUPS.items()
        ]
        devices = ["usb-hub,port=1", "usb-kbd,port=1.1,usb_version=1",
                   "usb-mouse,port=1.2,usb_version=1"]
        tests.append(pool.submit(run, test_mouse, "mouse", 1280, 720, None, devices))
        tests.append(pool.submit(run, test_picture, "picture", 640, 480, None, devices))
        tests.append(pool.submit(test_with_card, new_machine, build, font))
        tests.append(pool.submit(test_card, new_machine, build))
        for test in tests:
            test.result()
    print("PASS: boot test")


main()
