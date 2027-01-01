-- Shapes incoming note velocities into a rhythmic groove with controlled randomization.
-- Accents follow the transport beat grid; incoming dynamics blend smoothly with the
-- groove contour and stay strictly inside the Min/Max velocity window.

node.name  = "Groove Velocity"
node.about = "Randomizes incoming note velocities around a rhythmic accent groove."

params.groove  = Choice("Groove")
                   .options("Off-beat", "Backbeat", "Downbeat", "Syncopated", "Custom")
                   .default("Off-beat")
params.grid    = Choice("Grid")
                   .options("1/16", "1/8", "1/8T")
                   .default("1/16")
params.depth   = Knob("Groove depth").range(0, 1).default(0.8)
                   .tip("0 follows played velocity; 1 follows the groove contour")
params.random  = Knob("Random").range(0, 1).default(0.35)
                   .tip("amount of random variation inside the Min/Max range")
params.minVel  = Knob("Min velocity").range(1, 127).step(1).default(40)
params.maxVel  = Knob("Max velocity").range(1, 127).step(1).default(118)
params.pattern = TextArea("Custom pattern")
                   .default("- . > . | - . > . | - . > . | - . > .")
                   .tip("Used when Groove = Custom. Symbols: . (soft) - (mid) + (loud) > (accent), or digits 0-9. Spaces and | are ignored.")

local gridBeats = {
  ["1/16"] = sixteenth,
  ["1/8"]  = eighth,
  ["1/8T"] = quarter / 3,
}

local symbolWeights = {
  ["."] = 0.0,
  ["_"] = 0.0,
  ["-"] = 0.35,
  ["+"] = 0.68,
  ["o"] = 0.68,
  ["O"] = 0.68,
  [">"] = 1.0,
  ["!"] = 1.0,
  ["x"] = 1.0,
  ["X"] = 1.0,
}

local function parsePattern(text, dest)
  local count = 0

  for i = 1, #text do
    local ch = string.sub(text, i, i)
    local w = symbolWeights[ch]

    if w ~= nil then
      count = count + 1
      dest[count] = w
    elseif ch >= "0" and ch <= "9" then
      count = count + 1
      dest[count] = (string.byte(ch) - 48) / 9
    end
  end

  if count == 0 then
    count = 1
    dest[1] = 0.5
  end

  return count
end

local function compilePreset(text)
  local steps = {}
  local count = parsePattern(text, steps)
  return { steps = steps, count = count }
end

local presets = {
  ["Off-beat"] = {
    ["1/16"] = compilePreset("- . > ."),
    ["1/8"]  = compilePreset("- >"),
    ["1/8T"] = compilePreset("- . >"),
  },
  ["Backbeat"] = {
    ["1/16"] = compilePreset("- . - . | > . - . | - . - . | > . - ."),
    ["1/8"]  = compilePreset("- . | > . | - . | > ."),
    ["1/8T"] = compilePreset("- . . | > . . | - . . | > . ."),
  },
  ["Downbeat"] = {
    ["1/16"] = compilePreset("> . - . | + . - . | + . - . | + . - ."),
    ["1/8"]  = compilePreset("> - | + - | + - | + -"),
    ["1/8T"] = compilePreset("> . - | + . - | + . - | + . -"),
  },
  ["Syncopated"] = {
    ["1/16"] = compilePreset("> . - + | - . > . | . + - . | > . + ."),
    ["1/8"]  = compilePreset("> . | - > | . + | > -"),
    ["1/8T"] = compilePreset("> . + | . > . | + . - | > . ."),
  },
}

local custom = { steps = {}, count = 1 }
custom.steps[1] = 0.5

local stoppedStep = 0

function on.param(name)
  if name == nil or name == "pattern" then
    custom.count = parsePattern(params.pattern, custom.steps)
  end
end

function on.start()
  stoppedStep = 0
end

function on.reset()
  stoppedStep = 0
end

function on.note(n)
  local gridName = params.grid
  local grooveName = params.groove
  local pat

  if grooveName == "Custom" then
    pat = custom
  else
    pat = presets[grooveName][gridName]
  end

  local idx
  if transport.playing then
    local stepSize = gridBeats[gridName]
    idx = (math.floor(now() / stepSize + 0.5) % pat.count) + 1
  else
    idx = (stoppedStep % pat.count) + 1
    stoppedStep = stoppedStep + 1
  end

  local lo, hi = params.minVel, params.maxVel
  if lo > hi then lo, hi = hi, lo end

  local weight  = pat.steps[idx]
  local clamped = clamp(n.vel, lo, hi)
  local grooved = lo + weight * (hi - lo)
  local target  = clamped + (grooved - clamped) * params.depth

  -- Blending toward a uniform draw across [lo, hi] keeps the result strictly inside
  -- the range without bunching up at the floor or ceiling on strong accents/ghosts.
  local draw = lo + random() * (hi - lo)
  local vel  = target + (draw - target) * params.random

  n.vel = clamp(math.floor(vel + 0.5), lo, hi)
end

on.other = pass
