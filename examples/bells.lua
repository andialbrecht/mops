-- English change ringing. Bells cannot play melodies -- a swinging bell is a
-- ton of bronze, and it will strike when it comes round -- so ringers permute:
-- every row is the same bells in a new order, and the order walks through the
-- permutations by a method. Four hundred years of algorithmic music, from
-- before the word.
--
-- There are no dice in this script. Every note is arithmetic, and the whole of
-- a method is who swaps with whom: rows alternately cross every adjacent pair
-- and make places at the ends. That is Plain Hunt; Plain Bob is Plain Hunt
-- with one changed change at the lead end. Rounds is the row nobody changed.

node.name     = "Bells"
node.category = "Generative"
node.about    = "Change ringing: a descending scale, permuted by method. No dice at all."
node.outlets  = { "course" }

params.bells  = Knob("Bells").range(3, 8).step(1).default(6)
params.tenor  = Note("Tenor").default("C3")
params.blow   = Choice("Blow").options("1/16", "1/8", "1/4").default("1/8")
params.method = Choice("Method").options("Plain Hunt", "Plain Bob", "Rounds").default("Plain Hunt")

local blows = { ["1/16"] = sixteenth, ["1/8"] = eighth, ["1/4"] = quarter }

local tones
local order = {}
local count = 6

local function rounds(n)
  count = n
  for i = 1, n do order[i] = i end
end

function on.param(name)
  if name == nil or name == "tenor" then tones = scale(params.tenor, "major") end
  if name == nil or name == "bells" then rounds(math.floor(params.bells)) end
end

local function swap(i)
  order[i], order[i + 1] = order[i + 1], order[i]
end

-- One change. `row` is the row just rung, counting from 0 at rounds.
local function change(row)
  if params.method == "Rounds" then return end

  -- The lead end: the treble is about to be back where it started. Plain Bob's
  -- one idea is to spoil the return -- 1 and 2 make places while the rest
  -- cross -- so the course visits new rows instead of collapsing into a cycle.
  local leadEnd = params.method == "Plain Bob" and (row + 1) % (2 * count) == 0

  if row % 2 == 0 then
    for i = 1, count - 1, 2 do swap(i) end          -- cross
  elseif leadEnd then
    for i = 3, count - 1, 2 do swap(i) end          -- places in 1 and 2
  else
    for i = 2, count - 1, 2 do swap(i) end          -- places at the ends
  end
end

local function atRounds()
  for i = 1, count do
    if order[i] ~= i then return false end
  end
  return true
end

-- Bell 1 (the treble) is the highest; the tenor is the root. Rounds is a
-- descending scale, which is why a peal falling down a major scale is the
-- sound every English town knows.
function part.ring()
  rounds(math.floor(params.bells))                  -- a band begins from rounds

  local row = 0

  while true do
    local gap = blows[params.blow]

    for pos = 1, count do
      local bell = order[pos]

      emit.note { pitch = clamp(tones[count - bell], 0, 127),
                  dur   = gap * 1.8,                -- bells ring past each other; they are bells
                  vel   = bell == 1 and mf + 8 or (bell == count and mf + 4 or mf) }

      rest(gap)
    end

    -- The handstroke gap: one silent blow every other row. It is what makes
    -- ringing breathe instead of tick.
    if row % 2 == 1 then rest(gap) end

    change(row)
    row = row + 1

    if atRounds() then
      emit.signal { outlet = "course", value = row }
    end
  end
end
