/*
 * Fast in-memory native helper for White Eternity WEPK asset packer.
 * Compiled automatically on demand into /tmp by wepk_format.py inside `nix develop`.
 * Links directly against libxxhash, libwebp, libzstd, libvorbisfile, libopusenc.
 */
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <xxhash.h>
#include <webp/encode.h>
#include <zstd.h>

/* ---- libvorbisfile stable C ABI ---- */
typedef struct {
    size_t (*read_func)(void *ptr, size_t size, size_t nmemb, void *datasource);
    int    (*seek_func)(void *datasource, int64_t offset, int whence);
    int    (*close_func)(void *datasource);
    long   (*tell_func)(void *datasource);
} ov_callbacks;

typedef struct {
    int  version;
    int  channels;
    long rate;
    long bitrate_upper;
    long bitrate_nominal;
    long bitrate_lower;
    long bitrate_window;
    void *codec_setup;
} vorbis_info;

extern int ov_open_callbacks(void *datasource, void *vf, const char *initial, long ibytes, ov_callbacks cb);
extern vorbis_info *ov_info(void *vf, int link);
extern long ov_read_float(void *vf, float ***pcm_channels, int samples, int *bitstream);
extern int ov_clear(void *vf);

/* ---- libopusenc stable C ABI ---- */
typedef struct OggOpusEnc OggOpusEnc;
typedef struct OggOpusComments OggOpusComments;

typedef int (*ope_write_func)(void *user_data, const unsigned char *ptr, int32_t len);
typedef int (*ope_close_func)(void *user_data);

typedef struct {
    ope_write_func write;
    ope_close_func close;
} OpusEncCallbacks;

#define OPUS_APPLICATION_AUDIO        2049
#define OPUS_SET_APPLICATION_REQUEST  4000
#define OPUS_SET_BITRATE_REQUEST      4002
#define OPUS_SET_VBR_REQUEST          4006
#define OPUS_SET_COMPLEXITY_REQUEST   4010

extern OggOpusComments *ope_comments_create(void);
extern void ope_comments_destroy(OggOpusComments *comments);
extern OggOpusEnc *ope_encoder_create_callbacks(const OpusEncCallbacks *callbacks, void *user_data,
    OggOpusComments *comments, int32_t rate, int channels, int family, int *error);
extern int ope_encoder_ctl(OggOpusEnc *enc, int request, ...);
extern int ope_encoder_write_float(OggOpusEnc *enc, const float *pcm, int samples_per_channel);
extern int ope_encoder_write(OggOpusEnc *enc, const int16_t *pcm, int samples_per_channel);
extern int ope_encoder_drain(OggOpusEnc *enc);
extern void ope_encoder_destroy(OggOpusEnc *enc);

/* ---- Memory growable buffer ---- */
typedef struct {
    uint8_t *data;
    size_t   size;
    size_t   cap;
    int      oom;
} MemOut;

static int mem_out_append(MemOut *m, const void *src, size_t n) {
    if (m->oom) return 1;
    if (m->size + n > m->cap) {
        size_t ncap = m->cap ? m->cap * 2 : 16384;
        while (ncap < m->size + n) ncap *= 2;
        uint8_t *p = (uint8_t *)realloc(m->data, ncap);
        if (!p) { m->oom = 1; return 1; }
        m->data = p;
        m->cap = ncap;
    }
    memcpy(m->data + m->size, src, n);
    m->size += n;
    return 0;
}

static int ope_mem_write(void *ud, const unsigned char *ptr, int32_t len) {
    if (len <= 0) return 0;
    return mem_out_append((MemOut *)ud, ptr, (size_t)len);
}
static int ope_mem_close(void *ud) { (void)ud; return 0; }

/* ---- Memory reader for libvorbisfile ---- */
typedef struct {
    const uint8_t *data;
    size_t size;
    size_t pos;
} MemIn;

static size_t ov_mem_read(void *ptr, size_t size, size_t nmemb, void *ds) {
    MemIn *m = (MemIn *)ds;
    size_t avail = m->size - m->pos;
    size_t want = size * nmemb;
    if (want > avail) want = avail;
    size_t items = size ? (want / size) : 0;
    size_t bytes = items * size;
    if (bytes > 0) {
        memcpy(ptr, m->data + m->pos, bytes);
        m->pos += bytes;
    }
    return items;
}
static int ov_mem_seek(void *ds, int64_t offset, int whence) {
    MemIn *m = (MemIn *)ds;
    int64_t np = 0;
    if (whence == SEEK_SET) np = offset;
    else if (whence == SEEK_CUR) np = (int64_t)m->pos + offset;
    else if (whence == SEEK_END) np = (int64_t)m->size + offset;
    else return -1;
    if (np < 0 || (size_t)np > m->size) return -1;
    m->pos = (size_t)np;
    return 0;
}
static int ov_mem_close(void *ds) { (void)ds; return 0; }
static long ov_mem_tell(void *ds) { return (long)((MemIn *)ds)->pos; }

/* ---- Public exported C API ---- */

uint64_t wepk_xxh3_64(const void *data, size_t len) {
    return XXH3_64bits(data, len);
}

void wepk_free(void *ptr) {
    free(ptr);
}

int wepk_encode_webp_bgr(
    const uint8_t *pixels,
    int w,
    int h,
    int is_rgba,
    int lossless,
    float quality,
    int method,
    int sharp_yuv,
    int alpha_q,
    uint8_t **out_buf,
    size_t *out_len
) {
    WebPConfig cfg;
    if (!WebPConfigInit(&cfg)) return -1;
    if (lossless) {
        if (!WebPConfigLosslessPreset(&cfg, method)) return -2;
        cfg.lossless = 1;
        cfg.exact = 1;
    } else {
        cfg.lossless = 0;
        cfg.quality = quality;
        cfg.method = method;
        cfg.use_sharp_yuv = sharp_yuv ? 1 : 0;
        cfg.alpha_quality = alpha_q;
        cfg.alpha_compression = 1;
        cfg.alpha_filtering = 1;
    }
    if (!WebPValidateConfig(&cfg)) return -3;

    WebPPicture pic;
    if (!WebPPictureInit(&pic)) return -4;
    pic.width = w;
    pic.height = h;
    pic.use_argb = 1;

    int ok = is_rgba
        ? WebPPictureImportBGRA(&pic, pixels, w * 4)
        : WebPPictureImportBGR(&pic, pixels, w * 3);
    if (!ok) {
        WebPPictureFree(&pic);
        return -5;
    }

    WebPMemoryWriter writer;
    WebPMemoryWriterInit(&writer);
    pic.writer = WebPMemoryWrite;
    pic.custom_ptr = &writer;

    ok = WebPEncode(&cfg, &pic);
    WebPPictureFree(&pic);
    if (!ok) {
        WebPMemoryWriterClear(&writer);
        return -6;
    }

    uint8_t *res = (uint8_t *)malloc(writer.size);
    if (!res) {
        WebPMemoryWriterClear(&writer);
        return -7;
    }
    memcpy(res, writer.mem, writer.size);
    *out_buf = res;
    *out_len = writer.size;
    WebPMemoryWriterClear(&writer);
    return 0;
}

int wepk_compress_zstd(const uint8_t *data, size_t len, int level, uint8_t **out_buf, size_t *out_len) {
    size_t bound = ZSTD_compressBound(len);
    uint8_t *dst = (uint8_t *)malloc(bound);
    if (!dst) return -1;
    size_t csz = ZSTD_compress(dst, bound, data, len, level);
    if (ZSTD_isError(csz)) {
        free(dst);
        return -2;
    }
    *out_buf = dst;
    *out_len = csz;
    return 0;
}

int wepk_decompress_zstd(const uint8_t *data, size_t len, uint8_t *out_buf, size_t out_cap) {
    size_t r = ZSTD_decompress(out_buf, out_cap, data, len);
    if (ZSTD_isError(r)) return -1;
    return (int)r;
}

int wepk_transcode_ogg_vorbis_to_opus(
    const uint8_t *ogg_data,
    size_t ogg_len,
    int bitrate,
    int complexity,
    uint8_t **out_buf,
    size_t *out_len
) {
    uint64_t vf_storage[512];
    memset(vf_storage, 0, sizeof(vf_storage));

    MemIn min = { ogg_data, ogg_len, 0 };
    ov_callbacks vcb = { ov_mem_read, ov_mem_seek, ov_mem_close, ov_mem_tell };
    if (ov_open_callbacks(&min, vf_storage, NULL, 0, vcb) != 0) {
        return -1;
    }

    vorbis_info *vi = ov_info(vf_storage, -1);
    if (!vi || vi->channels < 1 || vi->channels > 2 || vi->rate <= 0) {
        ov_clear(vf_storage);
        return -2;
    }
    int channels = vi->channels;
    int32_t rate = (int32_t)vi->rate;

    OggOpusComments *comments = ope_comments_create();
    if (!comments) {
        ov_clear(vf_storage);
        return -3;
    }

    MemOut mout = { NULL, 0, 0, 0 };
    OpusEncCallbacks ocb = { ope_mem_write, ope_mem_close };
    int err = 0;
    OggOpusEnc *enc = ope_encoder_create_callbacks(&ocb, &mout, comments, rate, channels, 0, &err);
    ope_comments_destroy(comments);
    if (!enc || err != 0) {
        free(mout.data);
        ov_clear(vf_storage);
        return -4;
    }

    ope_encoder_ctl(enc, OPUS_SET_APPLICATION_REQUEST, OPUS_APPLICATION_AUDIO);
    ope_encoder_ctl(enc, OPUS_SET_BITRATE_REQUEST, (int32_t)bitrate);
    ope_encoder_ctl(enc, OPUS_SET_VBR_REQUEST, 1);
    ope_encoder_ctl(enc, OPUS_SET_COMPLEXITY_REQUEST, (int32_t)complexity);

    float interleaved[4096 * 2];
    int bitstream = 0;
    for (;;) {
        float **pcm = NULL;
        long n = ov_read_float(vf_storage, &pcm, 4096, &bitstream);
        if (n == 0) break;
        if (n < 0) continue;
        if (channels == 1) {
            memcpy(interleaved, pcm[0], (size_t)n * sizeof(float));
        } else {
            for (long i = 0; i < n; ++i) {
                interleaved[i * 2]     = pcm[0][i];
                interleaved[i * 2 + 1] = pcm[1][i];
            }
        }
        if (ope_encoder_write_float(enc, interleaved, (int)n) != 0) {
            ope_encoder_destroy(enc);
            free(mout.data);
            ov_clear(vf_storage);
            return -5;
        }
    }

    int drain_err = ope_encoder_drain(enc);
    ope_encoder_destroy(enc);
    ov_clear(vf_storage);

    if (drain_err != 0 || mout.oom || mout.size == 0) {
        free(mout.data);
        return -6;
    }
    *out_buf = mout.data;
    *out_len = mout.size;
    return 0;
}

int wepk_transcode_pcm16_to_opus(
    const int16_t *pcm,
    int nsamples,
    int sample_rate,
    int channels,
    int bitrate,
    int complexity,
    uint8_t **out_buf,
    size_t *out_len
) {
    OggOpusComments *comments = ope_comments_create();
    if (!comments) return -1;
    MemOut mout = { NULL, 0, 0, 0 };
    OpusEncCallbacks ocb = { ope_mem_write, ope_mem_close };
    int err = 0;
    OggOpusEnc *enc = ope_encoder_create_callbacks(&ocb, &mout, comments, sample_rate, channels, 0, &err);
    ope_comments_destroy(comments);
    if (!enc || err != 0) {
        free(mout.data);
        return -2;
    }
    ope_encoder_ctl(enc, OPUS_SET_APPLICATION_REQUEST, OPUS_APPLICATION_AUDIO);
    ope_encoder_ctl(enc, OPUS_SET_BITRATE_REQUEST, (int32_t)bitrate);
    ope_encoder_ctl(enc, OPUS_SET_VBR_REQUEST, 1);
    ope_encoder_ctl(enc, OPUS_SET_COMPLEXITY_REQUEST, (int32_t)complexity);

    int pos = 0;
    while (pos < nsamples) {
        int chunk = nsamples - pos;
        if (chunk > 4096) chunk = 4096;
        if (ope_encoder_write(enc, pcm + (size_t)pos * (size_t)channels, chunk) != 0) {
            ope_encoder_destroy(enc);
            free(mout.data);
            return -3;
        }
        pos += chunk;
    }
    int drain_err = ope_encoder_drain(enc);
    ope_encoder_destroy(enc);
    if (drain_err != 0 || mout.oom || mout.size == 0) {
        free(mout.data);
        return -4;
    }
    *out_buf = mout.data;
    *out_len = mout.size;
    return 0;
}
