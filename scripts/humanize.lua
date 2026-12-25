-- Random variation of velocity and timing.

node.name     = "Humanize"
node.category = "Chance"
node.about    = "Randomises velocity and pushes notes slightly late."

params.velocity = Knob("Velocity amount").range(0, 1).default(0.1)
params.timing   = Knob("Timing spread").range(0, 100).unit("ms")
params.seed     = Knob("Seed").range(1, 9999).step(1).default(1)

function on.param(name)
  if name == nil or name == "seed" then random.seed(params.seed) end
end

-- Every note is pushed late by its own amount, and its release by the same amount, so
-- a note keeps the length it was played with. Filled in full up front: writing to a key
-- that is already there is what keeps this allocation-free while the node is running.
local pushed = {}

for i = 1, 16 * 128 do pushed[i] = 0 end

local function slot(chan, pitch)
  return (chan - 1) * 128 + pitch + 1
end

function on.note(n)
  if params.velocity > 0 then
    n.vel = n.vel + (random() * 2 - 1) * params.velocity * 127
  end

  -- Forwards only: an event cannot be sent into a block that has already been played.
  local late = params.timing > 0 and random() * ms(params.timing) or 0
  pushed[slot(n.chan, n.pitch)] = late
  n.at = n.at + late
end

function on.release(r)
  r.at = r.at + pushed[slot(r.chan, r.pitch)]
end

on.other = pass
