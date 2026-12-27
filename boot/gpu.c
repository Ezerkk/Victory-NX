/* SPDX-License-Identifier: GPL-2.0-or-later
 * The video card, without drawing: it goes through the commands that the program sends, in order, and does what they do
 * to the memory and to who waits for them, as if every draw took no time. The idea is of switch/source/hle_gnm.c of
 * OlympusPort, by KaueSantosOFC; the packets (PM4) and what each one does follow video_core/amdgpu/liverpool.cpp and
 * pm4_cmds.h of shadPS4.
 *
 * Each queue of the card has a thread: one may wait for what another one, or the program, has yet to write. */
#include "devices.h"
#include <pthread.h>
#include <sched.h>

enum {
    NOP = 0x10, SET_BASE, CLEAR_STATE, INDEX_BUFFER_SIZE, DISPATCH_DIRECT = 0x15, DISPATCH_INDIRECT, SET_PREDICATION = 0x20, COND_EXEC = 0x22,
    DRAW_INDIRECT = 0x24, DRAW_INDEX_INDIRECT, INDEX_BASE, DRAW_INDEX, CONTEXT_CONTROL, INDEX_TYPE = 0x2a, DRAW_INDIRECT_MULTI = 0x2c,
    DRAW_AUTO, INSTANCES = 0x2f, CONSTANT_BUFFER = 0x33, STREAM_OUT_UPDATE, DRAW_INDEX_OFFSET, WRITE_DATA = 0x37,
    DRAW_INDEX_INDIRECT_MULTI, SEMAPHORE, WAIT_MEMORY = 0x3c, INDIRECT_BUFFER = 0x3f, COPY_DATA, SYNC_ME = 0x42, SURFACE_SYNC,
    EVENT_WRITE = 0x46, EVENT_WRITE_END, EVENT_WRITE_SHADER_END, RELEASE_MEMORY, DMA_DATA = 0x50, ACQUIRE_MEMORY = 0x58, REWIND,
    SET_CONFIG = 0x68, SET_CONTEXT, SET_SHADER = 0x76, SET_QUEUE = 0x78, SET_USER_CONFIG, WRITE_CONSTANTS = 0x81, DUMP_CONSTANTS = 0x83,
    COUNT_CONSTANTS, COUNT_DRAWS, WAIT_CONSTANTS, WAIT_DRAWS = 0x88, LOD_STATS = 0x8e, DRAW_INDEX_INDIRECT_COUNT = 0x9d
};
enum { RINGS = 64, WORKS = 256, DEPTH = 8, CONSTANTS = 48 << 10, SHARED = 64 << 10, OCCLUSION_PAIRS = 8 };

typedef struct { const uint32_t *commands, *constants; uint32_t size, constants_size; } Work;
typedef struct { const uint32_t *at, *end; } Level;
typedef struct {
    Work works[WORKS];
    unsigned first, count; /* count: the one that is running too */
    bool started, mapped;
    uint32_t pipe, ring_size, next;
    const uint32_t *ring;
    uint32_t *read_pointer;
    /* The engine of constants, which goes along with the one of draws */
    Level levels[DEPTH];
    int depth;
    uint32_t constants_done, draws_done;
    /* For the report */
    volatile uint32_t command, wait_value, wait_mask;
    const uint32_t *volatile wait_address;
} Queue;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t work_arrived = PTHREAD_COND_INITIALIZER, work_done = PTHREAD_COND_INITIALIZER;
static Queue queues[1 + RINGS]; /* 0: graphics */
static unsigned waiting; /* works, in all the queues */
static bool frame_ended; /* and the card was not done with it */
static struct { uint32_t buffer; int64_t argument; } flips[64];
static unsigned flip_first, flip_last;
static uint8_t constant_memory[CONSTANTS], shared_memory[SHARED];
static _Thread_local Queue *current;
/* All that SET_* wrote, each kind from its own 0. The ones of the shaders are of each queue. */
enum { REGISTERS = 0x400 };
static uint32_t registers[0xd000], ring_registers[RINGS][REGISTERS]; /* the first has the ones of the graphics in their places */
static uint32_t *const context_registers = registers + 0xa000, *const user_registers = registers + 0xc000;
static uint32_t *shader_registers(const Queue *q) { return q == queues ? registers + 0x2c00 : ring_registers[q - queues - 1]; }
static uint32_t index_type, instances = 1;
static uint64_t index_base, indirect_base;
static uint64_t indirect_draws; /* they are not drawn yet */
static struct { uint64_t submissions, frames, draws, dispatches, unknown; } total;
/* Who waits for whom, of the queue of graphics: how long it had nothing to do and how long it waited for memory (which is
 * for the screen), in ns; with how many frames in it the program came to wait for its events; and from how many places
 * the frames come, which says how many the program can prepare at the same time */
static struct { uint64_t idle, held, asked[4]; const uint32_t *places[8]; unsigned place_count; } pace;
/* Of the queue of graphics: the next work starts a frame; and the packet that tells the program that this one ended, if
 * that was done at the start (ahead.c) */
static bool frame_starts = true, early;
static const uint32_t *told;

const char *gpu_here(void) {
    static _Thread_local char text[48];
    if (!current) return NULL;
    snprintf(text, sizeof text, "placa de vídeo, fila %d, comando %#x", (int)(current - queues), current->command);
    return text;
}

/* ---- Memory. What was written before a fence has to be seen before it. ---- */
static uint64_t address_of(uint32_t low, uint32_t high) { return low | (uint64_t)high << 32; }
static void write_memory(uint64_t address, const void *from, size_t size) {
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (size == 4 && !(address & 3)) __atomic_store_n((uint32_t *)(uintptr_t)address, *(const uint32_t *)from, __ATOMIC_RELEASE);
    else if (size == 8 && !(address & 7)) {
        uint64_t value;
        memcpy(&value, from, 8);
        __atomic_store_n((uint64_t *)(uintptr_t)address, value, __ATOMIC_RELEASE);
    } else memmove((void *)(uintptr_t)address, from, size);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (current == queues) drawing_touched(address, size);
}
static bool from_shared(uint64_t address, uint32_t place, size_t size) { /* GDS: only the shaders write there, so zeros */
    if (place > SHARED || size > SHARED - place) return false;
    write_memory(address, shared_memory + place, size);
    return true;
}
/* `select`: 1 32 bits, 2 64 bits, 3 the clock, 4 its other unit, 5 GDS */
static void write_fence(uint64_t address, uint32_t select, const uint32_t *data) {
    const uint64_t clock = now_ns(), cycles = clock * 4 / 5; /* 800 MHz */
    if (select == 1) write_memory(address, data, 4);
    else if (select == 2) write_memory(address, data, 8);
    else if (select == 3) write_memory(address, &clock, 8);
    else if (select == 4) write_memory(address, &cycles, 8);
    else if (select == 5) from_shared(address, data[0] & 0xffff, (size_t)(data[0] >> 16) * 4);
}

static bool compare(uint32_t function, uint32_t value, uint32_t reference) {
    switch (function) {
    case 1: return value < reference;
    case 2: return value <= reference;
    case 3: return value == reference;
    case 4: return value != reference;
    case 5: return value >= reference;
    case 6: return value > reference;
    default: return true;
    }
}
/* Who writes it may be another queue, the screen or the program */
static void wait_memory(Queue *q, uint64_t address, uint32_t function, uint32_t reference, uint32_t mask) {
    const uint32_t *const place = (const uint32_t *)(uintptr_t)address;
    const uint64_t since = q == queues ? now_ns() : 0;
    for (unsigned turns = 0; !devices_stopping && !compare(function, __atomic_load_n(place, __ATOMIC_ACQUIRE) & mask, reference); ++turns) {
        q->wait_value = reference;
        q->wait_mask = mask;
        q->wait_address = place;
        if (turns < 16) sched_yield();
        else sleep_ns(100000);
    }
    q->wait_address = NULL;
    if (q == queues) pace.held += now_ns() - since;
}

/* ---- Packets ---- */
static void complain(const Queue *q, const uint32_t *packet, const char *what) {
    if (total.unknown++ < 8)
        printf("placa de vídeo: %s: %#x em %p, fila %d\n", what, *packet, (const void *)packet, (int)(q - queues));
}
/* The whole packet is there: gives the size of its body, or 0 */
static uint32_t body_size(const Queue *q, const uint32_t *packet, const uint32_t *end) {
    const uint32_t size = (*packet >> 16 & 0x3fff) + 1;
    if (*packet >> 30 == 3 && size < (size_t)(end - packet)) return size;
    complain(q, packet, *packet >> 30 == 3 ? "comando cortado" : "isto não é um comando");
    return 0;
}

/* Constants, until `ahead` of the draws or, with `all`, to the end */
static void run_constants(Queue *q, bool all) {
    while (q->depth) {
        Level *level = &q->levels[q->depth - 1];
        const uint32_t *const packet = level->at, *const p = packet + 1;
        const uint32_t size = packet < level->end ? body_size(q, packet, level->end) : 0;
        if (!size) { --q->depth; continue; }
        const uint32_t code = *packet >> 8 & 0xff;
        if (code == WAIT_DRAWS && !all && q->draws_done - q->constants_done >= p[0]) return;
        level->at += size + 1;
        if (code == WRITE_CONSTANTS) {
            const uint32_t place = p[0] & 0xffff, bytes = (size - 1) * 4;
            if (place <= CONSTANTS && bytes <= CONSTANTS - place) memcpy(constant_memory + place, p + 1, bytes);
            else complain(q, packet, "constantes fora do lugar");
        } else if (code == DUMP_CONSTANTS && size >= 4) {
            const uint32_t place = p[0] & 0xffff, bytes = (p[1] & 0x7fff) * 4;
            if (place <= CONSTANTS && bytes <= CONSTANTS - place) write_memory(address_of(p[2], p[3]), constant_memory + place, bytes);
            else complain(q, packet, "constantes fora do lugar");
        } else if (code == COUNT_CONSTANTS) {
            ++q->constants_done;
            if (!all && q->constants_done > q->draws_done) return;
        } else if (code == CONSTANT_BUFFER && size >= 3) {
            const uint32_t *const inner = (const uint32_t *)(uintptr_t)address_of(p[0], p[1] & 0xffff);
            if (q->depth == DEPTH) complain(q, packet, "listas demais, uma dentro da outra");
            else q->levels[q->depth++] = (Level){inner, inner + (p[2] & 0xfffff)};
        } else if (code != NOP && code != WAIT_DRAWS) complain(q, packet, "comando desconhecido nas constantes");
    }
}

static bool tells(const Queue *q, uint32_t interrupt) { return interrupt == 1 || interrupt == 2 || (interrupt && q != queues); }
static void end_event(Queue *q, uint32_t interrupt) { /* 1: only that, 2: and the write was done */
    if (tells(q, interrupt)) {
        const uint64_t id = q == queues ? GPU_EVENT_END : q->pipe;
        events_trigger(id, EVENT_GRAPHICS, id);
    }
}
static void end_frame(Queue *q, const uint32_t *packet) { /* EVENT_WRITE_END and RELEASE_MEMORY, which has one more at the start */
    const uint32_t *const p = packet + ((*packet >> 8 & 0xff) == RELEASE_MEMORY ? 2 : 1);
    if ((*packet >> 8 & 0xff) == RELEASE_MEMORY) {
        write_fence(address_of(p[1], p[2]), p[0] >> 29, p + 3);
        end_event(q, p[0] >> 24 & 7);
    } else {
        write_fence(address_of(p[1], p[2] & 0xffff), p[2] >> 29, p + 3);
        end_event(q, p[2] >> 24 & 3);
    }
}
/* The packet that tells the program that the frame ended, if there is only one */
static const uint32_t *find_end(const Queue *q, const uint32_t *packet, uint32_t count) {
    const uint32_t *const last = packet + count, *found = NULL;
    while (packet < last) {
        if (*packet >> 30 == 2) { ++packet; continue; }
        const uint32_t size = (*packet >> 16 & 0x3fff) + 1, code = *packet >> 8 & 0xff;
        if (*packet >> 30 != 3 || size >= (size_t)(last - packet)) return NULL;
        if ((code == EVENT_WRITE_END && size >= 5 && tells(q, packet[3] >> 24 & 3)) || (code == RELEASE_MEMORY && size >= 6 && tells(q, packet[2] >> 24 & 7))) {
            if (found) return NULL;
            found = packet;
        }
        packet += size + 1;
    }
    return found;
}
static void occlusion(const uint32_t *p) {
    /* How many pixels passed: the program subtracts the first answer from the second, and here something always did */
    static uint64_t pixels;
    uint64_t *const results = (uint64_t *)(uintptr_t)address_of(p[1], p[2]);
    const uint64_t value = pixels | 1ull << 63;
    for (int i = 0; i < OCCLUSION_PAIRS; ++i) results[2 * i] = value;
    pixels += 0x2ffffff;
    drawing_touched((uintptr_t)results, OCCLUSION_PAIRS * 16);
}
static void copy_dma(const uint32_t *p) {
    const uint32_t to = p[0] >> 20 & 3, from = p[0] >> 29 & 3, size = p[5] & 0x1fffff;
    const uint64_t address = address_of(p[3], p[4]);
    if (p[3] == 0x3022c || to == 1) return; /* a register of the cache, or GDS */
    if (from == 1) { from_shared(address, p[1] & 0xffff, size); return; }
    if (from != 2) {
        write_memory(address, (const void *)(uintptr_t)address_of(p[1], p[2]), size);
        drawing_written();
        return;
    }
    drawing_fill(address, size);
    if (address & 3) return;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    for (uint32_t i = 0; i < size / 4; ++i) ((uint32_t *)(uintptr_t)address)[i] = p[1];
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    drawing_touched(address, size);
    drawing_written();
}
static void copy_data(const uint32_t *p) {
    const uint32_t from = p[0] & 15, to = p[0] >> 8 & 15, size = p[0] & 1 << 16 ? 8 : 4;
    const uint64_t source = address_of(p[1], p[2]), clock = now_ns();
    if (to != 1 && to != 2 && to != 5) return;
    if (from == 1 || from == 2) write_memory(address_of(p[3], p[4]), (const void *)(uintptr_t)source, size);
    else if (from == 5) write_memory(address_of(p[3], p[4]), &source, size);
    else if (from == 9) write_memory(address_of(p[3], p[4]), &clock, 8);
}
static void semaphore(Queue *q, const uint32_t *p) {
    uint64_t *const place = (uint64_t *)(uintptr_t)(address_of(p[0], p[1] & 0xff) & ~7ull);
    if (p[1] >> 29 == 6) {
        if (p[1] >> 20 & 1) __atomic_store_n(place, 1, __ATOMIC_SEQ_CST);
        else __atomic_fetch_add(place, 1, __ATOMIC_SEQ_CST);
        return;
    }
    wait_memory(q, (uintptr_t)place, 4, 0, ~0u);
    __atomic_fetch_sub(place, 1, __ATOMIC_SEQ_CST);
}

static void set_registers(const Queue *q, uint32_t *registers, const uint32_t *packet, uint32_t size) {
    const uint32_t first = packet[1] & 0xffff;
    if (first > REGISTERS || size - 1 > REGISTERS - first) complain(q, packet, "registrador fora do lugar");
    else memcpy(registers + first, packet + 2, (size - 1) * 4);
}
static void draw(uint32_t code, const uint32_t *p, uint32_t size) {
    ++total.draws;
    const bool indexed = code != DRAW_INDIRECT && code != DRAW_INDIRECT_MULTI && code != DRAW_AUTO;
    const bool indirect = code != DRAW_INDEX && code != DRAW_AUTO && code != DRAW_INDEX_OFFSET;
    census_draw(shader_registers(queues), context_registers, user_registers, &(DrawKind){indexed, indirect, index_type, instances});
    const uint32_t bytes = index_type & 3 ? 4 : 2;
    if (code == DRAW_AUTO && size >= 1) drawing_draw(registers, p[0], instances, 0, 0);
    else if (code == DRAW_INDEX && size >= 4) drawing_draw(registers, p[3], instances, bytes, address_of(p[1], p[2] & 0xffff));
    else if (code == DRAW_INDEX_OFFSET && size >= 3) drawing_draw(registers, p[2], instances, bytes, index_base + (uint64_t)p[1] * bytes);
    else ++indirect_draws;
}

static void run_commands(Queue *q, const uint32_t *packet, uint32_t count, int depth) {
    const uint32_t *const end = packet + count;
    guest_memory_card_reads((uintptr_t)packet, count * UINT64_C(4), true);
    while (packet < end && !devices_stopping) {
        if (*packet >> 30 == 2) { ++packet; continue; } /* only fills space */
        const uint32_t size = body_size(q, packet, end), code = *packet >> 8 & 0xff;
        if (!size) return;
        const uint32_t *const p = packet + 1;
        uint32_t skip = 0;
        q->command = code;
        switch (code) {
        case NOP:
            if (p[0] != NOP_FLIP || q != queues) break;
            pthread_mutex_lock(&lock);
            const uint32_t buffer = flips[flip_first % 64].buffer;
            const int64_t argument = flips[flip_first % 64].argument;
            const bool any = flip_first != flip_last;
            flip_first += any;
            pthread_mutex_unlock(&lock);
            frame_starts = true;
            if (!any) break;
            uint32_t width, height;
            bool bgra;
            const void *const surface = video_buffer(buffer, &width, &height, &bgra);
            drawing_present(surface, width, height, bgra);
            video_flip(buffer, argument);
            break;
        case DRAW_INDIRECT: case DRAW_INDEX_INDIRECT: case DRAW_INDEX: case DRAW_INDIRECT_MULTI: case DRAW_AUTO: case DRAW_INDEX_OFFSET:
        case DRAW_INDEX_INDIRECT_MULTI: case DRAW_INDEX_INDIRECT_COUNT:
            draw(code, p, size);
            break;
        case DISPATCH_DIRECT: case DISPATCH_INDIRECT:
            __atomic_fetch_add(&total.dispatches, 1, __ATOMIC_RELAXED);
            census_dispatch(shader_registers(q));
            if (q == queues && size >= (code == DISPATCH_DIRECT ? 4u : 2u)) {
                if (code == DISPATCH_DIRECT) memcpy(registers + 0x2e01, p, 3 * sizeof *p);
                else memcpy(registers + 0x2e01, (const void *)(uintptr_t)(indirect_base + p[0]), 3 * sizeof *p);
                registers[0x2e00] = p[code == DISPATCH_DIRECT ? 3 : 1];
                drawing_dispatch(registers);
            }
            break;
        case COND_EXEC:
            if (size >= 3 && !*(const uint8_t *)(uintptr_t)address_of(p[0] & ~3u, p[1] & 0xffff)) skip = p[2] & 0x3fff;
            break;
        case WRITE_DATA: {
            const uint32_t to = p[0] >> 8 & 15;
            if (size <= 3 || (to != 2 && to != 5)) break;
            write_memory(address_of(p[1], p[2]), p + 3, (size - 3) * 4);
            drawing_written();
            break;
        }
        case SEMAPHORE: if (size >= 2) semaphore(q, p); break;
        case WAIT_MEMORY: if (size >= 6 && p[0] & 16) wait_memory(q, address_of(p[1] & ~3u, p[2]), p[0] & 7, p[3], p[4]); break;
        case INDIRECT_BUFFER:
            if (size < 3) break;
            if (depth == DEPTH) complain(q, packet, "listas demais, uma dentro da outra");
            else run_commands(q, (const uint32_t *)(uintptr_t)address_of(p[0], p[1] & 0xffff), p[2] & 0xfffff, depth + 1);
            break;
        case COPY_DATA: if (size >= 5) copy_data(p); break;
        case EVENT_WRITE: if (size >= 3 && (p[0] & 0x3f) == 57 && (p[0] >> 8 & 15) == 1) occlusion(p); break;
        case EVENT_WRITE_END:
            if (size >= 5 && packet != told) end_frame(q, packet);
            break;
        case EVENT_WRITE_SHADER_END:
            if (size >= 4 && p[2] >> 29 == 2) write_memory(address_of(p[1], p[2] & 0xffff), p + 3, 4);
            else if (size >= 4) from_shared(address_of(p[1], p[2] & 0xffff), p[3] & 0xffff, (size_t)(p[3] >> 16) * 4);
            break;
        case RELEASE_MEMORY:
            if (size >= 6 && packet != told) end_frame(q, packet);
            break;
        case DMA_DATA: if (size >= 6) copy_dma(p); break;
        case REWIND: wait_memory(q, (uintptr_t)p, 3, 1u << 31, 1u << 31); break;
        case COUNT_DRAWS: ++q->draws_done; break;
        case WAIT_CONSTANTS: if (q->constants_done <= q->draws_done) run_constants(q, false); break;
        /* What these change is of the drawing, which does not exist yet */
        case SET_CONTEXT: set_registers(q, context_registers, packet, size); break;
        case SET_SHADER: set_registers(q, shader_registers(q), packet, size); break;
        case SET_USER_CONFIG: set_registers(q, user_registers, packet, size); break;
        case INDEX_BASE: if (size >= 2) index_base = address_of(p[0], p[1] & 0xffff); break;
        case INDEX_TYPE: index_type = p[0]; break;
        case INSTANCES: instances = p[0]; break;
        case SET_BASE: if (size >= 3 && (p[0] & 15) == 1) indirect_base = address_of(p[1], p[2] & 0xffff); break;
        case CLEAR_STATE: case INDEX_BUFFER_SIZE: case SET_PREDICATION: case CONTEXT_CONTROL:
        case STREAM_OUT_UPDATE: case SYNC_ME: case SURFACE_SYNC: case ACQUIRE_MEMORY: case SET_CONFIG:
        case SET_QUEUE: case LOD_STATS: break;
        default: complain(q, packet, "comando desconhecido");
        }
        packet += size + 1;
        if (q->ring && depth == 0) /* the program looks at it to know how much of the ring it can write again */
            __atomic_store_n(q->read_pointer, (uint32_t)(packet - q->ring) % q->ring_size, __ATOMIC_RELEASE);
        packet += skip;
    }
}

static void *run_queue(void *argument) {
    Queue *const q = current = argument;
    host_thread(700, "placa de vídeo"); /* as one of the program: it does not sleep most of the time */
    pthread_mutex_lock(&lock);
    for (;;) {
        const uint64_t since = now_ns();
        while (!q->count && !devices_stopping) pthread_cond_wait(&work_arrived, &lock);
        if (q == queues) pace.idle += now_ns() - since;
        if (devices_stopping) break;
        const Work work = q->works[q->first];
        pthread_mutex_unlock(&lock);
        __atomic_thread_fence(__ATOMIC_SEQ_CST); /* all that the program wrote before */
        q->constants_done = q->draws_done = 0;
        q->depth = work.constants_size ? 1 : 0;
        q->levels[0] = (Level){work.constants, work.constants + work.constants_size};
        if (q == queues) {
            drawing_sent(frame_starts);
            if (frame_starts) early = ahead_next(work.commands);
            frame_starts = false;
            ahead_read((uintptr_t)work.commands, work.size * 4);
            told = early ? find_end(q, work.commands, work.size) : NULL;
            if (told) end_frame(q, told);
        }
        run_commands(q, work.commands, work.size, 0);
        run_constants(q, true);
        q->command = 0;
        pthread_mutex_lock(&lock);
        q->first = (q->first + 1) % WORKS;
        --q->count;
        if (!--waiting) frame_ended = false;
        pthread_cond_broadcast(&work_done);
    }
    waiting -= q->count;
    q->count = 0;
    q->started = false;
    if (!waiting) frame_ended = false;
    pthread_cond_broadcast(&work_done);
    pthread_mutex_unlock(&lock);
    return NULL;
}
void gpu_wake(void) {
    pthread_mutex_lock(&lock);
    pthread_cond_broadcast(&work_arrived);
    pthread_mutex_unlock(&lock);
    drawing_stop();
}

static void add_work(Queue *q, Work work) { /* with the lock */
    while (frame_ended || q->count == WORKS) pthread_cond_wait(&work_done, &lock);
    q->works[(q->first + q->count++) % WORKS] = work;
    ++waiting;
    if (!q->started) {
        device_thread(run_queue, q);
        if (q == queues) drawing_start();
    }
    q->started = true;
    pthread_cond_broadcast(&work_arrived);
}

void gpu_submit(const uint32_t *commands, uint32_t size, const uint32_t *constants, uint32_t constants_size) {
    pthread_mutex_lock(&lock);
    add_work(queues, (Work){commands, constants, size, constants ? constants_size : 0});
    ++total.submissions;
    pthread_mutex_unlock(&lock);
}
void gpu_asked(void) {
    pthread_mutex_lock(&lock);
    const unsigned frames = flip_last - flip_first;
    ++pace.asked[frames < 3 ? frames : 3];
    pthread_mutex_unlock(&lock);
}
void gpu_queue_flip(uint32_t buffer, int64_t argument, const uint32_t *commands) {
    pthread_mutex_lock(&lock);
    unsigned place = 0;
    while (place < pace.place_count && pace.places[place] != commands) ++place;
    if (place == pace.place_count && place < sizeof pace.places / sizeof *pace.places) pace.places[pace.place_count++] = commands;
    while (flip_last - flip_first == 64) pthread_cond_wait(&work_done, &lock);
    flips[flip_last % 64].buffer = buffer;
    flips[flip_last++ % 64].argument = argument;
    pthread_mutex_unlock(&lock);
    guest_thread_sent();
}
void gpu_frame_done(void) {
    pthread_mutex_lock(&lock);
    frame_ended = waiting;
    ++total.frames;
    census_frame();
    pthread_mutex_unlock(&lock);
}
bool gpu_accepts(void) {
    pthread_mutex_lock(&lock);
    const bool result = !frame_ended;
    pthread_mutex_unlock(&lock);
    return result;
}

uint32_t gpu_map_ring(uint32_t pipe, const uint32_t *ring, uint32_t size, uint32_t *read_pointer) {
    uint32_t number = 0;
    pthread_mutex_lock(&lock);
    for (uint32_t i = 1; !number && i <= RINGS; ++i) if (!queues[i].mapped && !queues[i].count) number = i;
    if (number) {
        Queue *q = &queues[number];
        q->mapped = true;
        q->pipe = pipe;
        q->ring = ring;
        q->ring_size = size;
        q->next = 0;
        q->read_pointer = read_pointer;
        *read_pointer = 0;
    }
    pthread_mutex_unlock(&lock);
    return number;
}
void gpu_unmap_ring(uint32_t number) {
    pthread_mutex_lock(&lock);
    if (number && number <= RINGS) queues[number].mapped = false;
    pthread_mutex_unlock(&lock);
}
void gpu_ring_bell(uint32_t number, uint32_t next) {
    pthread_mutex_lock(&lock);
    Queue *q = number <= RINGS ? &queues[number] : queues;
    if (q->mapped && next != q->next && next <= q->ring_size) {
        if (next < q->next && next) { /* it goes around the end of the ring */
            add_work(q, (Work){.commands = q->ring + q->next, .size = q->ring_size - q->next});
            q->next = 0;
        }
        add_work(q, (Work){.commands = q->ring + q->next, .size = (next ? next : q->ring_size) - q->next});
        q->next = next;
        ++total.submissions;
    }
    pthread_mutex_unlock(&lock);
}

void gpu_report(void) {
    if (!total.submissions) return;
    printf("placa de vídeo: %llu quadros, %llu envios, %llu desenhos, %llu cálculos, %llu comandos desconhecidos\n",
           (unsigned long long)total.frames, (unsigned long long)total.submissions, (unsigned long long)total.draws,
           (unsigned long long)total.dispatches, (unsigned long long)total.unknown);
    for (int i = 0; i <= RINGS; ++i) {
        const Queue *q = &queues[i];
        const uint32_t *const place = q->wait_address;
        if (q->count) printf("  fila %d: %u envios, comando %#x", i, q->count, q->command);
        if (q->count && place) printf(", espera %#x em %p (máscara %#x, agora %#x)", q->wait_value, (const void *)place, q->wait_mask, *place);
        if (q->count) printf("\n");
    }
    static uint64_t frames_before, idle_before, held_before;
    const uint64_t frames = total.frames - frames_before;
    if (frames) {
        const double each = 1e-6 / (double)frames;
        printf("placa de vídeo, ms por quadro: %.1f sem trabalho, %.1f esperando a tela; o jogo a esperou com 0, 1, 2 e mais quadros na fila: "
               "%llu, %llu, %llu, %llu vezes; quadros vindos de %u lugares\n", (double)(pace.idle - idle_before) * each, (double)(pace.held - held_before) * each,
               (unsigned long long)pace.asked[0], (unsigned long long)pace.asked[1], (unsigned long long)pace.asked[2], (unsigned long long)pace.asked[3],
               pace.place_count);
        frames_before = total.frames, idle_before = pace.idle, held_before = pace.held;
        memset(pace.asked, 0, sizeof pace.asked);
        pace.place_count = 0;
    }
    ahead_report();
    if (indirect_draws) printf("  %llu desenhos com a conta na memória, que ainda não são feitos\n", (unsigned long long)indirect_draws);
    drawing_report();
}
