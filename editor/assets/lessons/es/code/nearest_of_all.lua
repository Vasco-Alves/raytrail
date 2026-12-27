-- Muchas esferas y un rayo: el bucle que se queda con el choque más cercano.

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

-- El color del cielo en la dirección D: blanco justo hacia abajo, azul justo hacia arriba.
function sky(D)
  local t = (normalize(D).y + 1) / 2
  return mix(vec3(1, 1, 1), vec3(0.5, 0.7, 1), t)
end

-- Cuánta luz de la lámpara recibe el punto P, de 0 a 1. n: la normal en él.
function light(P, n, lamp)
  return max(0, dot(n, normalize(lamp - P)))
end

--- start
-- La esfera más cercana con la que choca el rayo
-- O + t * D: su t y su número en la lista, o nil.
function nearest(O, D, spheres)
  local best, which = math.huge, nil
  for i = 1, #spheres do
    local s = spheres[i]
    local t = hit_sphere(O, D, s.C, s.r)
    -- Te toca: ¿está más cerca que la mejor hasta
    -- ahora? Entonces guarda su t y su número, i.

  end
  if which then return best, which end
  return nil
end

--- solution
-- La esfera más cercana con la que choca el rayo
-- O + t * D: su t y su número en la lista, o nil.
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
-- Una esfera
nearest(vec3(0, 0, 0), vec3(0, 0, -1), {
  { C = vec3(0, 0, -5), r = 1 },
}) --> 4, 1
-- if nil: El rayo choca con ella en t = 4, y no se ha guardado nada: su t va en best y su número, en which. (Al empezar, best vale math.huge, más que cualquier número: todos los t son menores.)
-- if inf, 1: Se guarda su número, pero no su t: falta best = t.
-- else: Hay una esfera y el rayo choca con ella en t = 4: es la más cercana, la número 1.

-- La más cercana, primera de la lista
nearest(vec3(0, 0, 0), vec3(0, 0, -1), {
  { C = vec3(0, 0, -5), r = 1 },
  { C = vec3(0, 0, -10), r = 1 },
}) --> 4, 1
-- if 9, 2: Esa es la última encontrada, y está detrás de la otra: una nueva solo se guarda si su t es menor que best.
-- if 4, 2: El t está bien y el número no: se guardan los dos a la vez, o ninguno.
-- else: El rayo choca con ellas en t = 4 y en t = 9: la primera de la lista está delante.

-- La más cercana, última de la lista
nearest(vec3(0, 0, 0), vec3(0, 0, -1), {
  { C = vec3(0, 0, -10), r = 1 },
  { C = vec3(0, 0, -5), r = 1 },
}) --> 4, 2
-- if 9, 1: Esa es la primera encontrada: el bucle tiene que seguir hasta el final, y cambiar de opinión si otra está más cerca.
-- if 4, 1: El t está bien y el número no: se guardan los dos a la vez, o ninguno.
-- else: El rayo choca con ellas en t = 9 y en t = 4: la última de la lista está delante.

-- Una que no toca
nearest(vec3(0, 0, 0), vec3(0, 0, -1), {
  { C = vec3(5, 0, -3), r = 1 },
  { C = vec3(0, 0, -8), r = 1 },
}) --> 7, 2
-- else: El rayo no toca la primera, y con ella hit_sphere da nil: solo cuenta la segunda.

-- Ninguna
nearest(vec3(0, 0, 0), vec3(0, 1, 0), {
  { C = vec3(0, 0, -5), r = 1 },
}) --> nil
-- else: Este rayo va hacia arriba y no choca con nada: no hay nada que devolver.
