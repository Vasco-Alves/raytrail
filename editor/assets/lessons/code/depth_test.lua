-- The depth test: a pixel remembers how far away what it shows is, and only what's nearer
-- is painted over it.

--- given
-- Which side of the edge from A to B the point P is on: above 0 to its left.
function side(A, B, P)
  return cross(B - A, P - A).z
end

-- The weights of P in the triangle A, B, C.
function weights(P, A, B, C)
  local whole = side(A, B, C)
  local a = side(B, C, P) / whole
  local b = side(C, A, P) / whole
  local c = side(A, B, P) / whole
  return a, b, c
end

-- What the corners bring, mixed by the weights.
function blend(a, b, c, va, vb, vc)
  return a * va + b * vb + c * vc
end

-- One pixel, and the surfaces that cover it, one after another. It gives what the
-- pixel is left with: its colour, and how far away that is.
function paint(surfaces)
  local pixel = { colour = "sky", z = math.huge }
  for i = 1, #surfaces do
    cover(pixel, surfaces[i].colour, surfaces[i].z)
  end
  return pixel.colour, pixel.z
end

--- start
-- A triangle covers this pixel, z away from the eye.
-- pixel.colour is what the pixel shows, and pixel.z
-- how far away that is: math.huge, if it's the sky.
function cover(pixel, colour, z)
  -- Your turn: only if it's nearer than that. And
  -- then, keep how far away it is, too.
  pixel.colour = colour
end

--- solution
-- A triangle covers this pixel, z away from the eye.
-- pixel.colour is what the pixel shows, and pixel.z
-- how far away that is: math.huge, if it's the sky.
function cover(pixel, colour, z)
  if z < pixel.z then
    pixel.colour = colour
    pixel.z = z
  end
end

--- picture
-- Three triangles, each with one end near and the other far away, so that each covers the
-- far end of another. The z of a corner is how far away it is.
local triangles = {}
local colours = { vec3(0.35, 0.6, 0.9), vec3(0.95, 0.45, 0.3), vec3(0.45, 0.75, 0.5) }
for i = 1, 3 do
  local turn = (i - 1) * 2 * pi / 3
  local function corner(x, y, z)
    return vec3(x * cos(turn) - y * sin(turn), x * sin(turn) + y * cos(turn) - 0.03, z)
  end
  local A, B, C = corner(-0.56, -0.62, 2), corner(0.92, -0.38, 9), corner(-0.74, 0.02, 2)
  triangles[i] = { A = A, B = B, C = C, colour = colours[i],
    left = min(A.x, B.x, C.x), right = max(A.x, B.x, C.x), low = min(A.y, B.y, C.y), high = max(A.y, B.y, C.y) }
end

-- How far away the triangle t is at (u, v), or nil if it isn't there.
local function distance(t, u, v)
  if u < t.left or u > t.right or v < t.low or v > t.high then return nil end
  local a, b, c = weights(vec3(u, v, 0), t.A, t.B, t.C)
  if a < 0 or b < 0 or c < 0 then return nil end
  return blend(a, b, c, t.A.z, t.B.z, t.C.z)
end

-- One triangle after another, in an order that is wrong twice.
function pixel(u, v)
  local spot = { colour = vec3(0.09, 0.11, 0.15), z = math.huge }
  for i = 3, 1, -1 do
    local z = distance(triangles[i], u, v)
    if z then cover(spot, triangles[i].colour * (1.15 - 0.07 * z), z) end
  end
  return spot.colour
end

function probe(u, v)
  local spot, shown = { z = math.huge }, {}
  for i = 3, 1, -1 do
    local z = distance(triangles[i], u, v)
    if z then
      cover(spot, i, z)
      shown[#shown + 1] = "z"
      shown[#shown + 1] = z
    end
  end
  shown[#shown + 1] = "pixel.z"
  shown[#shown + 1] = spot.z
  return table.unpack(shown)
end

--- checks
-- A surface alone
paint({ { colour = "blue", z = 5 } }) --> "blue", 5
-- if "blue", inf: It's painted, but how far away it is isn't kept: pixel.z = z.
-- if "sky", inf: The pixel is as it was. To begin with, pixel.z is math.huge, farther than anything: any surface is nearer, and pixel.colour has to change.
-- if "sky", 5: How far away it is, is kept. What's missing is the colour: pixel.colour = colour.
-- else: There was only sky, and it's painted: the pixel is left with "blue" and with 5.

-- First the far one
paint({
  { colour = "blue", z = 5 },
  { colour = "red", z = 3 },
}) --> "red", 3
-- if "blue", 5: The red one is 3 away, nearer than the blue one, 5 away: it goes over it.
-- if "red", 5: The red one is shown, and what's kept is how far away the blue one was. The colour and the distance change together.
-- if "red", inf: How far away it is isn't kept: pixel.z = z.
-- else: The red one is nearer: the pixel is left with "red" and with 3.

-- First the near one
paint({
  { colour = "red", z = 3 },
  { colour = "blue", z = 5 },
}) --> "red", 3
-- if "blue", 5: The last one painted is left, and it's behind the other: only what's nearer goes on top.
-- if "blue", inf: The last one painted is left, and it's behind the other: only what's nearer goes on top.
-- if "red", inf: Neither distance is kept: pixel.z = z.
-- if "red", 5: The colour is right, but the distance is the other one's: it's only kept when it's painted.
-- else: The blue one arrives second and it's farther away: nothing changes.

-- Three of them
paint({
  { colour = "blue", z = 4 },
  { colour = "red", z = 2 },
  { colour = "green", z = 3 },
}) --> "red", 2
-- if "green", 3: The green one is nearer than the first, but not than what's shown, 2 away: that's the distance to compare with.
-- else: The nearest of the three is the red one, 2 away, whatever order they come in.
