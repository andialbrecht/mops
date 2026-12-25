-- One number, sent to everyone who needs it. Nothing passes through it: the knob is
-- the whole node, and the cables from its outlet are the list of who depends on it.
--
-- Map a macro to the knob and the DAW is driving every node on the other end of those
-- cables at once, without any of them having to know the others exist.

node.name     = "Value"
node.category = "Control"
node.about    = "A knob with an outlet: sends its value to every node cabled to it."

-- No MIDI on either side. Saying so is not the same as saying nothing, which would
-- give this one of each and draw two ports that lead nowhere.
node.inputs  = {}
node.outputs = {}
node.outlets = { "out" }

-- The knob stays 0…1, which is what a macro is, so a macro mapped to it is the knob
-- itself. What the two ends *mean* is the node's own business -- the same arrangement
-- a macro mapping has one level up, where the range is in the target's own units.
params.value = Knob("Value")
params.from  = Knob("Left end").range(-127, 127).default(0).tip("what the knob says fully down")
params.to    = Knob("Right end").range(-127, 127).default(1).tip("what it says fully up")

-- on.param is the callback for anything derived from a control, and it fires once
-- after compile as well as on every change -- which is exactly when a value that
-- others are waiting for has something to say.
function on.param()
  emit.signal { outlet = "out", value = params.from + params.value * (params.to - params.from) }
end
