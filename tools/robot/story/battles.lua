-- Every enemy group once, with a picture at the first command. FROM and TO are formation numbers.
-- Enemies start at 1 HP; a fight that cannot end that way (some bosses change shape by their HP) is fought at full HP.
local home = STATE
GOD, WEAKEN = false, false   -- done here, without stopping at a stuck fight
local function one(f, weak)
  savestate.load(home) frames(3) fast()
  if not battle(f) then print(string.format("F %02X no battle %s", f, diag())) return true end
  wait_until(function() return rd8(A_ASKS) == 8 or not in_battle() end, 1500)
  frames(20) shot(string.format("f%02X", f)) frames(2)
  local t, ids = emu.framecount(), {}
  for _, e in ipairs(foes()) do ids[#ids + 1] = string.format("%02X", e.id) end
  while in_battle() and emu.framecount() - t < (weak and 3000 or 12000) do
    for _, e in ipairs(foes()) do if weak and e.hp > 1 then wr16(0x1580 + 0xA0 * e.i + 0x4E, 1) end end
    for _, p in ipairs(members()) do if p.hp > 0 and p.hp < p.max then wr16(p.a + 0x4E, p.max) end wr16(p.a + 0x5D, 999) end   -- $5D: attack
    if rd8(A_ASKS) == 8 then for _ = 1, 8 do if rd8(A_CURSOR) == 0 then break end press("Left", 2, 6) end end
    press("A", 2, 8)
  end
  local ok = not in_battle()
  if ok then talk_out(4000) end
  print(string.format("F %02X: %s %s %d frames %s", f, table.concat(ids, " "), weak and "weak" or "full", emu.framecount() - t,
    ok and (free() and "ok" or "NOT FREE " .. diag()) or "FAILED " .. diag()))
  if not ok then for _, e in ipairs(foes()) do print(string.format("  foe %02X hp %d of %d", e.id, e.hp, e.max)) end shot(string.format("x%02X%s", f, weak and "w" or "f")) savestate.save(string.format("%sx%02X%s.sav", OUT, f, weak and "w" or "f")) frames(3) end
  return ok
end
for f = FROM, TO do if not one(f, true) then one(f, false) end end
