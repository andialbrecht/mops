-- Four streams into one.
--
-- Dropping several cables onto a single input port merges them too; this node makes
-- that visible in the patch, and gives four places to aim at.

node.name     = "Merge"
node.category = "Routing"
node.about    = "Combines up to four streams into one."
node.inputs   = { "a", "b", "c", "d" }

on.other = pass
