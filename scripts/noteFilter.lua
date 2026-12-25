-- Lets through only the notes inside a range.

node.name     = "Note Filter"
node.category = "Filter"
node.about    = "Only lets notes within a range through."

params.low        = Note("Lowest note").default(0)
params.high       = Note("Highest note").default(127)
params.invert     = Toggle("Invert")
params.passOthers = Toggle("Pass other events").default(true)

function on.note(n)
  local lo, hi = params.low, params.high

  if lo > hi then lo, hi = hi, lo end

  local inside = n.pitch >= lo and n.pitch <= hi

  if inside == params.invert then return false end
end

function on.other(e)
  if not params.passOthers then return false end
end
