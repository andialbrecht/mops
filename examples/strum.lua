-- Spreads a chord out in time, lowest note first or highest first, like a strum.
--
-- The one thing this script cannot ask the API for is the chord itself: events
-- come one at a time, and an event once rested past is committed -- there is no
-- holding a note back while you wait to see what arrives next to sort it against.
-- So the chord is gathered by hand: the note-ons are swallowed, a gesture waits
-- out the Window, and what was gathered goes out sorted -- as note-ons the script
-- now owes the endings for, which is what on.release pays.

node.name     = "Strum"
node.category = "Time"
node.about    = "Spreads a chord's notes in time, lowest or highest first."

params.spread    = Knob("Spread").range(1, 60).default(15).unit("ms")
params.window    = Knob("Window").range(1, 50).default(20).unit("ms")
                     .tip("How long to wait for the whole chord. A hand-played chord needs 20 ms or so; it is also latency.")
params.direction = Choice("Direction").options("Low first", "High first")

--------------------------------------------------------------------------------
-- The chord being gathered, and what each note is doing right now: 0 is idle,
-- 1 is gathered but not yet strummed, 2 is sounding. `push` is the delay a
-- sounding note went out with, so its ending follows at the same distance and
-- the note keeps the length it was played with -- Humanize's arrangement.

local CAP = 16
local gp, gv, gc = {}, {}, {}

for i = 1, CAP do gp[i], gv[i], gc[i] = 0, 0, 1 end

local gathered = 0

local state, push = {}, {}

for i = 1, 16 * 128 do state[i], push[i] = 0, 0 end

local function slot(c, p) return (c - 1) * 128 + p + 1 end

--------------------------------------------------------------------------------
local function flush()
  -- By the end of the window every note of the chord is in -- the DAW's exact
  -- stack immediately, a hand's spray over a couple of hundredths. The window is
  -- also how late the strum starts: a strummer that waits for nothing has
  -- nothing to sort.
  rest(ms(params.window))

  for i = 2, gathered do
    local p, v, c = gp[i], gv[i], gc[i]
    local j = i - 1

    while j > 0 and gp[j] > p do
      gp[j + 1], gv[j + 1], gc[j + 1] = gp[j], gv[j], gc[j]
      j = j - 1
    end

    gp[j + 1], gv[j + 1], gc[j + 1] = p, v, c
  end

  local gap = ms(params.spread)

  for i = 1, gathered do
    local k = params.direction == "Low first" and i or gathered - i + 1
    local at = (i - 1) * gap
    local s = slot(gc[k], gp[k])

    if state[s] == 1 then
      state[s] = 2
      push[s] = at
      emit.note_on { pitch = gp[k], vel = gv[k], chan = gc[k], at = at }
    end
  end

  gathered = 0
end

--------------------------------------------------------------------------------
function on.note(n)
  if gathered >= CAP then return end     -- a seventeenth string passes through untouched

  gathered = gathered + 1
  gp[gathered], gv[gathered], gc[gathered] = n.pitch, n.vel, n.chan
  state[slot(n.chan, n.pitch)] = 1

  -- One gesture per chord, started by whichever note is first. Notes landing
  -- inside the window join it; the next chord starts the next gesture.
  if gathered == 1 then line(flush) end

  return false
end

function on.release(r)
  local s = slot(r.chan, r.pitch)

  if state[s] == 1 then
    -- Let go before the strum reached it: back out of the chord, and nothing
    -- ever sounds. Order does not matter here -- flush sorts what is left.
    for i = 1, gathered do
      if gp[i] == r.pitch and gc[i] == r.chan then
        gp[i], gv[i], gc[i] = gp[gathered], gv[gathered], gc[gathered]
        gathered = gathered - 1
        break
      end
    end

    state[s] = 0
  elseif state[s] == 2 then
    state[s] = 0
    emit.note_off { pitch = r.pitch, chan = r.chan, at = push[s] }
  end
end

--------------------------------------------------------------------------------
on.cc      = pass
on.bend    = pass
on.touch   = pass
on.program = pass
on.other   = pass

-- A reset released whatever note-ons were left hanging; the bookkeeping follows.
function on.reset()
  gathered = 0
  for i = 1, 16 * 128 do state[i] = 0 end
end
