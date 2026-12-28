-- An image is a function: a colour for each place. Nothing to solve: the first code of
-- the part, to change and see the picture change.

--- start
-- The colour of the pixel at (x, y):
-- how much red, green and blue, from 0 to 1.
function pixel(x, y)
  if x < 0 then
    return 0.95, 0.55, 0.25   -- orange
  end
  return 0.25, 0.45, 0.85     -- blue
end

--- picture
