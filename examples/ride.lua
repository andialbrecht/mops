-- A jazz drummer, behind whatever you are playing. The ride cymbal is the time,
-- the hi-hat is on two and four, and everything else -- the snare, the kick, the
-- toms -- is comment rather than clock. That is the whole difference between this
-- and `pocket.lua`: a backbeat drummer *states* the bar, and a jazz drummer plays
-- around one everybody else is already holding.
--
-- He knows three things, and they are three different kinds of knowing.
--
-- **The form**, from a chord chart you type in -- the same chart `walk.lua` reads,
-- so one lead sheet pasted into both nodes gives you a bass player and a drummer
-- who agree about where the top is. He does not read the chords; a drummer never
-- did. What he takes from the sheet is how long the chorus is, where the sections
-- change, and which bars are `NC` -- because a bar nobody plays is a *break*, and
-- what a drummer does in a break is keep the time on his foot and shut up. A word
-- ending in a colon names a section:
--
--     A: Dm7 | G7 | CM7 | CM7 |
--     B: Em7 | A7 | Dm7 | Dm7 |          he lifts where the section does
--
-- **What you are playing**, from the notes arriving at the inlet: how busy you
-- are, how hard, and -- most of all -- when you *stop*, because the hole at the
-- end of your phrase is where a drummer answers. None of that reaches his pitches,
-- since he has none; it reaches how much he does and how loud. **Response** is how
-- far it reaches, and at zero he plays the form and hears nothing.
--
-- **Where in the form you played it**, which is the part worth the trouble. A
-- drummer catching a figure *with* the band is not reacting -- he cannot be, an
-- event cannot be scheduled into the past and a reaction is always late. He is
-- remembering: that hit was there the last time round, so it is coming again now.
-- So every accent you play is filed under its position in the chorus, the file
-- fades by a bit each time round, and what survives gets set up and caught on
-- the chorus after. Play a Basie hit in bar 8 three times and he will be waiting
-- for it in bar 8; play it once and he will have forgotten by the second chorus.
--
-- An accent, though, is a *comparison* and not an amount: what he catches is
-- louder than you usually play, and it is the loudest moment in its bar. Lean on
-- all four beats and you have named no figure at all -- which is a thing worth
-- getting right, because the version of this that thresholded the file directly
-- ended up playing kick, snare and ride together on every beat behind a busy
-- player, the file having quietly grown past any fixed line.
-- Stopping the transport does not clear it -- a drummer does not forget the tune
-- because the tape stopped -- but rebuilding the node does.
--
-- **The kit** is a map you type, one voice a line, General MIDI to start with --
-- so pointing him at a different drum library is a block of text you paste rather
-- than eight knobs you dial again. Note names or note numbers, whichever the
-- library's own documentation uses.
--
-- **Solo** hands him the time. He stops keeping it: no ride, no two and four, no
-- form -- free phrases over the kit, gaps of whatever length the phrase wanted,
-- heat rising until it lands on a cymbal and drops. He takes it at the next bar
-- line rather than where you flipped the switch, and hands it back the same way.
--
-- What he cannot do is bounce twice the same, and that is the price of ears: his
-- own patterns are seeded from the timeline like everything in this folder, but
-- what he remembers of you depends on when you played it. `walk.lua` is the
-- opposite bargain -- no state at all, identical every time -- and the two of them
-- sitting in one patch is a fair picture of the trade.

node.name     = "Ride"
node.category = "Generative"
node.about    = "A jazz drummer: reads the form, listens to what you play, remembers where you played it."
node.inlets   = { "energy" }
node.outlets  = { "fill", "solo" }

params.chart = TextArea("Chart").default [[
-- The blues in F that Walk starts on: paste one chart into both and they agree.
F7 | Bb7 | F7 | F7 |
Bb7 | Bb7 | F7 | D7b9 |
Gm7 | C7 | F7 D7b9 | Gm7 C7 |
]]

params.solo     = Toggle("Solo")
params.energy   = Knob("Energy").range(0, 1).default(0.5)
params.response = Knob("Response").range(0, 1).default(0.6)
                    .tip("How much of what you play reaches him. At zero he plays the form and nothing else.")
params.swing    = Knob("Swing").range(0, 1).default(0.6)
params.arc      = Knob("Arc").range(0, 1).default(0.35)
params.behind   = Knob("Laid back").range(0, 25).default(9).unit("ms")
params.feather  = Toggle("Feathered kick").default(true)

-- The kit: one line a voice, a name and the note it plays, General MIDI to start
-- with. Eight knobs would do the same job and would not travel -- a drum library
-- is a map you set once and want back next time, not eight numbers to dial again
-- on the next patch. As a block of text it can be kept in a file, pasted per
-- instrument, and read by somebody who is not looking at the plugin.
params.kit = TextArea("Kit").default [[
ride  = D#2      -- the time
bell  = F2       -- the ride's bell, for when it gets hot
hat   = G#1      -- the foot, on two and four
snare = D1
kick  = C1
crash = C#2
tom   = D2
floor = G1
]]

--------------------------------------------------------------------------------
-- The chart, read for everything except its chords.
--
-- Two arrays, one entry per bar: which section the bar belongs to, and whether it
-- is a bar of `NC`. An empty bar holds what came before it, the way a lead sheet
-- means it, so it is not a break -- only a bar that says `NC` and nothing else is.

local SECTION, SILENT = {}, {}
local nBars = 0

local MAX_BARS = 256

local function contains(text, what) return string.find(text, what, 1, true) ~= nil end

local function parse(text)
  local section, symbols, quiet = 1, 0, 0
  local truncated = false

  nBars = 0

  local function closeBar()
    if nBars >= MAX_BARS then
      truncated = true
    else
      nBars = nBars + 1
      SECTION[nBars] = section
      SILENT[nBars] = symbols > 0 and quiet == symbols
    end

    symbols, quiet = 0, 0
  end

  for line in string.gmatch(text .. "\n", "([^\n]*)\n") do
    line = string.gsub(line, "%-%-.*$", "")           -- a comment, in the language's own mark

    -- A metadata line out of a corpus file: `TimeSig = 4 4`. Bars never contain an
    -- `=`, so a line that does and holds no bar line is not one.
    if not (contains(line, "=") and not contains(line, "|")) then
      for word in string.gmatch(line, "%S+") do
        if word == "|" then
          closeBar()
        elseif string.match(word, ":$") then
          -- A section marker. Every one of them starts a new section, a repeat of
          -- `A:` included: what he does with it is lift where the sheet does, and a
          -- second A is somewhere to lift just as much as a B is.
          section = section + 1
        else
          symbols = symbols + 1

          if word == "NC" then quiet = quiet + 1 end
        end
      end
    end
  end

  if symbols > 0 then closeBar() end                  -- a last bar that forgot its bar line

  if truncated then
    log("Ride: the chart is longer than " .. MAX_BARS .. " bars; the rest is not read")
  end

  -- No chart is not an error: four-bar phrases and no sections is what a drummer
  -- does with a tune nobody wrote down.
  if nBars < 1 then
    nBars = 4

    for i = 1, nBars do SECTION[i], SILENT[i] = 1, false end
  end
end

--------------------------------------------------------------------------------
-- The kit map.
--
-- General MIDI is where it starts, and General MIDI is what most libraries answer
-- to for these eight -- but not all of them, and the difference is never where you
-- expect it. Superior Drummer 3's default map agrees with every voice below
-- *except* note 50: GM calls it a high tom and SD3 calls it a muted cymbal, so a
-- fill there chokes a crash instead of hitting a drum. Its rack toms are 48, 47 and
-- 45. Groove Agent maps per kit rather than to one scheme, so read the note off the
-- pad you want and put it in here.
--
-- A note is a name or a number: `D#2`, `Eb2` and `51` are the same line.

local KIT = {}

local GM = {
  ride = 51, bell = 53, hat = 44, snare = 38,
  kick = 36, crash = 49, tom = 50, floor = 43,
}

local LETTER = { C = 0, D = 2, E = 4, F = 5, G = 7, A = 9, B = 11 }

local function noteOf(text)
  if string.match(text, "^%d+$") then return math.floor(tonumber(text)) end

  local letter, accidentals, octave = string.match(text, "^([A-Ga-g])([#b]*)(%-?%d+)$")

  if letter == nil then return nil end

  -- Middle C is C3 and note 60, so the octave below the lowest note is -2.
  local pitch = LETTER[string.upper(letter)] + (tonumber(octave) + 2) * 12

  for i = 1, #accidentals do
    pitch = pitch + (string.sub(accidentals, i, i) == "#" and 1 or -1)
  end

  return pitch
end

local function readKit(text)
  for name, note in pairs(GM) do KIT[name] = note end

  for line in string.gmatch(text .. "\n", "([^\n]*)\n") do
    line = string.gsub(line, "%-%-.*$", "")

    local name, value = string.match(line, "^%s*(%a+)%s*=%s*(%S+)%s*$")
    local note = name ~= nil and noteOf(value) or nil

    if name == nil then
      -- A blank line, or a line that was all comment. Anything else is a typo, and
      -- a voice silently left on General MIDI is a worse way to find out.
      if string.match(line, "%S") then log("Ride: I cannot read '" .. line .. "'") end
    elseif GM[name] == nil then
      log("Ride: there is no '" .. name .. "' in the kit")
    elseif note == nil or note < 0 or note > 127 then
      log("Ride: '" .. value .. "' is not a note, so " .. name .. " stays where it was")
    else
      KIT[name] = note
    end
  end
end

--------------------------------------------------------------------------------
-- The ears.
--
-- Three numbers and one file. `pace` is a count of your onsets that decays in
-- musical time, `level` is how hard you have been playing, `lastOn` is when you
-- last played at all -- and the file is what he will still know next chorus.
--
-- Both `pace` and the file decay *lazily*: nothing sweeps them, because a sweep
-- costs a loop on the audio thread and the reader can work out for itself how
-- stale what it found is. The same trick twice, in beats and in choruses.

local pace = 0
local level = mf
local lastOn = -1e9

-- How much a moment in the form usually carries, averaged slowly over every one
-- you have played. An accent is not an amount, it is a *comparison* -- and without
-- something to compare against, a player who leans on all four beats says "figure"
-- four times a bar and the drummer hits every one of them with you.
local usual = 0

local MAX_SLOTS = 1024                                -- eighths: 128 bars of 4/4
local FADE = 0.55                                     -- what one chorus takes off a memory

local HIT, WHEN = {}, {}

for i = 0, MAX_SLOTS - 1 do HIT[i], WHEN[i] = 0, -99 end

local function beatsPerBar() return math.max(1, math.floor(bar + 0.5)) end

local function formLength() return math.max(1, nBars) * beatsPerBar() end

-- Where a moment sits in the form, in eighths. The quarter-beat lead in the
-- rounding is what makes a note played a hair early count as the beat it was
-- aimed at: the boundaries land at three-eighths and seven-eighths of a beat,
-- which is the near side of a swung "and" and the near side of the next beat.
local function slotOf(at)
  local total = formLength()

  return math.floor((at % total) * 2 + 0.25) % MAX_SLOTS, math.floor(at / total)
end

local function weightOf(slot, chorus)
  local age = chorus - WHEN[slot]

  if age < 0 or age > 6 then return 0 end

  return HIT[slot] * FADE ^ age
end

-- The keyboard is information, not something he plays: it is dropped rather than
-- passed through, because what leaves this node goes to a drum instrument. Cable
-- your playing into both -- the graph fans out, and that is the shape this node
-- expects to be in.
function on.note(n)
  local at = transport.beat + n.at
  local gap = math.max(0, at - lastOn)

  -- A count that halves every beat: eighths hold it near 3.4, quarters near 2, half
  -- notes near 1.3. Which is a busyness, and never needs a window to be counted in.
  pace = pace * 0.5 ^ math.min(gap, 8) + 1
  level = level + (n.vel - level) * 0.25
  lastOn = at

  -- The file. Simultaneous notes land in one slot and add up, so a two-handed stab
  -- is worth four of a melody note and is remembered four times as long -- which is
  -- the right sort of thing to remember, and costs no chord detection to find out.
  if transport.playing then
    local slot, chorus = slotOf(at)

    HIT[slot] = weightOf(slot, chorus) + n.vel / 96
    WHEN[slot] = chorus

    -- And what a moment usually comes to, moved a fiftieth of the way towards this
    -- one. Slow on purpose: it is the level the accents have to beat, and a level
    -- that chased the last bar would be beaten by nothing.
    usual = usual + (HIT[slot] - usual) * 0.02
  end

  return false
end

-- A stop or a relocate empties what he was hearing -- the hole after it is not your
-- phrase ending -- but not what he has learned. Those are different memories, and a
-- drummer only loses the first one.
function on.reset()
  pace, lastOn = 0, -1e9
end

--------------------------------------------------------------------------------
-- Energy arrives on the inlet as well as the knob, the way Pocket's does, so
-- Life's population or Weather's sky can conduct him too. The knob takes back over
-- when it moves.

local told

function on.signal(s)
  if s.inlet == "energy" then told = clamp(s.value, 0, 1) end
end

-- Both texts are read here, because both are read once: editing either rebuilds
-- the node, and `on.param` then fires with no name at all, the way it does after
-- any compile.
function on.param(name)
  if name == nil then
    parse(params.chart)
    readKit(params.kit)
  end

  if name == "energy" then told = nil end
end

--------------------------------------------------------------------------------
-- Who has the time. The switch is read at bar lines only -- a drummer does not
-- drop the time in the middle of a bar -- and both voices call this, so whichever
-- of them reaches the bar line first does the handing over and the other finds it
-- already done.

local soloing = false
local handover = false

local function settle()
  local want = params.solo

  if want == soloing then return end

  soloing = want
  handover = not want                                 -- he crashes his way back in
  emit.signal { outlet = "solo", value = want and 1 or 0 }
end

--------------------------------------------------------------------------------
-- How far into the set he thinks he is: nothing on the first chorus, all of it by
-- the fourth. Walk's arc, and for the same reason -- the chorus number is already
-- in every beat, so opening up over a tune costs no state.
local function grown(chorus)
  return math.min(math.max(chorus, 0), 3) / 3
end

--------------------------------------------------------------------------------
-- Time keeping.

local crashOn = -1                                    -- the beat a fill has aimed at

local function comp(s)
  local beats = math.max(1, math.floor(bar / s.grid + 0.5))
  local total = math.max(1, nBars) * beats
  local beat = math.floor(s.index)
  local pos = beat % total
  local chorus = beat // total
  local barIn = pos // beats                          -- 0-based bar of the chorus
  local i = pos % beats                               -- 0-based beat of the bar

  -- What he is hearing, worked out here rather than kept: `pace` counted your
  -- onsets and decays by itself, so how busy you are *now* is how busy you were
  -- then, faded by how long you have since been quiet.
  --
  -- Past two bars of nothing he stops listening and plays the form. That is the
  -- difference between a hole and an empty room: a hole is somewhere to answer, and
  -- an empty room is a drummer on his own, who should sound like the knobs say
  -- rather than like a man waiting for you to come back.
  local silence = math.max(0, beat * s.grid - lastOn)
  local listening = silence < 8
  local heard = listening and clamp((pace * 0.5 ^ silence - 1) / 3, 0, 1) or 0.5
  local ear = params.response

  -- One number for how much he is doing: the knob or the inlet, pulled about by
  -- what he can hear, held back on the first chorus by the arc.
  local grow = grown(chorus)
  local e = clamp((told or params.energy) + ear * (heard - 0.5) * 0.6, 0, 1)
        * (1 - params.arc * 0.6 * (1 - grow))

  -- And one for how hard: your own touch, if he is listening for it.
  local loud = listening and ear * (level - mf) * 0.45 or 0

  -- Two decisions that are not this beat's to take, drawn from the seed of the
  -- thing they belong to and settled before the beat's own dice are set: riding
  -- the bell belongs to the chorus, and taking a fill belongs to the bar -- half a
  -- fill, decided again on its second beat, is not a thing that happens.
  random.seed(chorus * 977 + 13)

  local bell = random() < e - 0.5

  random.seed((beat // beats) * 313 + 7)

  local barRoll = random()

  random.seed(beat * 149 + 5)

  local swung = s.grid * (0.5 + params.swing / 6)

  -- Late by the knob, plus a hair, and never before the grid point -- which is the
  -- engine's floor and, here, exactly where the ride wants to be anyway. Pocket had
  -- to buy room to push its hats ahead of the beat; nothing in this node does,
  -- because the ride cymbal *is* the beat and everything else is behind it.
  local function late(millis)
    return math.max(0, ms(millis) + (random.mid() * 2 - 1) * ms(2))
  end

  local function hit(pitch, at, vel, dur)
    emit.note { pitch = pitch, vel = clamp(vel + loud, 1, 127),
                dur = dur or sixteenth, at = math.max(0, at) }
  end

  ------------------------------------------------------------------------------
  -- A break: `NC` in the chart, nobody playing, and the drummer keeping the time
  -- where a drummer keeps it when he is not allowed to play -- on his foot.
  if SILENT[barIn + 1] then
    if i % 2 == 1 then hit(KIT.hat, late(0), mp) end

    return
  end

  ------------------------------------------------------------------------------
  -- What he remembers about this beat and the next one. Two slots per beat, the
  -- beat itself and its "and"; the beat after this one is looked at too, because a
  -- figure you can hear coming is one you set up rather than one you catch.
  local function remembered(atBeat, sub)
    local wrapped = atBeat >= total

    return weightOf((atBeat % total) * 2 + sub, wrapped and chorus + 1 or chorus)
  end

  local here, off = remembered(pos, 0), remembered(pos, 1)
  local coming = remembered(pos + 1, 0)

  -- Whether a memory is a *figure*, which is two questions and neither of them is
  -- "how big is it". First: is it bigger than what you usually play? An absolute
  -- threshold here was the node's one real bug -- the file accumulates, so anybody
  -- who plays steadily pushes every slot over any fixed line, and a drummer who
  -- caught all of it played kick, snare and ride together on every beat, which is
  -- the exact opposite of comping. An accent is a comparison, so it is compared.
  local function stands(w)
    return w >= 1.2 and w > usual * 1.8
  end

  -- Second: is it *the* moment in this bar? A bar has one figure in it, not four,
  -- so only the loudest thing he remembers between these bar lines is a candidate
  -- -- which also picks the right one when a bar holds several.
  local peak = 0

  for k = 0, beats * 2 - 1 do
    peak = math.max(peak, remembered(barIn * beats + k // 2, k % 2))
  end

  -- And then whether he takes it at all: the further it stands out the likelier,
  -- and Response gates the lot. A figure remembered but not taken this time round
  -- is the same figure next time round, which is how a band tightens up over a set.
  local function takes(w)
    return chance(clamp(ear * (0.4 + w / math.max(usual, 0.3) * 0.3), 0, 1))
  end

  -- Rolled once each and kept: `takes` draws, so asking it twice about the same
  -- memory is two different answers to one question.
  local onBeat = stands(here) and here >= peak and takes(here)
  local onAnd = not onBeat and stands(off) and off >= peak and takes(off)
  local catching = onBeat or onAnd

  ------------------------------------------------------------------------------
  -- The fill: the last beat or two of a phrase, taken when the dice say so -- and
  -- taken anyway if you have left a hole, which is the oldest arrangement in music
  -- and needs no cue to work.
  --
  -- A phrase is four bars, or the last bar of the form however long that is --
  -- unless the form *is* one bar, where "the last bar" is every bar, and a fill in
  -- each of them is not a phrase, it is a tic.
  local ridden = bell and KIT.bell or KIT.ride
  local phraseEnd = (barIn + 1) % 4 == 0 or (barIn == nBars - 1 and nBars > 1)
  local hole = listening and silence > 1.5 and ear > 0.2
  local from = math.max(0, beats - 2)

  local fill = phraseEnd and i >= from and (barRoll < 0.2 + e * 0.5 or hole)

  if fill then
    if i == from then emit.signal { outlet = "fill" } end

    -- Strokes across the kit at the pulse the energy asks for, rising into the bar
    -- line -- and the crash is left to the downbeat itself rather than scheduled
    -- from here, so that one voice owns every cymbal that lands on a bar line.
    local strokes = 2 + math.floor(e * 3)
    local rise = (i - from) / math.max(1, beats - from)

    for k = 0, strokes - 1 do
      local r = random()
      local voice = r < 0.45 and KIT.snare or (r < 0.75 and KIT.tom or KIT.floor)

      hit(voice, late(params.behind * 0.4) + k * s.grid / strokes,
          mf + (rise + k / strokes / 2) * (ff - mf) + random(-6, 6))
    end

    if i % 2 == 1 then hit(KIT.hat, late(1), mp) end

    crashOn = beat + 1

    return
  end

  ------------------------------------------------------------------------------
  -- The ride: a quarter on every beat, and the skip note on the "and" of two and
  -- four, which is the pattern everybody means when they say jazz drums. The skip
  -- is where the energy shows first -- it thins out before the quarters ever do.
  hit(ridden, late(0), (i == 0 and mf + 8 or mf) + random(-5, 5), eighth)

  if i % 2 == 1 then
    if chance(0.5 + e * 0.45) then
      hit(ridden, swung + late(0), mp + random(-6, 8), eighth)
    end

    -- Two and four on the foot: the one voice in the kit that never argues.
    hit(KIT.hat, late(1), mp + random(-4, 6))
  end

  ------------------------------------------------------------------------------
  -- The bar line: a cymbal where the form turns over or the section changes, and
  -- one to land a fill that has just been played. Decided before it is played,
  -- because the kick under a crash is the same kick the feathering would have
  -- played, and a drummer has only the one foot.
  local marking = false

  if i == 0 then
    local before = SECTION[(barIn - 1) % math.max(1, nBars) + 1]
    local turning = barIn == 0 or SECTION[barIn + 1] ~= before

    marking = handover or crashOn == beat or (turning and chance(0.35 + e * 0.5))
  end

  -- The feathered kick: quarter notes so quiet they are felt rather than heard,
  -- which is what a bass drum did for twenty years before anyone dropped a bomb on
  -- one. It goes as the energy comes up, and stays out of the way of anything the
  -- same foot is about to do properly.
  if params.feather and not catching and not marking and e < 0.75 then
    hit(KIT.kick, late(0), ppp + random(0, 6))
  end

  if marking then
    hit(KIT.crash, late(0), f + random(0, 12), quarter)
    hit(KIT.kick, late(0), f)
    handover = false
  end

  ------------------------------------------------------------------------------
  -- The figure he remembers: the snare on the spot it was played, the kick under
  -- it most of the time, the crash when it towers over everything else you do, and
  -- no comping around any of it -- the point of catching a hit is that it arrives
  -- alone.
  if catching then
    local at = onBeat and 0 or swung
    local weight = math.max(here, off)

    -- Caught with you, not after you: a figure the whole band hits together is the
    -- one place the laid-back knob is wrong, so this one leans on the beat.
    hit(KIT.snare, at + late(1), f + random(0, 10))

    if chance(0.75) then hit(KIT.kick, at + late(1), f + random(0, 8)) end

    if weight > math.max(3, usual * 3) then
      hit(KIT.crash, at + late(1), f + 10, quarter)
    end

    return
  end

  -- A figure a beat away is one to walk into: the snare on the "and" before it,
  -- which is a drummer telling the band he knows what is coming.
  if stands(coming) and chance(ear * 0.5) then
    hit(KIT.snare, swung + late(params.behind * 0.5), mf + random(-6, 6))

    return
  end

  ------------------------------------------------------------------------------
  -- The comping: snare mostly, kick underneath it, on the beat or on the swung
  -- "and" of it, and ghost notes in the cracks. This is the voice that answers
  -- you -- it gets busier when you do, and busier still in the hole you leave.
  local density = 0.15 + e * 0.45 + (listening and silence > 1 and ear * 0.25 or 0)

  if chance(density) then
    local at = chance(often) and swung or 0
    local hard = mf + e * 20 + random(-8, 8)

    if chance(0.7) then hit(KIT.snare, at + late(params.behind), hard) end

    if chance(0.35 + e * 0.2) then hit(KIT.kick, at + late(params.behind), hard - 6) end
  elseif chance(0.2 + e * 0.3) then
    hit(KIT.snare, swung + late(params.behind * 0.7), pp + random(0, 12))
  end
end

function part.kit()
  for s in every(quarter) do
    if s.beat_in_bar == 1 then settle() end

    if not soloing then comp(s) end
  end
end

--------------------------------------------------------------------------------
-- The solo.
--
-- Free, which here means it is the one voice in the file that is not on a grid:
-- phrases of two to nine strokes, gaps of whatever the phrase felt like, and a
-- heat that climbs until it lands on a cymbal and starts again. `every` cannot
-- express that -- a grid asks where the timeline is and plays there -- and `rest`
-- in a loop can, because a rest measures from wherever the line already is.
--
-- Nothing here reads the chart, and that is the point: he has handed the form
-- back to you along with the time.

local heat = 0.2
local phrases = 0

local function phrase()
  phrases = phrases + 1

  -- Seeded by which phrase this is rather than by the clock -- there is no grid
  -- position to seed from out here -- so an automated Solo switch still bounces
  -- the same solo twice.
  random.seed(phrases * 733 + 11)

  heat = heat + random(4, 18) / 100

  local landing = heat >= 1
  local pulses = { eighth, quarter / 3, sixteenth, quarter / 6 }
  local pulse = pulses[clamp(math.floor(1 + heat * 3) + random(-1, 1), 1, 4)]
  local strokes = random(2, 3 + math.floor(heat * 6))

  -- A phrase lives somewhere on the kit rather than all over it: it picks a home
  -- and mostly stays there, stepping to a neighbour and only now and then across.
  -- That is what makes a solo sound like it is moving around a kit instead of
  -- picking drums out of a hat, and it is one draw a phrase.
  local voices = { KIT.snare, KIT.tom, KIT.floor, KIT.kick }
  local home = random(1, 3)

  for k = 1, strokes do
    local r = random()
    local voice = r < 0.55 and home
                  or (r < 0.82 and clamp(home + (chance() and 1 or -1), 1, 4)
                      or random(1, 4))

    -- The first stroke of a phrase is the one you hear as its beginning, so it is
    -- the loudest and it is the home drum; the rest lean quiet, which is what makes
    -- the accents inside a roll audible as accents.
    emit.note {
      pitch = voices[k == 1 and home or voice],
      vel   = clamp(k == 1 and (mf + heat * 30 + random(0, 10))
                    or random.low(pp, mf + heat * 30), 1, 127),
      dur   = sixteenth,
    }

    rest(pulse * (chance(rarely) and 2 or 1))
  end

  if landing then
    emit.note { pitch = KIT.crash, vel = clamp(ff + random(0, 10), 1, 127), dur = quarter }
    emit.note { pitch = KIT.kick, vel = f, dur = eighth }

    heat = 0.15

    rest(quarter * random(1, 3))                      -- and the room after it
  else
    if chance(sometimes) then
      emit.note { pitch = KIT.hat, vel = mp, dur = sixteenth }
    end

    -- The gap after a phrase is not a multiple of the phrase's own pulse -- that
    -- would be a bar of rest in disguise. It leans short and closes further as the
    -- heat rises, which is a solo running out of patience with its own silences.
    rest(clamp(random.low(eighth, quarter * 3) * (1.2 - heat * 0.6), sixteenth, quarter * 4))
  end
end

function part.solo()
  while true do
    if soloing and params.solo then
      phrase()
    else
      -- Idling on the bar line is also how the switch is heard: he is already
      -- waiting where he is allowed to take the time.
      rest.to(bar)
      settle()

      if soloing then heat, phrases = 0.2, 0 end
    end
  end
end
