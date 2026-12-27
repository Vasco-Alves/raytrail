-- El primer trazador de rayos, entero: un rayo por cada píxel, el choque, y la normal en él,
-- como un color. Nada que resolver.

--- given
-- Rayo: O + t * D.  Esfera: centro C, radio r.
-- Devuelve el t del choque que ve la cámara, o nil.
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
local C, r = vec3(0, 0, -2.6), 1    -- la esfera

function pixel(x, y)
  -- El rayo del píxel, y dónde choca con la esfera.
  local O, D = vec3(0, 0, 0), vec3(x, y, -1.6)
  local t = hit_sphere(O, D, C, r)
  if not t then
    return mix(vec3(1, 1, 1), vec3(0.5, 0.7, 1), (y + 1) / 2)
  end

  local P = O + t * D               -- el punto donde cae
  local n = (P - C) / r             -- la normal en él
  return (n + 1) / 2                -- sus tres partes, como un color
end

--- picture
