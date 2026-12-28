-- A gradient: the colour depends on how high up the pixel is.

--- start
-- White at the bottom, blue at the top.
function pixel(x, y)
  local white = vec3(1, 1, 1)
  local blue = vec3(0.5, 0.7, 1)

  -- Your turn: work out t, and mix them.
  return white
end

--- solution
-- White at the bottom, blue at the top.
function pixel(x, y)
  local white = vec3(1, 1, 1)
  local blue = vec3(0.5, 0.7, 1)

  local t = (y + 1) / 2          -- 0 at the bottom, 1 at the top
  return mix(white, blue, t)
end

--- picture

--- checks
-- White at the bottom
pixel(0, -1) --> vec3(1, 1, 1)
-- if nil: Nothing comes back: the mix needs its return.
-- if vec3(1.5, 1.3, 1): At the bottom y is -1, and t has to be 0: y can't be used as it is.
-- if vec3(0.5, 0.7, 1): It's upside down: t has to be 0 at the bottom, and it's 1.
-- if vec3(1.25, 1.15, 1): y + 1 / 2 is y + 0.5: the y + 1 goes in brackets.
-- else: At the bottom y is -1. There t has to be 0, for the mix to be all white.

-- Blue at the top
pixel(0, 1) --> vec3(0.5, 0.7, 1)
-- if vec3(1, 1, 1): It's still white: does it return the mix?
-- if vec3(0, 0.4, 1): From -1 to 1 there are 2 units: y + 1 has to be halved.
-- if vec3(0.25, 0.55, 1): y + 1 / 2 is y + 0.5: the y + 1 goes in brackets.
-- else: At the top y is 1. There t has to be 1, for the mix to be all blue.

-- Half and half in the middle
pixel(0, 0) --> vec3(0.75, 0.85, 1)
-- if vec3(1, 1, 1): In the middle y is 0, and t has to be 0.5, halfway from one colour to the other.
-- else: In the middle y is 0, and t has to be 0.5: half of each colour.

-- The same all along a row
pixel(1.5, 0) --> vec3(0.75, 0.85, 1)
-- else: The colour goes from the bottom to the top: it depends on y, and x changes nothing.
