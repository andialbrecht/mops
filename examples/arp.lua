-- An arpeggiator: plays the notes you hold, one at a time, on the grid.
--
-- The grid runs only while the transport does, so this arp is silent with the
-- transport stopped.

node.name     = "Arp"
node.category = "Generative"
node.about    = "Plays the notes you hold, one at a time: up, down, or as played."

params.rate    = Choice("Rate").options("1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32").default("1/16")
params.pattern = Choice("Pattern").options("Up", "Down", "Up down", "As played", "Random").default("Up")
params.octaves = Knob("Octaves").range(1, 4).step(1).default(1)
params.gate    = Knob("Gate").range(0.05, 1).default(0.6)
params.latch   = Toggle("Latch")

local divisions = {
  ["1/4"]   = quarter,
  ["1/8"]   = eighth,
  ["1/8T"]  = eighth / 3 * 2,
  ["1/16"]  = sixteenth,
  ["1/16T"] = sixteenth / 3 * 2,
  ["1/32"]  = thirty_second,
}

--------------------------------------------------------------------------------
-- What is held, in the order it was played. Parallel arrays, filled in full up
-- front, so nothing allocates while the node runs. `down` counts the keys
-- physically down, which is not the same thing once Latch is on.

local CAP = 32
local hp, hv, hc = {}, {}, {}

for i = 1, CAP do hp[i], hv[i], hc[i] = 0, 0, 1 end

local heldN = 0
local down  = 0
local pos   = 0     -- where the pattern stands
local order = {}    -- the held notes by pitch, rebuilt each step

for i = 1, CAP do order[i] = i end

-- Asked before every wait, so the Rate knob is read where it is used rather than
-- copied into a global something else has to keep up to date.
local function rate() return divisions[params.rate] end

function on.param(name)
  -- Latch off empties the arp rather than guessing which notes are still real:
  -- the next key pressed starts a fresh chord.
  if name == "latch" and not params.latch then heldN = 0 end
end

--------------------------------------------------------------------------------
-- The keyboard feeds the arp and is not passed through: the arp is what plays.

function on.note(n)
  if params.latch and down == 0 then heldN = 0 end

  down = down + 1

  if heldN < CAP then
    heldN = heldN + 1
    hp[heldN], hv[heldN], hc[heldN] = n.pitch, n.vel, n.chan
  end

  if down == 1 then pos = 0 end     -- a fresh chord restarts the pattern

  return false
end

function on.release(r)
  down = math.max(down - 1, 0)

  if params.latch then return end

  for i = 1, heldN do
    if hp[i] == r.pitch and hc[i] == r.chan then
      for j = i, heldN - 1 do
        hp[j], hv[j], hc[j] = hp[j + 1], hv[j + 1], hc[j + 1]
      end
      heldN = heldN - 1
      return
    end
  end
end

--------------------------------------------------------------------------------
every(rate, function(s)
  if heldN == 0 then return end

  local n = heldN

  -- The held notes by pitch. Insertion sort: n is a handful at most, and the
  -- arrays it reads may have changed under it since the last step.
  for i = 1, n do order[i] = i end

  if params.pattern ~= "As played" then
    for i = 2, n do
      local k = order[i]
      local j = i - 1

      while j > 0 and hp[order[j]] > hp[k] do
        order[j + 1] = order[j]
        j = j - 1
      end

      order[j + 1] = k
    end
  end

  local octs = math.floor(params.octaves)
  local span = n * octs
  local idx

  if params.pattern == "Random" then
    idx = random(0, span - 1)
  elseif params.pattern == "Up down" and span > 1 then
    local period = 2 * span - 2
    local k = pos % period
    idx = k < span and k or period - k
  else
    idx = pos % span
  end

  if params.pattern == "Down" then idx = span - 1 - idx end

  local which = order[idx % n + 1]
  local pitch = hp[which] + (idx // n) * 12

  if pitch <= 127 then
    emit.note { pitch = pitch, vel = hv[which], chan = hc[which], dur = s.grid * params.gate }
  end

  pos = pos + 1
end)

--------------------------------------------------------------------------------
-- Everything that is not a note belongs to the instrument behind the arp.
on.cc      = pass
on.bend    = pass
on.touch   = pass
on.program = pass
on.other   = pass
