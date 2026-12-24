/* SPDX-License-Identifier: GPL-2.0-or-later
 * A film from a file: its pictures and its sound, ready a little before their time. It knows nothing of the program. */
#ifndef VICTORY_FILM_H
#define VICTORY_FILM_H
#include <stdbool.h>
#include <stdint.h>

typedef struct Film Film;
typedef struct {
    char codec[16], sound_codec[16]; /* empty: there is no sound */
    uint32_t width, height;          /* what is seen */
    uint32_t wide, high;             /* with what completes it, as the PS4 gives it: multiples of 16 */
    uint32_t pitch;                  /* of its rows: a multiple of 64 */
    uint32_t size;                   /* of a picture: the light, wide rows of it, and then the two colors side by side */
    uint32_t sound_rate, sound_channels;
    double rate;                     /* pictures by second */
    uint64_t length;                 /* milliseconds */
} FilmInfo;
typedef struct {
    uint64_t decoded, shown, late;   /* pictures; late: their time passed before anyone could see them */
    uint64_t decode_ns, longest_ns, copy_ns; /* the longest wait for one of them */
    bool hard, failed;               /* hard: a part of the video card decodes them; failed: it stopped in the middle */
} FilmStats;

#ifdef FILMS
Film *film_open(const char *path, FilmInfo *info); /* starts to decode what comes first. NULL: it cannot be read, and says why */
void film_loop(Film *film, bool loop);
void film_start(Film *film);                       /* its time starts to count now, for the sound */
/* The last picture whose time came, if it was not given yet: `time` in milliseconds since the start, which goes on when
 * the film starts again. at: when it is in the film. */
bool film_picture(Film *film, uint64_t time, void *to, uint64_t *at);
bool film_has_sound(const Film *film);
/* Adds what it has to be heard now, two channels at 48 kHz */
void film_sound(Film *film, float *sum, uint32_t frames);
void film_stats(Film *film, FilmStats *out);
void film_close(Film *film); /* no one else may be using it */
#else
#include <stddef.h>
static inline Film *film_open(const char *path, FilmInfo *info) { (void)path; (void)info; return NULL; }
static inline void film_loop(Film *film, bool loop) { (void)film; (void)loop; }
static inline void film_start(Film *film) { (void)film; }
static inline bool film_picture(Film *film, uint64_t time, void *to, uint64_t *at) { (void)film; (void)time; (void)to; (void)at; return false; }
static inline bool film_has_sound(const Film *film) { (void)film; return false; }
static inline void film_sound(Film *film, float *sum, uint32_t frames) { (void)film; (void)sum; (void)frames; }
static inline void film_stats(Film *film, FilmStats *out) { (void)film; *out = (FilmStats){0}; }
static inline void film_close(Film *film) { (void)film; }
#endif
#endif
