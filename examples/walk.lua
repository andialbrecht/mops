-- A walking bass over a chord chart you type in. Four to the bar, a chord tone
-- under the strong ones, and a chromatic step into every change -- which is most
-- of what a jazz bassist does for a living, and all of what makes a set of
-- changes audible without anybody playing them.
--
-- The chart is a `progression`, so the notation, the suffixes and the arithmetic
-- that shares a bar's beats between the chords in it all belong to the language
-- rather than to this file -- see the manual. What it leaves here is the bass
-- player: `chart:at(beat)` says which chord is sounding and for how long, and
-- everything below is what a bassist does with that.
--
-- The other controls are the brief: the range the line walks in, how busy it is,
-- and the feel. There is no key and no scale knob, because the chart carries
-- both -- every chord brings its own scale, which is what lets one line be right
-- over a ii-V-I and over the tritone substitution of it.
--
-- **Feel** is what the bass is doing rather than what it is playing over. *Walk*
-- is four to the bar. *Two* is halves, root and fifth, with a walk-up into the
-- change. *Two, then four* plays the first chorus in two and the rest in four,
-- which is what a rhythm section does with a head and then some solos -- and it
-- needs no switch, because the chorus number is already in every seed. *Bossa* is
-- the two-feel with its second note leaning onto the "and" of two.
--
-- **Push** is how often a change arrives an eighth early, and **Arc** is how much
-- of the first chorus the bass holds back: quieter, lower, plainer, opening up by
-- the fourth time round. Both are things a player does over a whole tune, and both
-- are free here for the same reason -- where a beat sits in the form is a number
-- this script already has.
--
-- The line is a *function of the timeline*, not of what it played last: every
-- beat is worked out from where that beat falls in the form, so the same bar
-- plays the same line on the second bounce, and a relocate lands mid-phrase
-- playing what that phrase always played. Nothing survives a step but the chart.

node.name     = "Walk"
node.category = "Generative"
node.about    = "A jazz walking bass over a chord chart, in lead-sheet notation."
node.outlets  = { "chord" }

params.chords = TextArea("Chords").default [[
-- A twelve-bar blues in F.
F7 | Bb7 | F7 | F7 |
Bb7 | Bb7 | F7 | D7b9 |
Gm7 | C7 | F7 D7b9 | Gm7 C7 |
]]

params.feel   = Choice("Feel").options("Walk", "Two", "Two, then four", "Bossa")
params.low    = Note("Low").default("E0")
params.high   = Note("High").default("G2")
params.busy   = Knob("Busyness").range(0, 1).default(0.35)
params.push   = Knob("Push").range(0, 1).default(0.3)
params.arc    = Knob("Arc").range(0, 1).default(0.35)
params.swing  = Knob("Swing").range(0, 1).default(0.6)
params.behind = Knob("Laid back").range(0, 25).default(8).unit("ms")

--------------------------------------------------------------------------------
-- The chart is read by the language and not by this script: `progression` parses
-- the symbols, shares each bar's beats between the chords written in it, holds a
-- chord written again rather than counting it twice, and hands back the chord
-- covering a beat with the scale to walk through on the way to the next one. What
-- is left in this file is the bass player.
--
-- Which is the whole reason the Scale knob is gone: over a ii-V-I the three chords
-- want dorian, mixolydian and ionian, and a single scale for all three can only be
-- right about the ii. Every chord brings its own.

local chart
local lo, hi, centre

function on.param(name)
  if name == nil then chart = progression(params.chords) end   -- the text is read once

  if name == nil or name == "low" or name == "high" then
    lo = math.floor(params.low)
    hi = math.max(math.floor(params.high), lo + 12) -- a bassist needs an octave to walk in
    centre = (lo + hi) / 2
  end
end

-- The keyboard is neither passed through nor listened to: what would it mean to
-- play along *through* the bass player? The chart is what it follows.
on.note = drop


--------------------------------------------------------------------------------
-- The line.

local LINE = {}                     -- the current span's beats, rebuilt every step
local MAX_SPAN = 32

for i = 1, MAX_SPAN do LINE[i] = 0 end

-- The pitch of a pitch class nearest some other pitch, and inside the range:
-- start at the lowest one that fits and climb while climbing helps.
local function place(pc, near)
  local pitch = lo + (pc - lo) % 12

  while pitch + 12 <= hi and math.abs(pitch + 12 - near) < math.abs(pitch - near) do
    pitch = pitch + 12
  end

  return pitch
end

-- The anchors. Beat one of a chord is its root -- or the note under the slash,
-- which is the one thing on a lead sheet written *for* the bass player -- and
-- *which* root, of the two or three in the range, is the one decision the line
-- cannot take from the beat alone without wandering an octave every bar.
--
-- So: a chord's own register is a seeded choice around the middle of the range,
-- low most of the time, a fifth higher when the dice say take this one up. Then
-- the anchor actually played is that root placed nearest to *the chord before
-- it*, which is voice leading, and which is one step of history and not two.
-- One step keeps the joins smooth; more would make every beat depend on the
-- whole chorus behind it, and this script's whole trick is that none of them do.
-- How far into the set the bass thinks it is: nothing for the first chorus, all of it
-- by the fourth. A rhythm section opens up as a tune goes on, and the chord's number
-- since the start already says which chorus this is -- so the arc costs one division
-- and no state at all.
local function grown(cycle)
  return math.min(math.max(cycle, 0), 3) / 3
end

local function register(ci, pitch)
  random.seed(ci * 101 + 3)

  -- Later choruses sit higher: the same seeded choice, weighted by the arc.
  local up = 0.25 + params.arc * grown(ci // math.max(chart.chords, 1)) * 0.35

  return place(pitch, centre + (random() < up and 5 or -4))
end

local function anchor(ci, c, before)
  -- A silence before this chord leaves nothing to be led from, so the middle of the
  -- range stands in for it.
  return place(c.bass, before.silent and centre or register(ci - 1, before.bass))
end

-- The nearest note of a chord or of a scale -- both answer `snap`, so the walk does
-- not care which of the two it is being held to on a given beat.
local function nearest(notes, want)
  return notes.snap(math.floor(want + 0.5))
end

-- A step of a chord or a scale in one direction. `snap` only knows "nearest", so the
-- walk up and the walk down are spelled out here.
local function stepIn(notes, pitch, dir)
  for i = 1, 12 do
    if notes.contains(pitch + i * dir) then return pitch + i * dir end
  end

  return pitch + dir
end

-- The last beat before a change, which is the beat everyone hears. Four ways in,
-- and the semitone below is the one every bass player reaches for first.
local function approachTo(target, from, scale, ci)
  random.seed(ci * 311 + 29)

  local r = random()
  local into

  if r < 0.44 then
    into = target - 1                                 -- a semitone under it
  elseif r < 0.62 then
    into = target + 1                                 -- and over it
  elseif r < 0.82 then                                -- the fifth of where you are going:
    into = math.abs(target - 5 - from) <= math.abs(target + 7 - from)
           and target - 5 or target + 7               -- its own V, resolving by a fourth
  else
    into = stepIn(scale, target, r < 0.91 and -1 or 1)   -- a step of the scale
  end

  if into < lo or into > hi then into = into < lo and target + 1 or target - 1 end

  return into
end

-- The line over one chord: the anchor, the approach into the next chord, and a
-- straight line between the two, snapped to what the beat can take. Aiming at the
-- next anchor from the first beat is the difference between a bass line and a
-- scale exercise -- the walk is *going* somewhere and arrives on time.
--
-- Every derivation seeds first and draws afterwards. That is the discipline the
-- whole file rests on: reading the same beat twice, in any order, from any
-- playhead position, gives the same note.
local function build(ci, c, len, a, target, silent)
  local chord, scale = c, c.scale

  LINE[1] = a

  if len == 1 then return end

  -- Nothing to approach when the next chord is a silence: the last beat is then the
  -- fifth of this one, and the line simply stops afterwards.
  random.seed(ci * 311 + 29)

  local last = silent and nearest(chord, a + (random() < 0.5 and 5 or -5))
               or approachTo(target, a, scale, ci)
  local dir = last >= a and 1 or -1

  -- The bow. A straight line from the anchor to the approach is the shortest way
  -- there and, over two bars of one chord whose two ends are the same note, no way
  -- at all: the walk would rock between two pitches for eight beats. So the line is
  -- bent off the straight, by a seeded amount and to a seeded side -- and by more
  -- the less the two ends give it to do. It is the arch a bassist puts in a long
  -- chord without thinking about it, and it disappears by itself on a chord that
  -- already has somewhere to be.
  random.seed(ci * 577 + 13)

  local slack = math.max(0, math.min(len, 8) - math.abs(last - a))
  local bow = (random() < 0.5 and -1 or 1) * slack * (0.5 + random() * 0.5)

  for k = 2, len - 1 do
    random.seed(ci * 1013 + k)

    local t = (k - 1) / (len - 1)
    local ideal = clamp(a + (last - a) * t + bow * math.sin(math.pi * t), lo + 1, hi - 1)
    local pitch

    if k % 2 == 1 then
      -- A strong beat is a chord tone, and now and then the bassist skips on to the
      -- next one along instead of taking the nearest: still the chord, less of a
      -- staircase. Not if it would open a gap wider than a fifth, though -- a
      -- walking line that leaps twice running has stopped walking.
      pitch = nearest(chord, ideal)

      local skipped = nearest(chord, pitch + dir * 3)

      if random() < params.busy * 0.3 and math.abs(skipped - LINE[k - 1]) <= 7 then
        pitch = skipped
      end
    elseif random() < params.busy * 0.25 then
      pitch = math.floor(ideal + 0.5)     -- a weak beat may leave the scale entirely
    else
      pitch = nearest(scale, ideal)
    end

    if pitch == LINE[k - 1] then pitch = stepIn(scale, pitch, dir) end

    LINE[k] = math.floor(clamp(pitch, lo, hi) + 0.5)
  end

  -- The approach is decided before the walk that leads to it, so it is the one
  -- place two beats can come out the same pitch. A bassist would step off the note
  -- first -- or, with only two beats to the chord and the beat before it being the
  -- anchor, would come at the change from the other side instead.
  if LINE[len - 1] == last then
    if len == 2 then
      last = (target - 1 == a) and target + 1 or target - 1

      if last < lo or last > hi then last = target + (last < lo and 1 or -1) end
    else
      -- Off the note the way the walk came, unless the beat before it is already
      -- there -- then over the top of it instead, which is a bassist overshooting
      -- and coming back rather than one saying the same thing twice.
      local off = clamp(stepIn(scale, last, -dir), lo, hi)

      if len > 2 and off == LINE[len - 2] then off = clamp(stepIn(scale, last, dir), lo, hi) end

      LINE[len - 1] = off
    end
  end

  LINE[len] = last
end

-- Whether the change is pushed into the beat `at`: played an eighth early, on the beat
-- before it, the way a bassist leans on a change to make it arrive. Rolled from that
-- beat's own number and nothing else, so the two beats that have to agree can each work
-- it out alone -- the one that plays the note early, and the downbeat that then has to
-- keep quiet, because a root played twice a quaver apart is a stumble and not a push.
-- Nothing is remembered between them. It is the smallest thing in this file and the
-- clearest argument for the way the rest of it is built.
local function pushedInto(at)
  random.seed(at * 7717 + 5)
  return random() < params.push
end

-- The second attack of a two-feel: the fifth over the root, nine times in ten. That
-- interval is what makes a two-feel sound like one rather than like a walk with holes
-- in it; the octave and the third are the tenth time.
local function secondOf(a, chord, beat)
  random.seed(beat * 199 + 11)

  local fifth = a + 7 <= hi and a + 7 or a - 5
  local r = random()
  local want = r < 0.7 and fifth or (r < 0.85 and a + 12 or a + 4)

  if want > hi then want = want - 12 end
  if want < lo then want = want + 12 end

  local note = nearest(chord, want)

  -- An octave with no room for it folds back onto the root, and root-root is not a
  -- two-feel -- it is the same note twice. The fifth is what it wanted anyway.
  return clamp(note == a and nearest(chord, fifth) or note, lo, hi)
end

--------------------------------------------------------------------------------
-- One voice, one grid, and the grid is quarters because that is what walking is:
-- the halves of a two-feel are quarters that do not sound, the eighths and the
-- triplets are ornaments hung off one with `at`, and none of it is a second grid
-- the bass is also playing on.
every(quarter, function(s)
  local at = s.index * s.grid                       -- where this step is, in beats
  local beat = math.floor(s.index)
  local total = chart.beats
  local pos = at % total
  local cycle = chart:cycle(at)

  -- The chord this beat belongs to. A chord written again is the notation saying
  -- "hold it", and the progression has already held it, so what comes back is the
  -- whole span and not each bar of it in turn. A span longer than MAX_SPAN beats is
  -- cut into lengths of it, so that where the walk starts never depends on which of
  -- its beats asked.
  local c = chart:at(at)

  if c.silent then return end                       -- NC: this beat is silence

  local step = math.floor((pos - c.from) / s.grid + 0.5)
  local steps = math.floor((c.to - c.from) / s.grid + 0.5)
  local chunk = step // MAX_SPAN
  local from = chunk * MAX_SPAN

  local len = math.min(MAX_SPAN, steps - from)
  local k = step - from
  local more = steps - from > len                   -- a pedal too long to walk in one go

  -- Which chord the walk is heading for, and which one it came from. Both wrap with
  -- the form, so a line played over the last bar leads into the first one.
  local after, prev = c.next, c.previous

  -- This chord on this time round, which is the number everything below seeds from --
  -- the form's own way of saying where in the piece we are. See "Seeding from the form"
  -- in the manual for why it is three terms and what a wrong one costs.
  local ci = cycle * chart.chords + c.index
  local a = anchor(ci, c, prev)

  -- The next chord's anchor, worked out here exactly as that chord will work it out
  -- for itself when the playhead reaches it -- which is what lets the approach note
  -- be a semitone under a note nobody has played yet. Counting the chord's number
  -- the same way matters at the end of the form, where the chord after this one
  -- belongs to the next time round. A span cut into lengths keeps walking to its own
  -- anchor, because the next length is the same chord.
  -- A silence has no root to aim at, and asking one for a bass note is an error
  -- rather than a number that means nothing -- so nothing is aimed at here either,
  -- and `build` walks the chord out to its own fifth instead.
  local round = c.to >= total and cycle + 1 or cycle
  local target = (more or after.silent) and a
                 or anchor(round * chart.chords + after.index, after, c)

  build(ci, c, len, a, target, after.silent)

  local pitch = LINE[k + 1]
  local nxt = k + 1 < len and LINE[k + 2] or (after.silent and pitch or target)

  if k == 0 then emit.signal { outlet = "chord", value = pitch } end

  --------------------------------------------------------------------------------
  -- What this beat is, before anything about what it plays.
  local grow = grown(cycle)
  local feel = params.feel
  local bossa = feel == "Bossa"

  -- The head of a tune is played in two and the solos in four, which is a decision
  -- about the chorus and therefore one this script can make for itself.
  local walking = feel == "Walk" or (feel == "Two, then four" and cycle > 0)

  -- Busyness is what the arc moves: the first chorus of a set is not the third, and
  -- the difference is mostly how much the bass is doing.
  local busy = params.busy * (1 - params.arc * 0.7 * (1 - grow))

  local into = s.beat_in_bar - 1                    -- where the beat sits in its bar
  local head = k == 0 and chunk == 0                -- the beat a chord arrives on
  local tail = k == len - 1 and not more            -- the last beat before the next one
  local coming = not after.silent

  -- Two beats, one decision, nothing kept between them: this one may have been played
  -- an eighth ago, and this one may play the next.
  local silenced = head and beat > 0 and not prev.silent and pushedInto(beat)
  local pushing = tail and coming and pushedInto(beat + 1)

  random.seed(beat * 131 + 17)

  -- Behind the beat, always, by a hair more or less. A bass that plays *on* the
  -- click is a sequencer; the whole feel of a rhythm section is the two or three
  -- hundredths of a second the bass and the drummer disagree by. Nothing here needs
  -- Pocket's lead-time trick, because late is the direction we want.
  --
  -- The hair is a bell rather than a coin: a player is *usually* where they meant to
  -- be, and `random.mid` is that shape in one call.
  local late = math.max(0, ms(params.behind) + (random.mid() * 2 - 1) * ms(3))

  -- One and three carry the bar, two and four carry the swing, and every chorus is a
  -- shade stronger than the one before it.
  local vel = mf + (s.beat_in_bar == 1 and 7 or (s.beat_in_bar % 2 == 0 and 4 or 0))
              + math.floor(grow * params.arc * 6) + random.mid(-5, 5)

  -- Even a walking line breathes -- around the flurries rather than instead of
  -- them, so the hole comes with the busyness that earns it. At zero it is four to
  -- the bar and nothing else, which is what that end of the knob promises.
  local hole = walking and k > 0 and random() < busy * 0.06

  -- The two ornaments, rolled for before anything is emitted, because whether one
  -- is coming decides how long the beat itself may sound. A pushed change is an
  -- ornament of its own and does not want a second one on the same beat.
  local room = math.abs(nxt - pitch)
  local dir = nxt >= pitch and -1 or 1
  local pickup = walking and not pushing and room > 0 and random() < busy * 0.5
  local triplets = walking and not pushing and room >= 4
                   and random() < math.max(0, busy - 0.55) * 1.2

  -- The "and" of this beat: swung, except in a bossa, where the eighths are straight
  -- and leaning on them is the whole point.
  local andOf = s.grid * (bossa and 0.5 or (0.5 + params.swing / 6))

  -- How long a note may ring before the chord under it is somebody else's. A half
  -- note in two is a half note until the chord changes under it.
  local ringing = (len - k) * s.grid * 0.95

  local function play(note, at, dur, level)
    emit.note {
      pitch = clamp(note, lo, hi),
      vel   = clamp(level or vel, 1, 127),
      dur   = math.min(dur, ringing),
      at    = late + at,
    }
  end

  if silenced then
    -- The downbeat was played an eighth ago, on the beat before this one.
  elseif bossa then
    -- Root on the bar line, fifth pushed onto the "and" of two, and nothing else:
    -- the bass half of a bossa is a two-feel whose second note leans forward.
    if head or into == 0 then
      play(a, 0, s.grid * 1.4)
    elseif into == 1 then
      play(secondOf(a, c, beat), andOf, s.grid * 1.4)
    end
  elseif not walking then
    -- In two: the root on every bar line and where a chord arrives, the fifth half a
    -- bar later, and -- when there is a change to walk into and the dice agree -- the
    -- approach note on the beat before it, which is how a two-feel says the next bar
    -- is coming without leaving the feel to do it.
    if head or into == 0 then
      play(a, 0, s.grid * 1.8, vel - 3)
    elseif into % 2 == 0 then
      play(secondOf(a, c, beat), 0, s.grid * 1.8, vel - 3)
    elseif tail and coming and random() < 0.35 + busy * 0.4 then
      play(LINE[len], 0, s.grid * 0.9, vel - 6)
    end
  elseif not hole then
    play(pitch, 0, triplets and s.grid * 0.3 or (pickup and s.grid * 0.55 or s.grid * 0.9))
  end

  -- The push: the next chord's first note, an eighth early, and the downbeat it
  -- belongs to knows to keep quiet -- see pushedInto.
  if pushing then
    play(target, andOf, s.grid * 1.1, vel + 4)
  end

  -- The swung eighth: a lead-in, so it is a semitone the near side of wherever the
  -- line is going next. With no room for one -- the next note is already a semitone
  -- away -- it becomes a quiet anticipation of that note instead, which is the same
  -- gesture with the string not quite pressed down.
  --
  -- No ornament ever repeats the beat's own pitch. That began as a way around an
  -- old same-pitch scheduling collision and outlived it: a lead-in that lands on the
  -- note it leads to is a dead ornament, and aiming a semitone the near side of the
  -- next beat is the better gesture. The engine no longer minds
  -- either way; the rule stays because the music is better for it.
  --
  -- Both ornaments also step *inwards*, from the next beat back towards this one, so
  -- every pitch they can produce lies between two notes already inside the range:
  -- nothing here needs clamping either.
  if triplets then
    -- The double chromatic approach, two triplet eighths of it, which is the most
    -- bebop thing in the file.
    play(nxt + 2 * dir, s.grid / 3, s.grid / 4, mp)
    play(nxt + dir, s.grid * 2 / 3, s.grid / 4, mp + 6)
  elseif pickup then
    local pick = nxt + dir
    local ghost = pick == pitch

    play(ghost and nxt or pick, andOf, s.grid * 0.3,
         ghost and pp + random.low(0, 8) or mp + random.mid(-6, 6))
  end
end)
