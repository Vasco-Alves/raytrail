-- La pregunta del mapa de sombras: ¿guardó la vista de la luz algo más cercano que este
-- punto?

--- given
-- Lo que guarda un mapa en la columna i y la fila j, contadas las dos desde 0.
function texel(map, i, j)
  return map[j + 1][i + 1]
end

--- start
-- Si un punto está en sombra. x, y: dónde cae en el
-- mapa, de 0 a 1. distance: a qué distancia del mapa
-- está. El mapa mide tantos téxeles de ancho como de
-- alto.
function in_shadow(x, y, distance, map, margin)
  local size = #map
  -- Te toca: en qué columna y en qué fila cae, y si
  -- está más lejos que lo que hay guardado ahí.
  return false
end

--- solution
-- Si un punto está en sombra. x, y: dónde cae en el
-- mapa, de 0 a 1. distance: a qué distancia del mapa
-- está. El mapa mide tantos téxeles de ancho como de
-- alto.
function in_shadow(x, y, distance, map, margin)
  local size = #map
  local i, j = floor(x * size), floor(y * size)
  return distance > texel(map, i, j) + margin
end

--- picture
-- Las bolas del trazador pequeño, con un sol: de su lado, un mapa de 7 unidades de ancho.
local sun = normalize(vec3(-0.62, 0.6, 0.5))
local across = normalize(cross(vec3(0, 1, 0), sun))
local up = cross(sun, across)
local middle, SIZE, WIDTH, FAR = vec3(0.35, 0.5, -2.3), 128, 7, 8
local spheres = {
  { C = vec3(0, 1, -3), r = 1, colour = vec3(0.8, 0.7, 0.35) },
  { C = vec3(-1.9, 0.65, -2.4), r = 0.65, colour = vec3(0.35, 0.6, 0.9) },
  { C = vec3(1.6, 0.5, -1.6), r = 0.5, colour = vec3(0.95, 0.45, 0.3) },
}
local ground = vec3(0.55, 0.65, 0.4)

-- Dónde cae P en el mapa, y a qué distancia de él.
local function from_sun(P)
  local d = P - middle
  return dot(d, across) / WIDTH + 0.5, dot(d, up) / WIDTH + 0.5, FAR - dot(d, sun)
end

-- El mapa, dibujado una vez antes de la imagen: lo primero que ve cada téxel, desde su centro.
local map
local function draw_map()
  map = {}
  local balls = {}
  for i = 1, #spheres do
    local x, y, distance = from_sun(spheres[i].C)
    balls[i] = { x = x * WIDTH, y = y * WIDTH, distance = distance, r2 = spheres[i].r ^ 2 }
  end
  for j = 1, SIZE do
    local row, y = {}, (j - 0.5) / SIZE * WIDTH
    local ground = (middle.y + (y - WIDTH / 2) * up.y + FAR * sun.y) / sun.y
    for i = 1, SIZE do
      local best, x = ground, (i - 0.5) / SIZE * WIDTH
      for k = 1, #balls do
        local b = balls[k]
        local ex, ey = x - b.x, y - b.y
        local high = b.r2 - ex * ex - ey * ey
        if high > 0 then
          local distance = b.distance - sqrt(high)
          if distance < best then best = distance end
        end
      end
      row[i] = best
    end
    map[j] = row
  end
end

-- Lo que ve el píxel: su punto, la normal ahí y su color.
local function seen(u, v)
  local O, D = vec3(0, 2.1, 4.4), normalize(vec3(u, v - 0.6, -2.9))
  local best, P, n, colour = math.huge, nil, nil, nil
  if D.y < 0 then best, n, colour = -O.y / D.y, vec3(0, 1, 0), ground end
  for i = 1, #spheres do
    local s = spheres[i]
    local oc = O - s.C
    local b = dot(oc, D)
    local disc = b * b - dot(oc, oc) + s.r * s.r
    if disc > 0 and -b - sqrt(disc) < best then
      best, colour = -b - sqrt(disc), s.colour
      n = (oc + best * D) / s.r
    end
  end
  if not n then return nil end
  return O + best * D, n, colour
end

-- El margen: cuanto más se inclina una superficie respecto al sol, más trozo de ella abarca un téxel.
local function margin(k)
  return 0.012 + 0.04 * sqrt(1 - k * k) / k
end

function pixel(u, v)
  if not map then draw_map() end
  local P, n, colour = seen(u, v)
  if not P then return mix(vec3(1, 1, 1), vec3(0.5, 0.7, 1), (v + 1) / 2) end
  local k = max(0, dot(n, sun))
  local x, y, distance = from_sun(P)
  if k > 0 and x >= 0 and x < 1 and y >= 0 and y < 1 and in_shadow(x, y, distance, map, margin(k)) then k = 0 end
  return colour * (0.2 + 0.8 * k)
end

function probe(u, v)
  if not map then draw_map() end
  local P, n = seen(u, v)
  if not P then return "distance", nil end
  local x, y, distance = from_sun(P)
  if x < 0 or x >= 1 or y < 0 or y >= 1 then return "distance", distance, "kept", nil end
  return "distance", distance, "kept", texel(map, floor(x * SIZE), floor(y * SIZE)), "in_shadow", in_shadow(x, y, distance, map, margin(max(0.05, dot(n, sun))))
end

--- checks
-- Detrás de algo más cercano
in_shadow(0.8, 0.3, 5, {
  { 9, 2 },
  { 9, 9 },
}, 0.1) --> true
-- if false: Cae en la columna 1, fila 0: 0.8 * 2 y 0.3 * 2, redondeados hacia abajo. Lo que hay guardado ahí es 2, y el punto está a 5: hay algo en medio.
-- if nil: No devuelve nada: tiene que devolver true o false.
-- else: La respuesta es true o false, y aquí es true: el téxel guarda un 2, y el punto está a 5.

-- Lo que ve la luz
in_shadow(0.3, 0.8, 5.04, {
  { 9, 2 },
  { 5, 2 },
}, 0.1) --> false
-- if true: Está 0.04 más lejos que lo que guarda su téxel, columna 0, fila 1: es su propia superficie. Solo está en sombra si pasa del margen.
-- if nil: No devuelve nada: tiene que devolver true o false.
-- else: La respuesta es true o false, y aquí es false: pasa de lo guardado, pero no del margen.

-- Cerca del borde de un téxel
in_shadow(0.7, 0.2, 5, {
  { 9, 9, 9, 2 },
  { 9, 9, 9, 2 },
  { 9, 9, 9, 9 },
  { 9, 9, 9, 9 },
}, 0.1) --> false
-- if true: 0.7 * 4 es 2.8, y eso todavía queda dentro de la columna 2: se redondea hacia abajo, con floor.
-- if nil: No devuelve nada: tiene que devolver true o false.
-- else: La respuesta es true o false, y aquí es false: la columna 2, fila 0, guarda un 9.
