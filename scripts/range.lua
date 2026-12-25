-- Turns a number in somebody's own units into 0…1. The ends are the decision: which
-- pace counts as busy, which velocity counts as loud. Taking it here rather than in
-- every node that listens means it is on a cable, where it can be seen and changed.
--
-- A low end above the high one turns it upside down, which is how "the busier you
-- play, the less it does" is said.

node.name     = "Range"
node.category = "Control"
node.about    = "Maps a signal from its own units onto 0…1, the range a macro and most inlets count in."

node.inputs  = {}
node.outputs = {}
node.inlets  = { "in" }
node.outlets = { "out" }

params.low  = Knob("Low").range(-127, 127).default(0).tip("what comes out as 0")
params.high = Knob("High").range(-127, 127).default(4).tip("what comes out as 1")

-- Nothing is said until something is heard: a receiver's own default means more than
-- a 0 this node would be making up.
local heard

local function send()
  local span = params.high - params.low
  local value = span ~= 0 and (heard - params.low) / span or (heard >= params.low and 1 or 0)

  emit.signal { outlet = "out", value = clamp(value, 0, 1) }
end

function on.signal(s)
  heard = s.value
  send()
end

-- Moving an end changes what the last number means, so it is said again.
function on.param()
  if heard ~= nil then send() end
end
