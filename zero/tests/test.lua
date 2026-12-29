-- Run on the Pi by boot_test.py, once with the Lua that GCC has compiled, and once with one that
-- was compiled on the Pi. It checks a little of everything, and mostly what depends on the
-- compiler, the C library and the kernel.

-- Numbers
assert(7 // 2 == 3 and 7 / 2 == 3.5 and -7 % 3 == 2 and 5.5 // 1 == 5.0 and 1 << 40 == 2^40)
assert(math.maxinteger + 1 == math.mininteger and math.type(3.0) == "float")
assert(1 / 0 > math.maxinteger and 0 / 0 ~= 0 / 0 and math.fmod(-7, 3) == -1)
assert(math.abs(math.sin(1) - 0.8414709848079) < 1e-12 and 2^0.5 == math.sqrt(2))
assert(string.format("%5.2f|%d|%x|%g", math.pi, 42, 255, 1e100) == " 3.14|42|ff|1e+100")
assert(tonumber("0x1p4") == 16.0 and tostring(0.1 + 0.2) == "0.3" and "10" + 5 == 15)

-- Strings and tables
assert(("the quick fox"):gsub("%w+", string.upper) == "THE QUICK FOX")
assert(utf8.len("h\u{e9}llo") == 5 and #string.pack("<i4d", 7, 1.25) == 12)
local numbers = {}
for i = 1, 2000 do numbers[i] = i * 7919 % 10007 end
table.sort(numbers)
for i = 2, #numbers do assert(numbers[i - 1] < numbers[i]) end

-- Functions, coroutines and errors
local object = setmetatable({}, { __index = function(_, key) return key .. "!" end })
assert(object.hi == "hi!")
local squares = coroutine.wrap(function() for i = 1, 3 do coroutine.yield(i * i) end end)
assert(squares() == 1 and squares() == 4 and squares() == 9)
local ok, message = pcall(function() local nothing; return nothing.field end)
assert(not ok and message:find("attempt to index a nil value"))
assert(load("return 1 +") == nil and load("return ...")(9) == 9)

-- Memory
for i = 1, 100000 do local garbage = { i } end
collectgarbage()
assert(collectgarbage("count") < 500)

-- Files and other programs
local name = os.tmpname()
local file = assert(io.open(name, "w"))
file:write("one\ntwo 2.5\n")
file:close()
local lines = {}
for line in io.lines(name) do lines[#lines + 1] = line end
assert(#lines == 2 and lines[2] == "two 2.5")
assert(os.remove(name) and not io.open(name))
assert(io.popen("echo hello"):read("a") == "hello\n" and os.getenv("HOME") == "/")

-- Going too deep has to be an error, not a crash. Lua allows about 200 levels, which need
-- more stack than programs used to have.
local function expect_overflow(f)
    local ok, message = pcall(f)
    assert(not ok and tostring(message):find("stack overflow"), message)
end
local function replace() return (("x"):gsub("x", replace)) end
local function sort() table.sort({ 3, 2, 1 }, function(a, b) sort() return a < b end) end
local function call() return call() + 1 end
expect_overflow(replace)
expect_overflow(sort)
expect_overflow(call)
assert(load("return " .. ("("):rep(150) .. "1" .. (")"):rep(150))() == 1)

-- os.clock() only counts while this program is running.
local start = os.clock()
os.execute("sleep 1")
assert(os.clock() - start < 0.5)
repeat until os.clock() - start > 0.6

print("everything works")
