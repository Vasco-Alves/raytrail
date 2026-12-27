-- Many spheres and one ray: the loop that keeps the nearest hit.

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
-- The nearest sphere the ray O + t * D meets:
-- its t and its number in the list, or nil.
function nearest(O, D, spheres)
  local best, which = math.huge, nil
  for i = 1, #spheres do
    local s = spheres[i]
    local t = hit_sphere(O, D, s.C, s.r)
    -- Your turn: is this one nearer than the best
    -- so far? Then keep its t and its number, i.

  end
  if which then return best, which end
  return nil
end

--- solution
-- The nearest sphere the ray O + t * D meets:
-- its t and its number in the list, or nil.
function nearest(O, D, spheres)
  local best, which = math.huge, nil
  for i = 1, #spheres do
    local s = spheres[i]
    local t = hit_sphere(O, D, s.C, s.r)
    if t and t < best then
      best, which = t, i
    end
  end
  if which then return best, which end
  return nil
end

--- picture
local O, lamp = vec3(0, 0, 0), vec3(-4, 6, 3)
local spheres = {
  { C = vec3(0.1, 0.1, -5), r = 1.1, colour = vec3(0.45, 0.75, 0.5) },
  { C = vec3(-0.95, -0.15, -4), r = 0.75, colour = vec3(0.35, 0.6, 0.9) },
  { C = vec3(1.1, -0.2, -4.2), r = 0.8, colour = vec3(0.95, 0.45, 0.3) },
  { C = vec3(1.9, 0.6, -7), r = 1.4, colour = vec3(0.8, 0.7, 0.35) },
}

function pixel(x, y)
  local D = vec3(x, y, -2.2)
  local t, which = nearest(O, D, spheres)
  if not t then return sky(D) end
  local s = spheres[which]
  local P = O + t * D
  return s.colour * (0.2 + 0.8 * light(P, (P - s.C) / s.r, lamp))
end

function probe(x, y)
  local D = vec3(x, y, -2.2)
  local t, which = nearest(O, D, spheres)
  return "D", D, "t", t, "number", which
end

--- checks
-- One sphere
nearest(vec3(0, 0, 0), vec3(0, 0, -1), {
  { C = vec3(0, 0, -5), r = 1 },
}) --> 4, 1
-- if nil: The ray meets it at t = 4, and nothing was kept: its t goes in best and its number in which. (To begin with best is math.huge, more than any number: every t is less.)
-- if inf, 1: Its number is kept, but not its t: best = t is missing.
-- else: There's one sphere and the ray meets it at t = 4: it's the nearest, number 1.

-- The nearest, first in the list
nearest(vec3(0, 0, 0), vec3(0, 0, -1), {
  { C = vec3(0, 0, -5), r = 1 },
  { C = vec3(0, 0, -10), r = 1 },
}) --> 4, 1
-- if 9, 2: That's the last one found, and it's behind the other: a new one is kept only if its t is less than best.
-- if 4, 2: The t is right and the number isn't: both are kept at the same time, or neither.
-- else: The ray meets them at t = 4 and at t = 9: the first of the list is in front.

-- The nearest, last in the list
nearest(vec3(0, 0, 0), vec3(0, 0, -1), {
  { C = vec3(0, 0, -10), r = 1 },
  { C = vec3(0, 0, -5), r = 1 },
}) --> 4, 2
-- if 9, 1: That's the first one found: the loop has to go on to the end, and change its mind if another is nearer.
-- if 4, 1: The t is right and the number isn't: both are kept at the same time, or neither.
-- else: The ray meets them at t = 9 and at t = 4: the last of the list is in front.

-- One of them missed
nearest(vec3(0, 0, 0), vec3(0, 0, -1), {
  { C = vec3(5, 0, -3), r = 1 },
  { C = vec3(0, 0, -8), r = 1 },
}) --> 7, 2
-- else: The ray doesn't meet the first, and hit_sphere gives nil for it: only the second counts.

-- None
nearest(vec3(0, 0, 0), vec3(0, 1, 0), {
  { C = vec3(0, 0, -5), r = 1 },
}) --> nil
-- else: This ray goes up and meets nothing: there's nothing to return.
