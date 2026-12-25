-- Reroutes one controller onto another, with a range and a curve on the way.
-- Out low above Out high is how you say "inverted" -- no separate switch.

node.name     = "CC Map"
node.category = "Modulation"
node.about    = "Maps one controller onto another, with range, curve and inversion."

params.from  = Controller("From").default(modwheel)
params.to    = Controller("To").default(expression)
params.low   = Knob("Out low").range(0, 127).step(1).default(0)
params.high  = Knob("Out high").range(0, 127).step(1).default(127)
params.curve = Knob("Curve").range(-1, 1).default(0)
params.keep  = Toggle("Keep original")

function on.cc(c)
  if c.number ~= params.from then return end     -- other controllers pass, handled and left alone

  local x = c.value / 127

  -- The curve bends the line: negative bulges early (log-ish), positive late
  -- (exponential-ish), zero is straight. One knob, x^(2^2k).
  x = x ^ (2 ^ (2 * params.curve))

  local out = math.floor(params.low + x * (params.high - params.low) + 0.5)

  if params.keep then
    emit.cc { number = params.to, value = out, chan = c.chan }
  else
    c.number = params.to
    c.value = out
  end
end

on.other = pass
