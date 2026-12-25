-- One half of a conversation. Call improvises a two-bar phrase at the top of
-- every four-bar cycle, then holds its tongue for two bars -- which is where
-- Answer speaks, if one is cabled on. The phrase goes out twice: as notes, and
-- as a running commentary on the `melody` outlet, one signal per note carrying
-- its scale degree, with `done` saying the phrase is over. Answer needs nothing
-- else -- it learns the tune by listening, not by sharing code.
--
-- The two of them never negotiate. They cannot: a signal cable is a graph edge,
-- and Answer telling Call "I am finished" would close a loop the graph refuses.
-- Turn-taking is by convention -- Call owns bars one and two of the cycle,
-- whoever listens owns the rest. The clock is the agreement.

node.name     = "Call"
node.category = "Generative"
node.about    = "Improvises a two-bar phrase each cycle and describes it in signals, for an Answer to take up."
node.outlets  = { "melody", "done", "root" }

params.root  = Note("Root").default("A2")
params.mode  = Choice("Mode").options("dorian", "minor", "mixolydian").default("dorian")
params.reach = Knob("Reach").range(3, 12).step(1).default(7)

local tones

function on.param(name)
  if name == nil or name == "root" or name == "mode" then
    tones = scale(params.root, params.mode)
  end
end

-- The phrase vocabulary: durations a soloist actually plays. Built once -- a
-- table made per note would be an allocation per note.
local rhythm = { eighth, eighth, eighth, quarter, quarter * 1.5, sixteenth * 3 }

function part.melody()
  -- Counted, not re-read: `transport.beat` is the block's start and can read a
  -- hair before the bar line on a mid-block wake; a relocate restarts the part.
  local cycle = math.floor(math.max(0, transport.beat) / (bar * 4))

  while true do
    random.seed(cycle * 41 + 7)

    emit.signal { outlet = "root", value = tones[0] }

    local count  = random(5, 9)
    local degree = random(7, 10)
    local used   = 0
    local said   = 0

    for _ = 1, count do
      local dur = rhythm[random(1, #rhythm)]

      if used + dur > bar * 2 - sixteenth then break end

      degree = clamp(degree + random(-2, 2), 5, 5 + params.reach)

      -- Microtiming: a soloist is never square. Every note leans a little
      -- late, each by its own amount -- rubato at the scale of milliseconds.
      local lean = ms(random(0, 8))

      emit.note   { pitch = tones[degree], dur = dur * 0.9,
                    vel = mf + random(-12, 8), at = lean }
      emit.signal { outlet = "melody", value = degree, at = lean }

      said = said + 1
      used = used + dur
      rest(dur)
    end

    emit.signal { outlet = "done", value = said }

    rest.to(bar * 4)
    cycle = cycle + 1
  end
end
