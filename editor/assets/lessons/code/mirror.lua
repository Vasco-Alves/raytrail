-- A mirror: the colour of the reflected ray, asked for with the same function.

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

-- Whether something is between P and the lamp.
function in_shadow(P, n, lamp, spheres)
  local O = P + 0.001 * n
  local t = nearest(O, lamp - O, spheres)
  if t and t < 1 then return true end
  return false
end

lamp = vec3(-4, 6, 3)

-- What a matte surface shows at P: its colour, by the light it gets.
function matte(P, n, colour, spheres)
  local k = 0
  if not in_shadow(P, n, lamp, spheres) then k = light(P, n, lamp) end
  return colour * (0.2 + 0.8 * k)
end

--- start
-- The colour the ray O + t * D brings back. bounces:
-- how many more mirrors it can leave.
function trace(O, D, spheres, bounces)
  local t, which = nearest(O, D, spheres)
  if not t then return sky(D) end
  local s = spheres[which]
  local P = O + t * D
  local n = (P - s.C) / s.r

  if s.mirror then
    -- Your turn: the colour the reflected ray
    -- brings back, if it has any bounces left.
    return vec3(0, 0, 0)
  end
  return matte(P, n, s.colour, spheres)
end

--- solution
-- The colour the ray O + t * D brings back. bounces:
-- how many more mirrors it can leave.
function trace(O, D, spheres, bounces)
  local t, which = nearest(O, D, spheres)
  if not t then return sky(D) end
  local s = spheres[which]
  local P = O + t * D
  local n = (P - s.C) / s.r

  if s.mirror then
    if bounces == 0 then return vec3(0, 0, 0) end
    return trace(P + 0.001 * n, reflect(D, n), spheres, bounces - 1)
  end
  return matte(P, n, s.colour, spheres)
end

--- picture
local spheres = {
  { C = vec3(0, -1000, 0), r = 1000, colour = vec3(0.55, 0.65, 0.4) },
  { C = vec3(0, 1, -3), r = 1, mirror = true },
  { C = vec3(-1.9, 0.65, -2.4), r = 0.65, colour = vec3(0.35, 0.6, 0.9) },
  { C = vec3(1.6, 0.5, -1.6), r = 0.5, colour = vec3(0.95, 0.45, 0.3) },
}

function pixel(x, y)
  return trace(vec3(0, 1.1, 1.5), vec3(x, y - 0.15, -1.8), spheres, 4)
end

function probe(x, y)
  local D = vec3(x, y - 0.15, -1.8)
  return "D", D, "trace", trace(vec3(0, 1.1, 1.5), D, spheres, 4)
end

--- checks
-- Straight at a mirror
trace(vec3(0, 0, 0), vec3(0, 0, -1), {
  { C = vec3(0, 0, -5), r = 1, mirror = true },
}, 4) --> vec3(0.75, 0.85, 1)
-- if vec3(0, 0, 0): It's still black: the colour is the one trace gives for the reflected ray.
-- else: The ray comes straight back and meets nothing: the sky at the horizon, halfway from white to blue.

-- A mirror at an angle
trace(vec3(0, sqrt(0.5), 0), vec3(0, 0, -1), {
  { C = vec3(0, 0, -5), r = 1, mirror = true },
}, 4) --> vec3(0.5, 0.7, 1)
-- if vec3(0, 0, 0): It's still black: the colour is the one trace gives for the reflected ray.
-- if vec3(0.75, 0.85, 1): The ray leaves this mirror straight up: its new direction is reflect(D, n).
-- else: Reflected here, the ray goes straight up: the blue overhead.

-- A sphere in the mirror
trace(vec3(-4, 6, 0), vec3(0, 0, -1), {
  { C = vec3(-4, 6, -5), r = 1, mirror = true },
  { C = vec3(-4, 6, 6), r = 1, colour = vec3(1, 0.5, 0.25) },
}, 4) --> vec3(1, 0.5, 0.25)
-- if vec3(0, 0, 0): It's still black: the colour is the one trace gives for the reflected ray.
-- if vec3(0.75, 0.85, 1): That's the sky, and behind the camera there's a sphere: the reflected ray is traced with all of the spheres.
-- else: The ray comes back and meets the sphere behind the camera, with the lamp in front of it: its colour, whole.

-- Off its own surface
trace(vec3(0.3, 0, 0), vec3(0, 0, -1), {
  { C = vec3(0, 0, -5), r = 1, mirror = true },
}, 4) --> vec3(0.75, 0.85, 1)
-- if vec3(0, 0, 0): Rounded, P is a hair under the mirror's surface, and the reflected ray meets it again and again. Start it a little further out, as the shadow ray: P + 0.001 * n.
-- else: The ray leaves this mirror sideways and meets nothing: the sky at the horizon.

-- No bounces left
trace(vec3(0, 0, 0), vec3(0, 0, -1), {
  { C = vec3(0, 0, -5), r = 1, mirror = true },
}, 0) --> vec3(0, 0, 0)
-- if vec3(0.75, 0.85, 1): With bounces at 0 the ray goes no further: black.
-- else: With bounces at 0 the ray goes no further: black.

-- Two mirrors face to face
trace(vec3(0, 0, 0), vec3(0, 0, -1), {
  { C = vec3(0, 0, -5), r = 1, mirror = true },
  { C = vec3(0, 0, 5), r = 1, mirror = true },
}, 4) --> vec3(0, 0, 0)
-- else: Between two mirrors the ray never gets out: each bounce has to leave one less, until none is left.
