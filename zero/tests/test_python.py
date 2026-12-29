# Run on the Pi by boot_test.py, once with the MicroPython that GCC has compiled, and once with
# one that was compiled on the Pi. It checks a little of everything, and mostly what depends on
# the compiler, the C library and the kernel.

import asyncio
import gc
import json
import math
import os
import random
import re
import select
import struct
import sys
import time

# Numbers
assert 2**200 % 1000007 == pow(2, 200, 1000007) and -7 // 2 == -4 and -7 % 3 == 2
assert math.sqrt(2) == 2**0.5 and abs(math.sin(1) - 0.8414709848079) < 1e-12
assert 1e300 * 1e10 == math.inf and math.isnan(math.inf - math.inf)
assert f"{math.pi:.3f} {255:x} {1e100:g}" == "3.142 ff 1e+100"

# Strings and tables
assert "the quick fox".upper().split() == ["THE", "QUICK", "FOX"] and len("h\u00e9llo") == 5
assert json.loads(json.dumps({"a": [1, 2.5, None, True]})) == {"a": [1, 2.5, None, True]}
assert re.match("(\\w+)=(\\d+)", "key=42").group(2) == "42"
assert struct.unpack("<Hd", struct.pack("<Hd", 7, 1.25)) == (7, 1.25)
assert sorted((i * 7919 % 10007 for i in range(2000)), reverse=True)[-1] == 0


# Classes, generators and exceptions
class Animal:
    def __init__(self, name):
        self.name = name

    @property
    def shout(self):
        return self.name.upper() + "!"


def count_to(n):
    try:
        yield from range(1, n + 1)
    finally:
        done.append(n)


done = []
assert Animal("cat").shout == "CAT!" and sum(count_to(10)) == 55 and done == [10]
try:
    {}["missing"]
except KeyError as error:
    assert error.args == ("missing",)


# A thousand calls have to work, as in the normal Python. Going too deep has to be an error, not
# a crash.
def deeper(n, end):
    return deeper(n + 1, end) if n != end else n


assert deeper(1, 1000) == 1000
try:
    deeper(1, -1)
except RuntimeError as error:
    assert "recursion" in str(error)
else:
    raise AssertionError

# Memory
for i in range(50000):
    garbage = [i]
gc.collect()
assert gc.mem_free() > 500000

# Files and other programs
with open("/tmp/python.txt", "w") as file:
    file.write("one\ntwo\n")
assert [line.strip() for line in open("/tmp/python.txt")] == ["one", "two"]
assert os.stat("/tmp/python.txt")[6] == 8 and "python.txt" in os.listdir("/tmp")
os.remove("/tmp/python.txt")
assert os.system("sh -c 'exit 3'") >> 8 == 3 and os.getenv("HOME") == "/"

# /dev/random
assert len(set(random.random() for _ in range(100))) == 100 and os.urandom(8) != os.urandom(8)

# Time, which needs select(), and waiting for files, which needs poll()
start = time.ticks_ms()
time.sleep(0.2)
assert 200 <= time.ticks_diff(time.ticks_ms(), start) < 2000
poller = select.poll()
poller.register(open("/welcome.txt"), select.POLLIN)
assert len(poller.poll(1000)) == 1


# asyncio is a module on the card.
async def add_later(ms, result):
    await asyncio.sleep_ms(ms)
    order.append(result)


async def main():
    await asyncio.gather(add_later(200, "b"), add_later(50, "a"), add_later(350, "c"))


order = []
asyncio.run(main())
assert order == ["a", "b", "c"]

print("everything works on", sys.platform)
