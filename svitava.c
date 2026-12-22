#include <math.h>
#include <pthread.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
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
        if (image->bpp != GRAYSCALE && image->bpp != RGB && image->bpp != RGBA) { \
            return INVALID_IMAGE_TYPE;  \
        }                               \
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

    /* the kernel size must be a positive odd number, and the divisor nonzero. */
    if (size <= 0 || size % 2 == 0 || divisor == 0) {
        return;
    }

    tmp = image_clone(image);
    if (tmp.pixels == NULL) {
        return; /* allocation failed */
    }

    for (y = limit; y < (int)tmp.height - limit; y++) {
        for (x = limit; x < (int)tmp.width - limit; x++) {
            int64_t r = 0, g = 0, b = 0;
            int dx, dy;
            int overflow = 0;

            for (dy = -limit; dy <= limit && !overflow; dy++) {
                for (dx = -limit; dx <= limit; dx++) {
                    unsigned char rr, gg, bb, aa;
                    int64_t coeff;
                    int64_t pr, pg, pb;

                    image_getpixel(image, x + dx, y + dy, &rr, &gg, &bb, &aa);

                    /* a byte value multiplied by an int fits in int64_t */
                    coeff = (int64_t)kernel[dy + limit][dx + limit];
                    pr = (int64_t)rr * coeff;
                    pg = (int64_t)gg * coeff;
                    pb = (int64_t)bb * coeff;

                    /* check before adding, so the sums cannot overflow. */
                    if ((pr > 0 && r > INT64_MAX - pr) ||
                        (pr < 0 && r < INT64_MIN - pr) ||
                        (pg > 0 && g > INT64_MAX - pg) ||
                        (pg < 0 && g < INT64_MIN - pg) ||
                        (pb > 0 && b > INT64_MAX - pb) ||
                        (pb < 0 && b < INT64_MIN - pb)) {
                        overflow = 1;
                        break;
                    }

                    r += pr;
                    g += pg;
                    b += pb;
                }
            }

            if (overflow) {
                free(tmp.pixels);
                return; /* leave the original image unchanged */
            }

            /* divide only after all kernel contributions have been summed */
            r /= (int64_t)divisor;
            g /= (int64_t)divisor;
            b /= (int64_t)divisor;

            /* clamp each channel to the valid unsigned-char range. */
            r = (r < 0) ? 0 : (r > 255 ? 255 : r);
            g = (g < 0) ? 0 : (g > 255 ? 255 : g);
            b = (b < 0) ? 0 : (b > 255 ? 255 : b);

            image_putpixel(&tmp, x, y, r, g, b, 255);
        }
    }

    /* copy the completed result back, then release the temporary pixels */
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

