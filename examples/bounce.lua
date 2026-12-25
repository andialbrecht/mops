-- Every note is dropped, and what a dropped ball does is bounce: each return
-- sooner and softer than the last by the same ratio, until the bounces blur
-- into rest. Rhythm as geometry -- no grid, no dice, one number.
--
-- The bounces play on a line, one held per struck note, resting shorter and
-- shorter. The line spelling is load-bearing, not stylistic -- see the comment
-- in on.note for the two reasons.

node.name     = "Bounce"
node.category = "Time"
node.about    = "Notes bounce to rest: each repeat sooner, softer, and optionally lower."

params.first  = Knob("First bounce").range(0.1, 2).default(0.5).unit("beats")
params.spring = Knob("Bounciness").range(0.3, 0.95).default(0.7)
params.fall   = Knob("Fall").range(-7, 7).step(1).default(0).unit("st")
                  .tip("Semitones per bounce. A ball that rolls downhill as it settles.")

function on.note(n)
  local gap = params.first
  local level = n.vel
  local fallen = 0

  -- Not scheduled up front with `at`, and still deliberately so now that the
  -- engine tells same-pitch notes apart. A tail is longer than the engine's
  -- reach: at the springiest setting the bounces run past 37 beats, and `at`
  -- stops at 32. And the knobs are read inside the loop, so a ball that is
  -- given more bounce halfway down takes it -- scheduling the series up front
  -- would settle every bounce at the moment of the strike. The cost is a line
  -- held for the length of the tail; springy settings hold it for bars.
  rest(gap)                       -- commits the struck note, unchanged

  while gap >= thirty_second and level > 6 do
    level = level * params.spring
    fallen = fallen + params.fall

    emit.note { pitch = clamp(n.pitch + fallen, 0, 127), vel = level, chan = n.chan,
                dur = gap * 0.5 }

    gap = gap * params.spring
    rest(gap)
  end
end

on.other = pass
