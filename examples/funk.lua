-- A funk bass over a chord chart. Everything in it is measured from the one: the
-- lowest root there is, on the bar line, played harder and closer to the grid than
-- anything around it -- and then the rest of the bar, which is mostly the hand
-- getting out of its way again.
--
-- It reads the same chart walk.lua and ride.lua read, so a lead sheet pasted into
-- all three is a rhythm section. What it does with it is the opposite of a walking
-- line. A walk composes a fresh four beats under every chord and never says the same
-- thing twice; funk **repeats**. A figure is played, and played again, and the third
-- time round the ear is no longer listening to the notes -- it is listening to the
-- hole in the middle of them.
--
-- Repetition is normally where a script reaches for state: remember the riff, play
-- it back. This one keeps none, and the whole design is the one line that makes that
-- possible -- **the figure belongs to the chord, and the variation belongs to the
-- bar**. Each beat of a bar draws its rhythm and its notes from a seed, and there are
-- two seeds it might draw from:
--
--   * the **chord's own number**, which is the same every time that chord comes
--     round, so what it plays is the same too. That is a riff, and it costs nothing
--     to remember because nothing remembers it.
--   * **this bar's number**, which has never happened before and never will again.
--
-- **Variation** is how often a beat swaps the first for the second. At zero the bar
-- comes back note for note every time its chord does; at one it is improvised from
-- scratch and no two bars are alike. Note what is *not* in the first seed: the
-- manual's "Seeding from the form" idiom multiplies the time round the form into
-- every seed, precisely so that the second chorus is not the first. Here that term is
-- deliberately left out, because a riff that changes every chorus is not a riff.
--
-- **Busyness** is how far down the list of one-beat cells a bar is allowed to look --
-- at the bottom of the knob only the first one is in reach, which is a bar with
-- nothing in it but its one -- and, at the top of it, how often the hand hammers into
-- a note from the semitone below rather than plucking it. **Ghosts** is the other half
-- of the same question: the muted sixteenths in the gaps, which are a sound rather
-- than a pitch and are what make sixteenths audible in a bar that sounds four notes.
-- **Octaves** is how often the root is answered an octave up. And **Push** is how
-- often a one arrives a sixteenth early on the bar before it, with the downbeat it
-- belongs to keeping quiet -- walk.lua's trick, at bar length.
--
-- The feel belongs to the note and not to the node. Everything drags by **Laid
-- back**, except the one, which is played at a quarter of it: the one is where the
-- band meets, and a bass that is late to it is late rather than laid back.
--
-- Meant for a slow funk -- somewhere around 70 to 95 -- where there is room between
-- the sixteenths for any of this to be heard.

node.name     = "Funk"
node.category = "Generative"
node.about    = "A funk bass over a chord chart: the one, the space after it, and the sixteenths between."
node.outlets  = { "chord", "one" }

params.chords = TextArea("Chords").default [[
-- A slow minor vamp. The four bars of home are one chord, so the figure over them is
-- four bars long and comes back whole every time round.
Cm9 | Cm9 | Cm9 | Cm9 |
Fm9 | Fm9 | Cm9 | G7#9 |
]]

params.low    = Note("Low").default("E0")
params.high   = Note("High").default("E2")
params.busy   = Knob("Busyness").range(0, 1).default(0.45)
params.ghosts = Knob("Ghosts").range(0, 1).default(0.5)
params.pops   = Knob("Octaves").range(0, 1).default(0.25)
params.vary   = Knob("Variation").range(0, 1).default(0.2)
params.push   = Knob("Push").range(0, 1).default(0.2)
params.swing  = Knob("Swing").range(0, 1).default(0.3)
params.behind = Knob("Laid back").range(0, 30).default(14).unit("ms")

--------------------------------------------------------------------------------
local chart
local lo, hi

function on.param(name)
  if name == nil then chart = progression(params.chords) end   -- the text is read once

  if name == nil or name == "low" or name == "high" then
    lo = math.floor(params.low)
    hi = math.max(math.floor(params.high), lo + 12)  -- an octave is the least this needs
  end
end

-- The keyboard is neither passed through nor listened to, for the same reason it is
-- not in walk.lua: the chart is what this follows.
on.note = drop

--------------------------------------------------------------------------------
-- Where the notes live.

-- The one is the lowest root there is. A walking line picks a register and voice-leads
-- its way into it; a funk bass does not -- it goes to the bottom of the instrument for
-- the chord and stays there, and every other note in the bar is measured from that.
local function lowest(pc) return lo + (pc - lo) % 12 end

local function inRange(pitch)
  while pitch < lo do pitch = pitch + 12 end
  while pitch > hi do pitch = pitch - 12 end

  return pitch
end

-- What the line is made of. Over a Cm7 and over a C7 a funk bassist plays very nearly
-- the same notes, so this does not ask the chord for its scale the way walk.lua does:
-- it asks for its seventh. The blues scale on the root -- root, b3, 4, b5, 5, b7 -- is
-- the whole vocabulary, minor and dominant alike, and the b5 sitting in the middle of
-- it is the note everything else bends around. A major seventh is the one chord where
-- the flat third is wrong rather than blue, and it takes the major pentatonic instead.
local BLUES = { 0, 3, 5, 6, 7, 10 }
local MAJOR = { 0, 2, 4, 7, 9 }

local function vocabulary(c)
  return (c.contains(c.root + 11) and c.contains(c.root + 4)) and MAJOR or BLUES
end

-- A degree of it, in semitones from the root, wrapping octaves the way a scale's own
-- degrees do -- negative ones included, because half of what this hand plays is under
-- the root.
local function degree(set, d)
  return (d // #set) * 12 + set[d % #set + 1]
end

-- Where a note that is not a one comes from. The root over and over; then the seventh
-- and the fifth *below* it, which is what a bass guitar has under the root and a
-- double bass mostly does not, and a good part of why a funk line sounds as though it
-- were coming from underneath; then one each of the rest.
local DEGREES = { 0, 0, 0, -1, -1, -2, 1, 2, 3, 4, 5, 6 }

--------------------------------------------------------------------------------
-- Where the notes fall.

-- One beat of the line, written the way a drum chart writes one: four sixteenths, `x`
-- struck and `.` left alone. Sparse first, because Busyness is how far down this list
-- a bar may look, and the first line has to be reachable on its own.
local CELLS = {
  "....",        -- the space, which is the other half of funk
  "x...",        -- on the beat, and out of the way again
  "..x.",        -- the "and": where the line leans when it leaves the beat alone
  "...x",        -- the "a", pushing into the beat after it
  "x.x.",
  "x..x",
  "..xx",
  ".x.x",
  "x.xx",
  "xx.x",
}

local MAX   = 64                 -- sixteenths in a bar, with room for an odd metre
local HIT   = {}                 -- 0 nothing, 1 a note, 2 a ghost, 3 a one
local PITCH = {}                 -- -1 until something decides it
local AHEAD = {}                 -- the next step carrying a struck note
local NEXT  = {}                 -- the next step carrying anything at all
local CHORD = {}
local CELL  = {}
local BASE  = {}
local EARLY = -1                 -- the step a one was played early on, if one was

for i = 1, MAX do HIT[i], PITCH[i], AHEAD[i], NEXT[i] = 0, -1, 0, 0 end
for i = 1, MAX // 4 + 1 do CELL[i], BASE[i] = CELLS[1], 0 end

-- Whether a bar's one was played on the bar before it, a sixteenth early. Both bars
-- ask this and get the same answer without telling each other anything: the one that
-- plays the note early, and the downbeat that then has to keep quiet, because a root
-- struck twice a sixteenth apart is a stumble and not a push. Rolled from the bar's
-- own number and nothing else, so nothing is remembered between the two of them.
local function anticipated(index)
  if index < 1 then return false end

  local top = index * bar

  if chart:at(top).silent or chart:at(top - sixteenth).silent then return false end

  random.seed(index * 7717 + 5)

  return random() < params.push
end

-- The whole bar, rebuilt from its own position every time any step of it asks. It is
-- the walk.lua bargain again: cheaper to work the bar out sixteen times than to carry
-- one note of it across a step, and a relocate lands mid-bar playing what that bar
-- always played.
local function build(index, top, perBar, grid)
  EARLY = -1

  for k = 1, perBar do
    HIT[k], PITCH[k] = 0, -1
    CHORD[k] = chart:at(top + (k - 1) * grid)
  end

  ------------------------------------------------------------------------------
  -- Which seed each beat of the bar draws from, which is the design and not a detail.
  -- The chord's own number gives a figure that comes back every time that chord does;
  -- this bar's number gives one that has never been played. Variation is the coin
  -- between them, and it is rolled from the bar so that the *same* beats vary each
  -- time round rather than the same ones for ever.
  --
  -- Both are built the way the manual's own seed is -- terms that each mean something,
  -- each multiplied by how many of the next thing there are, so that no two beats in a
  -- performance can land on one number by accident:
  --
  --   the chord's   which chord of the form, which bar *of that chord* -- a chord held
  --                 for four bars is one chord, and without that term a four-bar vamp
  --                 is one bar played four times -- and which beat of the bar.
  --   the bar's     which bar of the piece and which beat of it, lifted past every
  --                 number the chord seeds can reach, so the two ranges cannot meet.
  local cells = (perBar - 1) // 4 + 1
  local mine = (chart.chords + 1) * chart.bars * cells

  for b = 0, cells - 1 do
    local c = CHORD[b * 4 + 1]
    local within = math.max(0, math.floor((top % chart.beats - c.from) / bar))

    local hers = (c.index * chart.bars + within) * cells + b
    local ours = mine + index * cells + b

    -- The coin itself comes out of the bar's own stream, offset -- the idiom the rest
    -- of this file and walk.lua both use for "a different question about the same
    -- position". It is the seeds themselves that have to mean something; what is asked
    -- of them afterwards only has to be asked of a different one each time.
    random.seed(ours + 4001)

    BASE[b + 1] = random() < params.vary and ours or hers

    random.seed(BASE[b + 1])

    -- How far down the list this bar may look, and a draw that leans to the sparse end
    -- of whatever it can reach. The reach opens quickly and then slows, because the
    -- interesting half of the list is the second one: a knob that got to the double
    -- sixteenths only at the very top would spend most of its travel on cells that
    -- differ by where one note sits.
    local reach = 1 + math.floor(params.busy ^ 0.6 * (#CELLS - 1) + 0.5)

    CELL[b + 1] = CELLS[1 + math.floor(random() ^ 1.2 * reach)]
  end

  ------------------------------------------------------------------------------
  -- The ones. The bar line, and any chord arriving inside the bar, because a chord
  -- that arrives is a one wherever it lands -- and then whatever the cells say around
  -- them. A one is its own kind of event and not a loud note: it is the chord's lowest
  -- root, it is what the bar is measured from, and everything below asks for it by
  -- name rather than by asking where the bar line is.
  local pushed = anticipated(index)

  for k = 0, perBar - 1 do
    local c = CHORD[k + 1]
    local starting = k == 0 or c ~= CHORD[k]

    if c.silent then
      -- A bar nobody wrote is a bar nobody plays.
    elseif starting then
      if not (k == 0 and pushed) then
        HIT[k + 1], PITCH[k + 1] = 3, lowest(c.bass)
      end
    elseif string.sub(CELL[k // 4 + 1], k % 4 + 1, k % 4 + 1) == "x" then
      HIT[k + 1] = 1
    end
  end

  ------------------------------------------------------------------------------
  -- The other half of the push: the next bar's one, played here. It is a one like any
  -- other, and it takes the tail of the bar with it, because there is nothing left to
  -- say once you have said the next thing. It lands on the last sixteenth more often
  -- than on the "and", since the shorter the anticipation the harder it leans.
  local after = chart:at(top + bar)

  if anticipated(index + 1) and not after.silent then
    random.seed(index * 7717 + 13)

    local k = random() < 0.65 and perBar - 1 or perBar - 2

    for j = k + 1, perBar - 1 do HIT[j + 1], PITCH[j + 1] = 0, -1 end

    HIT[k + 1], PITCH[k + 1] = 3, lowest(after.bass)
    EARLY = k
  end

  ------------------------------------------------------------------------------
  -- Where the next struck note is, for every step. Two questions hang off it: whether
  -- a note is the last thing before a one, and where the ghosts want to be.
  local ahead = perBar

  for k = perBar - 1, 0, -1 do
    AHEAD[k + 1] = ahead

    if HIT[k + 1] == 1 or HIT[k + 1] == 3 then ahead = k end
  end

  ------------------------------------------------------------------------------
  -- The notes between the ones. Each is a degree of the vocabulary, except the last
  -- one before a one, which leads into it instead.
  for k = 0, perBar - 1 do
    if HIT[k + 1] == 1 then
      local c = CHORD[k + 1]
      local base = BASE[k // 4 + 1]

      -- The next one in this bar, or the next bar's if this bar has none left.
      local one = perBar

      for j = k + 1, perBar - 1 do
        if HIT[j + 1] == 3 then one = j; break end
      end

      local target = one < perBar and PITCH[one + 1]
                     or (not after.silent and lowest(after.bass) or nil)

      random.seed(base + 2003 + k)

      if target ~= nil and AHEAD[k + 1] == one and one - k <= 4 then
        -- A semitone under the note you are going to is what the hand reaches for
        -- first. The seventh under it is the other funk answer, and the fifth under
        -- it is the one that sounds like a bass player thinking a bar ahead.
        local r = random()

        PITCH[k + 1] = inRange(r < 0.45 and target - 1
                               or (r < 0.62 and target + 1
                               or (r < 0.82 and target - 2 or target - 5)))
      else
        local set = vocabulary(c)
        local d = DEGREES[1 + math.floor(random() * #DEGREES)]
        local pitch = lowest(c.root) + degree(set, d)

        -- The octave pop: the root again, up where the thumb finds it.
        if d == 0 and random() < params.pops then pitch = pitch + 12 end

        PITCH[k + 1] = inRange(pitch)
      end
    end
  end

  ------------------------------------------------------------------------------
  -- The ghosts. The hand does not stop between the notes: the string is struck muted,
  -- which is a sound rather than a pitch, and it is what makes a bar of sixteenths out
  -- of a line that sounds four of them. They gather in front of an attack -- the rake
  -- into the beat -- and thin out everywhere else. They come from the beat's own seed
  -- like the notes do, so a figure that repeats repeats whole. The one is never one of
  -- them: it is either played or left alone.
  for k = 1, perBar - 1 do
    local c = CHORD[k + 1]

    if HIT[k + 1] == 0 and not c.silent then
      random.seed(BASE[k // 4 + 1] + 5003 + k)

      local rake = AHEAD[k + 1] == k + 1

      if random() < params.ghosts * (rake and 0.85 or 0.25) then
        HIT[k + 1] = 2
        PITCH[k + 1] = AHEAD[k + 1] < perBar and PITCH[AHEAD[k + 1] + 1] or lowest(c.bass)
      end
    end
  end

  ------------------------------------------------------------------------------
  -- And now the ghosts are in, the next thing of any kind: how long a note may ring is
  -- how long the hand leaves it alone, and a muted sixteenth stops a note as surely as
  -- the next one does.
  local nextAt = perBar

  for k = perBar - 1, 0, -1 do
    NEXT[k + 1] = nextAt

    if HIT[k + 1] ~= 0 then nextAt = k end
  end
end

--------------------------------------------------------------------------------
-- One voice, one grid, and the grid is sixteenths because that is what funk counts
-- in. A bar that sounds four notes is still a bar of sixteenths with twelve of them
-- left alone, and the ghosts are what make that audible.
every(sixteenth, function(s)
  local at = s.index * s.grid
  local perBar = math.min(MAX, math.floor(bar / s.grid + 0.5))
  local index = math.floor(at / bar)
  local top = index * bar
  local k = math.min(perBar - 1, math.floor((at - top) / s.grid + 0.5))
  local pos = at % chart.beats
  local c = chart:at(at)

  build(index, top, perBar, s.grid)

  -- The one leaves on its own outlet whether or not it is played, because it is where
  -- the bar is: a node locking on to the bass wants the beat and not the note.
  if k == 0 then emit.signal { outlet = "one", value = 1 } end

  -- And the chord announces itself where it begins, so a Quantize downstream follows
  -- the changes as they go by -- the same outlet walk.lua has, for the same patch.
  -- "Where it begins" is where the chord under the playhead stops being the one that
  -- was under it a sixteenth ago, rather than where `c.from` says: a bar shared by
  -- three chords puts their spans between the beats, and it is the beat a chord is
  -- first *heard* on that a listening node wants. Plus the top of the form, so a
  -- one-chord vamp says its chord once a time round instead of never.
  local began = (k == 0 and chart:at(at - s.grid) or CHORD[k]) ~= c

  if not c.silent and (began or pos < s.grid / 2) then
    emit.signal { outlet = "chord", value = lowest(c.bass) }
  end

  local hit = HIT[k + 1]

  if hit == 0 then return end

  random.seed(math.floor(s.index) * 131 + 17)

  -- Laid back, because a bass on the click is a drum machine -- but the one is where
  -- the band meets, and it is played at a quarter of the drag the syncopations around
  -- it wear. The feel belongs to the note, not to the node.
  local drag = math.max(0, ms(params.behind) + (random.mid() * 2 - 1) * ms(3))
  local late = (k == 0 and drag * 0.25 or drag)
               + (k % 2 == 1 and params.swing * s.grid / 3 or 0)  -- the "e" and the "a" lean

  -- How long it may ring: up to the next thing this hand does, which is what makes the
  -- one long when the bar leaves it alone and short when sixteenths crowd it. Never
  -- past the chord it belongs to, and never so long that the bar stops breathing.
  local length

  if hit == 2 then
    length = s.grid * 0.25                        -- a dead string is a click, not a note
  elseif k == EARLY then
    -- A one played early is the only note in this file that reaches past the bar it is
    -- written in, and it may: the downbeat it stands in for is silent by construction,
    -- and the chord it belongs to has only just started.
    length = quarter * 0.9
  else
    length = math.min((NEXT[k + 1] - k) * s.grid * 0.8,
                      math.max(s.grid * 0.5, c.to - pos),
                      bar * 0.75)
  end

  local vel

  if hit == 2 then
    vel = ppp + random.low(0, 12)                 -- a dead string, and barely that
  elseif hit == 3 then
    vel = f + random.mid(-4, 7)                   -- a one, wherever it fell
  elseif k % 4 == 0 then
    vel = mf + random.mid(-7, 7)                  -- the other beats of the bar
  else
    vel = mp + random.mid(-9, 9)                  -- everything between them
  end

  -- The hammer-on, and the only note in this file that belongs to no step of the grid
  -- -- hung off this one with `at`, the way walk.lua hangs its triplets. A bass
  -- player very often does not pluck the note at all: the semitone under it is
  -- plucked, on the beat, and the note itself arrives under a finger a moment later.
  -- Which is why the ornament neither needs to be scheduled early nor could be: it is
  -- the *target* that is late, and the beat is where it always was.
  --
  -- It draws from the beat's own seed and not from the step's, so it is part of the
  -- figure rather than of the hand -- which is what lets Variation at zero mean the
  -- bar comes back note for note, and leaves the touch and the drag as the only two
  -- things that are never the same twice.
  local pitch = clamp(PITCH[k + 1], lo, hi)

  random.seed(BASE[k // 4 + 1] + 7907 + k)

  if hit ~= 2 and pitch - 2 >= lo and random() < params.busy * 0.25 then
    local from = pitch - (random() < 0.65 and 1 or 2)
    local under = ms(38)

    emit.note { pitch = from, vel = clamp(vel - 22, 1, 127), dur = under * 1.6, at = late }

    late = late + under
    length = math.max(s.grid * 0.3, length - under)
  end

  emit.note {
    pitch = pitch,
    vel   = clamp(vel, 1, 127),
    dur   = length,
    at    = late,
  }
end)
