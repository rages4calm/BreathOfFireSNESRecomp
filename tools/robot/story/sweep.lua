-- Every map, from one late save: jump there, take a step so that everything is drawn, take a picture. FROM and TO are map numbers.
-- robot.py runs it with -- see README. Or MAPS, a list. Two entrances a map when they are far apart.
NO_BATTLES = true
local all = entrances()
local home = STATE
local list = MAPS or {}
if not MAPS then for m = FROM, TO do list[#list + 1] = m end end
for _, m in ipairs(list) do
  local seen, n = {}, 0
  for _, e in ipairs(all[m] or {}) do
    local far = true
    for _, s in ipairs(seen) do if math.abs(s[1] - e[1]) + math.abs(s[2] - e[2]) < (m == 0 and 60 or 24) then far = false end end
    if far and n < (m == 0 and 30 or 2) then
      n = n + 1 seen[n] = e
      if not free() or mode() ~= 2 or in_battle() then savestate.load(home) frames(3) end
      tp(m, e[1], e[2], e[3])
      frames(20)
      if free() and map() == m then
        read_layer()
        for i = 1, 4 do local d = (e[3] + i - 1) % 4 + 1 if can(terrain(e[1] + DIRS[d][2], e[2] + DIRS[d][3])) then step(DIRS[d][1]) break end end
        frames(24)
      end
      if mode() ~= 2 then print(string.format("JAMMED %03X from %03X", m, e[4])) end
      if map() ~= m then print(string.format("AWAY %03X -> %03X", m, map())) end
      shot(string.format("m%03X%s", m, string.char(96 + n))) frames(3)
    end
  end
end
