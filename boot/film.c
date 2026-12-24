/* SPDX-License-Identifier: GPL-2.0-or-later
 * Films, decoded by FFmpeg. On the Switch the console's own decoder does it (NVDEC, by FFmpeg's nvtegra), and the part of
 * the video card that converts pictures (VIC) puts each one in rows. How to ask for both, and the memory they need, follow
 * src/runtime_videodec.c of OlympusPort, by KaueSantosOFC; the sizes of the pictures and their time, core/libraries/avplayer
 * of shadPS4.
 *
 * One thread reads, decodes and keeps a few pictures ahead. The packets of the sound are not always near the ones of the
 * pictures of the same time, so the ones of the pictures wait in a line of their own. */
#ifdef FILMS
#include "film.h"
#include "boot.h"
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/hwcontext.h>
#include <libavutil/pixdesc.h>
#include <libswresample/swresample.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { PICTURES = 6, PACKETS = 240, RATE = 48000, SOUND = RATE * 2, FILE_PART = 256 << 10 }; /* SOUND: two seconds */
typedef struct {
    AVFrame *frame; /* its memory is here, from the first picture on */
    uint64_t time, at;
} Kept;
struct Film {
    FILE *file;
    AVFormatContext *format;
    AVCodecContext *pictures, *sound;
    SwrContext *convert;
    AVBufferRef *device;
    AVFrame *decoded;
    AVPacket *packet;
    int picture_stream, sound_stream;
    int64_t begins; /* microseconds: the time of the file at its start */
    FilmInfo info;
    pthread_t thread;
    /* Only of its thread */
    AVPacket *line[PACKETS];
    unsigned line_first, line_count;
    uint64_t turn;  /* milliseconds of the times that it was all played before */
    bool read_all, drained, told_format;
    float *part;    /* the sound of a packet, in our format */
    int part_room;
    /* Of everyone, with the lock */
    pthread_mutex_t lock;
    pthread_cond_t changed;
    Kept kept[PICTURES];
    unsigned first, count;
    bool closing, loop, ended;
    FilmStats stats;
    uint64_t started;            /* ns, 0: not yet */
    float *heard;                /* a ring: the sample s is in s % SOUND */
    uint64_t sound_from, sound_to; /* the samples that are there, since the start */
    uint64_t sound_next;         /* the one to be heard next */
    bool sounding;
};

static uint64_t now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000 + (uint64_t)t.tv_nsec;
}
static const char *why(int error) {
    static _Thread_local char text[AV_ERROR_MAX_STRING_SIZE];
    av_strerror(error, text, sizeof text);
    return text;
}

/* ---- The file ---- */
/* Not by FFmpeg's own names: it takes the "sdmc" of a path of the Switch for a protocol */
static int read_file(void *film, uint8_t *to, int size) {
    const size_t got = fread(to, 1, (size_t)size, ((Film *)film)->file);
    return got ? (int)got : AVERROR_EOF;
}
static int64_t seek_file(void *film, int64_t to, int whence) {
    FILE *file = ((Film *)film)->file;
    if (whence & AVSEEK_SIZE) {
        const off_t here = ftello(file);
        if (here < 0 || fseeko(file, 0, SEEK_END)) return -1;
        const off_t size = ftello(file);
        return fseeko(file, here, SEEK_SET) ? -1 : size;
    }
    return fseeko(file, (off_t)to, whence & ~AVSEEK_FORCE) ? -1 : ftello(file);
}

/* ---- Pictures ---- */
static enum AVPixelFormat choose(AVCodecContext *c, const enum AVPixelFormat *formats) {
    const enum AVPixelFormat *f = formats;
#ifdef __SWITCH__
    for (; *f != AV_PIX_FMT_NONE; ++f) if (*f == AV_PIX_FMT_NVTEGRA && c->hw_device_ctx) return *f;
    printf("filme: o decodificador do console não aceita este filme; vai pelo processador\n");
#else
    (void)c;
#endif
    for (f = formats; *f != AV_PIX_FMT_NONE; ++f) {
        const AVPixFmtDescriptor *d = av_pix_fmt_desc_get(*f);
        if (d && !(d->flags & AV_PIX_FMT_FLAG_HWACCEL)) return *f;
    }
    return AV_PIX_FMT_NONE;
}
static void free_picture(void *unused, uint8_t *memory) { (void)unused; free(memory); }
/* Whole pages and rows of 256 bytes: the console converts straight to it */
static bool make_picture(AVFrame *f, int width, int height) {
    if (f->buf[0] && f->width == width && f->height == height) return true;
    av_frame_unref(f);
    const size_t pitch = ((size_t)width + 255) & ~(size_t)255, rows = ((size_t)height + 15) & ~(size_t)15;
    const size_t size = (pitch * rows * 3 / 2 + 0xfff) & ~(size_t)0xfff;
#ifdef _WIN32
    uint8_t *memory = malloc(size);
#else
    uint8_t *memory = aligned_alloc(0x1000, size);
#endif
    if (!memory) return false;
    f->buf[0] = av_buffer_create(memory, size, free_picture, NULL, 0);
    if (!f->buf[0]) { free(memory); return false; }
    f->format = AV_PIX_FMT_NV12;
    f->width = width;
    f->height = height;
    f->data[0] = memory;
    f->data[1] = memory + pitch * rows;
    f->linesize[0] = f->linesize[1] = (int)pitch;
    return true;
}
static bool put_picture(Film *film, AVFrame *to) { /* the decoded one, in rows */
    const AVFrame *from = film->decoded;
    if (!make_picture(to, from->width, from->height)) { printf("filme: sem memória para um quadro\n"); return false; }
#ifdef __SWITCH__
    if (from->format == AV_PIX_FMT_NVTEGRA) {
        const int result = av_hwframe_transfer_data(to, from, 0);
        if (result < 0) printf("filme: o console não converteu um quadro: %s\n", why(result));
        return result >= 0;
    }
#endif
    const int wide = from->width, colors = (from->width + 1) / 2, high = (from->height + 1) / 2;
    for (int y = 0; y < from->height; ++y) memcpy(to->data[0] + y * to->linesize[0], from->data[0] + y * from->linesize[0], (size_t)wide);
    if (from->format == AV_PIX_FMT_NV12) {
        for (int y = 0; y < high; ++y) memcpy(to->data[1] + y * to->linesize[1], from->data[1] + y * from->linesize[1], (size_t)colors * 2);
        return true;
    }
    if (from->format != AV_PIX_FMT_YUV420P && from->format != AV_PIX_FMT_YUVJ420P) {
        printf("filme: quadros num formato que não sei ler: %d\n", from->format);
        return false;
    }
    for (int y = 0; y < high; ++y) {
        const uint8_t *u = from->data[1] + y * from->linesize[1], *v = from->data[2] + y * from->linesize[2];
        uint8_t *out = to->data[1] + y * to->linesize[1];
        for (int x = 0; x < colors; ++x) out[2 * x] = u[x], out[2 * x + 1] = v[x];
    }
    return true;
}
/* The next picture that is in the decoder. 1: it is kept; 0: it wants more; less: an error, or the end. There is room. */
static int take_picture(Film *film) {
    const int result = avcodec_receive_frame(film->pictures, film->decoded);
    if (result == AVERROR(EAGAIN)) return 0;
    if (result < 0) return result;
    const AVFrame *f = film->decoded;
    int64_t at = f->best_effort_timestamp;
    at = at == AV_NOPTS_VALUE ? 0 : av_rescale_q(at, film->format->streams[film->picture_stream]->time_base, AV_TIME_BASE_Q) - film->begins;
    const uint64_t time = at > 0 ? (uint64_t)at / 1000 : 0;
    pthread_mutex_lock(&film->lock);
    Kept *k = &film->kept[(film->first + film->count) % PICTURES]; /* no one looks at it until it is counted */
    pthread_mutex_unlock(&film->lock);
#ifdef __SWITCH__
    const bool hard = f->format == AV_PIX_FMT_NVTEGRA;
#else
    const bool hard = false;
#endif
    if (!film->told_format) {
        film->told_format = true;
        printf("filme: quadros %s, %dx%d\n", hard ? "pelo decodificador do console" : "pelo processador", f->width, f->height);
    }
    const bool good = put_picture(film, k->frame);
    av_frame_unref(film->decoded);
    if (!good) return AVERROR_EXTERNAL;
    pthread_mutex_lock(&film->lock);
    k->at = time;
    k->time = film->turn + time;
    ++film->count;
    ++film->stats.decoded;
    film->stats.hard = hard;
    pthread_cond_broadcast(&film->changed);
    pthread_mutex_unlock(&film->lock);
    return 1;
}
static int decode_picture(Film *film) { /* one more, from the line of packets. As take_picture. */
    for (;;) {
        const int got = take_picture(film);
        if (got) return got;
        if (!film->line_count) {
            if (!film->read_all) return 0;
            if (film->drained) return AVERROR_EOF;
            film->drained = true;
            avcodec_send_packet(film->pictures, NULL);
            continue;
        }
        AVPacket *packet = film->line[film->line_first];
        const int sent = avcodec_send_packet(film->pictures, packet);
        if (sent == AVERROR(EAGAIN)) return AVERROR_BUG; /* it gave nothing and takes nothing */
        if (sent < 0) printf("filme: um pedaço que não decodifica: %s\n", why(sent)); /* and the next one may be good */
        av_packet_free(&packet);
        film->line_first = (film->line_first + 1) % PACKETS;
        --film->line_count;
    }
}

/* ---- Sound ---- */
static void keep_sound(Film *film, uint64_t at, const float *samples, uint64_t count) { /* at: which sample is the first */
    pthread_mutex_lock(&film->lock);
    /* What comes next is next: the times of the packets are rounded. A real hole, or a new start, is not. */
    if (film->sound_to > film->sound_from && at < film->sound_to + RATE / 50 && at + RATE / 50 > film->sound_to) at = film->sound_to;
    if (at < film->sound_to) { /* it goes back: only what is new */
        const uint64_t skip = film->sound_to - at;
        if (skip >= count) count = 0;
        else at += skip, samples += 2 * skip, count -= skip;
    }
    if (count) {
        if (at - film->sound_to >= SOUND) film->sound_from = film->sound_to = at;
        for (; film->sound_to < at; ++film->sound_to) memset(film->heard + 2 * (film->sound_to % SOUND), 0, 2 * sizeof(float));
        for (uint64_t i = 0; i < count; ++i, ++film->sound_to) memcpy(film->heard + 2 * (film->sound_to % SOUND), samples + 2 * i, 2 * sizeof(float));
        if (film->sound_to - film->sound_from > SOUND) film->sound_from = film->sound_to - SOUND;
    }
    pthread_mutex_unlock(&film->lock);
}
static void decode_sound(Film *film, const AVPacket *packet) {
    if (avcodec_send_packet(film->sound, packet) < 0) return;
    while (avcodec_receive_frame(film->sound, film->decoded) >= 0) {
        const AVFrame *f = film->decoded;
        const int room = swr_get_out_samples(film->convert, f->nb_samples);
        if (room > film->part_room) {
            free(film->part);
            film->part = malloc((size_t)room * 2 * sizeof(float));
            film->part_room = film->part ? room : 0;
        }
        int64_t at = f->best_effort_timestamp == AV_NOPTS_VALUE ? 0 : av_rescale_q(f->best_effort_timestamp, film->format->streams[film->sound_stream]->time_base, AV_TIME_BASE_Q);
        at -= film->begins;
        uint8_t *out = (uint8_t *)film->part;
        const int count = film->part ? swr_convert(film->convert, &out, room, (const uint8_t *const *)f->extended_data, f->nb_samples) : 0;
        av_frame_unref(film->decoded);
        if (count <= 0) continue;
        const int64_t first = (int64_t)film->turn * (RATE / 1000) + at * RATE / 1000000;
        if (first >= 0) keep_sound(film, (uint64_t)first, film->part, (uint64_t)count);
    }
}

/* ---- Its thread ---- */
static bool sound_fits(Film *film) { /* with the lock: what comes may not erase what was not heard yet */
    const uint64_t next = film->sounding ? film->sound_next : film->sound_from;
    return !film->sound || film->sound_to < next + SOUND - RATE / 2;
}
static bool read_one(Film *film) { /* a packet to its place. False: there are no more */
    const int result = av_read_frame(film->format, film->packet);
    if (result < 0) {
        if (result != AVERROR_EOF) printf("filme: não consegui ler até o fim: %s\n", why(result));
        return false;
    }
    if (film->packet->stream_index == film->sound_stream) decode_sound(film, film->packet);
    else if (film->packet->stream_index == film->picture_stream) {
        AVPacket *kept = av_packet_alloc();
        if (kept) {
            av_packet_move_ref(kept, film->packet);
            film->line[(film->line_first + film->line_count++) % PACKETS] = kept;
        }
    }
    av_packet_unref(film->packet);
    return true;
}
static void again(Film *film) { /* from the start of the file */
    film->turn += film->info.length;
    const int result = av_seek_frame(film->format, -1, film->begins, AVSEEK_FLAG_BACKWARD);
    if (result < 0) printf("filme: não consegui voltar ao começo: %s\n", why(result));
    avcodec_flush_buffers(film->pictures);
    if (film->sound) avcodec_flush_buffers(film->sound);
    film->read_all = film->drained = false;
}
static void *decode(void *argument) {
    Film *film = argument;
    host_thread(600, "filme");
    pthread_mutex_lock(&film->lock);
    while (!film->closing) {
        const bool room = film->count < PICTURES && !film->ended;
        /* The sound that no one hears does not stop the pictures: then the oldest of it is lost */
        const bool read = !film->read_all && (film->line_count ? film->line_count < PACKETS && sound_fits(film) : room || sound_fits(film));
        const bool loop = film->loop;
        if (film->ended && loop && !film->stats.failed) {
            film->ended = false;
            pthread_mutex_unlock(&film->lock);
            again(film);
        } else if (room && (film->line_count || film->read_all)) {
            pthread_mutex_unlock(&film->lock);
            const uint64_t start = now();
            const int result = decode_picture(film);
            const uint64_t took = now() - start;
            pthread_mutex_lock(&film->lock);
            film->stats.decode_ns += took;
            if (took > film->stats.longest_ns) film->stats.longest_ns = took;
            if (result < 0) {
                film->ended = true;
                if (result != AVERROR_EOF) {
                    film->stats.failed = true;
                    printf("filme: parou de decodificar: %s\n", why(result));
                }
            }
            pthread_cond_broadcast(&film->changed);
            continue;
        } else if (read) {
            pthread_mutex_unlock(&film->lock);
            if (!read_one(film)) film->read_all = true;
        } else {
            struct timespec soon; /* the sound that is heard makes room without a word */
            clock_gettime(CLOCK_REALTIME, &soon);
            soon.tv_nsec += 20000000;
            if (soon.tv_nsec >= 1000000000) soon.tv_nsec -= 1000000000, ++soon.tv_sec;
            pthread_cond_timedwait(&film->changed, &film->lock, &soon);
            continue;
        }
        pthread_mutex_lock(&film->lock);
    }
    pthread_mutex_unlock(&film->lock);
    return NULL;
}

/* ---- For who uses it ---- */
static AVCodecContext *open_codec(Film *film, int stream) {
    const AVCodecParameters *p = film->format->streams[stream]->codecpar;
    const AVCodec *codec = avcodec_find_decoder(p->codec_id);
    AVCodecContext *c = codec ? avcodec_alloc_context3(codec) : NULL;
    if (!c) { printf("filme: não há quem decodifique %s\n", avcodec_get_name(p->codec_id)); return NULL; }
    int result = avcodec_parameters_to_context(c, p);
    c->pkt_timebase = film->format->streams[stream]->time_base;
    c->thread_count = 1;
    if (p->codec_type == AVMEDIA_TYPE_VIDEO) {
        c->get_format = choose;
#ifdef __SWITCH__
        const int device = av_hwdevice_ctx_create(&film->device, AV_HWDEVICE_TYPE_NVTEGRA, NULL, NULL, 0);
        if (device >= 0) c->hw_device_ctx = av_buffer_ref(film->device);
        else {
            printf("filme: o decodificador do console não respondeu: %s\n", why(device));
            c->thread_count = 3;
        }
#endif
    }
    if (result >= 0) result = avcodec_open2(c, codec, NULL);
    if (result >= 0) return c;
    printf("filme: %s não começou: %s\n", codec->name, why(result));
    avcodec_free_context(&c);
    return NULL;
}
static void put_away(Film *film) {
    for (; film->line_count; --film->line_count, film->line_first = (film->line_first + 1) % PACKETS) av_packet_free(&film->line[film->line_first]);
    for (int i = 0; i < PICTURES; ++i) av_frame_free(&film->kept[i].frame);
    av_packet_free(&film->packet);
    av_frame_free(&film->decoded);
    avcodec_free_context(&film->pictures);
    avcodec_free_context(&film->sound);
    av_buffer_unref(&film->device);
    swr_free(&film->convert);
    if (film->format) {
        AVIOContext *io = film->format->pb;
        avformat_close_input(&film->format);
        if (io) av_freep(&io->buffer);
        avio_context_free(&io);
    }
    if (film->file) fclose(film->file);
    free(film->part);
    free(film->heard);
    pthread_cond_destroy(&film->changed);
    pthread_mutex_destroy(&film->lock);
    free(film);
}
static bool open_sound(Film *film) {
    film->sound = open_codec(film, film->sound_stream);
    if (!film->sound) return false;
    const AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
    AVChannelLayout from = {0};
    if (film->sound->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC) av_channel_layout_default(&from, film->sound->ch_layout.nb_channels);
    else av_channel_layout_copy(&from, &film->sound->ch_layout);
    int result = swr_alloc_set_opts2(&film->convert, &stereo, AV_SAMPLE_FMT_FLT, RATE, &from, film->sound->sample_fmt, film->sound->sample_rate, 0, NULL);
    av_channel_layout_uninit(&from);
    if (result >= 0) result = swr_init(film->convert);
    film->heard = calloc(SOUND, 2 * sizeof(float));
    if (result >= 0 && film->heard) return true;
    printf("filme: som sem conversão: %s\n", why(result));
    avcodec_free_context(&film->sound);
    return false;
}
Film *film_open(const char *path, FilmInfo *info) {
    Film *film = calloc(1, sizeof *film);
    if (!film) return NULL;
    pthread_mutex_init(&film->lock, NULL);
    pthread_cond_init(&film->changed, NULL);
    film->file = fopen(path, "rb");
    if (!film->file) { printf("filme: não abre: %s\n", path); put_away(film); return NULL; }
    setvbuf(film->file, NULL, _IONBF, 0); /* it reads in large parts already */
    uint8_t *buffer = av_malloc(FILE_PART);
    film->format = avformat_alloc_context();
    film->decoded = av_frame_alloc();
    film->packet = av_packet_alloc();
    bool good = buffer && film->format && film->decoded && film->packet;
    for (int i = 0; i < PICTURES; ++i) good = (film->kept[i].frame = av_frame_alloc()) && good;
    AVIOContext *io = good ? avio_alloc_context(buffer, FILE_PART, 0, film, read_file, NULL, seek_file) : NULL;
    if (!io) { av_free(buffer); printf("filme: sem memória\n"); put_away(film); return NULL; }
    film->format->pb = io;
    int result = avformat_open_input(&film->format, NULL, NULL, NULL);
    if (result < 0) { /* it let go of the format, but not of the file */
        av_freep(&io->buffer);
        avio_context_free(&io);
    } else result = avformat_find_stream_info(film->format, NULL);
    if (result >= 0) result = film->picture_stream = av_find_best_stream(film->format, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    if (result < 0) { printf("filme: não sei ler: %s\n", why(result)); put_away(film); return NULL; }
    film->sound_stream = av_find_best_stream(film->format, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
    const AVStream *stream = film->format->streams[film->picture_stream];
    const AVCodecParameters *p = stream->codecpar;
    if (p->width <= 0 || p->height <= 0 || p->width > 4096 || p->height > 4096) { printf("filme: tamanho %dx%d\n", p->width, p->height); put_away(film); return NULL; }
    film->begins = film->format->start_time == AV_NOPTS_VALUE ? 0 : film->format->start_time;
    FilmInfo *i = &film->info;
    snprintf(i->codec, sizeof i->codec, "%s", avcodec_get_name(p->codec_id));
    i->width = (uint32_t)p->width;
    i->height = (uint32_t)p->height;
    i->wide = (i->width + 15) & ~15u;
    i->high = (i->height + 15) & ~15u;
    i->pitch = (i->width + 63) & ~63u;
    i->size = i->pitch * i->high * 3 / 2;
    const AVRational rate = av_guess_frame_rate(film->format, film->format->streams[film->picture_stream], NULL);
    i->rate = rate.num > 0 && rate.den > 0 ? av_q2d(rate) : 0;
    const int64_t length = stream->duration > 0 ? av_rescale_q(stream->duration, stream->time_base, AV_TIME_BASE_Q) : film->format->duration > 0 ? film->format->duration : 0;
    i->length = (uint64_t)length / 1000;
    if (film->sound_stream >= 0 && open_sound(film)) {
        const AVCodecParameters *s = film->format->streams[film->sound_stream]->codecpar;
        snprintf(i->sound_codec, sizeof i->sound_codec, "%s", avcodec_get_name(s->codec_id));
        i->sound_rate = (uint32_t)s->sample_rate;
        i->sound_channels = (uint32_t)s->ch_layout.nb_channels;
    } else film->sound_stream = -1;
    film->pictures = open_codec(film, film->picture_stream);
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, 1 << 20);
    good = film->pictures && i->length && !pthread_create(&film->thread, &attributes, decode, film);
    pthread_attr_destroy(&attributes);
    if (!good) { printf("filme: não começou\n"); put_away(film); return NULL; }
    *info = *i;
    return film;
}
void film_loop(Film *film, bool loop) {
    pthread_mutex_lock(&film->lock);
    film->loop = loop;
    pthread_cond_broadcast(&film->changed);
    pthread_mutex_unlock(&film->lock);
}
void film_start(Film *film) {
    pthread_mutex_lock(&film->lock);
    film->started = now();
    pthread_mutex_unlock(&film->lock);
}
bool film_picture(Film *film, uint64_t time, void *to, uint64_t *at) {
    pthread_mutex_lock(&film->lock);
    bool some = film->count && film->kept[film->first].time <= time;
    while (some && film->count > 1 && film->kept[(film->first + 1) % PICTURES].time <= time) { /* only the newest one */
        film->first = (film->first + 1) % PICTURES;
        --film->count;
        ++film->stats.late;
        pthread_cond_broadcast(&film->changed);
    }
    const Kept *k = &film->kept[film->first];
    pthread_mutex_unlock(&film->lock);
    if (!some) return false;
    const uint64_t start = now();
    const AVFrame *f = k->frame; /* it stays: only this function takes pictures out */
    const FilmInfo *i = &film->info;
    const uint32_t width = (uint32_t)f->width < i->pitch ? (uint32_t)f->width : i->pitch;
    uint8_t *out = to;
    for (uint32_t part = 0; part < 2; ++part) {
        const uint32_t rows = (uint32_t)(part ? (f->height + 1) / 2 : f->height), wanted = part ? i->high / 2 : i->high;
        for (uint32_t y = 0; y < wanted; ++y, out += i->pitch) /* what completes it is the last row again */
            memcpy(out, f->data[part] + (size_t)(y < rows ? y : rows - 1) * (size_t)f->linesize[part], part ? (width + 1) & ~1u : width);
    }
    *at = k->at;
    pthread_mutex_lock(&film->lock);
    film->first = (film->first + 1) % PICTURES;
    --film->count;
    ++film->stats.shown;
    film->stats.copy_ns += now() - start;
    pthread_cond_broadcast(&film->changed);
    pthread_mutex_unlock(&film->lock);
    return true;
}
bool film_has_sound(const Film *film) { return film->sound_stream >= 0; }
void film_sound(Film *film, float *sum, uint32_t frames) {
    pthread_mutex_lock(&film->lock);
    if (film->started && film->heard) {
        const uint64_t wanted = (now() - film->started) / 1000 * RATE / 1000000;
        const uint64_t apart = wanted > film->sound_next ? wanted - film->sound_next : film->sound_next - wanted;
        if (!film->sounding || apart > RATE / 10) film->sound_next = wanted; /* a tenth of a second is seen; less is only the turns of the threads */
        film->sounding = true;
        for (uint32_t i = 0; i < frames; ++i, ++film->sound_next) {
            if (film->sound_next < film->sound_from || film->sound_next >= film->sound_to) continue;
            sum[2 * i] += film->heard[2 * (film->sound_next % SOUND)];
            sum[2 * i + 1] += film->heard[2 * (film->sound_next % SOUND) + 1];
        }
    }
    pthread_mutex_unlock(&film->lock);
}
void film_stats(Film *film, FilmStats *out) {
    pthread_mutex_lock(&film->lock);
    *out = film->stats;
    pthread_mutex_unlock(&film->lock);
}
void film_close(Film *film) {
    if (!film) return;
    pthread_mutex_lock(&film->lock);
    film->closing = true;
    pthread_cond_broadcast(&film->changed);
    pthread_mutex_unlock(&film->lock);
    pthread_join(film->thread, NULL);
    put_away(film);
}
#endif
