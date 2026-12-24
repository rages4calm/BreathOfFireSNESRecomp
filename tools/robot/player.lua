-- The robot player for Breath of Fire (USA), over the snesrecomp Lua bridge. It plays with the pad and knows where it is from the
-- game's memory. README.md has the rest. Positions are tiles of the map sheet (512 wide, 4096 high): pixels // 16.
A_MAP, A_MODE, A_REQ, A_BATTLE, A_MENU, A_CHAPTER = 0x0C8E, 0x0C80, 0x0C86, 0x0C89, 0x0C8A, 0x0C8B
A_BOX, A_KIND, A_STEPS, A_SCENE = 0x0E28, 0x0C90, 0x1090, 0x1001
A_ASKS, A_SCREEN, A_CURSOR = 0x0F01, 0x0F02, 0x0F04
PEOPLE, PEOPLE_N = 0x1580, 32                          -- 0x40 bytes each: +0 in use, +6 x, +9 y
DIRS = { { "Up", 0, -1 }, { "Right", 1, 0 }, { "Down", 0, 1 }, { "Left", -1, 0 } }
history, THINKING = {}, 0

function rd8(a) return mainmemory.read_u8(a) end
function rd16(a) return mainmemory.read_u16_le(a) end
function wr8(a, v) mainmemory.write_u8(a, v & 255) end
function wr16(a, v) mainmemory.write_u16_le(a, v & 65535) end
function rom8(o) memory.usememorydomain("CARTROM") local v = memory.read_u8(o) memory.usememorydomain("WRAM") return v end
function rom16(o) return rom8(o) + 256 * rom8(o + 1) end
local function off(bank, a) return (bank & 0x7F) * 0x8000 + (a & 0x7FFF) end
function map() return rd16(A_MAP) & 0x7FFF end
function pos() return rd16(0x1006) // 16, rd16(0x1009) // 16 end
function mode() return rd8(A_MODE) end
function in_battle() return rd8(A_BATTLE) ~= 0 end
function free() return rd8(A_SCENE) == 2 and rd8(A_BOX) == 0 and rd8(A_BATTLE) == 0 and rd8(A_MENU) == 0 end
function gold() return rd16(0x5020) + 65536 * rd8(0x5022) end
function note(s) history[#history + 1] = emu.framecount() .. " " .. s if #history > 60 then table.remove(history, 1) end end
function diag()
  local x, y = pos()
  return string.format("map %03X at %d,%d kind %d mode %d chapter %d scene %d box %d menu %d battle %d asks %d screen %02X", map(), x, y, rd8(A_KIND), mode(),
    rd8(A_CHAPTER), rd8(A_SCENE), rd8(A_BOX), rd8(A_MENU), rd8(A_BATTLE), rd8(A_ASKS), rd8(A_SCREEN))
end
function fail(s) error("FAIL " .. s .. " [" .. diag() .. "]", 0) end
function frames(n) for _ = 1, n do emu.frameadvance() end end
function btn(b) local t = {} for k in string.gmatch(b, "[^+]+") do t[k] = true end return t end
function press(b, n, gap) local t = btn(b) for _ = 1, n or 2 do joypad.set(t, 1) emu.frameadvance() end frames(gap or 6) end
function wait_until(c, cap, what) for _ = 1, cap do if c() then return true end emu.frameadvance() end if what then fail(what .. " not reached") end return false end

-- ---- the ground: the game's own lookup ($8F:F964), and what may be walked on (the handlers of $8F:EA67) --------------------
local function far(p) local b = p >> 16 if b == 0x7E or b == 0x7F then return rd8(p & 0x1FFFF) end return rom8(off(b, p & 0xFFFF)) end
local P40, P43, AC, AE, WORLD, M7
function read_layer()
  P40, P43 = rd16(0xD00) | rd8(0xD02) << 16, rd16(0xD03) | rd8(0xD05) << 16
  AC, AE, WORLD, M7 = rd16(0xD0C), rd16(0xD0E), map() == 0, rd8(0xDE7) ~= 0
end
function terrain(tx, ty)
  if WORLD then tx, ty = tx & 511, ty & 511 end
  local x, y = tx * 16, ty * 16
  local chunk = rd8(0x8000 + (((y >> 8) * 32 + ((x >> 8) & 31)) & (WORLD and 0x3FF or 0x1FFF)))
  local blk = (chunk << 6) + ((x & 0xE0) >> 5) + ((y & 0xE0) >> 2)
  local v, m, yy = far(P40 + blk), 1 << (7 - (blk & 7)), AC + (blk >> 3)
  if MASK_LOW then m = 1 << (blk & 7) end
  local base = P40
  if far(base + yy) & m ~= 0 then v = v | 0x100 end
  if far(base + yy + AE) & m ~= 0 then v = v | 0x200 end
  if far(base + yy + 2 * AE) & m ~= 0 then v = v | 0x400 end
  local i = (v << 2) + (tx & 1) + ((ty & 1) << 1)
  local t = far(P43 + i) | rd8(0xC000 + i) << 8
  LAST_TILE = t                                        -- the picture block itself: to find more of the same (floor switches)
  return t < 0x800 and rd8(0x5500 + t) & 15 or 0
end
MASK_LOW = rom8(off(0x81, 0x9B19)) == 1
-- 1 open, 2 closed, 3 a ledge: 2 and 6 are its two sides and do not connect
local CLASS = { [0] = { [0] = 1, 2, 3, 2, 2, 2, 3, 1, 1, 2, 1, 1, 1, 1, 1, 2 }, { [0] = 1, 2, 2, 2, 1, 2, 1, 1, 1, 1, 1, 1, 2, 1, 2, 2 },
  { [0] = 1, 2, 3, 2, 2, 2, 3, 1, 1, 1, 2, 2, 2, 2, 2, 2 }, { [0] = 1, 2, 3, 1, 2, 2, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1 } }
CAN = nil                                              -- CAN = function(t, map) for other ways to travel: nil leaves the usual rule
function can(t) if t == 5 and rd8(A_KIND) == 1 then return true end if t == 2 and map() == 0x11F and not FISH or t == 7 and map() == 0 then return false end if CAN then local r = CAN(t) if r ~= nil then return r end end return (CLASS[math.min(rd8(A_KIND), 3)] or CLASS[3])[t] ~= 2 end
-- Towns: 5 is water to swim in, and only a notch in the bank (11) leads in and out of it.
function steps_over(a, b)
  if rd8(A_KIND) == 1 and (a == 5) ~= (b == 5) then local o = a == 5 and b or a return o == 11 or o == 7 or o == 8 or o == 9 end
  return not ((a == 2 and b == 6) or (a == 6 and b == 2)) or rd8(A_KIND) == 1
end
local GROUND, G_MAP, G_TIME = {}, -1, 0
function forget_ground() G_MAP = -1 end
local function fresh_ground() local m, f = map(), emu.framecount() read_layer() if m ~= G_MAP or f - G_TIME > 3000 or f < G_TIME then GROUND, G_MAP, G_TIME = {}, m, f end end
local function key(x, y) return y * 512 + x end
HOLE_IN = { [0x7C] = 0x252, [0x7D] = 0x252, [0x7E] = 0x252 }   -- trap holes: walked round, unless he is sent to one
local function ground(x, y) local k = key(x, y) local v = GROUND[k] if v then return v, false end v = terrain(x, y) if HOLE_IN[map()] and LAST_TILE == HOLE_IN[map()] then v = 1 end GROUND[k] = v return v, true end

-- ---- people ---------------------------------------------------------------------------------------------------------------
function person(s) local a = PEOPLE + 64 * s return rd16(a + 6) // 16, rd16(a + 9) // 16, rd8(a), rd16(a + 0x10) end
function people()                                      -- slots of everyone and everything within reach of the hero's room
  local t, x, y = {}, pos()
  for s = 0, PEOPLE_N - 1 do local a, b, on = person(s) if on ~= 0 and math.abs(a - x) < 60 and math.abs(b - y) < 60 then t[#t + 1] = s end end
  return t
end
AVOID = nil                                            -- AVOID = { [0x74] = 2 }: sprites to keep that many tiles away from (guards)
PASS = { [0x1A4] = true, [0xC4] = true, [0x184] = true, [0x78] = true, [0x182] = true, [0x17A] = true, [0xE8] = true, [0xC8] = true, [0xB8] = true, [0xCA] = true }                  -- things on the ground that do not block (gangway, lights)
function occupied()
  local t = {}
  for _, s in ipairs(people()) do
    local x, y, _, sprite = person(s)
    local r = AVOID and AVOID[sprite] or 0
    if not PASS[sprite] then for a = x - r, x + r do for b = y - r, y + r do t[key(a, b)] = s end end end
  end
  return t
end

-- ---- walking --------------------------------------------------------------------------------------------------------------
-- Random battles: a few in every area (from the world map in until out again), then none, so that the chapter gets done.
NO_BATTLES, PER_AREA, area_fights = false, 3, 0
function quiet_steps() return NO_BATTLES or area_fights >= PER_AREA end
RUN = false                                            -- hold B as well (needs run.txt = hold_b)
function step(d)
  local x, y, m = rd16(0x1006), rd16(0x1009), map()
  if quiet_steps() then wr8(A_STEPS, 0) end
  local b = btn(RUN and d .. "+B" or d)
  local tx, ty = x // 16, y // 16
  for i = 1, 60 do
    joypad.set(b, 1) emu.frameadvance()
    local a, c = pos()
    if map() ~= m or not free() then return true end
    if a ~= tx or c ~= ty then
      for _ = 1, 24 do                                 -- to the middle of the tile
        if (rd16(0x1006) & 15) == 8 and (rd16(0x1009) & 15) == 12 or not free() or map() ~= m then break end
        emu.frameadvance()
      end
      return true
    end
    if i >= 14 and rd16(0x1006) == x and rd16(0x1009) == y then return false end
  end
  return false
end
function facing() return rd8(0x1034) & 3 end
function face(d) press(DIRS[d][1], 2, 8) return facing() end
-- Never by way of a door or the end of the area, unless that is where he wants to go.
local OUT_MAP, OUT_AT = -1, {}
SEA = false
FISH = FISH or false                                           -- Gobi as the big fish: over the deep places too
function way_out(t, k)
  if map() ~= OUT_MAP then OUT_MAP, OUT_AT = map(), {} for _, d in ipairs(doors()) do if not d.code then OUT_AT[key(d.x, d.y)] = true end end end
  return (t == 8 or t == 9) and (rd8(A_KIND) ~= 0 or SEA) or OUT_AT[k]
end
-- Shortest way to where want(x, y, t) is true: a list of directions; else nil and everything that was reached.
function flood(want, taken, bad, cap)
  fresh_ground()
  local sx, sy = pos()
  local here = key(sx, sy)
  local from, q, h, n = { [here] = 0 }, { here }, 1, 0
  while h <= #q and h < (cap or 60000) do
    local k = q[h] h = h + 1
    local x, y = k % 512, k // 512
    local on = ground(x, y)
    n = n + 0.3
    if n >= 24 then n = 0 THINKING = emu.framecount() emu.frameadvance() end
    for i = 1, 4 do
      local nx, ny = x + DIRS[i][2], y + DIRS[i][3]
      if WORLD then nx, ny = nx & 511, ny & 511 end
      local nk = key(nx, ny)
      if nx >= 0 and nx < 512 and ny >= 0 and ny < 4096 and from[nk] == nil and not (bad and bad[k * 4 + i]) and not (taken and taken[nk]) then
        local t, read = ground(nx, ny)
        if read then n = n + 1 end
        local goal, ok = want(nx, ny, t), can(t) and steps_over(on, t) and not way_out(t, nk)
        if goal or ok then
          from[nk] = i
          if goal then
            local way = {}
            while nk ~= here do
              local d = from[nk] table.insert(way, 1, d)
              local a, b = nk % 512 - DIRS[d][2], nk // 512 - DIRS[d][3]
              if WORLD then a, b = a & 511, b & 511 end
              nk = key(a, b)
            end
            return way
          end
          q[#q + 1] = nk
        end
      end
    end
  end
  return nil, from
end
-- "there"; "event" when the game took over (text, a battle that is over, another map); or nil and why not.
function walk(want, what)
  local m, bad, tries = map(), {}, 0
  for _ = 1, AVOID and 300 or 80 do
    if in_battle() then fight() talk_out(nil, 20) end
    if map() ~= m or not free() then return "event" end
    fresh_ground()
    local x, y = pos()
    if want(x, y, terrain(x, y)) then return "there" end
    local way = flood(want, occupied(), bad)
    if not way then
      frames(40) forget_ground() tries = tries + 4
      if tries >= 12 then return nil, "no way to " .. (what or "it") end
      if tries >= 8 then bad = {} end
    end
    for i, d in ipairs(way or {}) do
      if AVOID and i > 3 then break end
      local ax, ay = pos()
      if not step(DIRS[d][1]) then
        tries = tries + 1
        if tries % 2 == 0 then bad[key(ax, ay) * 4 + d] = true end
        break
      end
      if map() ~= m or not free() then break end
      local bx, by = pos()
      if key(bx, by) ~= key((ax + DIRS[d][2]) & 511, ay + DIRS[d][3]) and not WORLD then note("carried") frames(30) break end
    end
    if tries > 40 then return nil, "stuck on the way to " .. (what or "it") end
  end
  return nil, "too long on the way to " .. (what or "it")
end
function walk_to(x, y) return walk(function(a, b) return a == x and b == y end, x .. "," .. y) end
function near(x, y, r) return walk(function(a, b) return math.abs(a - x) + math.abs(b - y) <= (r or 1) end, "near " .. x .. "," .. y) end

-- ---- doors ----------------------------------------------------------------------------------------------------------------
local LINKS = {}
-- Stairs that share a door record with their neighbours: x, y, map, x there, y there.
-- (Sprite 0x17A is such a staircase: he walks onto it.)
EXTRA = { [0xE0] = { { 39, 2070, 0xE2, 122, 2105 } }, [0xC1] = { { 83, 1687, 0xC2, 106, 1635 } }, [0xC2] = { { 106, 1635, 0xC1, 83, 1687 } } }
function doors(m)                                      -- $A7:AA00
  m = m or map()
  if LINKS[m] then return LINKS[m] end
  local t, p = {}, rom16(off(0xA7, 0xAA00 + 2 * m))
  if m < 0x200 and p >= 0x8000 then
    p = p + rom8(off(0xA7, p)) + 1
    local n = rom8(off(0xA7, p)) p = p + 1
    for i = 1, n do
      local o = off(0xA7, p)
      t[i] = { x = rom16(o) // 16, y = rom16(o + 2) // 16, tx = (rom16(o + 4) & 0x7FFF) // 16, ty = rom16(o + 6) // 16, to = rom16(o + 8) & 0x7FFF, f = rom8(o + 10) & 3 }
      p = p + 11
    end
  end
  -- After the doors: where the ground codes 8 and 9 lead (out of the town, the cave), 7 bytes each: x, y, map, facing.
  if m < 0x200 and p >= 0x8000 then
    for i = 0, 1 do
      local q = off(0xA7, p + 7 * i)
      local a = rom16(q)
      if a >= 0x8000 then
        local z = rom16(off(0xA7, 0xAA00 + 2 * (a & 0x7FFF))) z = z + rom8(off(0xA7, z)) + 1
        q = off(0xA7, z + 1 + 11 * rom8(off(0xA7, z))) a = rom16(q)
      end
      if (rom16(q + 4) & 0x7FFF) < 0x200 then t[#t + 1] = { code = 8 + i, x = -1, y = -1, tx = (a & 0x7FFF) // 16, ty = rom16(q + 2) // 16, to = rom16(q + 4) & 0x7FFF, f = rom8(q + 6) & 3 } end
    end
  end
  for _, d in ipairs(EXTRA[m] or {}) do t[#t + 1] = { x = d[1], y = d[2], to = d[3], tx = d[4], ty = d[5], f = 0 } end
  LINKS[m] = t
  return t
end
function settle(cap)                                   -- after a door: until he can be moved, or a scene talks
  for _ = 1, cap or 900 do if free() and mode() == 2 then local ok = true for _ = 1, 16 do emu.frameadvance() if not free() or mode() ~= 2 then ok = false break end end if ok then return true end end if rd8(A_BOX) ~= 0 or in_battle() then return false end emu.frameadvance() end
  return false
end
-- The stairs he can see (sprite 0x17A; he walks onto it) that are not in the door list: to where the nearest listed door leads.
function add_stairs()
  local t = doors()
  for s = 0, PEOPLE_N - 1 do
    local x, y, on, sprite = person(s)
    if on ~= 0 and sprite == 0x17A then
      local near, best, e = false, 1e9, nil
      for _, d in ipairs(t) do if not d.code then
        local r = math.abs(d.x - x) + math.abs(d.y - y)
        if r <= 2 then near = true end
        if r < best then best, e = r, d end
      end end
      if not e and CAME and CAME ~= map() then e = { to = CAME, tx = 0, ty = 0 } end   -- no listed door here: the way he came
      if not near and e then t[#t + 1] = { x = x, y = y, to = e.to, tx = e.tx, ty = e.ty, f = 0 } OUT_MAP = -1 end
    end
  end
end
-- Through the nearest door for which pick(door) is true. True when the map changed.
function through(pick, what)
  local m, list, codes = map(), {}, {}
  add_stairs()
  for _, d in ipairs(doors(m)) do if pick(d) then if d.code then codes[d.code] = d else list[key(d.x, d.y)] = d end end end
  if not next(list) and not next(codes) then return nil, "no such door: " .. (what or "") end
  local x0, y0 = pos()
  for _ = 1, 6 do
    local r, why = walk(function(a, b, t) return list[key(a, b)] ~= nil or codes[t] ~= nil and (rd8(A_KIND) ~= 0 or WORLD) end, what or "a door")
    if not r then return nil, why end
    for _ = 1, 40 do if map() ~= m or not free() then break end emu.frameadvance() end
    if map() == m and free() then                      -- a door that leads to the same map, or one that wants a push
      local x, y = pos()
      if math.abs(x - x0) + math.abs(y - y0) > 60 then settle() return true end
      for i = 1, 4 do step(DIRS[i][1]) frames(10) if map() ~= m or not free() then break end end
    end
    settle()
    if map() ~= m then CAME = m if m == 0 or map() == 0 then area_fights = 0 end note(string.format("to map %03X", map())) return true end
    talk_out()
    if map() ~= m then return true end
  end
  return nil, "the door did not open: " .. (what or "")
end
function go(to) return through(function(d) return d.to == to end, string.format("map %03X", to)) end
-- From map to map over all doors; what cannot be walked is tried another way.
function travel(to, cap)
  local shut = {}
  for _ = 1, cap or 40 do
    if map() == to then return true end
    if not free() then talk_out() end
    if not free() then return nil, "not free" end
    local first, q, h, seen, come = {}, { map() }, 1, { [map()] = true }, nil
    while h <= #q and not come do
      local m = q[h] h = h + 1
      for i, d in ipairs(doors(m)) do
        if not seen[d.to] and not shut[m * 256 + i] and d.to < 0x200 then
          seen[d.to] = true first[d.to] = first[m] or { m, d.to }
          if d.to == to then come = first[d.to] break end
          q[#q + 1] = d.to
        end
      end
      if h % 20 == 0 then emu.frameadvance() end
    end
    if not come then return nil, string.format("no way from %03X to %03X", map(), to) end
    local m = map()
    local r = through(function(d) return d.to == come[2] and not shut[m * 256 + d.y * 7 + d.x + (d.code or 0)] end, string.format("%03X", come[2]))
    if not r and map() == m then note("shut " .. come[2]) for i, d in ipairs(doors(m)) do if d.to == come[2] then shut[m * 256 + i] = true end end end
  end
  return nil, "too many doors"
end
-- Through towers and caves whose maps have several rooms: always the reachable door used least, the one nearer to the goal first.
function seek(to, x0, y0, cap, stay)                   -- x0, y0: to the room with that spot; stay(map) = false: do not go there
  local used, far, smashed, tried = {}, { [to] = 0 }, {}, {}
  local q, h, back = { to }, 1, {}
  for m = 0, 0x1EF do for _, d in ipairs(doors(m)) do back[d.to] = back[d.to] or {} table.insert(back[d.to], m) end if m % 6 == 5 then emu.frameadvance() end end
  while h <= #q do for _, m in ipairs(back[q[h]] or {}) do if not far[m] and m ~= 0 then far[m] = far[q[h]] + 1 q[#q + 1] = m end end h = h + 1 end
  for _ = 1, cap or 60 do
    if map() == to and (not x0 or flood(function(a, b) return math.abs(a - x0) + math.abs(b - y0) <= 1 end, nil)) then return true end
    if not free() then talk_out() end
    local m, best, cost = map(), nil, 1e9
    for _, d in ipairs(open_doors()) do
      local k = m * 65536 + d.y * 16 + d.x % 16
      local c = (used[k] or 0) * 100 + (far[d.to] or 50)
      if d.to == 0 and to ~= 0 or stay and stay(d.to) == false then c = c + 5000 end
      if c < cost then best, cost = { d, k }, c end
    end
    if cost >= 100 and seven(tried) then landed(used) goto continue end
    if cost >= 100 and E(0x86) and not smashed[m] then smashed[m] = true if smash() > 0 then best = nil end end
    if not best and not smashed[m] or cost >= 5000 then return nil, "no door left" end
    if best then
    local d, k = best[1], best[2]
    used[k] = (used[k] or 0) + 1
    local ok = through(function(e) return e == d end, string.format("%03X", d.to))
    if ok then landed(used)
    else used[k] = used[k] + 3 end
    end
    ::continue::
  end
  return nil, "too many doors"
end
function landed(used) local x, y = pos() add_stairs() for _, e in ipairs(doors()) do if math.abs(e.x - x) + math.abs(e.y - y) <= 3 then local b = map() * 65536 + e.y * 16 + e.x % 16 used[b] = (used[b] or 0) + 1 end end end
-- Onto the ground codes 7 that are no listed door (some are stairs), each once. True when one led to another map.
function seven(tried)
  if rd8(A_KIND) ~= 3 then return false end
  local t, m = {}, map()
  flood(function(x, y, c) if c == 7 and not tried[m * 65536 * 32 + y * 512 + x] then t[#t + 1] = { x, y } end return false end, nil)
  for _, p in ipairs(t) do
    tried[m * 65536 * 32 + p[2] * 512 + p[1]] = true
    walk_to(p[1], p[2]) frames(20)
    if map() ~= m then settle() table.insert(doors(m), { x = p[1], y = p[2], to = map(), tx = 0, ty = 0, f = 0 }) OUT_MAP = -1 note(string.format("stairs %d,%d to %03X", p[1], p[2], map())) return true end
  end
  return false
end
function open_doors()
  local codes, t = {}, {}
  add_stairs()
  local _, from = flood(function(_, _, c) codes[c] = true return false end, nil)
  for _, d in ipairs(doors()) do
    local ok = d.code and codes[d.code] or not d.code and from[key(d.x, d.y)] ~= nil
    if not d.code then for j = 1, 4 do ok = ok or from[key(d.x + DIRS[j][2], d.y + DIRS[j][3])] ~= nil end end
    if ok then t[#t + 1] = d end
  end
  return t
end
function exits()                                       -- the doors that can be walked to from here
  local codes = {}
  local _, from = flood(function(_, _, t) codes[t] = true return false end, nil)
  local t = {}
  for i, d in ipairs(doors()) do
    local ok = d.code and codes[d.code] or from[key(d.x, d.y)] ~= nil
    if not d.code then for j = 1, 4 do ok = ok or from[key(d.x + DIRS[j][2], d.y + DIRS[j][3])] ~= nil end end
    if ok then t[#t + 1] = d.code and string.format("out%d>%03X", d.code, d.to) or string.format("%d,%d>%03X", d.x, d.y, d.to) end
  end
  return table.concat(t, " ")
end
function look_round()                                  -- where he is, who is here, and which ways lead out
  local t = {}
  local _, from = flood(function() return false end, nil)
  for _, s in ipairs(people()) do
    local x, y, _, sprite = person(s)
    local ok = false for j = 1, 4 do for r = 1, 2 do ok = ok or from[key(x + r * DIRS[j][2], y + r * DIRS[j][3])] ~= nil end end
    if ok then t[#t + 1] = string.format("#%d at %d,%d (%X)", s, x, y, sprite) end
  end
  print("SAY " .. diag()) print("  people: " .. table.concat(t, "; ")) print("  doors: " .. exits())
end
function draw(r)                                       -- the neighbourhood as text: # closed, . open, = ledge, @ he, o someone, D door
  read_layer()
  local x, y = pos()
  local who, dr = occupied(), {}
  for _, d in ipairs(doors()) do dr[key(d.x, d.y)] = true end
  for b = y - r, y + r do
    local s = ""
    for a = x - r * 2, x + r * 2 do local k = key(a, b) local t = terrain(a, b) s = s .. (a == x and b == y and "@" or who[k] and "o" or dr[k] and "D" or not can(t) and "#" or (t == 2 or t == 6) and "=" or ".") end
    print(s) emu.frameadvance()
  end
end

-- ---- text -----------------------------------------------------------------------------------------------------------------
ANSWERS = {}                                           -- the next choices: "Up"/"Down"/"Left"/"Right" moves before A, or "B" for no
function say(...) ANSWERS = { ... } end
-- Through text, scenes and battles until he has been free for `hold` frames.
function talk_out(cap, hold)
  local quiet, f0, n = 0, emu.framecount(), 0
  while emu.framecount() - f0 < (cap or 20000) do
    if in_battle() then local s = emu.framecount() fight() quiet, f0 = 0, f0 + emu.framecount() - s
    elseif free() then quiet = quiet + 1 if quiet > (hold or 150) then return true end emu.frameadvance()
    else
      quiet, n = 0, n + 1
      if rd8(A_MENU) == 1 or rd8(A_MENU) == 3 then press("B", 2, 16)
      elseif rd8(A_BOX) ~= 0 and #ANSWERS > 0 and asking_choice() then local a = table.remove(ANSWERS, 1) note("answer " .. a) if a == "B" then press("B", 2, 20) else if a ~= "A" then press(a, 3, 10) end press("A", 2, 20) end
      elseif n % 60 == 50 then press("B", 2, 14)
      elseif rd8(A_BOX) ~= 0 then press("A", 2, 10)
      else frames(12) if n % 20 == 19 then press("A", 2, 10) end end
    end
  end
  return false
end
function asking_choice() return CHOICE == nil or rd8(CHOICE) ~= 0 end
-- To a person or a thing, face it and press A. Reaches over a counter too.
function talk(s)
  local x, y = person(s)
  for reach = 1, 2 do
    for _ = 1, 4 do
      x, y = person(s)
      local r = walk(function(a, b, t) return (a == x and math.abs(b - y) == reach or b == y and math.abs(a - x) == reach) and can(t) end, "person " .. s)
      if r == "event" then talk_out() return "event" end
      if not r then break end
      local a, b = pos()
      x, y = person(s)
      if (a == x or b == y) and math.abs(a - x) + math.abs(b - y) <= reach then
        face(a == x and (b > y and 1 or 3) or (a < x and 2 or 4))
        press("A", 3, 10)
        for _ = 1, 40 do if not free() then break end emu.frameadvance() end
        if not free() then talk_out() return "talked" end
      end
      frames(20)
    end
  end
  return nil
end
function talk_at(x, y) local best, d = nil, 4 for _, s in ipairs(people()) do local a, b = person(s) local e = math.abs(a - x) + math.abs(b - y) if e < d then best, d = s, e end end return best and talk(best) end
function push_at(x, y)                                 -- stand beside tile x,y, face it, press A: a chest, a cabinet, a switch
  local r = walk(function(a, b, t) return math.abs(a - x) + math.abs(b - y) == 1 and can(t) end, "beside " .. x .. "," .. y)
  if r ~= "there" then return r end
  local a, b = pos()
  face(a == x and (b > y and 1 or 3) or (a < x and 2 or 4)) press("A", 6, 30) talk_out()
  return "pressed"
end
function talk_all(done)                                -- everyone who can be reached, until done() or the story moved
  local mark, m = story_mark(), map()
  for _, s in ipairs(people()) do
    if map() ~= m then break end
    talk(s)
    if done and done() or not done and story_mark() ~= mark then break end
  end
  print("NEWS " .. story_news())
end

-- ---- battle ---------------------------------------------------------------------------------------------------------------
function battler(i) return 0x1000 + 0xA0 * i end
function members() local t = {} for i = 0, 7 do local a = battler(i) if rd8(a) == 3 or not in_battle() and rd8(a + 0x4A) > 0 and rd8(a + 0x48) & 0x40 == 0 then t[#t + 1] = { i = i, a = a, id = rd8(a + 0xE), level = rd8(a + 0x4A), max = rd16(a + 0x4C), hp = rd16(a + 0x4E) } end end return t end
function foes() local t = {} for i = 0, 7 do local a = 0x1580 + 0xA0 * i if rd8(a) ~= 0 and rd16(a + 0x4C) > 0 then t[#t + 1] = { i = i, id = rd8(a + 0xE), max = rd16(a + 0x4C), hp = rd16(a + 0x4E) } end end return t end
WEAKEN = false                                         -- true: enemies come down to 1 HP (practice only)
function fight(cap)
  local f0, last, sum0, said = emu.framecount(), emu.framecount(), -1, false
  while in_battle() do
    local now, foe, sum = emu.framecount(), foes(), 0
    for _, f in ipairs(foe) do sum = sum + f.hp end for _, p in ipairs(members()) do sum = sum + 7 * p.hp end
    if sum ~= sum0 then sum0, last = sum, now end
    if now - f0 > (cap or 60000) then fail("the battle did not end") end
    if now - last > 9000 then fail("the battle stands still") end
    if not said and #foe > 0 and rd8(A_ASKS) == 8 then said = true local s = {} for _, f in ipairs(foe) do s[#s + 1] = string.format("%02X/%d", f.id, f.max) end note("battle " .. table.concat(s, " ")) print("BATTLE " .. table.concat(s, " ") .. " " .. diag()) end
    if GOD then for _, p in ipairs(members()) do if p.hp > 0 and p.hp < p.max then wr16(p.a + 0x4E, p.max) end end end
    if WEAKEN then for _, f in ipairs(foe) do if f.hp > 1 then wr16(0x1580 + 0xA0 * f.i + 0x4E, 1) end end end
    if rd8(A_ASKS) == 8 and rd8(A_SCREEN) ~= 0 and FIGHT_PLAN and FIGHT_PLAN(foe) then
    elseif rd8(A_ASKS) == 8 then
      frames(4)
      for _ = 1, 8 do local c = rd8(A_CURSOR) if c == 0 then break end press(c <= 3 and "Left" or "Right", 2, 6) end
      press("A", 2, 10)
    else press("A", 2, 8) end
  end
  area_fights = area_fights + 1
  wait_until(function() return free() or rd8(A_BOX) ~= 0 end, 1200)
end

-- ---- cheats: to learn the way. No random battles, strong and healed. Bosses are still fought. ----------------------------------
function heal() for i = 0, 7 do local a = battler(i) if rd8(a + 0x4A) > 0 and rd16(a + 0x4C) > 0 then wr16(a + 0x4E, rd16(a + 0x4C)) wr16(a + 0x52, rd16(a + 0x50)) wr8(a + 0x49, 0) end end end
function fast()
  local function put(r) if rd8(r + 0x0A) == 0 or rd16(r + 0x0C) == 0 then return end
    for _, o in ipairs{ 0x0C, 0x0E } do wr16(r + o, 999) end
    if rd16(r + 0x10) > 0 then wr16(r + 0x10, 250) wr16(r + 0x12, 250) end
    for _, o in ipairs{ 0x17, 0x18, 0x1A, 0x1C } do wr8(r + o, 250) end
    wr16(r + 0x1D, 450) wr16(r + 0x1F, 450) wr8(r + 0x22, 250) wr8(r + 9, 0) end
  if in_battle() then return end
  for i = 0, 7 do put(battler(i) + 0x40) put(0x51C0 + 64 * i) end
  if gold() < 200000 then wr16(0x5020, 300000 & 65535) wr8(0x5022, 300000 >> 16) end
end

-- The member with this id to the front (R turns the front row: party_rotate.txt = lr).
function leader(id) for _ = 1, 5 do if rd8(0x100E) == id then return true end wait_until(free, 200) press("R", 3, 20) end return false end

-- ---- the story as the game keeps it ---------------------------------------------------------------------------------------
-- Event flags $5480-$54CF, map states $54E0-$54F7 (above that: who walks where, new at every visit), chapter, party.
local function each_bit(f) for a = 0x5400, 0x54F7 do if a < 0x54D0 or a >= 0x54E0 then local v = rd8(a) for b = 0, 7 do f(a * 8 + b - 0x5480 * 8, v >> b & 1, a) end end end end
function E(n) return rd8(0x5480 + (n >> 3)) >> (n & 7) & 1 == 1 end
function set_flag(n) wr8(0x5480 + (n >> 3), rd8(0x5480 + (n >> 3)) | 1 << (n & 7)) end
function bag() local t = {} for i = 0, 63 do local w = rd16(0x5140 + 2 * i) if w & 0xFF ~= 0 then t[#t + 1] = w & 0x30FF end end return t end
function has(w) for _, v in ipairs(bag()) do if v == w then return true end end return false end
function party() local t = {} for i = 0, 7 do local v = rd8(0x5038 + i) if v == 0xFF then break end t[#t + 1] = v end return t end
function story_mark() local t = { rd8(A_CHAPTER), table.concat(party(), ",") } for a = 0x5480, 0x54F7 do if a < 0x54D0 or a >= 0x54E0 then t[#t + 1] = rd8(a) end end return table.concat(t, ".") end
local told
function story_news()
  local now, t = {}, {}
  each_bit(function(n, v, a) now[n] = v if told and told[n] ~= v then t[#t + 1] = (v == 1 and "+" or "-") .. (a < 0x5480 and string.format("chest%X", n + 0x400) or a >= 0x54E0 and string.format("B%X", n - 0x300) or string.format("%X", n)) end end)
  now.c, now.p = rd8(A_CHAPTER), table.concat(party(), ",")
  if told and told.c ~= now.c then t[#t + 1] = "chapter " .. now.c end
  if told and told.p ~= now.p then t[#t + 1] = "party " .. now.p end
  local b = {} for _, w in ipairs(bag()) do b[w] = true end now.b = b
  if told then for w in pairs(b) do if not told.b[w] then t[#t + 1] = string.format("item %04X", w) end end end
  told = now
  return table.concat(t, " ")
end
function story_line() local t = {} each_bit(function(n, v, a) if v == 1 and a >= 0x5480 and a < 0x54D0 then t[#t + 1] = string.format("%X", n) end end) return "chapter " .. rd8(A_CHAPTER) .. " party " .. table.concat(party(), ",") .. " flags " .. table.concat(t, " ") end

-- ---- test levers -----------------------------------------------------------------------------------------------------------
-- Teleport to tile x,y of map m (without them: where the first door from elsewhere leads), as the end of a door step does it.
local ENTRY
function entrances()
  if ENTRY then return ENTRY end
  local t = {}
  for m = 0, 0x1FF do for _, d in ipairs(doors(m)) do if d.to ~= m and d.to < 0x200 then t[d.to] = t[d.to] or {} table.insert(t[d.to], { d.tx, d.ty, d.f, m }) end end if m % 6 == 5 then emu.frameadvance() end end
  ENTRY = t
  return t
end
function tp(m, x, y, f)
  if not free() then talk_out() end
  if not x then local e = entrances()[m] if not e then return nil, "no door leads there" end x, y, f = e[1][1], e[1][2], e[1][3] end
  frames(16)
  wr16(0x0C9E, map()) wr16(A_MAP, m) wr16(0x5010, m)
  wr16(0x1006, x * 16 + 8) wr16(0x5013, x * 16 + 8) wr16(0x1009, y * 16 + 12) wr16(0x5016, y * 16 + 12)
  wr8(0x1034, f or 2) wr8(0x5018, f or 2) wr8(0x0C91, 1) wr8(A_MODE, 0)
  for _ = 1, 700 do emu.frameadvance() if rd8(A_SCENE) == 0 then break end end
  settle(700)
  if picture then for _ = 1, 60 do if mode() == 2 and picture()[1] == 15 then break end frames(12) end end   -- some maps load slowly
  return map() == m
end
function shuttle(n)                                    -- to and fro beside this spot until a random battle starts ($8A:DE1C)
  local function clear(a, b) for _, e in ipairs(doors()) do if math.abs(e.x - a) + math.abs(e.y - b) < 3 then return false end end return true end
  walk(clear, "open ground")
  read_layer()
  local x, y = pos()
  local d for i = 1, 4 do if can(terrain(x + DIRS[i][2], y + DIRS[i][3])) and not occupied()[key(x + DIRS[i][2], y + DIRS[i][3])] then d = i break end end
  for i = 1, d and n or 0 do
    wr8(A_STEPS, 56) wr8(A_STEPS + 1, 0)
    step(DIRS[i % 2 == 1 and d or (d + 1) % 4 + 1][1])
    if in_battle() or not free() then break end
  end
end
function battle(f, bg)                                 -- the next steps start this battle (hex numbers), where random battles happen
  game.command("formation", string.format("%02X %s", f, bg and string.format("%02X", bg) or ""))
  local was, n = NO_BATTLES, area_fights NO_BATTLES, area_fights = false, 0
  shuttle(200)
  NO_BATTLES, area_fights = was, n
  return in_battle()
end
-- The room as text with what he can reach: . reached, , open but not reached, digits: the other ground codes there, # closed, o someone, D door.
function chart(x0, y0, x1, y1)
  local x, y = pos()
  x0, y0, x1, y1 = x0 or x - 32, y0 or y - 24, x1 or x + 32, y1 or y + 24
  local who, dr, _, from = occupied(), {}, flood(function() return false end, who)
  for _, d in ipairs(doors()) do dr[d.y * 512 + d.x] = true end
  print("from " .. x0 .. "," .. y0)
  for b = y0, y1 do
    local s = ""
    for a = x0, x1 do
      local k = b * 512 + a local t = terrain(a, b)
      s = s .. (a == x and b == y and "@" or who[k] and "o" or dr[k] and "D" or not can(t) and "#" or t > 0 and string.format("%X", t) or from[k] and "." or ",")
    end
    print(s) emu.frameadvance()
  end
end
function need(c, s) if not c then fail(s or "what this order was for") end return c end   -- a goal is only kept when it is true
-- Presses A on every tile of the box in all four directions, nearest first, until something happens. Returns where.
function search(x0, y0, x1, y1, wanted)                   -- wanted = an item: talk on the way does not stop the search
  read_layer()
  local t, x, y = {}, pos()
  for b = y0, y1 do emu.frameadvance() for a = x0, x1 do if can(terrain(a, b)) and not way_out(terrain(a, b), b * 512 + a) then t[#t + 1] = { a, b, math.abs(a - x) + math.abs(b - y) } end end end
  table.sort(t, function(p, q) return p[3] < q[3] end)
  local mark, m0 = story_mark(), map()
  for _, p in ipairs(t) do
    local r = walk_to(p[1], p[2])
    if r == "event" then talk_out() end
    if map() ~= m0 then return nil, "left the map" end
    if r == "there" then for d = 1, 4 do
      local someone = false for _, q in ipairs(people()) do local a, b, _, sp = person(q) if sp < 0x66 and math.abs(a - p[1] - DIRS[d][2]) + math.abs(b - p[2] - DIRS[d][3]) <= 0 then someone = true end end
      if someone then goto next_dir end
      step(DIRS[d][1]) press("A", 6, 24)
      local said = not free() if said then talk_out() end if story_mark() ~= mark or said and not wanted or wanted and has(wanted) then print("search " .. p[1] .. "," .. p[2] .. " " .. DIRS[d][1]) return p[1], p[2], d end
      local a, b = pos() if a ~= p[1] or b ~= p[2] then walk_to(p[1], p[2]) end
      ::next_dir::
    end end
    if story_mark() ~= mark then return p[1], p[2] end
  end
end
-- Buys line n (from 0) of the list of the shop whose keeper is person s; he stands before the counter.
function buy(s, n)
  local x, y = person(s)
  walk(function(a, b) return a == x and b > y and b - y <= 2 end, "the counter")
  step("Up") press("A", 5, 40)
  for _ = 1, 12 do if rd8(A_SCREEN) == 6 then break end press("A", 3, 30) end
  frames(30) for _ = 1, n do press("Down", 3, 10) end
  local g = gold() press("A", 3, 30)
  for _ = 1, 12 do if free() then break end press("B", 3, 40) end
  return gold() < g
end
-- From the world map into the sea (Gills, or Gobi alone): down the nearest beach. x, y, r: only a beach near that spot.
function dive(x, y, r)
  local m, not_here = map(), {}
  if FISH then                                            -- the big fish cannot go ashore: to within a few steps, then change back
    local near_it, why = walk(function(a, b) if math.abs(a - x) + math.abs(b - y) > (r or 6) + 2 then return false end
      for i = 1, 4 do if terrain(a + DIRS[i][2], b + DIRS[i][3]) == 7 then return true end end return false end, "the shore")
    if near_it ~= "there" then return near_it, why end
    wait_until(free, 300) frames(60) press("A", 6, 90) talk_out() frames(60) FISH = false forget_ground()
  end
  for _ = 1, 4 do
    local ok = walk(function(a, b, t) return t == 7 and not not_here[b * 512 + a] and (not x or math.abs(a - x) + math.abs(b - y) <= (r or 6)) end, "a beach")
    if not ok then return nil, "no beach" end
    local a, b = pos() not_here[b * 512 + a] = true
    for i = 1, 4 do if not can(terrain(a + DIRS[i][2], b + DIRS[i][3])) then for _ = 1, 3 do step(DIRS[i][1]) if not free() then talk_out() end if map() ~= m then settle() return true end end end end
  end
  return nil, "no way down"
end
-- On the sea floor, with the Sphere: Gobi turns into the big fish (no battles, swims over deep places) until the next dive().
function fish() lead(4) press("A", 6, 60) talk_out() frames(60) FISH = true end
function scene() return talk_out(12000, 700) end         -- a story scene with pauses in it: until nothing has happened for a while
function links(...) for _, m in ipairs{ ... } do local s = "" for _, d in ipairs(doors(m)) do s = s .. string.format("%s%d,%d>%03X(%d,%d) ", d.code and "c" .. d.code or "", d.x, d.y, d.to, d.tx, d.ty) end print(string.format("%03X ", m), s) end end
-- Ox breaks what he can reach: rocks (0x126) and cracked walls (0xCC). Returns how many gave way.
function smash()
  local n = 0
  lead(3)
  for _, s in ipairs(people()) do
    local x, y, _, sprite = person(s)
    if sprite == 0xCC or sprite == 0x126 then
      local mark = rd16(PEOPLE + 64 * s) + rd16(PEOPLE + 64 * s + 0x10)
      if push_at(x, y) == "pressed" and rd16(PEOPLE + 64 * s) + rd16(PEOPLE + 64 * s + 0x10) ~= mark then n = n + 1 end
    end
  end
  forget_ground()
  return n
end
-- Rooms drawn in mode 7 (the lab for tiny people) have no readable ground: feel the way, straight on until a wall, then turn.
-- dirs = the order of preference; true when he came to another map.
function grope(cap, dirs)
  local m, seen, trail = map(), {}, {}
  local x, y = pos() seen[key(x, y)] = true
  for _ = 1, cap or 400 do
    local moved = false
    for _, d in ipairs(dirs or { "Up", "Right", "Left", "Down" }) do
      local dx, dy = 0, 0 for i = 1, 4 do if DIRS[i][1] == d then dx, dy = DIRS[i][2], DIRS[i][3] end end
      if not seen[key(x + dx, y + dy)] then
        seen[key(x + dx, y + dy)] = true
        step(d)
        if in_battle() then fight() settle() end
        if map() ~= m then settle() return true end
        local a, b = pos()
        if a ~= x or b ~= y then
          if math.abs(a - x) + math.abs(b - y) > 1 then note(string.format("moved %d,%d to %d,%d", x, y, a, b)) end
          trail[#trail + 1] = d x, y, moved = a, b, true seen[key(x, y)] = true break
        end
      end
    end
    if not moved then
      local d = table.remove(trail) if not d then return nil, "felt everywhere" end
      step(({ Up = "Down", Down = "Up", Left = "Right", Right = "Left" })[d]) x, y = pos()
    end
  end
  return nil, "cap"
end
-- One step each, with a wait for whatever carries him afterwards: "U U R" and so on. Prints where he ends.
function moves(s, wait)
  local names, out = { U = "Up", D = "Down", L = "Left", R = "Right", A = "A" }, {}
  for c in string.gmatch(s, "[UDLRA]") do
    if c == "A" then press("A", 6, 40) if not free() then talk_out() end else step(names[c]) end
    local x, y, still = 0, 0, 0
    for _ = 1, 600 do emu.frameadvance() local a, b = pos() if a == x and b == y then still = still + 1 else still = 0 end x, y = a, b if still > (wait or 24) then break end end
    if in_battle() then fight() settle() end
    out[#out + 1] = c .. x .. "," .. y
  end
  return table.concat(out, " ") .. " map " .. string.format("%03X", map())
end
-- The place (0-3 in front, 4-7 waiting) of a member, or nil.
function place(id) for i = 0, 7 do if rd8(battler(i)) ~= 0 and rd8(battler(i) + 0xE) == id and rd8(battler(i) + 0x4A) > 0 then return i end end end
-- Changes two members' places with the main menu, as a player does: swap(4, 1) brings Gobi in for Bo.
function swap(a, b)
  local pa, pb = place(a), place(b)
  if not pa or not pb then return nil, "not in the party" end
  wait_until(free, 300)
  press("X", 3, 150) press("B", 3, 60)
  for _ = 1, 8 do press("Left", 3, 12) end
  for _ = 1, 5 do press("Right", 3, 20) end
  press("A", 3, 60)
  for _, p in ipairs{ pa, pb } do
    if p >= 4 then press("Right", 3, 30) end
    for _ = 1, p % 4 do press("Down", 3, 30) end
    press("A", 3, 60)
  end
  for _ = 1, 6 do if rd8(A_MENU) == 0 then break end press("B", 3, 60) end
  return place(a) == pb and place(b) == pa
end
-- Brings a member to the front of the line, out of the waiting group if needed.
function lead(id) if (place(id) or 9) >= 4 then local out = 3 for i = 3, 0, -1 do local o = rd8(battler(i) + 0xE) if o ~= 0 then out = o break end end swap(id, out) end return leader(id) end
-- Uses an item (its number) from the menu, as a player does: DkKey for night, LtKey for day, a sphere, a ration.
function use(id)
  local at = nil
  for i = 0, 63 do if rd16(0x5140 + 2 * i) & 0x30FF == id then at = i break end end
  if not at then return nil, "not in the bag" end
  wait_until(free, 300)
  press("X", 3, 150)                                     -- the menu always opens on the bag, with the hand chosen
  press("A", 3, 60)
  for _ = 1, at // 3 do press("Down", 3, 14) end
  for _ = 1, at % 3 do press("Right", 3, 14) end
  if USE_SHOT then shot("use") frames(3) end
  press("A", 3, 90)
  if USE_SHOT then shot("use2") frames(3) end
  press("A", 3, 60)
  for _ = 1, 8 do if rd8(A_MENU) == 0 and rd8(A_BOX) == 0 then break end press("B", 3, 60) end
  return true
end
-- Pushes the box at x,y one tile: shove(98, 2924, "Left"). A box moves when the direction is held against it for a while.
function shove(x, y, d)
  local dx, dy = 0, 0 for i = 1, 4 do if DIRS[i][1] == d then dx, dy = DIRS[i][2], DIRS[i][3] end end
  local ok, why = walk_to(x - dx, y - dy) if ok ~= "there" then return ok, why end
  for _ = 1, 100 do press(d, 1, 0) local still = false
    for _, s in ipairs(people()) do local a, b = person(s) if a == x and b == y then still = true end end
    if not still or not free() then break end end
  frames(40) if map() ~= G_MAP then settle() end
  for _, s in ipairs(people()) do local a, b = person(s) if a == x and b == y then return false end end
  return true
end
-- The room that turns (Mote's dream): the ground cannot be read and the floor turns, so "Up" may lead anywhere.
-- Learns the way as he goes: every tile he has stood on, every wall he has met, and how far the room is turned now.
-- tx, ty = where the way out is thought to be. True when he came to another map.
ANGLES, JUNCTION = ANGLES or {}, JUNCTION or {}
WALLS, FLOOR = WALLS or {}, FLOOR or {}
function explore(tx, ty, cap)
  local V, m, turn = { { 0, -1 }, { 1, 0 }, { 0, 1 }, { -1, 0 } }, map(), 0
  local sure = false
  local B = { "Up", "Right", "Down", "Left" }
  for n = 1, cap or 1500 do
    if in_battle() then fight() settle() end
    if map() ~= m then settle() return true end
    local x, y = pos() FLOOR[key(x, y)] = true
    -- the nearest unknown tile beside the known floor, the exit's side first
    local seen, queue, best, goal = { [key(x, y)] = 0 }, { { x, y } }, 1e9, nil
    local head = 1
    while head <= #queue do
      local q = queue[head] head = head + 1
      if head % 200 == 0 then emu.frameadvance() end
      local d = seen[key(q[1], q[2])]
      for i = 1, 4 do
        local a, b = q[1] + V[i][1], q[2] + V[i][2]
        local k = key(a, b)
        if a >= 0 and b >= 0 and not seen[k] and not WALLS[k] then
          seen[k] = d + 1
          local first = q[3] or i
          if FLOOR[k] then queue[#queue + 1] = { a, b, first }
          else local c = d + 1 + (math.abs(a - tx) + math.abs(b - ty)) * 0.5 if c < best then best, goal = c, first end end
        end
      end
    end
    if not goal then return nil, "felt everywhere" end
    local want = V[goal]
    local function s3(v) return v < 0x40 and 0 or v < 0x8000 and 1 or v > 0xFFC0 and 0 or 2 end
    local function sig() return s3(rd16(0xDF0)) * 3 + s3(rd16(0xDF2)) end       -- the picture's own turn (mode 7 A and B)
    if not sure and ANGLES[sig()] then turn, sure = ANGLES[sig()], true end
    local before = sig()
    for try = 0, 3 do
      local b, turned = (goal - 1 - turn + try) % 4 + 1, false
      step(B[b])
      do local a, c = pos() frames((a == x and c == y or JUNCTION[key(a, c)]) and 40 or 4) if rd8(0xCAD) ~= 0 then JUNCTION[key(a, c)] = true end end
      for _ = 1, 900 do                                    -- $0CAD: the floor is turning
        if in_battle() or map() ~= m then break end
        if rd8(0xCAD) ~= 0 then turned = true elseif free() then break end
        emu.frameadvance()
      end
      if in_battle() or map() ~= m then break end
      local a, c = pos()
      if a ~= x or c ~= y then
        for i = 1, 4 do if V[i][1] == a - x and V[i][2] == c - y then turn = (i - b) % 4 ANGLES[before] = turn end end
        sure = not turned
        break
      end
      if turned then sure = false break end
      if sure then WALLS[key(x + want[1], y + want[2])] = true break end
    end
  end
  return nil, "cap"
end
-- A spell from the menu: who, its row and column in the list (0 = first). Bleu: Exit 0,0, Warp 2,2. Nina: Warp 2,2.
function cast(who, row, col, pick)
  local p = place(who) if not p then return nil, "not in the party" end
  wait_until(free, 300)
  press("X", 3, 150) press("B", 3, 60) press("Right", 3, 30) press("Right", 3, 30) press("A", 3, 60)
  if p >= 4 then press("Right", 3, 30) end
  for _ = 1, p % 4 do press("Down", 3, 30) end
  press("A", 3, 60)
  for _ = 1, row do press("Down", 3, 20) end
  for _ = 1, col do press("Right", 3, 20) end
  press("A", 3, 90)
  for _ = 1, (pick or 0) // 3 do press("Down", 3, 20) end
  for _ = 1, (pick or 0) % 3 do press("Right", 3, 20) end
  if USE_SHOT then shot("use") frames(3) end
  if pick then press("A", 3, 90) end
  if USE_SHOT then shot("use2") frames(3) end
  for _ = 1, 8 do if rd8(A_MENU) == 0 and rd8(A_BOX) == 0 then break end press("B", 3, 60) end
  frames(200) settle()
  return true
end
-- Floors with arrow tiles (Tock): a tile throws him along. Tries every arrow, remembers where it ends, until a door for which
-- ok(d) is true can be reached on foot. ARROW_LAND[map][tile] = region it ends in; ARROW_AT[map][region] = arrows at its edge.
ARROW_LAND, ARROW_AT = ARROW_LAND or {}, ARROW_AT or {}
function arrows(ok, cap)
  local m, old = map(), CAN
  ARROW_LAND[m], ARROW_AT[m] = ARROW_LAND[m] or {}, ARROW_AT[m] or {}
  local land, at = ARROW_LAND[m], ARROW_AT[m]
  local function arrow(t) return t >= 12 and t <= 15 end
  local function done(...) CAN = old return ... end
  CAN = function(t, mm) if arrow(t) and map() == m then return false end return old and old(t, mm) end
  local last
  for n = 1, cap or 40 do
    if in_battle() then fight() talk_out(nil, 20) end
    if map() ~= m then return done(true, "map " .. map()) end
    local list, id, seen = {}, math.huge, {}
    local _, from = flood(function(x, y, t) local k = key(x, y) if arrow(t) and not seen[k] then seen[k] = true list[#list + 1] = k end return false end)
    for k in pairs(from) do if k < id then id = k end end
    at[id] = list
    if last then land[last] = id last = nil end
    list.doors = {}
    for _, d in ipairs(doors()) do
      if not d.code then for i = 1, 4 do if from[key(d.x - DIRS[i][2], d.y - DIRS[i][3])] then list.doors[#list.doors + 1] = d break end end end
      if not d.code and ok(d) then
        for i = 1, 4 do if from[key(d.x - DIRS[i][2], d.y - DIRS[i][3])] then return done(through(function(e) return e.x == d.x and e.y == d.y end, "door past the arrows")) end end
        if from[key(d.x, d.y)] then return done(through(function(e) return e.x == d.x and e.y == d.y end, "door past the arrows")) end
      end
    end
    local go_k, known
    local q, first, h = { id }, { [id] = 0 }, 1
    while h <= #q and not known do
      local r = q[h] h = h + 1
      if r ~= id then for _, d in ipairs((at[r] or {}).doors or {}) do if ok(d) then known = first[r] break end end end
      for _, k in ipairs(at[r] or {}) do
        if not land[k] then go_k = go_k or first[r] ~= 0 and first[r] or k end
        local to = land[k]
        if to and to ~= -1 and first[to] == nil then first[to] = first[r] ~= 0 and first[r] or k q[#q + 1] = to end
      end
    end
    go_k = known or go_k
    if not go_k then return done(nil, "every arrow tried") end
    local r = walk(function(x, y) return key(x, y) == go_k end, "an arrow")
    local sx, sy, same = -1, -1, 0
    for _ = 1, 900 do
      emu.frameadvance()
      local x, y = rd16(0x1006), rd16(0x1009)
      if x == sx and y == sy and free() then same = same + 1 else same = 0 end
      sx, sy = x, y
      if same > 75 or map() ~= m or in_battle() then break end
    end
    if in_battle() then fight() talk_out(nil, 20) end
    if not r then land[go_k] = -1 else last = go_k end
    local x, y = pos()
    note("arrow " .. go_k % 512 .. "," .. go_k // 512 .. " to " .. x .. "," .. y)
  end
  return done(nil, "cap")
end
-- Bleu's Warp, only out of doors: lands in the town's dragon shrine (or near it). The list grows with the towns seen, so say the place.
TOWNS = { "Drogen", "Camlon", "Winlan", "Romero", "Tantar", "Auria", "Bleak", "Arad", "Gant", "Gust", "Carmen", "Spring", "Tunlan", "Wisdon", "Gramor", "Scande" }
function warp(name) for i, n in ipairs(TOWNS) do if n == name then local m = map() cast(7, 2, 2, i - 1) return map() ~= m, map() end end end
-- Grown Nina as the great bird (world map): over everything to x,y, then down on the nearest open ground. FLYING = already up.
FLYING = FLYING or false
function fly(x, y, stay)
  local function up() return rd8(0x101E) == 0x30 and rd8(0x1003) == 6 end
  FLYING = up()
  if not FLYING then lead(2) press("A", 5, 120) talk_out() FLYING = true end
  local function to(tx, ty)
    for _ = 1, 4000 do
      local a, b = pos()
      local dx = (tx - a + 256) % 512 - 256
      if a == tx and b == ty then return true end
      joypad.set(btn(dx ~= 0 and (dx > 0 and "Right" or "Left") or (b < ty and "Down" or "Up")), 1)
      emu.frameadvance()
      if map() ~= 0 then FLYING = false return true end
    end
  end
  to(x, y) frames(20)
  if stay or map() ~= 0 then return true, map() end
  read_layer()
  for r = 0, 12 do for a = x - r, x + r do for b = y - r, y + r do
    if math.max(math.abs(a - x), math.abs(b - y)) == r and terrain(a, b) == 0 then
      to(a, b) frames(20) press("A", 5, 120)
      FLYING = false
      if not up() then return true, pos() end
    end
  end end end
end
-- Karn opens the locked doors (sprite A0) that can be reached here.
function locks()
  lead(5)
  local n = 0
  for _, s in ipairs(people()) do
    local x, y, on, sp = person(s)
    if on ~= 0 and sp == 0xA0 and push_at(x, y) == "pressed" then talk_out(nil, 40) frames(60) n = n + 1 forget_ground() end
  end
  return n
end
-- Floors with grapple posts (Agua, sprite A0): Karn swings over the gap from a post. Tries each post from each ledge until a door
-- for which ok(d) is true can be walked to. Locked doors are A0 as well; they get opened on the way.
HOOK_LAND = HOOK_LAND or {}
function hooks(ok, cap)
  local m = map()
  HOOK_LAND[m] = HOOK_LAND[m] or {}
  local land, at, last = HOOK_LAND[m], {}, nil
  lead(5)
  for _ = 1, cap or 40 do
    if in_battle() then fight() talk_out(nil, 20) end
    if map() ~= m then return true, map() end
    forget_ground()
    local _, from = flood(function() return false end)
    local id = math.huge
    for k in pairs(from) do if k < id then id = k end end
    if last then land[last] = id last = nil end
    for _, d in ipairs(doors()) do
      if not d.code and ok(d) then
        for i = 1, 4 do if from[key(d.x - DIRS[i][2], d.y - DIRS[i][3])] then return through(function(e) return e.x == d.x and e.y == d.y end, "door past the posts") end end
      end
    end
    local list = {}
    for _, s in ipairs(people()) do
      local x, y, on, sp = person(s)
      if on ~= 0 and sp == 0xA0 then for i = 1, 4 do if from[key(x - DIRS[i][2], y - DIRS[i][3])] then list[#list + 1] = { x, y, x .. "," .. y .. "|" .. id } break end end end
    end
    at[id] = list
    local todo
    local q, first, h = { id }, { [id] = 0 }, 1
    while h <= #q and not todo do
      local r = q[h] h = h + 1
      for _, p in ipairs(at[r] or {}) do
        if not land[p[3]] then todo = first[r] ~= 0 and first[r] or p break end
        local to = land[p[3]]
        if first[to] == nil then first[to] = first[r] ~= 0 and first[r] or p q[#q + 1] = to end
      end
    end
    if not todo then return nil, "every post tried" end
    push_at(todo[1], todo[2]) talk_out(nil, 40)
    local sx, sy, same = -1, -1, 0
    for _ = 1, 600 do
      emu.frameadvance()
      local x, y = rd16(0x1006), rd16(0x1009)
      if x == sx and y == sy and free() then same = same + 1 else same = 0 end
      sx, sy = x, y
      if same > 60 or map() ~= m or in_battle() then break end
    end
    last = todo[3]
    local x, y = pos() note("post " .. todo[1] .. "," .. todo[2] .. " to " .. x .. "," .. y)
  end
  return nil, "cap"
end
-- Where the gates (A0) of this floor are now, and a walk onto a floor switch.
function gates() local s = "" for _, i in ipairs(people()) do local x, y, _, sp = person(i) if sp == 0xA0 and rd16(PEOPLE + 64 * i + 1) ~= 0xF179 then s = s .. x .. "," .. y .. " " end end return s end
function pad(x, y)
  local a = gates()
  local ok, why = near(x, y, 0)
  frames(150) settle() forget_ground()
  local px, py = pos()
  return ok, why or "", px .. "," .. py, a .. "-> " .. gates()
end
-- What can be walked to from here, drawn: + reached, @ he, else the ground's number (. = 0).
function reach(x0, y0, x1, y1)                         -- people and gates in the way count
  forget_ground()
  local _, from = flood(function() return false end, occupied())
  local px, py = pos()
  for y = y0, y1 do
    emu.frameadvance()
    local s = ""
    for x = x0, x1 do local c = terrain(x, y) s = s .. (x == px and y == py and "@" or from[key(x, y)] and "+" or c == 0 and "." or string.format("%X", c)) end
    print(y, s)
  end
end
-- Floors where floor switches move gates (Pagoda): tries the switches (list of {x, y}) in every state of the gates until a door with
-- ok(d) can be walked to. Gates are two tiles wide.
WIDE = {}
KEEP_OFF = {}                                          -- tiles not to walk over: { [key] = true }
PAD_TO = PAD_TO or {}
do local one = occupied
  function occupied()
    local t = one()
    if WIDE[map()] then for _, s in ipairs(people()) do local x, y, _, sp = person(s) if sp == 0xA0 then
      local shut = rd16(PEOPLE + 64 * s + 1) ~= 0xF179 and s or nil                        -- picture F179 = the gate is open
      t[key(x, y)] = shut t[key(x + 1, y)] = shut end end end
    for k in pairs(KEEP_OFF) do t[k] = 99 end
    if ONTO then t[ONTO] = nil end                       -- ONTO = the one plate he is to step on
    return t
  end
end
function pads(ok, list, cap)
  local m, last, at = map(), nil, {}
  WIDE[m] = true PAD_TO[m] = PAD_TO[m] or {}
  local to = PAD_TO[m]
  local function isok(x, y) for _, p in ipairs(list) do if math.abs(p[1] - x) + math.abs(p[2] - y) == 0 then return true end end end
  for _ = 1, cap or 40 do
    if in_battle() then fight() talk_out(nil, 20) end
    if map() ~= m then return true, map() end
    forget_ground()
    KEEP_OFF = {} local occ = occupied() for _, p in ipairs(list) do occ[key(p[1], p[2])] = 99 end      -- not over a switch by accident
    local here = {} local x0, y0 = pos()
    local _, from = flood(function(x, y) for i, p in ipairs(list) do if x == p[1] and y == p[2] then here[i] = true end end return false end, one_free and occ or nil)
    here = {}
    local id = math.huge
    local _, f2 = flood(function() return false end, occ)
    for k in pairs(f2) do if k < id then id = k end end
    local st = gates() .. id
    if last then to[last] = st last = nil end
    for i, p in ipairs(list) do for d = 1, 4 do if f2[key(p[1] - DIRS[d][2], p[2] - DIRS[d][3])] then here[#here + 1] = i break end end end
    at[st] = here
    for _, d in ipairs(doors()) do
      if not d.code and ok(d) then for i = 1, 4 do if f2[key(d.x - DIRS[i][2], d.y - DIRS[i][3])] then return through(function(e) return e.x == d.x and e.y == d.y end, "door past the gates") end end end
    end
    local go_i
    local q, first, h = { st }, { [st] = 0 }, 1
    while h <= #q and not go_i do
      local r = q[h] h = h + 1
      for _, i in ipairs(at[r] or {}) do
        local n = to[r .. "|" .. i]
        if not n then go_i = first[r] ~= 0 and first[r] or i break end
        if first[n] == nil then first[n] = first[r] ~= 0 and first[r] or i q[#q + 1] = n end
      end
    end
    if not go_i then return nil, "every switch tried" end
    -- to the tile before the switch without touching another, then on it
    local p = list[go_i]
    KEEP_OFF = {} for i, o in ipairs(list) do if i ~= go_i then KEEP_OFF[key(o[1], o[2])] = true end end
    local r = walk(function(x, y) return key(x, y) == key(p[1], p[2]) end, "a switch")
    KEEP_OFF = {}
    frames(120) if in_battle() then fight() end settle()
    last = st .. "|" .. go_i
    note("switch " .. p[1] .. "," .. p[2] .. " " .. gates())
  end
  return nil, "cap"
end
-- Floors of islands joined by carrying plates (Obelisk; objects A0 one steps on): searches them until a door with ok(d) can be walked to,
-- or done() holds. HOPS[map][island|plate] = island it leads to.
HOPS = HOPS or {}
function hops(ok, cap, done, sprite)
  local m = map() HOPS[m] = HOPS[m] or {}
  local to, at, last = HOPS[m], HOPS[m].at or {}, nil to.at = at
  for _ = 1, cap or 40 do
    settle() scene()
    if in_battle() then fight() talk_out(nil, 20) end
    if map() ~= m then return true, map() end
    if done and done() then return true, "done" end
    forget_ground() KEEP_OFF = {}
    local occ, plates = occupied(), {}
    for _, s in ipairs(people()) do local x, y, _, sp = person(s) if sp == (sprite or 0xA0) then plates[#plates + 1] = { x, y } occ[key(x, y)] = 99 end end
    local _, f = flood(function() return false end, occ)
    local px, py = pos() f[key(px, py)] = f[key(px, py)] or true
    local ds = doors()
    for _, d in ipairs(ds) do if not d.code and ok(d) then
      for i = 1, 4 do if f[key(d.x - DIRS[i][2], d.y - DIRS[i][3])] then for _, p in ipairs(plates) do KEEP_OFF[key(p[1], p[2])] = true end
        local a, b = through(function(e) return e.x == d.x and e.y == d.y end, "door") KEEP_OFF = {} if a then return a, b end end end end end
    local id = math.huge for k in pairs(f) do if k < id then id = k end end
    if last then to[last] = id last = nil end
    local here = {}
    for _, p in ipairs(plates) do for i = 1, 4 do if f[key(p[1] - DIRS[i][2], p[2] - DIRS[i][3])] then here[#here + 1] = p break end end end
    at[id] = here
    -- the nearest plate never taken
    local goal, first, q, h = nil, { [id] = 0 }, { id }, 1
    while h <= #q and not goal do local r = q[h] h = h + 1
      for _, p in ipairs(at[r] or {}) do local n = to[r .. "|" .. p[1] .. "," .. p[2]] local g = first[r] ~= 0 and first[r] or p
        if not n then goal = g break elseif first[n] == nil then first[n] = g q[#q + 1] = n end end end
    if not goal then return nil, "every plate taken" end
    for _, p in ipairs(plates) do if p ~= goal and (p[1] ~= goal[1] or p[2] ~= goal[2]) then KEEP_OFF[key(p[1], p[2])] = true end end
    if px == goal[1] and py == goal[2] then near(px, py + 1, 1) for i = 1, 4 do local x, y = pos() if x ~= px or y ~= py then break end moves(DIRS[i][1]:sub(1, 1), 10) end end
    ONTO = key(goal[1], goal[2])
    local r, why = walk(function(x, y) return x == goal[1] and y == goal[2] end, "plate " .. goal[1] .. "," .. goal[2])
    KEEP_OFF = {} ONTO = nil
    frames(120) settle()
    local x, y = pos() last = id .. "|" .. goal[1] .. "," .. goal[2]
    note("plate " .. goal[1] .. "," .. goal[2] .. " -> " .. x .. "," .. y .. " " .. tostring(r) .. " " .. tostring(why))
  end
  return nil, "cap"
end
-- Steps onto the plate at x,y and nothing else; true when it carried him off.
function plate(x, y) forget_ground() ONTO = key(x, y) local r = near(x, y, 0) ONTO = nil frames(120) settle() local a, b = pos() return a ~= x or b ~= y, a .. "," .. b, r end
-- near() that walks over no plate.
function clear_near(x, y, r) forget_ground() for _, s in ipairs(people()) do local a, b, _, sp = person(s) if sp == 0xA0 then KEEP_OFF[key(a, b)] = true end end local a, b = near(x, y, r) KEEP_OFF = {} return a, b end
-- Opens every chest (ground code 4) that can be walked up to; stop(): enough.
function loot(stop)
  local n = 0
  for _ = 1, 30 do
    forget_ground()
    local _, f = flood(function() return false end, occupied())
    local best, c = nil, 0
    for k in pairs(f or {}) do c = c + 1 if c % 30 == 0 then emu.frameadvance() end for i = 1, 4 do local x, y = k % 512 + DIRS[i][2], k // 512 + DIRS[i][3]
      if not LOOTED[map() * 0x400000 + key(x, y)] and terrain(x, y) == 4 then best = { x, y } break end end if best then break end end
    if not best then return n end
    LOOTED[map() * 0x400000 + key(best[1], best[2])] = true
    if push_at(best[1], best[2]) then talk_out() n = n + 1 end
    if stop and stop() then return n end
  end
  return n
end
LOOTED = LOOTED or {}
-- Lets n steps' worth of time pass on the world map (day and night go by steps): to and fro on open ground, no battles.
function pass_time(n)
  if map() ~= 0 then return nil, "not outside" end
  local was = NO_BATTLES NO_BATTLES = true
  local x0, y0 = pos() local way = flood(function(x, y, t) return math.abs(x - x0) + math.abs(y - y0) >= 3 and t == 0 and terrain(x + 1, y) == 0 and terrain(x + 2, y) == 0 end)
  for _, d in ipairs(way or {}) do step(DIRS[d][1]) end
  for k = 1, n // 2 do step("Right") step("Left") if map() ~= 0 then break end end
  NO_BATTLES = was
  return true, pos()
end
CLOCK = 0xC93                                          -- goes up by one for about 30 steps outside; B9 dusk
function wait_clock(v) for _ = 1, 60 do if rd8(CLOCK) == v then return true end pass_time(20) if map() ~= 0 then return nil end end end
-- As hops(), for teleporters that lead from map to map (Stone Robot); done() is asked at every landing. TELE keeps what was learnt.
TELE = TELE or { at = {}, to = {} }
function teles(done, cap)
  local last
  for _ = 1, cap or 40 do
    settle() scene()
    if in_battle() then fight() talk_out(nil, 20) end
    forget_ground() KEEP_OFF = {}
    local occ, plates, m = occupied(), {}, map()
    for _, s in ipairs(people()) do local x, y, _, sp = person(s) if sp == 0xA0 then plates[#plates + 1] = { x, y } occ[key(x, y)] = 99 end end
    local _, f = flood(function() return false end, occ)
    local px, py = pos() f[key(px, py)] = f[key(px, py)] or true
    local id = math.huge for k in pairs(f) do if k < id then id = k end end id = m .. ":" .. id
    if last then TELE.to[last] = id last = nil end
    local here = {}
    for _, p in ipairs(plates) do for i = 1, 4 do if f[key(p[1] - DIRS[i][2], p[2] - DIRS[i][3])] then here[#here + 1] = p break end end end
    TELE.at[id] = here
    if done and done(f) then return true, "done" end
    local goal, first, q, h = nil, { [id] = 0 }, { id }, 1
    while h <= #q and not goal do local r = q[h] h = h + 1
      for _, p in ipairs(TELE.at[r] or {}) do local n = TELE.to[r .. "|" .. p[1] .. "," .. p[2]] local g = first[r] ~= 0 and first[r] or p
        if not n then goal = g break elseif first[n] == nil then first[n] = g q[#q + 1] = n end end end
    if not goal then return nil, "every teleporter taken" end
    for _, p in ipairs(plates) do if p[1] ~= goal[1] or p[2] ~= goal[2] then KEEP_OFF[key(p[1], p[2])] = true end end
    if px == goal[1] and py == goal[2] then for i = 1, 4 do local x, y = pos() if x ~= px or y ~= py then break end moves(DIRS[i][1]:sub(1, 1), 10) end end
    ONTO = key(goal[1], goal[2])
    walk(function(x, y) return x == goal[1] and y == goal[2] end, "teleporter")
    KEEP_OFF = {} ONTO = nil
    frames(120) settle()
    local x, y = pos() last = id .. "|" .. goal[1] .. "," .. goal[2]
    TRAIL = (TRAIL or "") .. string.format("%X %d,%d -> %X %d,%d; ", m, goal[1], goal[2], map(), x, y)
  end
  return nil, "cap"
end
-- Ring Cave (A9): one wades in 5, stands on 6 and 0, and gets from one to the other only by steps (13).
do local one = steps_over
  function steps_over(on, t) if map() == 0xA9 and (on == 5 and (t == 6 or t == 0 or t == 14) or t == 5 and (on == 6 or on == 0 or on == 14)) then return false end return one(on, t) end
end
-- With the leader's equipment list open and the cursor at bag place `at`: puts on the item w (as in the bag). True when it left the bag.
function wear_open(w, at)
  local to for i = 0, 63 do if rd16(0x5140 + 2 * i) & 0x30FF == w then to = i break end end
  if not to then return nil, "not in the bag" end
  for _ = at // 3 + 1, to // 3 do press("Down", 3, 15) end
  for _ = to // 3 + 1, at // 3 do press("Up", 3, 15) end
  for _ = at % 3 + 1, to % 3 do press("Right", 3, 15) end
  for _ = to % 3 + 1, at % 3 do press("Left", 3, 15) end
  press("A", 3, 60)
  return to
end
function wear(w)
  wait_until(free, 300)
  press("X", 3, 150) press("B", 3, 60) for _ = 1, 8 do press("Left", 3, 12) end press("Right", 3, 30) press("A", 3, 60) press("A", 3, 60)
  local r = wear_open(w, 0) if r and has(w) then press("A", 3, 60) end                       -- a second A for "which of the two places"
  for _ = 1, 8 do if rd8(A_MENU) == 0 and rd8(A_BOX) == 0 then break end press("B", 3, 50) end wait_until(free, 300)
  return r
end
-- The leader's hero casts the line at the well x,y (rod and bait on): true when something new was caught.
function cast_line(x, y)
  for _, d in ipairs{ { 0, 1, "Up" }, { -1, 0, "Right" }, { 1, 0, "Left" }, { 0, -1, "Down" } } do
    if near(x + d[1], y + d[2], 0) == "there" then
      local n = #bag()
      lead(0) press(d[3], 8, 20) press("A", 5, 60)
      for _ = 1, 20 do frames(60) talk_out() if free() then break end end
      if #bag() ~= n then return true, d[3] end
    end
  end
  return nil, "not from any side"
end
