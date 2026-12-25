-- A sustain pedal for instruments that ignore theirs: while the pedal is down,
-- releases are deferred; when it comes up, they land. Per channel, like the
-- real thing. The pedal CC itself is swallowed -- this node is the pedal, and
-- forwarding it would have the instrument sustain twice.
--
-- The pairing is owned outright rather than fought over: notes are consumed and
-- re-emitted, so "hold this ending back" is a decision about the script's own
-- notes, not an attempt to drop an engine-owned note-off (which the engine
-- overrides so paired notes cannot stick).

node.name     = "Sustain"
node.category = "Performance"
node.about    = "A sustain pedal: releases wait while the pedal is down. Per channel."

params.pedal = Controller("Pedal").default(sustain)

--------------------------------------------------------------------------------
-- Per key: 0 silent, 1 sounding (key down), 2 ringing (key up, pedal holding).
-- Per channel: whether the pedal is down.

local state = {}
for i = 1, 16 * 128 do state[i] = 0 end

local down = {}
for c = 1, 16 do down[c] = false end

local function slot(c, p) return (c - 1) * 128 + p + 1 end

--------------------------------------------------------------------------------
function on.note(n)
  local i = slot(n.chan, n.pitch)

  -- The same key struck while ringing under the pedal: end the ring first, or
  -- the new attack would stack on it and one ending would owe two notes.
  if state[i] ~= 0 then
    emit.note_off { pitch = n.pitch, chan = n.chan }
  end

  state[i] = 1
  emit.note_on { pitch = n.pitch, vel = n.vel, chan = n.chan }
  return false
end

function on.release(r)
  local i = slot(r.chan, r.pitch)

  if state[i] ~= 1 then return end

  if down[r.chan] then
    state[i] = 2                 -- the pedal carries it from here
  else
    state[i] = 0
    emit.note_off { pitch = r.pitch, chan = r.chan }
  end
end

function on.cc(c)
  if c.number ~= params.pedal then return end

  local pressed = c.value >= 64

  if down[c.chan] and not pressed then
    -- Pedal up: everything that was ringing on this channel ends now.
    local base = (c.chan - 1) * 128

    for p = 0, 127 do
      if state[base + p + 1] == 2 then
        state[base + p + 1] = 0
        emit.note_off { pitch = p, chan = c.chan }
      end
    end
  end

  down[c.chan] = pressed
  return false
end

on.other = pass

-- A reset released everything this script had sounding; the ledger follows.
function on.reset()
  for i = 1, 16 * 128 do state[i] = 0 end
  for c = 1, 16 do down[c] = false end
end
