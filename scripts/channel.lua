-- Filters by MIDI channel, or moves everything to another one.

node.name     = "Channel"
node.category = "Filter"
node.about    = "Filters by MIDI channel, or moves events to another one."

params.mode    = Choice("Mode").options("Filter", "Set")
params.channel = Channel("Channel").default(1)

local function handle(e)
  if params.mode == "Filter" then
    if params.channel ~= all and e.chan ~= params.channel then return false end
  elseif params.channel ~= all then
    -- Where a note goes is settled here, at the note-on: its note-off follows it to
    -- the new channel even if the knob has moved since.
    e.chan = params.channel
  end
end

on.note    = handle
on.cc      = handle
on.bend    = handle
on.touch   = handle
on.program = handle
on.other   = handle
