"""Boots the kernel in QEMU and checks the serial port and the screen.

The screen check takes a screenshot, turns it back into text using the kernel's
own font, and expects it to match everything the serial port printed.

Usage: boot_test.py <build directory> <QEMU command line>
("make test-boot" fills it in)
"""

import concurrent.futures
import os
import re
import subprocess
import sys
import tempfile
import time

from machine import CURSOR, PROMPT, TIMEOUT_SECONDS, Machine, load_font

DISPLAY_SIZES = [(640, 480), (1280, 720), (1920, 1080)]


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
    ("ls /", "dev/\nsd/\nbin/\ntmp/\nprogman.ini\nwelcome.txt\n"),
    ("echo one > /tmp/a; echo two >> /tmp/a; cat /tmp/a", "one\ntwo\n"),
    ("wc < /tmp/a", "      2       2       8\n"),
    ("echo three > /tmp/a; cat < /tmp/a | cat | cat", "three\n"),
    ("cat /nosuch | wc",
     "cat: /nosuch: No such file or directory\n      0       0       0\n"),
    ("echo echo from a script > /tmp/s; sh /tmp/s", "from a script\n"),
    ("sh -c 'echo $?; exit 7'; echo $?", "0\n7\n"),
    # A script doesn't wait for what runs in the background.
    ("sh -c 'sleep 1000 & echo a; echo b' > /tmp/c; grep b < /tmp/c; rm /tmp/c", "b\n"),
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


def run_command(machine, command, expected, timeout=TIMEOUT_SECONDS):
    machine.type(command + "\r")
    machine.wait_for(f"{command}\n{expected}{PROMPT}".replace("\n", "\r\n"), timeout)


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


def test_floats(machine, font):
    machine.wait_for(PROMPT)
    run_checks(machine, "floattest")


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


# What to compile, or what to do with it, and what that should print. TinyCC needs more time
# than other programs, because it reads most of the C library from the card.
COMPILER = [
    ("tcc -run /sd/primes.c 20",
     "2 3 5 7 11 13 17 19 \n40.0% of the numbers up to 20 are prime.\n"),
    ("tcc -o /tmp/primes -lm /sd/primes.c; /tmp/primes 5",
     "2 3 5 \n60.0% of the numbers up to 5 are prime.\n"),
    ("tcc -Wall -run /sd/programs/headers.c", "alloca wide 15.00\n"),
    ("tcc -c -o /tmp/sort.o /sd/programs/sort.c; tcc -o /tmp/sort /tmp/sort.o", ""),
    ("ls /bin | /tmp/sort | head 2", "card\ncat\n"),
    # Programs that are run right away get everything that others get.
    ("echo 'char *getenv(char *); int printf(char *, ...);' > /tmp/a.c", ""),
    ("""echo 'int main() { printf("%s", getenv("HOME")); return 7; }' >> /tmp/a.c""", ""),
    ("tcc -run /tmp/a.c > /tmp/a; echo $?; cat /tmp/a; echo", "7\n/\n"),
    ("echo 'int main() { return x; }' > /tmp/a.c; tcc -run /tmp/a.c; echo $?",
     "/tmp/a.c:1: error: 'x' undeclared\n1\n"),
    ("rm /tmp/a /tmp/a.c /tmp/primes /tmp/sort /tmp/sort.o; ls /tmp", ""),
    # With fractions, the result has to be the same as from GCC.
    ("tcc -o /tmp/mandelbrot /sd/programs/mandelbrot.c", ""),
    ("mandelbrot > /sd/gcc.txt; /tmp/mandelbrot > /sd/tcc.txt; rm /tmp/mandelbrot", ""),
    # The compiler can compile itself, and what comes out can do that too.
    ("tcc -w -DONE_SOURCE=1 -o /sd/tcc2 /sd/source/tcc.c", ""),
    ("/sd/tcc2 -w -DONE_SOURCE=1 -o /sd/tcc3 /sd/source/tcc.c", ""),
]


def files_in(directory, prefix=""):
    """All files in a directory, in the way that make_card wants to have them."""
    for parent, _, names in os.walk(directory):
        for name in names:
            path = os.path.join(parent, name)
            yield f"{prefix}{os.path.relpath(path, directory)}={path}"


def test_compiler(new_machine, build):
    source = os.path.join(build, "tcc/source")
    items = [*files_in(os.path.join(build, "card")),
             *files_in(os.path.join(source, "include"), "source/include/"),
             "source/config.h=third_party/tcc/config.h",
             "programs/sort.c=user/sort.c", "programs/mandelbrot.c=user/mandelbrot.c",
             "programs/headers.c=tests/headers.c"]
    items += [f"source/{name}={source}/{name}" for name in os.listdir(source)
              if name.endswith((".c", ".h", ".def"))]

    with tempfile.TemporaryDirectory() as directory:
        card = os.path.join(directory, "card.img")
        tool = os.path.join(build, "make_card")
        subprocess.check_call([tool, "create", card] + items)
        with new_machine("C compiler", card=card) as machine:
            machine.wait_for(PROMPT)
            for command, expected in COMPILER:
                run_command(machine, command, expected, timeout=60)

            run_command(machine, "echo 'int main() { for (;;); }' > /tmp/a.c", "")
            machine.type("tcc -run /tmp/a.c\r")
            time.sleep(5)
            machine.type("\x03")
            machine.wait_for("^C\r\n" + PROMPT)
            run_command(machine, "ls /tmp", "a.c\n")

        def read(name):
            return subprocess.check_output([tool, "print", card, name])

        assert len(read("gcc.txt")) == 1848 and read("gcc.txt") == read("tcc.txt")
        machine.passed("compiles programs")
        assert len(read("tcc2")) > 100000 and read("tcc2") == read("tcc3")
        machine.passed("compiles itself")


def test_lua(new_machine, build):
    with tempfile.TemporaryDirectory() as directory:
        card = os.path.join(directory, "card.img")
        items = [*files_in(os.path.join(build, "card")), "test.lua=tests/test.lua"]
        subprocess.check_call([os.path.join(build, "make_card"), "create", card] + items)
        with new_machine("Lua", card=card) as machine:
            machine.wait_for(PROMPT)
            machine.type("lua /sd/queens.lua 6\r")
            machine.wait_for("\r\n. . Q . . .\r\n4 solutions, found in ")
            machine.wait_for(PROMPT)
            run_command(machine, "lua /sd/test.lua", "everything works\n", timeout=30)
            machine.passed("scripts")

            machine.type("lua\r")
            machine.wait_for("Lua 5.4.6")
            machine.wait_for("\r\n> ")
            machine.type("6 * 7\r")
            machine.wait_for("\r\n42\r\n> ")
            machine.type("while true do end\r")
            time.sleep(0.5)
            machine.type("\x03")
            machine.wait_for("interrupted!")
            machine.wait_for("\r\n> ")
            machine.type("\x04")
            machine.wait_for(PROMPT)
            machine.passed("typing commands")

            run_command(machine, "cd /sd/lua; tcc @compile.txt; cd /", "", timeout=60)
            run_command(machine, "/sd/lua/lua /sd/test.lua", "everything works\n", timeout=30)
            machine.passed("compiled on the Pi")


def test_micropython(new_machine, build):
    works = "everything works on rpi-bare-metal-ai\n"
    with tempfile.TemporaryDirectory() as directory:
        card = os.path.join(directory, "card.img")
        items = [*files_in(os.path.join(build, "card")), "test.py=tests/test_python.py"]
        subprocess.check_call([os.path.join(build, "make_card"), "create", card] + items)
        with new_machine("MicroPython", card=card) as machine:
            machine.wait_for(PROMPT)
            run_command(machine, "cd /sd; micropython words.py readme.txt; cd /", """\
    1  card
    1  file
    1  is
    1  on
    1  sd
    1  the
    1  this
7 words, 7 different ones
""")
            run_command(machine, "micropython /sd/test.py", works, timeout=30)
            machine.passed("scripts")

            # The prompt goes on after errors and Ctrl-C. The arrow up brings back what was
            # typed before, and Tab completes names. After "def f(x):", the next lines are indented
            # until Backspace takes that away.
            machine.type("micropython\r")
            for line, answer in (
                (None, ">>> "), ("6 * 7", "42\r\n>>> "), ("\x1b[A - 1", "41\r\n>>> "),
                ("def f(x):", "... "), ("return x / 0", "... "), ("\x7f", ">>> "),
                ("f(1)", "ZeroDivisionError: divide by zero\r\n>>> "),
                ("import sys", ">>> "),
                ("sys.platf\t", "'rpi-bare-metal-ai'\r\n>>> "),
                ("while True: pass", "... "),
            ):  # fmt: skip
                if line is not None:
                    machine.type(line + "\r")
                machine.wait_for(answer)
            machine.type("\r")
            time.sleep(0.5)
            machine.type("\x03")
            machine.wait_for("KeyboardInterrupt")
            machine.wait_for(">>> ")
            machine.type("\x04")
            machine.wait_for(PROMPT)
            machine.passed("typing commands")

            command = "cd /sd/micropython; tcc @compile.txt; cd /"
            run_command(machine, command, "", timeout=90)
            run_command(machine, "/sd/micropython/micropython /sd/test.py", works, timeout=30)
            machine.passed("compiled on the Pi")


def wait_for_lines(machine, font, expected):
    """Waits until the screen starts with these lines. A cursor counts as a space."""
    deadline = time.monotonic() + TIMEOUT_SECONDS
    while (lines := [line.replace(CURSOR, " ").rstrip() for line in
                     machine.read_screen(font)[: len(expected)]]) != expected:
        if time.monotonic() > deadline:
            sys.exit(f"FAIL: {machine.name}: the screen should start with\n"
                     + "\n".join(expected) + "\n\nbut it shows\n" + "\n".join(lines))


def has_color(machine, column, row, color):
    """Whether a character on the screen has this color."""
    data = machine.take_screenshot()
    rows = [((row * 16 + y) * machine.width + column * 8) * 3 for y in range(16)]
    return any(bytes.fromhex(color) == data[at + x : at + x + 3]
               for at in rows for x in range(0, 24, 3))


def test_vi(new_machine, build, font):
    with tempfile.TemporaryDirectory() as directory:
        card = os.path.join(directory, "card.img")
        items = [*files_in(os.path.join(build, "card"))]
        subprocess.check_call([os.path.join(build, "make_card"), "create", card] + items)
        keyboard = ["usb-kbd,port=1,usb_version=1"]
        with new_machine("vi", 640, 480, card, keyboard) as machine:
            machine.wait_for(PROMPT)
            before = machine.read_screen(font)

            # Lines after an indented one are indented too, because of .exrc on the card.
            machine.press("vi /tmp/a.c\r")
            wait_for_lines(machine, font, ["", "~", "~"])
            machine.press("i// Answers\rint main()\r{\r\tint n = 2;\rreturn n;\r\x1b")
            machine.press("0D")
            machine.press("i}\x1b")
            wait_for_lines(machine, font, [
                "// Answers", "int main()", "{", "    int n = 2;", "    return n;", "}", "~",
            ])  # fmt: skip
            assert has_color(machine, 0, 0, "40B0B0")  # comments
            assert has_color(machine, 0, 1, "C0A040")  # keywords
            assert has_color(machine, 12, 3, "B060C0")  # numbers

            # The special keys, then undoing, repeating and replacing.
            machine.press("↑↑⇲a2\x1b")
            wait_for_lines(machine, font, ["// Answers", "int main()", "{", "    int n = 2;2"])
            machine.press("ui←4→⌦\x1b")
            machine.press(":%s/main()/main(void)/\r")
            wait_for_lines(machine, font, [
                "// Answers", "int main(void)", "{", "    int n = 42", "    return n;", "}",
            ])  # fmt: skip
            machine.press("4GA;\x1b")
            machine.press(":w\r")
            machine.passed("typing on the USB keyboard")

            # It can run what it is editing.
            machine.press(":!tcc -run %\r")
            machine.wait_for("shell returned 10752")  # 42 * 256
            machine.press("\r")
            machine.press(":q\r")
            machine.wait_for(PROMPT)
            run_command(machine, "cat /tmp/a.c", """\
// Answers
int main(void)
{
    int n = 42;
    return n;
}
""")
            # The text from before is back.
            wait_for_lines(machine, font, before[:-1])
            machine.passed("changing a file and running it")

            # What a program leaves behind when it crashes
            machine.type("crash terminal\r")
            machine.wait_for("was stopped")
            machine.wait_for(PROMPT)
            run_command(machine, "echo still here", "still here\n")
            wait_for_lines(machine, font, before[:-1])
            machine.passed("the shell repairs the terminal")

            # The terminal on the serial port has another size.
            machine.type("resize\r")
            machine.wait_for("\x1b[6n")
            machine.type("\x1b[12;40R")
            machine.wait_for("12 rows, 40 columns\r\n" + PROMPT)
            machine.type("vi /sd/primes.c\r")
            machine.wait_for("\x1b[12;1H")  # the last row
            machine.type("\x1b:q\r")
            machine.wait_for(PROMPT)
            run_command(machine, "resize 0 0", "30 rows, 80 columns\n")
            machine.type("resize\r")
            machine.wait_for("The terminal didn't answer. Its size stays the same.\r\n" + PROMPT)
            machine.passed("the size of the terminal")

            run_command(machine, "cd /sd/vi; tcc @compile.txt; cd /", "", timeout=60)
            machine.type("/sd/vi/vi /tmp/b.lua\r")
            machine.wait_for("\x1b[?1049h")
            machine.type("iprint(6 * 7) -- works\x1b:wq\r")
            machine.wait_for("\x1b[36m-- works\x1b[m")
            machine.wait_for(PROMPT)
            run_command(machine, "lua /tmp/b.lua", "42\n")
            machine.passed("compiled on the Pi")


def test_files(machine, font):
    machine.wait_for(PROMPT)
    run_command(machine, "files", """\
/ contains: dev/ sd/ bin/ tmp/ progman.ini welcome.txt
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
    run_command(machine, "ls /dev", "console\nnull\nrandom\nurandom\ninput\nscreen\n")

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
        tests.append(pool.submit(run, test_floats, "fractions"))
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
        tests.append(pool.submit(test_compiler, new_machine, build))
        tests.append(pool.submit(test_vi, new_machine, build, font))
        tests.append(pool.submit(test_lua, new_machine, build))
        tests.append(pool.submit(test_micropython, new_machine, build))
        for test in tests:
            test.result()
    print("PASS: boot test")


main()
