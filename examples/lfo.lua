-- A tempo-synced LFO on a controller. Five shapes and a sample-and-hold, phase
-- welded to the host timeline -- the same bar always finds the wave at the same
-- point. The value also leaves as a signal, so the LFO can sweep another
-- node's inlet as easily as a synth's filter.
--
-- Runs on the grid, so it is quiet while the transport is stopped, like every
-- generator. A CC is only sent when the value actually changed: at 1/32
-- resolution a slow sine repeats itself often, and the wire does not need
-- telling twice.

node.name     = "LFO"
node.category = "Modulation"
node.about    = "A tempo-synced LFO on a controller, with the value also on a signal outlet."
node.outlets  = { "value" }

params.target = Controller("Controller").default(modwheel)
params.shape  = Choice("Shape").options("Sine", "Triangle", "Saw up", "Saw down",
                                        "Square", "Random").default("Sine")
params.cycle  = Choice("Cycle").options("1 beat", "2 beats", "1 bar",
                                        "2 bars", "4 bars").default("1 bar")
params.depth  = Knob("Depth").range(0, 1).default(1)
params.center = Knob("Center").range(0, 127).step(1).default(64)

-- Resolved at each step rather than in a table: "1 bar" has to follow the
-- time signature, and `bar` moves.
local function span()
  local c = params.cycle
  if c == "1 beat"  then return 1 end
  if c == "2 beats" then return 2 end
  if c == "1 bar"   then return bar end
  if c == "2 bars"  then return bar * 2 end
  return bar * 4
end

local lastSent = -1

every(thirty_second, function(s)
  local len = span()
  local pos = s.index * s.grid
  local phase = (pos % len) / len
  local shape = params.shape
  local v

  if shape == "Sine" then
    v = 0.5 + 0.5 * math.sin(phase * 2 * math.pi)
  elseif shape == "Triangle" then
    v = phase < 0.5 and phase * 2 or 2 - phase * 2
  elseif shape == "Saw up" then
    v = phase
  elseif shape == "Saw down" then
    v = 1 - phase
  elseif shape == "Square" then
    v = phase < 0.5 and 1 or 0
  else
    -- Sample-and-hold: eight holds per cycle, each one's value seeded from its
    -- own position on the timeline -- deterministic on every bounce.
    random.seed(math.floor(pos / len) * 8 + math.floor(phase * 8))
    v = random()
  end

  local out = math.floor(clamp(params.center + (v - 0.5) * params.depth * 127, 0, 127) + 0.5)

  if out ~= lastSent then
    lastSent = out
    emit.cc { number = params.target, value = out }
    emit.signal { outlet = "value", value = v }
  end
end)

-- The LFO sits in the traffic without touching it.
on.other = pass
