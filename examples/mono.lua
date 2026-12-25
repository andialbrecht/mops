-- One note at a time, the way a mono synth decides it: the last key pressed
-- wins, and letting it go returns to whatever is still held. The node owns the
-- pairing outright -- every incoming note is consumed, every sounding note is
-- an emit.note_on this script will pay the note_off for.

node.name     = "Mono"
node.category = "Utility"
node.about    = "One note at a time: last pressed wins, released falls back to what is still held."

--------------------------------------------------------------------------------
-- The keys that are down, oldest first. Parallel arrays, filled up front.

local CAP = 32
local hp, hv, hc = {}, {}, {}

for i = 1, CAP do hp[i], hv[i], hc[i] = 0, 0, 1 end

local heldN = 0

-- What is sounding right now: an index into the arrays, or 0 for silence.
local sounding = 0

local function silence()
  if sounding > 0 then
    emit.note_off { pitch = hp[sounding], chan = hc[sounding] }
    sounding = 0
  end
end

local function sound(i, vel)
  silence()
  sounding = i
  emit.note_on { pitch = hp[i], vel = vel, chan = hc[i] }
end

--------------------------------------------------------------------------------
function on.note(n)
  if heldN >= CAP then return false end     -- a 33rd finger is beyond saving

  heldN = heldN + 1
  hp[heldN], hv[heldN], hc[heldN] = n.pitch, n.vel, n.chan

  sound(heldN, n.vel)
  return false
end

function on.release(r)
  for i = 1, heldN do
    if hp[i] == r.pitch and hc[i] == r.chan then
      local wasSounding = i == sounding

      -- The off first, while the ledger still knows the note. Releasing the
      -- sounding key with others held is the case a first draft got wrong --
      -- it zeroed `sounding` before silencing, and the off was never sent; the
      -- engine test that caught it (tests/ExampleTests.cpp) now guards it.
      if wasSounding then silence() end

      for j = i, heldN - 1 do
        hp[j], hv[j], hc[j] = hp[j + 1], hv[j + 1], hc[j + 1]
      end

      heldN = heldN - 1

      if sounding > i then sounding = sounding - 1 end

      if wasSounding and heldN > 0 then
        -- Fall back to the newest key still down, a little softer: it is a
        -- return, not a new attack.
        sound(heldN, hv[heldN] * 0.8)
      end

      return
    end
  end
end

on.other = pass

-- A reset released whatever this script had sounding; the ledger follows.
function on.reset()
  heldN, sounding = 0, 0
end
