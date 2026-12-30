#pragma once

// Lessons: a few steps of words and moving figures that teach one idea at a time,
// from the geometry of the plane to how a path tracer makes an image. One JSON
// file per lesson in assets/lessons, and the course that orders them,
// course.json, beside them: parts of a few lessons each.
//
//   {
//     "parts": [
//       {
//         "title": "Rays",
//         "summary": "One sentence, for the course's map.",
//         "lessons": [ "one_ray_per_pixel.json", "where_a_ray_meets_a_circle.json" ]
//       }
//     ]
//   }
//
// Every lesson file in the folder is in the course, once. A lesson is written by
// hand too:
//
//   {
//     "title": "One ray per pixel",
//     "summary": "One sentence, for the list of lessons.",
//     "scene": "scenes/one_ray_per_pixel.json",
//     "steps": [
//       {
//         "title": "A pixel's ray",
//         "text": [ "A paragraph.", "Another paragraph." ],
//         "try": [ "Something to try, in a line or two." ],
//         "figure": { "kind": "ray_sphere", "show": [ "point" ] },
//         "image": { "file": "images/a_picture.png", "caption": "What it shows." },
//         "setup": { "inspect": { "at": [ -1.3, 1, 0 ] }, "trail_view": true }
//       }
//     ],
//     "references": [
//       { "title": "Ray Tracing in One Weekend", "by": "Peter Shirley and others",
//         "url": "https://raytracing.github.io/", "watch": false }
//     ]
//   }
//
// A lesson with a "scene" (in assets/lessons/scenes) is taken in the lab: its page
// beside the scene, and each step's "setup" sets the lab up for what it says. One
// without is a page of its own, all words and figures, and its steps have no setup.
// A step of a lesson with a scene can be such a page too, with "page": true, for a big
// figure or a code exercise: the lab is out of sight until the next step that isn't.
// Its "references" are for reading or watching more (a video: "watch": true), shown
// at its end; web addresses only.
//
// The paragraphs, the things to try, a task and a caption are rich text
// (ui/rich_text.hpp): **bold**, *italic*, `code`, [links](https://...) and formulas
// in a little LaTeX, $inline$ or $$on a line of their own$$. An image (a PNG, in
// assets/lessons) shows under the step's figure, with its caption.
//
// Among a step's paragraphs there can be code to read, a few lines of GLSL in a box of
// their own (up to 62 letters each: longer ones are drawn smaller):
//
//         "text": [
//           "The sky's colour, as Raytrail has it:",
//           { "glsl": [ "sky = mix(sky_horizon, sky_zenith, 0.5 * (dir.y + 1.0));" ],
//             "from": "engine/assets/shaders/sky.fs" }
//         ]
//
// "from", when they're Raytrail's own, is their file in its repository: the lessons test
// checks that they're there as they're quoted, but for the comments and the blanks. A
// comment that is only "// ..." says that some are left out.
//
// In a figure's place a step can have a code exercise, which the reader writes in Lua:
//
//         "task": "Make `half` give half of what it's given.",
//         "code": "code/half.lua"
//
// Its file (in assets/lessons/code) has the code it starts with, a solution, the picture
// it draws and the checks it's to pass: learn/code_exercise.hpp says how one is written.
// One with nothing to solve, code to play with, has no task.
//
// A step's figure is drawn above its words (learn/figures.hpp). "show" names the
// parts it shows besides what it always shows; they ease in and out as the steps go
// by, and what was done to the figure (a point dragged) stays while the lesson lasts.
// A value on a slider counts on the steps that show the slider; on the others, the
// figure is as it starts:
//
//   "point":       the plane, its axes, and a point P to drag. "coordinates": P's (x, y);
//                  "projections": P's feet on the axes; "quadrants": the signs of x and y.
//   "vector":      two points A and B, and the vector from A to B. "components": its two
//                  legs, across and up; "label": B - A, worked out; "copies": the same
//                  vector at other places; "origin": the same vector from the origin.
//   "vector_sum":  two vectors u and v from the origin. "sum": v from u's tip, and u + v;
//                  "parallelogram": u from v's tip too; "scale": k u, k on a slider;
//                  "difference": u - v, from v's tip to u's.
//   "length":      a vector v from the origin. "triangle": its legs, at right angles;
//                  "length": its length, worked out; "unit": the unit circle and v / |v|.
//   "dot":         two vectors a and b from the origin. "value": a . b, worked out;
//                  "angle": the angle between them; "projection": a's shadow on b.
//   "line":        a point O and a direction D, and the line through them. "point": P(t),
//                  t on a slider; "ray": the half where t >= 0; "segment": from t = 0 to
//                  1; "normal": a normal n, and a point Q coloured by its side.
//   "circle":      a centre C, a point on the circle that sets its radius, and a point Q.
//                  "distance": |Q - C| against r; "equation": the circle's equation.
//   "ray_circle":  a ray, O + t D, dragged by its origin and the tip of its direction.
//                  "point": P(t) running along it, with its t; "circle": a circle, its
//                  centre C and radius r, and the distance from P to C; "hits": where
//                  the ray meets the circle, t1 and t2, and the discriminant (the ray
//                  sweeps to and fro by itself). "ray_sphere": the same, of a sphere.
//   "space":       3D axes and the ground, seen from a view dragged round; a point P set
//                  by three sliders. "coordinates": its (x, y, z); "box": its feet on
//                  the ground and the axes; "length": its distance from the origin.
//   "cross":       3D, two vectors a and b dragged on the ground. "parallelogram": the
//                  one they span; "cross": a x b; "area": its length, the area; "swap":
//                  b x a too.
//   "matrix":      a 2x2 matrix, its columns (where the axes land) dragged. "grid": the
//                  plane's grid as the matrix moves it; "shape": an F, moved; "point": a
//                  point and where it lands; "matrix": the matrix, written out.
//   "transform":   an F turned, stretched and moved. "rotate": an angle, on a slider;
//                  "scale": sx and sy, on sliders; "translate": its origin, dragged;
//                  "order": the other order too, ghosted; "homogeneous": the 3x3 matrix;
//                  "vector": a direction, which moving doesn't move.
//   "frames":      an object with axes of its own, dragged and turned on the world's.
//                  "local": its own grid, and a point's coordinates on it; "world": the
//                  point's world coordinates; "child": a second object on the first;
//                  "inverse": a world point, and where it is on the object's axes.
//   "projection":  a camera from the side, its eye and its image, and a point dragged in
//                  front. "ray": the ray from the point to the eye; "similar": the two
//                  triangles; "pixels": the image's pixels, the one hit lit; "depth": a
//                  second point, twice as far; "focal": the image's distance, on a slider.
//   "normal":      a circle and a ray dragged as ray_circle's, landing on it at P (it
//                  sweeps by itself until dragged). "normal": the circle's normal at P,
//                  (P - C) / r; "colour": the normal as a colour, (n + 1) / 2, round the
//                  rim too; "inside": the ray may start inside, its normal turned to face it.
//   "closest":     three numbered circles and a ray dragged among them. "hits": where it
//                  meets each, the first one bright and what's behind it hidden;
//                  "search": the circles tested one by one, t_max closing in.
//   "pixel_samples": a circle, dragged, over an image of coarse pixels, each the share of
//                  its samples that see the circle, and a marked pixel up close.
//                  "samples": how many per pixel, on a slider; "pattern": where they go
//                  in the pixel, at random and Halton's.
//   "scatter":     a matte surface, a ray landing on it, and its bounces. "uniform": in
//                  every direction alike; "lambert": as the cosine says, with its circle;
//                  "histogram": the bounces' angles, counted; "acne": the point up close,
//                  a hair under the surface, and t_min.
//   "gamma":       the greys of light from 0 to 1, written as they are. "corrected": the
//                  same, square-rooted; "value": a value to store, on a slider.
//   "reflect":     a mirror, a ray dragged as ray_circle's, and its reflection. "normal":
//                  the normal, and the angles in and out; "formula": D's part along the
//                  normal, flipped; "fuzz": a fuzz on a slider, and the reflections it scatters.
//   "refract":     air above, glass below, and a ray through the surface, turned round
//                  where it meets it (it sweeps by itself until dragged). "angles": the two
//                  angles, and Snell's law worked out; "ior": the glass's index, on a slider;
//                  "inside": the ray may come from inside, past the critical angle;
//                  "schlick": how much of it is reflected, and the curve of it.
//   "camera":      3D, a camera's eye dragged on the ground and raised on a slider, looking
//                  at a ball. "axes": its own axes u, v, w; "cross": how cross products
//                  make them from an up vector; "image": its image, and the rays through
//                  its corners; "fov": the field of view, on a slider; "roll": the up
//                  vector tilted, on a slider.
//   "lens":        a camera's lens from the side, the plane in focus, and a pixel's rays
//                  from all over the lens. "objects": three balls at three depths, and how
//                  blurred each comes out; "aperture" and "focus": each on a slider.
//   "shadow":      a ball over the ground, a light above it and a point P on the ground,
//                  dragged along it (the light dragged too, but not in an exercise). "ray":
//                  P's shadow ray, yellow when it reaches the light, red where the ball stops
//                  it, and the ball's shadow; "size": a lamp as wide as a lamp, its shadow's
//                  soft edge, and the share of it P sees; "samples": shadow rays to random
//                  spots of the lamp, and how many get there; "search": bounces leaving P
//                  every way, as a matte surface sends them, and the few that find the lamp.
//   "lambert":     sunlight, a beam of parallel rays, on the ground, the sun dragged round.
//                  "spread": the angle, the beam's width and the stretch of ground it lights,
//                  w / cos(theta); "dot": the light on each bit of ground, by n . l.
//   "falloff":     3D, a bulb and the rays through a square a unit away. "squares": screens
//                  2 and 3 away, the same light over 4 and 9 squares; "distance": a screen d
//                  away, d on a slider.
//   "sky_map":     an HDR sky's map, the whole sphere of directions unrolled, and a globe of
//                  directions beside it. "direction": a direction, set by dragging on the
//                  map, and its place there; "formula": u and v worked out from it; "turn":
//                  the sky turned, on a slider; "sun": the map's sun, and its share of the
//                  light; "solid_angle": how much of the sky a row of the map covers;
//                  "samples": directions drawn as the sky's light comes, as the path tracer
//                  draws them.
//   "bounce":      a room from the side, a lamp in its ceiling and a point P on the ceiling,
//                  dragged along it. "direct": the room as the lamp lights it straight;
//                  "path": bounces from P, and shadow rays from where they land; "colour":
//                  what the bounces bring back to P, averaged.
//   "tint":        a light's colour, a wall's (on three sliders) and the light it sends on:
//                  one times the other, channel by channel. "second": a white ball's after it.
//   "series":      each bounce a share a of the one before. "albedo": a, on a slider; "sum":
//                  every bounce stacked, against 1 / (1 - a).
//   "hemisphere":  a point P on a surface and the half circle of directions over it. "light":
//                  the light coming in, through a window and dimly from the rest; "cosine":
//                  each direction's by its cosine, and their sum; "window": its edges,
//                  dragged; "recursion": one direction's light, leaving another point;
//                  "estimate": random directions, and their average closing in on the sum.
//   "monte_carlo": points thrown at random into a square round a circle, and pi guessed
//                  from how many land in the circle, the guess redone as more come in.
//                  "error": the guesses against pi, and how far off they may be, sigma /
//                  sqrt(N); "stratified": one point in each cell of a grid, and its
//                  guesses; "samples": N fixed, on a slider (its log, base 2).
//   "estimator":   a function f over 0 to 1, a dim light and a bright spot, its area the
//                  sum wanted; samples x drawn with a density p, each saying f(x) / p(x),
//                  and their average. "shape": p, from even to f's own shape, on a slider;
//                  "spread": how far what one sample says may be from the sum.
//   "inverse_cdf": a uniform number u, dragged up its axis, through the cosine's cumulative
//                  curve to the bounce's angle theta, and the bounce itself. "pdf": the
//                  density, cos(theta) / 2; "samples": bounces drawn so, as they come.
//   "mis_weights": the directions from a point: the light's (shadow rays), flat across the
//                  light, and a glossy surface's lobe (bounces), and a direction marked,
//                  dragged across. "weights": each one's share of the light by the power
//                  heuristic; "roughness": the lobe's width, on a slider.
//   "roulette":    the light a path still carries, bounce by bounce. "chance": the chance
//                  the roulette gives it to go on, from the fourth hit; "average": many
//                  paths played out, what they bring back with and without the roulette;
//                  "weight": the bet, going on with a chance q carrying w times the light,
//                  as an area, q wide and w tall, and its average; w on a slider.
//   "noise_filter": a small noisy picture and the same one filtered, each with how far it is
//                  from the finished one; a pixel marked, dragged, and the ones that count for
//                  it. The filter averages them all alike, but for what it is told of them:
//                  "shape": which way each faces, and how far it is; "paint": its colour, the
//                  albedo; "light": how noisy it is. "samples": how many the picture has per
//                  pixel, on a slider.
//   "filter_passes": a row of the picture and what each of the filter's passes makes of it,
//                  reading five pixels, one, two, four and eight apart; the way down of the
//                  one under the mouse. "passes": how many, on a slider.
//   "slabs":       a box and a ray aimed at it, and under them the times t it is between
//                  the box's sides (it sweeps by itself until dragged). "shape": a shape of
//                  triangles in the box, and what is tested; "slab": between the left and
//                  right sides alone; "slabs": that and between the lower and upper ones,
//                  and the times in both at once.
//   "box_3d":      3D, the same with a box in space, its three pairs of sides coloured as
//                  the axes, and a ray that sweeps over it.
//   "bvh":         twelve shapes and a ray dragged among them, each shape tested in turn.
//                  "tree": boxes round them, in two and in two again, and the tree they
//                  make, a level at a time; "walk": the ray's walk down it, move by move.
//   "growth":      how many tests a ray takes as the shapes grow from 16 to 65536, one by
//                  one and with the tree, as measured; a mark dragged along.
//   "box_chance":  random rays across a box, and a smaller box in it, dragged by two
//                  corners: how many cross that one too, and its border against the big one's.
//   "cut":         a row of twelve shapes cut in two, the cut dragged along, and the boxes
//                  of its two sides. "cost": what each cut costs, the share S_L / S of the
//                  border times the shapes, for each side, against testing them all.
//   "copies":      the world, with three copies of a model and a ray to drag among them,
//                  and the model's own space, with its one tree and the ray as each copy
//                  whose box it crosses sees it.
//   "coverage":    a triangle over an image of coarse pixels, its corners dragged, and the
//                  pixels whose centre it covers. "sides": a point P, dragged from pixel to
//                  pixel, and the three numbers that say which side of each edge it is on;
//                  "box": the pixels in the box round it, the ones that get tested, and how
//                  many are for nothing; "shared": two triangles that share an edge, and
//                  the pixels right on it painted twice, not at all, and once by the rule.
//   "barycentric": a triangle and a point P in it, all dragged, the three parts P cuts it
//                  into, and their shares of it, the corners' weights. "mix": a colour at
//                  each corner, mixed by the weights.
//   "perspective_mix": a wall of even planks from above, its ends dragged, and its image; a
//                  place along that, on a slider, and where on the wall it is, mixing the
//                  ends in equal parts and counting their distances.
//   "depth_buffer": three triangles that cover each other in a circle, painted one after
//                  another beside what should be seen; a click paints one last.
//                  "distance": the distance each pixel keeps, and so what goes over what.
//   "depth_steps": a depth buffer of 16 steps, from the near plane, on a slider, to the far
//                  one: where each step starts. "surfaces": a ball nearby and two surfaces
//                  far away, told apart when they fall in different steps.
//   "journey":     a corner Q of a house on the house's own axes, in the world, on the
//                  camera's axes and on the screen, by M, V and P; the house and the camera
//                  dragged in the world. "programs": in their place, the stages a triangle
//                  goes through in the graphics card, and the two the reader writes.
//   "clip":        a triangle from the side, its corners dragged, cut by the camera's near
//                  plane, and where dividing would draw a corner behind the eye. "boxes": in
//                  its place, a camera from above that turns, and the objects whose box is
//                  in what it sees, some of them for nothing.
//   "faces":       3D, a pyramid turned by dragging it, and its six triangles as they are on
//                  the screen, their corners counted: the ones that go anticlockwise are
//                  drawn.
//   "facets":      the same ball of triangles three times, of as many slices as a slider
//                  says, under a light to drag: its colour worked out for each triangle, for
//                  each corner and for each pixel, and how many times that is.
//   "highlight":   a surface from the side, a light and an eye to drag, and P as that eye
//                  sees it. "curve": how bright P is from every side; "halfway": the
//                  direction halfway between the light and the eye, against the normal;
//                  "shininess": a slider for it.
//   "shadow_map":  a scene from the side under a sun to drag, and the map of what it sees:
//                  a ray from each texel, and how far it goes. "point": P, dragged along the
//                  surfaces, how far it is from the map and what its texel keeps; "margin":
//                  the shadows as the map tells them, with a margin on a slider: stripes when
//                  it's short, and light at the foot of a wall when it's long; "soft": their
//                  edges, reading as many texels as a slider says.
//
// A figure can set an exercise, its "goal", that it checks as the reader drags; the
// step's "task" says what to do, in words. A goal's target is given, or "random":
// a new one each time, and Another one after each solved, to practise. The task's
// words can show the target: {x} and {y}, {k}, {length}.
//
//   "point":       { "place": [x, y] }: put P there
//   "vector":      { "make": [x, y] }: make B - A that vector
//   "vector_sum":  { "sum": [x, y] }: make u + v that vector
//   "length":      { "length": l }: make |v| that length ("random": the square root of
//                  a whole number, {length})
//   "dot":         { "perpendicular": true }, or { "dot": k }: make a . b that number
//   "line":        { "on_line": true }: put Q on the line
//   "circle":      { "on_circle": true }: put Q on the circle
//   "ray_circle", "ray_sphere": { "graze": true }: make the ray only just touch it
//   "space":       { "place": [x, y, z] }: put P there ({x}, {y}, {z})
//   "cross":       { "area": k }: make |a x b|, the parallelogram's area, k
//   "matrix":      { "matrix": [a, b, c, d] }: make the matrix [[a, b], [c, d]] ({matrix};
//                  random: one of a few with names, {name})
//   "transform":   { "match": [angle, sx, sy, tx, ty] }: fit the F onto its ghost (random:
//                  only what the figure shows can change)
//   "frames":      { "land": [x, y] }: move the object so its point lands there
//   "projection":  { "pixel": k }: put the point where its image lands on pixel k
//                  (counted from the top, from 1)
//   "normal":      { "face": [x, y] }: aim the ray so that, where it lands, the circle
//                  faces that way, from outside ({x}, {y})
//   "closest":     { "first": k }: aim the ray so that circle k is the first it meets
//   "pixel_samples": { "cover": k }: move the circle so that k of the marked pixel's 16
//                  samples see it
//   "gamma":       { "gamma": k }: store the value that shows k of the light ({k})
//   "reflect":     { "bank": [x, y] }: aim the ray, from where it starts, so that its
//                  reflection passes through that point (marked)
//   "refract":     { "bend": degrees }: tilt the ray, from the air, so that it goes on at
//                  that angle in the glass; { "critical": true }: tilt it, from inside,
//                  to the critical angle
//   "camera":      { "look": [x, y, z] }: place the eye so that the camera looks that way
//   "lens":        { "balance": true }: focus so that the near ball and the far one come
//                  out as blurred
//   "shadow":      { "edge": true }: put P where its shadow ray only just grazes the ball;
//                  { "share": k }: put P where it sees k of the lamp ({k})
//   "lambert":     { "cosine": k }: turn the sun so that the ground gets k of the light it
//                  gets from straight above ({k})
//   "falloff":     { "spread": k }: move the screen to where the light through the first
//                  square covers k squares ({k})
//   "sky_map":     { "find": [x, y, z] }: find the place on the map of that direction (its
//                  arrow shown on the globe; {x}, {y}, {z})
//   "tint":        { "tint": [r, g, b] }: colour the wall so that it sends that light on
//                  ({x}, {y}, {z})
//   "series":      { "total": k }: set the albedo so that the direct light and every bounce
//                  come to k times the direct light ({k})
//   "hemisphere":  { "gather": k }: open the window so that P gathers k ({k})
//   "monte_carlo": { "shrink": k }: set the samples so that the error is k times smaller
//                  than with 64 ({k}; random: 2, 4 or 8)
//   "inverse_cdf": { "send": degrees }: drag u so that the bounce leaves at that angle
//                  ({k}; random: 30, 45 or 60 either way)
//   "mis_weights": { "split": k }: mark a direction where the shadow rays' share is k
//                  ({k}; random: 0.25, 0.5 or 0.75)
//   "roulette":    { "fair": q }: a path goes on with the chance q: set w so that, on
//                  average, it carries the light it had ({k}; random: one of a few)
//   "filter_passes": { "reach": k }: set as few passes as it takes for the pixel k away to
//                  count ({k}; random: 1 to 30)
//   "slabs":       { "through": k }: aim the ray so that it is in the box for k units ({k};
//                  random: 1 to 3, by halves)
//   "bvh":         { "walk": k }: for the k-th of twelve rays, click the leaves whose shapes
//                  get tested
//   "box_chance":  { "chance": k }: size the small box so that k of the rays that cross the
//                  big one cross it too ({k}; random: 0.3 to 0.7)
//   "cut":         { "cheapest": k }: cut the k-th of many rows where it costs least; a
//                  cut's cost is told as it is let go
//   "copies":      { "take": k }: one copy, placed by a turn, a scale and a move, and a ray,
//                  the k-th of nine such: drag the ray to where the model sees it
//   "coverage":    { "cover": k }: move the corners so that it covers k pixels ({k}; random:
//                  15 to 70)
//   "barycentric": { "weigh": [a, b, c] }: put P where its weights are those ({x}, {y}, {z};
//                  random: in tenths)
//   "depth_steps": { "apart": k }: in the k-th of seven scenes, move the near plane so that
//                  the two surfaces are told apart and the ball isn't cut off
//   "faces":       { "front": k }: in the k-th of sixteen views, click the triangles that
//                  get drawn
//   "highlight":   { "shine": [surface, light] }: the surface tilted and the light set, in
//                  degrees from straight up: put the eye where the shine is brightest
//   "shadow_map":  { "margin": sun }: the sun so many degrees from straight up: the smallest
//                  margin with no stripes
//
// A step's setup holds only what it changes. Entering a step sets the lab up as
// the lesson starts it (lesson_defaults) and then applies the setup of every step
// up to it, in order, so a step looks the same however it is reached: by Next, by
// Back or by its dot. "play" alone belongs to its own step. Every key is optional:
//
//   "mode":           "render" (the path tracer) or "edit"
//   "camera":         { "position": [x, y, z], "target": [x, y, z], "fov": degrees (vertical) }
//   "view":           "image", "normals", "albedo", "bvh_cost", "bounces", "light_by_bounce" or "noise"
//   "light_bounce":   the bounce Light by bounce shows (0: the light the camera ray finds)
//   "light_bounce_only": true for that bounce alone, false for every bounce up to it
//   "cost_scale":     the BVH Cost shown brightest, in tests (1-100000)
//   "noise_scale":    the relative error the Noise view shows brightest, in percent (0.1-1000)
//   "samples":        how many samples the preview accumulates (1-500)
//   "max_bounces":    bounces per path (1-16)
//   "features":       { "gi", "soft_shadows", "reflections", "refraction": true or false }
//   "techniques":     { "nee", "cosine", "roulette", "mis", "spread", "bvh": true or false }
//   "noise_filter":   true smooths what is left of the image's noise (Raytracer Settings > Sampling)
//   "compare":        "off", "nee", "cosine", "roulette", "mis", "spread", "bvh" or "filter" (the
//                     noise filter): splits the view; "triangles": past the split, the real-time
//                     view
//   "compare_split":  where the split is, across the image (0-1)
//   "triangles":      what the real-time view shows there: the "image", "each" triangle in a
//                     colour of its own, or the "distances"
//   "aperture":       the lens's radius, for depth of field (0-0.5; 0: a pinhole, all sharp)
//   "focus_distance": how far from the camera things are sharp (0.1-100)
//   "sky":            the sky's intensity (0-2; 0: black, and no light from it); a step
//                     without it, as the lesson's scene has it
//   "ambient":        the ambient fill, the floor of light where none reaches (0-1); a step
//                     without it, as the lesson's scene has it
//   "inspect":        { "at": [x, y, z] }: the Path Inspector shows the pixel that sees this
//                     point of the world, wherever the camera and the image's size put it;
//                     { "point": [x, y, z] }: it shows that point itself, its samples' paths
//                     fanning out from it (the camera's ray to it must reach it);
//                     false: neither
//   "path_steps":     how many steps of the path show (1: the camera ray alone); 0: all of it
//   "path_samples":   how many samples' paths show faint around it (4-128); 0: none
//   "play":           true plays the path back from its start (this step only)
//   "trail_view":     true shows the Trail View, false hides it
//   "walk_bvh":       true walks the BVH for the path's camera ray (the Path Inspector's
//                     Walk the BVH), from its start; false stops
//
// A key the format doesn't know, or a value of the wrong kind or out of range, is an
// error that names it and where it is: the editor logs it, and the lessons test fails.
//
// The course in another language: a folder named for it beside the lessons
// (assets/lessons/es), with a file of the same name for each lesson translated, and
// course.json for the parts. A translation has only the words, where the lesson has
// them, and every step, in order; the rest (the scene, the figures, the setups) is
// the lesson's own:
//
//   {
//     "title": "Un rayo por píxel",
//     "summary": "...",
//     "steps": [
//       { "title": "...", "text": [ "..." ], "try": [ "..." ], "task": "...", "image": { "caption": "..." } }
//     ]
//   }
//
//   course.json:  { "parts": [ { "title": "...", "summary": "..." } ] }
//
// The code among a step's paragraphs is in its translation too, the same with its comments
// in the language. A code exercise is translated in a file of its own, of the same name:
// the same code with its comments, its checks' names and their hints in the language
// (es/code/half.lua).
//
// What a translation leaves out stays in English; the lessons test checks that each
// language the editor has (assets/lang) translates all of it, keeping the formulas,
// the links and a task's {targets}.

#include "editor/learn/code_exercise.hpp"

#include <raylib.h>
#include <nlohmann/json_fwd.hpp>
#include <raytrail/render/renderer.hpp>
#include <raytrail/systems/raytracer_system.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace editor::lessons {

	struct Camera {
		Vector3 position{};
		Vector3 target{};
		float fov = 45.0f;
	};

	// What the Path Inspector shows: the pixel that sees `at`, the point `at`
	// itself, or nothing.
	struct Inspect {
		enum class Kind { None, Pixel, Point };
		Kind kind = Kind::None;
		Vector3 at{};
	};

	// What a step sets up (see the format above); a key left out is unset.
	struct Setup {
		using Compare = raytrail::systems::RaytracerSystem::Compare;

		std::optional<bool> render;
		std::optional<Camera> camera;
		std::optional<raytrail::systems::DebugView> view;
		std::optional<float> light_bounce;
		std::optional<bool> light_bounce_only;
		std::optional<int> cost_scale;
		std::optional<float> noise_scale;   // a fraction (the file says it in percent)
		std::optional<int> samples;
		std::optional<int> max_bounces;
		std::optional<bool> gi, soft_shadows, reflections, refraction;
		std::optional<bool> nee, cosine, roulette, mis, spread, bvh;
		std::optional<bool> noise_filter;
		std::optional<Compare> compare;
		std::optional<float> compare_split;
		std::optional<raytrail::render::Shown> triangles;
		std::optional<float> aperture, focus_distance;
		std::optional<float> sky;
		std::optional<float> ambient;
		std::optional<Inspect> inspect;
		std::optional<int> path_steps;
		std::optional<int> path_samples;
		bool play = false;
		std::optional<bool> trail_view;
		std::optional<bool> walk_bvh;
	};

	// A step's figure (see the format above): which one, the parts it shows, and the
	// exercise it sets, if it sets one.
	struct Figure {
		enum class Kind { Point, Vector, VectorSum, Length, Dot, Line, Circle, RayCircle, RaySphere,
			Space, Cross, Matrix, Transform, Frames, Projection,
			Normal, Closest, PixelSamples, Scatter, Gamma, Reflect, Refract, Camera, Lens,
			Shadow, Lambert, Falloff, SkyMap, Bounce, Tint, Series, Hemisphere,
			MonteCarlo, Estimator, InverseCdf, MisWeights, Roulette, NoiseFilter, FilterPasses,
			Slabs, Box3d, Bvh, Growth, BoxChance, Cut, Copies,
			Coverage, Barycentric, PerspectiveMix, DepthBuffer, DepthSteps, Journey, Clip, Faces,
			Facets, Highlight, ShadowMap };
		Kind kind = Kind::Point;
		std::vector<std::string> show;
		std::string goal;          // the exercise ("place", "perpendicular", ...); "" for none
		std::vector<float> target; // its target: [x, y], or [k]; none when random or a flag
		bool random = false;       // a new target each time
		bool shows(const char* part) const;
	};

	// An image in a step, under its figure.
	struct Image {
		std::string file;           // as written: relative to the lesson's folder
		std::filesystem::path path; // and resolved, when loaded from a folder
		std::string caption;        // rich text
	};

	// Something to read or watch elsewhere, after a lesson.
	struct Reference {
		std::string title;
		std::string by;
		std::string url;    // a web address
		bool watch = false; // a video
	};

	// Words, rich text; or a few lines of GLSL to read.
	struct Paragraph {
		std::string text;
		bool code = false; // it's GLSL
		std::string from;  // Raytrail's file it's quoted from ("": of no file)
		bool operator==(const Paragraph&) const = default;
	};

	struct Step {
		std::string title;
		std::vector<Paragraph> text;
		std::vector<std::string> try_this; // things to try, one each
		std::string task;                  // the figure's exercise, or the code's, in words ("" without one)
		std::optional<Figure> figure;
		std::optional<CodeExercise> code;  // in a figure's place (read from its file with the course)
		std::optional<Image> image;
		Setup setup;
		bool has_setup = false;            // the step has a "setup" (only a lesson with a scene can)
		bool page = false;                 // it takes the whole page, in a lesson with a scene
	};

	struct Lesson {
		std::string id;                    // its file name without ".json": what progress is kept under
		std::string file;                  // the lesson's file name, for errors
		std::string title;
		std::string summary;
		std::string scene;                 // as written: relative to the lesson's folder ("": a page lesson)
		std::filesystem::path scene_path;  // and resolved, when loaded from a folder
		std::vector<Step> steps;
		std::vector<Reference> references;
		bool has_scene() const { return !scene.empty(); }
		// That step is taken in the lab, beside the scene.
		bool in_lab(int step) const {
			return has_scene() && step >= 0 && step < static_cast<int>(steps.size()) && !steps[step].page;
		}
	};

	// A part of the course: a few lessons, in order.
	struct Part {
		std::string title;
		std::string summary;
		std::vector<int> lessons;          // into Course::lessons
	};

	struct Course {
		std::vector<Part> parts;
		std::vector<Lesson> lessons;       // in the course's order, part after part
	};

	// Parses a lesson. On an error, returns nothing and says what is wrong and where
	// ("step 2, setup: unknown key \"veiw\"").
	std::optional<Lesson> parse(const nlohmann::json& json, std::string& error);

	// The course in `dir`: course.json and the lessons it lists, their scenes resolved
	// from there and their code exercises read. A lesson that doesn't load is left out,
	// with an error naming it, and so is a lesson file the course doesn't list, or an
	// exercise no lesson has. In a `language` other than English, its words are the ones
	// in `dir`/<language> (see above), where it has them.
	Course load_course(const std::filesystem::path& dir, std::vector<std::string>& errors, const std::string& language = "en");

	// A lesson's words, or the course's (its parts' titles and summaries), in another
	// language: a translation's file (see above) put over them. On an error, changes
	// nothing and says what is wrong and where.
	bool translate(Lesson& lesson, const nlohmann::json& words, std::string& error);
	bool translate(Course& course, const nlohmann::json& words, std::string& error);

	// The words of `from`, the same course loaded in another language, put in
	// `course`, the rest kept as it is: the parts' and the lessons' titles and
	// summaries, each step's words, its image's caption and its code exercise, the
	// same code with other comments. (The language changed
	// while a lesson is being taken: it stays where it is, its figure as it was.) A
	// lesson `from` doesn't have, or has with other steps, keeps its words, and so do
	// the parts if `from` has other parts.
	void take_words(Course& course, const Course& from);

	// How the lab starts every lesson, before its first step: the image in Render
	// mode, every feature and technique on, no split, a pinhole (all sharp), nothing
	// inspected. (Not the camera: a lesson's first step sets it. Nor the sky and the
	// ambient fill, the lesson's scene's: each step begins from those the scene has.)
	Setup lesson_defaults();

	// Overlays `over` on `base`: whatever `over` sets.
	void merge(Setup& base, const Setup& over);

	// What entering step `index` of `lesson` sets up: lesson_defaults, then the setup
	// of every step up to it, in order ("play" only from step `index` itself).
	Setup setup_at(const Lesson& lesson, int index);

} // namespace editor::lessons
