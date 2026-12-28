-- The highlight: the part of the light that depends on where the eye is, by the vector
-- halfway from the light to the eye.

--- start
-- How much highlight the eye gets from a point, from
-- 0 to 1. n: the normal there, l: towards the light,
-- v: towards the eye. The three are 1 long.
function highlight(n, l, v, shininess)
  -- Your turn: h, halfway from l to v and 1 long, and
  -- how close to n it is, to the power of shininess.
  -- If the light is behind the surface, 0.
  return 0
end

--- solution
-- How much highlight the eye gets from a point, from
-- 0 to 1. n: the normal there, l: towards the light,
-- v: towards the eye. The three are 1 long.
function highlight(n, l, v, shininess)
  if dot(n, l) <= 0 then return 0 end   -- the light is behind it
  local h = normalize(l + v)
  return dot(n, h) ^ shininess
end

--- picture
-- The same ball three times, each one shinier than the one before.
local eye, light = vec3(0, 0, 6), normalize(vec3(-0.55, 0.75, 0.75))
local balls = {
  { x = -0.88, shininess = 8 },
  { x = 0, shininess = 40 },
  { x = 0.88, shininess = 200 },
}
local radius, colour = 0.41, vec3(0.3, 0.52, 0.85)

-- What the pixel sees: the normal there, the way to the eye, and the ball.
local function seen(u, v)
  local D = normalize(vec3(u, v, 0) - eye)
  for i = 1, #balls do
    local oc = eye - vec3(balls[i].x, 0, 0)
    local b = dot(oc, D)
    local disc = b * b - dot(oc, oc) + radius * radius
    if disc > 0 then return (oc + (-b - sqrt(disc)) * D) / radius, -D, balls[i] end
  end
  return nil
end

function pixel(u, v)
  local n, to_eye, ball = seen(u, v)
  if not n then return 0.09, 0.11, 0.15 end
  local matte = colour * (0.2 + 0.8 * max(0, dot(n, light)))
  return matte + vec3(1, 1, 1) * highlight(n, light, to_eye, ball.shininess)
end

function probe(u, v)
  local n, to_eye, ball = seen(u, v)
  if not n then return "n", nil end
  return "n", n, "h", normalize(light + to_eye), "shininess", ball.shininess, "highlight", highlight(n, light, to_eye, ball.shininess)
end

--- checks
-- As far to one side as to the other
highlight(vec3(0, 1, 0), vec3(-0.6, 0.8, 0), vec3(0.6, 0.8, 0), 40) --> 1
-- if 0: Here h falls right on the normal. Their dot product is 1, and 1 to any power is 1.
-- if nil: Nothing comes back: it has to return a number.
-- else: The light and the eye are as far from the normal, each on its side: h is the normal itself, and it comes out as 1.

-- The eye to one side
highlight(vec3(0, 1, 0), vec3(0, 1, 0), vec3(0.8, 0.6, 0), 2) --> 0.8
-- if 0.894427: That's how close h is to n, n · h. What's missing is the power: ^ shininess.
-- if 1.788854: The shininess doesn't multiply: it's the power, ^ shininess.
-- if 2.56: l + v isn't 1 long, and its length gets into the dot product: normalize(l + v).
-- if 0.64: Half of l + v isn't 1 long either. normalize(l + v) is.
-- if 0.36: That's v, with the normal or with the mirrored ray. The one that counts here is h, halfway from l to v.
-- if 1: That's l with the normal. The one that counts here is h, halfway from l to v.
-- if nil: Nothing comes back: it has to return a number.
-- else: h is halfway from l to v, 1 long; and the answer, dot(n, h) to the power of 2.

-- The light behind the surface
highlight(vec3(0, 1, 0), vec3(0.6, -0.8, 0), vec3(0, 1, 0), 2) --> 0
-- if 0.1: With the light behind the surface, h can still be close to n. Look at dot(n, l) first: if it isn't above 0, there's no highlight.
-- else: The light is behind the surface, with dot(n, l) below 0: no highlight.
