-- Un disco: los píxeles que están de su centro a menos distancia que su radio.

--- start
local cx, cy, r = 0.6, 0.2, 0.5   -- el sol: su centro y su radio
local sun = vec3(1, 0.75, 0.3)

function pixel(x, y)
  local sky = mix(vec3(1, 1, 1), vec3(0.5, 0.7, 1), (y + 1) / 2)

  -- Te toca: dentro del disco, devuelve sun.
  return sky
end

--- solution
local cx, cy, r = 0.6, 0.2, 0.5   -- el sol: su centro y su radio
local sun = vec3(1, 0.75, 0.3)

function pixel(x, y)
  local sky = mix(vec3(1, 1, 1), vec3(0.5, 0.7, 1), (y + 1) / 2)

  local d = sqrt((x - cx) ^ 2 + (y - cy) ^ 2)   -- a qué distancia está el centro
  if d < r then return sun end
  return sky
end

--- picture

--- checks
-- El centro
pixel(0.6, 0.2) --> vec3(1, 0.75, 0.3)
-- if vec3(0.7, 0.82, 1): Eso es el cielo. La distancia se mide desde el centro, con x - cx e y - cy: aquí vale 0, menos que r.
-- else: No hay punto más adentro que el centro: ahí va el color del sol.

-- Cerca del borde, por dentro
pixel(1.05, 0.2) --> vec3(1, 0.75, 0.3)
-- if vec3(0.7, 0.82, 1): Este píxel está a 0.45 del centro, menos que r: está dentro.
-- else: Este píxel está a 0.45 del centro: ahí va el color del sol.

-- Cerca del borde, por fuera
pixel(0.6, 0.75) --> vec3(0.5625, 0.7375, 1)
-- if vec3(1, 0.75, 0.3): Este píxel está a 0.55 del centro, más que r. ¿Has puesto la raíz cuadrada? Sin ella, es la distancia al cuadrado.
-- else: Este píxel está a 0.55 del centro, más que r: es cielo.

-- Arriba a la derecha
pixel(1, 0.6) --> vec3(0.6, 0.76, 1)
-- if vec3(1, 0.75, 0.3): Está a 0.4 hacia un lado y a 0.4 hacia arriba, pero a 0.57 del centro: fuera. Mirando cada una por su cuenta, lo que sale es un cuadrado.
-- else: Está a 0.57 del centro, más que r: es cielo.

-- Al otro lado de la imagen
pixel(-0.6, 0.2) --> vec3(0.7, 0.82, 1)
-- if vec3(1, 0.75, 0.3): Este píxel está a 1.2 del centro: está fuera, y es d < r lo que dice quién está dentro.
-- else: Lejos del disco, todo es cielo.
