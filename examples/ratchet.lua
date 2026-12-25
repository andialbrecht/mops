-- Sometimes a note becomes a burst. The played note sounds as played; with a
-- little luck, quick repeats follow it -- fading, rising, or flat. The dice are
-- seeded from the note's own sixteenth on the timeline, so a bounce ratchets
-- the same notes every time.

node.name     = "Ratchet"
node.category = "Chance"
node.about    = "Sometimes follows a note with quick repeats: fading, rising, or flat."

params.chance  = Knob("Chance").range(0, 1).default(0.25)
params.repeats = Knob("Repeats").range(1, 7).step(1).default(3)
params.rate    = Choice("Rate").options("1/16", "1/32", "1/16T").default("1/32")
params.level   = Choice("Level").options("Fade", "Rise", "Flat").default("Fade")

local gaps = {
  ["1/16"]  = sixteenth,
  ["1/32"]  = thirty_second,
  ["1/16T"] = sixteenth / 3 * 2,
}

function on.note(n)
  random.seed(math.floor((transport.beat + n.at) / sixteenth))

  if not chance(params.chance) then return end

  local gap = gaps[params.rate]
  local count = math.floor(params.repeats)
  local level = params.level

  -- Scheduled up front. The whole burst is known the moment the note arrives, so
  -- the handler has nothing to wait for and holds no line: seven repeats of a
  -- sixteenth is under two beats, well inside what the engine parks ahead.
  for i = 1, count do
    local vel = n.vel

    if level == "Fade" then
      vel = vel * (1 - i / (count + 1))
    elseif level == "Rise" then
      vel = vel * (0.4 + 0.6 * i / count)
    end

    emit.note { pitch = n.pitch, vel = clamp(vel, 1, 127), chan = n.chan,
                dur = gap * 0.9, at = gap * i }
  end
end

on.other = pass
