#include "picture.h"
#include "http_codec.h"
#define WUFFS_IMPLEMENTATION
#define WUFFS_CONFIG__STATIC_FUNCTIONS
#define WUFFS_CONFIG__AVOID_CPU_ARCH
#define WUFFS_CONFIG__MODULES
#define WUFFS_CONFIG__MODULE__BASE
#define WUFFS_CONFIG__MODULE__ADLER32
#define WUFFS_CONFIG__MODULE__CRC32
#define WUFFS_CONFIG__MODULE__DEFLATE
#define WUFFS_CONFIG__MODULE__ZLIB
#define WUFFS_CONFIG__MODULE__GZIP
#define WUFFS_CONFIG__MODULE__JPEG
#define WUFFS_CONFIG__MODULE__PNG
#define WUFFS_CONFIG__DST_PIXEL_FORMAT__ENABLE_ALLOWLIST
#define WUFFS_CONFIG__DST_PIXEL_FORMAT__ALLOW_BGRA_NONPREMUL
#include "../../third_party/wuffs/wuffs-v0.4.c"

#define SURFACE_START 0x06000000u
#define SURFACE_BYTES 0x00200000u
#define SCRATCH_START (SURFACE_START + 2 * SURFACE_BYTES)
#define SCRATCH_BYTES 0x00400000u

static int available;
static struct picture *owners[2];

/* Network processing and image decoding run synchronously on the desktop
 * thread. Borrow the image decoder's scratch area, never its live pixels.
 * Keeping the codecs here lets HTTP and PNG share one Wuffs implementation. */
int web_codec_available(void) { return available; }

const char *web_decode(struct web_response *response)
{
    union codec {
        wuffs_gzip__decoder gzip;
        wuffs_zlib__decoder zlib;
        wuffs_deflate__decoder raw;
    };
    _Static_assert(sizeof(union codec) + WEB_DATA_MAX + 1 <= SCRATCH_BYTES, "HTTP decoder arena");
    if (response->coding == WEB_IDENTITY) return NULL;
    if (!available) return "Compressed pages need 104 MiB of guest RAM";
    union codec *codec = (void *)SCRATCH_START;
    uint8_t *output = (uint8_t *)(codec + 1);
    wuffs_base__io_buffer src = wuffs_base__ptr_u8__reader(response->body, response->size, true);
    wuffs_base__io_buffer dst = wuffs_base__ptr_u8__writer(output, WEB_DATA_MAX + 1);
    uint8_t scratch[1];
    wuffs_base__slice_u8 work = wuffs_base__make_slice_u8(scratch, sizeof scratch);
    unsigned members = 0;
    do {
        wuffs_base__status status;
        if (response->coding == WEB_GZIP) {
            if (++members > 16) return "Too many gzip members";
            status = wuffs_gzip__decoder__initialize(&codec->gzip, sizeof(codec->gzip), WUFFS_VERSION, 0);
            if (!status.repr)
                status = wuffs_gzip__decoder__transform_io(&codec->gzip, &dst, &src, work);
        } else if (response->size >= 2 && (response->body[0] & 0x0f) == 8 &&
                   ((response->body[0] << 8) + response->body[1]) % 31 == 0) {
            status = wuffs_zlib__decoder__initialize(&codec->zlib, sizeof(codec->zlib), WUFFS_VERSION, 0);
            if (!status.repr)
                status = wuffs_zlib__decoder__transform_io(&codec->zlib, &dst, &src, work);
        } else {
            /* Some servers send raw DEFLATE instead of a zlib wrapper. Never
             * retry as raw after a zlib checksum or framing failure. */
            status = wuffs_deflate__decoder__initialize(&codec->raw, sizeof(codec->raw), WUFFS_VERSION, 0);
            if (!status.repr)
                status = wuffs_deflate__decoder__transform_io(&codec->raw, &dst, &src, work);
        }
        if (dst.meta.wi > WEB_DATA_MAX) return "Decoded page exceeds the 128 KiB reader limit";
        if (status.repr) return "Invalid, truncated or corrupt compressed response";
    } while (response->coding == WEB_GZIP && src.meta.ri < response->size);
    if (src.meta.ri != response->size) return "Trailing data in compressed response";
    response->size = dst.meta.wi;
    memcpy(response->body, output, response->size);
    response->body[response->size] = 0;
    return NULL;
}

void picture_enable(void) { available = 1; }
void picture_release(struct picture *frame)
{
    for (int i = 0; i < 2; i++) if (owners[i] == frame) owners[i] = NULL;
    frame->pixels = NULL;
    frame->h = frame->w = 0;
}
const char *picture_decode(const unsigned char *data, unsigned size, struct picture *out)
{
    picture_release(out);
    if (!available) return "Image preview needs at least 104 MiB guest RAM";
    int slot = !owners[0] ? 0 : !owners[1] ? 1 : -1;
    if (slot < 0) return "Both image previews are in use";
    wuffs_base__status status;
    unsigned decoder_size;
    wuffs_base__image_decoder *decoder;
    if (size >= 8 && !memcmp(data, "\x89PNG\r\n\x1a\n", 8)) {
        wuffs_png__decoder *png = (void *)SCRATCH_START;
        decoder_size = sizeof(*png);
        status = wuffs_png__decoder__initialize(png, decoder_size, WUFFS_VERSION, 0);
        decoder = wuffs_png__decoder__upcast_as__wuffs_base__image_decoder(png);
    } else if (size >= 3 && data[0] == 255 && data[1] == 216 && data[2] == 255) {
        wuffs_jpeg__decoder *jpeg = (void *)SCRATCH_START;
        decoder_size = sizeof(*jpeg);
        status = wuffs_jpeg__decoder__initialize(jpeg, decoder_size, WUFFS_VERSION, 0);
        decoder = wuffs_jpeg__decoder__upcast_as__wuffs_base__image_decoder(jpeg);
    } else return "Unrecognized PNG or JPEG content";
    if (status.repr) return "Cannot initialize image decoder";
    wuffs_base__io_buffer src = wuffs_base__ptr_u8__reader((uint8_t *)data, size, true);
    wuffs_base__image_config config = wuffs_base__null_image_config();
    if (wuffs_base__image_decoder__decode_image_config(decoder, &config, &src).repr) return "Invalid or unsupported image";
    unsigned w = wuffs_base__pixel_config__width(&config.pixcfg), h = wuffs_base__pixel_config__height(&config.pixcfg);
    if (!w || !h || w > 4096 || h > 4096 || w > SURFACE_BYTES / (4 * h)) return "Image exceeds the 512K-pixel preview limit";
    unsigned scratch = (decoder_size + 15) & ~15u;
    wuffs_base__range_ii_u64 needs = wuffs_base__image_decoder__workbuf_len(decoder);
    if (scratch >= SCRATCH_BYTES || needs.min_incl > SCRATCH_BYTES - scratch) return "Image needs too much decoder memory";
    unsigned worklen = SCRATCH_BYTES - scratch;
    if (needs.max_incl < worklen) worklen = (unsigned)needs.max_incl;
    unsigned *pixels = (unsigned *)(uintptr_t)(SURFACE_START + (unsigned)slot * SURFACE_BYTES);
    wuffs_base__pixel_config pc = wuffs_base__null_pixel_config();
    wuffs_base__pixel_config__set(&pc, WUFFS_BASE__PIXEL_FORMAT__BGRA_NONPREMUL, WUFFS_BASE__PIXEL_SUBSAMPLING__NONE, w, h);
    wuffs_base__pixel_buffer pb = wuffs_base__null_pixel_buffer();
    status = wuffs_base__pixel_buffer__set_from_slice(&pb, &pc, wuffs_base__make_slice_u8((uint8_t *)pixels, w*h*4));
    if (status.repr) return "Invalid image pixel layout";
    memset(pixels, 0, w * h * 4);
    status = wuffs_base__image_decoder__decode_frame(decoder, &pb, &src, WUFFS_BASE__PIXEL_BLEND__SRC,
        wuffs_base__make_slice_u8((uint8_t *)(uintptr_t)(SCRATCH_START + scratch), worklen), NULL);
    if (status.repr) return "Invalid, incomplete or unsupported image";
    for (unsigned i = 0; i < w*h; i++) {
        unsigned p = pixels[i], alpha = p >> 24;
        unsigned r = (p >> 16) & 255, g = (p >> 8) & 255, b = p & 255;
        if (alpha < 255) {
            r = 255 - ((255 - r) * alpha + 127) / 255;
            g = 255 - ((255 - g) * alpha + 127) / 255;
            b = 255 - ((255 - b) * alpha + 127) / 255;
        }
        pixels[i] = (r << 16) | (g << 8) | b;
    }
    out->pixels = pixels;
    out->w = (int)w;
    out->h = (int)h;
    owners[slot] = out;
    return NULL;
}
