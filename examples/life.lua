-- Conway's Game of Life as a sequencer. The grid is sixteen columns of twelve
-- rows: columns are time -- the playhead sweeps them step by step -- and rows
-- are scale degrees. Each generation lives for one sweep, then the rules are
-- applied: birth on three neighbours, survival on two or three, on a torus.
--
-- The reactive part: played notes plant cells. A note is mapped to the row
-- whose pitch class it lands on and seeded just ahead of the playhead with a
-- neighbour below it, so playing into the node audibly disturbs the colony a
-- step later. When the colony starves, a fresh soup is sown, seeded from the
-- generation number, so a bounce starves and blooms in the same bars.
--
-- Age is the dynamics: a newborn cell is an accent, a survivor fades a little
-- every generation -- stable structures become texture, change becomes melody.
-- The population goes out on `pop`, 0 to 1: cable it into Pocket's `energy`
-- inlet and the automaton conducts the drummer.

node.name     = "Life"
node.category = "Generative"
node.about    = "Game of Life as a sequencer: columns are time, rows are scale degrees, played notes plant cells."
node.outlets  = { "pop" }

params.root   = Note("Root").default("C2")
params.mode   = Choice("Scale").options("minor_pentatonic", "major_pentatonic",
                                        "dorian", "whole_tone").default("minor_pentatonic")
params.rate   = Choice("Rate").options("1/8", "1/16").default("1/16")
params.voices = Knob("Voices").range(1, 6).step(1).default(3)
params.soup   = Knob("Soup").range(0.05, 0.6).default(0.25)

local divisions = { ["1/8"] = eighth, ["1/16"] = sixteenth }

local tones

function on.param(name)
  if name == nil or name == "root" or name == "mode" then
    tones = scale(params.root, params.mode)
  end
end

local function rate() return divisions[params.rate] end

--------------------------------------------------------------------------------
local W, H = 16, 12
local cell, age, scratch = {}, {}, {}

for i = 1, W * H do cell[i], age[i], scratch[i] = 0, 0, 0 end

local function at(c, r) return (c % W) * H + (r % H) + 1 end

local lastCol = 0

local function sow(generation)
  random.seed(generation * 977 + 13)

  for i = 1, W * H do
    cell[i] = random() < params.soup and 1 or 0
    age[i] = 0
  end
end

local function evolve()
  for c = 0, W - 1 do
    for r = 0, H - 1 do
      local n = cell[at(c - 1, r - 1)] + cell[at(c, r - 1)] + cell[at(c + 1, r - 1)]
              + cell[at(c - 1, r)]                          + cell[at(c + 1, r)]
              + cell[at(c - 1, r + 1)] + cell[at(c, r + 1)] + cell[at(c + 1, r + 1)]
      local i = at(c, r)
      scratch[i] = (n == 3 or (n == 2 and cell[i] == 1)) and 1 or 0
    end
  end

  local population = 0

  for i = 1, W * H do
    age[i] = scratch[i] == 1 and cell[i] == 1 and age[i] + 1 or 0
    cell[i] = scratch[i]
    population = population + cell[i]
  end

  return population
end

--------------------------------------------------------------------------------
every(rate, function(s)
  local index = math.floor(s.index)
  local col = index % W
  lastCol = col

  -- The rules are applied as the playhead comes round to the first column: one
  -- generation per sweep. 192 cells, eight neighbours each -- well within the
  -- instruction budget.
  if col == 0 then
    local population = evolve()

    if population < 4 then
      sow(index // W)
      population = evolve()
    end

    emit.signal { outlet = "pop", value = population / (W * H) }
  end

  -- Play this column: the youngest cells first, at most `voices` of them --
  -- a starved colony is a melody, a crowded one stays a chord, not a smear.
  local sung = 0

  for youth = 0, 30 do
    for r = H - 1, 0, -1 do
      local i = at(col, r)

      if cell[i] == 1 and age[i] == youth then
        sung = sung + 1

        emit.note { pitch = clamp(tones[r], 0, 127), dur = s.grid * 0.9,
                    vel   = clamp(f - age[i] * 14, pp, f),
                    at    = ms((sung - 1) * 3) }     -- a three-millisecond ripple, not a block chord

        if sung >= math.floor(params.voices) then return end
      end
    end
  end
end)

--------------------------------------------------------------------------------
-- The gardener's trowel: a played note becomes cells just ahead of the
-- playhead -- itself, a neighbour below, a trailing shoulder -- enough mass
-- that something usually survives the next generation. The note itself is
-- consumed: what you planted is what you hear, one step later.
function on.note(n)
  local row = 0
  local best = 12

  for r = 0, H - 1 do
    local d = (tones[r] - n.pitch) % 12
    if d > 6 then d = 12 - d end
    if d < best then best, row = d, r end
  end

  local c = lastCol + 1

  cell[at(c, row)], age[at(c, row)] = 1, 0
  cell[at(c, row - 1)], age[at(c, row - 1)] = 1, 0
  cell[at(c + 1, row)], age[at(c + 1, row)] = 1, 0

  return false
end
