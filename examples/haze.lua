-- A pad that reads a chord chart and *voices* it. An open bass a long way under
-- everything, a close-set knot of upper voices in one register, and -- the point of
-- the whole file -- every voice that can stay where it is stays there, sounding,
-- instead of being struck again. Four chords played that way are not four chords:
-- they are one thing changing shape, which is what a pad is for.
--
-- The occasion was a comparison. Asked in a chat for a pad in the style of
-- Microstoria, a model gives back a *piece of music*: a progression that resolves
-- nowhere, voicings with seconds rubbing against each other in the middle, and the
-- instruction to hold the common tones so the whole thing moves like one organism.
-- Asked for the same thing as a script, it gives back an instrument with knobs on.
-- This is the first answer written as the second: the chart carries the piece, and
-- the script is what a player does with it.
--
-- The harmony is `progression`'s -- see the manual. What is here is the voicing:
--
--   * **A knot, not a ladder.** The upper voices are counted in the chord's *own*
--     notes rather than in semitones — consecutive chord tones at the bottom of
--     **Spread**, every other one at the top. On a ninth or a six-nine, consecutive
--     chord tones are a major second apart, so the tightest setting is where the
--     beating comes from; the widest is fourths and air. Counting in semitones
--     instead gives a knot that opens out by itself on every chord that has no note
--     where the ladder wanted one, which is most of them.
--   * **Voice leading.** The knot starts on the chord tone nearest to where the chord
--     before it started its own, and is rebuilt from there — so the whole shape moves
--     by the smallest step that lands it on this chord. One step of history and no
--     state, so any beat can work out any chord's voicing without having heard the
--     one before it.
--   * **Held notes.** A note common to a run of chords is *one* note. The chord that
--     starts it owns it and gives it the length of the whole run; the chords under it
--     say nothing at all, and both work that out from the same function, which is the
--     same trick Walk plays with a pushed beat.
--
-- What is *not* here is the shape of a note, because a script cannot make one: the
-- long attack and the long release belong to the instrument this plays into, and so
-- does the wow and the bitcrushing. Set the patch up first -- three seconds in,
-- four out -- and then this is worth listening to. **Motion** is the one gesture
-- that is MIDI's to make: a slow wander on the expression controller across each
-- chord, which is a hand on a fader and nothing more.

node.name     = "Haze"
node.category = "Generative"
node.about    = "A pad that voices a chord chart and holds every note it can."
node.outlets  = { "root" }

params.chords = TextArea("Chords").default [[
-- Slowly, and none of it resolves anywhere. Lydian and sus colours, a ninth or a
-- sixth on everything, and a bass that walks by thirds rather than by fifths.
Dm9 | Bbmaj7#11 | F6/9 | Csus2/E |
]]

params.voices   = Knob("Voices").range(2, 5).step(1).default(4)
params.register = Note("Register").default("E3").tip("Where the upper voices sit")
params.spread   = Knob("Spread").range(0, 1).default(0.2).tip("Seconds, up to fourths")
params.bass     = Toggle("Open bass").default(true)
params.drift    = Knob("Drift").range(0, 150).step(5).default(45).unit("ms")
params.level    = Knob("Level").range(1, 100).step(1).default(46)
params.motion   = Knob("Motion").range(0, 100).step(5).default(25).unit("%")

--------------------------------------------------------------------------------
local chart

function on.param(name)
  if name == nil then chart = progression(params.chords) end   -- the text is read once
end

-- Neither passed through nor listened to, for the same reason the bass player does
-- not listen: what would it mean to play a chord *through* a pad? The chart is what
-- it plays.
on.note = drop

--------------------------------------------------------------------------------
-- The voicing.
--
-- Two slots for the bass and its fifth, then the upper voices, so that one array is
-- the whole chord and the hold arithmetic below does not care which is which.

local BASS_VOICES = 2
local MAX_VOICES = BASS_VOICES + 5

local A, B, SHAPE = {}, {}, {}          -- rebuilt per chord, never allocated again
local SPAN, KEEP = {}, {}

for i = 1, MAX_VOICES do A[i], B[i], SHAPE[i], SPAN[i], KEEP[i] = 0, 0, 0, 0, false end

-- The tail a moving voice leaves under the note that replaces it. Without it a
-- change is a cut; with it the two are briefly both there, which is the whole of a
-- pad crossfading into itself.
local OVERLAP = eighth

-- The bass, two octaves under the knot above it, which is what keeps the close
-- voices sounding like air rather than like mud. A slash chord's bass note goes
-- here: it is the one thing on a lead sheet written for whoever plays the bottom.
local function bassOf(c, out)
  local root = params.register - 2 * octave

  root = root + (c.bass - root) % 12

  out[1] = root
  out[2] = c.contains(root + fifth) and root + fifth or root + octave
end

-- Which of the chord's own notes a pitch is nearest, counted from its root. `c[d]`
-- climbs; this is the walk back down it, which neither a chord nor a scale offers yet.
local function degreeNear(c, pitch)
  local d = ((math.floor(pitch) - c.root) // 12) * c.size

  while c[d] < pitch do d = d + 1 end

  return (c[d] - pitch > pitch - c[d - 1]) and d - 1 or d
end

-- The upper voices, counted from a note of the chord the caller picks: each one so
-- many of the chord's *own* notes above the bottom of the knot, and not so many
-- semitones. That is what makes Spread mean the same thing on every chord --
-- consecutive chord tones at the bottom of the knob, which on a ninth or a six-nine
-- is a major second and the beating that goes with it, and every other chord tone at
-- the top, which is fourths and air.
local function stack(c, out, n, base)
  bassOf(c, out)

  for i = BASS_VOICES + 1, n do
    out[i] = c[base + math.floor((i - BASS_VOICES - 1) * (1 + params.spread) + 0.5)]
  end
end

-- What a chord plays on its own, asking nothing about what came before: the knot
-- starting on the chord tone nearest the register.
local function shapeOf(c, out, n)
  stack(c, out, n, degreeNear(c, params.register))
end

-- And what it actually plays: the same knot, started on the chord tone nearest to
-- where the chord before it began its own. That is voice leading, and it is one step
-- of history and not two -- the chord before works its shape out from nothing, the
-- same way, so this can be asked about any chord at any time without a note of it
-- being remembered. It keeps the texture as well as the register: the voices move by
-- the smallest step that lands the whole knot on this chord.
local function voicing(c, out, n)
  local before = c.previous

  if before.silent then
    shapeOf(c, out, n)
    return
  end

  shapeOf(before, SHAPE, n)
  stack(c, out, n, degreeNear(c, SHAPE[BASS_VOICES + 1]))
end

--------------------------------------------------------------------------------
-- Holding.
--
-- A note common to a run of chords is one note, and exactly one chord in the run
-- strikes it. Which one is decided the same way from both ends: the chord before
-- puts that voice somewhere else, or the form has come round -- because the top of
-- the form is where a pad re-articulates, and because a voice that never moves at
-- all would otherwise be a note nobody ever plays.

local function struckHere(c, i, n, pitch)
  if c.index == 1 or c.previous.silent then return true end

  voicing(c.previous, B, n)

  return B[i] ~= pitch
end

-- How long each voice goes on: this chord, plus every chord after it that puts the
-- same voice on the same note, up to the end of the form.
local function spansOf(c, out, n)
  for i = 1, n do
    SPAN[i], KEEP[i] = c.beats, true
  end

  local ahead = c.next

  for _ = 1, chart.chords - 1 do
    if ahead.silent or ahead.index == 1 then break end

    voicing(ahead, B, n)

    local any = false

    for i = 1, n do
      if KEEP[i] then
        if B[i] == out[i] then
          SPAN[i], any = SPAN[i] + ahead.beats, true
        else
          KEEP[i] = false
        end
      end
    end

    if not any then break end

    ahead = ahead.next
  end
end

--------------------------------------------------------------------------------
-- One voice, on the host's own beat -- `every` is handed a function rather than a
-- note value, because a chord change lands on a beat of the bar and in 6/8 that is
-- not a quarter. Then all but one beat in four does nothing: what this node plays
-- is chord changes, and the grid is only how it notices one.

every(function() return bar / math.max(1, transport.sig_num) end, function(s)
  local at = s.index * s.grid
  local c = chart:at(at)

  if c.silent then return end
  if math.floor((at % chart.beats) / s.grid + 0.5) ~= math.floor(c.from / s.grid + 0.5) then
    return
  end

  local n = BASS_VOICES + math.floor(params.voices)
  local cycle = chart:cycle(at)

  voicing(c, A, n)
  spansOf(c, A, n)

  emit.signal { outlet = "root", value = c.root }

  -- Something downstream can follow the changes without hearing the pad at all --
  -- a Quantize with its root cabled from here plays in the right harmony over it.

  for i = (params.bass and 1 or BASS_VOICES + 1), n do
    -- This chord on this time round (see "Seeding from the form" in the manual),
    -- and then the voice. Seeded before it draws, always: a voice skipped because it
    -- is already sounding must not shift the dice for the voices after it.
    random.seed((cycle * chart.chords + c.index) * 17 + i)

    local spread = ms(params.drift)
    local when = spread * (i - 1) / math.max(1, n - 1) + random.mid(0, spread * 0.3)
    local level = clamp(params.level + random.mid(-6, 6), 1, 127)

    if struckHere(c, i, n, A[i]) then
      -- A run longer than the engine will hold a note for is cut to what it will:
      -- the voice drops out and comes back at the next change, which is a thinner
      -- pad rather than a stuck note.
      emit.note {
        pitch = A[i],
        dur   = math.min(SPAN[i] + OVERLAP, lookahead),
        vel   = level,
        at    = when,
      }
    end
  end

  -- The one gesture MIDI has for a pad: a slow wander around the middle of the
  -- expression controller, a new destination per chord. `from` is left out, so each
  -- ramp sets off from wherever the one before it got to.
  if params.motion > 0 then
    random.seed(cycle * chart.chords + c.index)

    local middle = 64                               -- of a controller's 0..127
    local reach = middle * params.motion / 100

    ramp.cc {
      number = expression,
      to     = clamp(middle + random.mid(-reach, reach), 0, 127),
      over   = c.beats,
      curve  = "ease",
    }
  end
end)
