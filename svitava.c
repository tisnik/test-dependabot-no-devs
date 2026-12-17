/*

   Svitava: fractal renderer

   (C) Copyright 2024, 2025, 2026  Pavel Tisnovsky

   All rights reserved. This program and the accompanying materials
   are made available under the terms of the Eclipse Public License v1.0
   which accompanies this distribution, and is available at
   http://www.eclipse.org/legal/epl-v10.html

   Contributors:
       Pavel Tisnovsky

*/

/*
build as shared library:
    gcc -shared -Wl,-soname,svitava -o svitava.so -fPIC svitava.c -lm

build as executable:
    gcc -o svitava svitava.c -lm
*/

/*
Overall structure:
------------------

Raster image filters implemented:
---------------------------------
filter_smooth_3x3_block
filter_smooth_3x3_gauss
filter_sharpen_3x3
filter_edge_detection_3x3_1
filter_edge_detection_3x3_2
filter_edge_detection_3x3_3
filter_horizontal_edge_detection_3x3
filter_vertical_edge_detection_3x3
filter_horizontal_sobel_operator_3x3
filter_vertical_sobel_operator_3x3

Image compositors:
--------------------
composite_checkberboard_interlace
composite_horizontal_interlace
composite_vertical_interlace
composite_blend

Image export operations:
------------------------
image_export_ppm_ascii
image_export_ppm_binary
image_export_bmp
image_export_tga
image_export_png

Image import operations:
------------------------
image_import_bmp

Drawing into image:
-------------------
image_putpixel
image_putpixel_max
image_hline
image_vline
image_line
image_line_aa

Reading from image:
-------------------
image_getpixel

Renderers implemented:
----------------------

render_test_rgb_image
render_test_palette_image
render_mandelbrot
render_julia
render_mandelbrot_3
render_julia_3
render_mandelbrot_4
render_julia_4
render_barnsley_m1
render_barnsley_j1
render_barnsley_m2
render_barnsley_j2
render_barnsley_m3
render_barnsley_j3
render_magnet_m1
render_magnet_j1
render_magnet_m2
render_magnet_j2
render_phoenix_m
render_phoenix_j
render_mandelbrot_lambda
render_lambda
render_manowar_m
render_manowar_j
render_newton_m
render_newton_j

Pattern generators implemented:
-------------------------------
render_circle_pattern_m
render_circle_pattern_j
render_fm_synth_m
render_fm_synth_j

Color palettes available:
-------------------------
palette_greens


*/

#include <math.h>
#include <pthread.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <getopt.h>
#include <limits.h>

#ifdef SUPPORT_PNG
#include <png.h>
#endif

#define PI 3.1415927
#define EPSILON 0.01
#define DIST2(x1, y1, x2, y2) \
    (((x1) - (x2)) * ((x1) - (x2)) + ((y1) - (y2)) * ((y1) - (y2)))

/* Image types */
#define GRAYSCALE 1
#define RGB 3
#define RGBA 4

/* Maximum image resolution */
#define MAX_WIDTH 8192
#define MAX_HEIGHT 8192

#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define MIN(a, b) ((a) < (b) ? (a) : (b))

#define MIN_FP_VALUE 1.0e-100

#define UNUSED(x) (void)(x)



/* ABI type definitions */

/**
 * Structure that represents raster image of configurable resolution and bits
 * per pixel format.
 */
typedef struct {
    unsigned int   width;
    unsigned int   height;
    unsigned int   bpp;
    unsigned char *pixels;
} image_t;

enum error {
    OK,
    NULL_POINTER,
    NULL_IMAGE_POINTER,
    NULL_PIXELS_POINTER,
    NULL_COLOR_COMPONENT_POINTER,
    NULL_PALETTE_POINTER,
    INVALID_IMAGE_DIMENSION,
    INVALID_IMAGE_TYPE,
    INVALID_COORDINATES
};

/* All functions that implement fractal renderer must be of this type. */
typedef int (*t_renderer)(const image_t       *image,
                          const unsigned char *palette,
                          double               px,
                          double               py,
                          unsigned int         maxiter);

/* All parameters passed to renderer as one structure. It allow us to simply run
 * the renderer in a separate thread. */
typedef struct {
    const char    *name;
    const char    *filename;
    t_renderer     renderer;
    unsigned char *palette;
    unsigned int   width;
    unsigned int   height;
    double         px;
    double         py;
    unsigned int   maxiter;
} renderer_parameters_t;

/* Helper macros */
#define ENSURE_PROPER_IMAGE_STRUCTURE   \
    do {                                \
        if (image == NULL) {            \
            return NULL_IMAGE_POINTER;  \
        }                               \
        if (image->pixels == NULL) {    \
            return NULL_PIXELS_POINTER; \
        }                               \
    } while (0);

#define ENSURE_PROPER_PALETTE            \
    do {                                 \
        if (palette == NULL) {           \
            return NULL_PALETTE_POINTER; \
        }                                \
    } while (0);

/* Avoid division by zero */
#define ENSURE_NON_EMPTY_IMAGE                         \
    do {                                               \
        if (image->width == 0 || image->height == 0) { \
            return INVALID_IMAGE_DIMENSION;            \
        }                                              \
    } while (0);

/**
 * Compute the total size in bytes of an image's pixel buffer.
 *
 * @param image Pointer to the image whose buffer size will be computed.
 *
 * @returns Total number of bytes required for the image's pixel buffer
 *          (width * height * bpp).
 */
size_t image_size(const image_t *image) {
    if (image == NULL) {
        return 0;
    }
    /* cast to size_t before multiplication to prevent overflow */
    return (size_t)image->width * (size_t)image->height * (size_t)image->bpp;
}

/**
 * Create an image_t with the given width, height, and bytes-per-pixel,
 * allocating a pixel buffer.
 *
 * The returned image_t fields width, height, and bpp are initialized and
 * pixels points to a newly allocated buffer of size width * height * bpp. If
 * allocation fails, pixels will be NULL.
 *
 * @param width  Image width specified in pixels.
 * @param height Image height specified in pixels.
 * @param bpp    Bytes per pixel (bytes used to store a single pixel).
 *
 * @returns The initialized image_t; its `pixels` member points to the
 *          allocated buffer or NULL on allocation failure.
 */
image_t image_create(const unsigned int width, const unsigned int height, const unsigned int bpp) {
    image_t image;

    /* validate image size */
    if (width == 0 || height == 0 || width > MAX_WIDTH || height > MAX_HEIGHT) {
        image.width = 0;
        image.height = 0;
        image.bpp = 0;
        image.pixels = NULL;
        return image;
    }

    /* validate image type */
    if (bpp != GRAYSCALE && bpp != RGB && bpp != RGBA) {
        image.width = 0;
        image.height = 0;
        image.bpp = 0;
        image.pixels = NULL;
        return image;
    }

    /* initialize image */
    image.width = width;
    image.height = height;
    image.bpp = bpp;

    /* callers must check that image.pixels != NULL */
    image.pixels = (unsigned char *)malloc(image_size(&image));

    /* make sure the image will be 'zero value' when pixels are not allocated */
    if (image.pixels == NULL) {
        image.width = 0;
        image.height = 0;
        image.bpp = 0;
    }
    return image;
}

/**
 * Create a new image with the same dimensions and bytes-per-pixel as the given
 * image.
 *
 * If `image` is NULL or its pixel buffer is NULL, returns an image with
 * width=0, height=0, bpp=0 and pixels=NULL.
 *
 * @param image Source image to clone.
 *
 * @returns A newly created image_t with the same width, height, and bpp as
 * `image`; the pixel buffer is separately allocated and may be NULL if
 * allocation fails.
 */
image_t image_clone(const image_t *image) {
    image_t clone;
    if (image == NULL || image->pixels == NULL) {
        clone.width = 0;
        clone.height = 0;
        clone.bpp = 0;
        clone.pixels = NULL;
        return clone;
    }
    clone = image_create(image->width, image->height, image->bpp);
    if (clone.pixels != NULL) {
        memcpy(clone.pixels, image->pixels, image_size(image));
    }
    return clone;
}

/**
 * Clear all pixel data in an image by setting every byte in the pixel buffer
 * to zero (regardless of image type).
 *
 * @param image Image whose pixel buffer will be cleared; must have a valid
 *              pixel buffer.
 *
 * @returns NULL_IMAGE_POINTER when the input image is NULL
 *          NULL_PIXELS_POINTER when pixels are not allocated,
 *          OK otherwise
 */
int image_clear(image_t *image) {

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE

    memset(image->pixels, 0x00, image_size(image));
    return OK;
}

/**
 * Set the RGBA color of the pixel at the specified (x, y) coordinates in the image.
 *
 * If (x, y) lies outside the image bounds the function has no effect.
 *
 * @param image Pointer to the image whose pixel will be updated.
 * @param x Horizontal pixel coordinate (0 is left).
 * @param y Vertical pixel coordinate (0 is top).
 * @param r Red component (0–255).
 * @param g Green component (0–255).
 * @param b Blue component (0–255).
 * @param a Alpha component (0–255).
 *
 * @returns NULL_IMAGE_POINTER when the input image is NULL
 *          NULL_PIXELS_POINTER when pixels are not allocated,
 *          INVALID_COORDINATES when pixel coordinate(s) are out of range
 *          OK otherwise
 */
int image_putpixel(image_t *image, int x, int y, unsigned char r,
                   unsigned char g, unsigned char b, unsigned char a) {
    unsigned char *p;

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE

    if (x < 0 || y < 0 || x >= (int)image->width || y >= (int)image->height) {
        return INVALID_COORDINATES;
    }
    p = image->pixels + (x + y * image->width) * image->bpp;
    if (image->bpp == GRAYSCALE) {
        /* convert to grayscale using integer approximation of standard weights */
        /* uses integer arithmetic with coefficients scaled by 256 (77≈0.299×256, 150≈0.587×256, 29≈0.114×256) */
        *p = (unsigned char)((77 * r + 150 * g + 29 * b) >> 8);
    } else {
        *p++ = r;
        *p++ = g;
        *p++ = b;
        if (image->bpp == RGBA) {
            *p = a;
        }
    }
    return OK;
}

/**
 * Set the RGBA color of the pixel at the specified (x, y) coordinates in the image.
 *
 * Not checks are performed! This function can crash the application for
 * certain parameters.
 *
 * @param image Pointer to the image whose pixel will be updated.
 * @param x Horizontal pixel coordinate (0 is left).
 * @param y Vertical pixel coordinate (0 is top).
 * @param r Red component (0–255).
 * @param g Green component (0–255).
 * @param b Blue component (0–255).
 * @param a Alpha component (0–255).
 */
void image_putpixel_fast(image_t *image, int x, int y, unsigned char r,
                         unsigned char g, unsigned char b, unsigned char a) {
    unsigned char *p;

    p = image->pixels + (x + y * image->width) * image->bpp;
    if (image->bpp == GRAYSCALE) {
        /* convert to grayscale using integer approximation of standard weights */
        /* uses integer arithmetic with coefficients scaled by 256 (77≈0.299×256, 150≈0.587×256, 29≈0.114×256) */
        *p = (unsigned char)((77 * r + 150 * g + 29 * b) >> 8);
    } else {
        *p++ = r;
        *p++ = g;
        *p++ = b;
        if (image->bpp == RGBA) {
            *p = a;
        }
    }
}

/**
 * Update the pixel at (x, y) by replacing each color channel with the greater of
 * the existing channel and the provided value; the alpha channel is written
 * unconditionally.
 *
 * If (x, y) is outside the image bounds, the function does nothing.
 *
 * @param image Target image.
 * @param x X coordinate of the pixel.
 * @param y Y coordinate of the pixel.
 * @param r Red component candidate; pixel's red becomes `max(current, r)`.
 * @param g Green component candidate; pixel's green becomes `max(current, g)`.
 * @param b Blue component candidate; pixel's blue becomes `max(current, b)`.
 * @param a Alpha component to write (overwrites existing alpha).
 *
 * @returns NULL_IMAGE_POINTER when the input image is NULL
 *          NULL_PIXELS_POINTER when pixels are not allocated,
 *          INVALID_COORDINATES when pixel coordinate(s) are out of range
 *          OK otherwise
 */
int image_putpixel_max(image_t *image, int x, int y, unsigned char r, unsigned char g, unsigned char b, unsigned char a) {
    unsigned char *p;

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE

    if (x < 0 || y < 0 || x >= (int)image->width || y >= (int)image->height) {
        return INVALID_COORDINATES;
    }
    p = image->pixels + (x + y * image->width) * image->bpp;
    if (image->bpp == GRAYSCALE) {
        /* convert to grayscale using integer approximation of standard weights */
        /* uses integer arithmetic with coefficients scaled by 256 (77≈0.299×256, 150≈0.587×256, 29≈0.114×256) */
        unsigned char gray = (unsigned char)((77 * r + 150 * g + 29 * b) >> 8);
        if (*p < gray) {
            *p = gray;
        }
        return OK;
    }
    /* image type is RGB or RGBA */
    if (*p < r) {
        *p = r;
    }
    p++;
    if (*p < g) {
        *p = g;
    }
    p++;
    if (*p < b) {
        *p = b;
    }
    if (image->bpp == RGBA) {
        p++;
        *p = a;
    }
    return OK;
}

static void image_putpixel_max_wide(image_t *image, long long x, long long y,
                                    unsigned char r, unsigned char g,
                                    unsigned char b, unsigned char a) {
    if (x < INT_MIN || x > INT_MAX || y < INT_MIN || y > INT_MAX) {
        return;
    }
    image_putpixel_max(image, (int)x, (int)y, r, g, b, a);
}

/**
 * Retrieve the RGBA components of the pixel at (x, y).
 *
 * If (x, y) is outside the image bounds the function returns without modifying
 * the output pointers. The output pointers must be non-NULL when (x, y) is
 * inside bounds.
 *
 * @param image Pointer to the source image.
 * @param x X coordinate of the pixel.
 * @param y Y coordinate of the pixel.
 * @param r Pointer to receive the red component (0–255).
 * @param g Pointer to receive the green component (0–255).
 * @param b Pointer to receive the blue component (0–255).
 * @param a Pointer to receive the alpha component (0–255).
 *
 * @returns NULL_IMAGE_POINTER when the input image is NULL
 *          NULL_PIXELS_POINTER when pixels are not allocated,
 *          NULL_COLOR_COMPONENT_POINTER when pointer to color component is NULL,
 *          INVALID_COORDINATES when pixel coordinate(s) are out of range
 *          OK otherwise
 */
int image_getpixel(const image_t *image, int x, int y, unsigned char *r, unsigned char *g, unsigned char *b, unsigned char *a) {
    const unsigned char *p;

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE

    if (x < 0 || y < 0 || x >= (int)image->width || y >= (int)image->height) {
        return INVALID_COORDINATES;
    }
    if (r == NULL || g == NULL || b == NULL || a == NULL) {
        return NULL_COLOR_COMPONENT_POINTER;
    }
    p = image->pixels + (x + y * image->width) * image->bpp;

    if (image->bpp == GRAYSCALE) {
        /* for grayscale, replicate the single value to all RGB channels */
        *r = *g = *b = *p;
        *a = 255; /* grayscale images are always opaque */
        return OK;
    }

    *r = *p++;
    *g = *p++;
    *b = *p++;
    if (image->bpp == RGBA) {
        *a = *p;
    } else {
        *a = 255; /* default opaque for non-RGBA images */
    }
    return OK;
}

/**
 * Draws a horizontal line between two x coordinates at a given y using the specified RGBA color.
 *
 * The line includes both endpoints; the order of `x1` and `x2` does not matter. Pixels that lie
 * outside the image bounds are ignored.
 *
 * @param image Target image to draw into.
 * @param x1 One end x coordinate of the line.
 * @param x2 Other end x coordinate of the line.
 * @param y Y coordinate of the line.
 * @param r Red component (0–255).
 * @param g Green component (0–255).
 * @param b Blue component (0–255).
 * @param a Alpha component (0–255).
 *
 * @returns NULL_IMAGE_POINTER when the input image is NULL
 *          NULL_PIXELS_POINTER when pixels are not allocated,
 *          INVALID_COORDINATES when pixel coordinate(s) are out of range
 *          OK otherwise
 */
int image_hline(image_t *image, int x1, int x2, int y, unsigned char r, unsigned char g, unsigned char b, unsigned char a) {
    int x, fromX = MIN(x1, x2), toX = MAX(x1, x2);

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE

    if (fromX < 0 || y < 0 || toX >= (int)image->width || y >= (int)image->height) {
        return INVALID_COORDINATES;
    }
    for (x = fromX; x <= toX; x++) {
        /* all checks were performed previously */
        image_putpixel_fast(image, x, y, r, g, b, a);
    }
    return OK;
}

/**
 * Draws a vertical line at column x between y1 and y2 inclusive using the specified RGBA color.
 *
 * The line includes both endpoints; the order of `y1` and `y2` does not matter. Pixels that lie
 * outside the image bounds are ignored.
 *
 * @param image Target image.
 * @param x X coordinate (column) where the line is drawn.
 * @param y1 One end Y coordinate of the line.
 * @param y2 Other end Y coordinate of the line.
 * @param r Red component (0-255).
 * @param g Green component (0-255).
 * @param b Blue component (0-255).
 * @param a Alpha component (0-255).
 *
 * @returns NULL_IMAGE_POINTER when the input image is NULL
 *          NULL_PIXELS_POINTER when pixels are not allocated,
 *          INVALID_COORDINATES when pixel coordinate(s) are out of range
 *          OK otherwise
 */
int image_vline(image_t *image, int x, int y1, int y2, unsigned char r, unsigned char g, unsigned char b, unsigned char a) {
    int y, fromY = MIN(y1, y2), toY = MAX(y1, y2);

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE

    if (fromY < 0 || x < 0 || toY >= (int)image->height || x >= (int)image->width) {
        return INVALID_COORDINATES;
    }
    for (y = fromY; y <= toY; y++) {
        /* all checks were performed previously */
        image_putpixel_fast(image, x, y, r, g, b, a);
    }
    return OK;
}

/**
 * Checks whether a line segment is completely outside an image's bounding rectangle.
 *
 * @param image Pointer to the image whose bounds are tested.
 * @param x1 X coordinate of the first endpoint.
 * @param y1 Y coordinate of the first endpoint.
 * @param x2 X coordinate of the second endpoint.
 * @param y2 Y coordinate of the second endpoint.
 * @returns Non-zero if both endpoints lie strictly to the left, above, right, or below the image (i.e., the segment is entirely outside); 0 otherwise.
 */
static int line_outside_image_area(const image_t *image, int x1, int y1, int x2, int y2) {
    return (x1 < 0 && x2 < 0)                                         /* line on left side of image */
           || (y1 < 0 && y2 < 0)                                      /* line above the image */
           || (x1 >= (int)image->width && x2 >= (int)image->width)    /* line on right side of image */
           || (y1 >= (int)image->height && y2 >= (int)image->height); /* line below the image */
}

/**
 * Draws a straight line between two pixel coordinates using an integer rasterization algorithm.
 *
 * The line includes both endpoint pixels and writes the specified RGBA color to each covered pixel.
 * Pixels that lie outside the image bounds are ignored.
 *
 * @param image Target image to draw into.
 * @param x1 X coordinate of the start point (in pixels).
 * @param y1 Y coordinate of the start point (in pixels).
 * @param x2 X coordinate of the end point (in pixels).
 * @param y2 Y coordinate of the end point (in pixels).
 * @param r Red component of the color (0-255).
 * @param g Green component of the color (0-255).
 * @param b Blue component of the color (0-255).
 * @param a Alpha component of the color (0-255).
 *
 * @returns NULL_IMAGE_POINTER when the input image is NULL
 *          NULL_PIXELS_POINTER when pixels are not allocated,
 *          INVALID_COORDINATES when pixel coordinate(s) are out of range
 *          OK otherwise
 */
int image_line(image_t *image, int x1, int y1, int x2, int y2, unsigned char r, unsigned char g, unsigned char b, unsigned char a) {
    long long dx = llabs((long long)x2 - x1);
    long long dy = llabs((long long)y2 - y1);
    long long err = (dx > dy ? dx : -dy) / 2, e2;
    int sx = x1 < x2 ? 1 : -1;
    int sy = y1 < y2 ? 1 : -1;

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE

    /* Check if line is totally outside of the image */
    if (line_outside_image_area(image, x1, y1, x2, y2)) {
        return INVALID_COORDINATES;
    }

    while (1) {
        /* draw pixel only if it is within the image */
        if (x1 >= 0 && x1 < (int)image->width && y1 >= 0 && y1 < (int)image->height) {
            image_putpixel_fast(image, x1, y1, r, g, b, a);
        }
        /* we reached endpoint */
        if (x1 == x2 && y1 == y2) {
            return OK;
        }
        e2 = err;
        if (e2 > -dx) {
            err -= dy;
            x1 += sx;
        }
        if (e2 < dy) {
            err += dx;
            y1 += sy;
        }
    }
}

/**
 * Draws an anti-aliased straight line between two points into an RGBA image.
 *
 * The line is rasterized with sub-pixel intensity distribution so adjacent pixels
 * receive proportionally scaled color components for smoothing. Color components
 * are applied using the image's per-pixel maximum blending semantics (brightest
 * component wins); alpha is written as provided.
 *
 * @param image Target image buffer (RGBA) to draw into.
 * @param x1 X coordinate of the line start.
 * @param y1 Y coordinate of the line start.
 * @param x2 X coordinate of the line end.
 * @param y2 Y coordinate of the line end.
 * @param r Red component (0–255) of the line color.
 * @param g Green component (0–255) of the line color.
 * @param b Blue component (0–255) of the line color.
 * @param a Alpha component (0–255) of the line color.
 *
 * @returns NULL_IMAGE_POINTER when the input image is NULL
 *          NULL_PIXELS_POINTER when pixels are not allocated,
 *          INVALID_COORDINATES when pixel coordinate(s) are out of range
 *          INVALID_IMAGE_TYPE for images that are not of type RGBA
 *          OK otherwise
 */
int image_line_aa(image_t *image, int x1, int y1, int x2, int y2, unsigned char r, unsigned char g, unsigned char b, unsigned char a) {
    long long dx = (long long)x2 - x1;
    long long dy = (long long)y2 - y1;
    double s, p, e = 0.0;
    long long x, y, i, imin, imax;
    int xdelta, ydelta, xpdelta, ypdelta, xp, yp;

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE

    /* anti-aliasing requires RGBA for proper blending */
    if (image->bpp != RGBA) {
        return INVALID_IMAGE_TYPE;
    }

    /* strict vertical line does not have to be anti-aliased */
    if (x1 == x2) {
        return image_vline(image, x1, y1, y2, r, g, b, a);
    }

    /* strict horizontal line does not have to be anti-aliased */
    if (y1 == y2) {
        return image_hline(image, x1, x2, y1, r, g, b, a);
    }

    /* Check if line is totally outside of the image */
    if (line_outside_image_area(image, x1, y1, x2, y2)) {
        return INVALID_COORDINATES;
    }

    if (x1 > x2) {
        x1 = x1 ^ x2;
        x2 = x1 ^ x2;
        x1 = x1 ^ x2;
        y1 = y1 ^ y2;
        y2 = y1 ^ y2;
        y1 = y1 ^ y2;
    }

    /* iterate along the dominant (longer) axis */
    if (llabs(dx) > llabs(dy)) {
        s = (double)dy / (double)dx; /* slope: rise over run */
        imin = x1;
        imax = x2;
        x = x1;
        y = y1;
        xdelta = 1;
        ydelta = 0;
        xpdelta = 0;
        xp = 0;
        if (y2 > y1) {
            ypdelta = 1;
            yp = 1;
        } else {
            s = -s;
            ypdelta = -1;
            yp = -1;
        }
    } else {
        s = (double)dx / (double)dy; /* slope: run over rise */
        xdelta = 0;
        ydelta = 1;
        ypdelta = 0;
        yp = 0;
        if (y2 > y1) {
            imin = y1;
            imax = y2;
            x = x1;
            y = y1;
            xpdelta = 1;
            xp = 1;
        } else {
            s = -s;
            imin = y2;
            imax = y1;
            x = x2;
            y = y2;
            xpdelta = -1;
            xp = -1;
        }
    }
    /* p: sub-pixel step scaled to [0, 256) range for intensity calculation */
    p = s * 256.0;
    for (i = imin; i <= imax; i++) {
        int c1, c2;
        c1 = (int)e;
        if (c1 > 255) {
            c1 = 255;
        }
        c2 = 255 - c1;
        /* TODO: fast putpixel function w/o any checks */
        image_putpixel_max_wide(image, x + xp, y + yp, (r * c1) / 255, (g * c1) / 255, (b * c1) / 255, a);
        image_putpixel_max_wide(image, x, y, (r * c2) / 255, (g * c2) / 255, (b * c2) / 255, a);
        e = e + p;
        x += xdelta;
        y += ydelta;
        if (e >= 256.0) {
            e -= 256.0;
            x += xpdelta;
            y += ypdelta;
        }
    }
    return OK;
}

/**
 * Apply a convolution kernel to the image, producing a filtered version in-place.
 *
 * Applies the provided size×size integer kernel to each pixel inside the image
 * (excluding a border of floor(size/2) pixels). For each processed pixel the
 * weighted sums of the R, G, B channels are computed, divided by `divisor`, and
 * written back into the image buffer; the alpha channel of written pixels is
 * set to 255 (fully opaque). Border pixels that cannot be fully covered by the
 * kernel are left unchanged.
 *
 * @param image   Image to be filtered; its pixel buffer is updated with the result.
 * @param size    Kernel dimension; must match both kernel array dimensions and be an odd positive integer.
 * @param kernel  2D integer kernel of dimensions [size][size]; kernel[row][col] is applied around each pixel.
 * @param divisor Value used to normalize the accumulated channel sums; must be non-zero.
 */
void apply_kernel(image_t *image, int size, int kernel[size][size], int divisor) {
    int     x, y;
    image_t tmp;
    int     limit = size / 2;

    if (image == NULL || image->pixels == NULL) {
        return;
    }
    /* size must be odd positive number */
    if (size <= 0 || size % 2 == 0 || divisor == 0) {
        return;
    }

    tmp = image_clone(image);
    if (tmp.pixels == NULL) {
        return; /* allocation failed */
    }

    for (y = limit; y < (int)tmp.height - limit; y++) {
        for (x = limit; x < (int)tmp.width - limit; x++) {
            int r = 0, g = 0, b = 0;
            int dx, dy;
            for (dy = -limit; dy <= limit; dy++) {
                for (dx = -limit; dx <= limit; dx++) {
                    unsigned char rr, gg, bb, aa;
                    image_getpixel(image, x + dx, y + dy, &rr, &gg, &bb, &aa);
                    r += rr * kernel[dy + limit][dx + limit];
                    g += gg * kernel[dy + limit][dx + limit];
                    b += bb * kernel[dy + limit][dx + limit];
                }
            }
            r /= divisor;
            g /= divisor;
            b /= divisor;
            /* clamp to valid unsigned char range */
            r = (r < 0) ? 0 : (r > 255 ? 255 : r);
            g = (g < 0) ? 0 : (g > 255 ? 255 : g);
            b = (b < 0) ? 0 : (b > 255 ? 255 : b);
            image_putpixel(&tmp, x, y, r, g, b, 255);
        }
    }
    memcpy(image->pixels, tmp.pixels, image_size(image));
    free(tmp.pixels);
}

/**
 * Apply a 3×3 weighted smoothing filter to the given image in-place.
 *
 * Uses a 3×3 kernel with weights:
 *   [ 1, 1, 1 ]
 *   [ 1, 1, 1 ]
 *   [ 1, 1, 1 ]
 * and a divisor of 9 to perform a weighted average of each pixel's neighbourhood.
 *
 * @param image Image to be filtered; the pixel buffer is modified in-place. If `image` or its pixel buffer is NULL, no action is taken.
 */
void filter_smooth_3x3_block(image_t *image) {
    static int kernel[3][3] = {
        {1, 1, 1},
        {1, 1, 1},
        {1, 1, 1},
    };

    apply_kernel(image, 3, kernel, 9);
}

/**
 * Apply a 3×3 Gaussian-like smoothing filter to the provided image in-place.
 *
 * Uses the 3×3 kernel with weights:
 *   [ 1, 2, 1 ]
 *   [ 2, 4, 2 ]
 *   [ 1, 2, 1 ]
 * and a divisor of 16 to perform smoothing.
 *
 * @param image Image to be filtered; the pixel buffer is modified in-place. If `image` or its pixel buffer is NULL, no action is taken.
 */
void filter_smooth_3x3_gauss(image_t *image) {
    static int kernel[3][3] = {
        {1, 2, 1},
        {2, 4, 2},
        {1, 2, 1},
    };

    apply_kernel(image, 3, kernel, 16);
}

/**
 * Apply a 3×3 sharpening filter to the image in place.
 *
 * Uses the 3×3 kernel with weights:
 *   [ 0, -1,  0 ]
 *   [-1,  5, -1 ]
 *   [ 0, -1,  0 ]
 *
 * @param image Image to be filtered; the pixel buffer is modified in-place. If `image` or its pixel buffer is NULL, no action is taken.
 */
void filter_sharpen_3x3(image_t *image) {
    static int kernel[3][3] = {
        {0, -1, 0},
        {-1, 5, -1},
        {0, -1, 0},
    };

    apply_kernel(image, 3, kernel, 1);
}

/**
 * Apply a 3×3 edge-detection filter (4-neighbor Laplacian kernel) to the image in-place.
 *
 * This filter highlights regions of rapid intensity change (edges) by computing the
 * second derivative approximation. Edges appear as bright pixels; negative values
 * are clamped to zero.
 *
 * The kernel applied is:
 *   [ 0, -1,  0 ]
 *   [-1,  4, -1 ]
 *   [ 0, -1,  0 ]
 *
 * @param image Image to be filtered; the pixel buffer is modified in-place. If `image` or its pixel buffer is NULL, no action is taken.
 */
void filter_edge_detection_3x3_1(image_t *image) {
    static int kernel[3][3] = {
        {0, -1, 0},
        {-1, 4, -1},
        {0, -1, 0},
    };

    apply_kernel(image, 3, kernel, 1);
}

/**
 * Apply a 3×3 edge-detection filter (8-neighbor Laplacian kernel) to the image in-place.
 *
 * This filter highlights regions of rapid intensity change (edges) using all eight
 * neighboring pixels. Edges appear as bright pixels; negative values are clamped to zero.
 *
 * The kernel applied is:
 *   [-1, -1, -1 ]
 *   [-1,  8, -1 ]
 *   [-1, -1, -1 ]
 *
 * @param image Image to be filtered; the pixel buffer is modified in-place. If `image` or its pixel buffer is NULL, no action is taken.
 */
void filter_edge_detection_3x3_2(image_t *image) {
    static int kernel[3][3] = {
        {-1, -1, -1},
        {-1, 8, -1},
        {-1, -1, -1},
    };

    apply_kernel(image, 3, kernel, 1);
}

/**
 * Apply a 3×3 Laplacian-like edge-detection filter to the provided image in-place.
 *
 * This filter uses the inverted polarity of filter_edge_detection_3x3_1, highlighting
 * edges where the center pixel is darker than its neighbors. Edges appear as bright
 * pixels; negative values are clamped to zero.
 *
 * The kernel applied is:
 *   [ 0,  1,  0 ]
 *   [ 1, -4,  1 ]
 *   [ 0,  1,  0 ]
 *
 * @param image Image to be filtered; the pixel buffer is modified in-place. If `image` or its pixel buffer is NULL, no action is taken.
 */
void filter_edge_detection_3x3_3(image_t *image) {
    static int kernel[3][3] = {
        {0, 1, 0},
        {1, -4, 1},
        {0, 1, 0},
    };

    apply_kernel(image, 3, kernel, 1);
}

/**
 * Apply a 3×3 horizontal edge-detection filter to an image in-place.
 *
 * The kernel applied is:
 *   [-1, -1, -1]
 *   [ 0,  0,  0]
 *   [ 1,  1,  1]
 *
 * @param image Image to be filtered; the pixel buffer is modified in-place. If `image` or its pixel buffer is NULL, no action is taken.
 */
void filter_horizontal_edge_detection_3x3(image_t *image) {
    static int kernel[3][3] = {
        {-1, -1, -1},
        {0, 0, 0},
        {1, 1, 1},
    };

    apply_kernel(image, 3, kernel, 1);
}

/**
 * Apply a 3×3 vertical edge-detection filter to the image in-place.
 *
 * The filter highlights vertical edges by convolving the image with a 3×3
 * vertical edge-detection kernel.
 *
 * The kernel applied is:
 *   [-1,  0,  1]
 *   [-1,  0,  1]
 *   [-1,  0,  1]
 *
 * @param image Image to be filtered; the pixel buffer is modified in-place. If `image` or its pixel buffer is NULL, no action is taken.
 */
void filter_vertical_edge_detection_3x3(image_t *image) {
    static int kernel[3][3] = {
        {-1, 0, 1},
        {-1, 0, 1},
        {-1, 0, 1},
    };

    apply_kernel(image, 3, kernel, 1);
}

/**
 * Apply the 3×3 horizontal Sobel operator to the given image, modifying pixels in-place.
 *
 * The kernel applied is:
 *   [-1,  0,  1]
 *   [-2,  0,  2]
 *   [-1,  0,  1]
 *
 * @param image Image to be filtered; the pixel buffer is modified in-place. If `image` or its pixel buffer is NULL, no action is taken.
 */
void filter_horizontal_sobel_operator_3x3(image_t *image) {
    static int kernel[3][3] = {
        {-1, 0, 1},
        {-2, 0, 2},
        {-1, 0, 1},
    };

    apply_kernel(image, 3, kernel, 1);
}

/**
 * Apply the 3×3 vertical Sobel operator to the given image, modifying pixels in-place.
 *
 * The kernel applied is:
 *   [-1, -2, -1]
 *   [ 0,  0,  0]
 *   [ 1,  2,  1]
 *
 * @param image Image to be filtered; the pixel buffer is modified in-place. If `image` or its pixel buffer is NULL, no action is taken.
 */
void filter_vertical_sobel_operator_3x3(image_t *image) {
    static int kernel[3][3] = {
        {-1, -2, -1},
        {0, 0, 0},
        {1, 2, 1},
    };

    apply_kernel(image, 3, kernel, 1);
}

/**
 * Validate that three images are suitable for composition operations.
 * Returns 1 if valid, 0 otherwise.
 */
static int validate_composition_inputs(const image_t *src1, const image_t *src2, const image_t *dest) {
    /* validate inputs */
    if (!src1 || !src2 || !dest) {
        return 0;
    }

    /* pixel buffers must exist */
    if (!src1->pixels || !src2->pixels || !dest->pixels) {
        return 0;
    }

    /* validate supported formats */
    if ((src1->bpp != GRAYSCALE && src1->bpp != RGB && src1->bpp != RGBA) ||
        (src2->bpp != GRAYSCALE && src2->bpp != RGB && src2->bpp != RGBA) ||
        (dest->bpp != GRAYSCALE && dest->bpp != RGB && dest->bpp != RGBA)) {
        return 0;
    }

    /* ensure all images have the same dimensions */
    if (src1->width != src2->width || src1->height != src2->height ||
        src1->width != dest->width || src1->height != dest->height) {
        return 0;
    }

    return 1;
}

/*
 * Interleave pixels from two source images into a destination image using a horizontal pattern.
 *
 * For each pixel position (x,y), selects the pixel from `src1` when x is odd and from `src2` when x is even, then writes that RGBA pixel into `dest`.
 *
 * @param src1 Source image providing pixels for odd columns; must have the same dimensions as `src2` and `dest`.
 * @param src2 Source image providing pixels for even columns; must have the same dimensions as `src1` and `dest`.
 * @param dest Destination image receiving the interleaved pixels; must have the same dimensions as `src1` and `src2`.
 */
void composite_horizontal_interlace(const image_t *src1, const image_t *src2, image_t *dest) {
    unsigned int i, j;

    if (!validate_composition_inputs(src1, src2, dest)) {
        return;
    }

    for (j = 0; j < src1->height; j++) {
        for (i = 0; i < src1->width; i++) {
            unsigned char r, g, b, a;
            int           which = i % 2;
            if (which) {
                image_getpixel(src1, i, j, &r, &g, &b, &a);
            } else {
                image_getpixel(src2, i, j, &r, &g, &b, &a);
            }
            image_putpixel(dest, i, j, r, g, b, a);
        }
    }
}

/**
 * Interleave pixels from two source images into a destination image using a vertical pattern.
 *
 * For each pixel position, pixels on odd-numbered rows are taken from `src1`
 * and pixels on even-numbered rows are taken from `src2`; the selected RGBA
 * values are written into `dest` at the same coordinates.
 *
 * @param src1 Source image supplying pixels for odd rows.
 * @param src2 Source image supplying pixels for even rows.
 * @param dest Destination image receiving the interleaved pixels.
 */
void composite_vertical_interlace(const image_t *src1, const image_t *src2, image_t *dest) {
    unsigned int i, j;

    if (!validate_composition_inputs(src1, src2, dest)) {
        return;
    }

    for (j = 0; j < src1->height; j++) {
        for (i = 0; i < src1->width; i++) {
            unsigned char r, g, b, a;
            int           which = j % 2;
            if (which) {
                image_getpixel(src1, i, j, &r, &g, &b, &a);
            } else {
                image_getpixel(src2, i, j, &r, &g, &b, &a);
            }
            image_putpixel(dest, i, j, r, g, b, a);
        }
    }
}

/**
 * Compose a destination image by selecting pixels from two sources in a checkerboard pattern.
 *
 * For each coordinate (i, j), the destination receives the pixel from `src1` when (i + j) is odd;
 * otherwise the pixel is taken from `src2`.
 *
 * @param src1 Source image providing pixels for one set of checkerboard positions.
 * @param src2 Source image providing pixels for the alternating checkerboard positions.
 * @param dest Destination image where the composed pixels are written. Must have the same dimensions
 *             as `src1` and `src2`.
 */
void composite_checkberboard_interlace(const image_t *src1, const image_t *src2, image_t *dest) {
    unsigned int i, j;

    if (!validate_composition_inputs(src1, src2, dest)) {
        return;
    }

    for (j = 0; j < src1->height; j++) {
        for (i = 0; i < src1->width; i++) {
            unsigned char r, g, b, a;
            int           which = (i % 2) ^ (j % 2);
            if (which) {
                image_getpixel(src1, i, j, &r, &g, &b, &a);
            } else {
                image_getpixel(src2, i, j, &r, &g, &b, &a);
            }
            image_putpixel(dest, i, j, r, g, b, a);
        }
    }
}

/**
 * Blend two source images into a destination by averaging corresponding RGBA channels.
 *
 * Each destination pixel is written with the per-channel average of the two source pixels:
 * channel = (channel_src1 + channel_src2) >> 1 (integer division by 2).
 *
 * @param src1 First source image; its width and height determine the processed area.
 * @param src2 Second source image; pixels are read at the same coordinates as src1.
 * @param dest Destination image that will be written with the blended pixels.
 */
void composite_blend(const image_t *src1, const image_t *src2, image_t *dest) {
    unsigned int i, j;

    if (!validate_composition_inputs(src1, src2, dest)) {
        return;
    }

    for (j = 0; j < src1->height; j++) {
        for (i = 0; i < src1->width; i++) {
            unsigned char r1, g1, b1, a1;
            unsigned char r2, g2, b2, a2;
            image_getpixel(src1, i, j, &r1, &g1, &b1, &a1);
            image_getpixel(src2, i, j, &r2, &g2, &b2, &a2);
            image_putpixel(dest, i, j, (r1 + r2) >> 1, (g1 + g2) >> 1, (b1 + b2) >> 1, (a1 + a2) >> 1);
        }
    }
}

/**
 * Writes pixel data to a file stream in ASCII PPM (P3) format.
 *
 * The output image is written from bottom to top, with each pixel's RGB values
 * output as text. Assumes the pixel buffer uses 4 bytes per pixel, with the
 * fourth byte ignored.
 */
void ppm_write_ascii_to_stream(unsigned int width, unsigned int height,
                               unsigned char *pixels, FILE *fout) {
    unsigned int   x;
    int            y;
    unsigned char  r, g, b;
    unsigned char *p = pixels;

    /* header */
    fprintf(fout, "P3 %d %d 255\n", width, height);

    /* pixel array */
    for (y = height - 1; y >= 0; y--) {
        /* TODO: fix bottom-to-up ordering */
        for (x = 0; x < width; x++) {
            r = *p++;
            g = *p++;
            b = *p++;
            p++;
            fprintf(fout, "%d %d %d\n", r, g, b);
        }
    }
}

void ppm_write_binary_to_stream(unsigned int width, unsigned int height,
                                unsigned char *pixels, FILE *fout) {
    unsigned int   x;
    int            y;
    unsigned char  rgb[3];
    unsigned char *p = pixels;

    /* header */
    fprintf(fout, "P6 %d %d 255\n", width, height);

    /* pixel array */
    for (y = height - 1; y >= 0; y--) {
        /* TODO: fix bottom-to-up ordering */
        for (x = 0; x < width; x++) {
            memcpy(rgb, p, 3);
            p += 4;
            fwrite(rgb, sizeof(rgb), 1, fout);
        }
    }
}

/**
 * Writes pixel data to a file in ASCII PPM (P3) format.
 *
 * @param width Image width in pixels.
 * @param height Image height in pixels.
 * @param pixels Pointer to the pixel buffer (assumed 4 bytes per pixel, RGB in
 * first 3 bytes).
 * @param file_name Name of the output file.
 * @return 0 on success, -1 on failure to open or close the file.
 */
int image_export_ppm_ascii(unsigned int width, unsigned int height,
                           unsigned char *pixels, const char *file_name) {
    FILE *fout;

    fout = fopen(file_name, "wb");
    if (!fout) {
        return -1;
    }

    ppm_write_ascii_to_stream(width, height, pixels, fout);

    if (fclose(fout) == EOF) {
        return -1;
    }
    return 0;
}

/**
 * Writes pixel data to a file in binary PPM (P6) format.
 *
 * @param width Image width in pixels.
 * @param height Image height in pixels.
 * @param pixels Pointer to the pixel buffer (assumed 4 bytes per pixel, RGB in
 * first 3 bytes).
 * @param file_name Name of the output file.
 * @return 0 on success, -1 on failure to open or close the file.
 */
int image_export_ppm_binary(unsigned int width, unsigned int height,
                            unsigned char *pixels, const char *file_name) {
    FILE *fout;

    fout = fopen(file_name, "wb");
    if (!fout) {
        return -1;
    }

    ppm_write_binary_to_stream(width, height, pixels, fout);

    if (fclose(fout) == EOF) {
        return -1;
    }
    return 0;
}

/**
 * Writes the lowest four bytes of value into array, starting at offset,
 * in little-endian order.
 *
 * The least significant byte is written to array[offset]. The caller must
 * ensure that array has at least four writable bytes starting at offset.
 *
 * @param array  Destination byte array.
 * @param offset Index at which to begin writing.
 * @param value  Value whose lowest four bytes will be written.
 */
static void write4bytes(unsigned char *array, int offset, unsigned int value) {
    int i;
    for (i = 0; i < 4; i++) {
        array[offset + i] = (unsigned char)(value & 0xff);
        value >>= 8;
    }
}

/**
 * Writes a pixel buffer to a BMP file with 24 bits per pixel.
 *
 * The pixel data is written in bottom-up order, with each pixel's RGB channels
 * reordered as BGR. The function assumes the input buffer uses 4 bytes per
 * pixel, with the fourth byte ignored. Returns 0 on success, or 1 if the file
 * cannot be opened.
 *
 * @param width Width of the image in pixels.
 * @param height Height of the image in pixels.
 * @param pixels Pointer to the pixel buffer (4 bytes per pixel, only RGB used).
 * @param file_name Name of the output BMP file.
 * @return 0 on success, 1 on failure to open the file.
 */
int image_export_bmp(unsigned int width, unsigned int height, unsigned char *pixels,
                     const char *file_name, int bpp) {
    unsigned char bmp_header[] = {
        /* BMP header structure: */
        0x42, 0x4d,             /* magic number */
        0x00, 0x00, 0x00, 0x00, /* file size in bytes */
        0x00, 0x00,             /* unused */
        0x00, 0x00,             /* unused */
        0x36, 0x00, 0x00, 0x00, /* 54 bytes - offset to data */
        0x28, 0x00, 0x00, 0x00, /* 40 bytes - bytes in DIB header */
        0x00, 0x00, 0x00, 0x00, /* width of bitmap */
        0x00, 0x00, 0x00, 0x00, /* height of bitmap */
        0x01, 0x0,              /* 1 pixel plane */
        0x18, 0x00,             /* 24 bpp */
        0x00, 0x00, 0x00, 0x00, /* no compression */
        0x00, 0x00, 0x00, 0x00, /* size of pixel array */
        0x13, 0x0b, 0x00, 0x00, /* 2835 pixels/meter */
        0x13, 0x0b, 0x00, 0x00, /* 2835 pixels/meter */
        0x00, 0x00, 0x00, 0x00, /* color palette */
        0x00, 0x00, 0x00, 0x00, /* important colors */
    };
    FILE        *fout;
    unsigned int x, y;
    unsigned int row_bytes, row_padding, pixel_bytes;

    unsigned char pad[3] = {0, 0, 0};
    int           result = 0;

    if (pixels == NULL || file_name == NULL ||
        width == 0 || height == 0 || width > MAX_WIDTH || height > MAX_HEIGHT ||
        (bpp != RGB && bpp != RGBA)) {
        return -1;
    }

    row_bytes = width * 3;
    /* BMP rows must be padded to 4-byte boundaries */
    row_padding = (4 - row_bytes % 4) % 4;
    pixel_bytes = (row_bytes + row_padding) * height;

    /* initialize BMP header */
    write4bytes(bmp_header, 2, sizeof bmp_header + pixel_bytes);
    write4bytes(bmp_header, 18, width);
    write4bytes(bmp_header, 22, height);
    write4bytes(bmp_header, 34, pixel_bytes);

    fout = fopen(file_name, "wb");
    if (fout == NULL) {
        return -1;
    }

    /* write BMP header */
    if (fwrite(bmp_header, 1, sizeof bmp_header, fout) != sizeof bmp_header) {
        result = -1;
        goto close_file;
    }

    /* write the whole pixel array into BMP file */
    for (y = height; y > 0; y--) {
        /* pointer to the 1st pixel on scan line */
        const unsigned char *p = pixels + (size_t)(y - 1) * width * bpp;
        for (x = 0; x < width; x++, p += bpp) {
            /* swap RGB color components as required by file format */
            unsigned char bgr[3];
            bgr[0] = p[2];
            bgr[1] = p[1];
            bgr[2] = p[0];
            if (fwrite(bgr, 1, sizeof bgr, fout) != sizeof bgr) {
                result = -1;
                goto close_file;
            }
        }
        /* write padding bytes to align row to 4-byte boundary */
        if (fwrite(pad, 1, row_padding, fout) != row_padding) {
            result = -1;
            goto close_file;
        }
    }

close_file:
    if (fclose(fout) == EOF) {
        result = -1;
    }
    return result;
}

/**
 * TGA header template for an uncompressed 24-bit true-color image.
 *
 * The header specifies no image ID or color map, zero image-origin
 * coordinates, and a top-left image origin. The width and height fields are
 * initialized to zero and should be set before writing the header.
 */
static const unsigned char true_color_tga_header[] = {
    0x00,                   /* without image ID */
    0x00,                   /* color map type: without palette */
    0x02,                   /* uncompressed true color image */
    0x00, 0x00,             /* start of color palette (it is not used) */
    0x00, 0x00,             /* length of color palette (it is not used) */
    0x00,                   /* bits per palette entry */
    0x00, 0x00, 0x00, 0x00, /* image coordinates */
    0x00, 0x00,             /* image width */
    0x00, 0x00,             /* image height */
    0x18,                   /* bits per pixel = 24 */
    0x20                    /* picture orientation: top-left origin */
};

/**
 * Export raw RGBA pixel data as an uncompressed 24-bit TGA image (top-left origin).
 *
 * Expects pixels in 4-byte RGBA order; writes width*height pixels as BGR triplets (alpha byte is ignored).
 * @param width Image width in pixels.
 * @param height Image height in pixels.
 * @param pixels Pointer to pixel buffer containing width*height*4 bytes in RGBA order.
 * @param file_name Destination file path for the TGA output.
 * @returns 0 on success, 1 if `pixels` is NULL, -1 on file open/write/close failure.
 */
int image_export_tga(unsigned int width, unsigned int height,
                     const unsigned char *pixels, const char *file_name) {
    FILE                *fout;
    const unsigned char *p = pixels;
    unsigned char        header[sizeof true_color_tga_header];
    unsigned int         i;

    if (pixels == NULL || file_name == NULL) {
        return -1;
    }

    /* prepare a local header copy to avoid mutating the global template */
    memcpy(header, true_color_tga_header, sizeof header);

    fout = fopen(file_name, "wb");
    if (!fout) {
        return -1;
    }
    /* image size is specified in TGA header */
    header[12] = (width) & 0xff;
    header[13] = (width) >> 8;
    header[14] = (height) & 0xff;
    header[15] = (height) >> 8;

    /* write TGA header */
    if (fwrite(header, sizeof header, 1, fout) != 1) {
        fclose(fout);
        return -1;
    }

    /* write the whole pixel array into TGA file */
    for (i = 0; i < width * height; i++) {
        /* swap RGB to BGR */
        unsigned char bgr[3];
        bgr[0] = p[2];
        bgr[1] = p[1];
        bgr[2] = p[0];
        /* write RGB, but not alpha */
        if (fwrite(bgr, sizeof bgr, 1, fout) != 1) {
            fclose(fout);
            return -1;
        }
        p += 4; /* skip alpha */
    }

    if (fclose(fout) == EOF) {
        return -1;
    }
    return 0;
}

#ifdef SUPPORT_PNG
/**
 * Export raw RGBA pixel data as an PNG.
 *
 * Expects pixels in 4-byte RGBA order
 * @param width Image width in pixels.
 * @param height Image height in pixels.
 * @param pixels Pointer to pixel buffer containing width*height*4 bytes in RGBA order.
 * @param file_name Destination file path for the PNG output.
 * @returns 0 on success, 1 if `pixels` is NULL, -1 on file open/write/close failure.
 */
int image_export_png(unsigned int width, unsigned int height,
                     const unsigned char *pixels, const char *file_name) {
    FILE                *fout;
    const unsigned char *p = pixels;
    int                  code = 0;
    int                  scanline;
    png_structp          png_ptr = NULL;
    png_infop            info_ptr = NULL;

    char *title = NULL;

    if (pixels == NULL || file_name == NULL) {
        return -1;
    }

    /* open file for writing in binary mode */
    fout = fopen(file_name, "wb");
    if (fout == NULL) {
        fprintf(stderr, "Could not open file %s for writing\n", file_name);
        code = 1;
        goto FINALISE;
    }

    /* initialize write structure */
    png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    if (png_ptr == NULL) {
        fprintf(stderr, "Could not allocate write struct\n");
        code = 1;
        goto FINALISE;
    }

    /* initialize info structure */
    info_ptr = png_create_info_struct(png_ptr);
    if (info_ptr == NULL) {
        fprintf(stderr, "Could not allocate info struct\n");
        code = 1;
        goto FINALISE;
    }

    /* setup Exception handling */
    if (setjmp(png_jmpbuf(png_ptr))) {
        fprintf(stderr, "Error during png creation\n");
        code = 1;
        goto FINALISE;
    }

    png_init_io(png_ptr, fout);

    /* write header (8 bit colour depth) */
    png_set_IHDR(png_ptr, info_ptr, width, height,
                 8, PNG_COLOR_TYPE_RGBA, PNG_INTERLACE_NONE,
                 PNG_COMPRESSION_TYPE_BASE, PNG_FILTER_TYPE_BASE);

    /* set the title */
    if (title != NULL) {
        png_text title_text;
        title_text.compression = PNG_TEXT_COMPRESSION_NONE;
        title_text.key = "Title";
        title_text.text = title;
        png_set_text(png_ptr, info_ptr, &title_text, 1);
    }

    png_write_info(png_ptr, info_ptr);

    /* write image data */
    for (scanline = 0; scanline < height; scanline++) {
        png_write_row(png_ptr, p);
        /* TODO: not only RGBA! */
        p += width * 4;
    }

    /* end write */
    png_write_end(png_ptr, NULL);

FINALISE:
    if (fout != NULL) {
        fclose(fout);
    }
    if (info_ptr != NULL) {
        png_free_data(png_ptr, info_ptr, PNG_FREE_ALL, -1);
    }
    if (png_ptr != NULL) {
        png_destroy_write_struct(&png_ptr, (png_infopp)NULL);
    }

    return code;
}
#endif

/**
 * Reads four bytes from array starting at offset and combines them into
 * an unsigned integer in little-endian order.
 *
 * array[offset] supplies the least significant byte. The caller must ensure
 * that array contains at least four readable bytes starting at offset.
 *
 * @param array  Source byte array.
 * @param offset Index of the first byte to read.
 * @return The four-byte value, interpreted as little-endian.
 */
unsigned int read4bytes(const unsigned char *array, int offset) {
    return (unsigned int)array[offset]
         | ((unsigned int)array[offset+1] << 8)
         | ((unsigned int)array[offset+2] << 16)
         | ((unsigned int)array[offset+3] << 24);
}

/**
 * Imports a BMP image from the current position in a stream.
 *
 * Reads the 54-byte BMP header, checks the BMP signature, seeks to the
 * declared pixel-data offset, and loads the pixel rows into an image.
 * BMP rows are read from bottom to top, and their BGR components are stored
 * in the image's RGB order. Row padding is skipped when required.
 *
 * On failure, prints an error message and returns an image with
 * pixels == NULL. The caller retains ownership of fin; this function
 * does not close it.
 *
 * @param fin Stream positioned at the beginning of a BMP file.
 * @return The imported image, or an empty image if import fails.
 */
image_t image_import_bmp_from_stream(FILE *fin) {
    image_t       image = {0, 0, 0, NULL};
    unsigned char bmp_header[54];
    int           width, height, bpp;
    int           scanline;
    size_t        read;
    int           x, y;

    /* read the fixed-size BMP header. */
    read = fread(bmp_header, sizeof(bmp_header), 1, fin);
    if (read < 1) {
        puts("Can not read BMP header");
        return image;
    }

    /* validate BMP magic number */
    /* check for the BMP file signature, "BM". */
    if (bmp_header[0] != 0x42 || bmp_header[1] != 0x4d) {
        puts("Not a valid BMP file");
        return image;
    }

    /* extract image dimensions and convert bits per pixel to bytes per pixel. */
    width = read4bytes(bmp_header, 18);
    height = read4bytes(bmp_header, 22);
    bpp = bmp_header[28] >> 3;

    if (bpp != RGB && bpp != RGBA) {
        fprintf(stderr, "Unsupported bits per pixel: %d\n", bpp);
        return image;
    }

    /* seek to the declared pixel-data start offset */
    /* skip any bytes between the header and the pixel data. */
    {
        unsigned int pixel_offset = read4bytes(bmp_header, 10);
        if (pixel_offset > 54) {
            fseek(fin, (long)(pixel_offset - 54), SEEK_CUR);
        }
    }

    printf("Reading image of size %dx%d pixels with bpp=%d\n", width, height, bpp);
    image = image_create(width, height, bpp);

    if (image.pixels == NULL) {
        puts("Failed to allocate image");
        return image;
    }

    /* BMP scanlines are padded to a multiple of four bytes. */
    scanline = width * bpp;

    if (scanline % 4 == 0) {
        /* read rows bottom-up; no row padding is needed. */
        for (y = height - 1; y >= 0; y--) {
            /* pointer to the 1st pixel on scan line */
            unsigned char *p = image.pixels + y * width * bpp;

            for (x = 0; x < width; x++) {
                /* swap RGB color components as required by file format */
                fread(p + 2, 1, 1, fin);
                fread(p + 1, 1, 1, fin);
                fread(p, 1, 1, fin);

                /* skip the alpha/reserved byte for four-byte pixels. */
                if (bpp == RGBA) {
                    *(p+3) = 0xff; /* alpha */
                    fseek(fin, 1, SEEK_CUR);
                }
                /* move to next pixel on scan line */
                p += bpp;
            }
        }
    } else {
        int  y;
        char padding_array[4];
        int  padding = (4 - scanline % 4) & 0x03;

        /* read each bottom-up row, then consume its alignment padding. */
        for (y = height - 1; y >= 0; y--) {
            /* pointer to the 1st pixel on scan line */
            unsigned char *p = image.pixels + y * width * bpp;

            for (x = 0; x < width; x++) {
                /* swap RGB color components as required by file format */
                fread(p + 2, 1, 1, fin);
                fread(p + 1, 1, 1, fin);
                fread(p, 1, 1, fin);

                /* skip the alpha/reserved byte for four-byte pixels. */
                if (bpp == RGBA) {
                    *(p+3) = 0xff; /* alpha */
                    fseek(fin, 1, SEEK_CUR);
                }

                /* move to next pixel on scan line */
                p += bpp;
            }

            /* consume padding so the next row begins at its expected boundary. */
            read = fread(padding_array, padding, 1, fin);
            if (read < 1) {
                free(image.pixels);
                image.pixels = NULL;
                puts("Can not read pixels from BMP file");
                return image;
            }
        }
    }

    return image;
}

/**
 * Imports a BMP image from a file.
 *
 * Opens file_name in binary read mode and passes the stream to
 * image_import_bmp_from_stream. Returns the zero-initialized image_t
 * if the file cannot be opened. The stream is closed before returning.
 *
 * @param file_name Path to the BMP file.
 * @return The imported image, or a zero-initialized image if opening fails.
 */
image_t image_import_bmp(const char *file_name) {
    FILE   *fin;
    image_t image = {0, 0, 0, NULL};

    fin = fopen(file_name, "rb");
    if (!fin) {
        return image;
    }

    image = image_import_bmp_from_stream(fin);

    if (fclose(fin) == EOF) {
        return image;
    }

    return image;
}

/**
 * Writes an RGB color from the palette at the specified index into the pixel
 * buffer and advances the pixel pointer by 4 bytes.
 *
 * @returns none
 */
void putpixel(unsigned char **pixel, const unsigned char *palette,
              int color_index) {
    int            color_offset = color_index * 3;
    unsigned char *pal = (unsigned char *)(palette + color_offset);

    *(*pixel)++ = *pal++;
    *(*pixel)++ = *pal++;
    *(*pixel)++ = *pal;
    *(*pixel)++ = 255;
}

/**
 * Fills the pixel buffer with a test RGB image where the red channel is set to
 * the x-coordinate, the green channel is set to a fixed value, and the blue
 * channel is set to the y-coordinate.
 *
 * The pixel buffer is assumed to use 4 bytes per pixel, with the fourth byte
 * unused or as padding.
 *
 * @param green Value to assign to the green channel for all pixels.
 *
 * @returns NULL_IMAGE_POINTER when the input image is NULL
 *          NULL_PIXELS_POINTER when pixels are not allocated,
 *          NULL_PALETTE_POINTER when the palette is NULL
 *          INVALID_IMAGE_TYPE for images that are not of type RGBA
 *          OK otherwise
 */
int render_test_rgb_image(const image_t *image, const unsigned char *palette,
                          double zx0, double zy0, unsigned int green) {
    unsigned int   i, j;
    unsigned char *p;
    unsigned int   div_x, div_y;

    UNUSED(zx0);
    UNUSED(zy0);

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE
    ENSURE_NON_EMPTY_IMAGE
    ENSURE_PROPER_PALETTE

    p = image->pixels;

    div_x = image->width / 256;
    div_y = image->height / 256;

    /* avoid dividing by zero */
    if (image->width < 256) {
        div_x = 1;
    }
    if (image->height < 256) {
        div_x = 1;
    }

    for (j = 0; j < image->height; j++) {
        for (i = 0; i < image->width; i++) {
            *p++ = i / div_x;
            *p++ = green;
            *p++ = j / div_y;
            p++;
        }
    }
    return OK;
}

/**
 * Fills the pixel buffer with a test image using colors from the palette
 * indexed by the x-coordinate.
 *
 * Each pixel in the image is assigned a color from the palette based on its
 * horizontal position, creating vertical color bands.
 *
 * @returns NULL_IMAGE_POINTER when the input image is NULL
 *          NULL_PIXELS_POINTER when pixels are not allocated,
 *          NULL_PALETTE_POINTER when the palette is NULL
 *          INVALID_IMAGE_TYPE for images that are not of type RGBA
 *          OK otherwise
 */
int render_test_palette_image(const image_t *image, const unsigned char *palette,
                              double zx0, double zy0, unsigned int maxiter) {
    unsigned int   i, j;
    unsigned char *p;
    unsigned int   div_x;

    UNUSED(zx0);
    UNUSED(zy0);
    UNUSED(maxiter);

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE
    ENSURE_NON_EMPTY_IMAGE
    ENSURE_PROPER_PALETTE

    /* avoid empty images */
    if (image->width == 0 || image->height == 0) {
        return INVALID_IMAGE_DIMENSION;
    }

    p = image->pixels;
    div_x = image->width / 256;

    /* avoid dividing by zero */
    if (image->width < 256) {
        div_x = 1;
    }

    for (j = 0; j < image->height; j++) {
        for (i = 0; i < image->width; i++) {
            int color = i / div_x;
            putpixel(&p, palette, color & 0xff);
        }
    }
    return OK;
}

/**
 * Renders the Mandelbrot set fractal into a pixel buffer using a specified
 * color palette.
 *
 * Iterates over each pixel, maps it to a point in the complex plane, and
 * computes the escape time for the Mandelbrot set. The iteration count
 * determines the color index used from the palette.
 *
 * @returns NULL_IMAGE_POINTER when the input image is NULL
 *          NULL_PIXELS_POINTER when pixels are not allocated,
 *          NULL_PALETTE_POINTER when the palette is NULL
 *          INVALID_IMAGE_TYPE for images that are not of type RGBA
 *          INVALID_IMAGE_DIMENSION if image has zero width/height
 *          OK otherwise
 */
int render_mandelbrot(const image_t *image, const unsigned char *palette,
                      double zx0, double zy0, unsigned int maxiter) {
    unsigned int   x, y;
    double         cx, cy;
    double         xmin = -2.0, ymin = -1.5, xmax = 1.0, ymax = 1.5;
    double         step_x;
    double         step_y;
    unsigned char *p;

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE
    ENSURE_NON_EMPTY_IMAGE
    ENSURE_PROPER_PALETTE

    /* putpixel() writes 4 bytes per pixel, so only RGBA images are supported */
    if (image->bpp != RGBA) {
        return INVALID_IMAGE_TYPE;
    }

    p = image->pixels;
    step_x = (xmax - xmin) / image->width;
    step_y = (ymax - ymin) / image->height;

    cy = ymin;
    for (y = 0; y < image->height; y++) {
        cx = xmin;
        for (x = 0; x < image->width; x++) {
            double       zx = zx0;
            double       zy = zy0;
            unsigned int i = 0;
            while (i < maxiter) {
                double zx2 = zx * zx;
                double zy2 = zy * zy;
                if (zx2 + zy2 > 4.0) {
                    break;
                }
                zy = 2.0 * zx * zy + cy;
                zx = zx2 - zy2 + cx;
                i++;
            }
            putpixel(&p, palette, i & 0xff);
            cx += step_x;
        }
        cy += step_y;
    }
    return OK;
}

/**
 * Renders a Julia set fractal image into the provided pixel buffer.
 *
 * Maps each pixel to a point in the complex plane and iterates the function z =
 * z^2 + c, where c is specified by `cx` and `cy`. Colors are assigned based on
 * the number of iterations before escape, using the provided palette.
 *
 * @returns NULL_IMAGE_POINTER when the input image is NULL
 *          NULL_PIXELS_POINTER when pixels are not allocated,
 *          NULL_PALETTE_POINTER when the palette is NULL
 *          INVALID_IMAGE_TYPE for images that are not of type RGBA
 *          INVALID_IMAGE_DIMENSION if image has zero width/height
 *          OK otherwise
 */
int render_julia(const image_t *image, const unsigned char *palette,
                 double cx, double cy, unsigned int maxiter) {
    unsigned int   x, y;
    double         zx0, zy0;
    double         xmin = -1.5, ymin = -1.5, xmax = 1.5, ymax = 1.5;
    double         step_x;
    double         step_y;
    unsigned char *p;

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE
    ENSURE_NON_EMPTY_IMAGE
    ENSURE_PROPER_PALETTE

    /* putpixel() writes 4 bytes per pixel, so only RGBA images are supported */
    if (image->bpp != RGBA) {
        return INVALID_IMAGE_TYPE;
    }

    p = image->pixels;
    step_x = (xmax - xmin) / image->width;
    step_y = (ymax - ymin) / image->height;

    zy0 = ymin;
    for (y = 0; y < image->height; y++) {
        zx0 = xmin;
        for (x = 0; x < image->width; x++) {
            double       zx = zx0;
            double       zy = zy0;
            unsigned int i = 0;
            while (i < maxiter) {
                double zx2 = zx * zx;
                double zy2 = zy * zy;
                if (zx2 + zy2 > 4.0) {
                    break;
                }
                zy = 2.0 * zx * zy + cy;
                zx = zx2 - zy2 + cx;
                i++;
            }
            putpixel(&p, palette, i & 0xff);
            zx0 += step_x;
        }
        zy0 += step_y;
    }
    return OK;
}

/**
 * Renders a cubic Mandelbrot fractal (z = z³ + c) into the pixel buffer.
 *
 * Each pixel is mapped to a point in the complex plane, and the cubic
 * Mandelbrot iteration is performed up to `maxiter` times. The number of
 * iterations before escape determines the color index from the palette.
 *
 * @returns NULL_IMAGE_POINTER when the input image is NULL
 *          NULL_PIXELS_POINTER when pixels are not allocated,
 *          NULL_PALETTE_POINTER when the palette is NULL
 *          INVALID_IMAGE_TYPE for images that are not of type RGBA
 *          INVALID_IMAGE_DIMENSION if image has zero width/height
 *          OK otherwise
 */
int render_mandelbrot_3(const image_t *image, const unsigned char *palette,
                        double zx0, double zy0, unsigned int maxiter) {
    unsigned int   x, y;
    double         cx, cy;
    double         xmin = -1.5, ymin = -1.5, xmax = 1.5, ymax = 1.5;
    double         step_x;
    double         step_y;
    unsigned char *p;

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE
    ENSURE_NON_EMPTY_IMAGE
    ENSURE_PROPER_PALETTE

    /* putpixel() writes 4 bytes per pixel, so only RGBA images are supported */
    if (image->bpp != RGBA) {
        return INVALID_IMAGE_TYPE;
    }

    p = image->pixels;
    step_x = (xmax - xmin) / image->width;
    step_y = (ymax - ymin) / image->height;

    cy = ymin;
    for (y = 0; y < image->height; y++) {
        cx = xmin;
        for (x = 0; x < image->width; x++) {
            double       zx = zx0;
            double       zy = zy0;
            unsigned int i = 0;
            while (i < maxiter) {
                double zx2 = zx * zx;
                double zy2 = zy * zy;
                double zx3 = zx2 * zx;
                double zy3 = zy2 * zy;
                double zxn, zyn;
                if (zx2 + zy2 > 4.0) {
                    break;
                }
                zxn = zx3 - 3.0 * zx * zy2 + cx;
                zyn = -zy3 + 3.0 * zx2 * zy + cy;
                zx = zxn;
                zy = zyn;
                i++;
            }
            putpixel(&p, palette, i & 0xff);
            cx += step_x;
        }
        cy += step_y;
    }
    return OK;
}

/**
 * Renders a cubic Julia set fractal image using the formula z = z³ + c.
 *
 * Each pixel is mapped to a point in the complex plane, and the cubic Julia
 * iteration is performed up to `maxiter` times or until the escape radius is
 * exceeded. The number of iterations before escape determines the color, which
 * is selected from the palette.
 *
 * @param cx Real part of the constant complex parameter c.
 * @param cy Imaginary part of the constant complex parameter c.
 * @param maxiter Maximum number of iterations for the escape test.
 *
 * @returns NULL_IMAGE_POINTER when the input image is NULL
 *          NULL_PIXELS_POINTER when pixels are not allocated,
 *          NULL_PALETTE_POINTER when the palette is NULL
 *          INVALID_IMAGE_TYPE for images that are not of type RGBA
 *          INVALID_IMAGE_DIMENSION if image has zero width/height
 *          OK otherwise
 */
int render_julia_3(const image_t *image, const unsigned char *palette,
                   double cx, double cy, unsigned int maxiter) {
    unsigned int   x, y;
    double         zx0, zy0;
    double         step_x;
    double         step_y;
    double         xmin = -1.5, ymin = -1.5, xmax = 1.5, ymax = 1.5;
    unsigned char *p;

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE
    ENSURE_NON_EMPTY_IMAGE
    ENSURE_PROPER_PALETTE

    /* putpixel() writes 4 bytes per pixel, so only RGBA images are supported */
    if (image->bpp != RGBA) {
        return INVALID_IMAGE_TYPE;
    }

    p = image->pixels;
    step_x = (xmax - xmin) / image->width;
    step_y = (ymax - ymin) / image->height;

    zy0 = ymin;
    for (y = 0; y < image->height; y++) {
        zx0 = xmin;
        for (x = 0; x < image->width; x++) {
            double       zx = zx0;
            double       zy = zy0;
            unsigned int i = 0;
            while (i < maxiter) {
                double zx2 = zx * zx;
                double zy2 = zy * zy;
                double zx3 = zx2 * zx;
                double zy3 = zy2 * zy;
                double zxn, zyn;
                if (zx2 + zy2 > 4.0) {
                    break;
                }
                zxn = zx3 - 3.0 * zx * zy2 + cx;
                zyn = -zy3 + 3.0 * zx2 * zy + cy;
                zx = zxn;
                zy = zyn;
                i++;
            }
            putpixel(&p, palette, i & 0xff);
            zx0 += step_x;
        }
        zy0 += step_y;
    }
    return OK;
}

/**
 * Renders a quartic Mandelbrot set fractal image into a pixel buffer.
 *
 * Iterates the function z = z⁴ + c for each pixel mapped to the complex plane,
 * coloring pixels based on the number of iterations before escape, using the
 * provided palette. The fractal is rendered over the region [-1.5, 1.5] x
 * [-1.5, 1.5] in the complex plane.
 *
 * @returns NULL_IMAGE_POINTER when the input image is NULL
 *          NULL_PIXELS_POINTER when pixels are not allocated,
 *          NULL_PALETTE_POINTER when the palette is NULL
 *          INVALID_IMAGE_TYPE for images that are not of type RGBA
 *          INVALID_IMAGE_DIMENSION if image has zero width/height
 *          OK otherwise
 */
int render_mandelbrot_4(const image_t *image, const unsigned char *palette,
                        double zx0, double zy0, unsigned int maxiter) {
    unsigned int   x, y;
    double         cx, cy;
    double         xmin = -1.5, ymin = -1.5, xmax = 1.5, ymax = 1.5;
    double         step_x;
    double         step_y;
    unsigned char *p;

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE
    ENSURE_NON_EMPTY_IMAGE
    ENSURE_PROPER_PALETTE

    /* putpixel() writes 4 bytes per pixel, so only RGBA images are supported */
    if (image->bpp != RGBA) {
        return INVALID_IMAGE_TYPE;
    }

    p = image->pixels;
    step_x = (xmax - xmin) / image->width;
    step_y = (ymax - ymin) / image->height;

    cy = ymin;
    for (y = 0; y < image->height; y++) {
        cx = xmin;
        for (x = 0; x < image->width; x++) {
            double       zx = zx0;
            double       zy = zy0;
            unsigned int i = 0;
            while (i < maxiter) {
                double zx2 = zx * zx;
                double zy2 = zy * zy;
                double zx4, zy4;
                double zxn, zyn;
                if (zx2 + zy2 > 4.0) {
                    break;
                }
                zxn = zx2 - zy2;
                zyn = 2.0 * zx * zy;
                zx4 = zxn * zxn;
                zy4 = zyn * zyn;
                zy = 2.0 * zxn * zyn + cy;
                zx = zx4 - zy4 + cx;
                i++;
            }
            putpixel(&p, palette, i & 0xff);
            cx += step_x;
        }
        cy += step_y;
    }
    return OK;
}

/**
 * Renders a quartic Julia set fractal image using the formula z = z⁴ + c.
 *
 * Iterates the quartic Julia set for each pixel, mapping image coordinates to
 * the complex plane in the range [-1.5, 1.5] for both axes. The constant
 * complex parameter c is specified by `cx` and `cy`. Each pixel is colored
 * based on the number of iterations before escape, using the provided palette.
 *
 * @param cx Real part of the constant parameter c for the Julia set.
 * @param cy Imaginary part of the constant parameter c for the Julia set.
 * @param maxiter Maximum number of iterations for the escape condition.
 *
 * @returns NULL_IMAGE_POINTER when the input image is NULL
 *          NULL_PIXELS_POINTER when pixels are not allocated,
 *          NULL_PALETTE_POINTER when the palette is NULL
 *          INVALID_IMAGE_TYPE for images that are not of type RGBA
 *          INVALID_IMAGE_DIMENSION if image has zero width/height
 *          OK otherwise
 */
int render_julia_4(const image_t *image, const unsigned char *palette,
                   double cx, double cy, unsigned int maxiter) {
    unsigned int   x, y;
    double         zx0, zy0;
    double         step_x;
    double         step_y;
    double         xmin = -1.5, ymin = -1.5, xmax = 1.5, ymax = 1.5;
    unsigned char *p;

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE
    ENSURE_NON_EMPTY_IMAGE
    ENSURE_PROPER_PALETTE

    /* putpixel() writes 4 bytes per pixel, so only RGBA images are supported */
    if (image->bpp != RGBA) {
        return INVALID_IMAGE_TYPE;
    }

    p = image->pixels;
    step_x = (xmax - xmin) / image->width;
    step_y = (ymax - ymin) / image->height;

    zy0 = ymin;
    for (y = 0; y < image->height; y++) {
        zx0 = xmin;
        for (x = 0; x < image->width; x++) {
            double       zx = zx0;
            double       zy = zy0;
            unsigned int i = 0;
            while (i < maxiter) {
                double zx2 = zx * zx;
                double zy2 = zy * zy;
                double zx4, zy4;
                double zxn, zyn;
                if (zx2 + zy2 > 4.0) {
                    break;
                }
                zxn = zx2 - zy2;
                zyn = 2.0 * zx * zy;
                zx4 = zxn * zxn;
                zy4 = zyn * zyn;
                zy = 2.0 * zxn * zyn + cy;
                zx = zx4 - zy4 + cx;
                i++;
            }
            putpixel(&p, palette, i & 0xff);
            zx0 += step_x;
        }
        zy0 += step_y;
    }
    return OK;
}

/**
 * Renders the Barnsley Mandelbrot-type fractal (variant m1) into a pixel buffer.
 *
 *
 * @returns NULL_IMAGE_POINTER when the input image is NULL
 *          NULL_PIXELS_POINTER when pixels are not allocated,
 *          NULL_PALETTE_POINTER when the palette is NULL
 *          INVALID_IMAGE_TYPE for images that are not of type RGBA
 *          INVALID_IMAGE_DIMENSION if image has zero width/height
 *          OK otherwise
 */
int render_barnsley_m1(const image_t *image, const unsigned char *palette,
                       double zx0, double zy0, unsigned int maxiter) {
    unsigned int   x, y;
    double         cx, cy;
    double         xmin = -2.0, ymin = -2.0, xmax = 2.0, ymax = 2.0;
    double         step_x;
    double         step_y;
    unsigned char *p;

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE
    ENSURE_NON_EMPTY_IMAGE
    ENSURE_PROPER_PALETTE

    /* putpixel() writes 4 bytes per pixel, so only RGBA images are supported */
    if (image->bpp != RGBA) {
        return INVALID_IMAGE_TYPE;
    }

    p = image->pixels;
    step_x = (xmax - xmin) / image->width;
    step_y = (ymax - ymin) / image->height;

    cy = ymin;
    for (y = 0; y < image->height; y++) {
        cx = xmin;
        for (x = 0; x < image->width; x++) {
            double       zx = zx0;
            double       zy = zy0;
            unsigned int i = 0;
            while (i < maxiter) {
                double zx2 = zx * zx;
                double zy2 = zy * zy;
                double zxn, zyn;
                if (zx2 + zy2 > 4.0) {
                    break;
                }
                if (zx >= 0) {
                    zxn = zx * cx - zy * cy - cx;
                    zyn = zx * cy + zy * cx - cy;
                } else {
                    zxn = zx * cx - zy * cy + cx;
                    zyn = zx * cy + zy * cx + cy;
                }
                zx = zxn;
                zy = zyn;
                i++;
            }
            putpixel(&p, palette, i & 0xff);
            cx += step_x;
        }
        cy += step_y;
    }
    return OK;
}

/**
 * Renders a Barnsley Julia fractal image using a piecewise complex function.
 *
 * Maps each pixel to a point in the complex plane and iterates a piecewise
 * function based on the sign of the real part, using parameters `cx` and `cy`.
 * Colors are assigned from the palette based on the number of iterations before
 * escape or reaching `maxiter`.
 */
int render_barnsley_j1(const image_t *image, const unsigned char *palette,
                       double cx, double cy, unsigned int maxiter) {
    unsigned int   x, y;
    double         zx0, zy0;
    double         xmin = -2.0, ymin = -2.0, xmax = 2.0, ymax = 2.0;
    double         step_x;
    double         step_y;
    unsigned char *p;

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE
    ENSURE_NON_EMPTY_IMAGE
    ENSURE_PROPER_PALETTE

    /* putpixel() writes 4 bytes per pixel, so only RGBA images are supported */
    if (image->bpp != RGBA) {
        return INVALID_IMAGE_TYPE;
    }

    p = image->pixels;
    step_x = (xmax - xmin) / image->width;
    step_y = (ymax - ymin) / image->height;

    zy0 = ymin;
    for (y = 0; y < image->height; y++) {
        zx0 = xmin;
        for (x = 0; x < image->width; x++) {
            double       zx = zx0;
            double       zy = zy0;
            unsigned int i = 0;
            while (i < maxiter) {
                double zx2 = zx * zx;
                double zy2 = zy * zy;
                double zxn, zyn;
                if (zx2 + zy2 > 4.0) {
                    break;
                }
                if (zx >= 0) {
                    zxn = zx * cx - zy * cy - cx;
                    zyn = zx * cy + zy * cx - cy;
                } else {
                    zxn = zx * cx - zy * cy + cx;
                    zyn = zx * cy + zy * cx + cy;
                }
                zx = zxn;
                zy = zyn;
                i++;
            }
            putpixel(&p, palette, i & 0xff);
            zx0 += step_x;
        }
        zy0 += step_y;
    }
    return OK;
}

/**
 * Renders the Barnsley Mandelbrot-type fractal (variant m2) into a pixel buffer.
 *
 * The fractal is generated by iterating a piecewise function on the complex
 * plane for each pixel, with the function branch determined by the sign of (zx
 * * cy + zy * cx). The number of iterations before escape (or reaching maxiter)
 * determines the color index for each pixel.
 *
 * @returns NULL_IMAGE_POINTER when the input image is NULL
 *          NULL_PIXELS_POINTER when pixels are not allocated,
 *          NULL_PALETTE_POINTER when the palette is NULL
 *          INVALID_IMAGE_TYPE for images that are not of type RGBA
 *          INVALID_IMAGE_DIMENSION if image has zero width/height
 *          OK otherwise
 */
int render_barnsley_m2(const image_t *image, const unsigned char *palette,
                       double zx0, double zy0, unsigned int maxiter) {
    unsigned int   x, y;
    double         cx, cy;
    double         xmin = -2.0, ymin = -2.0, xmax = 2.0, ymax = 2.0;
    double         step_x;
    double         step_y;
    unsigned char *p;

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE
    ENSURE_NON_EMPTY_IMAGE
    ENSURE_PROPER_PALETTE

    /* putpixel() writes 4 bytes per pixel, so only RGBA images are supported */
    if (image->bpp != RGBA) {
        return INVALID_IMAGE_TYPE;
    }

    p = image->pixels;
    step_x = (xmax - xmin) / image->width;
    step_y = (ymax - ymin) / image->height;

    cy = ymin;
    for (y = 0; y < image->height; y++) {
        cx = xmin;
        for (x = 0; x < image->width; x++) {
            double       zx = zx0;
            double       zy = zy0;
            unsigned int i = 0;
            while (i < maxiter) {
                double zx2 = zx * zx;
                double zy2 = zy * zy;
                double zxn, zyn;
                if (zx2 + zy2 > 4.0) {
                    break;
                }
                if (zx * cy + zy * cx >= 0) {
                    zxn = zx * cx - zy * cy - cx;
                    zyn = zx * cy + zy * cx - cy;
                } else {
                    zxn = zx * cx - zy * cy + cx;
                    zyn = zx * cy + zy * cx + cy;
                }
                zx = zxn;
                zy = zyn;
                i++;
            }
            putpixel(&p, palette, i & 0xff);
            cx += step_x;
        }
        cy += step_y;
    }
    return OK;
}

/**
 * Renders a Barnsley Julia set fractal variant using a piecewise complex
 * function.
 *
 * For each pixel, maps its coordinates to the complex plane and iterates a
 * piecewise function based on the sign of a linear combination of zx and zy,
 * with parameters cx and cy. Colors are assigned from the palette based on the
 * number of iterations before escape or reaching maxiter.
 */
int render_barnsley_j2(const image_t *image, const unsigned char *palette,
                       double cx, double cy, unsigned int maxiter) {
    unsigned int   x, y;
    double         zx0, zy0;
    double         xmin = -2.0, ymin = -2.0, xmax = 2.0, ymax = 2.0;
    double         step_x;
    double         step_y;
    unsigned char *p;

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE
    ENSURE_NON_EMPTY_IMAGE
    ENSURE_PROPER_PALETTE

    /* putpixel() writes 4 bytes per pixel, so only RGBA images are supported */
    if (image->bpp != RGBA) {
        return INVALID_IMAGE_TYPE;
    }

    p = image->pixels;
    step_x = (xmax - xmin) / image->width;
    step_y = (ymax - ymin) / image->height;

    zy0 = ymin;
    for (y = 0; y < image->height; y++) {
        zx0 = xmin;
        for (x = 0; x < image->width; x++) {
            double       zx = zx0;
            double       zy = zy0;
            unsigned int i = 0;
            while (i < maxiter) {
                double zx2 = zx * zx;
                double zy2 = zy * zy;
                double zxn, zyn;
                if (zx2 + zy2 > 4.0) {
                    break;
                }
                if (zx * cy + zy * cx >= 0) {
                    zxn = zx * cx - zy * cy - cx;
                    zyn = zx * cy + zy * cx - cy;
                } else {
                    zxn = zx * cx - zy * cy + cx;
                    zyn = zx * cy + zy * cx + cy;
                }
                zx = zxn;
                zy = zyn;
                i++;
            }
            putpixel(&p, palette, i & 0xff);
            zx0 += step_x;
        }
        zy0 += step_y;
    }
    return OK;
}

/**
 * Renders the Barnsley Mandelbrot-type fractal (variant m3) into a pixel buffer.
 *
 * Iterates a piecewise quadratic function over the complex plane for each
 * pixel, with the function's behavior depending on the sign of the real part of
 * z. Colors are assigned based on the number of iterations before escape, up to
 * `maxiter`.
 *
 * @returns NULL_IMAGE_POINTER when the input image is NULL
 *          NULL_PIXELS_POINTER when pixels are not allocated,
 *          NULL_PALETTE_POINTER when the palette is NULL
 *          INVALID_IMAGE_TYPE for images that are not of type RGBA
 *          INVALID_IMAGE_DIMENSION if image has zero width/height
 *          OK otherwise
 */
int render_barnsley_m3(const image_t *image, const unsigned char *palette,
                       double zx0, double zy0, unsigned int maxiter) {
    unsigned int   x, y;
    double         cx, cy;
    double         xmin = -2.0, ymin = -2.0, xmax = 2.0, ymax = 2.0;
    double         step_x;
    double         step_y;
    unsigned char *p;

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE
    ENSURE_NON_EMPTY_IMAGE
    ENSURE_PROPER_PALETTE

    /* putpixel() writes 4 bytes per pixel, so only RGBA images are supported */
    if (image->bpp != RGBA) {
        return INVALID_IMAGE_TYPE;
    }

    p = image->pixels;
    step_x = (xmax - xmin) / image->width;
    step_y = (ymax - ymin) / image->height;

    cy = ymin;
    for (y = 0; y < image->height; y++) {
        cx = xmin;
        for (x = 0; x < image->width; x++) {
            double       zx = zx0;
            double       zy = zy0;
            unsigned int i = 0;
            while (i < maxiter) {
                double zx2 = zx * zx;
                double zy2 = zy * zy;
                double zxn, zyn;
                if (zx2 + zy2 > 4.0) {
                    break;
                }
                if (zx > 0) {
                    zxn = zx2 - zy2 - 1;
                    zyn = 2.0 * zx * zy;
                } else {
                    zxn = zx2 - zy2 - 1 + cx * zx;
                    zyn = 2.0 * zx * zy + cy * zx;
                }
                zx = zxn;
                zy = zyn;
                i++;
            }
            putpixel(&p, palette, i & 0xff);
            cx += step_x;
        }
        cy += step_y;
    }
    return OK;
}

/**
 * Renders a Barnsley Julia-type fractal variant using a piecewise quadratic
 * iteration.
 *
 * For each pixel, maps coordinates to the complex plane and iterates a
 * piecewise function:
 * - If the real part is positive, applies z = z^2 - 1.
 * - If the real part is non-positive, applies z = z^2 - 1 + c*z, where c = cx +
 * i*cy. Iteration stops when the magnitude squared exceeds 4 or the maximum
 * number of iterations is reached. The number of iterations determines the
 * color index for each pixel.
 *
 * @param width Image width in pixels.
 * @param height Image height in pixels.
 * @param palette Pointer to the color palette (array of RGB triples).
 * @param pixels Output pixel buffer (4 bytes per pixel, RGB in first 3 bytes).
 * @param cx Real part of the Julia parameter c.
 * @param cy Imaginary part of the Julia parameter c.
 * @param maxiter Maximum number of iterations per pixel.
 */
int render_barnsley_j3(const image_t *image, const unsigned char *palette,
                       double cx, double cy, unsigned int maxiter) {
    unsigned int   x, y;
    double         zx0, zy0;
    double         xmin = -2.0, ymin = -2.0, xmax = 2.0, ymax = 2.0;
    double         step_x;
    double         step_y;
    unsigned char *p;

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE
    ENSURE_NON_EMPTY_IMAGE
    ENSURE_PROPER_PALETTE

    /* putpixel() writes 4 bytes per pixel, so only RGBA images are supported */
    if (image->bpp != RGBA) {
        return INVALID_IMAGE_TYPE;
    }

    p = image->pixels;
    step_x = (xmax - xmin) / image->width;
    step_y = (ymax - ymin) / image->height;

    zy0 = ymin;
    for (y = 0; y < image->height; y++) {
        zx0 = xmin;
        for (x = 0; x < image->width; x++) {
            double       zx = zx0;
            double       zy = zy0;
            unsigned int i = 0;
            while (i < maxiter) {
                double zx2 = zx * zx;
                double zy2 = zy * zy;
                double zxn, zyn;
                if (zx2 + zy2 > 4.0) {
                    break;
                }
                if (zx > 0) {
                    zxn = zx2 - zy2 - 1;
                    zyn = 2.0 * zx * zy;
                } else {
                    zxn = zx2 - zy2 - 1 + cx * zx;
                    zyn = 2.0 * zx * zy + cy * zx;
                }
                zx = zxn;
                zy = zyn;
                i++;
            }
            putpixel(&p, palette, i & 0xff);
            zx0 += step_x;
        }
        zy0 += step_y;
    }
    return OK;
}

/**
 * Renders a "magnet" type 1 Mandelbrot fractal into the pixel buffer.
 *
 * Iterates a rational function over the complex plane for each pixel, mapping
 * escape or convergence behavior to color indices from the palette. The fractal
 * is rendered over the region [-2, 2] x [-2, 2] with up to `maxiter` iterations
 * per pixel.
 */
int render_magnet_m1(const image_t *image, const unsigned char *palette,
                     double zx0, double zy0, unsigned int maxiter) {
    unsigned int   x, y;
    double         cx, cy;
    double         xmin = -2.0, ymin = -2.0, xmax = 2.0, ymax = 2.0;
    unsigned char *p;

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE
    ENSURE_NON_EMPTY_IMAGE
    ENSURE_PROPER_PALETTE

    /* putpixel() writes 4 bytes per pixel, so only RGBA images are supported */
    if (image->bpp != RGBA) {
        return INVALID_IMAGE_TYPE;
    }

    p = image->pixels;
    cy = ymin;
    for (y = 0; y < image->height; y++) {
        cx = xmin;
        for (x = 0; x < image->width; x++) {
            double       zx = zx0;
            double       zy = zy0;
            unsigned int i = 0;
            while (i < maxiter) {
                double zx2, zy2, zxn, zyn, tzx, tzy, bzx, bzy, div;
                zx2 = zx * zx;
                zy2 = zy * zy;
                if (zx2 + zy2 > 100) {
                    break;
                }
                if (((zx - 1.0) * (zx - 1.0) + zy * zy) < 0.001) {
                    break;
                }
                tzx = zx2 - zy2 + cx - 1;
                tzy = 2.0 * zx * zy + cy;
                bzx = 2.0 * zx + cx - 2;
                bzy = 2.0 * zy + cy;
                div = bzx * bzx + bzy * bzy;
                if (div < MIN_FP_VALUE) {
                    break;
                }
                zxn = (tzx * bzx + tzy * bzy) / div;
                zyn = (tzy * bzx - tzx * bzy) / div;
                zx = (zxn + zyn) * (zxn - zyn);
                zy = 2.0 * zxn * zyn;
                i++;
            }
            putpixel(&p, palette, i & 0xff);
            cx += (xmax - xmin) / image->width;
        }
        cy += (ymax - ymin) / image->height;
    }
    return OK;
}

/**
 * Renders a "magnet" type Julia fractal image using a rational function
 * iteration.
 *
 * The fractal is generated by iterating a complex rational function for each
 * pixel, using the provided Julia parameters (`cx`, `cy`). The number of
 * iterations before escape or convergence determines the color, which is
 * selected from the palette and written to the pixel buffer.
 *
 * @param width Width of the output image in pixels.
 * @param height Height of the output image in pixels.
 * @param palette Pointer to the color palette (array of RGB triplets).
 * @param pixels Pointer to the output pixel buffer (4 bytes per pixel).
 * @param cx Real part of the Julia set parameter.
 * @param cy Imaginary part of the Julia set parameter.
 * @param maxiter Maximum number of iterations per pixel.
 */
int render_magnet_j1(const image_t *image, const unsigned char *palette,
                     double cx, double cy, unsigned int maxiter) {
    unsigned int   x, y;
    double         zx0, zy0;
    double         xmin = -2.0, ymin = -2.0, xmax = 2.0, ymax = 2.0;
    unsigned char *p = image->pixels;

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE
    ENSURE_NON_EMPTY_IMAGE
    ENSURE_PROPER_PALETTE

    zy0 = ymin;
    for (y = 0; y < image->height; y++) {
        zx0 = xmin;
        for (x = 0; x < image->width; x++) {
            double       zx = zx0;
            double       zy = zy0;
            unsigned int i = 0;
            while (i < maxiter) {
                double zx2, zy2, zxn, zyn, tzx, tzy, bzx, bzy, div;
                zx2 = zx * zx;
                zy2 = zy * zy;
                if (zx2 + zy2 > 100) {
                    break;
                }
                if (((zx - 1.0) * (zx - 1.0) + zy * zy) < 0.001) {
                    break;
                }
                tzx = zx2 - zy2 + cx - 1;
                tzy = 2.0 * zx * zy + cy;
                bzx = 2.0 * zx + cx - 2;
                bzy = 2.0 * zy + cy;
                div = bzx * bzx + bzy * bzy;
                if (div < MIN_FP_VALUE) {
                    break;
                }
                zxn = (tzx * bzx + tzy * bzy) / div;
                zyn = (tzy * bzx - tzx * bzy) / div;
                zx = (zxn + zyn) * (zxn - zyn);
                zy = 2.0 * zxn * zyn;
                i++;
            }
            putpixel(&p, palette, i & 0xff);
            zx0 += (xmax - xmin) / image->width;
        }
        zy0 += (ymax - ymin) / image->height;
    }
    return OK;
}

/**
 * Renders the Magnet type 2 fractal (Mandelbrot variant) into a pixel buffer
 * using a given color palette.
 *
 * Iterates a complex rational function for each pixel mapped to the complex
 * plane, coloring pixels based on the number of iterations before escape or
 * convergence, up to `maxiter`.
 */
int render_magnet_m2(const image_t *image, const unsigned char *palette,
                     double zx0, double zy0, unsigned int maxiter) {
    unsigned int   x, y;
    double         cx, cy;
    double         xmin = -1.5, ymin = -2.0, xmax = 2.5, ymax = 2.0;
    unsigned char *p = image->pixels;

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE
    ENSURE_NON_EMPTY_IMAGE
    ENSURE_PROPER_PALETTE

    cy = ymin;
    for (y = 0; y < image->height; y++) {
        cx = xmin;
        for (x = 0; x < image->width; x++) {
            double       zx = zx0;
            double       zy = zy0;
            double       cm1x = cx - 1.0;
            double       cm1y = cy;
            double       cm2x = cx - 2.0;
            double       cm2y = cy;
            double       cm1cm2x = cm1x * cm2x - cm1y * cm2y;
            double       cm1cm2y = cm1x * cm2y + cm1y * cm2x;
            unsigned int i = 0;

            cm1x += cm1x + cm1x;
            cm1y += cm1y + cm1y;
            cm2x += cm2x + cm2x;
            cm2y += cm2y + cm2y;

            while (i < maxiter) {
                double zx2, zy2, zxn, zyn, tzx, tzy, bzx, bzy, div;
                zx2 = zx * zx;
                zy2 = zy * zy;
                tzx = zx * (zx2 - 3.0 * zy2 + cm1x) - zy * cm1y + cm1cm2x;
                tzy = zy * (3.0 * zx2 - zy2 + cm1x) + zx * cm1y + cm1cm2y;
                bzx = zx2 - zy2;
                bzx = 3.0 * bzx + zx * cm2x - zy * cm2y + cm1cm2x + 1.0;
                bzy = 2.0 * zx * zy;
                bzy = 3.0 * bzy + zx * cm2y + zy * cm2x + cm1cm2y;
                div = bzx * bzx + bzy * bzy;
                if (div < MIN_FP_VALUE) {
                    break;
                }
                zxn = (tzx * bzx + tzy * bzy) / div;
                zyn = (tzy * bzx - tzx * bzy) / div;
                zx = (zxn + zyn) * (zxn - zyn);
                zy = 2.0 * zxn * zyn;
                if (zx2 + zy2 > 100 * 100) {
                    break;
                }
                if (((zx - 1.0) * (zx - 1.0) + zy * zy) < 0.001) {
                    break;
                }
                if (zx2 + zy2 > 100) {
                    break;
                }
                i++;
            }
            putpixel(&p, palette, i & 0xff);
            cx += (xmax - xmin) / image->width;
        }
        cy += (ymax - ymin) / image->height;
    }
    return OK;
}

/**
 * Renders the Magnet type 2 Julia fractal set into a pixel buffer using the
 * specified complex parameter.
 *
 * Each pixel is mapped to a point in the complex plane and iterated using a
 * rational function involving the parameter (cx, cy). The number of iterations
 * before escape or convergence determines the color index from the palette.
 *
 * @param width Width of the image in pixels.
 * @param height Height of the image in pixels.
 * @param palette Pointer to the color palette (array of RGB triplets).
 * @param pixels Output pixel buffer (4 bytes per pixel).
 * @param cx Real part of the Julia set parameter.
 * @param cy Imaginary part of the Julia set parameter.
 * @param maxiter Maximum number of iterations per pixel.
 */
int render_magnet_j2(const image_t *image, const unsigned char *palette,
                     double cx, double cy, unsigned int maxiter) {
    unsigned int   x, y;
    double         cx0, cy0;
    double         xmin = -2.0, ymin = -2.0, xmax = 2.0, ymax = 2.0;
    unsigned char *p = image->pixels;

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE
    ENSURE_NON_EMPTY_IMAGE
    ENSURE_PROPER_PALETTE

    cy0 = ymin;
    for (y = 0; y < image->height; y++) {
        cx0 = xmin;
        for (x = 0; x < image->width; x++) {
            double       zx = cx0;
            double       zy = cy0;
            double       cm1x = cx - 1.0;
            double       cm1y = cy;
            double       cm2x = cx - 2.0;
            double       cm2y = cy;
            double       cm1cm2x = cm1x * cm2x - cm1y * cm2y;
            double       cm1cm2y = cm1x * cm2y + cm1y * cm2x;
            unsigned int i = 0;

            cm1x += cm1x + cm1x;
            cm1y += cm1y + cm1y;
            cm2x += cm2x + cm2x;
            cm2y += cm2y + cm2y;

            while (i < maxiter) {
                double zx2, zy2, zxn, zyn, tzx, tzy, bzx, bzy, div;
                zx2 = zx * zx;
                zy2 = zy * zy;
                tzx = zx * (zx2 - 3.0 * zy2 + cm1x) - zy * cm1y + cm1cm2x;
                tzy = zy * (3.0 * zx2 - zy2 + cm1x) + zx * cm1y + cm1cm2y;
                bzx = zx2 - zy2;
                bzx = 3.0 * bzx + zx * cm2x - zy * cm2y + cm1cm2x + 1.0;
                bzy = 2.0 * zx * zy;
                bzy = 3.0 * bzy + zx * cm2y + zy * cm2x + cm1cm2y;
                div = bzx * bzx + bzy * bzy;
                if (div < MIN_FP_VALUE) {
                    break;
                }
                zxn = (tzx * bzx + tzy * bzy) / div;
                zyn = (tzy * bzx - tzx * bzy) / div;
                zx = (zxn + zyn) * (zxn - zyn);
                zy = 2.0 * zxn * zyn;
                if (zx2 + zy2 > 100 * 100) {
                    break;
                }
                if (((zx - 1.0) * (zx - 1.0) + zy * zy) < 0.001) {
                    break;
                }
                if (zx2 + zy2 > 100) {
                    break;
                }
                i++;
            }
            putpixel(&p, palette, i & 0xff);
            cx0 += (xmax - xmin) / image->width;
        }
        cy0 += (ymax - ymin) / image->height;
    }
    return OK;
}

/**
 * Renders a Phoenix Mandelbrot fractal image into a pixel buffer.
 *
 * Iterates the Phoenix fractal formula over each pixel, mapping pixel
 * coordinates to the complex plane and using the number of iterations before
 * escape to select a color from the palette. The resulting image is written to
 * the provided pixel buffer.
 */
int render_phoenix_m(const image_t *image, const unsigned char *palette,
                     double zx0, double zy0, unsigned int maxiter) {
    unsigned int   x, y;
    double         cx, cy;
    double         xmin = -2.0, ymin = -2.0, xmax = 2.0, ymax = 2.0;
    unsigned char *p = image->pixels;

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE
    ENSURE_NON_EMPTY_IMAGE
    ENSURE_PROPER_PALETTE

    cy = ymin;
    for (y = 0; y < image->height; y++) {
        cx = xmin;
        for (x = 0; x < image->width; x++) {
            double zx = cx;
            double zy = cy;
            double ynx = zx0;
            double yny = zy0;

            unsigned int i = 0;

            while (i < maxiter) {
                double zx2 = zx * zx;
                double zy2 = zy * zy;
                double zxn = zx2 - zy2 + cx + cy * ynx;
                double zyn = 2.0 * zx * zy + cy * yny;
                if (zx2 + zy2 > 4) {
                    break;
                }
                ynx = zx;
                yny = zy;
                zx = zxn;
                zy = zyn;
                i++;
            }
            putpixel(&p, palette, i & 0xff);
            cx += (xmax - xmin) / image->width;
        }
        cy += (ymax - ymin) / image->height;
    }
    return OK;
}

/**
 * Renders a Phoenix Julia fractal image into a pixel buffer using the specified
 * palette and Julia parameters.
 *
 * The function maps each pixel to a point in the complex plane and iterates the
 * Phoenix Julia set formula, using `cx` and `cy` as parameters. The number of
 * iterations before escape determines the color index for each pixel.
 *
 * @param width Width of the output image in pixels.
 * @param height Height of the output image in pixels.
 * @param palette Pointer to the color palette (array of RGB triplets).
 * @param pixels Pointer to the output pixel buffer (4 bytes per pixel).
 * @param cx Real part of the Julia parameter.
 * @param cy Imaginary part of the Julia parameter and Phoenix coupling
 * parameter.
 * @param maxiter Maximum number of iterations for the fractal calculation.
 */
int render_phoenix_j(const image_t *image, const unsigned char *palette,
                     double cx, double cy, unsigned int maxiter) {
    unsigned int   x, y;
    double         xmin = -2.0, ymin = -2.0, xmax = 2.0, ymax = 2.0;
    unsigned char *p = image->pixels;

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE
    ENSURE_NON_EMPTY_IMAGE
    ENSURE_PROPER_PALETTE

    double zy0 = ymin;

    for (y = 0; y < image->height; y++) {
        double zx0 = xmin;
        for (x = 0; x < image->width; x++) {
            double zx = zx0;
            double zy = zy0;
            double ynx = 0.0;
            double yny = 0.0;

            unsigned int i = 0;

            while (i < maxiter) {
                double zx2 = zx * zx;
                double zy2 = zy * zy;
                double zxn = zx2 - zy2 + cx + cy * ynx;
                double zyn = 2.0 * zx * zy + cy * yny;
                if (zx2 + zy2 > 4) {
                    break;
                }
                ynx = zx;
                yny = zy;
                zx = zxn;
                zy = zyn;
                i++;
            }
            putpixel(&p, palette, i & 0xff);
            zx0 += (xmax - xmin) / image->width;
        }
        zy0 += (ymax - ymin) / image->height;
    }
    return OK;
}

/**
 * Renders the MandelLambda set fractal into a pixel buffer using a specified
 * color palette.
 *
 * Iterates over each pixel, maps it to a point in the complex plane, and
 * computes the escape time for the Mandelbrot set. The iteration count
 * determines the color index used from the palette.
 */
int render_mandelbrot_lambda(const image_t *image, const unsigned char *palette,
                             double zx0, double zy0, unsigned int maxiter) {
    unsigned int   x, y;
    double         cx, cy;
    double         xmin = -2.0, ymin = -2.5, xmax = 4.0, ymax = 2.5;
    unsigned char *p = image->pixels;

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE
    ENSURE_NON_EMPTY_IMAGE
    ENSURE_PROPER_PALETTE

    cy = ymin;
    for (y = 0; y < image->height; y++) {
        cx = xmin;
        for (x = 0; x < image->width; x++) {
            double       zx = zx0;
            double       zy = zy0;
            unsigned int i = 0;
            while (i < maxiter) {
                double zx2 = zx * zx;
                double zy2 = zy * zy;
                double zx_, zy_;
                if (zx2 + zy2 > 4.0) {
                    break;
                }
                /* Z = C * Z * (1 - Z) */
                zx_ = cx * zx - cy * zy - cx * zx2 + cx * zy2 + 2 * cy * zx * zy;
                zy_ = cy * zx + cx * zy - cy * zx2 + cy * zy2 - 2 * cx * zx * zy;
                zx = zx_;
                zy = zy_;
                i++;
            }
            putpixel(&p, palette, i & 0xff);
            cx += (xmax - xmin) / image->width;
        }
        cy += (ymax - ymin) / image->height;
    }
    return OK;
}

/**
 * Renders the Lambda set fractal into a pixel buffer using a specified
 * color palette.
 *
 * Iterates over each pixel, maps it to a point in the complex plane, and
 * computes the escape time for the Mandelbrot set. The iteration count
 * determines the color index used from the palette.
 */
int render_lambda(const image_t *image, const unsigned char *palette,
                  double cx, double cy, unsigned int maxiter) {
    unsigned int   x, y;
    double         zx0, zy0;
    double         xmin = -1.0, ymin = -1.5, xmax = 2.0, ymax = 1.5;
    unsigned char *p = image->pixels;

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE
    ENSURE_NON_EMPTY_IMAGE
    ENSURE_PROPER_PALETTE

    zy0 = ymin;
    for (y = 0; y < image->height; y++) {
        zx0 = xmin;
        for (x = 0; x < image->width; x++) {
            double       zx = zx0;
            double       zy = zy0;
            unsigned int i = 0;
            while (i < maxiter) {
                double zx2 = zx * zx;
                double zy2 = zy * zy;
                double zx_, zy_;
                if (zx2 + zy2 > 4.0) {
                    break;
                }
                /* Z = C * Z * (1 - Z) */
                zx_ = cx * zx - cy * zy - cx * zx2 + cx * zy2 + 2 * cy * zx * zy;
                zy_ = cy * zx + cx * zy - cy * zx2 + cy * zy2 - 2 * cx * zx * zy;
                zx = zx_;
                zy = zy_;
                i++;
            }
            putpixel(&p, palette, i & 0xff);
            zx0 += (xmax - xmin) / image->width;
        }
        zy0 += (ymax - ymin) / image->height;
    }
    return OK;
}

/**
 * Renders the Mandel version of Manowar set fractal into a pixel buffer using
 * a specified color palette.
 *
 * Iterates over each pixel, maps it to a point in the complex plane, and
 * computes the escape time for the Mandelbrot set. The iteration count
 * determines the color index used from the palette.
 */
int render_manowar_m(const image_t *image, const unsigned char *palette,
                     double zx0, double zy0, unsigned int maxiter) {
    unsigned int   x, y;
    double         cx, cy;
    double         xmin = -1.5, ymin = -1.0, xmax = 0.5, ymax = 1.0;
    unsigned char *p = image->pixels;

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE
    ENSURE_NON_EMPTY_IMAGE
    ENSURE_PROPER_PALETTE

    cy = ymin;
    for (y = 0; y < image->height; y++) {
        cx = xmin;
        for (x = 0; x < image->width; x++) {
            double       zx = cx;
            double       zy = cy;
            double       z1x = zx + zx0;
            double       z1y = zy + zy0;
            unsigned int i = 0;
            while (i < maxiter) {
                double zx2 = zx * zx;
                double zy2 = zy * zy;
                double z2x, z2y;
                if (zx2 + zy2 > 4.0) {
                    break;
                }
                /* Z = Z * Z + Z1 + C */
                /* Z1 = Z */
                z2x = zx2 - zy2 + z1x + cx;
                z2y = 2.0 * zx * zy + z1y + cy;
                z1x = zx;
                z1y = zy;
                zx = z2x;
                zy = z2y;
                i++;
            }
            putpixel(&p, palette, i & 0xff);
            cx += (xmax - xmin) / image->width;
        }
        cy += (ymax - ymin) / image->height;
    }
    return OK;
}

/**
 * Renders the Julia version of Manowar set fractal into a pixel buffer using
 * a specified color palette.
 *
 * Iterates over each pixel, maps it to a point in the complex plane, and
 * computes the escape time for the Julia set. The iteration count
 * determines the color index used from the palette.
 */
int render_manowar_j(const image_t *image, const unsigned char *palette,
                     double cx, double cy, unsigned int maxiter) {
    unsigned int   x, y;
    double         zx0, zy0;
    double         xmin = -1.5, ymin = -1.0, xmax = 0.5, ymax = 1.0;
    unsigned char *p = image->pixels;

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE
    ENSURE_NON_EMPTY_IMAGE
    ENSURE_PROPER_PALETTE

    zy0 = ymin;
    for (y = 0; y < image->height; y++) {
        zx0 = xmin;
        for (x = 0; x < image->width; x++) {
            double       zx = zx0;
            double       zy = zy0;
            double       z1x = zx;
            double       z1y = zy;
            unsigned int i = 0;
            while (i < maxiter) {
                double zx2 = zx * zx;
                double zy2 = zy * zy;
                double z2x, z2y;
                if (zx2 + zy2 > 4.0) {
                    break;
                }
                /* Z = Z * Z + Z1 + C */
                /* Z1 = Z */
                z2x = zx2 - zy2 + z1x + cx;
                z2y = 2.0 * zx * zy + z1y + cy;
                z1x = zx;
                z1y = zy;
                zx = z2x;
                zy = z2y;
                i++;
            }
            putpixel(&p, palette, i & 0xff);
            zx0 += (xmax - xmin) / image->width;
        }
        zy0 += (ymax - ymin) / image->height;
    }
    return OK;
}

/**
 * Renders a Newton fractal for the roots of unity over the complex plane and
 * writes the result to a pixel buffer.
 *
 * Each pixel is mapped to a point in the complex plane and iteratively updated
 * using Newton's method for the equation z³ = 1. The pixel color is determined
 * by the number of iterations required to converge to one of the three roots,
 * using the provided palette.
 */
int render_newton_m(const image_t *image, const unsigned char *palette,
                    double zx0_, double zy0_, unsigned int maxiter) {
    unsigned int   x, y;
    double         xmin = -2.0, ymin = -2.0, xmax = 2.0, ymax = 2.0;
    unsigned char *p = image->pixels;

    double rootx[3];
    double rooty[3];

    double zy0 = ymin;

    UNUSED(zx0_);
    UNUSED(zy0_);

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE
    ENSURE_NON_EMPTY_IMAGE
    ENSURE_PROPER_PALETTE

    rootx[0] = 1.0;
    rootx[1] = cos(2.0 * PI / 3.0);
    rootx[2] = cos(4.0 * PI / 3.0);
    rooty[0] = 0.0;
    rooty[1] = sin(2.0 * PI / 3.0);
    rooty[2] = sin(4.0 * PI / 3.0);

    for (y = 0; y < image->height; y++) {
        double zx0 = xmin;
        for (x = 0; x < image->width; x++) {
            double zx = zx0;
            double zy = zy0;

            unsigned int i = 0;

            while (i < maxiter) {
                double zx2 = zx * zx;
                double zy2 = zy * zy;
                double zxn =
                    2.0 / 3.0 * zx +
                    (zx2 - zy2) /
                        (3.0 * (zx2 * zx2 + zy2 * zy2 + 2.0 * zx2 * zy2));
                double zyn =
                    2.0 / 3.0 * zy -
                    2.0 * zx * zy /
                        (3.0 * (zx2 * zx2 + zy2 * zy2 + 2.0 * zx2 * zy2));
                if (DIST2(zxn, zyn, rootx[0], rooty[0]) < EPSILON ||
                    DIST2(zxn, zyn, rootx[1], rooty[1]) < EPSILON ||
                    DIST2(zxn, zyn, rootx[2], rooty[2]) < EPSILON) {
                    break;
                }
                zx = zxn;
                zy = zyn;
                i++;
            }
            putpixel(&p, palette, i & 0xff);
            zx0 += (xmax - xmin) / image->width;
        }
        zy0 += (ymax - ymin) / image->height;
    }
    return OK;
}

/**
 * Renders a Newton fractal for a cubic polynomial with one user-specified root
 * and two fixed roots, coloring pixels by convergence.
 *
 * The function maps each pixel to a point in the complex plane and applies
 * Newton's method to find roots of a cubic polynomial. The roots are at (cx,
 * cy) and two fixed points on the unit circle. Iteration stops when the current
 * value is sufficiently close to any root or when the maximum number of
 * iterations is reached. The number of iterations determines the color assigned
 * from the palette.
 *
 * @param cx Real part of the user-specified root.
 * @param cy Imaginary part of the user-specified root.
 * @param maxiter Maximum number of Newton iterations per pixel.
 */
int render_newton_j(const image_t *image, const unsigned char *palette,
                    double cx, double cy, unsigned int maxiter) {
    unsigned int   x, y;
    double         xmin = -2.0, ymin = -2.0, xmax = 2.0, ymax = 2.0;
    unsigned char *p = image->pixels;

    double rootx[3];
    double rooty[3];

    double zy0 = ymin;

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE
    ENSURE_NON_EMPTY_IMAGE
    ENSURE_PROPER_PALETTE

    rootx[0] = cx;
    rootx[1] = cos(2.0 * PI / 3.0);
    rootx[2] = cos(4.0 * PI / 3.0);
    rooty[0] = cy;
    rooty[1] = sin(2.0 * PI / 3.0);
    rooty[2] = sin(4.0 * PI / 3.0);

    for (y = 0; y < image->height; y++) {
        double zx0 = xmin;
        for (x = 0; x < image->width; x++) {
            double zx = zx0;
            double zy = zy0;

            unsigned int i = 0;

            while (i < maxiter) {
                double zx2 = zx * zx;
                double zy2 = zy * zy;
                double zxn =
                    2.0 / 3.0 * zx +
                    (zx2 - zy2) /
                        (3.0 * (zx2 * zx2 + zy2 * zy2 + 2.0 * zx2 * zy2));
                double zyn =
                    2.0 / 3.0 * zy -
                    2.0 * zx * zy /
                        (3.0 * (zx2 * zx2 + zy2 * zy2 + 2.0 * zx2 * zy2));
                if (DIST2(zxn, zyn, rootx[0], rooty[0]) < EPSILON ||
                    DIST2(zxn, zyn, rootx[1], rooty[1]) < EPSILON ||
                    DIST2(zxn, zyn, rootx[2], rooty[2]) < EPSILON) {
                    break;
                }
                zx = zxn;
                zy = zyn;
                i++;
            }
            putpixel(&p, palette, i & 0xff);
            zx0 += (xmax - xmin) / image->width;
        }
        zy0 += (ymax - ymin) / image->height;
    }
    return OK;
}

/**
 * Renders a synthetic Mandelbrot-like pattern using frequency-modulated sine
 * functions and writes the result to the pixel buffer.
 *
 * The generated image displays smooth, wave-like color variations based on the
 * pixel's mapped coordinates, producing a non-fractal but visually complex
 * pattern. Colors are selected from the palette using the computed value.
 */
int render_fm_synth_m(const image_t *image, const unsigned char *palette,
                      double zx0, double zy0, unsigned int maxiter) {
#define LIMIT 100
    double xmin = -LIMIT, ymin = -LIMIT, xmax = LIMIT, ymax = LIMIT;
    double stepx = (xmax - xmin) / (double)image->width;
    double stepy = (ymax - ymin) / (double)image->height;

    double         y1 = ymin;
    unsigned char *p = image->pixels;

    UNUSED(zx0);
    UNUSED(zy0);
    UNUSED(maxiter);

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE
    ENSURE_NON_EMPTY_IMAGE
    ENSURE_PROPER_PALETTE

    unsigned int x, y;

    for (y = 0; y < image->height; y++) {
        double x1 = xmin;
        for (x = 0; x < image->width; x++) {
            double val = 100.0 + 100.0 * sin(x1 / 4.0 +
                                             2.0 * sin(x1 / 15.0 + y1 / 40.0));
            int    i = (int)val & 255;
            putpixel(&p, palette, i);
            x1 += stepx;
        }
        y1 += stepy;
    }
    return OK;
}

/**
 * Renders a synthetic Julia-like pattern using frequency-modulated sine
 * functions and writes the result to the pixel buffer.
 *
 * The color of each pixel is determined by a combination of its mapped
 * coordinates and the parameters `cx` and `cy`, producing smooth, wave-like
 * color variations. The palette is used to map computed values to RGB colors.
 */
int render_fm_synth_j(const image_t *image, const unsigned char *palette,
                      double cx, double cy, unsigned int maxiter) {
#define LIMIT 100
    double xmin = -LIMIT, ymin = -LIMIT, xmax = LIMIT, ymax = LIMIT;
    double stepx = (xmax - xmin) / (double)image->width;
    double stepy = (ymax - ymin) / (double)image->height;

    double         y1 = ymin;
    unsigned char *p = image->pixels;

    unsigned int x, y;

    UNUSED(maxiter);

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE
    ENSURE_NON_EMPTY_IMAGE
    ENSURE_PROPER_PALETTE

    for (y = 0; y < image->height; y++) {
        double x1 = xmin;
        for (x = 0; x < image->width; x++) {
            double val =
                100.0 + 100.0 * sin(x1 / 4.0 +
                                    2.0 * sin(cx * x1 / 15.0 + cy * y1 / 40.0));
            int i = (int)val & 255;
            putpixel(&p, palette, i);
            x1 += stepx;
        }
        y1 += stepy;
    }
    return OK;
}

/**
 * Renders a concentric circle pattern by coloring each pixel based on the
 * squared distance from the image center modulo 256.
 *
 * The color index for each pixel is determined by (x^2 + y^2) % 256, producing
 * repeating circular bands using the provided palette.
 */
int render_circle_pattern_m(const image_t *image, const unsigned char *palette,
                            double zx0_, double zy0_, unsigned int maxiter) {
    unsigned char *p = image->pixels;

    double xmin = -150;
    double ymin = -150;
    double xmax = 150;
    double ymax = 150;

    unsigned int i, j;
    double       x1, y1;

    UNUSED(zx0_);
    UNUSED(zy0_);
    UNUSED(maxiter);

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE
    ENSURE_NON_EMPTY_IMAGE
    ENSURE_PROPER_PALETTE

    y1 = ymin;
    for (j = 0; j < image->height; j++) {
        x1 = xmin;
        for (i = 0; i < image->width; i++) {
            double x2 = x1 * x1;
            double y2 = y1 * y1;
            int    color = (int)(x2 + y2) % 256;
            putpixel(&p, palette, color);
            x1 += (xmax - xmin) / image->width;
        }
        y1 += (ymax - ymin) / image->height;
    }
    return OK;
}

/**
 * Renders a concentric circle "julia" pattern by coloring each pixel based on
 * the squared distance from the image center modulo 256.
 *
 * The color index for each pixel is determined by (x^2 + y^2) % 256, producing
 * repeating circular bands using the provided palette.
 */
int render_circle_pattern_j(const image_t *image, const unsigned char *palette,
                            double cx, double cy, unsigned int maxiter) {
    unsigned char *p = image->pixels;

    double xmin = -150;
    double ymin = -150;
    double xmax = 150;
    double ymax = 150;

    unsigned int i, j;
    double       x1, y1;

    UNUSED(maxiter);

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE
    ENSURE_NON_EMPTY_IMAGE
    ENSURE_PROPER_PALETTE

    y1 = ymin;
    for (j = 0; j < image->height; j++) {
        x1 = xmin;
        for (i = 0; i < image->width; i++) {
            double x2 = (x1 + cx) * (x1 + cx);
            double y2 = (y1 + cy) * (y1 + cy);
            int    i = (int)(x2 + y2) % 256;
            putpixel(&p, palette, i);
            x1 += (xmax - xmin) / image->width;
        }
        y1 += (ymax - ymin) / image->height;
    }
    return OK;
}

/*
 * Calculates the selected fractal and save it to disk.
 */
void *render_and_save(void *void_parameters) {
    int                    write_result;
    int                    render_result;
    renderer_parameters_t *renderer_parameters = void_parameters;
    image_t                image = image_create(renderer_parameters->width, renderer_parameters->height, RGBA);

    if (image.pixels == NULL) {
        puts("Memory allocation error!");
        return NULL;
    }

    printf("Rendering %s started\n", renderer_parameters->name);

    render_result = renderer_parameters->renderer(
        &image,
        renderer_parameters->palette,
        renderer_parameters->px,
        renderer_parameters->py,
        renderer_parameters->maxiter);

    if (render_result != OK) {
        fprintf(stderr, "Renderer for %s failed with error %d\n",
                renderer_parameters->name, render_result);
        free(image.pixels);
        return NULL;
    }

    write_result = image_export_bmp(renderer_parameters->width,
                                    renderer_parameters->height,
                                    image.pixels,
                                    renderer_parameters->filename, 4);
    if (write_result != 0) {
        fprintf(stderr, "Failed to write %s\n", renderer_parameters->filename);
    }

    free(image.pixels);
    printf("Rendering %s finished\n", renderer_parameters->name);
    return NULL;
}

/**
 * Populate a 256-entry RGB palette with a multi-segment green-centered gradient.
 *
 * The function fills the provided buffer in-place with 256 RGB triplets (3 bytes each),
 * producing segments that transition through green, green-to-yellow, yellow-to-white,
 * white-to-yellow, yellow-to-green, and green-to-black.
 *
 * @param palette Pointer to a buffer large enough for 256 * 3 bytes. If NULL, the
 *                function returns without modifying memory.
 */
void palette_greens(unsigned char *palette) {
    unsigned char *p = palette;
    int            i;

    if (palette == NULL) {
        return;
    }

    /* fill in by black color */
    memset(palette, 0, 256 * 3);

    /* green gradient */
    for (i = 0; i < 32; i++) {
        *p++ = 0;
        *p++ = 4 + i * 6;
        *p++ = 0;
    }

    /* gradient from green to yellow */
    for (i = 0; i < 32; i++) {
        *p++ = 4 + i * 6;
        *p++ = i * 2 < 52 ? 200 + i * 2 : 252;
        *p++ = 0;
    }

    /* gradient from yellow to white */
    for (i = 0; i < 32; i++) {
        *p++ = i * 2 < 52 ? 200 + i * 2 : 252;
        *p++ = 252;
        *p++ = i * 6;
    }

    /* gradient from white to yellow */
    for (i = 0; i < 48; i++) {
        int c = 252 - i * 6;
        if (c < 0) {
            c = 0;
        }
        *p++ = 252;
        *p++ = 252;
        *p++ = c;
    }

    /* gradient from yellow to green */
    for (i = 0; i < 48; i++) {
        int c = 252 - i * 6;
        if (c < 0) {
            c = 0;
        }
        *p++ = c;
        *p++ = 252;
        *p++ = 0;
    }

    /* gradient green to black */
    for (i = 0; i < 48; i++) {
        int c = 252 - i * 6;
        if (c < 0) {
            c = 0;
        }
        *p++ = 0;
        *p++ = c;
        *p++ = 0;
    }
}

/*
 * Renders bunch of test images and writes it to both
 * PPM and BMP files.
 */
int render_all_fractals(void) {
#define WIDTH 512
#define HEIGHT 512
    static unsigned char palette[256 * 3];
    int                  max_threads;
    int                  threads_created = 0;
    pthread_t           *threads;
    int                  i;

    /* NOTE: parameters array must remain valid until all threads complete.
       Do not return from this function until pthread_join completes for all threads. */
    static renderer_parameters_t parameters[] = {
        {"Test pattern #1",    "test_palette.bmp",      render_test_palette_image, palette, WIDTH, HEIGHT, 0.0, 0.0, 1000},
        {"Test pattern #2",    "test_rgba_1.bmp",       render_test_rgb_image,     palette, WIDTH, HEIGHT, 0.0, 0.0, 0},
        {"Test pattern #3",    "test_rgba_2.bmp",       render_test_rgb_image,     palette, WIDTH, HEIGHT, 0.0, 0.0, 255},
        {"Classic Mandelbrot", "mandelbrot.bmp",        render_mandelbrot,         palette, WIDTH, HEIGHT, 0.0, 0.0, 1000},
        {"Classic Julia",      "julia.bmp",             render_julia,              palette, WIDTH, HEIGHT, -0.207190825000000012496, 0.676656624999999999983, 1000},
        {"Mandelbrot z=z^3+c", "mandelbrot_3.bmp",      render_mandelbrot_3,       palette, WIDTH, HEIGHT, 0.0, 0.0, 1000},
        {"Julia z=z^3+c",      "julia_3.bmp",           render_julia_3,            palette, WIDTH, HEIGHT, 0.12890625, -0.796875, 1000},
        {"Mandelbrot z=z^4+c", "mandelbrot_4.bmp",      render_mandelbrot_4,       palette, WIDTH, HEIGHT, 0.0, 0.0, 1000},
        {"Julia z=z^4+c",      "julia_4.bmp",           render_julia_4,            palette, WIDTH, HEIGHT, 0.375, -0.97265625, 1000},
        {"Barnsley M1",        "barnsley_m1.bmp",       render_barnsley_m1,        palette, WIDTH, HEIGHT, 0.0, 0.0, 1000},
        {"Barnsley J1",        "barnsley_j1.bmp",       render_barnsley_j1,        palette, WIDTH, HEIGHT, 0.4, 1.5, 1000},
        {"Barnsley M2",        "barnsley_m2.bmp",       render_barnsley_m2,        palette, WIDTH, HEIGHT, 0.0, 0.0, 1000},
        {"Barnsley J2",        "barnsley_j2.bmp",       render_barnsley_j2,        palette, WIDTH, HEIGHT, 1.109375, 0.421875, 1000},
        {"Barnsley M3",        "barnsley_m3.bmp",       render_barnsley_m3,        palette, WIDTH, HEIGHT, 0.0, 0.0, 1000},
        {"Barnsley J3",        "barnsley_j3.bmp",       render_barnsley_j3,        palette, WIDTH, HEIGHT, -0.09375, 0.453125, 1000},
        {"Magnet M1",          "magnet_m1.bmp",         render_magnet_m1,          palette, WIDTH, HEIGHT, 0.0, 0.0, 1000},
        {"Magnet J1",          "magnet_j1.bmp",         render_magnet_j1,          palette, WIDTH, HEIGHT, 0.484375, -1.5625, 1000},
        {"Magnet M2",          "magnet_m2.bmp",         render_magnet_m2,          palette, WIDTH, HEIGHT, 0.0, 0.0, 1000},
        {"Magnet J2",          "magnet_j2.bmp",         render_magnet_j2,         palette, WIDTH, HEIGHT, 1.0, -1.375, 1000},
        {"Phoenix M",          "phoenix_m.bmp",         render_phoenix_m,         palette, WIDTH, HEIGHT, 0.0, 0.0, 1000},
        {"Phoenix J",          "phoenix_j.bmp",         render_phoenix_j,         palette, WIDTH, HEIGHT, 0.125, 0.65625, 1000},
        {"Lambda M",           "mandelbrot_lambda.bmp", render_mandelbrot_lambda, palette, WIDTH, HEIGHT, 0.5, 0.0, 1000},
        {"Lambda J",           "lambda.bmp",            render_lambda,            palette, WIDTH, HEIGHT, 1.6328125, 1.005859375, 1000},
        {"Manowar M",          "manowar_m.bmp",         render_manowar_m,         palette, WIDTH, HEIGHT, 0.0, 0.0, 1000},
        {"Manowar J",          "manowar_j.bmp",         render_manowar_j,         palette, WIDTH, HEIGHT, 0.0542, -0.045, 1000},
        {"Newton M",           "newton_m.bmp",          render_newton_m,          palette, WIDTH, HEIGHT, 0.0, 0.0, 1000},
        {"Newton J",           "newton_j.bmp",          render_newton_j,          palette, WIDTH, HEIGHT, 0.0, 1.0, 1000},
        {"FM synth M",         "fm_synth_m.bmp",        render_fm_synth_m,        palette, WIDTH, HEIGHT, 0.0, 0.0, 1000},
        {"FM synth J",         "fm_synth_j.bmp",        render_fm_synth_j,        palette, WIDTH, HEIGHT, 0.5, 0.5, 1000},
        {"Circle pattern M",   "circle_pattern_m.bmp",  render_circle_pattern_m,  palette, WIDTH, HEIGHT, 0.0, 0.0, 1000},
        {"Circle pattern J",   "circle_pattern_j.bmp",  render_circle_pattern_j,  palette, WIDTH, HEIGHT, 0.5, 0.5, 1000},
    };

    palette_greens(palette);

    max_threads = sizeof(parameters) / sizeof(renderer_parameters_t);
    threads = (pthread_t *)malloc(max_threads * sizeof(pthread_t));
    if (threads == NULL) {
        fprintf(stderr, "Failed to allocate threads array\n");
        return 1;
    }

    for (i = 0; i < max_threads; i++) {
        int rc = pthread_create(&threads[i], NULL, render_and_save,
                                &parameters[i]);
        if (rc != 0) {
            fprintf(stderr, "Failed to create thread %d (error %d)\n", i, rc);
            threads[i] = 0;
        } else {
            threads_created++;
        }
    }

    printf("%d of %d threads created.\n", threads_created, max_threads);

    /* wait for each thread to complete */
    for (i = 0; i < max_threads; i++) {
        if (threads[i] != 0) {
            int result_code = pthread_join(threads[i], NULL);
            printf("Thread %d has ended with result code %d\n", i, result_code);
        }
    }

    printf("Main program has ended.\n");

    free(threads);
    return 0;
}

int render_blended_images(void) {
    static unsigned char palette[256 * 3];
    int result;

    image_t image1 = image_create(512, 512, RGBA);
    image_t image2 = image_create(512, 512, RGBA);
    image_t image3 = image_create(512, 512, RGBA);
    image_t image4 = image_create(512, 512, RGBA);
    image_t image5 = image_create(512, 512, RGBA);
    image_t image6 = image_create(512, 512, RGBA);

    palette_greens(palette);

    render_test_rgb_image(&image1, palette, 0.0, 0.0, 0);
    render_test_palette_image(&image2, palette, 0.0, 0.0, 255);

    composite_horizontal_interlace(&image1, &image2, &image3);
    composite_vertical_interlace(&image1, &image2, &image4);
    composite_checkberboard_interlace(&image1, &image2, &image5);
    composite_blend(&image1, &image2, &image6);

    result = image_export_bmp(WIDTH, HEIGHT, image1.pixels, "image1.bmp", 4);
    free(image1.pixels);
    if (result != 0) {
        fprintf(stderr, "Image writing error");
        return result;
    }

    result = image_export_bmp(WIDTH, HEIGHT, image2.pixels, "image2.bmp", 4);
    free(image2.pixels);
    if (result != 0) {
        fprintf(stderr, "Image writing error");
        return result;
    }

    result = image_export_bmp(WIDTH, HEIGHT, image3.pixels, "image3.bmp", 4);
    free(image3.pixels);
    if (result != 0) {
        fprintf(stderr, "Image writing error");
        return result;
    }

    result = image_export_bmp(WIDTH, HEIGHT, image4.pixels, "image4.bmp", 4);
    free(image4.pixels);
    if (result != 0) {
        fprintf(stderr, "Image writing error");
        return result;
    }

    result = image_export_bmp(WIDTH, HEIGHT, image5.pixels, "image5.bmp", 4);
    free(image5.pixels);
    if (result != 0) {
        fprintf(stderr, "Image writing error");
        return result;
    }

    result = image_export_bmp(WIDTH, HEIGHT, image6.pixels, "image6.bmp", 4);
    free(image6.pixels);
    if (result != 0) {
        fprintf(stderr, "Image writing error");
        return result;
    }

    printf("Blending demo finished");

    return 0;
}

/**
 * Performs a demo drawing sequence on a 512×512 RGBA image, writes the result to "image1.bmp", and releases the image buffer.
 *
 * The routine creates an image, clears it, draws small colored pixel blocks, a horizontal and a vertical line,
 * a series of straight lines, and a series of anti-aliased lines, then exports the image as a 24-bit BMP and frees memory.
 *
 * @returns 0 on success.
 */
int test_drawing_operations(void) {
#define WIDTH 512
#define HEIGHT 512
    int result;

    image_t image1 = image_create(512, 512, RGBA);

    image_clear(&image1);
    {
        int x, y;
        for (y = 0; y < 2; y++) {
            for (x = 0; x < 2; x++) {
                image_putpixel(&image1, 20 + x, 20 + y, 255, 0, 0, 0);
                image_putpixel(&image1, 40 + x, 20 + y, 0, 255, 0, 0);
                image_putpixel(&image1, 20 + x, 40 + y, 0, 0, 255, 0);
                image_putpixel(&image1, 40 + x, 40 + y, 255, 255, 255, 0);
            }
        }
    }

    image_hline(&image1, 10, 500, 100, 255, 100, 100, 0);
    image_vline(&image1, 10, 110, 500, 100, 100, 255, 0);
    {
        int y;
        for (y = 120; y < 300; y += 20) {
            image_line(&image1, 20, 120, 500, y, 255, 255, 255, 0);
        }
    }
    {
        int y;
        for (y = 320; y < 500; y += 20) {
            image_line_aa(&image1, 20, 320, 500, y, 255, 255, 255, 0);
        }
    }

    result = image_export_bmp(WIDTH, HEIGHT, image1.pixels, "drawing.bmp", image1.bpp);
    free(image1.pixels);

    if (result != 0) {
        fprintf(stderr, "Image writing error");
        return result;
    }

    return 0;
}

int test_filter_operations(void) {
#define WIDTH 512
#define HEIGHT 512
    static unsigned char palette[256 * 3];
    int result;

    palette_greens(palette);

    image_t image1 = image_create(WIDTH, HEIGHT, RGBA);

    if (image1.pixels == NULL) {
        puts("Memory allocation error!");
        return EXIT_FAILURE;
    }

    result = render_mandelbrot(&image1, palette, 0.0, 0.0, 1000);

    if (result != OK) {
        fprintf(stderr, "Renderer for failed with error %d\n", result);
        free(image1.pixels);
        return EXIT_FAILURE;
    }

    result = image_export_bmp(image1.width, image1.height, image1.pixels, "original.bmp", image1.bpp);

    {
        image_t image2 = image_clone(&image1);
        filter_smooth_3x3_block(&image2);
        result = image_export_bmp(image2.width, image2.height, image2.pixels, "filter_smooth_3x3_block.bmp", image2.bpp);
        free(image2.pixels);
        if (result != 0) {
            fprintf(stderr, "Image writing error");
            free(image1.pixels);
            return result;
        }
    }

    {
        image_t image3 = image_clone(&image1);
        filter_smooth_3x3_gauss(&image3);
        result = image_export_bmp(image3.width, image3.height, image3.pixels, "filter_smooth_3x3_gauss.bmp", image3.bpp);
        free(image3.pixels);
        if (result != 0) {
            fprintf(stderr, "Image writing error");
            free(image1.pixels);
            return result;
        }
    }

    {
        image_t image4 = image_clone(&image1);
        filter_sharpen_3x3(&image4);
        result = image_export_bmp(image4.width, image4.height, image4.pixels, "filter_sharpen_3x3.bmp", image4.bpp);
        free(image4.pixels);
        if (result != 0) {
            fprintf(stderr, "Image writing error");
            free(image1.pixels);
            return result;
        }
    }

    {
        image_t image5 = image_clone(&image1);
        filter_edge_detection_3x3_1(&image5);
        result = image_export_bmp(image5.width, image5.height, image5.pixels, "filter_edge_detection_1.bmp", image5.bpp);
        free(image5.pixels);
        if (result != 0) {
            fprintf(stderr, "Image writing error");
            free(image1.pixels);
            return result;
        }
    }

    {
        image_t image6 = image_clone(&image1);
        filter_edge_detection_3x3_2(&image6);
        result = image_export_bmp(image6.width, image6.height, image6.pixels, "filter_edge_detection_2.bmp", image6.bpp);
        free(image6.pixels);
        if (result != 0) {
            fprintf(stderr, "Image writing error");
            free(image1.pixels);
            return result;
        }
    }

    {
        image_t image7 = image_clone(&image1);
        filter_edge_detection_3x3_3(&image7);
        result = image_export_bmp(image7.width, image7.height, image7.pixels, "filter_edge_detection_3.bmp", image7.bpp);
        free(image7.pixels);
        if (result != 0) {
            fprintf(stderr, "Image writing error");
            free(image1.pixels);
            return result;
        }
    }

    {
        image_t image8 = image_clone(&image1);
        filter_horizontal_edge_detection_3x3(&image8);
        result = image_export_bmp(image8.width, image8.height, image8.pixels, "filter_horizontal_edge_detection.bmp", image8.bpp);
        free(image8.pixels);
        if (result != 0) {
            fprintf(stderr, "Image writing error");
            free(image1.pixels);
            return result;
        }
    }

    {
        image_t image9 = image_clone(&image1);
        filter_vertical_edge_detection_3x3(&image9);
        result = image_export_bmp(image9.width, image9.height, image9.pixels, "filter_vertical_edge_detection.bmp", image9.bpp);
        free(image9.pixels);
        if (result != 0) {
            fprintf(stderr, "Image writing error");
            free(image1.pixels);
            return result;
        }
    }

    {
        image_t image10 = image_clone(&image1);
        filter_horizontal_sobel_operator_3x3(&image10);
        result = image_export_bmp(image10.width, image10.height, image10.pixels, "filter_horizontal_sobel_operator.bmp", image10.bpp);
        free(image10.pixels);
        if (result != 0) {
            fprintf(stderr, "Image writing error");
            free(image1.pixels);
            return result;
        }
    }

    {
        image_t image11 = image_clone(&image1);
        filter_vertical_sobel_operator_3x3(&image11);
        result = image_export_bmp(image11.width, image11.height, image11.pixels, "filter_vertical_sobel_operator.bmp", image11.bpp);
        free(image11.pixels);
        if (result != 0) {
            fprintf(stderr, "Image writing error");
            free(image1.pixels);
            return result;
        }
    }
    free(image1.pixels);

    return 0;
}

/* command line options */
typedef struct {
    int render_all_fractals;
    int drawing_operations;
    int image_blending;
    int image_loading;
    int image_filtering;
    int display_help;
    //int verbose;
} Options;

/* Print the command-line syntax and the expected address format. */
static void display_usage(const char *program)
{
    fprintf(stderr,
        "Usage: %s [options] "
        "--drawing-operations-demo  run a demo utilizing all drawing operations\n"
        "--image-filtering-demo     run a demo with all filters\n"
        "--image-blending-demo      run a demo using all image blending modes\n"
        "--image-loading-demo       run a demo that exports and then imports an image\n"
        "--help                     show this help\n",
        program);
}

/* Parse command-line arguments and fill the supplied Options structure.
 * Returns 0 on success or EXIT_FAILURE if an argument is invalid.
 */
int parse_cli_options(int argc, char *argv[], Options *options) {
    static struct option long_options[] = {
        //{"render-all-fractals", no_argument, NULL, 'a'},
        {"drawing-operations-demo", no_argument, NULL, 'd'},
        {"image-filtering-demo", no_argument, NULL, 'f'},
        {"image-blending-demo", no_argument, NULL, 'b'},
        {"image-loading-demo", no_argument, NULL, 'l'},
        //{"verbose", no_argument, NULL, 'v'},
        {"help", no_argument, NULL, 'h'},
        {NULL, 0, NULL, 0}};

    int option;
    while ((option = getopt_long(argc, argv, "adbflvh", long_options, NULL)) != -1) {

        switch (option) {
            case 'h':
                options->display_help = 1;
                break;

            /*
            case 'a':
                options->render_all_fractals = 1;
                break;
            */

            case 'f':
                options->image_filtering = 1;
                break;

            case 'd':
                options->drawing_operations = 1;
                break;

            case 'b':
                options->image_blending = 1;
                break;

            case 'l':
                options->image_loading = 1;
                break;

            /*
            case 'v':
                options->verbose = 1;
                break;
            */

            default:
                puts("Unknown command line option");
                return EXIT_FAILURE;
        }
    }
    return EXIT_SUCCESS;
}

/**
 * Entry point for the program.
 * @returns 0 on successful execution.
 */
#ifndef NO_MAIN
/**
 * Program entry point that executes the specified rendering operations.
 *
 * @returns Exit code produced by the test sequence (e.g., `0` on success).
 */
int main(int argc, char **argv) {
    Options options = {0};

    int result = parse_cli_options(argc, argv, &options);

    if (result != EXIT_SUCCESS) {
        return result;
    }

    if (options.display_help) {
        display_usage(argv[0]);
        return EXIT_SUCCESS;
    }

    if (options.image_blending) {
        puts("Starting image blending demo");
        result = render_blended_images();
        printf("Image blending demo returns %d\n", result);
        if (result != EXIT_SUCCESS) {
            return result;
        }
    }

    if (options.image_filtering) {
        puts("Starting image filtering demo");
        result = test_filter_operations();
        printf("Image filtering demo returns %d\n", result);
        if (result != EXIT_SUCCESS) {
            return result;
        }
    }

    if (options.drawing_operations) {
        puts("Starting drawing operations demo");
        int result = test_drawing_operations();
        printf("Drawing operations demo returns %d\n", result);
        if (result != EXIT_SUCCESS) {
            return result;
        }
    }

    const char *input = "mandelbrot.bmp";
    const char *output = "mandelbrot2.bmp";

    /*
    render_all_fractals();
    image_t image = image_import_bmp(input);

    if (image.pixels == NULL) {
        fprintf(stderr, "Failed to read %s\n", input);
        return EXIT_FAILURE;
    }
    result = image_export_bmp(image.width, image.height, image.pixels, output, image.bpp);
    free(image.pixels);
    if (result != 0) {
        fprintf(stderr, "Failed to write %s\n", output);
        return EXIT_FAILURE;
    }
    */
    /*

    return result;
    */
}
#endif
