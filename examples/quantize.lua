-- Snaps every note to a scale. The root can follow a signal, so the scale this
-- node corrects into can be decided elsewhere in the patch -- cable Drift's `root`
-- outlet into the `root` inlet and wrong notes follow the piece.

node.name     = "Quantize"
node.category = "Pitch"
node.about    = "Snaps notes to a scale. The root can follow a signal."
node.inlets   = { "root" }

params.root      = Note("Root").default("C3")
params.mode      = Choice("Scale").options("major", "minor", "dorian", "mixolydian",
                                           "major_pentatonic", "minor_pentatonic",
                                           "whole_tone").default("minor")
params.direction = Choice("Direction").options("Nearest", "Up", "Down")

local tones

function on.param(name)
  if name == nil or name == "root" or name == "mode" then
    tones = scale(params.root, params.mode)
  end
end

-- A root arriving on the inlet takes over from the knob until the knob moves
-- again -- the same arrangement Drift has between its knob and the keyboard.
function on.signal(s)
  if s.inlet == "root" then tones = scale(s.value, params.mode) end
end

-- s.snap goes to the nearest scale tone and only the nearest, so the directional
-- walk is spelled out here: no scale tone is further than an octave away.
local function snap(pitch)
  if params.direction == "Nearest" then return tones.snap(pitch) end

  local direction = params.direction == "Up" and 1 or -1

  for i = 0, 12 do
    local candidate = pitch + i * direction
    if tones.contains(candidate) then return candidate end
  end

  return pitch
end

-- Two held notes may snap onto the same pitch -- a semitone apart, corrected into
-- unison. They stay two notes with two endings, because releases are keyed by the
-- pitch that came in, not the one that went out; what a doubled unison sounds
-- like is the instrument's business.
function on.note(n)
  n.pitch = clamp(snap(n.pitch), 0, 127)
end

on.cc      = pass
on.bend    = pass
on.touch   = pass
on.program = pass
on.other   = pass
