/* Helper functions written in Loom itself, compiled into every program at startup. */
#include <stdio.h>
#include <stdlib.h>

#include "loom.h"

#define LOOM_SRC(...) #__VA_ARGS__

static const char *PRELUDE = LOOM_SRC(
    fn radians(d) { return d * PI / 180; }
    fn degrees(r) { return r * 180 / PI; }
    fn dist(x0, y0, x1, y1) { let dx = x1 - x0; let dy = y1 - y0; return sqrt(dx * dx + dy * dy); }
    fn rand_range(a, b) { return a + rand() * (b - a); }
    fn ease_out(t) { return 1 - pow(1 - t, 3); }
    fn wrap(v, lo, hi) { let n = hi - lo; return lo + (((v - lo) % n) + n) % n; }
    fn rects_overlap(ax, ay, aw, ah, bx, by, bw, bh) {
        return ax < bx + bw and bx < ax + aw and ay < by + bh and by < ay + ah;
    }
    fn center_text(s, y, c, scale) {
        text(s, floor((width() - text_width(s, scale)) / 2), y, c, scale);
    }
    fn draw_sprite(rows, palette, x, y, scale) {
        let r = 0;
        for row in rows {
            let c = 0;
            while c < len(row) {
                let col = palette[row[c]];
                if col != nil { fill_rect(x + c * scale, y + r * scale, scale, scale, col); }
                c += 1;
            }
            r += 1;
        }
    }
    fn fbm(x, y, z) {
        let total = 0; let amp = 0.5; let f = 1; let i = 0;
        while i < 4 { total += amp * noise(x * f, y * f, z * f); f *= 2; amp *= 0.5; i += 1; }
        return total;
    }
);

void load_prelude(void) {
    if (!vm_run(PRELUDE, false)) {
        fprintf(stderr, "internal error in prelude: %s\n", vm.err);
        exit(1);
    }
}
