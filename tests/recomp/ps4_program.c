/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "ps4_guest.h"

static _Thread_local uint64_t thread_total = 17;
static _Thread_local uint32_t thread_list[7];
static uint64_t total = 1;

static uint64_t mix(uint64_t hash, uint64_t value) {
    hash = (hash ^ value) * 0x9fb21c651e98df25;
    return hash ^ hash >> 32;
}
static uint64_t bits(double value) {
    const union { double f; uint64_t u; } both = {value};
    return both.u;
}

static uint64_t arguments(uint64_t seed) {
    const uint64_t sum = host_add8(seed, 2, 3, seed >> 5, 5, 6, seed * 7, ~seed);
    const double number = host_mix((int)seed, (double)(seed >> 40), 1.25f, -(int64_t)(seed >> 8), 0.0625, (uint8_t)seed);
    return mix(mix(sum, bits(number)), bits((double)host_half((float)(seed & 0xffff))));
}

static uint64_t text(uint64_t seed) {
    char line[80];
    uint64_t hash = (uint64_t)host_format(line, sizeof line, "%lld %.3f %lld %.2f", (long long)(seed >> 3), (double)(seed & 0xfffff) / 16,
                                          -5ll, 2.5);
    for (int i = 0; line[i]; ++i) hash = mix(hash, (uint8_t)line[i]);
    return hash;
}

/* Who calls must keep the stack aligned, and the compiler counts on it: the assembly hides the address from it */
static uint64_t misaligned(void) {
    _Alignas(16) uint8_t here[16];
    uint64_t address = (uint64_t)(uintptr_t)here;
    __asm__("" : "+r"(address) : : "memory");
    return address % 16;
}

static uint64_t compared;
static int HOST descending(const uint64_t *a, const uint64_t *b) { compared += 1 + misaligned(); return (*a < *b) - (*a > *b); }
static uint64_t callbacks(uint64_t seed) { /* the system calls back, and the registers in use here survive it */
    uint64_t values[20], hash = seed;
    module_fill(values, 20, seed);
    host_sort(values, 20, descending);
    for (int i = 0; i < 20; ++i) hash = mix(hash, values[i]);
    return mix(hash, compared);
}

static uint64_t other_module(uint64_t seed) {
    uint64_t hash = module_add(seed, total++);
    for (int i = 0; i < 3; ++i) hash = mix(hash, module_operations[i](seed, hash));
    for (int i = 0; i < 8; ++i) hash = mix(hash, module_values[i] += hash);
    return mix(hash, bits(module_float((double)(seed >> 30), 3.5f)));
}

static uint64_t thread(uint64_t seed) { /* only from the variables of the thread */
    (void)seed;
    thread_list[thread_total % 7] += 5;
    thread_total += module_thread;
    uint64_t hash = mix(module_tick(), thread_total);
    for (int i = 0; i < 7; ++i) hash = mix(hash, thread_list[i]);
    return hash;
}

/* Addresses that only the loader knows, in memory */
typedef uint64_t HOST Add8(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static Add8 *volatile stored = host_add8;
static uint64_t *volatile third = &host_values[2];
#ifdef GUEST /* Among the functions: one known only by its address, and bytes that are not code */
__asm__(".pushsection .text.among, \"ax\"\ntimes_three: lea (%rdi, %rdi, 2), %rax\nret\nnot_code: .byte 6, 7, 14, 22\n"
        "seems_code: .byte 0xb8, 1, 0, 0, 0, 0xe8, 0xf3, 0xff, 0xff, 0xff, 0xc3\n.popsection"); /* it "calls" not_code + 1 */
extern uint64_t times_three(uint64_t);
extern const uint8_t not_code[4], seems_code[11];
#else
static uint64_t times_three(uint64_t value) { return value * 3; }
static const uint8_t not_code[4] = {6, 7, 14, 22}, seems_code[11] = {0xb8, 1, 0, 0, 0, 0xe8, 0xf3, 0xff, 0xff, 0xff, 0xc3};
#endif
static uint64_t (*volatile by_address)(uint64_t) = times_three;
static const uint8_t *volatile bytes = not_code, *volatile more_bytes = seems_code;
__attribute__((noinline, section(".text.last"))) static uint64_t last(uint64_t value) { return by_address(value) + bytes[3] + more_bytes[5]; }

static uint64_t pointers(uint64_t seed) {
    uint64_t hash = mix(stored == host_add8, *third) + last(seed);
    *third += seed;
    return mix(mix(hash, host_values[2]), stored(seed, 1, 1, 1, 1, 1, 1, 1));
}

static uint64_t replaced(uint64_t seed) { return module_replaced(seed) + misaligned(); }

typedef uint64_t (*Check)(uint64_t);
static Check const checks[] = {arguments, text, callbacks, other_module, thread, pointers, replaced};

#ifdef GUEST
extern const char module_absolute[];
static const void *const volatile absolute = module_absolute;
PUBLIC const uint64_t guest_parameters[2] = {16, 0x4942524f};
#endif

PUBLIC uint64_t guest_start(uint64_t check, uint64_t seed) {
    if (check == CHECK_ABSENT) return host_absent();
#ifdef GUEST
    if (absolute != (const void *)0x123456789) return 0;
#endif
    return checks[check](seed);
}
