/* SPDX-License-Identifier: GPL-2.0-or-later
 * What boot/gpu.c asks to be drawn (boot/switch/drawing.c does it). Elsewhere everything goes on, without an image. */
#ifndef VICTORY_DRAWING_H
#define VICTORY_DRAWING_H
#include <stdbool.h>
#include <stdint.h>
void ahead_read(uint64_t address, uint32_t size); /* ahead.c: who draws tells what of the program's memory it reads for the frame */
#ifdef DRAWING
void drawing_draw(const uint32_t *registers, uint32_t count, uint32_t instances, uint32_t index_size, uint64_t indices);
void drawing_dispatch(const uint32_t *registers);
void drawing_fill(uint64_t address, uint64_t size);
void drawing_present(const void *surface, uint32_t width, uint32_t height, bool bgra);
bool drawing_something(void);       /* a frame with an image came */
bool drawing_window(void *window);  /* where it is shown, or NULL. Again when the console goes in or out of the dock. False: who draws does not answer */
/* What who plays chooses, from the next frame on, and from any thread: how many lines the image is made with (720, 1080 or 1440), and the others as options.h has them */
void drawing_options(int lines, int anisotropy, int filter, bool between);
void drawing_menu(const uint32_t *pixels, uint32_t width, uint32_t height, uint32_t stride); /* over the image, as video_overlay. It is copied */
void drawing_report(void);
uint64_t drawing_frames(void);      /* how many were shown */
void drawing_changed(uint64_t address, uint64_t size); /* all of this is new: a picture of a film. From any thread */
void drawing_written(void);         /* the program's memory changed in the middle of a frame */
void drawing_touched(uint64_t address, uint64_t size); /* the commands of the graphics wrote here. Always, before drawing_written if it is the case */
void drawing_sent(bool first);      /* the program sent commands. first: of a frame */
void drawing_start(void);           /* a second thread, which works ahead of who draws; and its end, for devices_stop */
void drawing_stop(void);
void drawing_photo(uint32_t *to, const char *all); /* asks for an image of 1280x720, and in the same way the one made to come before it and the one before that, or zeros (video_photo); and every draw of it in the file `all`, if not NULL */
bool drawing_photo_done(void);      /* it is there */
enum { DEVICE_STACK = 4 << 20 }; /* the translator of shaders needs it */
#else
static inline void drawing_draw(const uint32_t *registers, uint32_t count, uint32_t instances, uint32_t index_size, uint64_t indices) {
    (void)registers, (void)count, (void)instances, (void)index_size, (void)indices;
}
static inline void drawing_dispatch(const uint32_t *registers) { (void)registers; }
static inline void drawing_fill(uint64_t address, uint64_t size) { (void)address, (void)size; }
static inline void drawing_present(const void *surface, uint32_t width, uint32_t height, bool bgra) { (void)surface, (void)width, (void)height, (void)bgra; }
static inline void drawing_report(void) {}
static inline void drawing_changed(uint64_t address, uint64_t size) { (void)address, (void)size; }
static inline void drawing_written(void) {}
static inline void drawing_touched(uint64_t address, uint64_t size) { (void)address, (void)size; }
static inline void drawing_sent(bool first) { (void)first; }
static inline void drawing_start(void) {}
static inline void drawing_stop(void) {}
enum { DEVICE_STACK = 256 << 10 };
#endif
#endif
