-- Adds harmony voices *inside* a scale: a diatonic third is two scale degrees
-- up, whatever size third the scale makes it there. The played note passes as
-- played; the harmony snaps.

node.name     = "Harmonize"
node.category = "Pitch"
node.about    = "Adds diatonic harmony voices, measured in scale degrees."

params.root   = Note("Root").default("C3")
params.mode   = Choice("Scale").options("major", "minor", "dorian",
                                        "mixolydian").default("major")
params.voice1 = Knob("Voice 1").range(-7, 7).step(1).default(2)
params.voice2 = Knob("Voice 2").range(-7, 7).step(1).default(0)

local tones

function on.param(name)
  if name == nil or name == "root" or name == "mode" then
    tones = scale(params.root, params.mode)
  end
end

-- The scale maps degree to pitch; nothing maps back (`s.degree` does not exist
-- yet). So: snap to the scale, guess the octave, and scan a window -- bounded,
-- allocation-free, and the price of the missing inverse.
local function degreeOf(pitch)
  local snapped = tones.snap(pitch)
  local guess = ((snapped - tones[0]) // 12) * tones.size

  for d = guess - tones.size, guess + tones.size * 2 do
    if tones[d] == snapped then return d end
  end

  return guess
end

function on.note(n)
  local d = degreeOf(n.pitch)

  if params.voice1 ~= 0 then
    emit.note { pitch = clamp(tones[d + params.voice1], 0, 127),
                dur = "gate", vel = n.vel * 0.85 }
  end

  if params.voice2 ~= 0 then
    emit.note { pitch = clamp(tones[d + params.voice2], 0, 127),
                dur = "gate", vel = n.vel * 0.85 }
  end
end

on.other = pass
