-- Decides how long notes last. Fixed gives every note the same length whatever
-- the player does; Stretch multiplies the played length. Stretch starts at 1
-- because shortening a live note is not an API gap but geometry: its end would
-- have to land before the moment the player defines it.

node.name     = "Gate"
node.category = "Time"
node.about    = "Sets note lengths: fixed, or the played length stretched longer."

params.mode    = Choice("Mode").options("Fixed", "Stretch").default("Fixed")
params.length  = Choice("Length").options("1/32", "1/16", "1/8", "1/4",
                                          "1/2", "1/1").default("1/16")
params.stretch = Knob("Stretch").range(1, 4).default(1.5)

local divisions = {
  ["1/32"] = thirty_second,
  ["1/16"] = sixteenth,
  ["1/8"]  = eighth,
  ["1/4"]  = quarter,
  ["1/2"]  = half,
  ["1/1"]  = whole,
}

-- Which mode each sounding note was taken under: the knob may move while a key
-- is down, and its release must be answered the way its press was.
local fixed = {}

for i = 1, 16 * 128 do fixed[i] = false end

local function slot(c, p) return (c - 1) * 128 + p + 1 end

function on.note(n)
  if params.mode == "Fixed" then
    -- The note is replaced, not altered: consuming it takes its note-off with
    -- it, and the emitted note's end belongs to the engine. Nothing to unwind.
    fixed[slot(n.chan, n.pitch)] = true
    emit.note { pitch = n.pitch, vel = n.vel, chan = n.chan, dur = divisions[params.length] }
    return false
  end

  fixed[slot(n.chan, n.pitch)] = false
end

function on.release(r)
  if fixed[slot(r.chan, r.pitch)] then return end

  -- Stretch: the end moves later by a share of how long the key was down, so
  -- the note lasts held * stretch. Capped at the engine's reach.
  r.at = r.at + math.min(r.held * (params.stretch - 1), lookahead)
end

on.other = pass
