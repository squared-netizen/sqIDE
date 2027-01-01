-- test/device/device.lua: sqIDE left and come back to, on a real Android.
--
--   lua5.4 test/device/device.lua [--game DIR] [--opens N]
--
-- What it does is what a person does: it reads the words on the screen (the
-- debug build's Console, `screens read`), taps where they are, presses Home,
-- opens the app again, and looks: the same process, the same words, the same
-- picture, and no crash in Android's log. An emulator's only, whichever `adb`
-- reaches, with this checkout's debug build installed (build/debug/sqterm.apk;
-- its port and secret are build/dev/bridge.conf's): it starts by clearing the
-- app's data. CI runs it (.github/workflows/device.yml).
--
-- --game DIR: sqgame's player built for the play window, for the runs with a
-- game open: libsqgame-play.so, assets/, the two test cartridges and the
-- player's own bridge.conf. Without it those are not run, and it says so.
--
-- --opens N: the workspace opened N times, each right after a start.
--
-- $SQCONSOLE names the client (default sqconsole). Pictures and the words of
-- each step go into build/device/.

local package = "dev.squared.sqide"
local activity = package .. "/dev.squared.SquaredActivity"
local out = "build/device"
local sqconsole = os.getenv("SQCONSOLE") or "sqconsole"
local game
local opens = 1
for i = 1, #arg do
  if arg[i] == "--game" then game = arg[i + 1] end
  if arg[i] == "--opens" then opens = tonumber(arg[i + 1]) end
end

-- Programs -------------------------------------------------------------

local function quoted(text) return "'" .. text:gsub("'", "'\\''") .. "'" end

-- What `command` wrote, and whether it ended well.
local function run(command)
  local pipe = assert(io.popen(command .. " 2>&1", "r"))
  local text = pipe:read("a")
  return text, (pipe:close())
end

local function must(command)
  local text, ok = run(command)
  if not ok then error(command .. "\n" .. text, 0) end
  return text
end

local function shell(command) return run("adb shell " .. quoted(command)) end
local function in_app(command) return shell("run-as " .. package .. " sh -c " .. quoted(command)) end
local function sleep(seconds) os.execute("sleep " .. seconds) end

-- `test` until it answers something, for `seconds` at most.
local function wait(seconds, test)
  local until_ = os.time() + seconds
  while true do
    local got = test()
    if got then return got end
    if os.time() >= until_ then return nil end
    sleep(0.3)
  end
end

-- The screen -------------------------------------------------------------

local function bridge(conf, command)
  return run(("%s --conf %s --wait 1 --run %s"):format(sqconsole, conf, quoted(command)))
end

-- The words on screen, each with where it is: {{x, y, width, height, text}}.
local function read(conf)
  local text, ok = bridge(conf or "build/dev/bridge.conf", "screens read")
  if not ok then return nil, text end
  local words = {}
  for line in text:gmatch("[^\n]+") do
    local x, y, w, h, said = line:match("^(%-?%d+) (%-?%d+) (%d+) (%d+) (.*)$")
    if x then words[#words + 1] = {tonumber(x), tonumber(y), tonumber(w), tonumber(h), said} end
  end
  return words
end

-- A running game's date is left out: it goes on, and a game no one sees,
-- frozen by Android, does not say it to an sqIDE started since.
local function said(words)
  local each = {}
  for _, w in ipairs(words or {}) do each[#each + 1] = (w[5]:gsub("^(sqgame: running), .*", "%1")) end
  return table.concat(each, " | ")
end

-- The first text on screen that is `text`, or holds it (`part`).
local function find(words, text, part)
  for _, w in ipairs(words or {}) do
    if w[5] == text or part and w[5]:find(text, 1, true) then return w end
  end
end

local function shows(text, seconds, part, conf)
  return wait(seconds or 10, function() return find(read(conf), text, part) end)
end

-- Where sqIDE's window starts on the screen: under the camera's cutout, on a
-- phone that has one. The app counts its pixels from there; adb's, from the
-- screen's corner.
local function corner()
  local x, y = shell("dumpsys input | grep SquaredActivity | grep -F 'frame=[' | grep -v 'Letterbox\\|InputSink'")
                 :match("frame=%[(%-?%d+),(%-?%d+)%]")
  return math.tointeger(x) or 0, math.tointeger(y) or 0
end
-- A finger down and up at a word's middle, for as long as a finger is.
local function tap(word)
  local left, top = corner()
  local x, y = left + word[1] + word[3] // 2, top + word[2] + word[4] // 2
  print(("  tap %d,%d: %s"):format(x, y, word[5]))
  shell(("input swipe %d %d %d %d 80"):format(x, y, x, y))
end

-- A picture of the screen as Android composed it: its size, and every
-- eighth pixel of every eighth row, the bars' rows left out.
local function picture(name)
  must("adb exec-out screencap > " .. out .. "/screen.raw")
  run("adb exec-out screencap -p > " .. out .. "/" .. name .. ".png")
  local file = assert(io.open(out .. "/screen.raw", "rb"))
  local bytes = file:read("a")
  file:close()
  local width, height = ("<I4I4"):unpack(bytes)
  local header = #bytes - width * height * 4
  local pixels, colours, distinct = {}, {}, 0
  for y = height // 16, height - height // 16, 8 do
    for x = 0, width - 1, 8 do
      local pixel = ("<I4"):unpack(bytes, header + (y * width + x) * 4 + 1) & 0xF8F8F8
      pixels[#pixels + 1] = pixel
      if not colours[pixel] then
        colours[pixel] = true
        distinct = distinct + 1
      end
    end
  end
  return {width = width, height = height, pixels = pixels, colours = distinct}
end

-- The part of two pictures that differs, 0 to 1.
local function difference(a, b)
  if a.width ~= b.width or a.height ~= b.height then return 1 end
  local differ = 0
  for i, pixel in ipairs(a.pixels) do
    if b.pixels[i] ~= pixel then differ = differ + 1 end
  end
  return differ / #a.pixels
end

-- The app ------------------------------------------------------------------

local function pid() return (shell("pidof " .. package):match("%d+")) end
local function play_pid() return (shell("pidof " .. package .. ":play"):match("%d+")) end
local function front()
  return shell("dumpsys activity activities"):match("ResumedActivity[^\n]-(dev%.squared%.[%w%./]+)") or ""
end

-- The words, for the log.
local function tell(name)
  print("  " .. name .. ": " .. said(read()))
end

-- A small grey picture of the screen, for a log with no way to open a PNG:
-- a PGM in base64.
local function show(name)
  local seen = picture(name)
  local width = (seen.width + 7) // 8
  local grey = {}
  for i, pixel in ipairs(seen.pixels) do
    grey[i] = string.char(((pixel & 0xFF) + (pixel >> 8 & 0xFF) * 2 + (pixel >> 16 & 0xFF)) // 4)
  end
  local file = assert(io.open(out .. "/small.pgm", "wb"))
  file:write(("P5 %d %d 255\n"):format(width, #grey // width), table.concat(grey))
  file:close()
  print("PGM " .. name .. " " .. run("gzip -9c " .. out .. "/small.pgm | base64 -w0"))
end

-- Taps the text `text`, scrolling down to it when it is not on the screen.
local function go(text, seconds)
  for _ = 1, 6 do
    local word = shows(text, seconds or 4)
    if word then
      -- Laid out and still: a start moves the window once, as the bars go.
      -- A tap that changes nothing is tapped again, and said, as a person would.
      for try = 1, 3 do
        sleep(try)
        local shown = said(read())
        tap(find(read(), text) or word)
        if wait(3, function() return said(read()) ~= shown end) then break end
        print("  nothing changed")
      end
      sleep(0.5)
      print("  then: " .. said(read()))
      return true
    end
    shell("input swipe 540 1600 540 900 300")
    seconds = 2
  end
end

-- As the launcher starts it. Asked while Android still ends the process
-- before (each start here follows a kill), the start can go with that one, and
-- the launcher shows (CI, 2027-01-01, Android 36): asked again, as a person
-- taps again. Not after a crash, which is the test's to find.
local function open()
  for _ = 1, 3 do
    shell("am start -W -a android.intent.action.MAIN -c android.intent.category.LAUNCHER -n " .. activity)
    if wait(5, pid) or run("adb logcat -d -b crash"):find(package, 1, true) then return end
    print("  not started: Android was still ending the last one; asked again")
  end
end

local function home()
  shell("input keyevent KEYCODE_HOME")
  wait(5, function() return front() == "" end)
  sleep(1) -- the surface gone, what Android keeps written
end

-- The checks ---------------------------------------------------------------

local failures, step = 0, ""
local translator_held

local function check(ok, why)
  if ok then return true end
  local held = translator_held()
  if held then
    print(("::warning::%s: %s: process %s is held in the emulator's translator, not sqIDE's fault; start over")
      :format(step, why, held))
    os.exit(75)
  end
  -- "Process system isn't responding" or "Pixel Launcher isn't responding",
  -- over sqIDE and in the way of each tap (CI, 2027-01-01, Android 36): the
  -- emulator's own system or another app of it, by the process the window's
  -- title names. One of sqIDE's own is sqIDE's failure, as ever.
  for stuck in shell("dumpsys window windows"):gmatch("Application Not Responding: ([%w%._:]+)") do
    if stuck:sub(1, #"dev.squared.") ~= "dev.squared." then
      print(("::warning::%s: %s: the emulator's own %s is not responding, not sqIDE's fault; start over")
        :format(step, why, stuck))
      shell("input keyevent KEYCODE_BACK")
      if stuck ~= "system" then shell("am force-stop " .. stuck) end -- its dialog goes with it
      os.exit(75)
    end
  end
  failures = failures + 1
  print(("::error::%s: %s"):format(step, why))
  local words, no = read()
  print("  on screen: " .. (words and said(words) or no))
  if not words then
    -- The Console does not answer: who has its port, in what state.
    local hex = ("%04X"):format(math.tointeger(tonumber(run("cat build/dev/bridge.conf"):match("port=(%d+)"))))
    local rows = shell("cat /proc/net/tcp | grep ':" .. hex .. " '")
    print(rows)
    print(shell("ps -A -o PID,PPID,USER,STAT,WCHAN,ARGS | grep squared"))
    for child in shell("ps -A -o PID,PPID,ARGS | grep squared"):gmatch("(%d+)%s+" .. (pid() or "x") .. "%s") do
      print(shell("su 0 debuggerd -b " .. child .. " | head -40"))
    end
    for inode in rows:gmatch("%s+0%s+(%d%d%d+)%s") do
      print(in_app("ls -l /proc/[0-9]*/fd 2>/dev/null | grep -B999 '" .. inode .. "' | grep '^/proc\\|" .. inode .. "' | tail -2"))
    end
  end
  local crash = run("adb logcat -d -b crash")
  if crash:find("%S") then print(crash) end
  show((step:gsub("%W+", "-")) .. "-failed")
  return false
end

-- What sqIDE is doing, when a screen waits for something that does not come:
-- its processes (what a screen asked for runs in one) and where its threads are.
local function doing()
  print(shell("ps -A -o PID,PPID,STAT,ETIME,WCHAN:24,ARGS | grep -v 'grep\\|ps -A' | grep squared"))
  print(shell("su 0 debuggerd -b " .. (pid() or "") .. " | grep -v '^$' | head -150"))
end

-- The emulator is an x86 machine that translates sqIDE's arm64 code, and
-- its translator's lock is not made for fork(): a program sqIDE starts can
-- stop for good in the translator, before its first instruction, and what
-- waits for it waits too (2026-12-29, Android 14: "Home does not show"). No
-- phone has a translator. Known by its stack alone, a process of ours held
-- in the translator's own mutex: then this run says nothing about sqIDE,
-- and ends with 75, for CI to start it over (.github/workflows/device.yml).
-- Where it waits, by AOSP's own dump: the names are the library's.
local function held_by_dump(process)
  local stack = shell("su 0 debuggerd -b " .. process)
  if not stack:find("sysTid=") then return nil end -- the dump can time out
  -- Its own lock, asked for by its own code: ndk_translation:: to Android 15,
  -- berberis:: (the same library) since 16.
  if stack:find("MutexLock") and (stack:find("ndk_translation::") or
      stack:find("libndk_translation%.so %(berberis::")) then return true end
  print(("  process %s, a program not begun, by its dump:\n%s"):format(process, stack:sub(1, 6000)))
  return false
end

-- The same read from the process itself, when no dump comes: it waits in a
-- futex, and the innermost function of the translator on its stack is not
-- the one that makes a program's own futex call. So the wait is the
-- translator's: a program's child does nothing before its first instruction.
-- The names are the library's own (its .gnu_debugdata), as a dump has them.
local names -- the translator's functions: {address, name}, by address
local function name_of(library, at)
  if not names then
    names = {}
    local file = out .. "/translator.so"
    run(("adb pull %s %s && objcopy -O binary --only-section=.gnu_debugdata --set-section-flags .gnu_debugdata=alloc %s %s.xz && xz -dfk %s.xz")
      :format(library, file, file, file .. ".debug", file .. ".debug"))
    for _, from in ipairs({file .. ".debug", "-D " .. file}) do
      for address, name in run("nm -C --defined-only " .. from):gmatch("(%x+) [TtWw] ([^\n]+)") do
        names[#names + 1] = {tonumber(address, 16), name}
      end
    end
    -- Where its code is in memory from where it is in the file.
    for offset, address, flags in run("readelf -lW " .. file):gmatch("LOAD%s+0x(%x+) 0x(%x+) 0x%x+ 0x%x+ 0x%x+ ([RWE ]+)") do
      if flags:find("E") then names.moved = tonumber(address, 16) - tonumber(offset, 16) end
    end
    table.sort(names, function(a, b) return a[1] < b[1] end)
    print(("  the translator's functions: %d named"):format(#names))
  end
  local found
  for _, one in ipairs(names) do
    if one[1] > at + (names.moved or 0) then break end
    found = one[2]
  end
  return found
end

local function held_by_stack(process)
  local call = shell("su 0 cat /proc/" .. process .. "/syscall")
  local number, sp = call:match("^(%d+) .* 0x(%x+) 0x%x+%s*$")
  local futex = "202" -- x86_64's
  if number ~= futex then
    print(("  process %s, a program not begun, is in no futex: %s"):format(process, call))
    return false
  end
  local code, library = {}, nil
  for from, to, offset, path in shell("su 0 cat /proc/" .. process .. "/maps")
      :gmatch("(%x+)%-(%x+) r%-xp (%x+) %S+ %d+%s+([^\n]*libndk_translation%.so)") do
    code[#code + 1] = {tonumber(from, 16), tonumber(to, 16), tonumber(offset, 16)}
    library = path
  end
  if not library then
    print(("  process %s waits in a futex, and maps no translator"):format(process))
    return false
  end
  local words = shell(("su 0 dd if=/proc/%s/mem bs=8 skip=%d count=256 2>/dev/null | od -An -v -tx8")
    :format(process, tonumber(sp, 16) // 8))
  local seen = {}
  for word in words:gmatch("%x%x%x%x%x%x%x%x%x%x+") do
    local address = tonumber(word, 16)
    for _, c in ipairs(code) do
      if address >= c[1] and address < c[2] then
        local at = address - c[1] + c[3]
        seen[#seen + 1] = ("%x %s"):format(at, name_of(library, at) or "?")
      end
    end
  end
  print(("  process %s waits in a futex; in the translator:\n    %s")
    :format(process, table.concat(seen, "\n    ", 1, math.min(#seen, 12))))
  if #seen == 0 or seen[1]:find("?", 1, true) then return false end
  for i = 1, math.min(#seen, 3) do
    if seen[i]:lower():find("syscall") or seen[i]:lower():find("futex") then return false end
  end
  return true
end

function translator_held()
  -- The programs sqIDE started that have not begun: still under its name,
  -- its children, or no one's once it was ended.
  local ours, all = {}, {}
  for id, parent in shell("ps -A -o PID,PPID,ARGS"):gmatch("(%d+)%s+(%d+)%s+" .. package:gsub("%.", "%%.") .. "%s*\n") do
    ours[id], all[#all + 1] = true, {id, parent}
  end
  for _, one in ipairs(all) do
    local process, parent = one[1], one[2]
    if ours[parent] or parent == "1" then
      local held = held_by_dump(process)
      if held == nil then held = held_by_stack(process) end
      if held then return process end
    end
  end
end

local function crashed()
  local crash = run("adb logcat -d -b crash")
  return crash:find(package, 1, true) and crash
end

-- "sqIDE isn't responding", which Android also shows over it.
local function froze() return run("adb logcat -d -s ActivityManager:E"):match("ANR in " .. package:gsub("%.", "%%.") .. "[^\n]*") end

local before -- the words and the picture a scenario starts from

local function look()
  local words = read()
  return {pid = pid(), words = said(words), picture = picture("before")}
end

-- Back in sqIDE: what was there is there. `same`: the process too.
local function back(name, same)
  local now
  local again = wait(15, function()
    now = said(read())
    return now == before.words
  end)
  check(not crashed(), "sqIDE or its game crashed")
  check(not froze(), "sqIDE stopped responding: " .. tostring(froze()))
  check(front():find("SquaredActivity", 1, true), "sqIDE is not in front: " .. front())
  if not check(again, "the words are not what they were:\n  were: " .. before.words .. "\n  are:  " .. now) then return end
  if same then check(pid() == before.pid, "another process: " .. tostring(before.pid) .. ", now " .. tostring(pid())) end
  sleep(0.5)
  local seen = picture((name:gsub("%W+", "-")))
  local differ = difference(before.picture, seen)
  check(differ < 0.02, ("the picture is not what it was: %.1f%% of it differs"):format(differ * 100))
  print(("  ok: the same words, %.2f%% of the picture differs"):format(differ * 100))
end

local function scenario(name, leave, same)
  step = name
  print("== " .. name)
  before = look()
  leave()
  open()
  back(name, same)
end

-- Every way of leaving, from the screen now shown.
local function leave_and_return(where)
  scenario(where .. ", Home and back", home, true)
  scenario(where .. ", memory asked for while away", function()
    home()
    shell("am send-trim-memory " .. package .. " COMPLETE")
    sleep(1)
  end, true)
  -- Android makes the activity again when a setting its manifest does not
  -- take changes: the size of text, here.
  scenario(where .. ", the activity made again while away", function()
    home()
    shell("settings put system font_scale 1.15")
    open()
    sleep(2)
    home()
    shell("settings put system font_scale 1.0")
  end, true)
  scenario(where .. ", the process killed while away", function()
    -- Once Android has what to bring back: a slow emulator stops the
    -- activity a second after it is left, and one killed before that is a
    -- new launch, at Workspaces.
    local function saved() return select(2, run("adb logcat -d -s sqterm:I"):gsub("for Android to keep with the activity", "")) end
    local kept = saved()
    home()
    check(wait(15, function() return saved() > kept end), "sqIDE left kept no state")
    in_app("kill -9 " .. (pid() or ""))
    wait(5, function() return not pid() end)
  end, false)
end

-- --------------------------------------------------------------------------

os.execute("mkdir -p " .. out)
local port = must("cat build/dev/bridge.conf"):match("port=(%d+)")
must(("adb forward tcp:%s tcp:%s"):format(port, port))
-- It starts from nothing: the app's data is cleared. Only ever an emulator's.
if not (shell("getprop ro.boot.qemu") .. shell("getprop ro.kernel.qemu")):find("1") then
  error("this is not an emulator: the test clears sqIDE's data, so it never runs on a phone in use", 0)
end
-- No dialog over the app: a slow emulator's own system said "Process system
-- isn't responding" there, and every tap went to it (CI, Dec 30). sqIDE's own
-- is still a failure: froze() reads it in Android's log. The setting is read
-- when the configuration changes, as the size of text does here.
shell("settings put global hide_error_dialogs 1")
shell("settings put system font_scale 1.15")
shell("settings put system font_scale 1.0")
shell("settings put system accelerometer_rotation 0")
shell("settings put secure immersive_mode_confirmations confirmed") -- "Viewing full screen", over the app
shell("pm clear " .. package)
shell("pm grant " .. package .. " android.permission.POST_NOTIFICATIONS") -- Android 13's question
run("adb logcat -b all -c")

step = "the first start"
print("== " .. step)
open()
check(shows("Workspaces", 60), "Workspaces does not show")

-- A workspace to work in, with sqgame's plugin, put where the app keeps them.
local seed = out .. "/seed"
must(("rm -rf %s && mkdir -p %s/home %s/bin && cp -R test/device/workspace %s/home/device-test && cp test/device/sqgame.sh %s/bin/sqgame")
  :format(seed, seed, seed, seed, seed))
if game then
  must(("mkdir -p %s/home/device-test/game && cp -R %s/. %s/home/device-test/game/ && cp -R %s/plugins %s/home/device-test/")
    :format(seed, game, seed, game, seed))
end
shell("rm -rf /data/local/tmp/seed")
must(("adb push -q %s /data/local/tmp/seed"):format(seed))
shell("chmod -R a+rX /data/local/tmp/seed")
must("adb shell " .. quoted("run-as " .. package .. " sh -c " .. quoted(
  "cp -R /data/local/tmp/seed/home/. files/home/ && cp /data/local/tmp/seed/bin/sqgame files/usr/bin/ && chmod 755 files/usr/bin/sqgame")))

-- The packages were unpacked as it first started; started again, square lists
-- what is in the home folder.
step = "the second start"
print("== " .. step)
in_app("kill -9 " .. (pid() or ""))
wait(5, function() return not pid() end)
open()
-- Opened, that many times (--opens N), each right after a start.
local function open_workspace()
  if not check(go("device-test", 30), "Workspaces does not list the workspace") then return doing() end
  if not check(go("Open"), "the workspace's sheet has no Open") then return doing() end
  if not check(shows("Code", 60), "Home does not show") then return doing() end
  return true
end
if not open_workspace() then os.exit(1) end
for i = 2, opens do
  step = "a start and Open, time " .. i
  print("== " .. step)
  in_app("kill -9 " .. (pid() or ""))
  wait(5, function() return not pid() end)
  open()
  if not open_workspace() then os.exit(1) end
end
tell("Home")
leave_and_return("Home")

step = "Code"
check(go("Code"), "Home has no Code")
sleep(4)
tell("Code")
leave_and_return("Code")

if game then
  -- Home's Play window, as a person runs the game.
  step = "the play window"
  print("== " .. step)
  shell("input keyevent KEYCODE_BACK")
  check(shows("Code", 10), "Back does not go Home")
  check(go("Play window"), "Home has no Play window")
  local running = check(wait(30, function() return play_pid() and front():find("PlayActivity", 1, true) end),
    "the play window did not open: " .. front())
  if not running then
    doing()
    print(run("adb logcat -d | grep -i 'START u0\\|PlayActivity\\|sqide:play\\|sqgame\\|sqplay' | tail -n 40"))
    print(in_app([[ls -l files/play; head -c 2000 files/play/start.json; cat files/play/*.txt; echo '{"command":"run"}' | HOME=$PWD/files/home files/usr/bin/sqgame]]))
  end
  sleep(5)
  local seen = picture("game")
  print("  the game's picture: " .. seen.colours .. " colours")
  show("game")
  open()
  sleep(2)
  -- Its link is sqIDE's own (a second client would take it): what sqIDE says of it.
  -- With no date: the game answers as it draws, and it draws nothing behind sqIDE.
  check(shows("sqgame: running", 30, true), "sqIDE does not say that the game runs")
  tell("sqIDE, the game open")
  leave_and_return("the game open")
  check(play_pid(), "the game ended while sqIDE was left and returned to")
  in_app("kill -9 " .. (play_pid() or ""))
  sleep(1)
  -- Home says how a game ended once, and not again on the next Home: said
  -- here, and the ways of leaving start from a Home without it.
  check(shows("sqgame: stopped", 10, true), "Home does not say that the game stopped")
  shell("settings put system font_scale 1.15")
  sleep(3)
  shell("settings put system font_scale 1.0")
  sleep(3)
  leave_and_return("the game crashed")
else
  print("no --game: the runs with a game open were left out")
end

-- What a plugin costs a start (squared's docs/plans/extensions.md, Sprint 1:
-- a start with sqgame's plugin installed equals one without it). Said, not
-- judged: an emulator's times are not a phone's, but its two are alike.
local function starts()
  local times, memory = {}, {}
  for i = 1, 7 do
    shell("am force-stop " .. package)
    sleep(1)
    local said_ = shell("am start -W -n " .. activity)
    times[i] = tonumber(said_:match("TotalTime: (%d+)")) or 0
    sleep(3)
    memory[i] = tonumber(shell("dumpsys meminfo " .. package):match("TOTAL PSS:%s*(%d+)")
      or shell("dumpsys meminfo " .. package):match("TOTAL%s+(%d+)")) or 0
  end
  table.sort(times)
  table.sort(memory)
  return times[4], memory[4]
end

if game then
  step = "a plugin's cost"
  local kept = "files/preferences/tree/plugins"
  local without, without_memory = starts()
  in_app("mkdir -p " .. kept .. "/plugin.sqgame && cp /data/local/tmp/seed/home/device-test/plugins/plugin.sqgame/SQ-INF/manifest.json "
    .. kept .. "/plugin.sqgame/")
  local with, with_memory = starts()
  print(("== a start: %d ms, %d KB; with sqgame's plugin installed: %d ms, %d KB (the middle of 7 each)")
    :format(without, without_memory, with, with_memory))
  print("  " .. (in_app("find files -name plugin.sqgame"):gsub("\n", " ")))
end

print(failures == 0 and "device: ok" or ("device: %d failed"):format(failures))
os.exit(failures == 0 and 0 or 1)
