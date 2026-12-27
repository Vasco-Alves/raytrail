-- A scene is a list of spheres, and the ground, one more: so big that it looks flat.
-- Nothing to solve.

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
local lamp = vec3(-4, 6, 3)

local spheres = {
  { C = vec3(0, -1000, 0), r = 1000,        -- the ground
    colour = vec3(0.55, 0.65, 0.4) },
  { C = vec3(0, 1, -3), r = 1,
    colour = vec3(0.8, 0.7, 0.35) },
  { C = vec3(-1.9, 0.65, -2.4), r = 0.65,
    colour = vec3(0.35, 0.6, 0.9) },
  { C = vec3(1.6, 0.5, -1.6), r = 0.5,
    colour = vec3(0.95, 0.45, 0.3) },
}

function pixel(x, y)
  local O = vec3(0, 1.1, 1.5)               -- the camera
  local D = vec3(x, y - 0.15, -1.8)
  local t, which = nearest(O, D, spheres)
  if not t then return sky(D) end

  local s = spheres[which]
  local P = O + t * D
  local n = (P - s.C) / s.r
  return s.colour * (0.2 + 0.8 * light(P, n, lamp))
end

--- picture
