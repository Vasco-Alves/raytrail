-- The three weights of a point in a triangle, and what they mix: the triangle of colours.

--- given
-- Which side of the edge from A to B the point P is on: above 0 to its left. It's twice
-- the area of the triangle A, B, P.
function side(A, B, P)
  return cross(B - A, P - A).z
end

--- start
-- The weights of P in the triangle A, B, C: how much
-- of its area is across from each corner.
function weights(P, A, B, C)
  local whole = side(A, B, C)
  -- Your turn: each part, over the whole.
  local a = 0
  local b = 0
  local c = 0
  return a, b, c
end

-- What the corners bring, mixed by the weights.
-- va, vb, vc: a colour, a normal, a distance...
function blend(a, b, c, va, vb, vc)
  -- Your turn: so much of each.
  return va
end

--- solution
-- The weights of P in the triangle A, B, C: how much
-- of its area is across from each corner.
function weights(P, A, B, C)
  local whole = side(A, B, C)
  local a = side(B, C, P) / whole
  local b = side(C, A, P) / whole
  local c = side(A, B, P) / whole
  return a, b, c
end

-- What the corners bring, mixed by the weights.
-- va, vb, vc: a colour, a normal, a distance...
function blend(a, b, c, va, vb, vc)
  return a * va + b * vb + c * vc
end

--- picture
local A, B, C = vec3(-1.25, -0.8, 0), vec3(1.25, -0.8, 0), vec3(0, 0.86, 0)
local red, green, blue = vec3(1, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1)

-- Outside, a weight is below 0. (And until they're written, they don't add up to 1.)
function pixel(u, v)
  local a, b, c = weights(vec3(u, v, 0), A, B, C)
  if a < 0 or b < 0 or c < 0 or a + b + c < 0.5 then return 0.09, 0.11, 0.15 end
  return blend(a, b, c, red, green, blue)
end

function probe(u, v)
  local a, b, c = weights(vec3(u, v, 0), A, B, C)
  return "a", a, "b", b, "c", c, "a + b + c", a + b + c
end

--- checks
-- At a corner
weights(vec3(0, 0, 0), vec3(0, 0, 0), vec3(6, 0, 0), vec3(0, 3, 0)) --> 1, 0, 0
-- if 0, 0, 0: They're still at 0. A's part is the triangle that A isn't in, B, C, P: side(B, C, P), over whole.
-- if 18, 0, 0: That's the area itself. Divide each one by whole, and the three add up to 1.
-- if -1, 0, 0: With its corners in the other order, the area has a minus: go round them as in whole, B, C, P.
-- if 0, 1, 0: Each corner has the part across from it, the triangle it isn't in: A's is B, C, P.
-- if 0, 0, 1: Each corner has the part across from it, the triangle it isn't in: A's is B, C, P.
-- else: P is at A: the triangle B, C, P is the whole one, and the other two have no area.

-- In the middle
weights(vec3(2, 1, 0), vec3(0, 0, 0), vec3(6, 0, 0), vec3(0, 3, 0)) --> 1 / 3, 1 / 3, 1 / 3
-- if 1 / 3, 0, 0: a is right. Now b, with the triangle C, A, P, and c, with A, B, P.
-- if 1 / 3, 1 / 3, 0: Two are right. Now c: the triangle A, B, P, over the whole.
-- else: Here the whole is 18, and each of the three parts, 6.

-- Nearer to B
weights(vec3(3, 1, 0), vec3(0, 0, 0), vec3(6, 0, 0), vec3(0, 3, 0)) --> 1 / 6, 1 / 2, 1 / 3
-- if 1 / 6, 1 / 3, 1 / 2: b and c are the other way round: B's part is the triangle C, A, P, and C's, A, B, P.
-- else: Here the whole is 18, and the parts are 3 for A, 9 for B and 6 for C.

-- Outside
weights(vec3(6, 3, 0), vec3(0, 0, 0), vec3(6, 0, 0), vec3(0, 3, 0)) --> -1, 1, 1
-- if 1, 1, 1: One has lost its sign. Below 0, it says that P is past the edge across from that corner.
-- else: Past the edge B C, A's weight is below 0, and the three still add up to 1.

-- Mixing three numbers
blend(0.5, 0.3, 0.2, 10, 20, 40) --> 19
-- if 10: That's only what A brings. Now, so much of each: a * va, and the same with the other two.
-- if 70: They're added up whole: each one is multiplied by its weight first.
-- if 70 / 3: That's their average, as if the three weighed the same.
-- else: 0.5 of 10, 0.3 of 20 and 0.2 of 40: 5 + 6 + 8.

-- Mixing three colours
blend(0.5, 0.5, 0, vec3(1, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1)) --> vec3(0.5, 0.5, 0)
-- else: A vector is multiplied whole by a number: half the red, and half the green.
