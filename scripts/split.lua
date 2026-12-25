-- Splits the keyboard at a note: low notes leave by one output, high notes by the other.

node.name     = "Split"
node.category = "Routing"
node.about    = "Splits the keyboard at a note. Low notes leave by the first output, high notes by the second."
node.outputs  = { "low", "high" }

params.point  = Note("Split point").default("C3")
params.others = Choice("Other events").options("Both outputs", "Low only", "High only")

local low, high = 0, 1

-- Which output a note leaves by is routing, like its channel: settled at the note-on,
-- so moving the split point under a held chord cannot strand half of it.
function on.note(n)
  n.port = n.pitch < params.point and low or high
end

--------------------------------------------------------------------------------
-- Everything else has no pitch to place, so it is the user's call. "Both outputs"
-- sends a copy the other way and lets the event itself take the first.

local function side(e)
  if params.others == "High only" then
    e.port = high
    return false
  end

  e.port = low
  return params.others == "Both outputs"
end

function on.cc(c)
  if side(c) then emit.cc { number = c.number, value = c.value, chan = c.chan, port = high } end
end

function on.bend(b)
  if side(b) then emit.bend { value = b.value, chan = b.chan, port = high } end
end

function on.touch(t)
  if side(t) then emit.touch { value = t.value, pitch = t.pitch, chan = t.chan, port = high } end
end

function on.program(p)
  if side(p) then emit.program { number = p.number, chan = p.chan, port = high } end
end

on.other = pass
