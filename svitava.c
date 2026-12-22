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
        if (image->bpp != GRAYSCALE && image->bpp != RGB && image->bpp != RGBA) { \
            return INVALID_IMAGE_TYPE;  \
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

