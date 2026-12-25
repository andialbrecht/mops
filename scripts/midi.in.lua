-- Everything the host sends the plugin enters the pipeline here.

node.name     = "MIDI In"
node.category = "I/O"
node.about    = "Everything the host sends to the plugin enters here."
node.role     = "source"
node.inputs   = {}
node.outputs  = { "out" }

params.channel = Channel("Channel").tip("0 = all channels")

-- A note dropped here takes its note-off with it, so a channel filter cannot leave
-- anything sounding on the channel it stopped listening to.
local function wanted(e)
  if params.channel ~= all and e.chan ~= params.channel then return false end
end

on.note    = wanted
on.cc      = wanted
on.bend    = wanted
on.touch   = wanted
on.program = wanted
on.other   = wanted
