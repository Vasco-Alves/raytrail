-- La misma escena dibujada de las dos maneras, con los dos programas de quien lee: con rayos
-- a la izquierda, y con triángulos a la derecha. Nada que resolver.

--- given
-- EL TRAZADOR DE RAYOS PEQUEÑO, como estaba. Solo le falta el color: ahora lo comparten las
-- dos maneras.
local function hit_sphere(O, D, C, r)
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

local function nearest(O, D, spheres)
  local best, which = math.huge, nil
  for i = 1, #spheres do
    local s = spheres[i]
    local t = hit_sphere(O, D, s.C, s.r)
    if t and t < best then best, which = t, i end
  end
  if which then return best, which end
  return nil
end

function sky(D)
  local t = (normalize(D).y + 1) / 2
  return mix(vec3(1, 1, 1), vec3(0.5, 0.7, 1), t)
end

function trace(O, D, spheres, lamp, bounces)
  local t, which = nearest(O, D, spheres)
  if not t then return sky(D) end
  local s = spheres[which]
  local P = O + t * D
  local n = (P - s.C) / s.r

  if s.mirror then
    if bounces == 0 then return vec3(0, 0, 0) end
    return trace(P + 0.001 * n, reflect(D, n), spheres, lamp, bounces - 1)
  end
  local start = P + 0.001 * n
  local hit = nearest(start, lamp - start, spheres)
  return shade(P, n, O, lamp, s, hit and hit < 1)
end

-- LA ESCENA, CORTADA EN TRIÁNGULOS. Cada vértice tiene su sitio, P, y su normal, n.
function cut(spheres, slices)
  local triangles = {}
  local function add(s, A, B, C, D)
    triangles[#triangles + 1] = { s = s, A = A, B = B, C = C }
    triangles[#triangles + 1] = { s = s, A = A, B = C, C = D }
  end

  for k = 2, #spheres do
    local s = spheres[k]
    local function corner(i, j)
      local a, b = 2 * pi * i / slices, 2 * pi * j / slices
      local n = vec3(sin(b) * sin(a), cos(b), sin(b) * cos(a))
      return { P = s.C + s.r * n, n = n }
    end
    for i = 0, slices - 1 do
      for j = 0, slices / 2 - 1 do
        add(s, corner(i, j), corner(i, j + 1), corner(i + 1, j + 1), corner(i + 1, j))
      end
    end
  end

  -- El suelo es plano, y solo llega adonde ve la cámara: así no hay nada que recortar.
  local function flat(x, z) return { P = vec3(x, 0, z), n = vec3(0, 1, 0) } end
  add(spheres[1], flat(-40, 0.5), flat(40, 0.5), flat(40, -22), flat(-40, -22))
  return triangles
end

--- start
local W, H = 160, 90     -- los píxeles de la imagen, gordos
local SIZE = 96          -- los téxeles del mapa de sombras
local split = 0          -- dónde acaban los rayos (-1.8 a 1.8)

-- LA ESCENA

local eye, lamp = vec3(0, 1.1, 1.5), vec3(-4, 6, 3)
local spheres = {
  { C = vec3(0, -1000, 0), r = 1000,
    colour = vec3(0.55, 0.65, 0.4) },
  { C = vec3(0, 1, -3), r = 1, mirror = true },
  { C = vec3(-1.9, 0.65, -2.4), r = 0.65,
    colour = vec3(0.35, 0.6, 0.9), shininess = 60 },
  { C = vec3(1.6, 0.5, -1.6), r = 0.5,
    colour = vec3(0.95, 0.45, 0.3), shininess = 60 },
}
local triangles = cut(spheres, 16)   -- bolas de 16 gajos

-- ¿DE QUÉ COLOR ES? IGUAL PARA LAS DOS MANERAS

function highlight(n, l, v, shininess)
  if dot(n, l) <= 0 then return 0 end
  return dot(n, normalize(l + v)) ^ shininess
end

function shade(P, n, from, lamp, s, dark)
  if dark then return 0.2 * s.colour end
  local l, v = normalize(lamp - P), normalize(from - P)
  local c = s.colour * (0.2 + 0.8 * max(0, dot(n, l)))
  if not s.shininess then return c end
  return c + vec3(1, 1, 1) * highlight(n, l, v, s.shininess)
end

-- ¿EN QUÉ PÍXEL CAE UN PUNTO?

-- Una cámara: da la columna y la fila donde cae un
-- punto, y a qué distancia está, z.
function camera(from, at, f, column, row)
  local back = normalize(from - at)
  local right = normalize(cross(vec3(0, 1, 0), back))
  local up = cross(back, right)
  return function(P)
    local d = P - from
    local z = -dot(d, back)
    return vec3(column + f * dot(d, right) / z,
                row + f * dot(d, up) / z, z)
  end
end

-- Dos: la del ojo y la de la lámpara.
local from_eye = camera(eye, eye - vec3(0, 0, 1),
                        0.9 * H, 0.5 * W, 0.575 * H)
local from_lamp = camera(lamp, vec3(0, 0.4, -2.5),
                         1.35 * SIZE, SIZE / 2, SIZE / 2)

-- ¿QUÉ PÍXELES CUBRE UN TRIÁNGULO?

function side(A, B, P)      -- la z del producto vectorial
  return (B.x - A.x) * (P.y - A.y)
       - (B.y - A.y) * (P.x - A.x)
end

-- En perspectiva: cada peso, dividido por lo lejos que
-- está su vértice, y los tres ajustados para sumar 1.
function weights(P, A, B, C)
  local a = side(B, C, P) / A.z
  local b = side(C, A, P) / B.z
  local c = side(A, B, P) / C.z
  local whole = a + b + c
  return a / whole, b / whole, c / whole
end

function blend(a, b, c, va, vb, vc)
  return a * va + b * vb + c * vc
end

function cover(pixel, triangle, z)
  if z < pixel.z then
    pixel.triangle = triangle
    pixel.z = z
  end
end

-- Lo que ve una cámara: para cada píxel, el triángulo
-- más cercano, y a qué distancia está ahí.
function draw(see, columns, rows)
  local pixels = {}
  for i = 0, columns * rows - 1 do
    pixels[i] = { z = math.huge }
  end
  for _, t in ipairs(triangles) do
    local A, B, C = see(t.A.P), see(t.B.P), see(t.C.P)
    if side(A, B, C) > 0 then            -- mira hacia aquí
      -- Su caja, o lo que cabe de ella en la imagen.
      local x0 = max(floor(min(A.x, B.x, C.x)), 0)
      local x1 = min(floor(max(A.x, B.x, C.x)), columns - 1)
      local y0 = max(floor(min(A.y, B.y, C.y)), 0)
      local y1 = min(floor(max(A.y, B.y, C.y)), rows - 1)
      for y = y0, y1 do
        for x = x0, x1 do
          local centre = { x = x + 0.5, y = y + 0.5 }
          local a, b, c = weights(centre, A, B, C)
          if a >= 0 and b >= 0 and c >= 0 then
            local z = blend(a, b, c, A.z, B.z, C.z)
            cover(pixels[y * columns + x], t, z)
          end
        end
      end
    end
  end
  return pixels
end

-- LA IMAGEN, DE LAS DOS MANERAS

local image, map            -- lo que ve el ojo, y la lámpara

function in_shadow(P, n)
  local p = from_lamp(P + 0.06 * n)  -- algo separado de su superficie
  local i, j = floor(p.x), floor(p.y)
  if min(i, j) < 0 or max(i, j) >= SIZE then return false end
  return p.z > map[j * SIZE + i].z + 0.06
end

function by_triangles(i, j, D)
  local t = image[j * W + i].triangle
  if not t then return sky(D) end
  local a, b, c = weights({ x = i + 0.5, y = j + 0.5 },
    from_eye(t.A.P), from_eye(t.B.P), from_eye(t.C.P))
  local P = blend(a, b, c, t.A.P, t.B.P, t.C.P)
  local n = normalize(blend(a, b, c, t.A.n, t.B.n, t.C.n))
  -- No puede preguntar qué hay en el espejo. El cielo sí
  -- lo sabe.
  if t.s.mirror then return sky(reflect(D, n)) end
  return shade(P, n, eye, lamp, t.s, in_shadow(P, n))
end

local shown = {}            -- los píxeles ya calculados

function pixel(u, v)
  if not image then
    map = draw(from_lamp, SIZE, SIZE)
    image = draw(from_eye, W, H)
  end
  local i = floor((u * H + W) / 2)
  local j = floor((v * H + H) / 2)
  if i < 0 or i >= W then return vec3(0, 0, 0) end

  local k = j * W + i
  if not shown[k] then
    local D = vec3(i + 0.5 - 0.5 * W, j + 0.5 - 0.575 * H, -0.9 * H)
    if u < split then shown[k] = trace(eye, D, spheres, lamp, 4)
    else shown[k] = by_triangles(i, j, D) end
  end
  return shown[k]
end

--- picture
