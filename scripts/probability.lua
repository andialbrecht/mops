-- Lets events through with a given chance.

node.name     = "Probability"
node.category = "Chance"
node.about    = "Lets events through with a given chance. The same seed always plays the same performance."

params.chance    = Knob("Chance").range(0, 1).default(0.5)
params.seed      = Knob("Seed").range(1, 9999).step(1).default(1)
params.notesOnly = Toggle("Notes only").default(true)

-- A rendered track should not change between bounces, so the sequence starts from the
-- seed and from nothing else. Re-seeding on any other parameter would make turning the
-- chance knob a different performance rather than the same one, played differently.
function on.param(name)
  if name == nil or name == "seed" then random.seed(params.seed) end
end

-- A note that loses is dropped whole: the note-off goes with the note-on, so a coin
-- toss cannot leave a note sounding.
function on.note(n)
  if not chance(params.chance) then return false end
end

function on.other(e)
  if params.notesOnly then return end
  if not chance(params.chance) then return false end
end
