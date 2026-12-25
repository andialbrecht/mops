-- A ghost pianist. While you play, it listens: which interval follows which,
-- what rhythm you favour, how hard you touch, where on the keyboard you live.
-- When you stop for long enough, it plays on -- in your intervals, your
-- rhythms, your register, a shade quieter. Play a note and it yields.
--
-- The ghost lives on a *gesture*, not a part, and that is the trick worth
-- stealing: parts start with the transport, but a gesture started by the first
-- note you play runs whether or not the DAW is rolling -- so the ghost haunts
-- a parked transport too. It reads transport.beat (which stands still while the
-- transport is stopped), so it measures your rhythm only while the timeline
-- moves, and counts its own rests for everything else.

node.name     = "Ghost"
node.category = "Generative"
node.about    = "Learns how you play and plays on when you stop. Play again and it yields."

params.wait  = Knob("Patience").range(1, 8).default(2).unit("beats")
params.veil  = Knob("Veil").range(0.3, 1).default(0.75)
                 .tip("How present the ghost is, next to your own touch.")
params.haunt = Toggle("Haunt").default(true)

--------------------------------------------------------------------------------
-- The memory: first-order transitions over intervals (clamped to an octave
-- either way) and over rhythm classes, plus a rolling touch and the register
-- actually played in. A few hundred integers -- nothing against the ceiling.

local iv = {}
for a = 1, 25 do
  iv[a] = {}
  for b = 1, 25 do iv[a][b] = 0 end
end

local gaps = { sixteenth, eighth, eighth * 1.5, quarter, quarter * 1.5, half }

local rhythm = {}
for a = 1, #gaps do
  rhythm[a] = {}
  for b = 1, #gaps do rhythm[a][b] = 0 end
end

local lastPitch, lastIv, lastClass
local lastOnset = -1
local learned = 0
local touch = 80
local lo, hi = 127, 0

local held = 0
local quiet = 0        -- beats of silence, counted by the seance in its own rests
local awake = false

local function classOf(g)
  local best, distance = 1, 1e9

  for i = 1, #gaps do
    local d = math.abs(g - gaps[i])
    if d < distance then best, distance = i, d end
  end

  return best
end

-- A weighted draw from a row of counts; nil when the row is empty.
local function pick(row)
  local total = 0
  for i = 1, #row do total = total + row[i] end

  if total == 0 then return nil end

  local roll = random(1, total)

  for i = 1, #row do
    roll = roll - row[i]
    if roll <= 0 then return i end
  end
end

--------------------------------------------------------------------------------
-- The seance: an immortal gesture, woken by the first note, polling forever.
-- It cannot be stopped from outside -- an anonymous gesture has no name for
-- stop() to take -- so it stops itself by finding `quiet` reset every time you
-- play. At most one already-scheduled note sounds after you interrupt it.

local function seance()
  while true do
    if params.haunt and held == 0 and quiet >= params.wait and learned >= 8 then
      local drawn = lastIv and pick(iv[lastIv + 13])
      local interval = drawn and drawn - 13 or 0
      local pitch = clamp((lastPitch or 60) + interval, lo, hi)

      local class = (lastClass and pick(rhythm[lastClass])) or 4
      local gap = gaps[class]

      emit.note { pitch = pitch, dur = gap * 0.85,
                  vel = clamp(touch * params.veil + random(-6, 6), 1, 127) }

      -- The ghost's note continues the chain, so when you come back in, your
      -- next interval is measured from where *it* left off: one conversation.
      lastIv = pitch - (lastPitch or pitch)
      lastIv = clamp(lastIv, -12, 12)
      lastPitch = pitch
      lastClass = class

      rest(gap)
      quiet = quiet + gap
    else
      rest(eighth)
      quiet = quiet + eighth
    end
  end
end

--------------------------------------------------------------------------------
function on.note(n)
  held = held + 1
  quiet = 0

  if lastPitch then
    local interval = clamp(n.pitch - lastPitch, -12, 12)

    if lastIv then
      iv[lastIv + 13][interval + 13] = iv[lastIv + 13][interval + 13] + 1
      learned = learned + 1
    end

    lastIv = interval

    -- Rhythm is learnable only while the timeline moves: with the transport
    -- stopped, transport.beat stands still and every gap reads as zero.
    local now = transport.beat + n.at
    local g = now - lastOnset

    if lastOnset >= 0 and g > 0.02 and g < 8 then
      local class = classOf(g)
      if lastClass then rhythm[lastClass][class] = rhythm[lastClass][class] + 1 end
      lastClass = class
    end

    lastOnset = now
  else
    lastOnset = transport.beat + n.at
  end

  lastPitch = n.pitch
  touch = touch * 0.85 + n.vel * 0.15
  lo = math.min(lo, n.pitch)
  hi = math.max(hi, n.pitch)

  if not awake then
    awake = true
    line(seance)
  end
end

function on.release(r)
  held = math.max(held - 1, 0)
end

on.other = pass

-- A reset kills every line, the seance included; the next note wakes a new
-- one. The memory survives -- a ghost that forgot you at every stop would be
-- a metronome -- though a graph rebuild takes everything, as rebuilds do.
function on.reset()
  awake = false
  held = 0
  quiet = 0
  lastOnset = -1
end
