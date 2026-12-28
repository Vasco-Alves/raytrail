-- Donde un rayo se encuentra con una esfera, en código. Los tres números de la ecuación
-- de segundo grado se dan hechos; el lector decide, con su discriminante, cuál de las dos
-- soluciones ve la cámara.

--- start
-- Rayo: O + t * D.  Esfera: centro C, radio r.
-- Devuelve el t del choque que ve la cámara, o nil.
function hit_sphere(O, D, C, r)
  local oc = O - C
  local a = dot(D, D)
  local b = 2 * dot(oc, D)
  local c = dot(oc, oc) - r * r
  local disc = b * b - 4 * a * c

  -- Te toca: decide con disc y devuelve t.
  return nil
end

--- solution
-- Rayo: O + t * D.  Esfera: centro C, radio r.
-- Devuelve el t del choque que ve la cámara, o nil.
function hit_sphere(O, D, C, r)
  local oc = O - C
  local a = dot(D, D)
  local b = 2 * dot(oc, D)
  local c = dot(oc, oc) - r * r
  local disc = b * b - 4 * a * c

  if disc < 0 then return nil end      -- pasa de largo
  local root = sqrt(disc)
  local t = (-b - root) / (2 * a)      -- por donde entra
  if t < 0 then
    t = (-b + root) / (2 * a)          -- O está dentro: por donde sale
  end
  if t > 0 then return t end
  return nil                           -- queda toda detrás
end

--- picture
local O, C, r = vec3(0, 0, 0), vec3(0, 0, -2.6), 1
local function ray(u, v) return vec3(u, v, -1.6) end

-- La normal donde cae el rayo, como un color; el cielo donde no cae en nada.
function pixel(u, v)
  local D = ray(u, v)
  local t = hit_sphere(O, D, C, r)
  if t then
    local n = (O + t * D - C) / r
    return (n + 1) / 2
  end
  return mix(vec3(1, 1, 1), vec3(0.5, 0.7, 1), (v + 1) / 2)
end

function probe(u, v)
  return "D", ray(u, v), "t", hit_sphere(O, ray(u, v), C, r)
end

--- checks
-- De frente
hit_sphere(vec3(0, 0, 0), vec3(0, 0, -1), vec3(0, 0, -5), 1) --> 4
-- if nil: Este rayo sí choca con la esfera: con disc por encima de cero hay dos choques.
-- if 6: Por ahí sale el rayo de la esfera; la cámara ve por dónde entra.
-- if 3: ¿Has puesto la raíz cuadrada? sqrt(disc).
-- if 9: Se divide todo entre 2 * a: (-b - root) va entre paréntesis.
-- if -4: La fórmula empieza por -b, no por b.
-- if -6: La fórmula empieza por -b, no por b.
-- else: El centro está a 5 y el radio es 1: el rayo entra en 4.

-- Con D el doble de larga
hit_sphere(vec3(0, 0, 0), vec3(0, 0, -2), vec3(0, 0, -5), 1) --> 2
-- if 3: Por ahí sale el rayo de la esfera; la cámara ve por dónde entra.
-- if 8: Se divide entre 2 * a, y aquí a no vale 1.
-- if 32: x / 2 * a es (x / 2) * a: el 2 * a va entre paréntesis.
-- else: El t cuenta en largos de D: con una el doble de larga, la mitad de largos.

-- Pasa de largo
hit_sphere(vec3(0, 0, 0), vec3(0, 1, -1), vec3(0, 0, -5), 1) --> nil
-- if nan: nan es lo que da la raíz cuadrada de un número menor que cero: ahí el rayo no choca.
-- else: Este rayo pasa por encima de la esfera: con disc por debajo de cero no hay t que devolver.

-- Roza el borde
hit_sphere(vec3(1, 0, 0), vec3(0, 0, -1), vec3(0, 0, -5), 1) --> 5
-- if nil: Con disc justo en cero el rayo toca la esfera en un punto: también es un choque.
-- else: El rayo toca la esfera en un solo punto, 5 más adelante.

-- Desde dentro
hit_sphere(vec3(0, 0, -5), vec3(0, 0, -1), vec3(0, 0, -5), 1) --> 1
-- if -1: Un t menor que cero queda detrás de donde empieza el rayo: desde aquí dentro ve el otro.
-- if nil: Un choque queda detrás, pero el otro está delante: ese es el que ve.
-- else: El rayo empieza en el centro: la superficie está a un radio.

-- La esfera, detrás
hit_sphere(vec3(0, 0, 0), vec3(0, 0, -1), vec3(0, 0, 5), 1) --> nil
-- if -6: Un t menor que cero queda detrás de la cámara: no se ve.
-- if -4: Un t menor que cero queda detrás de la cámara: no se ve.
-- else: Los dos choques quedan detrás de la cámara: no hay nada que ver.
