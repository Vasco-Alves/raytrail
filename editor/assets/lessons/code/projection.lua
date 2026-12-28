-- From the camera's axes to the picture: a division, and a count of pixels.

--- start
-- Where the point P, on the camera's axes, lands on a
-- picture of 640 by 360 pixels: its column and its row.
-- f: how far away the picture is, in pixels.
function project(P, f)
  -- Your turn. First divide, by how far ahead P is:
  local x = P.x
  local y = P.y
  -- and then count from the top left corner. The
  -- middle of the picture is column 320, row 180.
  return x, y
end

--- solution
-- Where the point P, on the camera's axes, lands on a
-- picture of 640 by 360 pixels: its column and its row.
-- f: how far away the picture is, in pixels.
function project(P, f)
  local x = f * P.x / -P.z
  local y = f * P.y / -P.z
  return 320 + x, 180 - y
end

--- picture
-- A cube on a floor of tiles, in lines from corner to corner.
local eye, tilt, spin, f = vec3(0, 2.3, 4.2), 0.42, 0.5, 386

-- A point of the scene, on the camera's axes.
local function seen(P)
  local d = P - eye
  return vec3(d.x, d.y * cos(tilt) - d.z * sin(tilt), d.y * sin(tilt) + d.z * cos(tilt))
end

local corners = {}
for i = 0, 7 do
  local x, y, z = i % 2 * 2 - 1, floor(i / 2) % 2 * 2 - 1, floor(i / 4) * 2 - 1
  corners[i] = seen(vec3(0.8 * (x * cos(spin) + z * sin(spin)), 0.8 + 0.8 * y, 0.8 * (z * cos(spin) - x * sin(spin))))
end

-- The lines, where project puts their ends: worked out once.
local lines
local function add(P, Q, colour)
  local x1, y1 = project(P, f)
  local x2, y2 = project(Q, f)
  lines[#lines + 1] = { x = x1, y = y1, dx = x2 - x1, dy = y2 - y1, colour = colour }
end
local function draw()
  lines = {}
  for i = 0, 7 do
    for _, step in ipairs({ 1, 2, 4 }) do
      if floor(i / step) % 2 == 0 then add(corners[i], corners[i + step], vec3(0.95, 0.6, 0.35)) end
    end
  end
  for i = -4, 4 do
    add(seen(vec3(i, 0, -8)), seen(vec3(i, 0, 3)), vec3(0.32, 0.42, 0.55))
  end
  for i = -8, 3 do
    add(seen(vec3(-4, 0, i)), seen(vec3(4, 0, i)), vec3(0.32, 0.42, 0.55))
  end
end

function pixel(u, v)
  if not lines then draw() end
  local x, y = 320 + 180 * u, 180 - 180 * v
  for i = 1, #lines do
    local l = lines[i]
    local s = ((x - l.x) * l.dx + (y - l.y) * l.dy) / (l.dx * l.dx + l.dy * l.dy)
    if s ~= s or s < 0 then s = 0 elseif s > 1 then s = 1 end
    local ex, ey = x - l.x - s * l.dx, y - l.y - s * l.dy
    if ex * ex + ey * ey < (i <= 12 and 2.4 or 0.8) then return l.colour end
  end
  return 0.09, 0.11, 0.15
end

-- The corner of the cube nearest to the mouse.
function probe(u, v)
  local best, P = math.huge, corners[0]
  for i = 0, 7 do
    local x, y = project(corners[i], f)
    local d = (x - 320 - 180 * u) ^ 2 + (y - 180 + 180 * v) ^ 2
    if d < best then best, P = d, corners[i] end
  end
  local x, y = project(P, f)
  return "P", P, "project(P, f)", x, y
end

--- checks
-- Straight ahead
project(vec3(0, 0, -5), 100) --> 320, 180
-- if 0, 0: That's the top left corner. What's straight ahead lands in the middle: column 320, row 180.
-- if 180, 320: First goes the column, and then the row.
-- else: On the axis x and y are 0, and it lands right in the middle: column 320, row 180.

-- To the right
project(vec3(1, 0, -2), 100) --> 370, 180
-- if 270, 180: It lands on the left. The camera looks along -z, so what's ahead has a negative P.z: divide by -P.z.
-- if 420, 180: The division is missing: it's 2 ahead, so it lands half as far from the middle as at 1.
-- if 321, 180: x is still P.x: it's f * P.x / -P.z.
-- if 320.5, 180: f is missing: it's f * P.x / -P.z.
-- if 50, 0: That's how far it is from the middle. Columns are counted from the left: add 320.
-- else: x is 100 * 1 / 2, 50 pixels to the right of the middle.

-- Up
project(vec3(0, 1, -2), 100) --> 320, 130
-- if 320, 230: It lands below the middle. Rows are counted from the top: the higher it is, the fewer. 180 - y.
-- else: y is 100 * 1 / 2, 50 pixels above the middle: row 130.

-- Twice as far
project(vec3(1, 1, -4), 100) --> 345, 155
-- else: At twice the distance, half as far from the middle: 25 pixels.

-- The corner Q of the house
project(vec3(2.09, 0.89, -6.88), 386) --> 437.26, 130.07
-- else: It's the corner in the last step, seen by its camera: column 437, row 130.
