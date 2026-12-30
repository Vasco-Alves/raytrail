# Learning with Raytrail

Raytrail is a place to learn, and to practise, the mathematics and the ideas behind 3D graphics: the geometry of the plane and of space, vectors and the dot product, then rays, light and how a path tracer makes an image. It has two ways in, on the same project and the same scene:

- **Learn**, a course: lessons that teach one idea at a time, with figures that move and can be dragged, exercises that check themselves, code to write, and scenes the path tracer renders while you watch.
- **Create**, the editor: scenes of your own, to build, light, render and animate, for experiments, pictures and videos.

The two are one program on purpose. A lesson's scene can be taken over to Create to change and keep (*Open in Create*), and Create's tools (the Path Inspector, the Trail View, the debug views, the timeline) are the ones the lessons point at. This document is about Learn: what a lesson is made of, and where the course is going.

## What a lesson is made of

The course is `editor/assets/lessons/course.json`: parts, each a few lessons in order. A lesson is a JSON file beside it, written by hand. Its steps each have:

- **words**: paragraphs of rich text, with **bold**, *italic*, `code`, [links](https://raytracing.github.io/) and formulas in a small part of LaTeX (fractions, roots, norms, matrices), inline or on a line of their own; and blocks of GLSL in colours, with the file they come from when they are Raytrail's own;
- **a figure** (optional): a drawing above the words that moves by itself and can be dragged, its points snapping to the grid, its parts coming and going as the steps go by;
- **an exercise** (optional): a goal the figure checks as the reader lets go, or with each click where it's done by clicking ("put P at (3, −2)", "make a and b perpendicular"), with a target that can be random, and Another one after each solved, to practise;
- **code to write** (optional, in the figure's place): a function in Lua, the picture it draws, and checks with known answers; or a whole program to change at will, with nothing to solve;
- **an image** (optional): a PNG, with its caption;
- **things to try**.

A lesson can end with **references**: books, pages and videos to read or watch next, opened in the browser.

There are two kinds of lesson. A **page lesson** is words, figures and exercises alone: it fills Learn like a page of a book, and on a wide window in columns, the part's lessons and the lesson's steps on the left, the step's figure big in the middle, its words on the right. A **lesson with a scene** is taken in the lab: its page beside the scene, and each step sets the lab up for what it says (Render or Edit mode, the camera, the view, the techniques, a split screen (a technique both ways, the noise filter on one side, or rays beside triangles), the pixel or the point the Path Inspector shows, how much of its path plays, the Trail View). A step whose figure or code needs the room can be a page all the same (`page`), and the lab comes back with the next one that isn't. A step looks the same however it is reached, by Next, by Back or by its dot: its setup is the lesson's defaults with every step's setup up to it laid on top.

The full format, every key and its range, is in `editor/include/editor/learn/lessons.hpp`. The parser names any mistake and where it is, and the `lessons` test checks every lesson shipped: it reads; every exercise has its words; a scene lesson's scene opens, and every pixel it inspects is on the image and sees a surface; and the lines of GLSL said to be Raytrail's are in its shaders, so that a lesson can't be left quoting what has changed.

Figures are C++, one per kind, each with the parts a step can show and the exercises it can set. In the plane (`editor/src/learn/figures.cpp`): `point`, `vector`, `vector_sum`, `length`, `dot`, `line`, `circle`, and `ray_circle` (or `ray_sphere`). For space and transforms (`editor/src/learn/figures_space.cpp`): `space` and `cross`, drawn in 3D and turned by dragging, then `matrix`, `transform`, `frames` and `projection`, with sliders for the numbers that aren't points (an angle, a scale, a focal length). The other parts' are beside them, in `figures_rays.cpp`, `figures_light.cpp`, `figures_noise.cpp`, `figures_filter.cpp`, `figures_speed.cpp`, `figures_raster.cpp` and `figures_shading.cpp`.

A **code exercise** needs no C++: it's a file of its own in `editor/assets/lessons/code`, all Lua, with the functions already written that the reader's code can call (what they wrote in the steps before, most of the time), the code they start from, a solution, the code that draws a picture with what they write, and the checks, each a call, the answer it should give, and what to say of the wrong ones. Without a solution and checks it's code to play with. The reader's code runs in a Lua of its own, which has vectors and GLSL's functions for them (`vec3`, `dot`, `normalize`, `mix`) and nothing that reads files. The picture is painted as they type, by several threads at once, since no pixel needs another's answer: rough in a few hundredths of a second, then whole. With the mouse over a pixel, the page says what the function gives there. A mistake is explained in the reader's language, on its line; a loop without an end is cut short, and its line named. What they wrote is kept with their progress. The format is in `editor/include/editor/learn/code_exercise.hpp`, and the `lessons` test runs every exercise: its solution passes all of its checks, the code it starts from doesn't, and each language's copy is the same code with other comments.

How far each lesson got, and how many of its exercises were solved, is kept in the editor's config; the course's map shows it, and Continue goes on where you left off.

The course is in English and in Spanish, in the editor's language (chosen in the hub or in View > Language). A lesson's words in another language are a file of their own, `editor/assets/lessons/<code>/<lesson>.json` (`es` for Spanish), with only its words: its title, its summary and each step's (the title, the paragraphs, the things to try, the exercise's task and the image's caption), over the lesson's own, so that its scene, figures and setups are written once. The parts' words are in `<code>/course.json`. A word a translation doesn't have stays in English, but the `lessons` test fails unless each language translates every lesson whole, keeping its paragraphs, formulas, bold, code, links and the targets in its tasks.

## The course, as it is

| Part | Lessons |
| --- | --- |
| Geometry in 2D | Points and coordinates · Vectors · Adding and scaling vectors · Length and direction · The dot product · Lines, rays and segments · Circles · Where a ray meets a circle |
| Space and transforms | Three dimensions · The cross product · What a matrix does · Rotation and scale · Translation · Local and world · From space to the screen |
| Ray tracing | One ray per pixel · Surface normals · Many objects · Antialiasing · Diffuse surfaces · Metal · Glass · Placing the camera · Defocus blur |
| Light | Shadows and direct light · How much light · The sky as a light · Light that bounces · The rendering equation |
| Less noise | Noise · Importance sampling · Multiple importance sampling · Russian roulette · Filtering the noise |
| Speed | Rays and boxes · The BVH · Building the tree · Trees in trees |
| Graphics programming | An image is a function · A ray and a sphere, in code · A small ray tracer · From triangles to pixels · Inside a triangle · What is in front · A vertex's journey · A pixel's colour · Shadows without rays · Two ways to draw |

Geometry in 2D builds every idea on the one before: a point is two numbers; a vector is the move between two points; moves add up and scale; a vector has a length and a direction; the dot product says how far apart two directions point; a point and a direction make a line, cut into a ray; a circle is every point at one distance from a centre; and where a ray meets a circle is a quadratic, the same one a ray tracer solves for every ray and every sphere. Each lesson has an exercise to practise on, and links to read or watch more (3Blue1Brown's *Essence of linear algebra*, *Immersive Linear Algebra*, Scratchapixel, *Ray Tracing in One Weekend*).

Space and transforms goes on from there to what puts a scene together: a third axis, and a point's distance by Pythagoras twice; the cross product, at right angles to two vectors and as long as the parallelogram they span, which is how a surface faces; a matrix as where the axes land, every point following them; turning and stretching, and why their order matters; translation, which needs one more coordinate, and why points move while directions don't; an object's own axes, a child on its parent's, and the way back, which is how the path tracer meets a shape (in its own space, every sphere is the same); and a camera's view, perspective as a division by depth, and the ray for each pixel that the next part starts from. Its figures turn in 3D, and its exercises are the same kind of practice: place a point in space, make an area, make a matrix, fit an F onto its ghost, land a point, hit a pixel.

Ray tracing builds a ray tracer up in the order of *Ray Tracing in One Weekend*, each lesson in its own words and figures, with a link to the book's chapter, and with what Raytrail's path tracer does at each point, which is mostly what the book does:
- **One ray per pixel:** a ray from the camera through each pixel, and the sky's colour for one that meets nothing.
- **Surface normals:** which way a surface faces where the ray lands, shown as a colour, and turned round to face a ray from inside.
- **Many objects:** many objects, and the nearest hit, kept as t_max closes in.
- **Antialiasing:** many samples per pixel, and where they go in it.
- **Diffuse surfaces:** a matte surface's bounces, every way alike and then as the cosine says, the ray that meets its own surface, and gamma.
- **Metal:** a mirror's reflection, and the fuzz that blurs it.
- **Glass:** Snell's law, total internal reflection, and Schlick's share of reflected light.
- **Placing the camera:** a camera placed by where it looks from, where it looks at and which way is up, its axes made by two cross products.
- **Defocus blur:** a lens, the plane in focus, and how blurred each depth comes out.

Most of its lessons are in the lab, four of them on a scene of their own: a row of glass, matte and metal spheres. Its exercises:
- aim a ray where a circle faces a given way;
- make a given circle the first a ray meets;
- cover so many of a pixel's samples;
- store the value that shows a share of light;
- bank a ray off a mirror;
- bend one into glass, and find the critical angle;
- look a camera along a direction;
- focus so that a near ball and a far one blur alike.

Light asks where a surface's light comes from, and answers it in the lab with figures beside it:
- **Shadows and direct light:** a shadow ray toward each light; a shadow's edge, where the shadow ray grazes what is in the way; a lamp's soft edge, the share of it a point sees; and next event estimation, against bounces that seldom find a small light.
- **How much light:** the cosine of Lambert's law, sunlight spread over a longer stretch as the sun goes down, and the square of the distance, the same light over four squares twice as far.
- **The sky as a light:** a scene lit by an HDR sky alone; the sky as a map of directions, a direction's place on it, the sky turned; where its light is, a sun with half of it, and how much of the sky a row of the map covers; and the path tracer drawing its shadow rays toward the sky as its light comes.
- **Light that bounces:** a room lit by one panel, bounce by bounce; a surface's colour times the light it sends on; and every bounce added up, a geometric series.
- **The rendering equation:** everything before in one line; the integral as the light through a window; the light arriving as light leaving another point; and a path tracer's random directions, their average closing in on the sum.

Its exercises: put a point at a shadow's edge, or where it sees so much of a lamp; turn the sun to give the ground a share of its light; move a screen until a square's light covers so many squares; find a direction on the sky's map; colour a wall to send a light on; set the albedo for a total of bounces; open a window so that a point gathers so much light.

Less noise asks why a path-traced image starts out grainy, how it clears sooner, and what can be done with the noise that is left, with figures beside the lab in the same way:
- **Noise:** π guessed from random points, the Monte Carlo method; how far a guess typically is, σ / √N; and points spread evenly, one in each cell of a grid, as Raytrail spreads what each of a pixel's samples picks at random, with the view split to see how much it takes away.
- **Importance sampling:** a sample weighed by how likely it was, f(x) / p(x); a density shaped like what is added up; a random number turned into a direction through the cumulative distribution; and the lab's bounces by the cosine, uniform ones and a glossy lobe.
- **Multiple importance sampling:** shadow rays and bounces as two densities over the directions, and the power heuristic's shares across a light, adding up to 1.
- **Russian roulette:** the light a path still carries, the chance it is still going, the same average with far fewer bounces, and the fair bet behind it.
- **Filtering the noise:** a small picture filtered as the page goes by: every pixel averaged with all those around it, which is a blur; then only with those of its surface, with its paint aside, and with those whose light differs by no more than noise, each question bringing back what the average had lost. The four passes that make one pixel out of 3721 with 100 reads; and Raytrail's own filter on the room, with what it gets wrong.

Its exercises: set the points for a guess so many times closer; find the random number that sends a bounce off at an angle; mark a direction where the shadow rays get a given share of the light; set the weight that makes the roulette's bet fair; set the passes a filter needs for light to get to a pixel from so far away.

Speed asks how a ray finds what it hits without testing everything there is, in the same way:
- **Rays and boxes:** a box round a shape, whose one test can save all of its triangles'; the times a ray is between each pair of the box's sides, and the slab method, the last way in against the first way out.
- **The BVH:** boxes in boxes, the walk down them a ray takes, the nearer half first, in a figure and then in the scene; what each pixel's ray costs, with the BVH and without it; and how little the tests grow with the scene.
- **Building the tree:** where to cut a box's shapes in two; how likely a ray is to cross a box, its surface over that of the one it is in; and the cost of every cut, the surface area heuristic.
- **Trees in trees:** ten copies of a dragon of a hundred thousand triangles, one tree for the model and one for the scene, and the ray taken into the model's own space by the inverse of the copy's matrix; then one pixel's whole path, with every part of the course in it.

Its exercises: turn a ray until it is in a box for a given time; click the leaves a ray's walk tests; size a box so that a given share of the rays cross it; find the cheapest cut of a row of shapes; put a ray where a copy's model sees it.

Graphics programming is where the reader writes the code, a few lines at a time, and what they write in one step is there for the next to call:
- **An image is a function:** a function that's given a place and answers with a colour, asked once for each pixel. A gradient, a disc, and an edge without steps, by how far it is; then the same lines in GLSL, which a graphics card runs for all the pixels at once.
- **A ray and a sphere, in code:** the quadratic of *Where a ray meets a circle*, in two parts: its three numbers, which already give the sphere's outline, and the nearest hit in front of the camera. Then the normal as a colour, and the light by its angle, beside Raytrail's own `intersect_sphere`.
- **A small ray tracer:** the nearest of many spheres, a ground, a shadow ray, and a mirror, by a function that calls itself; and the whole program, seventy lines to change at will, with what separates it from Raytrail's path tracer.

- **From triangles to pixels:** the question the other way round, which pixels a triangle covers. The side of each edge a pixel's centre is on, by three cross products; only the pixels in the box round the triangle; and the rule for a centre right on an edge that two triangles share.
- **Inside a triangle:** a point's three weights, which mix whatever the corners bring: a colour, or a normal, so that a model of few triangles looks round. And why, in perspective, the mix has to count the distance.
- **What is in front:** painting from back to front, and three triangles that no order gets right; a distance kept in each pixel; and the steps it's kept in, fine nearby and so long far away that two surfaces flicker.
- **A vertex's journey:** from a model's axes to a pixel, by three matrices and a division; what the near plane cuts off, the triangles that face away and the objects nobody would see; and the two programs one writes for a graphics card, with the vertex shader that Raytrail draws its scene with, whole.

- **A pixel's colour:** how many times to work the light out, once for each triangle, each corner or each pixel; the highlight, by the direction halfway from the light to the eye; and the light of a whole sky in nine numbers for each colour, which is how Raytrail's real-time view takes it.
- **Shadows without rays:** the scene drawn from the sun, keeping only distances; a point's own distance against the one kept there; the margin that takes the stripes away, and lets light in at the foot of a wall when it's too big; and an edge made softer by nine readings.
- **Two ways to draw:** the same scene by rays and by triangles, on each side of a line to drag: what rays give without being asked, what each way takes and what that grows with, and how games use both. It ends with the reader's two programs in one, drawing the same three balls.

Fourteen of its steps are exercises in code, and seven are code to play with. Six more are exercises in a figure: move a triangle until it covers so many pixels; put a point where its weights are the ones asked for; move the near plane until two surfaces are told apart; click the triangles that get drawn; put the eye where a highlight is at its brightest; find a shadow map's margin.

## Where it is going

The course should start from nothing a student doesn't have, and get to a path tracer, and to graphics programming in general, through pictures that move and exercises to practise on. In the order it's meant to be built:

1. **Geometry in 2D**: done. Next for it: more exercises, angles and trigonometry (sine and cosine as the unit circle), and reflection off a line.
2. **Space and transforms**: done. Next for it: the same ideas on the scene's own objects (a lesson with a scene, where the Inspector's Transform moves a sphere and the figure shows its matrix), normals under a stretch (the inverse transpose), and quaternions.
3. **Ray tracing**: done, in the order of *[Ray Tracing in One Weekend](https://raytracing.github.io/)* by Peter Shirley, Trevor David Black and Steve Hollasch (the series is public domain, CC0). Each lesson has its own words and figures, with a link to the book's section for anyone who wants to write the code. Next for it, *The Next Week*: motion blur, textures and lights; its BVH and its instances are in *Speed*. Then *The Rest of Your Life*: Monte Carlo and importance sampling, which *Less noise* starts on.
4. **Light**: done, with figures and exercises like the parts before it. Next for it: an area light's solid angle, and *The Next Week*'s lights, quads that glow, in a Cornell box built in a lesson.
5. **Less noise**: done, with figures and exercises like Light. Next for it: mixture densities, as *The Rest of Your Life* builds them, and a filter that remembers the frames before, as games' do.
6. **Speed**: done, with figures and exercises like the parts before it. Next for it: trees over things that move (built again, or fitted to where they are now), and the wide trees graphics cards walk.
7. **Graphics programming**: done. By its end the reader has written two small programs that draw the same scene, one by sending rays and the other by painting triangles, as games do, and knows what each gains and loses. The code is in Lua, with the same lines of Raytrail's own GLSL beside it: a mistake reads the same on every computer, a loop without an end can be cut short, and the tests run every exercise without a graphics card. Next for it: textures, and what a pixel far away should read of one; and code that moves, with the time as one more number.
8. **Practice**: more exercises in every part, challenges that check a whole scene (light a room so the noise drops under a level within so many samples), and a record of what was practised.

Alongside the course, the tools that make it:

- **Annotations and animation shared with Create**: arrows, labels and values drawn over the scene, everything animatable, so that a lesson is a script of states, like a video, and the same machinery makes videos in Create.
- **Media**: links and images are in. Videos are linked, to watch in the browser: playing them inside would need a video decoder as big as the rest of the program, and the figures are animations that can be touched. Short clips, as animated GIFs (which raylib reads), could come later.
- **More figures**, and a way to write simple ones without C++.
- **Translations**: English and Spanish are in, the editor's words and the course's. Another language is a file of the editor's words in `editor/assets/lang` and a folder of the lessons' words beside them.
- **For teachers**: lessons are files, so a teacher can write their own, and a class can share them.
