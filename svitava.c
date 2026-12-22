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

