-- Los tres pesos de un punto en un triángulo, y lo que mezclan: el triángulo de colores.

--- given
-- De qué lado de la arista de A a B está el punto P: más de 0, a su izquierda. Es el doble
-- del área del triángulo A, B, P.
function side(A, B, P)
  return cross(B - A, P - A).z
end

--- start
-- Los pesos de P en el triángulo A, B, C: qué parte
-- de su área queda enfrente de cada vértice.
function weights(P, A, B, C)
  local whole = side(A, B, C)
  -- Te toca: cada parte, entre el total.
  local a = 0
  local b = 0
  local c = 0
  return a, b, c
end

-- Lo que traen los vértices, mezclado según los pesos.
-- va, vb, vc: un color, una normal, una distancia...
function blend(a, b, c, va, vb, vc)
  -- Te toca: tanto de cada uno.
  return va
end

--- solution
-- Los pesos de P en el triángulo A, B, C: qué parte
-- de su área queda enfrente de cada vértice.
function weights(P, A, B, C)
  local whole = side(A, B, C)
  local a = side(B, C, P) / whole
  local b = side(C, A, P) / whole
  local c = side(A, B, P) / whole
  return a, b, c
end

-- Lo que traen los vértices, mezclado según los pesos.
-- va, vb, vc: un color, una normal, una distancia...
function blend(a, b, c, va, vb, vc)
  return a * va + b * vb + c * vc
end

--- picture
local A, B, C = vec3(-1.25, -0.8, 0), vec3(1.25, -0.8, 0), vec3(0, 0.86, 0)
local red, green, blue = vec3(1, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1)

-- Fuera, un peso es negativo. (Y hasta que estén escritos, no suman 1.)
function pixel(u, v)
  local a, b, c = weights(vec3(u, v, 0), A, B, C)
  if a < 0 or b < 0 or c < 0 or a + b + c < 0.5 then return 0.09, 0.11, 0.15 end
  return blend(a, b, c, red, green, blue)
end

function probe(u, v)
  local a, b, c = weights(vec3(u, v, 0), A, B, C)
  return "a", a, "b", b, "c", c, "a + b + c", a + b + c
end

--- checks
-- En un vértice
weights(vec3(0, 0, 0), vec3(0, 0, 0), vec3(6, 0, 0), vec3(0, 3, 0)) --> 1, 0, 0
-- if 0, 0, 0: Siguen a 0. La parte de A es el triángulo en el que A no está, B, C, P: side(B, C, P), entre whole.
-- if 18, 0, 0: Eso es el área en sí. Divide cada una entre whole, y las tres suman 1.
-- if -1, 0, 0: Con los vértices en el otro orden, el área sale negativa: recórrelos como en whole, B, C, P.
-- if 0, 1, 0: A cada vértice le toca la parte de enfrente, el triángulo en el que no está: la de A es B, C, P.
-- if 0, 0, 1: A cada vértice le toca la parte de enfrente, el triángulo en el que no está: la de A es B, C, P.
-- else: P está en A: el triángulo B, C, P es el entero, y los otros dos no tienen área.

-- En el centro
weights(vec3(2, 1, 0), vec3(0, 0, 0), vec3(6, 0, 0), vec3(0, 3, 0)) --> 1 / 3, 1 / 3, 1 / 3
-- if 1 / 3, 0, 0: a está bien. Ahora b, con el triángulo C, A, P, y c, con A, B, P.
-- if 1 / 3, 1 / 3, 0: Dos están bien. Ahora c: el triángulo A, B, P, entre el total.
-- else: Aquí el total es 18, y cada una de las tres partes, 6.

-- Más cerca de B
weights(vec3(3, 1, 0), vec3(0, 0, 0), vec3(6, 0, 0), vec3(0, 3, 0)) --> 1 / 6, 1 / 2, 1 / 3
-- if 1 / 6, 1 / 3, 1 / 2: b y c están cambiados: la parte de B es el triángulo C, A, P, y la de C, A, B, P.
-- else: Aquí el total es 18, y las partes son 3 para A, 9 para B y 6 para C.

-- Fuera
weights(vec3(6, 3, 0), vec3(0, 0, 0), vec3(6, 0, 0), vec3(0, 3, 0)) --> -1, 1, 1
-- if 1, 1, 1: Uno ha perdido el signo. Si es negativo, dice que P está más allá de la arista de enfrente de ese vértice.
-- else: Más allá de la arista B C, el peso de A es negativo, y los tres siguen sumando 1.

-- Mezclar tres números
blend(0.5, 0.3, 0.2, 10, 20, 40) --> 19
-- if 10: Eso es solo lo que trae A. Ahora, tanto de cada uno: a * va, y lo mismo con los otros dos.
-- if 70: Están sumados enteros: cada uno se multiplica antes por su peso.
-- if 70 / 3: Eso es su media, como si los tres pesaran lo mismo.
-- else: 0.5 de 10, 0.3 de 20 y 0.2 de 40: 5 + 6 + 8.

-- Mezclar tres colores
blend(0.5, 0.5, 0, vec3(1, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1)) --> vec3(0.5, 0.5, 0)
-- else: Un vector se multiplica entero por un número: la mitad del rojo y la mitad del verde.
