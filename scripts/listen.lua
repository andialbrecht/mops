-- Listens to the player and says what it hears, on five outlets. MIDI passes through
-- untouched, so it can sit anywhere in the chain -- or on a cable of its own, since an
-- output nobody takes costs nothing.
--
-- What it says is in musical units rather than 0…1, because "four attacks a beat" is
-- something a person can read off a cable and "0.5" is not. A Range node between here
-- and a 0…1 inlet is where somebody decides what counts as busy.

node.name     = "Listen"
node.category = "Control"
node.about    = "Passes MIDI through and says how you are playing: notes held, pace, density, how hard, and whether you are playing at all."

node.outlets = { "held", "pace", "density", "level", "playing" }

params.window  = Knob("Window").range(0.25, 8).default(2).unit("beats")
                   .tip("how far back pace, density and level remember")
params.silence = Knob("Silence").range(1, 16).default(8).unit("beats")
                   .tip("how long a gap ends a phrase")
params.pedal   = Toggle("Count the pedal").default(true)
                   .tip("a note the sustain pedal holds is still held")

-- Notes closer together than this are one attack: a chord, not a very fast run.
local CHORD_MS = 30

-- What is down, and what only the pedal is holding. Filled in full up front: writing
-- to a key that is already there is what keeps this allocation-free while it runs.
local down, pedalled, pedal = {}, {}, {}

for i = 1, 16 * 128 do down[i], pedalled[i] = false, false end
for c = 1, 16 do pedal[c] = false end

local held = 0

-- Pace is a smoothed gap between attacks rather than a count of them: a count that
-- decays saws up and down between notes, and a gap is exactly steady when the playing
-- is. Density is pace times how many notes an attack usually has.
local gap          -- nil until a phrase has two attacks to measure between
local chordSize = 1
local inChord = 0
local attackAt, lastOn = -1e9, -1e9
local level = mf

-- What each outlet last said, so it speaks only when it has something new to say. The
-- -1 is nothing a real value can be, so the first report always goes out.
local sent = { held = -1, pace = -1, density = -1, level = -1, playing = -1 }

local function slot(chan, pitch)
  return (chan - 1) * 128 + pitch + 1
end

local function say(outlet, value, enough)
  if math.abs(value - sent[outlet]) >= enough then
    sent[outlet] = value
    emit.signal { outlet = outlet, value = value }
  end
end

local function playingAt(at)
  return held > 0 or at - lastOn < params.silence
end

-- Between attacks the gap so far is the least the next one can be, so a player who
-- stops is heard slowing down rather than holding their last speed until the phrase
-- is declared over.
local function paceAt(at)
  if gap == nil or not playingAt(at) then return 0 end

  return 1 / math.max(gap, at - attackAt)
end

local function report(at)
  local pace = paceAt(at)

  say("held", held, 1)
  say("pace", pace, 0.05)
  say("density", pace * chordSize, 0.05)
  say("playing", playingAt(at) and 1 or 0, 1)
end

-- The pedal lets go of everything it was holding on its channel, and so does a
-- controller that says every note is off.
local function releasePedalled(chan)
  for pitch = 0, 127 do
    local i = slot(chan, pitch)

    if pedalled[i] then
      pedalled[i] = false
      held = held - 1
    end
  end
end

local function releaseChannel(chan)
  releasePedalled(chan)

  for pitch = 0, 127 do
    local i = slot(chan, pitch)

    if down[i] then
      down[i] = false
      held = held - 1
    end
  end
end

function on.note(n)
  local i, at = slot(n.chan, n.pitch), now()

  if not (down[i] or pedalled[i]) then held = held + 1 end
  down[i], pedalled[i] = true, false

  if at - attackAt < ms(CHORD_MS) then
    inChord = inChord + 1
  else
    -- A new attack. The one before it is finished, so its size can be counted; the
    -- gap is weighted by how long it took, so the window means beats and not notes.
    local since = at - attackAt

    if at - lastOn >= params.silence then
      gap = nil                                   -- a new phrase: nothing to measure yet
    elseif gap == nil then
      gap, chordSize = since, inChord
    else
      local w = 1 - math.exp(-since / params.window)
      gap = gap + (math.min(since, params.silence) - gap) * w
      chordSize = chordSize + (inChord - chordSize) * w
    end

    attackAt, inChord = at, 1
  end

  level = level + (n.vel - level) * 0.25
  lastOn = at

  say("level", math.floor(level + 0.5), 1)
  report(at)
end

function on.release(r)
  local i = slot(r.chan, r.pitch)

  if not down[i] then return end

  down[i] = false

  if params.pedal and pedal[r.chan] then pedalled[i] = true else held = held - 1 end

  say("held", held, 1)
end

function on.cc(c)
  if c.number == sustain then
    pedal[c.chan] = c.value >= 64
    if not pedal[c.chan] then releasePedalled(c.chan) end
  elseif c.number == 120 or c.number == 123 then
    releaseChannel(c.chan)
  else
    return
  end

  say("held", held, 1)
end

function on.param(name)
  if name == "pedal" and not params.pedal then
    for c = 1, 16 do releasePedalled(c) end
  end
end

-- The clock. Nothing arrives while the player is silent, and without it every outlet
-- would go on saying whatever it said at the last note.
function on.block()
  report(now())
  rest(sixteenth)
end

-- A stop or a relocate moves the timeline under what was heard, so the phrase is over.
-- What is held stays: the hands are still on the keys.
function on.reset()
  gap, chordSize, inChord = nil, 1, 0
  attackAt, lastOn = -1e9, -1e9
end

on.other = pass
