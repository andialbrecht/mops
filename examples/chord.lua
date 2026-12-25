-- Every note becomes a chord. The played note is the root; the chord's other
-- tones follow it with dur = "gate", so they end when the key comes up and a
-- moved knob can never strand them.

node.name     = "Chord"
node.category = "Pitch"
node.about    = "Plays a chord on every note: the played note is the root."

params.type      = Choice("Chord").options("maj", "min", "dim", "aug", "maj7",
                                           "min7", "dom7", "sus2", "sus4").default("min")
params.inversion = Knob("Inversion").range(0, 3).step(1).default(0)
params.spread    = Knob("Spread").range(0, 30).default(0).unit("ms")

-- Inversion k sends the lowest k chord tones up an octave, so the bass note is
-- no longer the root -- which is why the handled note itself is re-pitched to
-- the voicing's lowest voice rather than left alone.
function on.note(n)
  local iv = chord[params.type]
  local count = #iv
  local inv = math.floor(params.inversion) % count
  local root = n.pitch

  for i = 1, count do
    local j = i + inv
    local interval = j > count and iv[j - count] + 12 or iv[j]
    local pitch = clamp(root + interval, 0, 127)

    if i == 1 then
      n.pitch = pitch
    else
      -- Spread staggers the upper voices, strum-wise; gate still ties every
      -- one of them to the key that is down.
      emit.note { pitch = pitch, dur = "gate", vel = n.vel,
                  at = ms(params.spread) * (i - 1) }
    end
  end
end

-- Anything not claimed above -- CCs, bends, the lot -- passes untouched.
on.other = pass
