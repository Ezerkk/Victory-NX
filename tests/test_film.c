/* SPDX-License-Identifier: GPL-2.0-or-later
 * The film of tests/film/make.py: every picture comes at its time and is the right one, twice in a row, and the sound is
 * where it should. On the PC by its processor and on the Switch by the console's own decoder. */
#include "check.h"
#include "../boot/film.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef __SWITCH__
#include <sys/stat.h>
void test_note(const char *format, ...) __attribute__((format(printf, 1, 2)));
#define PATH "sdmc:/switch/victory-nx/teste/filme.mp4"
static const uint8_t film_bytes[] = {
#embed "film/filme.mp4"
};
static bool make_file(void) {
    mkdir("sdmc:/switch/victory-nx", 0777);
    mkdir("sdmc:/switch/victory-nx/teste", 0777);
    FILE *file = fopen(PATH, "wb");
    return file && fwrite(film_bytes, 1, sizeof film_bytes, file) == sizeof film_bytes && !fclose(file);
}
#else
#define PATH "out/film/filme.mp4"
#define test_note(...) (printf(__VA_ARGS__), puts(""))
static bool make_file(void) { return true; }
uint64_t host_thread(int priority, const char *name) { (void)priority; (void)name; return 0; }
#endif
enum { PICTURES = 90, WIDTH = 1920, HEIGHT = 1088 };
static void rest(long ns) { nanosleep(&(struct timespec){0, ns}, NULL); }
static double seconds(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}
static bool near(int got, int wanted) { return abs(got - wanted) <= 6; }
static int number(const uint8_t *light) { /* that is written in the picture, or -1 if it is not a good one */
    int n = 0;
    for (int bar = 0; bar < 8; ++bar)
        for (int y = 20; y < 520; y += 100) {
            const int got = light[y * WIDTH + bar * 240 + 120];
            if (!near(got, 200) && !near(got, 40)) return -1;
            if (y == 20) n = n << 1 | (got > 120);
            else if ((got > 120) != (n & 1)) return -1;
        }
    return n;
}
static bool good_colors(const uint8_t *light) {
    const uint8_t *colors = light + WIDTH * HEIGHT;
    for (int y = 10; y < HEIGHT / 2; y += 7) {
        const uint8_t *left = colors + y * WIDTH + 2 * 200, *right = colors + y * WIDTH + 2 * 760;
        if (!near(left[0], 180) || !near(left[1], 80) || !near(right[0], 80) || !near(right[1], 180)) return false;
    }
    const uint8_t *last = light + 1079 * WIDTH;
    return !memcmp(last, last + 8 * WIDTH, WIDTH); /* what completes it */
}
static float loudest(Film *film, double *start, double until) { /* takes the sound as it is played until that second */
    float most = 0;
    while (seconds() - *start < until) {
        float sum[512] = {0};
        film_sound(film, sum, 256);
        for (int i = 0; i < 512; ++i) most = fmaxf(most, fabsf(sum[i]));
        rest(5333333);
    }
    return most;
}

int test_film(void) {
    CHECK(make_file());
    FilmInfo info;
    CHECK(!film_open("nada.mp4", &info));
    Film *film = film_open(PATH, &info);
    CHECK(film != NULL);
    CHECK(!strcmp(info.codec, "h264") && !strcmp(info.sound_codec, "aac"));
    CHECK_EQ(info.width, 1920); CHECK_EQ(info.height, 1080); CHECK_EQ(info.wide, 1920); CHECK_EQ(info.high, 1088);
    CHECK_EQ(info.pitch, 1920); CHECK_EQ(info.size, 1920 * 1088 * 3 / 2);
    CHECK_EQ(info.length, 3000); CHECK(info.rate > 29.9 && info.rate < 30.1);
    CHECK_EQ(info.sound_rate, 44100); CHECK_EQ(info.sound_channels, 2);
    uint8_t *picture = malloc(info.size);
    CHECK(picture != NULL);
    memset(picture, 0, info.size);

    /* As fast as they come, twice: what the decoder can do */
    film_loop(film, true);
    const double start = seconds();
    for (int i = 0; i < 2 * PICTURES; ++i) {
        const uint64_t time = (uint64_t)i / PICTURES * 3000 + (uint64_t)(i % PICTURES) * 1000 / 30;
        uint64_t at = 0;
        if (i) CHECK(!film_picture(film, time - 20, picture, &at)); /* it is not its time yet */
        const double asked = seconds();
        while (!film_picture(film, time + 1, picture, &at)) {
            CHECK(seconds() - asked < 3);
            rest(500000);
        }
        CHECK_EQ(number(picture), i % PICTURES);
        CHECK(at + 1 >= time % 3000 && at <= time % 3000 + 1);
        if (!(i % 10)) CHECK(good_colors(picture));
    }
    const double took = seconds() - start;
    FilmStats stats;
    film_stats(film, &stats);
    CHECK_EQ(stats.shown, 2 * PICTURES); CHECK_EQ(stats.late, 0); CHECK(!stats.failed);
    film_close(film);

    /* At its own pace, with the sound; who asks for a later picture does not get the ones before it */
    film = film_open(PATH, &info);
    CHECK(film != NULL);
    rest(500000000);
    film_start(film);
    double from = seconds();
    const float first = loudest(film, &from, 0.8);
    uint64_t at = 0;
    CHECK(film_picture(film, 150, picture, &at)); /* the ones that were kept ahead */
    CHECK_EQ(number(picture), 4);
    loudest(film, &from, 1.15);
    const float silence = loudest(film, &from, 1.85);
    loudest(film, &from, 2.15);
    const float last = loudest(film, &from, 2.7);
    film_stats(film, &stats);
    CHECK_EQ(stats.late, 4);
    CHECK(first > 0.2f && first < 0.3f); CHECK(silence < 0.01f); CHECK(last > 0.2f && last < 0.3f);
    film_close(film); /* in the middle */

    free(picture);
    test_note("%d quadros de 1920x1080 certos, %s; %.1f ms por quadro (o pior %.1f), copiar %.1f; o som na hora certa", 2 * PICTURES,
              stats.hard ? "pelo decodificador do console" : "pelo processador", took * 1000 / (2 * PICTURES), (double)stats.longest_ns / 1e6,
              (double)stats.copy_ns / 1e6 / (double)stats.shown);
#ifdef __SWITCH__
    remove(PATH);
#endif
    return 0;
}
#ifndef __SWITCH__
int main(void) { return test_film(); }
#endif
