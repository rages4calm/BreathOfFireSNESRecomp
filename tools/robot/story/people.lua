-- Everyone on map N: go to them, talk, and take a picture of every shop, inn and question, and of one page in SAMPLE.
-- For robot.py --each. STATE is where to start from; COUNT keeps the pages' number across maps.
SAMPLE, COUNT, SHOPS = SAMPLE or 25, COUNT or 0, SHOPS or 0
local list = entrances()[N]
if list and rd8 then
  local done, talked, menus = {}, 0, 0
  for e = 1, math.min(#list, 6) do
    savestate.load(STATE) frames(3)
    tp(N, list[e][1], list[e][2], list[e][3])
    local again = true
    while again do
      again = false
      local _, from = flood(function() return false end, nil)
      for _, s in ipairs(people()) do
        local x, y = person(s)
        local near_him = false
        for j = 1, 4 do for r = 1, 2 do near_him = near_him or from[(y + r * DIRS[j][3]) * 512 + x + r * DIRS[j][2]] ~= nil end end
        if near_him and not done[s] and free() and map() == N then
          done[s] = true
          note("person " .. s)
          for reach = 1, 2 do
            if not free() then break end
            walk(function(a, b, t) return (a == x and math.abs(b - y) == reach or b == y and math.abs(a - x) == reach) and can(t) end, "person " .. s)
            local a, b = pos()
            x, y = person(s)
            if free() and (a == x or b == y) and math.abs(a - x) + math.abs(b - y) <= reach then
              face(a == x and (b > y and 1 or 3) or (a < x and 2 or 4))
              press("A", 3, 10)
              for _ = 1, 40 do if not free() then break end emu.frameadvance() end
            end
          end
          if not free() then
            talked, COUNT = talked + 1, COUNT + 1
            frames(40)
            if COUNT % SAMPLE == 0 then shot(string.format("m%03X_%d", N, s)) frames(2) end
            for k = 1, 60 do                       -- its pages; whatever window it opens is entered, and entered again
              if free() or in_battle() or map() ~= N then break end
              if rd8(A_MENU) ~= 0 then
                -- a shop bar's entries, each entered twice; B at the bar leaves, so it is only pressed inside one
                local bar = function() return rd8(0x0F02) == 0x10 and rd8(0x0F03) == 2 end
                for i = 0, SHOPS < 4 and 3 or -1 do for _ = 1, 2 do
                  for _ = 1, 6 do if bar() or rd8(A_MENU) == 0 then break end press("B", 3, 20) end
                  for _ = 1, 8 do if not bar() or rd8(0x0F04) == i then break end press("Right", 3, 8) end
                  for _, b in ipairs{ "A", "Down", "A" } do
                    if rd8(A_MENU) == 0 then break end
                    press(b, 3, 20) menus = menus + 1 shot(string.format("s%03X_%d_%02d", N, s, menus)) frames(2)
                  end
                end end
                SHOPS = SHOPS + 1
                for _ = 1, 4 do if free() or rd8(A_MENU) == 0 then break end press("B", 3, 20) end
                if not free() and rd8(A_MENU) ~= 0 then press("A", 3, 20) end   -- an inn's yes or no does not take B
              else press("A", 2, 10) end
            end
            if free() or talk_out(1500, 30) then again = true break end
          end
        end
      end
      if again and (map() ~= N or in_battle()) then again = false end
    end
  end
  if talked > 0 then print(string.format("PEOPLE %03X: %d talked, %d menu pictures", N, talked, menus)) end
end
