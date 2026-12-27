-- A disc: the pixels nearer to its centre than its radius.

--- start
local cx, cy, r = 0.6, 0.2, 0.5   -- the sun: its centre and its radius
local sun = vec3(1, 0.75, 0.3)

function pixel(x, y)
  local sky = mix(vec3(1, 1, 1), vec3(0.5, 0.7, 1), (y + 1) / 2)

  -- Your turn: inside the disc, return sun.
  return sky
end

--- solution
local cx, cy, r = 0.6, 0.2, 0.5   -- the sun: its centre and its radius
local sun = vec3(1, 0.75, 0.3)

function pixel(x, y)
  local sky = mix(vec3(1, 1, 1), vec3(0.5, 0.7, 1), (y + 1) / 2)

  local d = sqrt((x - cx) ^ 2 + (y - cy) ^ 2)   -- how far the centre is
  if d < r then return sun end
  return sky
end

--- picture

--- checks
-- The centre
pixel(0.6, 0.2) --> vec3(1, 0.75, 0.3)
-- if vec3(0.7, 0.82, 1): That's the sky. The distance is taken from the centre, x - cx and y - cy: here it's 0, less than r.
-- else: The centre is as far inside as it gets: the sun's colour goes there.

-- Near the edge, inside
pixel(1.05, 0.2) --> vec3(1, 0.75, 0.3)
-- if vec3(0.7, 0.82, 1): This pixel is 0.45 from the centre, less than r: it's inside.
-- else: This pixel is 0.45 from the centre: the sun's colour goes there.

-- Near the edge, outside
pixel(0.6, 0.75) --> vec3(0.5625, 0.7375, 1)
-- if vec3(1, 0.75, 0.3): This pixel is 0.55 from the centre, more than r. Is the square root there? Without it, it's the distance squared.
-- else: This pixel is 0.55 from the centre, more than r: it's sky.

-- Up and to the right
pixel(1, 0.6) --> vec3(0.6, 0.76, 1)
-- if vec3(1, 0.75, 0.3): It's 0.4 across and 0.4 up, but 0.57 from the centre: outside. With each on its own, what comes out is a square.
-- else: It's 0.57 from the centre, more than r: it's sky.

-- On the other side of the picture
pixel(-0.6, 0.2) --> vec3(0.7, 0.82, 1)
-- if vec3(1, 0.75, 0.3): This pixel is 1.2 from the centre: it's outside, and d < r is what says who is inside.
-- else: Far from the disc it's all sky.
