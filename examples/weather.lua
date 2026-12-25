-- A climate over the patch. Five skies -- clear, breeze, rain, storm,
-- aftermath -- wander by seeded chance, a front every two bars, each sky with
-- its own music: rare high tones in the clear, steady drops in the rain, low
-- weight and lightning in the storm, loose drips after it. The state goes out
-- twice over: as `sky` on a signal outlet (0 calm to 1 storm -- cable it into
-- Pocket's energy and the weather conducts the drummer), and as a wind CC that
-- leans toward each sky's pressure, for a synth's filter to breathe with.
--
-- Nothing here is on a grid. Every voice rests at its own period, the fronts
-- are seeded from their own position, and the drips are milliseconds loose --
-- weather is microtiming all the way down.

node.name     = "Weather"
node.category = "Generative"
node.about    = "Five skies wandering by chance, with their own music, a sky signal and a wind CC."
node.outlets  = { "sky", "lightning" }

params.root   = Note("Root").default("A2")
params.unrest = Knob("Unrest").range(0, 1).default(0.4)
                  .tip("How readily the sky worsens.")
params.wind   = Controller("Wind CC").default(expression)

local CLEAR, BREEZE, RAIN, STORM, AFTER = 1, 2, 3, 4, 5

local sky = CLEAR
local tones

function on.param(name)
  if name == nil or name == "root" then
    tones = scale(params.root, "minor_pentatonic")
  end
end

--------------------------------------------------------------------------------
-- The front: the one voice that decides. Each sky knows three roads -- stay,
-- ease, worsen -- and Unrest leans the dice toward the third.

local roads = {
  [CLEAR]  = { CLEAR, CLEAR, BREEZE },
  [BREEZE] = { BREEZE, CLEAR, RAIN },
  [RAIN]   = { RAIN, BREEZE, STORM },
  [STORM]  = { STORM, RAIN, AFTER },
  [AFTER]  = { AFTER, CLEAR, CLEAR },
}

function part.front()
  local phrase = math.floor(math.max(0, transport.beat) / (bar * 2))

  while true do
    random.seed(phrase * 53 + 11)

    local roll = random()
    local road = roads[sky]

    if roll < 0.45 - params.unrest * 0.15 then
      sky = road[1]
    elseif roll < 0.8 - params.unrest * 0.25 then
      sky = road[2]
    else
      sky = road[3]
    end

    emit.signal { outlet = "sky", value = (sky - 1) / 4 }

    rest.to(bar * 2)
    phrase = phrase + 1
  end
end

--------------------------------------------------------------------------------
-- The precipitation: one voice whose manner is the sky's.

local grids   = { [CLEAR] = half, [BREEZE] = quarter, [RAIN] = sixteenth,
                  [STORM] = eighth, [AFTER] = quarter * 1.5 }
local chances = { 0.2, 0.35, 0.55, 0.75, 0.3 }

function part.rain()
  while true do
    if random() < chances[sky] then
      if sky == CLEAR then
        emit.note { pitch = clamp(tones[random(9, 14)], 0, 127), dur = half, vel = pp }
      elseif sky == BREEZE then
        emit.note { pitch = clamp(tones[random(5, 10)], 0, 127), dur = quarter, vel = p }
      elseif sky == RAIN then
        emit.note { pitch = clamp(tones[random(8, 15)], 0, 127), dur = sixteenth,
                    vel = mp + random(-8, 6) }
      elseif sky == STORM then
        emit.note { pitch = clamp(tones[random(0, 4)], 0, 127), dur = eighth,
                    vel = f + random(-10, 8) }

        if random() < 0.3 then
          emit.note { pitch = clamp(tones[random(1, 5)], 0, 127), dur = eighth,
                      vel = mf, at = eighth / 2 }
        end
      else
        -- Aftermath: drips from the eaves, each a few milliseconds loose.
        emit.note { pitch = clamp(tones[random(3, 8)], 0, 127), dur = quarter,
                    vel = p, at = ms(random(0, 25)) }
      end
    end

    rest(grids[sky])
  end
end

--------------------------------------------------------------------------------
-- The thunder: only in a storm, and never on anyone's grid.

function part.thunder()
  while true do
    if sky == STORM and random() < 0.25 then
      emit.signal { outlet = "lightning" }
      emit.note { pitch = clamp(tones[0] - 12, 0, 127), vel = ff, dur = bar / 2 }
      emit.note { pitch = clamp(tones[16], 0, 127), vel = ff, dur = sixteenth, at = ms(30) }
    end

    rest(bar / 3)
  end
end

--------------------------------------------------------------------------------
-- The wind: a controller leaning toward each sky's pressure, gusty in a storm,
-- and only spoken when it actually changed -- the LFO's manner.

local pressure = { 18, 40, 58, 96, 30 }
local level = 20
local sent = -1

function part.wind()
  while true do
    local goal = pressure[sky] + (sky == STORM and random(-15, 15) or random(-4, 4))

    level = level + (goal - level) * 0.12

    local out = math.floor(clamp(level, 0, 127) + 0.5)

    if out ~= sent then
      sent = out
      emit.cc { number = params.wind, value = out }
    end

    rest(eighth)
  end
end

on.other = pass
