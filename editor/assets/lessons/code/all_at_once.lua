-- The gradient, the disc and its soft edge together: the same lines are in the step's
-- words, in GLSL.

--- start
local w = 2 / 540    -- a pixel's width

function pixel(x, y)
  local sky = mix(vec3(1, 1, 1), vec3(0.5, 0.7, 1), (y + 1) / 2)
  local d = sqrt((x - 0.6) ^ 2 + (y - 0.2) ^ 2)
  local k = clamp((0.5 - d) / w + 0.5, 0, 1)
  return mix(sky, vec3(1, 0.75, 0.3), k)
end

--- picture
