"""Uses the window system in QEMU with a mouse and a keyboard, like a person would.

To know what is on the screen, it draws the text that it is looking for with the same fonts,
and searches the screenshot for exactly those pixels.

Usage: gui_test.py <build directory> <QEMU command line>
("make test-gui" fills it in; "make test-gui ONLY=Notepad" runs one of them)
"""

import concurrent.futures
import os
import re
import subprocess
import sys
import tempfile
import time
import traceback

from machine import PROMPT, TIMEOUT_SECONDS, Machine

BLACK, WHITE, NAVY, SILVER = "000000", "FFFFFF", "000080", "C0C0C0"

USB = [
    "usb-hub,port=1",
    "usb-kbd,port=1.1,usb_version=1",
    "usb-mouse,port=1.2,usb_version=1",
]


def load_fonts():
    """Returns {font: {character: (width, rows)}}. The leftmost pixel is the highest bit."""
    directory = os.path.join(os.path.dirname(__file__), "../user/gui")
    with open(os.path.join(directory, "fonts.c")) as file:
        source = file.read()
    fonts = {}
    for name in ("bold", "plain"):
        table = re.search(rf"{name}_glyphs\[.*?\] = \{{\n(.*?)\n\}};", source, re.DOTALL)[1]
        glyphs = re.findall(r"\{ (\d+), \{ (.*?) \} \},", table, re.DOTALL)
        assert len(glyphs) == 95, (name, len(glyphs))
        fonts[name] = {
            chr(32 + i): (int(width), [int(row, 0) for row in rows.replace("\n", " ").split(",")])
            for i, (width, rows) in enumerate(glyphs)
        }
    with open(os.path.join(directory, "../../kernel/font.c")) as file:
        rows = [int(value, 16) << 8 for value in re.findall(r"0x([0-9a-f]{2}),", file.read())]
    fonts["fixed"] = {chr(32 + i): (8, rows[i * 16 : i * 16 + 16]) for i in range(95)}
    return fonts


FONTS = load_fonts()


def draw_text(text, font):
    """Returns rows of "1" and "0"."""
    glyphs = [FONTS[font][c] for c in text]
    return [
        "".join(f"{rows[y]:016b}"[:width] for width, rows in glyphs)
        for y in range(len(glyphs[0][1]))
    ]


class Desktop(Machine):
    """A machine where the window system is running. (x, y) are always pixels."""

    def start(self, command="win"):
        self.wait_for(PROMPT)
        self.type(f"{command} &\r")
        self.wait_for(PROMPT)
        self.x = self.y = 200  # where the pointer is at first

    def move_to(self, x, y):
        self.move_mouse(x - self.x, y - self.y)
        # Large movements take several reports, 100 times a second.
        time.sleep(0.05 + max(abs(x - self.x), abs(y - self.y)) / 127 * 0.015)
        self.x, self.y = x, y

    def click(self, x, y, button="left", times=1):
        self.move_to(x, y)
        for _ in range(times):
            self.press_mouse(button)
            self.release_mouse(button)

    def drag(self, x, y, to_x, to_y):
        self.move_to(x, y)
        self.press_mouse("left")
        self.move_to((x + to_x) // 2, (y + to_y) // 2)
        self.move_to(to_x, to_y)
        self.release_mouse("left")

    def press_keys(self, *keys):
        """All at the same time, with QEMU's names for them."""
        self.command(
            "send-key",
            keys=[{"type": "qcode", "data": key} for key in keys],
            **{"hold-time": 20},
        )
        time.sleep(2 * len(keys) * 0.02 + 0.02)

    def find_text(self, text, color=BLACK, font="bold"):
        """Returns the places of this text, as (x, y) of the middle, from top to bottom."""
        data = self.take_screenshot()
        wanted = bytes.fromhex(color)
        pattern = draw_text(text, font)
        first = next(y for y, row in enumerate(pattern) if "1" in row)
        width, stride = len(pattern[0]), self.width * 3
        cache = {}

        def bits(y):
            if y not in cache:
                row = data[y * stride : (y + 1) * stride] if 0 <= y < self.height else b""
                cache[y] = "".join(
                    "1" if row[i : i + 3] == wanted else "0" for i in range(0, len(row), 3)
                )
            return cache[y]

        found = []
        for y in range(self.height):
            x = bits(y).find(pattern[first])
            while x >= 0:
                if all(
                    bits(y - first + i)[x : x + width] == row
                    for i, row in enumerate(pattern)
                    if "1" in row
                ):
                    found.append((x + width // 2, y - first + len(pattern) // 2))
                x = bits(y).find(pattern[first], x + 1)
        return found

    def wait_for_text(self, text, color=BLACK, font="bold", count=1, where=lambda x, y: True):
        """Waits until the text is there this many times, counting only the places that
        `where` accepts. Returns the first one."""
        start = time.monotonic()
        while (
            len(found := [at for at in self.find_text(text, color, font) if where(*at)]) != count
        ):
            if time.monotonic() > start + 0.5 and len(found) < count:
                self.move_to(self.width - 5, self.height - 20)  # it may cover the text
            if time.monotonic() > start + TIMEOUT_SECONDS:
                self.fail(f"{text!r} is there {len(found)} times instead of {count}")
        return found[0] if found else None

    def click_text(self, text, times=1, **options):
        self.click(*self.wait_for_text(text, **options), times=times)

    def fail(self, reason):
        # Look at who called this too: that is the step that didn't work.
        lines = [frame.lineno for frame in traceback.extract_stack() if frame.name.startswith("test")]
        path = os.path.abspath(f"{sys.argv[1]}/failed-{self.name.replace(' ', '-')}.ppm")
        self.command("screendump", filename=path)
        sys.exit(f"FAIL: {self.name}, line {lines[-1]}: {reason}. The screen is in {path}")

    def run_command(self, command, expected):
        """In the shell, which is still there on the serial port."""
        self.type(command + "\r")
        self.wait_for(f"{command}\n{expected}{PROMPT}".replace("\n", "\r\n"))


# In every window, the title bar is 18 pixels high, inside a border of 4 pixels. The first
# window opens at (40, 30), and each further one 28 pixels away from the last.


def test_windows(desktop):
    desktop.start("win doodle")
    title = desktop.wait_for_text("Doodle", color=WHITE)

    # Move it by its title bar, but not where the pointer would cover the text. While that
    # happens, only an outline moves.
    desktop.drag(title[0] + 80, title[1], title[0] + 140, title[1] + 25)
    desktop.wait_for_text(
        "Doodle", color=WHITE, where=lambda x, y: (x, y) == (title[0] + 60, title[1] + 25)
    )
    # The window is at (100, 55) now. Draw something.
    desktop.drag(200, 200, 300, 200)
    desktop.wait_for_pixel(250, 200, BLACK)
    desktop.wait_for_pixel(250, 210, WHITE)

    # Make it larger from the right side, and smaller from the bottom left corner.
    right, bottom = 100 + 488 - 2, 55 + 355 - 2
    desktop.wait_for_pixel(right + 10, 300, SILVER)
    desktop.drag(right, 300, right + 40, 300)
    desktop.wait_for_pixel(right + 30, 300, "808080")  # outside of the paper
    desktop.drag(102, bottom, 142, bottom - 60)
    desktop.wait_for_pixel(110, 200, SILVER)
    desktop.wait_for_pixel(300, bottom - 20, SILVER)
    desktop.passed("moving, resizing and drawing")

    # Maximize and back, with the button and with a double click.
    right = 626 + 2
    desktop.click(right - 12, 55 + 13)
    desktop.wait_for_pixel(2, 440, "808080")
    desktop.wait_for_pixel(5, 200, WHITE)
    desktop.click(200, 8, times=2)
    desktop.wait_for_pixel(2, 440, SILVER)
    desktop.wait_for_text("Doodle", color=WHITE)

    # Minimize, and back.
    desktop.click(right - 32, 55 + 13)
    icon = desktop.wait_for_text("Doodle", font="plain", where=lambda x, y: y > 440)
    desktop.click(icon[0], icon[1] - 20, times=2)
    desktop.wait_for_text("Doodle", color=WHITE)

    # The same with the menu in the corner. The first item is disabled.
    desktop.click(142 + 12, 55 + 13)
    desktop.wait_for_text("Restore".replace("R", ""), color="808080")
    desktop.click_text("Mi")
    desktop.wait_for_text("Doodle", font="plain")
    desktop.press_keys("alt", "tab")
    desktop.wait_for_text("Doodle", color=WHITE)
    desktop.passed("maximizing and minimizing")

    # The drawing has survived all of that. When the program ends, so does everything.
    desktop.wait_for_pixel(260, 200, BLACK)
    desktop.click(142 + 12, 55 + 13)
    desktop.click_text("lose")
    desktop.type("\r")
    desktop.wait_for("finished")
    desktop.wait_for_pixel(300, 300, BLACK)
    desktop.passed("closing")


def test_many_programs(desktop):
    # The pauses make sure that the windows open in this order.
    desktop.start("win sh -c 'doodle & sleep 1; doodle & sleep 1; doodle; sleep 1000'")
    desktop.wait_for_text("Doodle", count=2)  # these are inactive
    desktop.wait_for_text("Doodle", color=WHITE)
    # Bring the first one to the front.
    desktop.click(50, 250)
    desktop.wait_for_text("Doodle", color=WHITE, where=lambda x, y: y < 50)
    desktop.wait_for_pixel(150, 230, WHITE)
    desktop.press_keys("alt", "tab")
    desktop.wait_for_text("Doodle", color=WHITE, where=lambda x, y: y > 80)
    desktop.passed("switching between programs")

    # End one from the outside, and one by asking it.
    desktop.type("ps\r")
    listing = desktop.wait_for(re.compile(r"  pid parent(.*\r\n)*/\$ "))[0].decode()
    pids = [int(line.split()[0]) for line in listing.splitlines() if "doodle" in line]
    assert len(pids) == 3, listing
    desktop.run_command(f"kill {pids[0]}", "")
    desktop.wait_for_text("Doodle", count=1)
    desktop.press_keys("alt", "f4")
    desktop.wait_for_text("Doodle", count=0)
    desktop.wait_for_text("Doodle", color=WHITE)
    desktop.passed("ending programs")

    # One that is stuck doesn't get in the way of the others, and can be closed all the same.
    desktop.run_command("echo still here", "still here\n")
    desktop.type("crash window &\r")
    desktop.wait_for_text("Stuck", color=WHITE)
    desktop.press_keys("alt", "tab")
    x, y = desktop.wait_for_text("Doodle", color=WHITE)
    desktop.drag(x + 80, y, x + 90, y + 200)
    desktop.wait_for_text("Doodle", color=WHITE, where=lambda _, now: now == y + 200)
    desktop.press_keys("alt", "tab")
    desktop.wait_for_text("Stuck", color=WHITE)
    desktop.press_keys("alt", "f4")
    time.sleep(0.3)
    desktop.wait_for_text("Stuck", color=WHITE)  # it didn't notice
    desktop.press_keys("alt", "f4")
    desktop.wait_for_text("Stuck", color=WHITE, count=0)
    desktop.passed("a program that is stuck")

    # If the window server itself ends, the text screen comes back.
    desktop.type("ps\r")
    server = desktop.wait_for(re.compile(r" (\d+) +\d+ +\d+ +\d+ \w+ +win\r\n"))[1].decode()
    desktop.wait_for(PROMPT)
    # The shell may notice that it has ended before the next prompt, or after it.
    desktop.type(f"kill {server}\r")
    desktop.wait_for(re.compile(rf"kill {server}\r\n(.*finished\r\n)?/\$ "))
    desktop.wait_for_pixel(300, 460, BLACK)
    time.sleep(0.5)
    desktop.type("ps\r")
    listing = desktop.wait_for(re.compile(r"  pid parent(.*\r\n)*/\$ "))[0].decode()
    # Some may still be listed as "ended", because their parent hasn't asked about them.
    assert not re.search(r"(running|waiting) +doodle", listing), listing
    desktop.passed("ending the window server")


def test_notepad(desktop):
    desktop.start("win notepad")
    desktop.wait_for_text("Notepad - (Untitled)", color=WHITE)
    desktop.press("one two\rTHREE\r\tfour")
    desktop.wait_for_text("THREE", font="fixed")

    # Save it with the menu, in a directory that the dialog has to be told about.
    desktop.click_text("ile")
    desktop.click_text("ave", count=2)  # the underlined S and then "Save As" below
    desktop.wait_for_text("Save As", color=WHITE)
    desktop.press("/tmp\r")
    desktop.wait_for_text("/tmp", font="plain")
    desktop.press("a.txt\r")
    desktop.wait_for_text("Notepad - a.txt", color=WHITE)
    desktop.run_command("cat /tmp/a.txt; echo", "one two\nTHREE\n\tfour\n")
    desktop.passed("saving")

    # The clipboard, with the keyboard and with the mouse. A double click selects a word.
    x, y = desktop.wait_for_text("one", font="fixed")
    desktop.click(x, y, times=2)
    desktop.wait_for_text("one", font="fixed", color=WHITE)
    desktop.press_keys("ctrl", "x")
    desktop.press_keys("ctrl", "end")
    desktop.press_keys("ctrl", "v")
    desktop.press_keys("ctrl", "v")
    desktop.wait_for_text("fouroneone", font="fixed")
    desktop.press_keys("ctrl", "z")
    desktop.wait_for_text("fouroneone", font="fixed", count=0)
    desktop.drag(x - 11, y, x + 40, y + 17)
    desktop.press_keys("delete")
    desktop.press_keys("ctrl", "s")
    desktop.run_command("cat /tmp/a.txt; echo", "\n\tfourone\n")
    desktop.passed("selecting, cutting and pasting")

    # A longer text, for scrolling and searching.
    desktop.run_command("ls /bin > /tmp/b; ls -l /bin >> /tmp/b; cat /tmp/b > /tmp/a.txt", "")
    desktop.press_keys("ctrl", "o")
    desktop.wait_for_text("Open", color=WHITE)
    desktop.click_text("b", times=2)
    desktop.wait_for_text("Notepad - b", color=WHITE)
    desktop.wait_for_text("card", font="fixed")
    desktop.press_keys("ctrl", "f")
    desktop.press("DOODLE\r")
    desktop.wait_for_text("doodle", font="fixed", color=WHITE)
    desktop.press_keys("f3")
    desktop.wait_for_text("threadtest", font="fixed")  # near the end of the first list
    desktop.wait_for_text("doodle", font="fixed", color=WHITE)
    desktop.press_keys("f3")
    desktop.click_text("OK")  # there is no third one
    right, top = 40 + 508 - 4, 72
    desktop.drag(right - 9, top + 142, right - 9, top)  # the box in the scroll bar
    desktop.wait_for_text("catch", font="fixed")
    desktop.wait_for_text("threadtest", font="fixed", count=0)
    desktop.press_keys("ctrl", "end")
    desktop.wait_for_text("catch", font="fixed", count=0)
    desktop.press_keys("ctrl", "home")
    desktop.wait_for_text("card", font="fixed")
    desktop.click(right - 9, top + 290)  # the arrow at the bottom
    desktop.wait_for_text("card", font="fixed", count=0)
    desktop.passed("opening, scrolling and searching")

    # Closing it asks about changes.
    desktop.press("x")
    desktop.press_keys("alt", "f4")
    desktop.wait_for_text("Do you want to save the changes?")
    desktop.press("\x1b")
    desktop.wait_for_text("Do you want to save the changes?", count=0)
    desktop.press_keys("alt", "f")
    desktop.press("x")  # Exit
    desktop.wait_for_text("Do you want to save the changes?")
    desktop.press("n")
    desktop.wait_for_pixel(620, 470, BLACK)
    desktop.passed("closing")


def test_terminal(desktop):
    light = {"color": "D0D0D0", "font": "fixed"}
    desktop.start("win terminal")
    desktop.wait_for_text("/$ ", **light)
    desktop.press("echo typed; ps | wc\r")
    desktop.wait_for_text("typed", count=2, **light)
    desktop.press("count 1000\r")
    desktop.wait_for_text("counts 3", **light)
    desktop.press_keys("ctrl", "c")
    desktop.wait_for_text("^C", **light)
    desktop.press("echo $?\r")
    desktop.wait_for_text("130", **light)
    desktop.passed("running programs")

    # More than fits, then back up with the wheel and down by typing.
    desktop.press("ls /bin\r")
    desktop.wait_for_text("winfile", **light)  # the last one
    desktop.wait_for_text("typed", count=0, **light)
    desktop.move_to(300, 200)
    for _ in range(12):
        desktop.press_mouse("wheel-up")
        desktop.release_mouse("wheel-up")
    desktop.wait_for_text("typed", count=2, **light)
    desktop.press("cat\r")
    desktop.wait_for_text("typed", count=0, **light)
    desktop.passed("scrolling")

    # An editor uses the whole window, and the text from before comes back.
    desktop.press_keys("ctrl", "d")
    desktop.press("echo before\r")
    desktop.press("vi /tmp/a.py\r")
    desktop.wait_for_text("before", count=0, **light)
    desktop.press("ifor i in range(3):\r    pass\x1b")
    desktop.wait_for_text("i ", **light)
    desktop.wait_for_text("for", color="C0A040", font="fixed")
    desktop.press("↑⇲a # here\x1b")
    desktop.wait_for_text("# here", color="40B0B0", font="fixed")
    desktop.press(":wq\r")
    desktop.wait_for_text("before", count=2, **light)
    desktop.press("cat /tmp/a.py\r")
    desktop.wait_for_text("for i in range(3): # here", **light)
    desktop.press("resize\r")
    desktop.wait_for_text("25 rows, 76 columns", **light)
    desktop.passed("an editor")
    desktop.press("cat\r")

    # Copy a word from Notepad into cat, which repeats it.
    desktop.run_command("echo copied > /tmp/c", "")
    desktop.type("notepad /tmp/c &\r")
    desktop.wait_for_text("Notepad - c", color=WHITE)
    x, y = desktop.wait_for_text("copied", font="fixed")
    desktop.click(x, y, times=2)
    desktop.press_keys("ctrl", "c")
    desktop.press_keys("alt", "f4")
    desktop.wait_for_text("Terminal", color=WHITE)
    desktop.click_text("dit")
    desktop.click_text("aste")
    desktop.press("\r")
    desktop.wait_for_text("copied", count=2, **light)
    desktop.passed("pasting")

    # The window closes together with the shell.
    desktop.press_keys("ctrl", "d")
    desktop.press("exit\r")
    desktop.wait_for_pixel(620, 470, BLACK)
    desktop.passed("closing")


def test_program_manager(desktop):
    small = {"font": "plain"}
    desktop.start()
    desktop.wait_for_text("Program Manager", color=WHITE)
    desktop.wait_for_text("File Manager", color=WHITE, **small)  # selected

    # Programs open next to it, and are closed again.
    desktop.click_text("Doodle", times=2, **small)
    desktop.wait_for_text("Doodle", color=WHITE)
    desktop.press_keys("alt", "f4")
    desktop.wait_for_text("Program Manager", color=WHITE)
    desktop.click_text("Processes", times=2, **small)
    light = {"color": "D0D0D0", "font": "fixed"}
    desktop.wait_for_text("[The program has ended.]", **light)
    desktop.wait_for_text("progman", **light)
    desktop.press_keys("alt", "f4")
    desktop.passed("starting programs")

    # Groups are windows too. Minimize one, move another one, and arrange them again.
    x, y = desktop.wait_for_text("Demos", color=WHITE)
    desktop.click(x + 268, y)  # the second button from the right
    desktop.wait_for_text("Mandelbrot", count=0, **small)
    desktop.click_text("Demos", times=2, color=WHITE, **small)
    desktop.wait_for_text("Mandelbrot", **small)
    x, y = desktop.wait_for_text("Accessories")
    desktop.drag(x + 60, y, x + 40, y + 100)
    desktop.wait_for_text("Accessories", color=WHITE, where=lambda _, now: now == y + 100)
    desktop.click_text("indow")
    desktop.click_text("ile", where=lambda x, y: y > 60)
    desktop.wait_for_text("Accessories", color=WHITE, where=lambda _, now: now == y)
    desktop.passed("groups")

    # With the keyboard, and with a command that doesn't exist.
    desktop.press_keys("alt", "w")
    desktop.press("1")
    desktop.wait_for_text("Main", color=WHITE)
    desktop.press_keys("right")
    desktop.press_keys("right")
    desktop.press("\r")
    desktop.wait_for_text("Notepad - welcome.txt", color=WHITE)
    desktop.press_keys("alt", "f4")
    desktop.press_keys("alt", "f")
    desktop.press("r")
    desktop.wait_for_text("Command Line:")
    desktop.press("nosuch\r")
    desktop.wait_for_text("Cannot start nosuch.")
    desktop.press("\r")
    desktop.passed("the keyboard")

    # The end asks first.
    desktop.press_keys("alt", "f4")
    desktop.wait_for_text("This will end your session.")
    desktop.click_text("Cancel")
    desktop.wait_for_text("This will end your session.", count=0)
    desktop.press_keys("alt", "f4")
    desktop.click_text("OK")
    desktop.wait_for_pixel(300, 460, BLACK)
    desktop.passed("ending the session")


def test_file_manager(desktop):
    desktop.start("win winfile")
    desktop.wait_for_text("File Manager - /", color=WHITE)
    desktop.wait_for_text("welcome.txt")
    desktop.wait_for_text("bin", color=WHITE)  # on the right, where it is selected

    # On the left, a double click opens a directory. On the right, it goes there.
    desktop.click_text("tmp", times=2, where=lambda x, y: x < 280)
    desktop.wait_for_text("File Manager - /tmp", color=WHITE)
    desktop.wait_for_text("0 files, 0 bytes", font="plain")

    # Create a directory, copy a file into it, rename it, and delete everything again.
    desktop.click_text("ile")
    desktop.press("e")
    desktop.wait_for_text("Create Directory", color=WHITE)
    desktop.press("new\r")
    desktop.wait_for_text("new", count=2)
    desktop.click_text("emory")
    desktop.wait_for_text("File Manager - /", color=WHITE)
    desktop.click_text("welcome.txt")
    desktop.press_keys("alt", "f")
    desktop.press("c")
    desktop.wait_for_text("Copy welcome.txt to:")
    desktop.press("/tmp/new/copy\r")
    desktop.wait_for_text("Copy welcome.txt to:", count=0)
    desktop.run_command("cat /tmp/new/copy", "Welcome! This file was built into the kernel.\n")
    desktop.click_text("tmp", where=lambda x, y: x < 280)
    desktop.click_text("new", times=2, where=lambda x, y: x > 280)
    desktop.wait_for_text("1 file, 46 bytes", font="plain")
    desktop.press_keys("down")
    desktop.press_keys("alt", "f")
    desktop.press("n")
    desktop.wait_for_text("Rename copy to:")
    desktop.press("/tmp/other\r")
    desktop.wait_for_text("0 files, 0 bytes", font="plain")
    desktop.press("\r")  # ".." is the only thing left
    desktop.wait_for_text("other")
    desktop.click_text("other")
    desktop.press_keys("delete")
    desktop.wait_for_text("Delete /tmp/other?")
    desktop.press("y")
    desktop.wait_for_text("other", count=0)
    desktop.click_text("new", where=lambda x, y: x > 280)
    desktop.press_keys("delete")
    desktop.press("y")
    desktop.wait_for_text("new", count=0)
    desktop.run_command("ls /tmp", "")
    desktop.passed("changing files")

    # Files open in the program that fits: a text, a program with windows, one without.
    desktop.click_text("emory")
    desktop.click_text("welcome.txt", times=2)
    desktop.wait_for_text("Notepad - welcome.txt", color=WHITE)
    desktop.press_keys("alt", "f4")
    desktop.click_text("bin", where=lambda x, y: x < 280)
    desktop.wait_for_text("File Manager - /bin", color=WHITE)
    x, y = desktop.wait_for_text("catch")  # typing a letter goes to the next row that has it
    desktop.click(x, y)
    desktop.press("d\r")
    desktop.wait_for_text("Doodle", color=WHITE)
    desktop.press_keys("alt", "f4")
    desktop.press("free\r")
    desktop.wait_for_text("[The program has ended.]", color="D0D0D0", font="fixed")
    desktop.press_keys("alt", "f4")
    desktop.passed("opening files")

    desktop.click_text("D card")
    desktop.wait_for_text("readme.txt")
    desktop.click_text("readme.txt", times=2)
    desktop.wait_for_text("Notepad - readme.txt", color=WHITE)
    desktop.press_keys("alt", "f4")
    desktop.passed("the SD card")


def test_large_screen(desktop):
    desktop.start()
    # Every pixel is 2x2 pixels on this screen, so the text can't be found as usual.
    desktop.wait_for_pixel(400, 60, NAVY)  # the title of the Program Manager
    data = desktop.take_screenshot()
    row = desktop.width * 3
    assert all(data[y * row : (y + 1) * row] == data[(y + 1) * row : (y + 2) * row]
               for y in range(0, desktop.height, 2))
    desktop.passed("everything is twice as large")


TESTS = {
    "windows": test_windows,
    "several programs": test_many_programs,
    "Notepad": test_notepad,
    "terminal": test_terminal,
    "Program Manager": test_program_manager,
    "File Manager": test_file_manager,
    "1920x1080": test_large_screen,
}


def main():
    build, *command = sys.argv[1:]

    def run(test, name):
        width, height = (1920, 1080) if test is test_large_screen else (640, 480)
        with tempfile.TemporaryDirectory() as directory:
            card = os.path.join(directory, "card.img")
            subprocess.check_call([
                os.path.join(build, "make_card"), "create", card,
                "readme.txt=user/card/readme.txt", f"bin/vi={build}/card/bin/vi",
            ])  # fmt: skip
            with Desktop(name, command, width, height, card, USB) as desktop:
                test(desktop)

    with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool:
        only = os.environ.get("ONLY")
        tests = [
            pool.submit(run, test, name)
            for name, test in TESTS.items()
            if only in (None, name)
        ]
        for test in tests:
            test.result()
    print("PASS: GUI test")


main()
