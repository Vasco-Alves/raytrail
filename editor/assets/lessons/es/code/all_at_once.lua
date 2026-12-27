-- El degradado, el disco y su borde suave, juntos: las mismas líneas están en el texto del
-- paso, en GLSL.

--- start
local w = 2 / 540    -- el ancho de un píxel

function pixel(x, y)
  local sky = mix(vec3(1, 1, 1), vec3(0.5, 0.7, 1), (y + 1) / 2)
  local d = sqrt((x - 0.6) ^ 2 + (y - 0.2) ^ 2)
  local k = clamp((0.5 - d) / w + 0.5, 0, 1)
  return mix(sky, vec3(1, 0.75, 0.3), k)
end

--- picture
