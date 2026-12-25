-- A drummer with a pocket. Kick anchored, snare laid back, hats pushed ahead of
-- the beat, swing on the off-sixteenths, ghosts, and a fill every fourth bar that
-- the hats sit out -- announced on an outlet, so the rest of a patch can duck too.
--
-- "Ahead of the beat" is the experiment here. An event cannot be scheduled into
-- the past, so a note cannot simply be played early. What a note *can* do is be
-- less late than the others: the whole groove wears Lead time as a constant
-- delay, and inside that bought room the hats subtract. The groove as a whole
-- lands Lead time behind the grid -- nudge the track, or ignore it, since
-- everything on it shifted together.

node.name     = "Pocket"
node.category = "Generative"
node.about    = "A drum groove with a pocket: pushed hats, laid-back snare, swing, ghosts, fills."
node.inlets   = { "energy" }
node.outlets  = { "fill" }

params.kick   = Note("Kick").default("C1")
params.snare  = Note("Snare").default("D1")
params.hat    = Note("Hat").default("F#1")
params.energy = Knob("Energy").range(0, 1).default(0.6)
params.swing  = Knob("Swing").range(0, 1).default(0.15)
params.lead   = Knob("Lead time").range(0, 30).default(12).unit("ms")
params.push   = Knob("Hat push").range(0, 20).default(8).unit("ms")
params.drag   = Knob("Snare drag").range(0, 25).default(10).unit("ms")
params.loose  = Knob("Loose").range(0, 10).default(3).unit("ms")

-- Energy can arrive on the inlet -- a Value node, or Life's `pop` outlet, so the
-- automaton's population drives the drummer. The knob takes back over when moved.
local told

function on.signal(s)
  if s.inlet == "energy" then told = clamp(s.value, 0, 1) end
end

function on.param(name)
  if name == "energy" then told = nil end
end

--------------------------------------------------------------------------------
-- One grid, three voices on it. Splitting them into a loop each would be the wrong
-- reading of `every`: they share one seeded draw per step, and that shared stream
-- is what makes the groove repeat under relocation. The arithmetic below is which
-- voice speaks on this sixteenth, not a conversion between two rates.
every(sixteenth, function(s)
  -- Reseeded from the step's own position, every step: the only groove that is
  -- deterministic under relocation. A per-bar seed leaves the first, partial bar
  -- after a jump playing off-book.
  random.seed(math.floor(s.index))

  local perBar = math.floor(bar / s.grid + 0.5)
  local i = math.floor(s.phase * perBar + 0.5) % perBar
  local e = told or params.energy
  local lead = ms(params.lead)
  local half, quart = perBar // 2, perBar // 4

  -- Late by lead, plus this voice's own feel, plus a hair of looseness -- and
  -- never before the grid point itself, which is the engine's floor.
  local function timed(feelMs)
    return math.max(0, lead + ms(feelMs) + (random() * 2 - 1) * ms(params.loose))
  end

  local swung = i % 2 == 1 and params.swing * s.grid / 3 or 0

  -- Every fourth bar the second half belongs to the snare.
  local filling = s.bar % 4 == 0 and i >= half

  if filling then
    if i == half then emit.signal { outlet = "fill" } end

    if random() < 0.85 then
      local rise = (i - half) / half
      emit.note { pitch = params.snare, dur = s.grid * 0.5,
                  vel   = mp + rise * (ff - mp) + random(-6, 6),
                  at    = timed(params.drag * (1 - rise)) + swung }
    end

    if i == 0 or (i % quart == 0 and random() < 0.7) then
      emit.note { pitch = params.kick, dur = s.grid * 0.5, vel = f, at = timed(0) }
    end

    return
  end

  -- The kick: the downbeat always, the third beat usually, and syncopations
  -- that energy earns.
  if i == 0 or (i == half and random() < 0.8)
     or (i % 2 == 0 and i % quart ~= 0 and random() < e * 0.3) then
    emit.note { pitch = params.kick, dur = s.grid * 0.5,
                vel = i == 0 and f or mf + random(-6, 6), at = timed(0) }
  end

  -- The snare: backbeats, dragged; ghosts between them, quiet and less dragged,
  -- as energy rises.
  if i == quart or i == quart * 3 then
    emit.note { pitch = params.snare, dur = s.grid * 0.5,
                vel = f + random(-8, 4), at = timed(params.drag) }
  elseif i % 2 == 1 and random() < e * 0.25 then
    emit.note { pitch = params.snare, dur = s.grid * 0.5,
                vel = pp + random(0, 10), at = timed(params.drag * 0.5) + swung }
  end

  -- The hats: eighths always, the sixteenths between as energy fills them in --
  -- all of them pushed, which is what the lead time is for.
  if i % 2 == 0 or random() < e then
    emit.note { pitch = params.hat, dur = s.grid * 0.4,
                vel   = (i % quart == 0 and mf or mp) + random(-8, 6),
                at    = timed(-params.push) + swung }
  end
end)
