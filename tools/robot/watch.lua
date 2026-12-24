-- Looks at the picture and the party's numbers while the robot plays. A finding is reported once per kind and place, with a save
-- state, a picture and the last things the robot did. OUT is the folder for that.
bugs = {}
REAL = REAL or { emu.frameadvance, savestate.save, savestate.load, savestate.saveslot, savestate.loadslot }
local real, n = REAL[1], 0
local same, last_sum, black, side = 0, "", 0, { 0, 0 }
local asked = -1
for i, f in ipairs{ "save", "load", "saveslot", "loadslot" } do   -- the bridge takes one of these a frame: a second one waits
  local call = REAL[i + 1]
  savestate[f] = function(...) if n == asked then real() n = n + 1 end asked = n return call(...) end
end
function shot(name) game.command("shot", (name:find("/") and name or OUT .. name) .. ".bmp") end
function bug(kind, detail, where)
  local k = kind .. (where or string.format("-%03X", map()))
  if bugs[k] then return end
  bugs[k] = true
  shot(k)
  savestate.save(OUT .. k .. ".sav")
  print("BUG " .. k .. ": " .. detail .. " | " .. diag())
  print("  before: " .. table.concat(history, " / ", math.max(1, #history - 6)))
end
function picture()                                     -- brightness, left share and colour, middle, right, sum
  local v = {} for w in string.gmatch(game.command("look", ""), "%S+") do v[#v + 1] = tonumber(w) or w end return v
end
local function look()
  local v = picture()
  if v[8] == last_sum and emu.framecount() - THINKING > 60 then same = same + 1 else same, last_sum = 0, v[8] end
  if v[1] <= 0 or v[4] >= 100 then black = black + 1 else black = 0 end
  if black == 60 then bug("black", "nothing on the screen for 30 seconds") end
  if same == 240 and black == 0 then bug("still", "the picture has not changed for two minutes") end
  for i, s in ipairs{ { v[2], v[3] }, { v[6], v[7] } } do
    if free() and v[1] == 15 and s[1] >= 99 and v[4] < 45 and not (s[2] == 0 and v[4] >= 12) then side[i] = side[i] + 1 else side[i] = 0 end
    if side[i] == 6 then bug(i == 1 and "blank-left" or "blank-right", string.format("side %d%% of colour %d, middle %d%%", s[1], s[2], v[4])) end
  end
end
local over = {}
local function sane()
  if not free() then return end
  for i, p in ipairs(members()) do
    if p.level > 99 or p.id > 12 then bug("party", string.format("member %d: id %d level %d", i, p.id, p.level)) end
    over[i] = p.hp > p.max and (over[i] or 0) + 1 or 0
    if over[i] == 3 then bug("hp", string.format("member %d: HP %d of %d", i, p.hp, p.max)) end
  end
end
-- robot.py --film: six pictures of the first two seconds of every battle, and with --film only, the order ends there.
local reel, shots = 0, 0
local function film()
  if not in_battle() then shots = 0 return end
  if shots == 0 then reel = reel + 1 end
  shots = shots + 1
  if shots % 24 == 1 and shots < 145 then shot(string.format("film_%02d_%d", reel, shots // 24 + 1)) end
  if FILM == "only" and shots == 150 then error("filmed") end
end
emu.frameadvance = function() real() if FILM then film() end n = n + 1 if n % 30 == 0 then look() end if n % 300 == 0 then sane() end end
