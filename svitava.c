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
 * Writes a pixel buffer to a BMP file with 24 bits per pixel (with or without alpha channel).
 *
 * The pixel data is written in bottom-up order, with each pixel's RGB channels
 + reordered as BGR. The function accepts input buffers with 3 bytes per pixel
 * (RGB) or 4 bytes per pixel (RGBA), where the fourth byte is ignored.
 * Returns 0 on success, or -1 on failure.
 *
 * @param width Width of the image in pixels.
 * @param height Height of the image in pixels.
 * @param pixels Pointer to the pixel buffer (bpp bytes per pixel; RGB channels used).
 * @param file_name Name of the output BMP file.
 * @return 0 on success, -1 on invalid arguments, file open failure, or write/close failure.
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



/**
 * Program entry point that executes the specified rendering operations.
 *
 * @returns Exit code produced by the test sequence (e.g., `0` on success).
 */
int main(int argc, char **argv) {
#define WIDTH 512
#define HEIGHT 512
    static unsigned char palette[256 * 3];
    int result;

    palette_greens(palette);
    image_t image = image_create(WIDTH, HEIGHT, RGBA);

    result = render_mandelbrot(&image, palette, 0.0, 0.0, 255);
    if (result != OK) {
        free(image.pixels);
        return EXIT_FAILURE;
    }

    result = image_export_bmp(WIDTH, HEIGHT, image.pixels, "mandelbrot.bmp", 4);
    free(image.pixels);
    if (result != OK) {
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}
