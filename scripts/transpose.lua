-- Shifts notes by a number of semitones.

node.name     = "Transpose"
node.category = "Pitch"
node.about    = "Shifts notes by a number of semitones. Held notes keep their original pitch until released."

params.semitones = Knob("Semitones").range(-48, 48).step(1).unit("st")
params.channel   = Channel("Channel").tip("0 = all channels")

function on.note(n)
  if params.channel ~= all and n.chan ~= params.channel then return end

  local target = n.pitch + params.semitones

  -- Off the keyboard is not a note. Dropping it drops its note-off with it, which is
  -- what keeps the knob safe to turn while a chord is held.
  if target < 0 or target > 127 then return false end

  n.pitch = target
end

on.other = pass
