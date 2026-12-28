-- Where a ray meets a sphere, in code: the three numbers of the quadratic. The picture
-- needs no more than its discriminant's sign.

--- start
-- Ray: O + t * D.  Sphere: centre C, radius r.
-- Gives the three numbers of its quadratic.
function abc(O, D, C, r)
  local oc = O - C

  -- Your turn: one line for each.
  local a = 0
  local b = 0
  local c = 0
  return a, b, c
end

--- solution
-- Ray: O + t * D.  Sphere: centre C, radius r.
-- Gives the three numbers of its quadratic.
function abc(O, D, C, r)
  local oc = O - C

  local a = dot(D, D)
  local b = 2 * dot(oc, D)
  local c = dot(oc, oc) - r * r
  return a, b, c
end

--- picture
local O, C, r = vec3(0, 0, 0), vec3(0, 0, -2.6), 1
local function ray(x, y) return vec3(x, y, -1.6) end

-- Where the ray meets the sphere, one colour; the sky where it doesn't.
function pixel(x, y)
  local a, b, c = abc(O, ray(x, y), C, r)
  if a > 0 and b * b - 4 * a * c >= 0 then return 0.95, 0.55, 0.25 end
  return mix(vec3(1, 1, 1), vec3(0.5, 0.7, 1), (y + 1) / 2)
end

function probe(x, y)
  local a, b, c = abc(O, ray(x, y), C, r)
  return "D", ray(x, y), "a", a, "b", b, "c", c, "b * b - 4 * a * c", b * b - 4 * a * c
end

--- checks
-- Straight ahead
abc(vec3(0, 0, 0), vec3(0, 0, -1), vec3(0, 0, -5), 1) --> 1, -10, 24
-- if 0, 0, 0: They're still at zero. The first is the dot product of D with itself.
-- if 1, 0, 0: a is right. Now b: twice the dot product of oc and D.
-- if 1, -10, 0: a and b are right. Now c: the dot product of oc with itself, less r squared.
-- if 1, -5, 24: b is missing its 2.
-- if 1, -5, 0: a is right; b is missing its 2.
-- if 1, 10, 24: b has the wrong sign: oc goes from C to O, O - C.
-- if 1, 10, 0: b has the wrong sign: oc goes from C to O, O - C.
-- if 1, -10, 25: What's left is to take r squared from c.
-- if 1, -10, 26: In c, r squared is taken away, not added.
-- else: Here O - C is (0, 0, 5) and D, (0, 0, -1): a is 1, b is 2 * -5 and c, 25 - 1.

-- With D twice as long
abc(vec3(0, 0, 0), vec3(0, 0, -2), vec3(0, 0, -5), 1) --> 4, -20, 24
-- if 2, -20, 24: a is the length of D squared: its dot product with itself.
-- if 1, -20, 24: Here D is 2 long: a isn't 1, but the dot product of D with itself.
-- else: Here D is (0, 0, -2): a is 4, and b, twice what it was.

-- A bigger sphere
abc(vec3(0, 0, 0), vec3(0, 0, -1), vec3(0, 0, -5), 2) --> 1, -10, 21
-- if 1, -10, 23: c takes away r squared, r * r, and not just r.
-- if 1, -10, 24: Here the radius is 2: c takes away r * r, which is 4.
-- else: Only c changes with the radius: it's 25 - 4.

-- From one side
abc(vec3(1, 2, 0), vec3(0, 0, -1), vec3(0, 0, -5), 1) --> 1, -10, 29
-- else: Here O - C is (1, 2, 5): its dot product with itself is 30.
