-- A tape loop for MIDI: what you play against the running timeline goes onto a loop
-- of a few bars and comes back round, pass after pass, until you clear it or let
-- Fade wear it away. Overdubbing is just carrying on playing.
--
-- It is also a walk along the engine's edges -- the tape has a size, a note has a
-- longest length the engine will hold, and there is no recording against a timeline
-- that is not moving. Each edge is marked || where the code meets it.

node.name     = "Tape Loop"
node.category = "Time"
node.about    = "Records what you play into a loop of bars and plays it back. Overdub by playing; clear by CC."
node.outlets  = { "wrapped" }

params.length = Knob("Length").range(1, 8).step(1).default(2).unit("bars")
params.mode   = Choice("Mode").options("Overdub", "Play", "Mute").default("Overdub")
params.fade   = Knob("Fade").range(0, 1).default(0)
params.thru   = Toggle("Thru").default(true)
params.clear  = Controller("Clear on").default(80)   -- General Purpose 5, a button on most controllers

local function span() return params.length * bar end

--------------------------------------------------------------------------------
-- The tape: parallel arrays, filled in full up front, so recording writes to keys
-- that already exist and never allocates on the audio thread. || 512 notes is the
-- tape's size. Against the node's 4 MB ceiling that is nothing -- the real cost is
-- that every step scans the whole tape, and the instruction budget is per block: a
-- bigger tape is not more memory, it is a longer scan.

local CAP   = 512
local count = 0

local pos, key, vel, dur, chan = {}, {}, {}, {}, {}

for i = 1, CAP do
  pos[i], key[i], vel[i], dur[i], chan[i] = 0, 0, 0, 0, 1
end

-- What is under the fingers right now: where each held note began, and how hard it
-- was struck, so its length is known the moment it ends. Two presses of the same
-- key on the same channel share a slot; the tape keeps the later one.
local began, struck = {}, {}

for i = 1, 16 * 128 do began[i], struck[i] = -1, 0 end

local function slot(c, p) return (c - 1) * 128 + p + 1 end

--------------------------------------------------------------------------------
function on.note(n)
  -- || With the transport stopped there is nothing to record against:
  -- transport.beat stands still, and a tape needs to be moving to be written.
  if params.mode == "Overdub" and transport.playing then
    local i = slot(n.chan, n.pitch)
    began[i]  = transport.beat + n.at
    struck[i] = n.vel
  end

  if not params.thru then return false end
end

function on.release(r)
  -- Keyed by the incoming pitch and channel, which is what on.release reports
  -- whatever a script did to the note on the way through.
  local i = slot(r.chan, r.pitch)
  local start = began[i]

  began[i] = -1

  if start < 0 or params.mode ~= "Overdub" or not transport.playing then return end

  if count >= CAP then
    log("the tape is full at", CAP, "notes -- clear it, or let Fade thin it out")
    return
  end

  count = count + 1

  pos[count]  = start % span()
  key[count]  = r.pitch
  vel[count]  = struck[i]
  chan[count] = r.chan

  -- || The engine parks a scheduled event up to `lookahead` beats out, and the end
  -- of an emitted note is a scheduled event. A note held longer than that goes onto
  -- the tape at the longest length the engine will hold -- which is longer than
  -- most loops. The other end is a grace note quicker than the tape resolves.
  dur[count] = clamp(r.held, thirty_second, lookahead)
end

--------------------------------------------------------------------------------
-- Playback is not a line resting its way round the loop: it is the grid. Each step
-- plays whatever slice of the tape falls inside it, offset to its exact position,
-- and returns at once -- so the clock is never held up, a relocate cannot strand a
-- resting voice, and s.index puts the same notes in the same places however the
-- playhead got there. The tape survives a stop for the same reason: it is
-- position, not state.

every(sixteenth, function(s)
  if count == 0 or params.mode == "Mute" then return end

  local len  = span()
  local here = (s.index * s.grid) % len

  -- Once per pass, say so: a generator or a chance node cabled to `wrapped` can
  -- lean on the loop without hearing it. An empty tape says nothing.
  if here < s.grid then
    emit.signal { outlet = "wrapped", value = count }
  end

  for i = count, 1, -1 do
    -- Position on the tape relative to this window, seam included: the modulo is
    -- what folds the wrap -- and a note recorded when the loop was longer -- back
    -- into range, so shortening Length folds the tape onto itself rather than
    -- cutting it off.
    local off = (pos[i] - here) % len

    if off < s.grid then
      emit.note { pitch = key[i], vel = vel[i], dur = dur[i], chan = chan[i], at = off }

      -- Fade is tape wear: every pass takes some velocity, and a note worn below
      -- audible comes off the tape. Swap-remove is safe mid-scan because the
      -- element moved into the gap came from the end, already visited.
      if params.fade > 0 then
        vel[i] = vel[i] * (1 - params.fade * 0.5)

        if vel[i] < 1 then
          pos[i], key[i], vel[i], dur[i], chan[i] =
            pos[count], key[count], vel[count], dur[count], chan[count]
          count = count - 1
        end
      end
    end
  end
end)

--------------------------------------------------------------------------------
-- One controller is an instruction, the rest is traffic: the clear CC is swallowed,
-- every other CC is handled, left alone, and so passes.
function on.cc(c)
  if c.number == params.clear and c.value > 0 then
    count = 0
    log("tape cleared")
    return false
  end
end

on.bend    = pass
on.touch   = pass
on.program = pass
on.other   = pass

-- A stop or a relocate abandons whatever was under the fingers -- the release that
-- would have closed those notes is never coming -- but the tape itself keeps
-- everything it was already holding.
function on.reset()
  for i = 1, 16 * 128 do began[i] = -1 end
end
