-- Un rayo de sombra: de un punto a la lámpara, para ver si hay algo en medio.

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

--- start
-- Si hay algo entre P y la lámpara.
-- n: la normal en P.
function in_shadow(P, n, lamp, spheres)
  -- Te toca: un rayo de P a la lámpara, y lo más
  -- cercano con lo que choca.
  return false
end

--- solution
-- Si hay algo entre P y la lámpara.
-- n: la normal en P.
function in_shadow(P, n, lamp, spheres)
  local O = P + 0.001 * n                   -- un poco fuera de su propia superficie
  local t = nearest(O, lamp - O, spheres)   -- en t = 1 está en la lámpara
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

-- Con qué choca el rayo del píxel: el punto, la normal en él y la esfera.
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
-- Nada en medio
in_shadow(vec3(0, 0, 0), vec3(0, 1, 0), vec3(0, 5, 0), {}) --> false
-- if nil: Cuando no hay nada en medio, devuelve false.
-- else: No hay esferas: no puede haber nada en medio.

-- Una esfera en medio
in_shadow(vec3(3, 0, 0), vec3(0, 1, 0), vec3(3, 5, 0), {
  { C = vec3(3, 2.5, 0), r = 1 },
}) --> true
-- if false: El rayo hacia la lámpara choca con esta esfera. Va de P a la lámpara, lamp - P; y con eso, sin hacer que mida 1, la lámpara está en t = 1.
-- if nil: Cuando hay algo en medio, devuelve true.
-- else: A medio camino de la lámpara hay una esfera.

-- Una esfera más allá de la lámpara
in_shadow(vec3(0, 0, 0), vec3(0, 1, 0), vec3(0, 5, 0), {
  { C = vec3(0, 8, 0), r = 1 },
}) --> false
-- if true: Está detrás de la lámpara, en t = 1.4: solo lo que hay antes de t = 1 está en medio.
-- if nil: Cuando no hay nada en medio, devuelve false.
-- else: La esfera está detrás de la lámpara: no le quita luz a P.

-- Su propia superficie
in_shadow(vec3(0, -0.0001, 0), vec3(0, 1, 0), vec3(0, 5, 0), {
  { C = vec3(0, -1000, 0), r = 1000 },
}) --> false
-- if true: Por el redondeo, P queda un pelo por debajo de su propia superficie, y el rayo choca con ella al salir. Empieza un poco más afuera: P + 0.001 * n.
-- if nil: Cuando no hay nada en medio, devuelve false.
-- else: La única esfera es el suelo en el que está P: no está entre P y la lámpara.
