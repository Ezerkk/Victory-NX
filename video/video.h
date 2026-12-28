/* SPDX-License-Identifier: GPL-2.0-or-later
 * The video card of the PS4 on the one of the Switch, from C */
#ifndef VIDEO_H
#define VIDEO_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* One level of a texture, every slice, as rows of pixels, from the eight words that describe it to the PS4. Gives its size,
 * 0 if it cannot be read, and writes nothing if it does not fit. shader_can_read (shaders.h) says where memory is. */
size_t texture_level(const uint32_t words[8], unsigned level, void *to, size_t size);

/* The other way, for one level and one slice: 0 if the organization is unknown or the memory is not there */
int texture_store(const uint32_t words[8], const void *rows);

/* ---- Drawing, only on the Switch (draw.cpp). One thread at a time ---- */
enum { VIDEO_SHADERS = 3 }; /* changes when the modules kept in the card are no longer good */
typedef struct {
    uint32_t count, instances, index_size; /* index_size: 0 without indices, or 2 or 4 bytes */
    uint64_t indices;                      /* where the first one is */
} VideoDraw;
/* Where the time of who draws goes, between one step and the next */
enum { VIDEO_OUTSIDE, VIDEO_SETUP, VIDEO_PROGRAMS, VIDEO_INDICES, VIDEO_BUFFERS, VIDEO_TEXTURES, VIDEO_INPUTS, VIDEO_DISPATCH, VIDEO_SUBMIT, VIDEO_ACQUIRE, VIDEO_WAIT, VIDEO_PARTS };
/* And of the video card: what was being done between two of its clocks. Shadow: only depth; scene: color and depth;
 * large and small: only color, by the size of the surface; between: the frames that video_between makes */
/* Idle: nothing had been asked yet; screen: waiting for an image of it that is not being shown */
enum { VIDEO_SHADOW, VIDEO_SCENE, VIDEO_LARGE, VIDEO_SMALL, VIDEO_COMPUTE, VIDEO_COPY, VIDEO_BETWEEN, VIDEO_WORKS, VIDEO_IDLE = VIDEO_WORKS, VIDEO_SCREEN, VIDEO_KINDS };
/* The ways to draw: without tiles, and in tiles with these sides */
enum { VIDEO_WAYS = 4 };
#define VIDEO_SIDES {0, 64, 128, 256}
/* A pixel shader (or the vertex one of who has none) and what it takes in a frame. Its name is the one of its file */
enum { VIDEO_MIXES = 1, VIDEO_HOLES = 2, VIDEO_WRITES_DEPTH = 4, VIDEO_NO_COLORS = 8, VIDEO_HEAVIEST = 14 };
typedef struct {
    uint64_t shader;
    uint32_t bytes;
    uint8_t textures, kind, how, compare; /* how: the bits above; compare: the PS4's number, or 8 without a depth */
    float ms, pixels, draws, corners;     /* pixels in millions, corners in thousands: the ones that were asked */
} VideoHeavy;
/* Why a rectangle that puts a depth everywhere is drawn and not a clear: what it is made of, the settings around it, the
 * stencil, a vertex shader that is not simple, memory that could not be read, or where its corners are */
enum { VIDEO_TRANSLATION, VIDEO_CARD, VIDEO_COMPILATION, VIDEO_MAKINGS }; /* of a shader; VIDEO_CARD: to read from it and to write in it */
enum { VIDEO_FILL_SHAPE, VIDEO_FILL_STATE, VIDEO_FILL_STENCIL, VIDEO_FILL_SHADER, VIDEO_FILL_MEMORY, VIDEO_FILL_PLACE, VIDEO_FILL_PROBLEMS };
typedef struct {
    uint64_t time[VIDEO_PARTS], copied; /* ticks of the system; bytes for the video card to read */
    uint64_t kept_used, kept_bytes, kept_changed, pieces; /* bytes read from the copies that stay, how much they take, and how many changed; pieces of frames sent before their end */
    uint64_t fills, filled, slow_fills; /* depths cleared by the draw of a rectangle, that became clears; their pixels; and the ones that did not */
    uint64_t fill_problems[VIDEO_FILL_PROBLEMS]; /* why they did not */
    unsigned moved;                     /* draws that ask for their depth to be moved, what is not done */
    unsigned heavy_turn;                /* how many times these were measured, each one in a few frames */
    VideoHeavy heaviest[VIDEO_HEAVIEST];
    uint64_t looked_ahead, looked_here, looked_late; /* what may have changed: seen by video_look before, and not; and frames when that was still busy */
    uint64_t compared, repeated;        /* of those, the ones that were looked at, and the ones that the frame before had */
    uint64_t shaded[VIDEO_KINDS], unshaded; /* pixels that a shader gave colors to; draws whose shader only gave colors that no one writes */
    uint64_t card[VIDEO_KINDS], card_frames, fragments, vertices, full_barriers, barriers, binds; /* ns of the video card, in the frames it measured */
    uint64_t draws, drawn, dispatches, computed, fed, rewritten, stencil, skipped, clears, feedback, returned, presented, missing, full_rings, cuts, texture_bytes, image_bytes;
    uint64_t trial_time[VIDEO_KINDS][VIDEO_WAYS], trial_frames[VIDEO_KINDS][VIDEO_WAYS]; /* ns of the video card, and frames, in each way */
    uint64_t between_made, between_copies, between_cuts; /* frames made between two of the program; copies of the scene before what goes over it; and the ones that were not shown, because the two are of different places */
    uint64_t near_time[2], near_frames[2]; /* of the computations: with SHADER_NEAR in the second */
    int nearer;                         /* which of them was chosen, or -1 while it is not */
    int tiled[VIDEO_KINDS];             /* the side of the tiles that was chosen, 0 for none, or -1 while it is not */
    uint64_t making[VIDEO_MAKINGS], slowest[VIDEO_MAKINGS]; /* ticks to make the shaders ready, and of the one that took the longest */
    unsigned recalled, unlike;          /* shaders whose translation came from the card; and translations that did not come back the same, and were not kept */
    unsigned known_translations, known_modules; /* in the card at the start */
    uint64_t known_bytes;
    unsigned targets, textures, bad_textures, reloaded, evicted, replaced, shaders, bad_shaders, compiled, bad_inputs, refused, faults; /* faults: times that the video card stopped, and was started again */
} VideoStats;
/* From who uses it: does the program's processor read what is drawn here? Small surfaces there go back to its memory, as the
 * PS4 writes them, one frame later. */
int video_returns(uint64_t address);
/* To who uses it: this of the program's memory was read for the frame */
void video_reads(uint64_t address, uint32_t size);
/* An image goes to the screen: of the program, or a generated one. The size is the one that the program's was drawn with, or 0 */
void video_shown(uint32_t width, uint32_t height);
/* shaders: the folder for the ones that are ready, or NULL. 0: it failed */
int video_start(const char *shaders, void (*say)(const char *));
void video_window(void *window, uint32_t width, uint32_t height); /* a NWindow, where video_present shows, and the size of the image that it gets. NULL: nowhere, as at the start */
/* registers: the SHADER_REGISTERS of shaders.h */
void video_draw(const uint32_t *registers, const VideoDraw *draw);
void video_dispatch(const uint32_t *registers); /* how many groups is also in them */
void video_fill(uint64_t address, uint64_t size); /* the program filled this memory: it is how it clears a surface */
int video_present(uint64_t address, uint32_t width, uint32_t height, int bgra); /* the end of the frame. 0: nothing was drawn there */
/* All of this memory is new, as the pictures of a film are: the textures there are read again, without looking for what
 * changed. This one may be called at any time, by any thread. */
void video_changed(uint64_t address, uint64_t size);
void video_written(void); /* the program's memory changed in the middle of a frame */
/* For a thread of its own, if there is a core with nothing to do: it looks at what may have changed before who draws gets
 * there. Until video_look_stop. Without video_sent it does nothing; with it, who draws tells of all that it writes */
void video_sent(int first);                          /* the program sent commands, and wrote all that is for them. first: of this frame */
void video_touched(uint64_t address, uint64_t size); /* who runs the commands wrote here */
void video_look(void);
void video_look_stop(void);
/* The whole next frame is followed, and at its end its image goes to pixels (1280x720, RGBA) and what was found to `say`; after it,
 * in pixels, the one that video_between made to come before, and the one before that, or zeros if there is none; every draw of it also goes to the file `all`, if it is not NULL */
void video_photo(uint32_t *pixels, const char *all);
size_t video_read(uint64_t address, void *to, size_t size); /* a surface of 4 bytes by pixel, for the tests, with the size that the program knows. Its size, or 0 */
void video_stats(VideoStats *out);
void video_tiles(int always); /* from the next frame on, drawn in this one of VIDEO_SIDES. -1, as at the start: what takes less */
void video_near(int always); /* computations: 0 read past the near cache, 1 through it. -1, as at the start: what takes less */
void video_pieces(int always); /* 1: each draw goes alone to the video card. 0: only whole frames. -1, as at the start: when it has little to do */
/* How many pixels the program's screen is drawn with, in halves of what it asks for: 2, as at the start, is 1280x720, 3 is
 * 1920x1080 and 4 is 2560x1440. all: the surfaces that are not a part of the screen too, for the tests. At any time between two
 * frames: the colors that are already drawn go on */
void video_scale(int halves, int all);
/* These too, at any time between two frames */
enum { VIDEO_BILINEAR, VIDEO_SHARP, VIDEO_SGSR, VIDEO_FSR, VIDEO_FILTERS };
void video_filter(int filter); /* from the image to a screen that has as many pixels, or more */
double video_filter_time(uint64_t address, uint32_t width, uint32_t height); /* ms of the video card to put this surface in a screen of this size, for the tests */
void video_anisotropy(int most); /* 1, as at the start: what the program asks; or up to 16 for the textures that have smaller versions */
/* One more frame between each two of the program, when it draws a scene and has between 20 and 40 in a second (between.h). What it shows
 * comes half a frame later. pack: what video/frames/build.sh --pack makes, at an address that is a multiple of 256, which has to
 * stay there until video_stop. ALWAYS: without looking at the time, for the tests. NONE, as at the start */
enum { VIDEO_BETWEEN_NONE, VIDEO_BETWEEN_PACED, VIDEO_BETWEEN_ALWAYS };
void video_between(int how, const void *pack, size_t size);
/* An opaque picture in the middle of the screen, over the image, in pixels of a screen of 1280x720: RGBA, a row each `stride`. NULL: none, as at the start */
void video_overlay(const uint32_t *pixels, uint32_t width, uint32_t height, uint32_t stride);
uint64_t video_preparing(void); /* ticks spent until now to have the shaders and the textures of the draws ready. From who draws */
void video_fills(int on); /* 0: a rectangle that clears a depth is drawn as any other, to compare */
void video_break(void); /* the video card is asked for what it cannot do, and stops: for the test of what comes after */
void video_stop(void);
#ifdef __cplusplus
}
#endif
#endif
