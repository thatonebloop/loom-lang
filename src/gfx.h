/* Software graphics: canvas, 2D drawing, colors, windowing/input (terminal or headless). */
#ifndef GFX_H
#define GFX_H

#include "loom.h"

typedef struct { int w, h; uint32_t *px; float *depth; } Canvas;
extern Canvas G;

void gfx_configure(bool headless, long frames, const char *png_path);
void gfx_shutdown(void);
void install_gfx_builtins(void);
void install_3d_builtins(void);

void need_canvas(void);
double gfx_num(Value *a, int i, const char *fn);
uint32_t gfx_color(Value *a, int i, const char *fn);
void gfx_plot(int x, int y, uint32_t c);
void gfx_line(int x0, int y0, int x1, int y1, uint32_t c);
uint32_t gfx_shade(uint32_t c, double f);
uint32_t gfx_mix(uint32_t a, uint32_t b, double t);
void g3d_frame_reset(void);                 /* called by clear() */
void gfx_define(const char *name, Value v);

#endif
