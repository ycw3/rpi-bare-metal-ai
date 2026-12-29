-- In how many ways can you put eight queens on a chessboard so that none of them can take
-- another? Run this with "lua queens.lua". For a larger board: "lua queens.lua 9".

local size = tonumber(arg[1]) or 8
local rows = {}      -- rows[column] is where the queen in that column is
local solutions = 0

local function is_safe(column, row)
    for other = 1, column - 1 do
        local distance = column - other
        if rows[other] == row or math.abs(rows[other] - row) == distance then
            return false
        end
    end
    return true
end

local function show()
    for row = 1, size do
        local line = {}
        for column = 1, size do
            line[column] = rows[column] == row and "Q" or "."
        end
        print(table.concat(line, " "))
    end
end

local function place(column)
    if column > size then
        solutions = solutions + 1
        if solutions == 1 then show() end
        return
    end
    for row = 1, size do
        if is_safe(column, row) then
            rows[column] = row
            place(column + 1)
        end
    end
end

place(1)
print(string.format("%d solutions, found in %.2f seconds", solutions, os.clock()))
