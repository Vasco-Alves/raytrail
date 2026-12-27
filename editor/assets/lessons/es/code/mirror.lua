-- Un espejo: el color del rayo reflejado, que se pide con la misma función.

--- given
-- Donde el rayo O + t * D choca con una esfera: el t del choque que ve la cámara, o nil.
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

-- La esfera más cercana con la que choca un rayo: su t y su número en la lista, o nil.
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

-- El color del cielo en la dirección D: blanco justo hacia abajo, azul justo hacia arriba.
function sky(D)
  local t = (normalize(D).y + 1) / 2
  return mix(vec3(1, 1, 1), vec3(0.5, 0.7, 1), t)
end

-- Cuánta luz de la lámpara recibe el punto P, de 0 a 1. n: la normal en él.
function light(P, n, lamp)
  return max(0, dot(n, normalize(lamp - P)))
end

-- Si hay algo entre P y la lámpara.
function in_shadow(P, n, lamp, spheres)
  local O = P + 0.001 * n
  local t = nearest(O, lamp - O, spheres)
  if t and t < 1 then return true end
  return false
end

lamp = vec3(-4, 6, 3)

-- Lo que se ve de una superficie mate en P: su color, según la luz que recibe.
function matte(P, n, colour, spheres)
  local k = 0
  if not in_shadow(P, n, lamp, spheres) then k = light(P, n, lamp) end
  return colour * (0.2 + 0.8 * k)
end

--- start
-- El color que trae de vuelta el rayo O + t * D.
-- bounces: en cuántos espejos más puede rebotar.
function trace(O, D, spheres, bounces)
  local t, which = nearest(O, D, spheres)
  if not t then return sky(D) end
  local s = spheres[which]
  local P = O + t * D
  local n = (P - s.C) / s.r

  if s.mirror then
    -- Te toca: el color que trae el rayo reflejado,
    -- si aún le quedan rebotes.
    return vec3(0, 0, 0)
  end
  return matte(P, n, s.colour, spheres)
end

--- solution
-- El color que trae de vuelta el rayo O + t * D.
-- bounces: en cuántos espejos más puede rebotar.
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
-- De frente a un espejo
trace(vec3(0, 0, 0), vec3(0, 0, -1), {
  { C = vec3(0, 0, -5), r = 1, mirror = true },
}, 4) --> vec3(0.75, 0.85, 1)
-- if vec3(0, 0, 0): Sigue negro: el color es el que da trace para el rayo reflejado.
-- else: El rayo vuelve por donde ha venido y no choca con nada: el cielo en el horizonte, a medio camino del blanco al azul.

-- Un espejo inclinado
trace(vec3(0, sqrt(0.5), 0), vec3(0, 0, -1), {
  { C = vec3(0, 0, -5), r = 1, mirror = true },
}, 4) --> vec3(0.5, 0.7, 1)
-- if vec3(0, 0, 0): Sigue negro: el color es el que da trace para el rayo reflejado.
-- if vec3(0.75, 0.85, 1): El rayo sale de este espejo recto hacia arriba: su nueva dirección es reflect(D, n).
-- else: Reflejado aquí, el rayo va recto hacia arriba: el azul de lo alto.

-- Una esfera en el espejo
trace(vec3(-4, 6, 0), vec3(0, 0, -1), {
  { C = vec3(-4, 6, -5), r = 1, mirror = true },
  { C = vec3(-4, 6, 6), r = 1, colour = vec3(1, 0.5, 0.25) },
}, 4) --> vec3(1, 0.5, 0.25)
-- if vec3(0, 0, 0): Sigue negro: el color es el que da trace para el rayo reflejado.
-- if vec3(0.75, 0.85, 1): Eso es el cielo, y detrás de la cámara hay una esfera: el rayo reflejado se traza con todas las esferas.
-- else: El rayo vuelve y choca con la esfera de detrás de la cámara, que tiene la lámpara enfrente: su color, entero.

-- Fuera de su propia superficie
trace(vec3(0.3, 0, 0), vec3(0, 0, -1), {
  { C = vec3(0, 0, -5), r = 1, mirror = true },
}, 4) --> vec3(0.75, 0.85, 1)
-- if vec3(0, 0, 0): Por el redondeo, P queda un pelo por debajo de la superficie del espejo, y el rayo reflejado choca con ella una y otra vez. Empiézalo un poco más afuera, como el rayo de sombra: P + 0.001 * n.
-- else: El rayo sale de este espejo hacia un lado y no choca con nada: el cielo en el horizonte.

-- Sin rebotes
trace(vec3(0, 0, 0), vec3(0, 0, -1), {
  { C = vec3(0, 0, -5), r = 1, mirror = true },
}, 0) --> vec3(0, 0, 0)
-- if vec3(0.75, 0.85, 1): Con bounces a 0, el rayo no sigue: negro.
-- else: Con bounces a 0, el rayo no sigue: negro.

-- Dos espejos frente a frente
trace(vec3(0, 0, 0), vec3(0, 0, -1), {
  { C = vec3(0, 0, -5), r = 1, mirror = true },
  { C = vec3(0, 0, 5), r = 1, mirror = true },
}, 4) --> vec3(0, 0, 0)
-- else: Entre dos espejos, el rayo no sale nunca: cada rebote tiene que dejar uno menos, hasta que no quede ninguno.
