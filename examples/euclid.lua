-- A Euclidean rhythm: some number of hits spread over some number of steps as
-- evenly as they can be, which is most of the world's rhythms in two knobs.
-- E(3,8) is the tresillo, E(5,8) the cinquillo, E(2,5) a khafif, E(5,16) a
-- bossa nova out by one.
--
-- It plays one note -- a drum trigger -- and says "hit" on a signal outlet, so
-- the same rhythm can gate or steer other nodes without them hearing it.

node.name     = "Euclid"
node.category = "Generative"
node.about    = "A Euclidean rhythm on one note, with a signal outlet saying when it hits."
node.outlets  = { "hit" }

params.steps  = Knob("Steps").range(1, 32).step(1).default(16)
params.fills  = Knob("Fills").range(0, 32).step(1).default(5)
params.rotate = Knob("Rotate").range(0, 31).step(1).default(0)
params.rate   = Choice("Rate").options("1/8", "1/16", "1/32").default("1/16")
params.note   = Note("Note").default("C1")
params.vel    = Knob("Velocity").range(1, 127).step(1).default(96)
params.gate   = Knob("Gate").range(0.05, 1).default(0.5)

local divisions = { ["1/8"] = eighth, ["1/16"] = sixteenth, ["1/32"] = thirty_second }

local function rate() return divisions[params.rate] end

-- The pattern needs no table: a step is a hit when the line from 0 to `fills`
-- crosses an integer inside it, which is Bresenham's line and one comparison.
-- s.index is the step's place on the host timeline, so the pattern is welded to
-- the bars: relocate anywhere and the same steps hit.
every(rate, function(s)
  local n = math.floor(params.steps)
  local k = math.floor(math.min(params.fills, n))

  if k == 0 then return end

  local i = (math.floor(s.index) + math.floor(params.rotate)) % n

  if (i * k) // n ~= ((i + 1) * k) // n then
    emit.note { pitch = params.note, vel = params.vel, dur = s.grid * params.gate }
    emit.signal { outlet = "hit" }
  end
end)
