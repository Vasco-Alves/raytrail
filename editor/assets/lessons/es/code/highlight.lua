-- El brillo: la parte de la luz que depende de dónde está el ojo, con el vector que queda a
-- medio camino entre la luz y el ojo.

--- start
-- Cuánto brillo le llega al ojo de un punto, de 0 a 1.
-- n: la normal en él, l: hacia la luz, v: hacia el ojo.
-- Los tres tienen longitud 1.
function highlight(n, l, v, shininess)
  -- Te toca: h, a medio camino entre l y v y de
  -- longitud 1, y lo cerca que está de n, elevado a
  -- shininess. Si la luz está detrás, 0.
  return 0
end

--- solution
-- Cuánto brillo le llega al ojo de un punto, de 0 a 1.
-- n: la normal en él, l: hacia la luz, v: hacia el ojo.
-- Los tres tienen longitud 1.
function highlight(n, l, v, shininess)
  if dot(n, l) <= 0 then return 0 end   -- la luz está detrás
  local h = normalize(l + v)
  return dot(n, h) ^ shininess
end

--- picture
-- La misma bola tres veces, cada una más pulida que la anterior.
local eye, light = vec3(0, 0, 6), normalize(vec3(-0.55, 0.75, 0.75))
local balls = {
  { x = -0.88, shininess = 8 },
  { x = 0, shininess = 40 },
  { x = 0.88, shininess = 200 },
}
local radius, colour = 0.41, vec3(0.3, 0.52, 0.85)

-- Lo que ve el píxel: la normal ahí, la dirección del ojo y la bola.
local function seen(u, v)
  local D = normalize(vec3(u, v, 0) - eye)
  for i = 1, #balls do
    local oc = eye - vec3(balls[i].x, 0, 0)
    local b = dot(oc, D)
    local disc = b * b - dot(oc, oc) + radius * radius
    if disc > 0 then return (oc + (-b - sqrt(disc)) * D) / radius, -D, balls[i] end
  end
  return nil
end

function pixel(u, v)
  local n, to_eye, ball = seen(u, v)
  if not n then return 0.09, 0.11, 0.15 end
  local matte = colour * (0.2 + 0.8 * max(0, dot(n, light)))
  return matte + vec3(1, 1, 1) * highlight(n, light, to_eye, ball.shininess)
end

function probe(u, v)
  local n, to_eye, ball = seen(u, v)
  if not n then return "n", nil end
  return "n", n, "h", normalize(light + to_eye), "shininess", ball.shininess, "highlight", highlight(n, light, to_eye, ball.shininess)
end

--- checks
-- Tan lejos a un lado como al otro
highlight(vec3(0, 1, 0), vec3(-0.6, 0.8, 0), vec3(0.6, 0.8, 0), 40) --> 1
-- if 0: Aquí h cae justo sobre la normal. Su producto escalar es 1, y 1 elevado a lo que sea es 1.
-- if nil: No devuelve nada: tiene que devolver un número.
-- else: La luz y el ojo están a lo mismo de la normal, cada uno a su lado: h es la propia normal, y sale 1.

-- El ojo a un lado
highlight(vec3(0, 1, 0), vec3(0, 1, 0), vec3(0.8, 0.6, 0), 2) --> 0.8
-- if 0.894427: Eso es lo cerca que está h de n, n · h. Falta la potencia: ^ shininess.
-- if 1.788854: El pulido no multiplica: es la potencia, ^ shininess.
-- if 2.56: l + v no tiene longitud 1, y la que tiene se cuela en el producto escalar: normalize(l + v).
-- if 0.64: La mitad de l + v tampoco tiene longitud 1. normalize(l + v), sí.
-- if 0.36: Eso sale de v, con la normal o con el rayo reflejado. El que cuenta aquí es h, a medio camino entre l y v.
-- if 1: Eso es l con la normal. El que cuenta aquí es h, a medio camino entre l y v.
-- if nil: No devuelve nada: tiene que devolver un número.
-- else: h queda a medio camino entre l y v, con longitud 1; y la respuesta es dot(n, h) elevado a 2.

-- La luz detrás de la superficie
highlight(vec3(0, 1, 0), vec3(0.6, -0.8, 0), vec3(0, 1, 0), 2) --> 0
-- if 0.1: Con la luz detrás de la superficie, h aún puede quedar cerca de n. Mira antes dot(n, l): si no es mayor que 0, no hay brillo.
-- else: La luz está detrás de la superficie, con dot(n, l) negativo: no hay brillo.
