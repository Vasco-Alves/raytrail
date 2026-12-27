-- Cuánta luz le llega a un punto de una lámpara: el coseno del ángulo entre la normal y la
-- dirección hacia la lámpara, y nada por detrás.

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
-- Cuánta luz de la lámpara recibe el punto P,
-- de 0 a 1. n: la normal en él.
function light(P, n, lamp)
  -- Te toca: la dirección hacia la lámpara, y su
  -- producto escalar con la normal.
  return 1
end

--- solution
-- Cuánta luz de la lámpara recibe el punto P,
-- de 0 a 1. n: la normal en él.
function light(P, n, lamp)
  local l = normalize(lamp - P)   -- la dirección hacia la lámpara
  return max(0, dot(n, l))        -- por detrás, nada
end

--- picture
local O, C, r = vec3(0, 0, 0), vec3(0, 0, -2.6), 1
local lamp = vec3(-2.5, 3, 0.5)

function pixel(x, y)
  local D = vec3(x, y, -1.6)
  local t = hit_sphere(O, D, C, r)
  if not t then return 0.13, 0.17, 0.28 end
  local P = O + t * D
  return vec3(1, 0.65, 0.3) * light(P, (P - C) / r, lamp)
end

function probe(x, y)
  local D = vec3(x, y, -1.6)
  local t = hit_sphere(O, D, C, r)
  if not t then return "t", nil end
  local P = O + t * D
  local n = (P - C) / r
  return "P", P, "n", n, "light(P, n, lamp)", light(P, n, lamp)
end

--- checks
-- La lámpara, justo encima
light(vec3(0, 0, 0), vec3(0, 1, 0), vec3(0, 4, 0)) --> 1
-- if 4: La lámpara está a 4, y la dirección hacia ella tiene que medir 1: normalize.
-- if 0: La dirección va del punto a la lámpara: lamp - P.
-- if -1: La dirección va del punto a la lámpara: lamp - P.
-- else: La normal apunta justo a la lámpara: recibe toda su luz, 1.

-- La lámpara, a un lado
light(vec3(0, 1, 0), vec3(0, 1, 0), vec3(3, 5, 0)) --> 0.8
-- if 1: Aquí la luz llega inclinada: es el producto escalar el que dice cuánta queda.
-- if 4: De P a la lámpara hay 5, y la dirección tiene que medir 1: normalize.
-- if 0.8575: La dirección empieza en el punto: primero lamp - P, y después normalize.
-- if 0: La dirección va del punto a la lámpara: lamp - P.
-- else: De P a la lámpara va (3, 4, 0), que mide 5: normalizado, (0.6, 0.8, 0).

-- La lámpara, detrás
light(vec3(0, 0, 0), vec3(0, 1, 0), vec3(0, -3, 0)) --> 0
-- if -1: Por debajo de cero, la lámpara está detrás de la superficie: con max(0, ...) se queda en cero.
-- if 1: La lámpara está al otro lado de la superficie: aquí no llega nada de su luz.
-- else: La lámpara está detrás de la superficie: aquí no llega nada de su luz.

-- En otro sitio
light(vec3(2, 1, -4), vec3(1, 0, 0), vec3(8, 9, -4)) --> 0.6
-- if 6: La dirección tiene que medir 1: normalize.
-- else: De P a la lámpara va (6, 8, 0), que mide 10: normalizado, (0.6, 0.8, 0).
