-- The other half of the conversation. Answer listens on one inlet for whatever
-- Call says -- `s.outlet` tells the three streams apart, so one cable per
-- outlet all land on `call` and the senders' own words distinguish them. It
-- records the phrase as (degree, time) pairs, and when `done` arrives it lifts
-- a gesture that waits for the next bar line and replies: mirrored, reversed,
-- or echoed, an octave down, softer, and dragging further behind the beat the
-- longer it goes -- an answer that trails off.
--
-- A node dropped into a running patch has been told nothing (scripting.md): it
-- stays silent until the first phrase reaches it, which for a listener is the
-- right kind of silence. And it can never tell Call anything back, because a
-- reply cable would close a feedback loop the graph refuses.

node.name     = "Answer"
node.category = "Generative"
node.about    = "Replies to a Call phrase: mirrored, reversed or echoed, an octave down, behind the beat."
node.inlets   = { "call" }

params.reply  = Choice("Reply").options("Mirror", "Reverse", "Echo").default("Mirror")
params.mode   = Choice("Mode").options("dorian", "minor", "mixolydian").default("dorian")
params.root   = Note("Root").default("A2")
params.rubato = Knob("Rubato").range(0, 25).default(12).unit("ms")

local tones

function on.param(name)
  if name == nil or name == "root" or name == "mode" then
    tones = scale(params.root, params.mode)
  end
end

--------------------------------------------------------------------------------
-- The phrase being heard, and the phrase being replied. Two buffer pairs: the
-- reply gesture plays from its own copy, so the next phrase can start arriving
-- while the last answer is still sounding.

local CAP = 64
local deg, when, rdeg, rgap = {}, {}, {}, {}

for i = 1, CAP do deg[i], when[i], rdeg[i], rgap[i] = 0, 0, 0, 0 end

local heard    = 0
local firstAt  = 0
local rn       = 0
local replying = false

--------------------------------------------------------------------------------
local function reply()
  -- The question may trail off mid-bar; the answer speaks on the bar line.
  rest.to(bar)

  local n    = math.min(rn, CAP)
  local axis = rdeg[1]
  local drag = ms(params.rubato)

  for i = 1, n do
    local k = params.reply == "Reverse" and n - i + 1 or i
    local d = rdeg[k]

    if params.reply == "Mirror" then d = 2 * axis - d end

    -- An octave below the call, held inside the scale's useful reach.
    d = clamp(d - 7, -3, 18)

    local gap = params.reply == "Reverse" and rgap[n - i + 1] or rgap[i]

    -- The microtiming: each note a little further behind than the last, so the
    -- answer relaxes as it goes -- rubato as a straight line.
    local lean = drag * (i - 1) / math.max(n - 1, 1)

    emit.note { pitch = clamp(tones[d], 0, 127), dur = math.max(gap * 0.85, sixteenth),
                vel = mp + random(-8, 4), at = lean }

    rest(gap)
  end

  replying = false
end

--------------------------------------------------------------------------------
function on.signal(s)
  if s.inlet ~= "call" then return end

  if s.outlet == "root" then
    tones = scale(s.value, params.mode)
  elseif s.outlet == "melody" then
    local now = transport.beat + s.at

    if heard == 0 then firstAt = now end

    if heard < CAP then
      heard = heard + 1
      deg[heard], when[heard] = s.value, now - firstAt
    end
  elseif s.outlet == "done" and heard > 0 and not replying then
    -- Copy what was heard, so listening and answering never share a buffer.
    -- The gaps are the phrase's own rhythm; the last note gets a full quarter.
    rn = heard

    for i = 1, rn do
      rdeg[i] = deg[i]
      rgap[i] = i < rn and math.max(when[i + 1] - when[i], sixteenth / 2) or quarter
    end

    heard    = 0
    replying = true
    line(reply)
  end
end

function on.reset()
  heard, rn, replying = 0, 0, false
end
