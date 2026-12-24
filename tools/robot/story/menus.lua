-- The field menu from every state in LIST: each entry of the bar entered twice, with a picture of every window.
local function bar() return rd8(0x0F02) == 0x12 and rd8(0x0F03) == 0 and rd8(A_BOX) + rd8(A_MENU) > 0 end
for k, state in ipairs(LIST) do
  savestate.load(state) frames(10)
  if not free() then talk_out(3000, 20) end
  local n = 0
  press("Y", 3, 60)
  if not bar() then print("no bar in " .. state .. string.format(" %02X %02X %02X ", rd8(0x0F02), rd8(0x0F03), rd8(0x0F0C)) .. diag()) end
  for i = 0, 5 do for again = 1, 2 do
    for _ = 1, 8 do if bar() then break end press("B", 3, 20) if free() then press("Y", 3, 30) end end
    for _ = 1, 8 do if rd8(0x0F04) == i then break end press("Right", 3, 8) end
    if rd8(0x0F04) == i then
      for _, b in ipairs{ "A", "A", "Down", "A" } do
        press(b, 3, 20)
        if free() then break end
        n = n + 1 shot(string.format("q%02d_%02d_%d%d", k, n, i, again)) frames(2)
      end
    end
  end end
  for _ = 1, 10 do if free() then break end press("B", 3, 20) end
  print(string.format("MENUS %s: %d pictures %s", state:match("[^/]*$"), n, free() and "" or "NOT FREE " .. diag()))
end
