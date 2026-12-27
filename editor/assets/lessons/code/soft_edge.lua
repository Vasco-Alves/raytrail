-- The edge of a disc, all or nothing on the left and mixed on the right, in big pixels.

--- start
local r = 0.7        -- the disc's radius
local w = 2 / 24     -- a pixel's width: the picture is 24 high

function pixel(x, y)
  local d = sqrt(x ^ 2 + y ^ 2)

  -- How much of the disc: 1 inside, 0 outside.
  local k = clamp((r - d) / w + 0.5, 0, 1)
  if x < 0 then
    k = floor(k + 0.5)       -- on the left, all or nothing
  end
  return mix(vec3(0.1, 0.2, 0.4), vec3(1, 0.65, 0.3), k)
end

--- picture
-- 24 big pixels from the bottom to the top, each asked for once, at its centre.
local ask, size = pixel, 2 / 24
local function centre(a) return (floor(a / size) + 0.5) * size end

function pixel(x, y) return ask(centre(x), centre(y)) end

function probe(x, y)
  x, y = centre(x), centre(y)
  return "x", x, "y", y, "pixel(x, y)", ask(x, y)
end
