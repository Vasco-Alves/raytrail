# Learning with Raytrail

Raytrail is a lab for learning how a path tracer makes an image. It has two ways in, on the same project and the same scene:

- **Learn**, a course: lessons that walk through the ideas a step at a time, each step's page beside the scene it talks about.
- **Create**, the editor: scenes of your own, to build, light, render and animate, for experiments, pictures and videos.

The two are one program on purpose. A lesson's scene can be taken over to Create to change and keep (*Open in Create*), and Create's tools (the Path Inspector, the Trail View, the debug views, the timeline) are the ones the lessons point at. This document is about Learn: what a lesson is made of, and where the course is going.

## What a lesson is made of

The course is `editor/assets/lessons/course.json`: parts, each a few lessons in order. A lesson is a JSON file beside it, written by hand, with its scene in `scenes/`. Its steps each have:

- **words**: paragraphs of rich text, with **bold**, *italic*, `code` and formulas in a small part of LaTeX, inline or on a line of their own;
- **a figure** (optional): a drawing above the words that moves by itself and can be dragged, its parts coming and going as the steps go by;
- **a setup**: what the lab looks like as the step begins (Render or Edit mode, the camera, the view, the techniques, a split screen, the pixel or the point the Path Inspector shows, how much of its path plays, the Trail View);
- **things to try**.

A step looks the same however it is reached, by Next, by Back or by its dot: its setup is the lesson's defaults with every step's setup up to it laid on top. The full format, every key and its range, is in `editor/include/editor/learn/lessons.hpp`. The parser names any mistake and where it is, and the `lessons` test checks every lesson shipped: it reads, its scene opens, and every pixel it inspects is on the image and sees a surface.

Figures are C++ (`editor/src/learn/figures.cpp`), one per kind, each with the parts a step can show. So far there is one: `ray_sphere`, a ray, a sphere and where they meet.

## The course, as it is

| Part | Lessons |
| --- | --- |
| Rays | One ray per pixel · Where a ray meets a sphere |
| Light | Shadows and direct light · Light that bounces |
| Less noise | Noise · Importance sampling · Multiple importance sampling · Russian roulette |
| Speed | The BVH |

## Where it is going

The course should start from nothing a student doesn't have, and get to a path tracer through pictures that move. In the order it's meant to be built:

1. **Geometry in 2D.** Points and vectors, adding and scaling them, length, the dot product and what it says about angles, lines and rays, circles, and where a ray meets a circle. All of it fits in figures like `ray_sphere`, and the step from a circle to a sphere is a small one.
2. **3D.** Coordinates in three dimensions, the cross product, and matrices: what a matrix does to space, translation, rotation and scale, local and world coordinates, a hierarchy of objects, and the camera as one more transform. Figures in 2D first, then the same ideas on the scene's own objects.
3. **Ray tracing**, in the order of *[Ray Tracing in One Weekend](https://raytracing.github.io/)* by Peter Shirley, Trevor David Black and Steve Hollasch (the series is public domain, CC0): rays and the camera, a sphere, normals, many objects, antialiasing, diffuse surfaces, metal, glass, a camera that can be placed, defocus blur. Then *The Next Week*'s BVH, lights and instances (the 3D part's matrices again), and *The Rest of Your Life*'s Monte Carlo and importance sampling. Each lesson's own words and figures, with a link to the book's section for anyone who wants to write the code.
4. **Path tracing**: the lessons there are now, light, bounces, noise and the techniques that clear it, the BVH.
5. **Challenges**: tasks with a check at the end, in the figures (aim the ray so it only grazes the sphere) and in the scene (light a room so the noise drops under a level within so many samples).

Alongside the course, the tools that make it:

- **Annotations and animation shared with Create**: arrows, labels and values drawn over the scene, everything animatable, so that a lesson is a script of states, like a video, and the same machinery makes videos in Create.
- **More figures**, and a way to write simple ones without C++.
- **Translations**: Spanish and English to begin with.
- **For teachers**: lessons are files, so a teacher can write their own, and a class can share them.
