-- Where a ray meets a sphere, in code. The three numbers of the quadratic are given; the
-- reader decides, with its discriminant, which of its two answers the camera sees.

--- start
-- Ray: O + t * D.  Sphere: centre C, radius r.
-- Gives the t of the hit the camera sees, or nil.
function hit_sphere(O, D, C, r)
  local oc = O - C
  local a = dot(D, D)
  local b = 2 * dot(oc, D)
  local c = dot(oc, oc) - r * r
  local disc = b * b - 4 * a * c

  -- Your turn: decide with disc, and return t.
  return nil
end

--- solution
-- Ray: O + t * D.  Sphere: centre C, radius r.
-- Gives the t of the hit the camera sees, or nil.
function hit_sphere(O, D, C, r)
  local oc = O - C
  local a = dot(D, D)
  local b = 2 * dot(oc, D)
  local c = dot(oc, oc) - r * r
  local disc = b * b - 4 * a * c

  if disc < 0 then return nil end      -- it misses
  local root = sqrt(disc)
  local t = (-b - root) / (2 * a)      -- where it goes in
  if t < 0 then
    t = (-b + root) / (2 * a)          -- O is inside: where it comes out
  end
  if t > 0 then return t end
  return nil                           -- all of it is behind
end

--- picture
local O, C, r = vec3(0, 0, 0), vec3(0, 0, -2.6), 1
local function ray(u, v) return vec3(u, v, -1.6) end

-- The normal where the ray lands, as a colour; the sky where it lands on nothing.
function pixel(u, v)
  local D = ray(u, v)
  local t = hit_sphere(O, D, C, r)
  if t then
    local n = (O + t * D - C) / r
    return (n + 1) / 2
  end
  return mix(vec3(1, 1, 1), vec3(0.5, 0.7, 1), (v + 1) / 2)
end

function probe(u, v)
  return "D", ray(u, v), "t", hit_sphere(O, ray(u, v), C, r)
end

--- checks
-- Straight ahead
hit_sphere(vec3(0, 0, 0), vec3(0, 0, -1), vec3(0, 0, -5), 1) --> 4
-- if nil: This ray does meet the sphere: with disc above zero there are two hits.
-- if 6: That's where the ray comes out of the sphere; the camera sees where it goes in.
-- if 3: Is the square root there? sqrt(disc).
-- if 9: All of it is divided by 2 * a: (-b - root) goes in brackets.
-- if -4: The formula starts with -b, not with b.
-- if -6: The formula starts with -b, not with b.
-- else: The centre is 5 away and the radius is 1: the ray goes in at 4.

-- With D twice as long
hit_sphere(vec3(0, 0, 0), vec3(0, 0, -2), vec3(0, 0, -5), 1) --> 2
-- if 3: That's where the ray comes out of the sphere; the camera sees where it goes in.
-- if 8: It's divided by 2 * a, and here a isn't 1.
-- if 32: x / 2 * a is (x / 2) * a: the 2 * a goes in brackets.
-- else: The t counts in lengths of D: with one twice as long, half as many.

-- It misses
hit_sphere(vec3(0, 0, 0), vec3(0, 1, -1), vec3(0, 0, -5), 1) --> nil
-- if nan: nan is what the square root of a number below zero gives: there, the ray misses.
-- else: This ray goes over the sphere: with disc below zero there's no t to return.

-- It grazes the edge
hit_sphere(vec3(1, 0, 0), vec3(0, 0, -1), vec3(0, 0, -5), 1) --> 5
-- if nil: With disc at exactly zero the ray touches the sphere at one point: that's a hit too.
-- else: The ray touches the sphere at a single point, 5 ahead.

-- From inside
hit_sphere(vec3(0, 0, -5), vec3(0, 0, -1), vec3(0, 0, -5), 1) --> 1
-- if -1: A t below zero is behind the ray's start: from in here it sees the other one.
-- if nil: One hit is behind, but the other is ahead: that's the one it sees.
-- else: The ray starts at the centre: the surface is one radius away.

-- The sphere behind
hit_sphere(vec3(0, 0, 0), vec3(0, 0, -1), vec3(0, 0, 5), 1) --> nil
-- if -6: A t below zero is behind the camera: it isn't seen.
-- if -4: A t below zero is behind the camera: it isn't seen.
-- else: Both hits are behind the camera: there's nothing to see.
