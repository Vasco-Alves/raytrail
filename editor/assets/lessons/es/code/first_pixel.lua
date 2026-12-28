-- Una imagen es una función: un color para cada sitio. Nada que resolver: el primer código
-- de la parte, para cambiarlo y ver cómo cambia la imagen.

--- start
-- El color del píxel que está en (x, y):
-- cuánto rojo, verde y azul, de 0 a 1.
function pixel(x, y)
  if x < 0 then
    return 0.95, 0.55, 0.25   -- naranja
  end
  return 0.25, 0.45, 0.85     -- azul
end

--- picture
