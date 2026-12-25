-- Scales, fixes or curves note velocities.

node.name     = "Velocity"
node.category = "Dynamics"
node.about    = "Scales, fixes or curves note velocities."

params.mode    = Choice("Mode").options("Scale", "Fixed", "Curve")
params.amount  = Knob("Amount").range(0, 2).default(1)
params.curve   = Knob("Curve").range(0.1, 4).default(1)
params.floor   = Knob("Minimum").range(1, 127).step(1).default(1)
params.ceiling = Knob("Maximum").range(1, 127).step(1).default(127)

function on.note(n)
  local level = n.vel / 127
  local result

  if params.mode == "Scale" then
    result = level * params.amount
  elseif params.mode == "Fixed" then
    result = params.amount
  else
    result = level ^ math.max(params.curve, 0.01)
  end

  local lo, hi = params.floor, params.ceiling

  if lo > hi then lo, hi = hi, lo end

  -- A note-on with velocity 0 is a note-off; the engine holds the floor at 1 so a
  -- curve cannot turn a note into the end of one.
  n.vel = clamp(math.floor(result * 127 + 0.5), lo, hi)
end

on.other = pass
