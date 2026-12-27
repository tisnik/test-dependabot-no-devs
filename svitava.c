#include <getopt.h>
#include <limits.h>
#include <math.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Image types */
#define GRAYSCALE 1
#define RGB 3
#define RGBA 4

/* Maximum image resolution */
#define MAX_WIDTH 8192
#define MAX_HEIGHT 8192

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


/* Helper macros */
#define ENSURE_PROPER_IMAGE_STRUCTURE                                             \
    do {                                                                          \
        if (image == NULL) {                                                      \
            return NULL_IMAGE_POINTER;                                            \
        }                                                                         \
        if (image->pixels == NULL) {                                              \
            return NULL_PIXELS_POINTER;                                           \
        }                                                                         \
        if (image->bpp != GRAYSCALE && image->bpp != RGB && image->bpp != RGBA) { \
            return INVALID_IMAGE_TYPE;                                            \
        }                                                                         \
    } while (0);

#define ENSURE_IMAGE_TYPE_RGBA         \
    do {                               \
        if (image->bpp != RGBA) {      \
            return INVALID_IMAGE_TYPE; \
        }                              \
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
void composite_checkerboard_interlace(const image_t *src1, const image_t *src2, image_t *dest) {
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
 * pixel, with the fourth byte ignored. Returns 0 on success, or -1 if the file
 * cannot be opened.
 *
 * @param width Width of the image in pixels.
 * @param height Height of the image in pixels.
 * @param pixels Pointer to the pixel buffer (3 or 4 bytes per pixel, only RGB used).
 * @param file_name Name of the output BMP file.
 * @return 0 on success, -1 on failure to open the file or write into it.
 */
int image_export_bmp(unsigned int width, unsigned int height, unsigned char *pixels,
                     const char *file_name, int bpp) {
    /* clang-format off */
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
    /* clang-format on */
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
    ENSURE_IMAGE_TYPE_RGBA
    ENSURE_NON_EMPTY_IMAGE
    ENSURE_PROPER_PALETTE

    p = image->pixels;

    div_x = image->width / 256;
    div_y = image->height / 256;

    /* avoid dividing by zero for smaller images */
    if (image->width < 256) {
        div_x = 1;
    }
    if (image->height < 256) {
        div_y = 1;
    }

    for (j = 0; j < image->height; j++) {
        for (i = 0; i < image->width; i++) {
            *p++ = i / div_x;
            *p++ = green;
            *p++ = j / div_y;
            *p++ = 0xff; /* alpha */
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
    ENSURE_IMAGE_TYPE_RGBA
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


int render_blended_images(void) {
#define WIDTH 512
#define HEIGHT 512
    static unsigned char palette[256 * 3];
    int                  result;

    /* prepare source images */
    image_t source_image_1 = image_create(WIDTH, HEIGHT, RGBA);
    image_t source_image_2 = image_create(WIDTH, HEIGHT, RGBA);
    image_t source_image_3 = image_create(WIDTH, HEIGHT, RGBA);

    palette_greens(palette);

    /* fill-in source images */
    image_clear(&source_image_1);
    render_test_rgb_image(&source_image_2, palette, 0.0, 0.0, 0);
    render_test_palette_image(&source_image_3, palette, 0.0, 0.0, 255);

    /* store all source images for investigating results */
    result = image_export_bmp(WIDTH, HEIGHT, source_image_1.pixels, "source_1.bmp", 4);
    if (result != 0) {
        fprintf(stderr, "Image writing error");
        free(source_image_1.pixels);
        free(source_image_2.pixels);
        free(source_image_3.pixels);
        return result;
    }

    result = image_export_bmp(WIDTH, HEIGHT, source_image_2.pixels, "source_2.bmp", 4);
    if (result != 0) {
        fprintf(stderr, "Image writing error");
        free(source_image_1.pixels);
        free(source_image_2.pixels);
        free(source_image_3.pixels);
        return result;
    }

    result = image_export_bmp(WIDTH, HEIGHT, source_image_3.pixels, "source_3.bmp", 4);
    if (result != 0) {
        fprintf(stderr, "Image writing error");
        free(source_image_1.pixels);
        free(source_image_2.pixels);
        free(source_image_3.pixels);
        return result;
    }

    /* composition operations */

    {
        image_t destination = image_create(WIDTH, HEIGHT, RGBA);
        composite_horizontal_interlace(&source_image_1, &source_image_2, &destination);
        result = image_export_bmp(WIDTH, HEIGHT, destination.pixels, "horizontal_interlace_1_2.bmp", 4);
        free(destination.pixels);
        if (result != 0) {
            fprintf(stderr, "Image writing error");
            free(source_image_1.pixels);
            free(source_image_2.pixels);
            free(source_image_3.pixels);
            return result;
        }
    }

    {
        image_t destination = image_create(WIDTH, HEIGHT, RGBA);
        composite_vertical_interlace(&source_image_1, &source_image_2, &destination);
        result = image_export_bmp(WIDTH, HEIGHT, destination.pixels, "vertical_interlace_1_2.bmp", 4);
        free(destination.pixels);
        if (result != 0) {
            fprintf(stderr, "Image writing error");
            free(source_image_1.pixels);
            free(source_image_2.pixels);
            free(source_image_3.pixels);
            return result;
        }
    }

    {
        image_t destination = image_create(WIDTH, HEIGHT, RGBA);
        composite_checkerboard_interlace(&source_image_1, &source_image_2, &destination);
        result = image_export_bmp(WIDTH, HEIGHT, destination.pixels, "checkerboard_interlace_1_2.bmp", 4);
        free(destination.pixels);
        if (result != 0) {
            fprintf(stderr, "Image writing error");
            free(source_image_1.pixels);
            free(source_image_2.pixels);
            free(source_image_3.pixels);
            return result;
        }
    }

    {
        image_t destination = image_create(WIDTH, HEIGHT, RGBA);
        composite_blend(&source_image_1, &source_image_2, &destination);
        result = image_export_bmp(WIDTH, HEIGHT, destination.pixels, "blend_1_2.bmp", 4);
        free(destination.pixels);
        if (result != 0) {
            fprintf(stderr, "Image writing error");
            free(source_image_1.pixels);
            free(source_image_2.pixels);
            free(source_image_3.pixels);
            return result;
        }
    }

    {
        image_t destination = image_create(WIDTH, HEIGHT, RGBA);
        composite_horizontal_interlace(&source_image_2, &source_image_3, &destination);
        result = image_export_bmp(WIDTH, HEIGHT, destination.pixels, "horizontal_interlace_2_3.bmp", 4);
        free(destination.pixels);
        if (result != 0) {
            fprintf(stderr, "Image writing error");
            free(source_image_1.pixels);
            free(source_image_2.pixels);
            free(source_image_3.pixels);
            return result;
        }
    }

    {
        image_t destination = image_create(WIDTH, HEIGHT, RGBA);
        composite_vertical_interlace(&source_image_2, &source_image_3, &destination);
        result = image_export_bmp(WIDTH, HEIGHT, destination.pixels, "vertical_interlace_2_3.bmp", 4);
        free(destination.pixels);
        if (result != 0) {
            fprintf(stderr, "Image writing error");
            free(source_image_1.pixels);
            free(source_image_2.pixels);
            free(source_image_3.pixels);
            return result;
        }
    }

    {
        image_t destination = image_create(WIDTH, HEIGHT, RGBA);
        composite_checkerboard_interlace(&source_image_2, &source_image_3, &destination);
        result = image_export_bmp(WIDTH, HEIGHT, destination.pixels, "checkerboard_interlace_2_3.bmp", 4);
        free(destination.pixels);
        if (result != 0) {
            fprintf(stderr, "Image writing error");
            free(source_image_1.pixels);
            free(source_image_2.pixels);
            free(source_image_3.pixels);
            return result;
        }
    }

    {
        image_t destination = image_create(WIDTH, HEIGHT, RGBA);
        composite_blend(&source_image_2, &source_image_3, &destination);
        result = image_export_bmp(WIDTH, HEIGHT, destination.pixels, "blend_2_3.bmp", 4);
        free(destination.pixels);
        if (result != 0) {
            fprintf(stderr, "Image writing error");
            free(source_image_1.pixels);
            free(source_image_2.pixels);
            free(source_image_3.pixels);
            return result;
        }
    }

    free(source_image_1.pixels);
    free(source_image_2.pixels);
    free(source_image_3.pixels);

    printf("Blending demo finished");

    return 0;
}



int main(int argc, char **argv) {
    int result;

    puts("Starting image blending demo");
    result = render_blended_images();
    printf("Image blending demo returns %d\n", result);
    return result;
}
