-- A small generative piece: five voices over a slow chord cycle, none of them aware
-- of the others, all of them agreeing anyway, because the timeline is the score.
--
-- Drop it into a patch, press play, and it plays. The keyboard is not passed through:
-- here a played note is an instruction -- see Follow input below.

node.name     = "Drift"
node.category = "Generative"
node.about    = "A generative piece over a slow chord cycle. Played notes move its root."
node.outlets  = { "root" }

params.root    = Note("Root").default("D2")
params.mode    = Choice("Mode").options("dorian", "minor", "lydian", "mixolydian").default("dorian")
params.density = Knob("Density").range(0, 1).default(0.5)
params.follow  = Toggle("Follow input").default(true)

-- The harmony, as scale degrees: two bars on each of these, eight bars round the
-- cycle. Everything below reads `degree` and only the conductor writes it.
local cycle  = { 0, 5, 3, 4 }
local degree = 0

local tones     -- the scale every voice draws from
local played    -- a root the keyboard asked for, waiting for the next phrase

function on.param(name)
  if name == nil or name == "root" or name == "mode" then
    tones  = scale(params.root, params.mode)
    played = nil            -- turning the knob takes the root back from the keyboard
  end
end

-- A played note is a request, not music: it becomes the root at the top of the next
-- phrase, so the harmony never lurches mid-bar. It is consumed either way -- a
-- generator that also echoed the keyboard would be two nodes pretending to be one.
function on.note(n)
  if params.follow then played = n.pitch end
  return false
end

--------------------------------------------------------------------------------
-- The conductor: the one voice that decides anything. It reseeds the dice from the
-- phrase number, so bar 17 plays what bar 17 played on the last bounce, however the
-- playhead got there -- and it says where the harmony went on the `root` outlet,
-- for anything downstream that wants to agree with the piece.

function part.conduct()
  -- Where the playhead stands, taken once and counted from there. Not read back
  -- every pass: transport.beat is the block's start, and a line woken by rest.to
  -- exactly on a phrase line can find that clock still a hair before it -- the
  -- count cannot be off by one, a fresh floor() could. A relocate restarts every
  -- part, so the count is re-derived exactly when it needs to be.
  local phrase = math.floor(math.max(0, transport.beat) / (bar * 2))

  while true do
    random.seed(phrase)

    if played then
      tones  = scale(played, params.mode)
      played = nil
    end

    degree = cycle[phrase % #cycle + 1]
    emit.signal { outlet = "root", value = tones[degree] }

    rest.to(bar * 2)
    phrase = phrase + 1
  end
end

-- The bass: the root an octave down, once a bar, the fifth above it when the dice
-- say so. Negative degrees go down -- the scale does the wrapping.
function part.bass()
  while true do
    emit.note { pitch = tones[degree - 7], dur = bar * 0.9, vel = mf }

    if random() < 0.4 then
      emit.note { pitch = tones[degree - 5], dur = half, vel = mp, at = half }
    end

    rest.to(bar)
  end
end

-- The chord: stacked thirds in the scale, broken, three notes against the bar's
-- four. Whether they come out major, minor or something odder is the mode's call.
function part.chord()
  local third = 0

  while true do
    emit.note { pitch = tones[degree + third], dur = bar / 3 * 0.9, vel = p }
    third = (third + 2) % 6
    rest(bar / 3)
  end
end

-- The line: a random walk over the scale an octave up, stepping on quarter
-- triplets. Density is how often it has something to say.
local walk = 3

function part.line()
  while true do
    if random() < 0.15 + params.density * 0.6 then
      walk = clamp(walk + random(-2, 2), 0, 9)

      emit.note { pitch = tones[degree + 7 + walk],
                  dur   = quarter * 1.5,
                  vel   = mp + random(-10, 6) }
    end

    rest(bar / 6)
  end
end

-- The sparks: very high, very quiet, five to the bar and rarely there at all --
-- the one voice you should not be able to point at.
function part.spark()
  while true do
    if random() < params.density * 0.25 then
      emit.note { pitch = tones[degree + 16 + random(0, 4)], dur = sixteenth, vel = pp }
    end

    rest(bar / 5)
  end
end
