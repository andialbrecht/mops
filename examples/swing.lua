-- Swing for what you play: notes near the off-beat of the grid are pushed late,
-- toward the triplet. The on-beats stay where they are -- swing is made of the
-- off-beats only, and pushing is the only direction there is.

node.name     = "Swing"
node.category = "Time"
node.about    = "Pushes off-beat notes late, toward the triplet."

params.amount = Knob("Amount").range(0, 1).default(0.3)
params.grid   = Choice("Grid").options("1/8", "1/16").default("1/16")

local grids = { ["1/8"] = eighth, ["1/16"] = sixteenth }

-- Each note's push, remembered for its release, so the note keeps its length --
-- Humanize's arrangement, for Humanize's reason.
local pushed = {}

for i = 1, 16 * 128 do pushed[i] = 0 end

local function slot(c, p) return (c - 1) * 128 + p + 1 end

function on.note(n)
  local g = grids[params.grid]

  -- Where this note sits on the grid: its own position, which gridline it is
  -- nearest, and whether that line is an off-beat.
  local pos = transport.beat + n.at
  local line = math.floor(pos / g + 0.5)
  local late = 0

  if line % 2 == 1 then
    late = params.amount * g / 3
    n.at = n.at + late
  end

  pushed[slot(n.chan, n.pitch)] = late
end

function on.release(r)
  r.at = r.at + pushed[slot(r.chan, r.pitch)]
end

on.other = pass
