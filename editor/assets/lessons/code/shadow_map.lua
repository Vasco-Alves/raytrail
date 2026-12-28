-- The shadow map's question: did the light's own view keep something nearer than this
-- point?

--- given
-- What a map keeps in column i and row j, both counted from 0.
function texel(map, i, j)
  return map[j + 1][i + 1]
end

--- start
-- Whether a point is in shadow. x and y: where it falls
-- on the map, from 0 to 1. distance: how far from the
-- map it is. The map is as many texels wide as high.
function in_shadow(x, y, distance, map, margin)
  local size = #map
  -- Your turn: which column and which row it falls in,
  -- and whether it's farther than what's kept there.
  return false
end

--- solution
-- Whether a point is in shadow. x and y: where it falls
-- on the map, from 0 to 1. distance: how far from the
-- map it is. The map is as many texels wide as high.
function in_shadow(x, y, distance, map, margin)
  local size = #map
  local i, j = floor(x * size), floor(y * size)
  return distance > texel(map, i, j) + margin
end

--- picture
-- The balls of the small ray tracer, with a sun: from its side, a map 7 units wide.
local sun = normalize(vec3(-0.62, 0.6, 0.5))
local across = normalize(cross(vec3(0, 1, 0), sun))
local up = cross(sun, across)
local middle, SIZE, WIDTH, FAR = vec3(0.35, 0.5, -2.3), 128, 7, 8
local spheres = {
  { C = vec3(0, 1, -3), r = 1, colour = vec3(0.8, 0.7, 0.35) },
  { C = vec3(-1.9, 0.65, -2.4), r = 0.65, colour = vec3(0.35, 0.6, 0.9) },
  { C = vec3(1.6, 0.5, -1.6), r = 0.5, colour = vec3(0.95, 0.45, 0.3) },
}
local ground = vec3(0.55, 0.65, 0.4)

-- Where P falls on the map, and how far from it.
local function from_sun(P)
  local d = P - middle
  return dot(d, across) / WIDTH + 0.5, dot(d, up) / WIDTH + 0.5, FAR - dot(d, sun)
end

-- The map, drawn once before the image: the first thing each texel sees, from its middle.
local map
local function draw_map()
  map = {}
  local balls = {}
  for i = 1, #spheres do
    local x, y, distance = from_sun(spheres[i].C)
    balls[i] = { x = x * WIDTH, y = y * WIDTH, distance = distance, r2 = spheres[i].r ^ 2 }
  end
  for j = 1, SIZE do
    local row, y = {}, (j - 0.5) / SIZE * WIDTH
    local ground = (middle.y + (y - WIDTH / 2) * up.y + FAR * sun.y) / sun.y
    for i = 1, SIZE do
      local best, x = ground, (i - 0.5) / SIZE * WIDTH
      for k = 1, #balls do
        local b = balls[k]
        local ex, ey = x - b.x, y - b.y
        local high = b.r2 - ex * ex - ey * ey
        if high > 0 then
          local distance = b.distance - sqrt(high)
          if distance < best then best = distance end
        end
      end
      row[i] = best
    end
    map[j] = row
  end
end

-- What the pixel sees: its point, the normal there and its colour.
local function seen(u, v)
  local O, D = vec3(0, 2.1, 4.4), normalize(vec3(u, v - 0.6, -2.9))
  local best, P, n, colour = math.huge, nil, nil, nil
  if D.y < 0 then best, n, colour = -O.y / D.y, vec3(0, 1, 0), ground end
  for i = 1, #spheres do
    local s = spheres[i]
    local oc = O - s.C
    local b = dot(oc, D)
    local disc = b * b - dot(oc, oc) + s.r * s.r
    if disc > 0 and -b - sqrt(disc) < best then
      best, colour = -b - sqrt(disc), s.colour
      n = (oc + best * D) / s.r
    end
  end
  if not n then return nil end
  return O + best * D, n, colour
end

-- The margin: the more a surface is tilted from the sun, the more of it a texel takes in.
local function margin(k)
  return 0.012 + 0.04 * sqrt(1 - k * k) / k
end

function pixel(u, v)
  if not map then draw_map() end
  local P, n, colour = seen(u, v)
  if not P then return mix(vec3(1, 1, 1), vec3(0.5, 0.7, 1), (v + 1) / 2) end
  local k = max(0, dot(n, sun))
  local x, y, distance = from_sun(P)
  if k > 0 and x >= 0 and x < 1 and y >= 0 and y < 1 and in_shadow(x, y, distance, map, margin(k)) then k = 0 end
  return colour * (0.2 + 0.8 * k)
end

function probe(u, v)
  if not map then draw_map() end
  local P, n = seen(u, v)
  if not P then return "distance", nil end
  local x, y, distance = from_sun(P)
  if x < 0 or x >= 1 or y < 0 or y >= 1 then return "distance", distance, "kept", nil end
  return "distance", distance, "kept", texel(map, floor(x * SIZE), floor(y * SIZE)), "in_shadow", in_shadow(x, y, distance, map, margin(max(0.05, dot(n, sun))))
end

--- checks
-- Behind something nearer
in_shadow(0.8, 0.3, 5, {
  { 9, 2 },
  { 9, 9 },
}, 0.1) --> true
-- if false: It falls in column 1, row 0: 0.8 * 2 and 0.3 * 2, rounded down. What's kept there is 2, and the point is 5 away: something nearer is in the way.
-- if nil: Nothing comes back: it has to return true or false.
-- else: The answer is true or false, and here it's true: the texel keeps a 2, and the point is 5 away.

-- What the light sees
in_shadow(0.3, 0.8, 5.04, {
  { 9, 2 },
  { 5, 2 },
}, 0.1) --> false
-- if true: It's 0.04 farther than what its texel keeps, column 0, row 1: that's its own surface. Only past the margin is it in shadow.
-- if nil: Nothing comes back: it has to return true or false.
-- else: The answer is true or false, and here it's false: past what's kept, it's within the margin.

-- Near a texel's edge
in_shadow(0.7, 0.2, 5, {
  { 9, 9, 9, 2 },
  { 9, 9, 9, 2 },
  { 9, 9, 9, 9 },
  { 9, 9, 9, 9 },
}, 0.1) --> false
-- if true: 0.7 * 4 is 2.8, and that's still inside column 2: rounded down, with floor.
-- if nil: Nothing comes back: it has to return true or false.
-- else: The answer is true or false, and here it's false: column 2, row 0, keeps a 9.
