-- The exit point: whatever reaches this goes back to the host.

node.name     = "MIDI Out"
node.category = "I/O"
node.about    = "Anything arriving here is sent back to the host."
node.role     = "sink"
node.inputs   = { "in" }
node.outputs  = {}

on.other = pass
