# Loom 🧵

A small **game-creation language** implemented natively in C. One self-contained `loom` executable (libc + libm only — no SDL, no OpenGL, no Python) gives you a language with closures, maps and a garbage collector, plus a built-in **software renderer**: 24-bit colour, 2D drawing and text, a z-buffered **3D pipeline** with lighting and fog, and **shaders written in Loom itself**.

```
game(120, 64, "Hello 3D");
let ship = cone(12);
while frame() {
    clear(rgb(8, 8, 24));
    camera(0, 2, 6, 0, 0, 0, 55);
    push_matrix(); rotate_y(time()); draw_mesh(ship, CYAN); pop_matrix();
    text("it works", 4, 4, WHITE);
}
```

Games render live **in your terminal** (true-colour half-block pixels, real keyboard input) or **headlessly** to PNG files for tests and screenshots.

## Quick start

```bash
make                                   # needs only a C11 compiler + make
./loom examples/games/snake.loom       # play Snake (arrow keys / WASD, ESC quits)
./loom examples/games/cube_runner.loom # 3D dodging game
./loom examples/games/lava_planet.loom # procedural planet shader
```

Use a true-colour terminal (iTerm2, Kitty, WezTerm, Windows Terminal, GNOME Terminal, most modern ones) and make it large enough: a game of `game(w, h)` needs `w` columns and `h/2 + 1` rows. If the terminal is too small, Loom tells you exactly what size it needs.

### Headless mode and screenshots

```bash
./loom --headless --frames 120 --png shot.png examples/games/spin.loom
```

Without a terminal (pipes, CI) Loom runs headless automatically: a deterministic simulated clock, no sleeping, 120 frames by default. `--png FILE` writes the last frame. `headless()` lets a game detect this — the demos use it to switch on an autopilot.

## Demos (`examples/games/`)

| File | What it shows |
|---|---|
| `snake.loom` | A complete 2D game: maps, input, collision, score, restart |
| `cube_runner.loom` | A 3D game: camera, meshes, a scrolling **shader floor**, fog, collisions |
| `lava_planet.loom` | **Mesh shader** (fractal noise) on a sphere, orbiting moon, 3D starfield |
| `raymarch.loom` | A signed-distance-field **raymarcher** running as a fullscreen shader |
| `plasma.loom` | Classic plasma, a fullscreen shader |
| `spin.loom` | Every primitive, lit and spinning; SPACE toggles wireframe |

Plus `examples/*.loom`: a Brainfuck interpreter written in Loom, N-Queens, closures, sieve, quicksort.

## The language

```
let p = {x: 1, y: 2, "any key": 3};      # maps (insertion-ordered); p.x, p["y"]
p.x += 10;                               # += -= *= /= on variables, fields and list items
for k in keys(p) { print(k, p[k]); }     # for loops over lists, map keys and string characters
let colour = 0xFF8800;                   # hex literals
let add = fn(a) { return fn(b) { return a + b; }; };   # first-class closures
```

- **Values:** numbers (doubles), strings, `true`/`false`/`nil`, lists, maps, functions, meshes. Only `nil` and `false` are falsy.
- **Statements:** `let`, assignment, `if / else if / else`, `while`, `for x in ...`, `break`, `continue`, `return`, blocks, `fn name(...) {}`
- **Expressions:** arithmetic, comparison, `and`/`or` (short-circuit), `not`, calls, indexing (negatives allowed), `.field`, list/map literals, `fn(x) {...}`
- Each `for` iteration gets a fresh variable, so closures created in a loop capture their own value.
- Errors report the line: `error: [line 3] undefined variable 'nope'`.

## Game API

### Window and loop
| | |
|---|---|
| `game(w, h, title?)` | create the canvas (also opens the terminal display) |
| `frame()` | present the frame, read input, wait for the next tick; returns `false` when the game should end (ESC, Ctrl-C, `quit()`, frame limit) |
| `fps(n)`, `delta()`, `time()` | target rate (default 30), seconds since last frame, seconds since start |
| `quit()`, `headless()`, `width()`, `height()`, `sleep(ms)` | |
| `key("left")` | true if the key was pressed (or auto-repeated) this frame. Names: `left right up down space enter esc` or any single character |
| `key_held("a")` | true if the key arrived within the last 0.15 s (terminals have no key-up events, so "held" is approximate) |

### Colour
Colours are plain numbers `0xRRGGBB`. Helpers: `rgb(r,g,b)` (0–255), `rgbf(r,g,b)` (0–1), `hsv(h,s,v)` (all 0–1), `red() green() blue()`, `mix(a,b,t)`, `shade(c,factor)`. Constants: `BLACK WHITE RED GREEN BLUE YELLOW ORANGE PINK PURPLE CYAN GRAY DARK SKY BROWN LIME`.

### 2D
`clear(c?)`, `pixel`, `get_pixel`, `line`, `rect`, `fill_rect`, `circle`, `fill_circle`, `fill_triangle`, `text(s, x, y, c?, scale?)`, `text_width(s, scale?)`, `save_png(path)`, `frame_hash()`.
Prelude helpers (written in Loom, see `src/prelude.c`): `center_text`, `draw_sprite(rows, palette, x, y, scale)`, `rects_overlap`, `dist`, `wrap`, `ease_out`, `radians`, `degrees`, `rand_range`, `fbm`.

### 3D
| | |
|---|---|
| `camera(ex,ey,ez, tx,ty,tz, fov?)` | eye, target, field of view (degrees) |
| `light(x,y,z)`, `ambient(a)`, `lighting(bool)` | directional light (towards the light), ambient amount |
| `fog(colour, near, far)` / `fog(nil)` | distance fog |
| `cull(bool)`, `wireframe(bool)` | back-face culling, wireframe rendering |
| `translate`, `rotate_x/y/z(radians)`, `scale(s)` / `scale(x,y,z)`, `identity()`, `push_matrix()`, `pop_matrix()` | model transform stack (reset by `clear()`) |
| `cube() sphere(n) plane(n) cone(n) cylinder(n) torus(n,m,r)` | primitive meshes, unit sized |
| `mesh(vertices, triangles)` | your own mesh: `[[x,y,z],...]` and counter-clockwise `[[a,b,c],...]` |
| `draw_mesh(mesh, colour?)` | draw with the current transform |
| `point3(x,y,z,c,size?)`, `line3(...)`, `project(x,y,z)` | particles, lines, world → screen `[x, y, depth]` |

### Shaders
A shader is just a Loom function. It is called **per pixel** and returns a colour number (or `nil` to skip/discard the pixel).

```
shader_fill(fn(x, y, u, v, t) {                 # fullscreen: pixel coords, 0..1 coords, time
    return hsv(sin(u * 8 + t) * 0.5 + 0.5, 1, 1);
});

mesh_shader(fn(u, v, nx, ny, nz, wx, wy, wz) {  # on meshes: uv, surface normal, world position
    if fbm(wx * 3, wy * 3, wz * 3) > 0.55 { return ORANGE; }
    return 0x401008;
});
draw_mesh(sphere(24));
mesh_shader(nil);
```

### Maths and randomness
`sin cos tan asin acos atan atan2 exp log sqrt pow abs floor ceil round fract sign min max clamp lerp smoothstep`, constants `PI TAU`, `noise(x,y,z)` (smooth value noise in 0..1), `rand()`, `rand_int(n)`, `seed(n)` (terminal games are seeded from the clock; headless runs are deterministic).

## How it works

| File | Role |
|---|---|
| `src/lexer.c`, `src/compiler.c` | Tokenizer; single-pass compiler that emits bytecode directly (no AST); `--dis` disassembler |
| `src/vm.c` | Stack VM, closures, call frames; re-entrant so native code (shaders, `map`, `sort`) can call back into Loom |
| `src/object.c` | Heap objects, string interning, insertion-ordered hash maps, **mark-and-sweep GC** |
| `src/builtins.c` | Standard library: lists, strings, maps, maths, noise, RNG |
| `src/gfx.c` | Canvas, colours, 2D primitives, 5×7 font, **PNG encoder**, terminal backend (alt screen, truecolor, raw input), frame loop |
| `src/g3d.c` | Matrices, procedural meshes, near-plane clipping, **perspective-correct z-buffered rasterizer**, lighting, fog, shader hooks |
| `src/prelude.c` | Helper functions written in Loom, compiled in at startup |

The renderer uses barycentric rasterization with `1/w` perspective-correct interpolation of normals, UVs and world position; triangles are clipped against the near plane; normals are transformed by the cofactor matrix so non-uniform scaling lights correctly. Terminal output packs two vertical pixels per character cell (`▀` with separate foreground/background colours) and only redraws rows that changed.

**GC safety:** collections run only at safe points (function calls, backward jumps). Natives that call back into Loom keep temporaries rooted on the VM stack. `LOOM_GC_STRESS=1` forces a collection at every safe point.

## Tests

```bash
make test        # 31 tests, run normally and again under GC stress
```

`tests/cases/*.loom` must print exactly the matching `.out` (this includes pixel-exact 2D checks, z-buffer / clipping / culling / wireframe / shader checks for 3D); `tests/errors/*.loom` must fail with the message on their first line. CI also runs everything under AddressSanitizer + UBSan with GC stress and runs every demo headless. The terminal backend was exercised through a pseudo-terminal with real escape sequences and keypresses.

## Limitations and ideas

- Software rendering: great for retro-style 3D at terminal resolutions, not for high-res scenes. No textures yet (shaders cover most uses), no sound.
- Terminals don't report key-up or mouse buttons here; `key_held` is time-based.
- `print` inside a live terminal game scribbles over the screen — debug with `--headless`.
- Ideas: texture images, sprite sheets, audio, mouse support, an SDL/WebAssembly backend for a real window, imports, slot-resolved variables for speed.
