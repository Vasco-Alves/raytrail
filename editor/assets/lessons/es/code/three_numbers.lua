-- Donde un rayo se encuentra con una esfera, en código: los tres números de la ecuación de
-- segundo grado. A la imagen le basta con el signo de su discriminante.

--- start
-- Rayo: O + t * D.  Esfera: centro C, radio r.
-- Devuelve los tres números de su ecuación.
function abc(O, D, C, r)
  local oc = O - C

  -- Te toca: una línea para cada uno.
  local a = 0
  local b = 0
  local c = 0
  return a, b, c
end

--- solution
-- Rayo: O + t * D.  Esfera: centro C, radio r.
-- Devuelve los tres números de su ecuación.
function abc(O, D, C, r)
  local oc = O - C

  local a = dot(D, D)
  local b = 2 * dot(oc, D)
  local c = dot(oc, oc) - r * r
  return a, b, c
end

--- picture
local O, C, r = vec3(0, 0, 0), vec3(0, 0, -2.6), 1
local function ray(x, y) return vec3(x, y, -1.6) end

-- Donde el rayo choca con la esfera, un color; donde no, el cielo.
function pixel(x, y)
  local a, b, c = abc(O, ray(x, y), C, r)
  if a > 0 and b * b - 4 * a * c >= 0 then return 0.95, 0.55, 0.25 end
  return mix(vec3(1, 1, 1), vec3(0.5, 0.7, 1), (y + 1) / 2)
end

function probe(x, y)
  local a, b, c = abc(O, ray(x, y), C, r)
  return "D", ray(x, y), "a", a, "b", b, "c", c, "b * b - 4 * a * c", b * b - 4 * a * c
end

--- checks
-- De frente
abc(vec3(0, 0, 0), vec3(0, 0, -1), vec3(0, 0, -5), 1) --> 1, -10, 24
-- if 0, 0, 0: Siguen a cero. El primero es el producto escalar de D consigo misma.
-- if 1, 0, 0: a está bien. Ahora b: el doble del producto escalar de oc y D.
-- if 1, -10, 0: a y b están bien. Ahora c: el producto escalar de oc consigo mismo, menos r al cuadrado.
-- if 1, -5, 24: En b falta el 2.
-- if 1, -5, 0: a está bien; en b falta el 2.
-- if 1, 10, 24: b tiene el signo cambiado: oc va de C a O, O - C.
-- if 1, 10, 0: b tiene el signo cambiado: oc va de C a O, O - C.
-- if 1, -10, 25: Solo falta restar r al cuadrado en c.
-- if 1, -10, 26: En c, r al cuadrado se resta, no se suma.
-- else: Aquí O - C es (0, 0, 5) y D, (0, 0, -1): a vale 1; b, 2 * -5, y c, 25 - 1.

-- Con D el doble de larga
abc(vec3(0, 0, 0), vec3(0, 0, -2), vec3(0, 0, -5), 1) --> 4, -20, 24
-- if 2, -20, 24: a es la longitud de D al cuadrado: su producto escalar consigo misma.
-- if 1, -20, 24: Aquí D mide 2: a no vale 1, sino el producto escalar de D consigo misma.
-- else: Aquí D es (0, 0, -2): a vale 4, y b, el doble que antes.

-- Una esfera más grande
abc(vec3(0, 0, 0), vec3(0, 0, -1), vec3(0, 0, -5), 2) --> 1, -10, 21
-- if 1, -10, 23: En c se resta r al cuadrado, r * r, y no solo r.
-- if 1, -10, 24: Aquí el radio es 2: en c se resta r * r, que es 4.
-- else: Con el radio solo cambia c: vale 25 - 4.

-- Desde un lado
abc(vec3(1, 2, 0), vec3(0, 0, -1), vec3(0, 0, -5), 1) --> 1, -10, 29
-- else: Aquí O - C es (1, 2, 5): su producto escalar consigo mismo es 30.
