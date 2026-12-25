-- Repeats what comes in, in milliseconds or synced to the host tempo.

node.name     = "Delay"
node.category = "Time"
node.about    = "Repeats events over time, in milliseconds or synced to the host tempo."

params.timeMode = Choice("Time base").options("Milliseconds", "Tempo synced").default("Tempo synced")
params.timeMs   = Knob("Time").range(1, 2000).default(250).unit("ms")
params.division = Choice("Division").options("1/16", "1/8T", "1/8", "1/4T", "1/4", "1/2", "1/1").default("1/8")
params.repeats  = Knob("Repeats").range(0, 16).step(1).default(3)
params.feedback = Knob("Velocity decay").range(0, 1).default(0.7)
params.dry      = Toggle("Keep original").default(true)

local divisions = {
  ["1/16"] = sixteenth,
  ["1/8T"] = eighth / 3 * 2,
  ["1/8"]  = eighth,
  ["1/4T"] = quarter / 3 * 2,
  ["1/4"]  = quarter,
  ["1/2"]  = half,
  ["1/1"]  = whole,
}

local function spacing()
  if params.timeMode == "Milliseconds" then return ms(params.timeMs) end
  return divisions[params.division]
end

--------------------------------------------------------------------------------
-- How many repeats of each note are still to be ended, and the widest spacing any of
-- them was sent with. Every note-on the node emits has to get its note-off, so both
-- are counted rather than recomputed: the same note may be down twice, and the knobs
-- may have moved since it was pressed.
--
-- Both tables are filled in full up front. Assigning to a key that is already there
-- is what keeps this allocation-free while the node is running.

local sounding = {}
local widest = {}

for i = 1, 16 * 128 do
  sounding[i] = 0
  widest[i] = 0
end

local function slot(chan, pitch)
  return (chan - 1) * 128 + pitch + 1
end

--------------------------------------------------------------------------------
function on.note(n)
  local gap = spacing()
  local level = n.vel
  local sent = 0

  for repeated = 1, params.repeats do
    level = level * params.feedback

    -- A repeat quieter than the quietest note there is has stopped being audible, and
    -- one further ahead than the engine schedules cannot be held at all.
    if level < 1 or gap * repeated > lookahead then break end

    emit.note_on { pitch = n.pitch, vel = level, chan = n.chan, at = gap * repeated }
    sent = repeated
  end

  local index = slot(n.chan, n.pitch)

  -- Added to, not replaced: two of the same note may be down at once, and the second
  -- one's release must not be the only one that ends anything.
  sounding[index] = sounding[index] + sent

  if sent > 0 and gap > widest[index] then widest[index] = gap end

  if not params.dry then return false end
end

function on.release(r)
  local index = slot(r.chan, r.pitch)
  local outstanding = sounding[index]

  -- The spacing they were sent with, not the one the knob says now. Lowering Time
  -- under a held note would otherwise place the ends before their own beginnings, and
  -- a note whose end is already past never stops.
  local gap = widest[index]

  sounding[index] = 0
  widest[index] = 0

  for repeated = 1, outstanding do
    -- Every repeat gets its ending. One that falls outside the schedule window is sent
    -- as late as the engine will hold it rather than not at all.
    emit.note_off { pitch = r.pitch, chan = r.chan, at = math.min(gap * repeated, lookahead) }
  end
end

--------------------------------------------------------------------------------
-- Everything that is not a note is repeated too, and unlike a note it has no ending
-- to keep track of. One table per emitter, reused: `emit` reads what it is given and
-- keeps nothing, so building a fresh one per event would allocate for no one.

local shapes = {
  cc      = { number = 0, value = 0, chan = 1, at = 0 },
  bend    = { value = 0, chan = 1, at = 0 },
  touch   = { value = 0, chan = 1, at = 0 },
  program = { number = 0, chan = 1, at = 0 },
}

local function repeats(emitter, shape)
  local gap = spacing()

  for repeated = 1, params.repeats do
    if gap * repeated > lookahead then break end

    shape.at = gap * repeated
    emitter(shape)
  end
end

function on.cc(c)
  local shape = shapes.cc
  shape.number, shape.value, shape.chan = c.number, c.value, c.chan
  repeats(emit.cc, shape)

  if not params.dry then return false end
end

function on.bend(b)
  local shape = shapes.bend
  shape.value, shape.chan = b.value, b.chan
  repeats(emit.bend, shape)

  if not params.dry then return false end
end

function on.touch(t)
  local shape = shapes.touch

  -- Channel pressure has no pitch, and an emitter given one would make it poly.
  shape.value, shape.pitch, shape.chan = t.value, t.pitch, t.chan
  repeats(emit.touch, shape)

  if not params.dry then return false end
end

function on.program(p)
  local shape = shapes.program
  shape.number, shape.chan = p.number, p.chan
  repeats(emit.program, shape)

  if not params.dry then return false end
end

function on.reset()
  for i = 1, 16 * 128 do
    sounding[i] = 0
    widest[i] = 0
  end
end

on.other = pass
