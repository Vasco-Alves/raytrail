-- Un degradado: el color depende de lo alto que esté el píxel.

--- start
-- Blanco abajo, azul arriba.
function pixel(x, y)
  local white = vec3(1, 1, 1)
  local blue = vec3(0.5, 0.7, 1)

  -- Te toca: calcula t y mézclalos.
  return white
end

--- solution
-- Blanco abajo, azul arriba.
function pixel(x, y)
  local white = vec3(1, 1, 1)
  local blue = vec3(0.5, 0.7, 1)

  local t = (y + 1) / 2          -- 0 abajo, 1 arriba
  return mix(white, blue, t)
end

--- picture

--- checks
-- Blanco abajo
pixel(0, -1) --> vec3(1, 1, 1)
-- if nil: No devuelve nada: a la mezcla le falta su return.
-- if vec3(1.5, 1.3, 1): Abajo, y vale -1, y t tiene que valer 0: y no sirve tal cual.
-- if vec3(0.5, 0.7, 1): Está del revés: abajo, t tiene que valer 0, y vale 1.
-- if vec3(1.25, 1.15, 1): y + 1 / 2 es y + 0.5: el y + 1 va entre paréntesis.
-- else: Abajo, y vale -1. Ahí t tiene que valer 0, para que la mezcla sea toda blanca.

-- Azul arriba
pixel(0, 1) --> vec3(0.5, 0.7, 1)
-- if vec3(1, 1, 1): Sigue siendo blanco: ¿devuelve la mezcla?
-- if vec3(0, 0.4, 1): De -1 a 1 hay 2 unidades: y + 1 se divide entre dos.
-- if vec3(0.25, 0.55, 1): y + 1 / 2 es y + 0.5: el y + 1 va entre paréntesis.
-- else: Arriba, y vale 1. Ahí t tiene que valer 1, para que la mezcla sea toda azul.

-- Mitad y mitad en el centro
pixel(0, 0) --> vec3(0.75, 0.85, 1)
-- if vec3(1, 1, 1): En el centro, y vale 0, y t tiene que valer 0.5: a medio camino de un color al otro.
-- else: En el centro, y vale 0, y t tiene que valer 0.5: la mitad de cada color.

-- Igual en toda la fila
pixel(1.5, 0) --> vec3(0.75, 0.85, 1)
-- else: El color cambia de abajo a arriba: depende de y, y con x no cambia nada.
