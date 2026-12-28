-- Qué píxeles cubre un triángulo: la misma pregunta, de qué lado, para cada una de sus aristas.

--- start
-- De qué lado de la arista de A a B está el punto P:
-- más de 0, a su izquierda; menos de 0, a su derecha.
function side(A, B, P)
  -- Te toca: el producto vectorial de B - A y P - A.
  return 0
end

-- Si P está dentro del triángulo A, B, C.
function inside(P, A, B, C)
  local ab = side(A, B, P)
  local bc = side(B, C, P)
  local ca = side(C, A, P)
  -- Te toca: ¿tienen los tres el mismo signo?
  return false
end

--- solution
-- De qué lado de la arista de A a B está el punto P:
-- más de 0, a su izquierda; menos de 0, a su derecha.
function side(A, B, P)
  return cross(B - A, P - A).z
end

-- Si P está dentro del triángulo A, B, C.
function inside(P, A, B, C)
  local ab = side(A, B, P)
  local bc = side(B, C, P)
  local ca = side(C, A, P)
  if ab > 0 and bc > 0 and ca > 0 then return true end
  return ab < 0 and bc < 0 and ca < 0
end

--- picture
-- Píxeles gordos, 32 por 18, para que se vean uno a uno. Los vértices del triángulo azul van
-- en sentido antihorario, y los del rojo, en sentido horario.
local size = 2 / 18
local blue = { vec3(-1.5, -0.62, 0), vec3(0.42, -0.8, 0), vec3(-0.62, 0.8, 0) }
local red = { vec3(0.3, 0.72, 0), vec3(1.62, 0.36, 0), vec3(0.86, -0.7, 0) }
local lights = { vec3(0.16, 0.03, 0.05), vec3(0.02, 0.13, 0.05), vec3(0.03, 0.06, 0.2) }

local function covers(t, P) return inside(P, t[1], t[2], t[3]) end

-- El color de un píxel, según su centro y nada más. Fuera, cada arista del azul ilumina un
-- poco lo que tiene a su izquierda.
local function colour_at(P)
  if covers(blue, P) then return vec3(0.35, 0.6, 0.9) end
  if covers(red, P) then return vec3(0.95, 0.45, 0.3) end
  local colour = vec3(0.07, 0.08, 0.11)
  for i = 1, 3 do
    if side(blue[i], blue[i % 3 + 1], P) > 0 then colour = colour + lights[i] end
  end
  return colour
end

local outlines = {}
for _, t in ipairs({ blue, red }) do
  for i = 1, 3 do
    local A, B = t[i], t[i % 3 + 1]
    outlines[#outlines + 1] = { x = A.x, y = A.y, dx = B.x - A.x, dy = B.y - A.y }
  end
end

local painted = {} -- cada píxel, una vez
function pixel(u, v)
  for i = 1, #outlines do
    local l = outlines[i]
    local px, py = u - l.x, v - l.y
    local s = (px * l.dx + py * l.dy) / (l.dx * l.dx + l.dy * l.dy)
    if s < 0 then s = 0 elseif s > 1 then s = 1 end
    px, py = px - s * l.dx, py - s * l.dy
    if px * px + py * py < 0.00006 then return 1, 1, 1 end
  end
  local column, row = floor(u / size), floor(v / size)
  local key = 100 * row + column
  painted[key] = painted[key] or colour_at(vec3((column + 0.5) * size, (row + 0.5) * size, 0))
  local x, y = u / size - column, v / size - row
  if x < 0.04 or x > 0.96 or y < 0.04 or y > 0.96 then return painted[key] * 0.7 end
  return painted[key]
end

function probe(u, v)
  local P = vec3((floor(u / size) + 0.5) * size, (floor(v / size) + 0.5) * size, 0)
  local t = u < 0.2 and blue or red
  return "side(A, B, P)", side(t[1], t[2], P), "side(B, C, P)", side(t[2], t[3], P),
    "side(C, A, P)", side(t[3], t[1], P), "inside", covers(t, P)
end

--- checks
-- A la izquierda de la arista
side(vec3(0, 0, 0), vec3(2, 0, 0), vec3(1, 3, 0)) --> 6
-- if 0: Sigue a 0. El número es la z de un producto vectorial: primero B - A y luego P - A.
-- if vec3(0, 0, 6): Eso es el vector entero. De él solo quieres la z: ponle .z detrás.
-- if -6: Tiene el signo contrario. Primero B - A y luego P - A: al revés, el producto vectorial apunta hacia el otro lado.
-- else: Aquí B - A es (2, 0, 0) y P - A, (1, 3, 0). La z de su producto vectorial es 2 * 3 - 0 * 1.

-- A su derecha
side(vec3(0, 0, 0), vec3(2, 0, 0), vec3(1, -3, 0)) --> -6
-- if 6: El signo es lo que dice de qué lado está: déjalo como sale.
-- else: La misma arista, con P al otro lado: el mismo número, pero negativo.

-- Una arista lejos del origen
side(vec3(1, 1, 0), vec3(3, 2, 0), vec3(2, 4, 0)) --> 5
-- if 8: Los dos vectores empiezan en A: son B - A y P - A, no B y P.
-- if 6: El segundo vector también empieza en A: es P - A, no P.
-- if 7: El primer vector también empieza en A: es B - A, no B.
-- else: Aquí B - A es (2, 1, 0) y P - A, (1, 3, 0): 2 * 3 - 1 * 1.

-- Dentro
inside(vec3(1, 1, 0), vec3(0, 0, 0), vec3(4, 0, 0), vec3(0, 4, 0)) --> true
-- if false: Aquí los tres números son 4, 8 y 4, todos positivos: P está dentro.
-- if nil: No devuelve nada: tiene que devolver true o false.
-- else: La respuesta es true o false, y aquí es true: los tres números son 4, 8 y 4.

-- Fuera
inside(vec3(3, 3, 0), vec3(0, 0, 0), vec3(4, 0, 0), vec3(0, 4, 0)) --> false
-- if true: Aquí son 12, -8 y 12: P está a la izquierda de dos aristas y a la derecha de la otra. Dentro, los tres tienen el mismo signo.
-- if nil: Fuera no devuelve nada: tiene que decir false.
-- else: Aquí son 12, -8 y 12. No tienen el mismo signo: es false.

-- El mismo triángulo, en sentido horario
inside(vec3(1, 1, 0), vec3(0, 0, 0), vec3(0, 4, 0), vec3(4, 0, 0)) --> true
-- if false: Con los vértices al revés, los tres números son -4, -8 y -4. Si los tres son negativos, también está dentro.
-- if nil: Aquí los tres son negativos, y no devuelve nada.
-- else: Aquí son -4, -8 y -4. Tienen el mismo signo: es true.

-- Fuera de él, en sentido horario
inside(vec3(3, 3, 0), vec3(0, 0, 0), vec3(0, 4, 0), vec3(4, 0, 0)) --> false
-- if true: Aquí son -12, 8 y -12: dos negativos y uno positivo. No tienen el mismo signo.
-- if nil: Fuera no devuelve nada: tiene que decir false.
-- else: Aquí son -12, 8 y -12. No tienen el mismo signo: es false.
