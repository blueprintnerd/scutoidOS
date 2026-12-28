#pragma once
#include "scone.h"

// What gfx_image, ui_image and Python have in common. Programs use the functions in scone.h.

// A picture by name, loaded the first time and then remembered. If one on the disk changes, it's
// loaded again. Only use the result right away: the next call may free it to make room.
// `folder` goes before the names of app files, such as "paint/".
Image *known_image(const char *name, const char **problem, const char *folder = "");
void forget_images();       // all of those
// The picture's colours at another size, or null if that's best done while drawing.
const uint32_t *image_at_size(Image *image, int w, int h);
