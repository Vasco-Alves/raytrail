-- Which pixels a triangle covers: the same question, which side, for each of its edges.

--- start
-- Which side of the edge from A to B the point P is
-- on: above 0 to its left, below 0 to its right.
function side(A, B, P)
  -- Your turn: the cross product of B - A and P - A.
  return 0
end

-- Whether P is inside the triangle A, B, C.
function inside(P, A, B, C)
  local ab = side(A, B, P)
  local bc = side(B, C, P)
  local ca = side(C, A, P)
  -- Your turn: do the three have the same sign?
  return false
end

--- solution
-- Which side of the edge from A to B the point P is
-- on: above 0 to its left, below 0 to its right.
function side(A, B, P)
  return cross(B - A, P - A).z
end

-- Whether P is inside the triangle A, B, C.
function inside(P, A, B, C)
  local ab = side(A, B, P)
  local bc = side(B, C, P)
  local ca = side(C, A, P)
  if ab > 0 and bc > 0 and ca > 0 then return true end
  return ab < 0 and bc < 0 and ca < 0
end

--- picture
-- Coarse pixels, 32 by 18, so that each one can be seen. The blue triangle's corners go
-- anticlockwise, and the red one's, clockwise.
local size = 2 / 18
local blue = { vec3(-1.5, -0.62, 0), vec3(0.42, -0.8, 0), vec3(-0.62, 0.8, 0) }
local red = { vec3(0.3, 0.72, 0), vec3(1.62, 0.36, 0), vec3(0.86, -0.7, 0) }
local lights = { vec3(0.16, 0.03, 0.05), vec3(0.02, 0.13, 0.05), vec3(0.03, 0.06, 0.2) }

local function covers(t, P) return inside(P, t[1], t[2], t[3]) end

-- The colour of a pixel, by its centre alone. Outside, each edge of the blue one lights
-- up a little what it has to its left.
local function colour_at(P)
  if covers(blue, P) then return vec3(0.35, 0.6, 0.9) end
  if covers(red, P) then return vec3(0.95, 0.45, 0.3) end
  local colour = vec3(0.07, 0.08, 0.11)
  for i = 1, 3 do
    if side(blue[i], blue[i % 3 + 1], P) > 0 then colour = colour + lights[i] end
  end
  return colour
end

local outlines = {}
for _, t in ipairs({ blue, red }) do
  for i = 1, 3 do
    local A, B = t[i], t[i % 3 + 1]
    outlines[#outlines + 1] = { x = A.x, y = A.y, dx = B.x - A.x, dy = B.y - A.y }
  end
end

local painted = {} -- each pixel, once
function pixel(u, v)
  for i = 1, #outlines do
    local l = outlines[i]
    local px, py = u - l.x, v - l.y
    local s = (px * l.dx + py * l.dy) / (l.dx * l.dx + l.dy * l.dy)
    if s < 0 then s = 0 elseif s > 1 then s = 1 end
    px, py = px - s * l.dx, py - s * l.dy
    if px * px + py * py < 0.00006 then return 1, 1, 1 end
  end
  local column, row = floor(u / size), floor(v / size)
  local key = 100 * row + column
  painted[key] = painted[key] or colour_at(vec3((column + 0.5) * size, (row + 0.5) * size, 0))
  local x, y = u / size - column, v / size - row
  if x < 0.04 or x > 0.96 or y < 0.04 or y > 0.96 then return painted[key] * 0.7 end
  return painted[key]
end

function probe(u, v)
  local P = vec3((floor(u / size) + 0.5) * size, (floor(v / size) + 0.5) * size, 0)
  local t = u < 0.2 and blue or red
  return "side(A, B, P)", side(t[1], t[2], P), "side(B, C, P)", side(t[2], t[3], P),
    "side(C, A, P)", side(t[3], t[1], P), "inside", covers(t, P)
end

--- checks
-- To the left of the edge
side(vec3(0, 0, 0), vec3(2, 0, 0), vec3(1, 3, 0)) --> 6
-- if 0: It's still at 0. The number is the z of a cross product: first B - A, then P - A.
-- if vec3(0, 0, 6): That's the whole vector. Of it, you want its z: put .z after it.
-- if -6: It has the wrong sign. First B - A and then P - A: the other way round, the cross product points to the other side.
-- else: Here B - A is (2, 0, 0) and P - A, (1, 3, 0). The z of their cross product is 2 * 3 - 0 * 1.

-- To its right
side(vec3(0, 0, 0), vec3(2, 0, 0), vec3(1, -3, 0)) --> -6
-- if 6: The sign is what says which side it's on: leave it as it comes.
-- else: The same edge, with P on its other side: the same number, below 0.

-- An edge away from the origin
side(vec3(1, 1, 0), vec3(3, 2, 0), vec3(2, 4, 0)) --> 5
-- if 8: Both vectors start at A: they're B - A and P - A, not B and P.
-- if 6: The second vector starts at A too: it's P - A, not P.
-- if 7: The first vector starts at A too: it's B - A, not B.
-- else: Here B - A is (2, 1, 0) and P - A, (1, 3, 0): 2 * 3 - 1 * 1.

-- Inside
inside(vec3(1, 1, 0), vec3(0, 0, 0), vec3(4, 0, 0), vec3(0, 4, 0)) --> true
-- if false: Here the three numbers are 4, 8 and 4, all above 0: P is inside.
-- if nil: Nothing comes back: it has to return true or false.
-- else: The answer is true or false, and here it's true: the three numbers are 4, 8 and 4.

-- Outside
inside(vec3(3, 3, 0), vec3(0, 0, 0), vec3(4, 0, 0), vec3(0, 4, 0)) --> false
-- if true: Here they're 12, -8 and 12: P is to the left of two edges and to the right of the other. Inside, the three agree.
-- if nil: Outside, nothing comes back: it has to say false.
-- else: Here they're 12, -8 and 12. They don't agree: it's false.

-- The same triangle, clockwise
inside(vec3(1, 1, 0), vec3(0, 0, 0), vec3(0, 4, 0), vec3(4, 0, 0)) --> true
-- if false: With its corners the other way round, the three numbers are -4, -8 and -4. All below 0 is inside too.
-- if nil: Here the three are below 0, and nothing comes back.
-- else: Here they're -4, -8 and -4. They agree: it's true.

-- Outside it, clockwise
inside(vec3(3, 3, 0), vec3(0, 0, 0), vec3(0, 4, 0), vec3(4, 0, 0)) --> false
-- if true: Here they're -12, 8 and -12: two below 0 and one above. They don't agree.
-- if nil: Outside, nothing comes back: it has to say false.
-- else: Here they're -12, 8 and -12. They don't agree: it's false.
