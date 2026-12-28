-- The first ray tracer, whole: a ray for each pixel, the hit, and the normal there, shown
-- as a colour. Nothing to solve.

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
local C, r = vec3(0, 0, -2.6), 1    -- the sphere

function pixel(x, y)
  -- The pixel's ray, and where it meets the sphere.
  local O, D = vec3(0, 0, 0), vec3(x, y, -1.6)
  local t = hit_sphere(O, D, C, r)
  if not t then
    return mix(vec3(1, 1, 1), vec3(0.5, 0.7, 1), (y + 1) / 2)
  end

  local P = O + t * D               -- the point it lands on
  local n = (P - C) / r             -- the normal there
  return (n + 1) / 2                -- its three parts, as a colour
end

--- picture
