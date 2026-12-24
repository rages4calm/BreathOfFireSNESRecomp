-- Every battle background (103) with a picture at the first command. FROM and TO are background numbers.
for b = FROM, TO do
  savestate.load(STATE) frames(3) fast()
  if battle(0, b) then
    wait_until(function() return rd8(A_ASKS) == 8 or not in_battle() end, 1500)
    frames(20) shot(string.format("b%02X", b)) frames(2)
  else print(string.format("B %02X no battle %s", b, diag())) end
end
