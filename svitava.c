#include <math.h>
#include <pthread.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <getopt.h>
#include <limits.h>

/* Image types */
#define GRAYSCALE 1
#define RGB 3
#define RGBA 4

/* Maximum image resolution */
#define MAX_WIDTH 8192
#define MAX_HEIGHT 8192

#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define MIN(a, b) ((a) < (b) ? (a) : (b))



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

/**
 * Calls `image_putpixel_max` when the coordinates fit in an `int`.
 *
 * Coordinates outside the `int` range are ignored, avoiding overflow during
 * conversion. Coordinates within that range are passed to
 * `image_putpixel_max`, which also ignores coordinates outside the image
 * bounds. The return status from `image_putpixel_max` is discarded.
 *
 * @param image Target image.
 * @param x X coordinate of the pixel.
 * @param y Y coordinate of the pixel.
 * @param r Red component candidate.
 * @param g Green component candidate.
 * @param b Blue component candidate.
 * @param a Alpha component to write.
 */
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
int image_hline(image_t *image, int x1, int x2, int y,
                unsigned char r, unsigned char g, unsigned char b,
                unsigned char a) {
    int x;
    int fromX = MIN(x1, x2);
    int toX = MAX(x1, x2);

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE

    if (y < 0 || y >= (int)image->height) {
        return INVALID_COORDINATES;
    }

    /* clip the line to the image's horizontal bounds. */
    if (fromX < 0) {
        fromX = 0;
    }
    if (toX >= (int)image->width) {
        toX = (int)image->width - 1;
    }

    /* the line does not intersect the image. */
    if (fromX > toX) {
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
int image_vline(image_t *image, int x, int y1, int y2,
                unsigned char r, unsigned char g, unsigned char b,
                unsigned char a) {
    int y;
    int fromY = MIN(y1, y2);
    int toY = MAX(y1, y2);

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE

    if (x < 0 || x >= (int)image->width) {
        return INVALID_COORDINATES;
    }

    /* clip the line to the image's vertical bounds. */
    if (fromY < 0) {
        fromY = 0;
    }
    if (toY >= (int)image->height) {
        toY = (int)image->height - 1;
    }

    /* the line does not intersect the image. */
    if (fromY > toY) {
        return INVALID_COORDINATES;
    }

    for (y = fromY; y <= toY; y++) {
        /* all checks were performed previously */
        image_putpixel_fast(image, x, y, r, g, b, a);
    }

    return OK;
}

/*
 * Clips a line segment to the image's pixel bounds.
 *
 * See https://en.wikipedia.org/wiki/Liang%E2%80%93Barsky_algorithm
 *
 * Returns 1 if any part of the segment intersects the image, updating
 * (x1, y1) and (x2, y2) to the clipped endpoints. Returns 0 if the
 * segment lies entirely outside the image.
 */
static int clip_line_to_image(const image_t *image,
                              int *x1, int *y1, int *x2, int *y2) {
    /* Use floating-point endpoints while computing the clipped segment. */
    long double ax = *x1, ay = *y1;
    long double bx = *x2, by = *y2;
    long double dx = bx - ax, dy = by - ay;

    /* t0 and t1 delimit the part of the segment inside the image. */
    long double t0 = 0.0L, t1 = 1.0L;

    /* Define the four image-boundary constraints: left, right, top, bottom. */
    long double p[4] = {-dx, dx, -dy, dy};
    long double q[4] = {
        ax,
        (long double)image->width - 1.0L - ax,
        ay,
        (long double)image->height - 1.0L - ay
    };

    /* Narrow the segment to satisfy each boundary constraint. */
    for (int i = 0; i < 4; ++i) {
        /* A parallel segment is outside if it fails this boundary. */
        if (p[i] == 0.0L) {
            if (q[i] < 0.0L) return 0;
            continue;
        }

        /* Find where the segment crosses the current boundary. */
        long double t = q[i] / p[i];

        /* Update the entering or leaving parameter; reject if disjoint. */
        if (p[i] < 0.0L) {
            if (t > t1) return 0;
            if (t > t0) t0 = t;
        } else {
            if (t < t0) return 0;
            if (t < t1) t1 = t;
        }
    }

    /* Convert the clipped endpoints back to integer pixel coordinates. */
    *x1 = (int)llroundl(ax + t0 * dx);
    *y1 = (int)llroundl(ay + t0 * dy);
    *x2 = (int)llroundl(ax + t1 * dx);
    *y2 = (int)llroundl(ay + t1 * dy);

    /* Keep rounded endpoints within the valid pixel bounds. */
    if (*x1 < 0) *x1 = 0;
    if (*x1 >= (int)image->width) *x1 = (int)image->width - 1;
    if (*y1 < 0) *y1 = 0;
    if (*y1 >= (int)image->height) *y1 = (int)image->height - 1;
    if (*x2 < 0) *x2 = 0;
    if (*x2 >= (int)image->width) *x2 = (int)image->width - 1;
    if (*y2 < 0) *y2 = 0;
    if (*y2 >= (int)image->height) *y2 = (int)image->height - 1;

    return 1;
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
    int sx = x1 < x2 ? 1 : -1;
    int sy = y1 < y2 ? 1 : -1;

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE

    /* Check if line is totally outside of the image */
    /* If it's partially inside, update coordinates accordingly */
    if (!clip_line_to_image(image, &x1, &y1, &x2, &y2)) {
        return INVALID_COORDINATES;
    }

    long long dx = llabs((long long)x2 - x1);
    long long dy = llabs((long long)y2 - y1);
    long long err = (dx > dy ? dx : -dy) / 2, e2;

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
 * Draws a horizontal line using maximum-channel blending.
 *
 * The line includes both endpoints, regardless of their order. Its x range
 * is clipped to the image bounds. Returns INVALID_COORDINATES if y is outside
 * the image or if the line does not intersect the image; otherwise returns OK.
 *
 * @param image Target image to draw into.
 * @param x1 One end x coordinate of the line.
 * @param x2 Other end x coordinate of the line.
 * @param y Y coordinate of the line.
 * @param r Red component candidate.
 * @param g Green component candidate.
 * @param b Blue component candidate.
 * @param a Alpha component to write.
 *
 * @returns INVALID_COORDINATES when the line is outside the image;
 *          NULL_IMAGE_POINTER when the input image is NULL
 *          NULL_PIXELS_POINTER when pixels are not allocated,
 *          OK otherwise.
 */
int image_hline_aa(image_t *image, int x1, int x2, int y,
                   unsigned char r, unsigned char g, unsigned char b,
                   unsigned char a) {
    long long fromX = x1 < x2 ? x1 : x2;
    long long toX = x1 > x2 ? x1 : x2;
    long long x;

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE

    if (y < 0 || y >= (int)image->height) {
        return INVALID_COORDINATES;
    }

    /* clip the line to the image's horizontal bounds. */
    if (fromX < 0) {
        fromX = 0;
    }
    if (toX >= (long long)image->width) {
        toX = (long long)image->width - 1;
    }

    /* the line does not intersect the image. */
    if (fromX > toX) {
        return INVALID_COORDINATES;
    }

    for (x = fromX; x <= toX; x++) {
        /* all checks were performed previously */
        image_putpixel_max_wide(image, x, y, r, g, b, a);
    }

    return OK;
}

/**
 * Draws a vertical line using maximum-channel blending.
 *
 * The line includes both endpoints, regardless of their order. Its y range
 * is clipped to the image bounds. Returns INVALID_COORDINATES if x is outside
 * the image or if the line does not intersect the image; otherwise returns OK.
 *
 * @param image Target image to draw into.
 * @param x X coordinate of the line.
 * @param y1 One end y coordinate of the line.
 * @param y2 Other end y coordinate of the line.
 * @param r Red component candidate.
 * @param g Green component candidate.
 * @param b Blue component candidate.
 * @param a Alpha component to write.
 *
 * @returns NULL_IMAGE_POINTER when the input image is NULL
 *          NULL_PIXELS_POINTER when pixels are not allocated,
 *          INVALID_COORDINATES when the line is outside the image;
 *          OK otherwise.
 */
int image_vline_aa(image_t *image, int x, int y1, int y2,
                   unsigned char r, unsigned char g, unsigned char b,
                   unsigned char a) {
    long long fromY = y1 < y2 ? y1 : y2;
    long long toY = y1 > y2 ? y1 : y2;
    long long y;

    /* Only properly-created images are accepted */
    ENSURE_PROPER_IMAGE_STRUCTURE

    if (x < 0 || x >= (int)image->width) {
        return INVALID_COORDINATES;
    }

    /* clip the line to the image's vertical bounds. */
    if (fromY < 0) {
        fromY = 0;
    }
    if (toY >= (long long)image->height) {
        toY = (long long)image->height - 1;
    }

    /* the line does not intersect the image. */
    if (fromY > toY) {
        return INVALID_COORDINATES;
    }

    for (y = fromY; y <= toY; y++) {
        /* all checks were performed previously */
        image_putpixel_max_wide(image, x, y, r, g, b, a);
    }

    return OK;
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
        return image_vline_aa(image, x1, y1, y2, r, g, b, a);
    }

    /* strict horizontal line does not have to be anti-aliased */
    if (y1 == y2) {
        return image_hline_aa(image, x1, x2, y1, r, g, b, a);
    }

    /* Check if line is totally outside of the image */
    /* If it's partially inside, update coordinates accordingly */
    if (!clip_line_to_image(image, &x1, &y1, &x2, &y2)) {
        return INVALID_COORDINATES;
    }

    long long dx = (long long)x2 - x1;
    long long dy = (long long)y2 - y1;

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

