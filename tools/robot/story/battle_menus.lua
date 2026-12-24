-- The battle's windows: each entry of the command bar entered twice, a round of attacks, and the fight to its end.
savestate.load(FIELD) frames(3)
if battle(5) then
  local n = 0
  local function ready() return rd8(A_ASKS) == 8 end
  local function pic(tag) n = n + 1 shot(string.format("w%02d_%s", n, tag)) frames(2) end
  wait_until(ready, 1500) frames(20) pic("bar")
  for i = 0, 5 do for again = 1, 2 do
    for _ = 1, 10 do if ready() then break end press("B", 3, 14) end
    for _ = 1, 8 do if not ready() or rd8(A_CURSOR) == i then break end press("Right", 2, 8) end
    if ready() and rd8(A_CURSOR) == i then
      press("A", 3, 16) if not in_battle() then break end pic(i .. again)
      if i < 5 and not ready() then press("A", 3, 16) pic(i .. again) press("Down", 3, 10) pic(i .. again) end
    end
  end end
  for _ = 1, 10 do if ready() then break end press("B", 3, 14) end
  local t, k = emu.framecount(), 0
  while in_battle() and emu.framecount() - t < 6000 do
    if ready() then for _ = 1, 8 do if rd8(A_CURSOR) == 0 then break end press("Left", 2, 6) end end
    press("A", 2, 10)
    k = k + 1 if k % 12 == 0 and n < 40 then pic("fight") end
  end
  talk_out(3000)
  print(string.format("BATTLE WINDOWS: %d pictures %s", n, free() and "" or "NOT FREE " .. diag()))
end
