-- De los ejes de la cámara a la imagen: una división y una cuenta de píxeles.

--- start
-- Dónde cae un punto P de los ejes de la cámara en
-- una imagen de 640 por 360: su columna y su fila.
-- f: a qué distancia está la imagen, en píxeles.
function project(P, f)
  -- Te toca. Primero divide, entre lo lejos que está P:
  local x = P.x
  local y = P.y
  -- y luego cuenta desde la esquina de arriba a la
  -- izquierda. El centro es la columna 320, fila 180.
  return x, y
end

--- solution
-- Dónde cae un punto P de los ejes de la cámara en
-- una imagen de 640 por 360: su columna y su fila.
-- f: a qué distancia está la imagen, en píxeles.
function project(P, f)
  local x = f * P.x / -P.z
  local y = f * P.y / -P.z
  return 320 + x, 180 - y
end

--- picture
-- Un cubo en un suelo de baldosas, con líneas de vértice a vértice.
local eye, tilt, spin, f = vec3(0, 2.3, 4.2), 0.42, 0.5, 386

-- Un punto de la escena, en los ejes de la cámara.
local function seen(P)
  local d = P - eye
  return vec3(d.x, d.y * cos(tilt) - d.z * sin(tilt), d.y * sin(tilt) + d.z * cos(tilt))
end

local corners = {}
for i = 0, 7 do
  local x, y, z = i % 2 * 2 - 1, floor(i / 2) % 2 * 2 - 1, floor(i / 4) * 2 - 1
  corners[i] = seen(vec3(0.8 * (x * cos(spin) + z * sin(spin)), 0.8 + 0.8 * y, 0.8 * (z * cos(spin) - x * sin(spin))))
end

-- Las líneas, con los extremos donde los pone project: se calculan una vez.
local lines
local function add(P, Q, colour)
  local x1, y1 = project(P, f)
  local x2, y2 = project(Q, f)
  lines[#lines + 1] = { x = x1, y = y1, dx = x2 - x1, dy = y2 - y1, colour = colour }
end
local function draw()
  lines = {}
  for i = 0, 7 do
    for _, step in ipairs({ 1, 2, 4 }) do
      if floor(i / step) % 2 == 0 then add(corners[i], corners[i + step], vec3(0.95, 0.6, 0.35)) end
    end
  end
  for i = -4, 4 do
    add(seen(vec3(i, 0, -8)), seen(vec3(i, 0, 3)), vec3(0.32, 0.42, 0.55))
  end
  for i = -8, 3 do
    add(seen(vec3(-4, 0, i)), seen(vec3(4, 0, i)), vec3(0.32, 0.42, 0.55))
  end
end

function pixel(u, v)
  if not lines then draw() end
  local x, y = 320 + 180 * u, 180 - 180 * v
  for i = 1, #lines do
    local l = lines[i]
    local s = ((x - l.x) * l.dx + (y - l.y) * l.dy) / (l.dx * l.dx + l.dy * l.dy)
    if s ~= s or s < 0 then s = 0 elseif s > 1 then s = 1 end
    local ex, ey = x - l.x - s * l.dx, y - l.y - s * l.dy
    if ex * ex + ey * ey < (i <= 12 and 2.4 or 0.8) then return l.colour end
  end
  return 0.09, 0.11, 0.15
end

-- El vértice del cubo más cercano al ratón.
function probe(u, v)
  local best, P = math.huge, corners[0]
  for i = 0, 7 do
    local x, y = project(corners[i], f)
    local d = (x - 320 - 180 * u) ^ 2 + (y - 180 + 180 * v) ^ 2
    if d < best then best, P = d, corners[i] end
  end
  local x, y = project(P, f)
  return "P", P, "project(P, f)", x, y
end

--- checks
-- Justo enfrente
project(vec3(0, 0, -5), 100) --> 320, 180
-- if 0, 0: Esa es la esquina de arriba a la izquierda. Lo que está justo enfrente cae en el centro: columna 320, fila 180.
-- if 180, 320: Primero va la columna, y luego la fila.
-- else: En el eje, x e y valen 0, y cae justo en el centro: columna 320, fila 180.

-- A la derecha
project(vec3(1, 0, -2), 100) --> 370, 180
-- if 270, 180: Cae a la izquierda. La cámara mira hacia -z, así que lo que tiene delante tiene una P.z negativa: divide entre -P.z.
-- if 420, 180: Falta la división: está 2 por delante, así que cae a la mitad de distancia del centro que si estuviera a 1.
-- if 321, 180: x sigue siendo P.x: es f * P.x / -P.z.
-- if 320.5, 180: Falta f: es f * P.x / -P.z.
-- if 50, 0: Eso es lo que se aparta del centro. Las columnas se cuentan desde la izquierda: suma 320.
-- else: x es 100 * 1 / 2, 50 píxeles a la derecha del centro.

-- Hacia arriba
project(vec3(0, 1, -2), 100) --> 320, 130
-- if 320, 230: Cae por debajo del centro. Las filas se cuentan desde arriba: cuanto más alto está, menos son. 180 - y.
-- else: y es 100 * 1 / 2, 50 píxeles por encima del centro: fila 130.

-- El doble de lejos
project(vec3(1, 1, -4), 100) --> 345, 155
-- else: Al doble de distancia, la mitad de lejos del centro: 25 píxeles.

-- El vértice Q de la casa
project(vec3(2.09, 0.89, -6.88), 386) --> 437.26, 130.07
-- else: Es el vértice del paso anterior, visto por su cámara: columna 437, fila 130.
