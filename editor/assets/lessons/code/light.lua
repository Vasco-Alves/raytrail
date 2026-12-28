-- How much light a lamp brings to a point: the cosine between the normal and the
-- direction to the lamp, nothing from behind.

--- given
-- Ray: O + t * D.  Sphere: centre C, radius r.
-- Gives the t of the hit the camera sees, or nil.
function hit_sphere(O, D, C, r)
  local oc = O - C
  local a = dot(D, D)
  local b = 2 * dot(oc, D)
  local c = dot(oc, oc) - r * r
  local disc = b * b - 4 * a * c
  if disc < 0 then return nil end
  local root = sqrt(disc)
  local t = (-b - root) / (2 * a)
  if t < 0 then t = (-b + root) / (2 * a) end
  if t > 0 then return t end
  return nil
end

--- start
-- How much of the lamp's light the point P gets,
-- from 0 to 1. n: the normal there.
function light(P, n, lamp)
  -- Your turn: the direction to the lamp, and its
  -- dot product with the normal.
  return 1
end

--- solution
-- How much of the lamp's light the point P gets,
-- from 0 to 1. n: the normal there.
function light(P, n, lamp)
  local l = normalize(lamp - P)   -- the direction to the lamp
  return max(0, dot(n, l))        -- from behind, nothing
end

--- picture
local O, C, r = vec3(0, 0, 0), vec3(0, 0, -2.6), 1
local lamp = vec3(-2.5, 3, 0.5)

function pixel(x, y)
  local D = vec3(x, y, -1.6)
  local t = hit_sphere(O, D, C, r)
  if not t then return 0.13, 0.17, 0.28 end
  local P = O + t * D
  return vec3(1, 0.65, 0.3) * light(P, (P - C) / r, lamp)
end

function probe(x, y)
  local D = vec3(x, y, -1.6)
  local t = hit_sphere(O, D, C, r)
  if not t then return "t", nil end
  local P = O + t * D
  local n = (P - C) / r
  return "P", P, "n", n, "light(P, n, lamp)", light(P, n, lamp)
end

--- checks
-- The lamp straight above
light(vec3(0, 0, 0), vec3(0, 1, 0), vec3(0, 4, 0)) --> 1
-- if 4: The lamp is 4 away, and the direction to it has to be 1 long: normalize.
-- if 0: The direction goes from the point to the lamp: lamp - P.
-- if -1: The direction goes from the point to the lamp: lamp - P.
-- else: The normal points straight at the lamp: it gets all of its light, 1.

-- The lamp to one side
light(vec3(0, 1, 0), vec3(0, 1, 0), vec3(3, 5, 0)) --> 0.8
-- if 1: Here the light comes in at an angle: it's the dot product that says how much is left.
-- if 4: From P to the lamp there are 5, and the direction has to be 1 long: normalize.
-- if 0.8575: The direction starts at the point: first lamp - P, and then normalize.
-- if 0: The direction goes from the point to the lamp: lamp - P.
-- else: From P to the lamp it's (3, 4, 0), 5 long: normalized, (0.6, 0.8, 0).

-- The lamp behind
light(vec3(0, 0, 0), vec3(0, 1, 0), vec3(0, -3, 0)) --> 0
-- if -1: Below zero the lamp is behind the surface: with max(0, ...) it stays at zero.
-- if 1: The lamp is on the other side of the surface: none of its light gets here.
-- else: The lamp is behind the surface: none of its light gets here.

-- Somewhere else
light(vec3(2, 1, -4), vec3(1, 0, 0), vec3(8, 9, -4)) --> 0.6
-- if 6: The direction has to be 1 long: normalize.
-- else: From P to the lamp it's (6, 8, 0), 10 long: normalized, (0.6, 0.8, 0).
