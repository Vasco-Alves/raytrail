-- La prueba de profundidad: un píxel recuerda a qué distancia está lo que muestra, y solo lo
-- que está más cerca se pinta encima.

--- given
-- De qué lado de la arista de A a B está el punto P: más de 0, a su izquierda.
function side(A, B, P)
  return cross(B - A, P - A).z
end

-- Los pesos de P en el triángulo A, B, C.
function weights(P, A, B, C)
  local whole = side(A, B, C)
  local a = side(B, C, P) / whole
  local b = side(C, A, P) / whole
  local c = side(A, B, P) / whole
  return a, b, c
end

-- Lo que traen los vértices, mezclado según los pesos.
function blend(a, b, c, va, vb, vc)
  return a * va + b * vb + c * vc
end

-- Un píxel y las superficies que lo cubren, una detrás de otra. Devuelve lo que le queda al
-- píxel: su color y a qué distancia está.
function paint(surfaces)
  local pixel = { colour = "sky", z = math.huge }
  for i = 1, #surfaces do
    cover(pixel, surfaces[i].colour, surfaces[i].z)
  end
  return pixel.colour, pixel.z
end

--- start
-- Un triángulo cubre este píxel, a una distancia z.
-- pixel.colour es lo que muestra el píxel, y pixel.z,
-- a qué distancia está: math.huge, si es el cielo.
function cover(pixel, colour, z)
  -- Te toca: solo si está más cerca que eso. Y
  -- entonces, guarda también a qué distancia está.
  pixel.colour = colour
end

--- solution
-- Un triángulo cubre este píxel, a una distancia z.
-- pixel.colour es lo que muestra el píxel, y pixel.z,
-- a qué distancia está: math.huge, si es el cielo.
function cover(pixel, colour, z)
  if z < pixel.z then
    pixel.colour = colour
    pixel.z = z
  end
end

--- picture
-- Tres triángulos, cada uno con un extremo cerca y el otro lejos, de modo que cada uno tapa el
-- extremo lejano de otro. La z de un vértice es a qué distancia está.
local triangles = {}
local colours = { vec3(0.35, 0.6, 0.9), vec3(0.95, 0.45, 0.3), vec3(0.45, 0.75, 0.5) }
for i = 1, 3 do
  local turn = (i - 1) * 2 * pi / 3
  local function corner(x, y, z)
    return vec3(x * cos(turn) - y * sin(turn), x * sin(turn) + y * cos(turn) - 0.03, z)
  end
  local A, B, C = corner(-0.56, -0.62, 2), corner(0.92, -0.38, 9), corner(-0.74, 0.02, 2)
  triangles[i] = { A = A, B = B, C = C, colour = colours[i],
    left = min(A.x, B.x, C.x), right = max(A.x, B.x, C.x), low = min(A.y, B.y, C.y), high = max(A.y, B.y, C.y) }
end

-- A qué distancia está el triángulo t en (u, v), o nil si no está ahí.
local function distance(t, u, v)
  if u < t.left or u > t.right or v < t.low or v > t.high then return nil end
  local a, b, c = weights(vec3(u, v, 0), t.A, t.B, t.C)
  if a < 0 or b < 0 or c < 0 then return nil end
  return blend(a, b, c, t.A.z, t.B.z, t.C.z)
end

-- Un triángulo detrás de otro, en un orden que se equivoca dos veces.
function pixel(u, v)
  local spot = { colour = vec3(0.09, 0.11, 0.15), z = math.huge }
  for i = 3, 1, -1 do
    local z = distance(triangles[i], u, v)
    if z then cover(spot, triangles[i].colour * (1.15 - 0.07 * z), z) end
  end
  return spot.colour
end

function probe(u, v)
  local spot, shown = { z = math.huge }, {}
  for i = 3, 1, -1 do
    local z = distance(triangles[i], u, v)
    if z then
      cover(spot, i, z)
      shown[#shown + 1] = "z"
      shown[#shown + 1] = z
    end
  end
  shown[#shown + 1] = "pixel.z"
  shown[#shown + 1] = spot.z
  return table.unpack(shown)
end

--- checks
-- Una superficie sola
paint({ { colour = "blue", z = 5 } }) --> "blue", 5
-- if "blue", inf: Está pintada, pero no se guarda a qué distancia está: pixel.z = z.
-- if "sky", inf: El píxel sigue como estaba. Al principio, pixel.z es math.huge, más lejos que cualquier cosa: toda superficie está más cerca, y pixel.colour tiene que cambiar.
-- if "sky", 5: Se guarda a qué distancia está. Falta el color: pixel.colour = colour.
-- else: Solo había cielo, y se pinta: al píxel le quedan "blue" y 5.

-- Primero la lejana
paint({
  { colour = "blue", z = 5 },
  { colour = "red", z = 3 },
}) --> "red", 3
-- if "blue", 5: La roja está a 3, más cerca que la azul, que está a 5: va encima.
-- if "red", 5: Se ve la roja, y lo que hay guardado es a qué distancia estaba la azul. El color y la distancia cambian a la vez.
-- if "red", inf: No se guarda a qué distancia está: pixel.z = z.
-- else: La roja está más cerca: al píxel le quedan "red" y 3.

-- Primero la cercana
paint({
  { colour = "red", z = 3 },
  { colour = "blue", z = 5 },
}) --> "red", 3
-- if "blue", 5: Queda la última que se ha pintado, y está detrás de la otra: encima solo va lo que está más cerca.
-- if "blue", inf: Queda la última que se ha pintado, y está detrás de la otra: encima solo va lo que está más cerca.
-- if "red", inf: No se guarda ninguna distancia: pixel.z = z.
-- if "red", 5: El color está bien, pero la distancia es la de la otra: solo se guarda cuando se pinta.
-- else: La azul llega después y está más lejos: no cambia nada.

-- Tres
paint({
  { colour = "blue", z = 4 },
  { colour = "red", z = 2 },
  { colour = "green", z = 3 },
}) --> "red", 2
-- if "green", 3: La verde está más cerca que la primera, pero no que lo que se ve, que está a 2: esa es la distancia con la que hay que comparar.
-- else: La más cercana de las tres es la roja, a 2, lleguen en el orden que lleguen.
