-- El borde de un disco, todo o nada a la izquierda y mezclado a la derecha, en píxeles
-- grandes.

--- start
local r = 0.7        -- el radio del disco
local w = 2 / 24     -- el ancho de un píxel: la imagen tiene 24 de alto

function pixel(x, y)
  local d = sqrt(x ^ 2 + y ^ 2)

  -- Cuánto hay de disco: 1 dentro, 0 fuera.
  local k = clamp((r - d) / w + 0.5, 0, 1)
  if x < 0 then
    k = floor(k + 0.5)       -- a la izquierda, todo o nada
  end
  return mix(vec3(0.1, 0.2, 0.4), vec3(1, 0.65, 0.3), k)
end

--- picture
-- 24 píxeles grandes de abajo a arriba, y por cada uno se pregunta una vez, en su centro.
local ask, size = pixel, 2 / 24
local function centre(a) return (floor(a / size) + 0.5) * size end

function pixel(x, y) return ask(centre(x), centre(y)) end

function probe(x, y)
  x, y = centre(x), centre(y)
  return "x", x, "y", y, "pixel(x, y)", ask(x, y)
end
