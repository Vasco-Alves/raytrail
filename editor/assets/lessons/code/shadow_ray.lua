-- A shadow ray: from a point to the lamp, to see whether something is in the way.

--- given
-- Where the ray O + t * D meets a sphere: the t of the hit the camera sees, or nil.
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

-- The nearest sphere a ray meets: its t and its number in the list, or nil.
function nearest(O, D, spheres)
  local best, which = math.huge, nil
  for i = 1, #spheres do
    local s = spheres[i]
    local t = hit_sphere(O, D, s.C, s.r)
    if t and t < best then best, which = t, i end
  end
  if which then return best, which end
  return nil
end

-- The sky's colour in the direction D: white straight down, blue straight up.
function sky(D)
  local t = (normalize(D).y + 1) / 2
  return mix(vec3(1, 1, 1), vec3(0.5, 0.7, 1), t)
end

-- How much of the lamp's light the point P gets, from 0 to 1. n: the normal there.
function light(P, n, lamp)
  return max(0, dot(n, normalize(lamp - P)))
end

--- start
-- Whether something is between P and the lamp.
-- n: the normal at P.
function in_shadow(P, n, lamp, spheres)
  -- Your turn: a ray from P to the lamp, and
  -- the nearest thing it meets.
  return false
end

--- solution
-- Whether something is between P and the lamp.
-- n: the normal at P.
function in_shadow(P, n, lamp, spheres)
  local O = P + 0.001 * n                   -- a little off its own surface
  local t = nearest(O, lamp - O, spheres)   -- at t = 1 it's at the lamp
  if t and t < 1 then return true end
  return false
end

--- picture
local lamp = vec3(-4, 6, 3)
local spheres = {
  { C = vec3(0, -1000, 0), r = 1000, colour = vec3(0.55, 0.65, 0.4) },
  { C = vec3(0, 1, -3), r = 1, colour = vec3(0.8, 0.7, 0.35) },
  { C = vec3(-1.9, 0.65, -2.4), r = 0.65, colour = vec3(0.35, 0.6, 0.9) },
  { C = vec3(1.6, 0.5, -1.6), r = 0.5, colour = vec3(0.95, 0.45, 0.3) },
}

-- What the pixel's ray meets: its point, the normal there and the sphere.
local function seen(x, y)
  local O, D = vec3(0, 1.1, 1.5), vec3(x, y - 0.15, -1.8)
  local t, which = nearest(O, D, spheres)
  if not t then return nil end
  local s, P = spheres[which], O + t * D
  return P, (P - s.C) / s.r, s
end

function pixel(x, y)
  local P, n, s = seen(x, y)
  if not P then return sky(vec3(x, y - 0.15, -1.8)) end
  local k = 0
  if not in_shadow(P, n, lamp, spheres) then k = light(P, n, lamp) end
  return s.colour * (0.2 + 0.8 * k)
end

function probe(x, y)
  local P, n = seen(x, y)
  if not P then return "P", nil end
  return "P", P, "n", n, "in_shadow", in_shadow(P, n, lamp, spheres)
end

--- checks
-- Nothing in the way
in_shadow(vec3(0, 0, 0), vec3(0, 1, 0), vec3(0, 5, 0), {}) --> false
-- if nil: When nothing is in the way it returns false.
-- else: There are no spheres: nothing can be in the way.

-- A sphere in the way
in_shadow(vec3(3, 0, 0), vec3(0, 1, 0), vec3(3, 5, 0), {
  { C = vec3(3, 2.5, 0), r = 1 },
}) --> true
-- if false: The ray towards the lamp meets this sphere. It goes from P to the lamp, lamp - P; and with that, not made 1 long, the lamp is at t = 1.
-- if nil: When something is in the way it returns true.
-- else: Halfway to the lamp there's a sphere.

-- A sphere beyond the lamp
in_shadow(vec3(0, 0, 0), vec3(0, 1, 0), vec3(0, 5, 0), {
  { C = vec3(0, 8, 0), r = 1 },
}) --> false
-- if true: It's behind the lamp, at t = 1.4: only what comes before t = 1 is in the way.
-- if nil: When nothing is in the way it returns false.
-- else: The sphere is behind the lamp: it takes no light from P.

-- Its own surface
in_shadow(vec3(0, -0.0001, 0), vec3(0, 1, 0), vec3(0, 5, 0), {
  { C = vec3(0, -1000, 0), r = 1000 },
}) --> false
-- if true: Rounded, P is a hair under its own surface, and the ray meets it as it leaves. Start a little further out: P + 0.001 * n.
-- if nil: When nothing is in the way it returns false.
-- else: The only sphere is the ground P is on: it isn't between P and the lamp.
