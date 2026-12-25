-- Sends the velocity of every note as a control change, just before the note.

node.name     = "Velocity to CC"
node.category = "Dynamics"
node.about    = "Emits a control change carrying the velocity just before each note-on."

params.cc        = Controller("CC number").default(modwheel)
params.channel   = Channel("Send on channel").tip("0 = the channel of the note")
params.passNotes = Toggle("Keep notes").default(true)

function on.note(n)
  -- What a handler emits leaves before the event it is handling, so the receiver has
  -- the value before the note starts.
  emit.cc { number = params.cc, value = n.vel, chan = params.channel }

  if not params.passNotes then return false end
end

on.other = pass
