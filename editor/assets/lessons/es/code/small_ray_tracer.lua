-- El trazador de rayos entero de la lección, sin nada escrito en otra parte. Nada que
-- resolver.

--- start
-- UN RAYO Y UNA ESFERA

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

-- LA LUZ QUE TRAE

local lamp = vec3(-4, 6, 3)

function sky(D)
  local t = (normalize(D).y + 1) / 2
  return mix(vec3(1, 1, 1), vec3(0.5, 0.7, 1), t)
end

function light(P, n, lamp)
  return max(0, dot(n, normalize(lamp - P)))
end

function in_shadow(P, n, lamp, spheres)
  local O = P + 0.001 * n
  local t = nearest(O, lamp - O, spheres)
  if t and t < 1 then return true end
  return false
end

function matte(P, n, colour, spheres)
  local k = 0
  if not in_shadow(P, n, lamp, spheres) then k = light(P, n, lamp) end
  return colour * (0.2 + 0.8 * k)
end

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

-- LA ESCENA Y LA CÁMARA

local spheres = {
  { C = vec3(0, -1000, 0), r = 1000,
    colour = vec3(0.55, 0.65, 0.4) },
  { C = vec3(0, 1, -3), r = 1, mirror = true },
  { C = vec3(-1.9, 0.65, -2.4), r = 0.65,
    colour = vec3(0.35, 0.6, 0.9) },
  { C = vec3(1.6, 0.5, -1.6), r = 0.5,
    colour = vec3(0.95, 0.45, 0.3) },
}

function pixel(x, y)
  local O = vec3(0, 1.1, 1.5)
  local D = vec3(x, y - 0.15, -1.8)
  return trace(O, D, spheres, 4)
end

--- picture
