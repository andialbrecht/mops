-- Note repeat, the MPC gesture: while a key is down, its note retriggers on the
-- grid. The first hit is immediate -- it is the one you played -- and the rest
-- land on the grid lines.
--
-- The tempting spelling -- a gesture reading `n.down` -- does not work: `n.down`
-- is live only inside the handler's own rests, while a gesture's `n` is a frozen copy
-- that reads without error and never changes. The handler's own rest is no use here
-- either, because its first rest commits the incoming note, which would ring on
-- under the repeats. So the script keeps its own ledger: the handler consumes
-- the note and marks the key down, the release marks it up again, and the
-- gesture watches the ledger.

node.name     = "Repeat"
node.category = "Performance"
node.about    = "Retriggers a held note on the grid, like note repeat on an MPC."

params.rate   = Choice("Rate").options("1/8", "1/16", "1/32", "1/16T").default("1/16")
params.gate   = Knob("Gate").range(0.1, 1).default(0.5)
params.accent = Knob("Accent").range(0, 1).default(0.3)

local gaps = {
  ["1/8"]   = eighth,
  ["1/16"]  = sixteenth,
  ["1/32"]  = thirty_second,
  ["1/16T"] = sixteenth / 3 * 2,
}

-- The ledger: whether each key is down, and a generation count so that a key
-- released and struck again mid-rest belongs to its new gesture, not its old
-- one, which would otherwise wake, find the key "down", and double up.
local down, gen = {}, {}

for i = 1, 16 * 128 do down[i], gen[i] = false, 0 end

local function slot(c, p) return (c - 1) * 128 + p + 1 end

-- One gesture per held key. The closure is an allocation per note-on: keypress
-- rate, not event-storm rate, and the price of a line that outlives its handler.
function on.note(n)
  local i = slot(n.chan, n.pitch)
  local pitch, vel, chan = n.pitch, n.vel, n.chan

  down[i] = true
  gen[i] = gen[i] + 1
  local mine = gen[i]

  line(function()
    local count = 0

    while down[i] and gen[i] == mine do
      local gap = gaps[params.rate]
      local perBeat = math.max(math.floor(quarter / gap + 0.5), 1)

      -- The accent rides the beat: the first repeat of each beat stands out.
      local level = count % perBeat == 0 and vel or vel * (1 - params.accent * 0.4)

      emit.note { pitch = pitch, vel = level, chan = chan, dur = gap * params.gate }

      count = count + 1
      rest.to(gap)
    end
  end)

  return false
end

function on.release(r)
  down[slot(r.chan, r.pitch)] = false
end

on.other = pass

function on.reset()
  for i = 1, 16 * 128 do down[i] = false end
end
