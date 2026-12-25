#include "ScriptPrelude.h"

namespace mops
{

const char* const scriptPreludeSource =
R"lua(--==============================================================================
-- Note values. One unit everywhere: beats, where a quarter note is 1.

whole         = 4.0
half          = 2.0
quarter       = 1.0
eighth        = 0.5
sixteenth     = 0.25
thirty_second = 0.125

-- Follows the host's time signature, so it is refreshed once per block.
bar = 4.0

--==============================================================================
-- The names that are numbers. Nothing here has to be converted, because there is
-- nothing to convert: `fifth` is 7 and arithmetic on it is arithmetic on 7.

min2, maj2, min3, maj3            = 1, 2, 3, 4
fourth, tritone, fifth            = 5, 6, 7
min6, maj6, min7, maj7, octave    = 8, 9, 10, 11, 12

ppp, pp, p, mp, mf, f, ff, fff    = 16, 32, 48, 64, 80, 96, 112, 127

modwheel, breath, foot            = 1, 2, 4
volume, balance, pan, expression  = 7, 8, 10, 11
sustain, portamento, sostenuto    = 64, 65, 66
soft_pedal, legato                = 67, 68

-- Channel parameters use 0 for "every channel".
all = 0

-- Odds, on the same terms as the velocities: `sometimes` is 0.3 and nothing has to
-- be converted, so `often * params.busy` and `sometimes / 2` are odds too.
rarely, sometimes, often          = 0.1, 0.3, 0.7

--==============================================================================
-- "Do it this often." The draw is the node's one seeded sequence like every other,
-- so a bounce decides the same way twice.

function chance(odds)
  if odds == nil then odds = 0.5 end

  if type(odds) ~= "number" then
    error("chance() wants odds between 0 and 1, e.g. chance(sometimes)", 2)
  end

  -- Percent is the mistake to expect, and chance(70) would otherwise be a silent
  -- "always" rather than an error.
  if odds < 0 or odds > 1 then
    error("odds are between 0 and 1, not " .. odds .. ": chance(0.7), not chance(70)", 2)
  end

  return random() < odds
end

--==============================================================================
-- Both `s.snap(61)` and `s:snap(61)` reach the body with the value in the same place:
-- confusing `.` and `:` is the most common mistake a newcomer to Lua makes, and it
-- is not one this API is going to punish.
local function one_argument(a, b)
  if b ~= nil then return b end
  return a
end

--==============================================================================
-- A value that moves rather than jumps. Two draws from `random` are strangers; a
-- wander steps from where it already stands, so what comes out are neighbours -- a
-- line that walks its range, a knob that drifts across it.
--
-- It is declared rather than drawn out of the air, because the movement is the state,
-- and one wander shared is one wander broken: two voices drawing on the same one
-- would each see the other's steps as gaps in their own. One per thing that moves,
-- declared where that thing lives.
--
--   local drift = wander(-20, 20)        -- the ranges random() takes, in whole numbers
--   local slow  = wander().step(0.02)    -- 0 to 1, a fiftieth of it at a time
--
-- The steps come out of the node's one seeded sequence like every other draw, so a
-- bounce walks the same way twice.

-- A number now, or a function to ask later. A range that follows a knob is the reason
-- a function is taken at all, and `params` cannot be read at the top level, which is
-- where a wander is usually declared.
local function wander_edge(v, what)
  local t = type(v)

  if t ~= "number" and t ~= "function" then
    error("wander() wants " .. what .. " to be a number, or a function returning one", 3)
  end

  return v
end

local function wander_asked(v, what)
  if type(v) == "function" then
    v = v()

    if type(v) ~= "number" then
      error("the function a wander was given for " .. what .. " has to return a number", 3)
    end
  end

  return v
end

local function wander_whole(v) return math.floor(v + 0.5) end

-- Turned back at the ends rather than held against them: a walk that clamps piles up
-- on an edge and stays there, which is a wander that has stopped wandering. Folded by
-- arithmetic rather than in a loop, so a range that shrank under it -- which a knob
-- can do between two steps -- costs what a range that held still costs.
local function wander_fold(v, lo, span)
  local into = (v - lo) % (2 * span)

  if into > span then into = 2 * span - into end

  return lo + into
end

local function wander_next(w)
  local lo = wander_asked(w.lo, "its low end")
  local hi = wander_asked(w.hi, "its high end")

  if w.whole then lo, hi = wander_whole(lo), wander_whole(hi) end

  -- A range of one is that one, the way random(4, 4) is 4.
  if hi <= lo then
    w.last = lo
    return lo
  end

  local span = hi - lo
  local far = span / 8

  if w.distance ~= nil then
    far = wander_asked(w.distance, "its step")

    if far < 0 then
      error("a wander steps by a distance, and " .. far .. " is not one", 2)
    end
  elseif w.whole and far < 1 then
    -- Whole numbers move by at least one, or a default over a narrow range would
    -- round to standing still.
    far = 1
  end

  -- Where it stands before anything has asked: the middle, so the first step can go
  -- either way. Not a draw of its own -- a wander that began somewhere random would
  -- move the node's sequence along just by existing, and where the other voices land
  -- is no business of a declaration.
  local at = w.at or lo + span / 2

  w.at = wander_fold(at + (random() * 2 - 1) * far, lo, span)
  w.last = w.whole and wander_whole(w.at) or w.at

  return w.last
end

local function wander_shown(v)
  if type(v) ~= "number" then return "?" end             -- an end that is still a function
  if math.type(v) == "integer" then return tostring(v) end

  return string.format("%.3f", v)
end

local wander_meta = {
  __call = wander_next,

  -- What `log(w)` says: where it stands and what it is walking in, which are the two
  -- things somebody watching a walk is watching for.
  __tostring = function(w)
    local range = wander_shown(w.lo) .. " to " .. wander_shown(w.hi)

    if w.last == nil then return "wander of " .. range .. ", not stepped yet" end

    return "wander " .. wander_shown(w.last) .. " of " .. range
  end,
}

function wander(a, b, extra)
  local w = setmetatable({ whole = true }, wander_meta)

  -- A third number is how far it steps, which random() has no equivalent of and so is
  -- the shape somebody guesses. Said rather than quietly ignored.
  if extra ~= nil then
    error("a wander is told how far it steps with .step(x): wander(0, 9).step(2)", 2)
  end

  if a == nil then
    w.lo, w.hi, w.whole = 0, 1, false
  elseif b == nil then
    w.lo, w.hi = 1, wander_edge(a, "its top")
  else
    w.lo, w.hi = wander_edge(a, "its low end"), wander_edge(b, "its high end")
  end

  -- How far one step may take it -- `step` is the word a Knob already uses for the
  -- same idea. Left unsaid it is an eighth of the range, which is a walk that crosses
  -- its range in a phrase rather than in a bar or in a piece.
  w.step = function(x, y)
    local v = wander_edge(one_argument(x, y), "its step")

    if type(v) == "number" and v < 0 then
      error("a wander steps by a distance, and " .. v .. " is not one", 2)
    end

    w.distance = v
    return w
  end

  return w
end

--==============================================================================
function clamp(v, lo, hi)
  if v < lo then return lo end
  if v > hi then return hi end
  return v
end

-- Assigned to a callback slot rather than called: `on.other = pass` reads as the
-- one line of intent it is, where `function on.other() end` reads as a mistake.
function pass() end
function drop() return false end

--==============================================================================
-- Scales. Indexed by degree; the octave wrapping is the scale's job, which is the
-- whole reason for having the object rather than a list of semitones.

local scale_steps = {
  major            = { 0, 2, 4, 5, 7, 9, 11 },
  minor            = { 0, 2, 3, 5, 7, 8, 10 },
  harmonic_minor   = { 0, 2, 3, 5, 7, 8, 11 },
  melodic_minor    = { 0, 2, 3, 5, 7, 9, 11 },
  dorian           = { 0, 2, 3, 5, 7, 9, 10 },
  phrygian         = { 0, 1, 3, 5, 7, 8, 10 },
  lydian           = { 0, 2, 4, 6, 7, 9, 11 },
  mixolydian       = { 0, 2, 4, 5, 7, 9, 10 },
  locrian          = { 0, 1, 3, 5, 6, 8, 10 },
  major_pentatonic = { 0, 2, 4, 7, 9 },
  minor_pentatonic = { 0, 3, 5, 7, 10 },
  blues            = { 0, 3, 5, 6, 7, 10 },
  whole_tone       = { 0, 2, 4, 6, 8, 10 },
  chromatic        = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 },

  -- The five a chord symbol asks for that a key signature never does. They are here
  -- because `progression` needs a scale for every chord it can read, and a dominant
  -- with a flat ninth in it has no mode of the major scale to offer.
  lydian_dominant  = { 0, 2, 4, 6, 7, 9, 10 },   -- a dominant with a #11 in it
  lydian_augmented = { 0, 2, 4, 6, 8, 9, 11 },   -- and a major seventh with one
  altered          = { 0, 1, 3, 4, 6, 8, 10 },   -- every tension a dominant has
  half_whole       = { 0, 1, 3, 4, 6, 7, 9, 10 },
  whole_half       = { 0, 2, 3, 5, 6, 8, 9, 11 },
}

local scale_meta = {
  __index = function(s, degree)
    if type(degree) ~= "number" then return nil end

    local steps = rawget(s, "steps")
    local size = #steps
    local d = math.floor(degree)

    return rawget(s, "root") + (d // size) * 12 + steps[d % size + 1]
  end,

  -- What `log(s)` says: where it starts, what it is called, and the notes it actually
  -- has. A scale is the one object in the API whose contents are the whole point of
  -- having asked for it, so it names them rather than counting them.
  __tostring = function(s)
    local names = {}

    for i = 1, rawget(s, "size") do
      names[i] = note_name(s[i - 1])
    end

    return "scale " .. note_name(rawget(s, "root")) .. " " .. rawget(s, "kind")
           .. " [" .. table.concat(names, " ") .. "]"
  end,
}

function scale(root, kind)
  local steps = kind

  if type(kind) == "string" then
    steps = scale_steps[kind]

    if steps == nil then
      error("there is no scale called '" .. kind .. "'", 2)
    end
  end

  if type(steps) ~= "table" then
    error("scale() wants a scale name or a list of semitones", 2)
  end

  local copy = {}

  for i, v in ipairs(steps) do
    copy[i] = v
  end

  if #copy == 0 then
    error("a scale needs at least one degree", 2)
  end

  -- Kept rather than thrown away with the name it was looked up by: it is what a scale
  -- calls itself when it is logged, and a script that asks a knob for its scale has
  -- nowhere else to read back which one it got.
  local s = setmetatable({ root = note_number(root), steps = copy, size = #copy,
                           kind = type(kind) == "string" and kind or "custom" }, scale_meta)

  s.contains = function(a, b)
    local v = note_number(one_argument(a, b))
    local offset = (v - s.root) % 12

    for _, semitone in ipairs(copy) do
      if semitone % 12 == offset then return true end
    end

    return false
  end

  s.snap = function(a, b)
    local v = note_number(one_argument(a, b))
    local base = (v - s.root) // 12
    local best, distance

    for o = base - 1, base + 1 do
      for _, semitone in ipairs(copy) do
        local candidate = s.root + o * 12 + semitone
        local d = math.abs(candidate - v)

        if distance == nil or d < distance then
          best, distance = candidate, d
        end
      end
    end

    return best
  end

  return s
end

--==============================================================================
-- Chords are data, not a symbol parser: interval lists you iterate.

chord = setmetatable({
  maj  = { 0, 4, 7 },
  min  = { 0, 3, 7 },
  dim  = { 0, 3, 6 },
  aug  = { 0, 4, 8 },
  maj7 = { 0, 4, 7, 11 },
  min7 = { 0, 3, 7, 10 },
  dom7 = { 0, 4, 7, 10 },
  sus2 = { 0, 2, 7 },
  sus4 = { 0, 5, 7 },
}, {
  __index = function(_, key)
    error("there is no chord called chord." .. tostring(key), 2)
  end,
})

--==============================================================================
-- A chord chart, read the way a lead sheet is read.
--
-- `chord.min7` is a shape with no root and nowhere to be. A progression is a piece
-- of music: its chords have roots, they last a certain number of beats, and the
-- question a script asks it is always about where in the form the playhead is.
-- That is why the symbols are parsed here and not left to every script that reads
-- a chart to parse again -- and it is the one place in the API where a string is
-- taken apart, because a chord chart is *notation*, and notation is unambiguous in
-- a way a chord name on its own is not.
--
-- The notation is the Jazz Chord Progressions Corpus's, which is the plainest there
-- is for the job, and a corpus file pastes in whole:
--
--     Dm7 | G7 | CM7 | CM7 |     a bar ends with |
--     Dm7 G7 | CM7 |             two chords share the bar, two beats each
--     NC G7 | CM7 |              NC is silence
--     C7 | F7/A | Bb7 |          /A puts the bass where the sheet says
--
-- What is *not* read from the chart is the time signature: the host owns that, and
-- the beats of a bar are shared by the chords in it however many the host says
-- there are.

local LETTER = { C = 0, D = 2, E = 4, F = 5, G = 7, A = 9, B = 11 }

local MAX_CHART_BARS, MAX_CHART_CHORDS = 256, 512

local function pitch_class(letter, accidentals)
  local pc = LETTER[letter]

  for i = 1, #accidentals do
    pc = pc + (string.sub(accidentals, i, i) == "#" and 1 or -1)
  end

  return pc % 12
end

local function holds(text, what) return string.find(text, what, 1, true) ~= nil end

-- What follows the letter: which third, which fifth, a sixth or a seventh, the
-- tensions the number implies, and the scale a line passes through on the way to
-- the next chord. A suffix the vocabulary does not cover comes out a dominant
-- seventh, which is the guess jazz itself makes.
local function chord_quality(q)
  q = string.gsub(q, "^69", "6/9")               -- one symbol wearing two numbers

  local third, five, seventh, kind = 4, 7, nil, "major"
  local sus, known = nil, true

  -- A number in the suffix is a seventh chord's number -- unless it arrived on an
  -- `add`, which is the one way a chord names a note above the fifth and leaves the
  -- seventh out: `madd9` is a triad, `m9` is not.
  local function numbered() return string.match(q, "%d") ~= nil and not holds(q, "add") end

  if q == "" or string.match(q, "^add") then
    third, five, seventh, kind = 4, 7, nil, "major"          -- a triad, with or without
  elseif string.match(q, "^o") or string.match(q, "^dim") then
    third, five, kind = 3, 6, "whole_half"
    seventh = numbered() and 9 or nil                        -- o7 is a bb7
  elseif string.match(q, "^h") or string.match(q, "^m7b5") then
    third, five, seventh, kind = 3, 6, 10, "locrian"         -- half-diminished
  elseif string.match(q, "^%+") or string.match(q, "^aug") then
    third, five, kind = 4, 8, "whole_tone"
    seventh = numbered() and 10 or nil
  elseif string.match(q, "^sus") then
    third, five, seventh, kind = nil, 7, nil, "mixolydian"
  elseif string.match(q, "^M") or string.match(q, "^maj") or string.match(q, "^Δ") then
    third, five, kind = 4, 7, holds(q, "#11") and "lydian" or "major"

    -- Spelled out rather than chained, because `x and nil or 11` is 11 whatever `x`
    -- is -- nil is false, so the branch it is meant to guard can never be taken.
    if holds(q, "6") and not holds(q, "7") then
      seventh = 9
    elseif holds(q, "add") then
      seventh = nil                                          -- Madd9 is a triad
    else
      seventh = 11
    end
  elseif string.match(q, "^mM") or string.match(q, "^mmaj") then
    third, five, seventh, kind = 3, 7, 11, "melodic_minor"   -- the Bond chord
  elseif string.match(q, "^m") or string.match(q, "^%-") then
    third, five, kind = 3, 7, "dorian"
    seventh = holds(q, "6") and 9 or (numbered() and 10 or nil)
  elseif string.match(q, "^[6-9]") or string.match(q, "^1[13]") then
    third, five, seventh, kind = 4, 7, 10, "mixolydian"      -- a dominant

    if string.match(q, "^6") then seventh, kind = 9, "major" end   -- 6 and 6/9 are not
  else
    third, five, seventh, kind, known = 4, 7, 10, "mixolydian", false
  end

  if holds(q, "sus") then
    third, sus = nil, holds(q, "sus2") and 2 or 5
  end

  -- The alterations. Every rule below asks for a perfect fifth first, so the b5 a
  -- half-diminished chord carries in its own name cannot be altered twice.
  local dominant = third == 4 and seventh == 10
  local raised = holds(q, "#5") or holds(q, "b13") or holds(q, "+")

  if five == 7 and holds(q, "b5") then
    five = 6
    kind = dominant and "lydian_dominant" or (third == 4 and "lydian" or kind)
  end

  if five == 7 and raised then five = 8 end

  if dominant and (raised or holds(q, "alt")) then five, kind = 8, "altered" end

  if third == 4 and seventh == 11 and five == 8 then kind = "lydian_augmented" end

  if dominant and five == 7 and not holds(q, "alt")
     and (holds(q, "b9") or holds(q, "#9")) then
    kind = "half_whole"
  end

  if dominant and five == 7 and holds(q, "#11") then kind = "lydian_dominant" end

  -- The tensions, which is everything the bass player was allowed to ignore and the
  -- pad is not. A number names the top of a stack of thirds, so a ninth brings the
  -- ninth and a thirteenth brings the ninth with it; an accidental in front of a
  -- number names one note instead.
  local above = {}
  local top = 0
  local bent_ninth, bent_eleventh = false, false

  for sign, digits in string.gmatch(q, "([b#]?)(%d+)") do
    local n = tonumber(digits)

    if sign ~= "" and n == 9 then
      above[sign == "b" and 13 or 15] = true
      bent_ninth = true
    elseif sign == "#" and n == 11 then
      above[18] = true
      bent_eleventh = true
    elseif sign == "" and (n == 9 or n == 11 or n == 13) then
      top = math.max(top, n)
    end
  end

  if holds(q, "add") then
    top = 0                                      -- `add9` names one note and nothing under it

    for digits in string.gmatch(q, "add(%d+)") do
      local n = tonumber(digits)

      if n == 9 then above[14] = true
      elseif n == 11 then above[17] = true
      elseif n == 13 then above[21] = true end
    end
  end

  -- The stack of thirds the number names -- but an accidental in front of one of them
  -- says *that* note instead of the natural one, and not as well as it. `C13b9` is a
  -- thirteenth whose ninth is flat; a chord holding both would be a semitone cluster
  -- nobody wrote down.
  if top >= 9 and not bent_ninth then above[14] = true end
  if top == 11 and not bent_eleventh then above[17] = true end

  if top >= 13 then
    above[21] = true

    -- A minor thirteenth takes its eleventh; a raised one has already been named.
    if third == 3 and not bent_eleventh then above[17] = true end
  end

  -- A natural eleventh and a major third are a semitone apart the wrong way round,
  -- which is why `C11` is heard as the eleventh *instead of* the third.
  if above[17] and third == 4 then third = nil end

  local tones = { 0 }

  if sus ~= nil then tones[#tones + 1] = sus end
  if third ~= nil then tones[#tones + 1] = third end

  tones[#tones + 1] = five

  if seventh ~= nil then tones[#tones + 1] = seventh end

  for interval in pairs(above) do tones[#tones + 1] = interval end

  table.sort(tones)

  return tones, kind, known
end

-- One chord symbol: a root, a quality, and the bass note a slash names. `NC` is a
-- chord too -- the one with no notes in it.
local function read_chord(symbol, middle_c)
  if symbol == "NC" then
    return { symbol = symbol, silent = true, tones = {} }, true
  end

  local letter, accidentals, rest = string.match(symbol, "^([A-G])([#b]*)(.*)$")

  if letter == nil then return nil end

  local bass_pc
  local over, over_acc = string.match(rest, "/([A-G])([#b]*)$")

  if over ~= nil then
    bass_pc = pitch_class(over, over_acc)
    rest = string.sub(rest, 1, #rest - #over - #over_acc - 1)
  end

  local root_pc = pitch_class(letter, accidentals)
  local tones, kind, known = chord_quality(rest)

  return {
    symbol = symbol,
    silent = false,
    root   = middle_c + root_pc,
    bass   = middle_c + (bass_pc or root_pc),
    tones  = tones,
    kind   = kind,
  }, known
end

-- Two chords are the same chord written again when they hold the same notes over
-- the same bass and pass through the same scale. A C7 and the C7b9 after it are two
-- chords, and anything reading the chart should hear the difference. Asked of two
-- symbols side by side rather than of a run and the symbol after it -- which comes
-- to the same thing, because "written again" is transitive, and it keeps the
-- question about what the chart says rather than about what has been built from it.
local function same_chord(a, b)
  if a.silent or b.silent then return a.silent and b.silent end

  if a.root ~= b.root or a.bass ~= b.bass or a.kind ~= b.kind then return false end
  if #a.tones ~= #b.tones then return false end

  for i = 1, #a.tones do
    if a.tones[i] ~= b.tones[i] then return false end
  end

  return true
end

-- How many beats a bar is counted in. Asked every time rather than kept, because the
-- host owns the time signature and may move it under a chart already being read.
local function beats_in_bar() return math.max(1, math.floor(transport.sig_num)) end

-- Where the i-th of n chords in a bar begins. The bar's beats are shared equally,
-- which is the corpus's rule and the lead sheet's: two chords in a 4/4 bar are two
-- beats each, three are 2-1-1. A chord that would begin between two beats begins on
-- the next one instead, and a bar with more chords in it than the host has beats
-- loses the ones with nowhere to land.
local function beat_of(bar_number, slot, slots)
  local per = beats_in_bar()

  return (bar_number - 1) * bar + ((slot * per + slots - 1) // slots) * (bar / per)
end

function progression(text)
  if type(text) ~= "string" then
    error("progression() wants the text of a chord chart. A TextArea reads back as a "
          .. "string inside a handler and as 0 at the top level -- build it in on.param.", 2)
  end

  local middle_c = note_number("C3")

  local entries = {}                    -- every chord symbol that got a place in a bar
  local bar_first, bar_count = {}, {}
  local bars, truncated = 1, false

  bar_first[1], bar_count[1] = 1, 0

  local function keep(c)
    entries[#entries + 1] = c

    if bar_count[bars] == 0 then bar_first[bars] = #entries end

    bar_count[bars] = bar_count[bars] + 1
  end

  local function close_bar()
    if bars >= MAX_CHART_BARS or #entries >= MAX_CHART_CHORDS then
      truncated = true
      return
    end

    -- An empty bar holds what the bar before it held, which is what a lead sheet
    -- means by leaving one blank. It is written out again rather than pointed at, so
    -- that every bar owns its chords and the beat arithmetic has nothing to
    -- special-case.
    if bar_count[bars] == 0 then
      if #entries == 0 then return end

      keep(entries[#entries])
    end

    bars = bars + 1
    bar_first[bars], bar_count[bars] = #entries + 1, 0
  end

  for line in string.gmatch(text .. "\n", "([^\n]*)\n") do
    line = string.gsub(line, "%-%-.*$", "")        -- a comment, in the language's own mark

    -- A metadata line out of a corpus file: `TimeSig = 4 4`. Bars never contain an
    -- `=`, so a line that does and holds no bar line is not one.
    if not (holds(line, "=") and not holds(line, "|")) then
      for word in string.gmatch(line, "%S+") do
        if word == "|" then
          close_bar()
        elseif string.match(word, ":$") then
          -- A section marker -- `A:`, `Bridge:`. Where the form is divided is not a
          -- question about which chord is playing, so it is read and passed over.
        elseif #entries >= MAX_CHART_CHORDS then
          truncated = true
        else
          local c, known = read_chord(word, middle_c)

          if c == nil then
            log("progression: '" .. word .. "' is not a chord I can read")
          else
            if not known then
              log("progression: I do not know '" .. word .. "', reading it as a seventh")
            end

            keep(c)
          end
        end
      end
    end
  end

  -- The bar being filled when the text ran out counts if anything landed in it: a
  -- chart that forgot its last bar line still has a last bar.
  if bar_count[bars] == 0 then bars = bars - 1 end

  if truncated then
    log("progression: a chart is at most " .. MAX_CHART_BARS .. " bars and "
        .. MAX_CHART_CHORDS .. " chords; the rest is not read")
  end

  if bars < 1 or #entries < 1 then
    log("progression: no chords in the chart, so the whole form is silence")

    bars, entries = 1, { { symbol = "NC", silent = true, tones = {} } }
    bar_first[1], bar_count[1] = 1, 1
  end

  --------------------------------------------------------------------------------
  -- The runs. A chord written again is the notation saying "hold it", inside a bar
  -- and across a bar line both, so what a script is handed is the whole held chord
  -- and not each bar of it in turn.

  local chords = {}                     -- the runs, which is what `at` hands back
  local run_of = {}                     -- entry number -> the run it belongs to
  local starts, ends = {}, {}           -- per run: where it begins and where it stops
  local stacked = {}                    -- per run: its notes as one pitch class each

  local bar_number = {}                 -- entry number -> its bar

  for b = 1, bars do
    for i = bar_first[b], bar_first[b] + bar_count[b] - 1 do bar_number[i] = b end
  end

  -- Everything positional is worked out from the bar and the slot when it is asked
  -- for, because the length of a bar follows a time signature the host may move.
  -- A silence has no root, no bass and no scale, so those keys read back as nil on
  -- one -- and a key that is not a chord's business at all is a mistake with a name,
  -- the way a misspelled callback is.
  local chord_keys = {
    symbol = true, silent = true, root = true, bass = true, tones = true,
    scale = true, bar = true, index = true, next = true, previous = true, size = true,
    contains = true, snap = true, from = true, to = true, beats = true,
  }

  local chord_meta = {
    __index = function(c, key)
      -- Indexed by its own notes, and the octave wrapping is the chord's job -- which
      -- is a scale's contract, for the same reason: `c[0]` is the root, `c[1]` the
      -- note above it, `c[4]` the note four along however far that is. Voicing a
      -- chord is counting in its notes, and doing it in semitones instead means
      -- walking up asking `contains` at every step.
      --
      -- One note per pitch class, sorted upwards, which is *not* `tones`: a Dm9's
      -- tones are 0 3 7 10 14, because that is where the symbol puts its ninth, and
      -- 12 would then come after 14. Stacked, the same chord is 0 2 3 7 10 -- the
      -- ninth as a second, which is the interval that makes a close voicing close.
      local n = rawget(c, "index")
      local notes = stacked[n]

      if type(key) == "number" then
        if #notes == 0 then return nil end

        local d = math.floor(key)

        return rawget(c, "root") + (d // #notes) * 12 + notes[d % #notes + 1]
      end

      if key == "size" then return #notes end

      if key == "from" then
        local s = starts[n]
        return beat_of(s[1], s[2], s[3])
      end

      if key == "to" then
        local e = ends[n]
        return e == nil and bars * bar or beat_of(e[1], e[2], e[3])
      end

      if key == "beats" then return c.to - c.from end

      if chord_keys[key] then return nil end

      error("there is nothing called c." .. tostring(key) .. " on a chord", 2)
    end,

    -- What `log(c)` says. A chord is read while something is playing, so the line is
    -- the two questions somebody is watching for: which chord, and which notes.
    __tostring = function(c)
      if rawget(c, "silent") then return "chord NC" end

      local names = {}

      for i, interval in ipairs(rawget(c, "tones")) do
        names[i] = note_name(rawget(c, "root") + interval)
      end

      return "chord " .. rawget(c, "symbol") .. " [" .. table.concat(names, " ")
             .. "] " .. rawget(c, "scale").kind
    end,
  }

  for i = 1, #entries do
    local e = entries[i]
    local run = chords[#chords]

    if run == nil or not same_chord(entries[i - 1], e) then
      -- One note per pitch class, sorted upwards from the root: what the chord is
      -- when it is being stacked into a voicing rather than read as a symbol -- and
      -- what "which of its notes is nearest" has to be asked of, because the answer
      -- must not depend on the order the symbol happened to name them in.
      local notes, seen = {}, {}

      for _, interval in ipairs(e.tones) do
        local pc = interval % 12

        if not seen[pc] then
          seen[pc] = true
          notes[#notes + 1] = pc
        end
      end

      table.sort(notes)

      run = setmetatable({
        symbol = e.symbol,
        silent = e.silent,
        root   = e.root,
        bass   = e.bass,
        tones  = e.tones,
        bar    = bar_number[i],
        index  = #chords + 1,
      }, chord_meta)

      if not e.silent then run.scale = scale(e.root, e.kind) end

      -- Both `c.contains(61)` and `c:contains(61)` reach these with the value in the
      -- same place, for the same reason a scale's do. A silence contains nothing and
      -- has nothing to snap to.
      run.contains = function(a, b)
        if e.silent then return false end

        local v = (note_number(one_argument(a, b)) - e.root) % 12

        for _, pc in ipairs(notes) do
          if pc == v then return true end
        end

        return false
      end

      -- Nearest, measured from where the pitch actually is rather than from the
      -- semitone it rounds to -- which is how a scale answers the same question, and
      -- over the same notes the two now agree. Ties go to the lower note, again as a
      -- scale's do. A chord tone is a whole pitch, so one always comes back.
      run.snap = function(a, b)
        if e.silent then return nil end

        local v = note_number(one_argument(a, b))
        local base = math.floor((v - e.root) / 12)
        local best, distance

        for o = base - 1, base + 1 do
          for _, pc in ipairs(notes) do
            local candidate = e.root + o * 12 + pc
            local d = math.abs(candidate - v)

            if distance == nil or d < distance then
              best, distance = candidate, d
            end
          end
        end

        return best
      end

      chords[#chords + 1] = run
      stacked[#chords] = notes
      starts[#chords] = { bar_number[i], i - bar_first[bar_number[i]], bar_count[bar_number[i]] }
    end

    run_of[i] = run

    -- Where the run stops is where the chord after its last bar-slot would begin --
    -- or, for the last run of the form, the end of the form itself.
    local after = i + 1

    if after > #entries then
      ends[run.index] = nil
    else
      local b = bar_number[after]

      ends[run.index] = { b, after - bar_first[b], bar_count[b] }
    end
  end

  -- Which chord comes next is a question about the form, not about the playhead, so
  -- it is a field and not a call. Both wrap: the chord after the last is the first
  -- again, which is what going round a form means.
  for i, c in ipairs(chords) do
    c.next = chords[i % #chords + 1]
    c.previous = chords[(i - 2) % #chords + 1]
  end

  --------------------------------------------------------------------------------
  local chart = {}

  local function at(a, b)
    local position = one_argument(a, b)

    if type(position) ~= "number" then
      error("a progression is asked about a position in beats, e.g. p:at(now())", 2)
    end

    local total = bars * bar
    local into = position % total
    local per = beats_in_bar()
    local b_index = math.min(bars, math.floor(into / bar) + 1)
    local beat_in_bar = math.min(per - 1, math.floor((into % bar) / (bar / per)))
    local n = bar_count[b_index]

    return run_of[bar_first[b_index] + math.min(n - 1, beat_in_bar * n // per)]
  end

  local function cycle(a, b)
    local position = one_argument(a, b)

    if type(position) ~= "number" then
      error("a progression is asked about a position in beats, e.g. p:cycle(now())", 2)
    end

    return math.floor(position / (bars * bar))
  end

  return setmetatable(chart, {
    __index = function(_, key)
      if key == "bars" then return bars end
      if key == "chords" then return #chords end
      if key == "beats" then return bars * bar end
      if key == "at" then return at end
      if key == "cycle" then return cycle end

      error("there is nothing called p." .. tostring(key) .. " on a progression: it has "
            .. "bars, chords, beats, at(beat) and cycle(beat)", 2)
    end,

    __tostring = function()
      return "progression " .. bars .. " bars " .. #chords .. " chords"
    end,
  })
end

--==============================================================================
-- Parameters. One control per assignment: the constructor names the kind, and
-- everything after it is optional. Sequential assignment is what gives the
-- inspector a deterministic order -- a table literal could not, because Lua does
-- not define an iteration order for string keys.

local declarations = {}
local values = {}
local sealed = false

local function control(kind, label)
  local b = { kind = kind, label = label }

  -- Lua convention would be `Knob("x"):range(0, 1)`, and confusing `:` with `.` is
  -- the most common mistake a newcomer makes. A modifier that finds its own builder
  -- as the first argument drops it, so both spellings mean the same thing.
  local function args(a, ...)
    if a == b then return ... end
    return a, ...
  end

  b.range   = function(...) b.min, b.max = args(...); return b end
  b.step    = function(...) b.increment = (args(...)); return b end
  b.default = function(...) b.value = (args(...)); return b end
  b.unit    = function(...) b.units = (args(...)); return b end
  b.tip     = function(...) b.description = (args(...)); return b end
  b.options = function(...) b.choices = { args(...) }; return b end

  return b
end

function Knob(name)       return control("knob", name) end
function Toggle(name)     return control("toggle", name) end
function Choice(name)     return control("choice", name) end
function Note(name)       return control("note", name) end
function Channel(name)    return control("channel", name) end
function Controller(name) return control("controller", name) end
function Text(name)       return control("text", name) end
function TextArea(name)   return control("textarea", name) end

-- Declaration and reading share the name. Until the node has harvested what was
-- declared, an assignment is a declaration; afterwards `params` is a live view of
-- what the user set, and writing to it is an error.
params = setmetatable({}, {
  __index = values,

  __newindex = function(_, key, value)
    if sealed then
      error("params." .. tostring(key) .. " is the user's to set, not the script's", 2)
    end

    if type(value) ~= "table" or value.kind == nil then
      error("params." .. tostring(key) .. " has to be a control: Knob(), Toggle(), Choice(), "
            .. "Note(), Channel(), Controller(), Text() or TextArea()", 2)
    end

    if values[key] ~= nil then
      error("params." .. tostring(key) .. " is declared twice", 2)
    end

    values[key] = 0
    declarations[#declarations + 1] = { key = key, control = value }
  end,
})

--==============================================================================
-- What the node is, as opposed to what it does. A script in the library is a node
-- type, so it says here what the palette, the inspector and the canvas need to know
-- about it. `node` is a proxy for the same reason `on` is one: a misspelled key is
-- a mistake worth naming, not a description that silently never appears.

-- Left empty rather than filled in: whether "no ports stated" means one of each or
-- none at all depends on the role, and the engine is where that is decided.
local description = {}

local describable = {
  name = "string", category = "string", about = "string",
  inputs = "table", outputs = "table", role = "string",
  inlets = "table", outlets = "table",
}

node = setmetatable({}, {
  __index = function(_, key)
    return description[key]
  end,

  __newindex = function(_, key, value)
    local wanted = describable[key]

    if wanted == nil then
      error("there is nothing called node." .. tostring(key) .. " to describe", 2)
    end

    if type(value) ~= wanted then
      error("node." .. key .. " has to be a " .. wanted, 2)
    end

    description[key] = value
  end,
})

--==============================================================================
-- The callbacks. `on` is a proxy so that a misspelled slot is an error at compile
-- time rather than a handler that never fires; the table underneath is what the
-- engine indexes per event, so the proxy costs nothing while running.

local handlers = {}

local known = {
  note = true, release = true, cc = true, bend = true, touch = true,
  program = true, other = true, block = true,
  param = true, start = true, reset = true, signal = true,
  note_end = true,
}

on = setmetatable({}, {
  __index = function(_, key)
    return handlers[key]
  end,

  __newindex = function(_, key, value)
    if not known[key] then
      error("there is no callback called on." .. tostring(key), 2)
    end

    if value ~= nil and type(value) ~= "function" then
      error("on." .. key .. " has to be a function", 2)
    end

    -- Two handlers for one thing is one handler that never runs, and Lua would have
    -- kept the second without a word. `nil` still clears a slot: that is a script
    -- taking a callback away on purpose, not declaring it twice.
    if value ~= nil and handlers[key] ~= nil then
      error("on." .. key .. " is declared twice", 2)
    end

    handlers[key] = value
  end,
})

--==============================================================================
-- The parts. A part is a voice of the piece, declared the way a callback is and
-- started by the engine when the transport starts. There is one of each by
-- construction. `part` is a proxy for two reasons: a mistake should be loud, and
-- the order of declaration has to be recorded -- parts draw from the node's one
-- random sequence, so a bounce is only repeatable if they start in the order they
-- were written, and Lua defines no order for string keys.

local parts = {}
local part_order = {}

part = setmetatable({}, {
  __index = function(_, key)
    return parts[key]
  end,

  __newindex = function(_, key, value)
    if sealed then
      error("a part is declared at the top level, not while the script runs", 2)
    end

    if type(key) ~= "string" then
      error("a part is named with a string", 2)
    end

    if type(value) ~= "function" then
      error("part." .. key .. " has to be a function", 2)
    end

    if parts[key] ~= nil then
      error("part." .. key .. " is declared twice", 2)
    end

    parts[key] = value
    part_order[#part_order + 1] = key
  end,
})

--==============================================================================
-- `every` is the grid. `for s in every(sixteenth)` waits for the timeline to reach
-- the next multiple of a sixteenth and hands over the step it landed on; two loops
-- at unrelated divisions are polyrhythm, and nothing outside either one says what
-- its rate is. `every(d, fn)` declares a voice whose whole body is one such loop,
-- for the script that is a single grid and has no reason to name it.

-- The engine's own warnOnce dedupes by pointer, which a message built in Lua cannot
-- be. Said once per node either way, and to the same console.
local said = {}

local function warn_once(message)
  if not said[message] then
    said[message] = true
    log(message)
  end
end

-- The bodies handed to every(d, f), by the name their voice was given. Kept so the
-- engine can read their parameter names: what lands in `parts` is a wrapper, and a
-- wrapper's parameters are not the ones somebody wrote.
local bodies = {}

local function division_of(d)
  local v = d

  if type(v) == "function" then v = v() end

  if type(v) ~= "number" or not (v > 0) then
    error("every() wants a note value, e.g. every(sixteenth), or a function returning one", 3)
  end

  return v
end

-- Rounded rather than truncated: rest.to lands on a multiple, and the division it
-- lands on is the one to count in.
local function grid_index(at, grid)
  return math.floor(at / grid + 0.5)
end

-- What `log(s)` says. A step is read while something is playing, so the line is the two
-- questions somebody is watching for: which step it is, and where in the bar it landed.
local step_meta = {
  __tostring = function(s)
    return "step " .. s.index .. " bar " .. s.bar .. " beat " .. s.beat_in_bar
  end,
}

function every(d, fn)
  if fn ~= nil then
    if type(fn) ~= "function" then
      error("every(d, f) plays f on the grid, and f has to be a function", 2)
    end

    -- A voice with no name, declared the way a part is because that is what it is:
    -- started with the transport, ordered by where it was written, killed on a stop.
    -- The name is the engine's, not the script's, and shows up only in a report.
    local name = "every#" .. (#part_order + 1)

    part[name] = function()
      for s in every(d) do fn(s) end
    end

    -- What goes into `parts` is the wrapper above, and its parameters are not the
    -- script's. The body is what the person wrote, so it is what the engine has to
    -- read the parameter names of.
    bodies[name] = fn

    return
  end

  -- Made once per loop and rewritten per step, so a grid at a thirty-second does not
  -- allocate four times a beat. A body that keeps `s` past its own step sees it move,
  -- which is the same bargain every other event object in the API makes.
  local s = setmetatable({ index = 0, bar = 0, beat_in_bar = 0, phase = 0, grid = 0 }, step_meta)
  local started, last, last_grid = false, nil, nil

  return function()
    local grid = division_of(d)
    local at

    -- The first turn waits for the grid point at or after where the loop began, which
    -- is no wait at all when it began on one -- a part starting on a downbeat plays it.
    -- Resting zero beats rather than running straight on is what puts the step in the
    -- block's own order: an arpeggiator has to see the chord that arrived at the top of
    -- the block before the step that plays it, and a rest is what it waits behind.
    if not started then
      started = true
      local from = now()

      -- Clamped, and not only for tidiness: the epsilon decides which grid point is
      -- next, and a position a bit-width above a multiple makes that point a hair
      -- behind where the loop already is. A rest of minus one part in 10^15 is refused
      -- by the engine, and a refused rest takes the whole node into pass-through.
      at = rest(math.max(0, math.ceil(from / grid - 1.0e-9) * grid - from))
    else
      at = rest.to(grid)
    end

    local beats = bar                                  -- follows the time signature
    local beat = beats / math.max(1, transport.sig_num)
    local into = at % beats

    s.index = grid_index(at, grid)
    s.bar = math.floor(at / beats) + 1
    s.beat_in_bar = math.floor(into / beat) + 1
    s.phase = into / beats
    s.grid = grid

    -- The grid does not wait: a body that outlasts its step means the next point has
    -- gone by, the way beats pass silently during a rest on a score. Only asked when
    -- the division held still, because an index counted in eighths and one counted in
    -- quarters are not two of the same thing.
    if last ~= nil and grid == last_grid and s.index > last + 1 then
      warn_once("a grid point passed while the one before it was still playing")
    end

    last, last_grid = s.index, grid
    return s
  end
end

-- Everything the node needs a direct handle on. `on`, `params` and `part` are
-- proxies so that mistakes are loud; the engine indexes the tables underneath,
-- which costs nothing while running.
return {
  handlers = handlers,
  declarations = declarations,
  description = description,
  values = values,
  parts = parts,
  part_order = part_order,
  bodies = bodies,
  seal = function() sealed = true end,
}
)lua";

} // namespace mops
