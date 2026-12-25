/* SPDX-License-Identifier: GPL-2.0-or-later
 * Small programs for the translator, built for the PS4's processor (btver2) by the same family of compilers it uses.
 * Each one fills `out` (4096 bytes) and returns a number; the real CPU and the translation must agree. */
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32; typedef unsigned long u64;
typedef signed char s8; typedef short s16; typedef int s32; typedef long s64;
typedef float f4 __attribute__((vector_size(16)));
typedef float f8 __attribute__((vector_size(32)));
#define PROGRAM __attribute__((visibility("default"), noinline)) u64
#define KEEP __attribute__((noinline)) static

/* The compiler calls these by itself */
void *memset(void *to, int value, u64 size) { u8 *p = to; while (size--) { *p++ = (u8)value; __asm__ volatile("" : : : "memory"); } return to; }
void *memcpy(void *to, const void *from, u64 size) {
    u8 *p = to; const u8 *q = from;
    while (size--) { *p++ = *q++; __asm__ volatile("" : : : "memory"); }
    return to;
}

static u64 next(u64 *seed) { *seed ^= *seed << 13; *seed ^= *seed >> 7; *seed ^= *seed << 17; return *seed; }

KEEP u64 fib(u64 n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }
PROGRAM fibonacci(u64 *out, u64 seed) {
    for (u64 i = 0; i < 12; ++i) out[i] = fib(i + (seed & 3));
    return fib(15);
}

KEEP void quick(s32 *a, s64 low, s64 high) {
    while (low < high) {
        s32 pivot = a[(low + high) / 2]; s64 i = low, j = high;
        while (i <= j) {
            while (a[i] < pivot) ++i;
            while (a[j] > pivot) --j;
            if (i <= j) { s32 t = a[i]; a[i++] = a[j]; a[j--] = t; }
        }
        if (j - low < high - i) { quick(a, low, j); low = i; } else { quick(a, i, high); high = j; }
    }
}
PROGRAM sort(s32 *out, u64 seed) {
    for (int i = 0; i < 1024; ++i) out[i] = (s32)next(&seed) >> (seed & 15);
    quick(out, 0, 1023);
    u64 ordered = 0;
    for (int i = 1; i < 1024; ++i) ordered += out[i - 1] <= out[i];
    return ordered;
}

typedef struct Node { u32 key, value; u16 next; } Node;
PROGRAM hash_table(u8 *out, u64 seed) {
    static Node nodes[200]; static u16 heads[64];
    u32 used = 1, found = 0;
    for (int i = 0; i < 64; ++i) heads[i] = 0;
    for (int i = 0; i < 400; ++i) {
        u32 key = (u32)next(&seed) % 150, slot = key * 2654435761u >> 26; u16 n = heads[slot];
        while (n && nodes[n].key != key) n = nodes[n].next;
        if (!n) { n = (u16)used++; nodes[n] = (Node){key, 0, heads[slot]}; heads[slot] = n; } else ++found;
        nodes[n].value += (u32)i;
    }
    for (u32 i = 0; i < used; ++i) ((u32 *)out)[i] = nodes[i].key ^ nodes[i].value << 8;
    return (u64)found << 32 | used;
}

PROGRAM checksum(u32 *out, u64 seed) {
    u32 table[256], crc = ~0u; u64 a = 1, b = 0;
    for (u32 i = 0; i < 256; ++i) { u32 c = i; for (int k = 0; k < 8; ++k) c = c & 1 ? c >> 1 ^ 0xedb88320 : c >> 1; table[i] = c; }
    for (int i = 0; i < 1000; ++i) {
        u8 byte = (u8)next(&seed);
        crc = crc >> 8 ^ table[(crc ^ byte) & 255]; a = (a + byte) % 65521; b = (b + a) % 65521;
        out[i] = crc;
    }
    return (b << 16 | a) ^ (u64)~crc << 32;
}

KEEP int number(char *to, s64 value, u32 base) {
    char digits[70]; int n = 0, at = 0; u64 v = value < 0 ? -(u64)value : (u64)value;
    do { digits[n++] = "0123456789abcdefghijklmnopqrstuvwxyz"[v % base]; v /= base; } while (v);
    if (value < 0) to[at++] = '-';
    while (n) to[at++] = digits[--n];
    to[at] = 0;
    return at;
}
PROGRAM text(char *out, u64 seed) {
    u64 sum = 0; int at = 0;
    for (int i = 0; i < 40; ++i) {
        u32 base = 2 + (u32)(next(&seed) % 35); s64 value = (s64)next(&seed) >> (i % 50), back = 0;
        int length = number(out + at, value, base);
        for (const char *p = out + at + (out[at] == '-'); *p; ++p) back = back * base + (*p <= '9' ? *p - '0' : *p - 'a' + 10);
        sum += (out[at] == '-' ? -back : back) == value;
        at += length + 1;
    }
    return sum;
}

PROGRAM switches(u32 *out, u64 seed) {
    u64 stack[64]; int top = 0; u64 result = 0;
    for (int i = 0; i < 1000; ++i) {
        u64 r = next(&seed); u64 a = top > 0 ? stack[top - 1] : 1, b = top > 1 ? stack[top - 2] : 2;
        switch (r >> 8 & 15) {
        case 0: case 1: case 2: if (top < 64) stack[top++] = r >> 20; break;
        case 3: if (top > 1) { --top; stack[top - 1] = a + b; } break;
        case 4: if (top > 1) { --top; stack[top - 1] = a - b; } break;
        case 5: if (top > 1) { --top; stack[top - 1] = a * b; } break;
        case 6: if (top > 1) { --top; stack[top - 1] = b / (a | 1); } break;
        case 7: if (top) stack[top - 1] = ~a; break;
        case 8: if (top) stack[top - 1] = a << (b & 63); break;
        case 9: if (top) stack[top - 1] = (u64)((s64)a >> (b & 63)); break;
        case 10: if (top > 1) { stack[top - 1] = b; stack[top - 2] = a; } break;
        case 11: if (top) stack[top - 1] = a % 1000003; break;
        case 13: if (top) --top; break;
        case 15: result ^= a; break;
        default: result = result << 7 | result >> 57;
        }
        out[i] = (u32)(top ? stack[top - 1] : 0) ^ (u32)top;
    }
    return result;
}

KEEP u64 op_add(u64 a, u64 b) { return a + b; }
KEEP u64 op_mix(u64 a, u64 b) { return (a ^ b >> 31) * 0x94d049bb133111eb; }
KEEP u64 op_min(u64 a, u64 b) { return a < b ? a : b; }
KEEP u64 op_turn(u64 a, u64 b) { return a << (b & 63) | a >> (-b & 63); }
typedef struct { u64 (*apply)(u64, u64); const char *name; } Operation;
static const Operation operations[] = {{op_add, "add"}, {op_mix, "mix"}, {op_min, "min"}, {op_turn, "turn"}};
PROGRAM indirect_calls(u64 *out, u64 seed) {
    u64 value = seed;
    for (int i = 0; i < 500; ++i) {
        const Operation *op = &operations[next(&seed) >> 11 & 3];
        value = op->apply(value, seed) + (u64)op->name[i % 3];
        out[i] = value;
    }
    return value;
}

PROGRAM wide_integers(u64 *out, u64 seed) {
    unsigned __int128 sum = 1; __int128 balance = -5;
    for (int i = 0; i < 120; i += 4) {
        u64 a = next(&seed), b = next(&seed) >> (i & 31) | 1;
        sum = sum * a + b; balance -= (__int128)(s64)a * (s64)b; balance = balance << 3 | (balance >> 125 & 7);
        sum ^= sum >> (i & 63);
        out[i] = (u64)sum; out[i + 1] = (u64)(sum >> 64); out[i + 2] = (u64)balance; out[i + 3] = (u64)(balance >> 64);
        out[i] += a / b; out[i + 1] += a % b; out[i + 2] += (u64)((s64)a / (s64)b); out[i + 3] += (u64)((s32)a / ((s32)b | 1));
    }
    return balance < 0;
}

/* -ffp-contract: a fused multiply and add would change these */
KEEP void multiply(float *restrict r, const float *a, const float *b) {
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) {
        float sum = 0;
        for (int k = 0; k < 4; ++k) sum += a[i * 4 + k] * b[k * 4 + j];
        r[i * 4 + j] = sum;
    }
}
PROGRAM matrices(float *out, u64 seed) {
    float a[16], b[16], c[16];
    for (int i = 0; i < 16; ++i) { a[i] = (float)(s32)next(&seed) * 0x1p-31f; b[i] = (float)(s32)next(&seed) * 0x1p-30f; }
    for (int n = 0; n < 60; ++n) {
        multiply(c, a, b);
        f4 length = {0};
        for (int i = 0; i < 4; ++i) { f4 row = *(f4 *)__builtin_assume_aligned(&c[i * 4], 4); length += row * row; }
        f8 wide = {1, 2, 3, 4, 5, 6, 7, 8};
        for (int i = 0; i < 8; ++i) wide[i] *= c[i] + length[i & 3];
        wide = wide * wide + wide;
        for (int i = 0; i < 16; ++i) { a[i] = b[i]; b[i] = c[i] / (1 + length[i >> 2]); out[n * 16 + i] = b[i] + wide[i & 7]; }
    }
    return (u64)(s64)(out[7] * 1000);
}

KEEP double sine(double x) {
    double k = __builtin_floor(x / 6.283185307179586 + 0.5), y = x - k * 6.283185307179586, term = y, sum = y;
    for (int i = 1; i < 12; ++i) { term *= -y * y / ((2 * i) * (2 * i + 1)); sum += term; }
    return sum;
}
PROGRAM float_math(double *out, u64 seed) {
    for (int i = 0; i < 100; ++i) {
        double x = (double)(s64)next(&seed) * 0x1p-55; float f = (float)x;
        out[i * 5] = sine(x); out[i * 5 + 1] = __builtin_sqrt(x < 0 ? -x : x) + __builtin_ceil(x);
        out[i * 5 + 2] = (f < 1 ? f : 1) + (f > -2 ? f : -2) * 3; out[i * 5 + 3] = __builtin_truncf(f) - __builtin_rintf(f);
        out[i * 5 + 4] = f * 1e-38f * 1e-5f; /* too small: zero, in the PS4's mode */
    }
    return out[4] == 0;
}

PROGRAM conversions(s64 *out, u64 seed) {
    static const double special[] = {0, -0.0, 0.5, 1.5, 2.5, -0.5, -2.5, 2147483647, 2147483648, -2147483648, -2147483649.0, 4e9, 1e18, 9.3e18,
                                     -9.3e18, 1e300, __builtin_inf(), -__builtin_inf(), __builtin_nan("")};
    int at = 0;
    for (u32 i = 0; i < 60; ++i) {
        volatile double d = i < sizeof special / 8 ? special[i] : (double)(s64)next(&seed) / (double)(1ul << (seed & 63));
        volatile float f = (float)d; s64 a, b; s32 c, e;
        __asm__("vcvttsd2si %1, %0" : "=r"(a) : "x"(d)); __asm__("vcvtsd2si %1, %0" : "=r"(b) : "x"(d));
        __asm__("vcvttss2si %1, %0" : "=r"(c) : "x"(f)); __asm__("vcvtss2si %1, %0" : "=r"(e) : "x"(f));
        out[at++] = a; out[at++] = b; out[at++] = (s64)c << 32 | (u32)e;
        out[at++] = (s64)((double)(u64)a * 0.5 < 1e19); out[at++] = (s64)((float)(u32)c + (float)(s16)e);
        out[at++] = (d < 1) | (d <= 1) << 1 | (d == d) << 2 | (f > 2) << 3 | (f != 2.5f) << 4 | (d >= 0) << 5;
    }
    return (u64)at;
}

PROGRAM bits(u64 *out, u64 seed) {
    u64 total = 0;
    for (int i = 0; i < 500; ++i) {
        u64 v = next(&seed) >> (i & 63), r = 0;
        r += (u64)__builtin_popcountll(v); r += v ? (u64)__builtin_clzll(v) * 100 : 7; r += v ? (u64)__builtin_ctzll(v) * 10000 : 9;
        r ^= __builtin_bswap64(v) ^ __builtin_bswap32((u32)v) ^ __builtin_bswap16((u16)v); r += v & -v; r ^= v & (v - 1); r += ~v & seed;
        r ^= v >> 5 & 0x3ff; r += (u64)(s8)v + (u64)(s16)(v >> 8) + (u64)(s32)(v >> 16);
        if (v >> (seed & 63) & 1) r = ~r;
        out[i] = r; total += r;
    }
    return total;
}

KEEP u64 eleven(u8 a, s16 b, s32 c, u64 d, float e, double f, s8 *g, u64 h, u64 i, s32 j, float k) {
    return a + (u64)b * 3 + (u64)c * 5 + d * 7 + (u64)(s64)(e * 11) + (u64)(s64)(f * 13) + (u64)*g * 17 + h * 19 + i * 23 + (u64)j * 29 + (u64)(s64)(k * 31);
}
typedef struct { u64 a, b, c; float d; } Large;
KEEP Large large(u64 x, float y) { return (Large){x, x * 3, ~x, y / 3}; }
PROGRAM many_arguments(u64 *out, u64 seed) {
    u64 sum = 0;
    for (int i = 0; i < 200; i += 2) {
        u64 v = next(&seed); s8 byte = (s8)(v >> 3);
        out[i] = eleven((u8)v, (s16)v, (s32)v, v, (float)(v & 1023) / 8, (double)(v & 65535) / 64, &byte, v >> 1, v >> 2, (s32)(v >> 7), (float)(v & 255));
        Large l = large(v, (float)(v & 4095));
        out[i + 1] = l.a ^ l.b ^ l.c ^ (u64)(l.d * 64);
        sum += out[i] ^ out[i + 1];
    }
    return sum;
}

static u64 counter = 100; static u8 grid[32][32]; static const u64 *pointer = &counter;
KEEP u64 count(u64 by) { counter += by; return *pointer; }
PROGRAM global_state(u64 *out, u64 seed) {
    for (int i = 0; i < 32; ++i) for (int j = 0; j < 32; ++j) grid[i][j] = next(&seed) >> 40 & 1;
    for (int step = 0; step < 4; ++step) {
        u8 old[32][32]; u64 alive = 0;
        for (int i = 0; i < 32; ++i) for (int j = 0; j < 32; ++j) old[i][j] = grid[i][j];
        for (int i = 0; i < 32; ++i) for (int j = 0; j < 32; ++j) {
            int n = 0;
            for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) if (x | y) n += old[(i + y) & 31][(j + x) & 31];
            grid[i][j] = n == 3 || (n == 2 && old[i][j]); alive += grid[i][j];
        }
        out[step] = count(alive);
    }
    for (int i = 0; i < 1024; ++i) ((u8 *)out)[64 + i] = grid[i >> 5][i & 31];
    return counter;
}

KEEP u64 odd(u64 n, u64 x);
KEEP u64 even(u64 n, u64 x) { if (n == 0) return x; [[clang::musttail]] return odd(n - 1, x * 3 + 1); }
KEEP u64 odd(u64 n, u64 x) { if (n == 0) return ~x; [[clang::musttail]] return even(n - 1, x ^ n); }
KEEP u64 last(u64 a, u64 b) { if (a & 1) [[clang::musttail]] return operations[b & 3].apply(a, b); return b; }
PROGRAM tail_calls(u64 *out, u64 seed) {
    for (u64 i = 0; i < 50; ++i) { out[i] = even(i * 3, seed) + last(next(&seed), i); }
    return even(2001, seed);
}

/* The compiler may keep things in the 128 bytes below RSP: the first LEA goes past them */
PROGRAM stack_tricks(u64 *out, u64 seed) {
    u64 flags, again, where; u32 mode;
    for (int i = 0; i < 30; ++i) {
        u64 a = next(&seed), b = i & 1 ? a : next(&seed), moved = 0;
        __asm__ volatile("lea -128(%%rsp), %%rsp\n\tcmp %3, %2\n\tpushfq\n\tpop %0\n\ttest %%rsp, %%rsp\n\tpush %0\n\tpopfq\n\tpushfq\n\tpop %1\n\t"
                         "lea 128(%%rsp), %%rsp"
                         : "=&r"(flags), "=&r"(again) : "r"(a), "r"(b) : "cc", "memory");
        out[i * 4] = flags & 0x8c5; out[i * 4 + 1] = again & 0x8c5;
        __asm__ volatile("lea -128(%%rsp), %%rsp\n\tmov %%rsp, %0\n\tpush %1\n\tpush (%%rsp)\n\tpop 8(%%rsp)\n\tpushq $-7\n\tpop %%rcx\n\t"
                         "pop %1\n\tadd %%rcx, %1\n\tsub %%rsp, %0\n\tlea 128(%%rsp), %%rsp"
                         : "=&r"(where), "+r"(a) : : "rcx", "cc", "memory");
        out[i * 4 + 2] = a + where;
        __asm__ volatile("mov %1, %%rcx\n\tand $15, %%rcx\n1:\tadd %1, %0\n\tloop 1b\n\tjrcxz 2f\n\tnot %0\n2:" : "+r"(moved) : "r"(a | 1) : "rcx", "cc");
        out[i * 4 + 3] = moved;
    }
    __asm__ volatile("stmxcsr %0" : "=m"(mode));
    __asm__ volatile("ldmxcsr %0" : : "m"((u32){0x1f80 | 1 << 13})); /* round down, for one sum */
    volatile float one = 1, third = 3; out[200] = (u64)(one / third * 0x1p40f); out[201] = (u64)(s64)__builtin_rint(-(double)one / 2);
    __asm__ volatile("ldmxcsr %0" : : "m"(mode));
    out[202] = (u64)(one / third * 0x1p40f);
    return mode & 0xffc0;
}

PROGRAM atomics(u64 *out, u64 seed) {
    u64 value = seed; u32 small = (u32)seed; _Alignas(16) unsigned __int128 wide = seed;
    for (int i = 0; i < 100; i += 5) {
        u64 v = next(&seed), expected = i % 2 ? value : v;
        out[i] = __atomic_fetch_add(&value, v, 5); out[i + 1] = __atomic_exchange_n(&small, (u32)v, 5);
        out[i + 2] = __atomic_compare_exchange_n(&value, &expected, v * 3, 0, 5, 5) + expected; __atomic_fetch_or(&small, 0x10, 5);
        out[i + 3] = __sync_sub_and_fetch(&value, 1) ^ small;
        unsigned __int128 want = i % 2 ? wide : 1;
        out[i + 4] = __sync_bool_compare_and_swap(&wide, want, want + ((unsigned __int128)v << 32));
        __atomic_thread_fence(5);
    }
    return value ^ (u64)wide ^ (u64)(wide >> 64);
}

PROGRAM string_instructions(u8 *out, u64 seed) {
    u64 left; u8 *end;
    for (int i = 0; i < 256; ++i) out[i] = (u8)next(&seed) & 7;
    void *to = out + 256, *from = out; u64 n = 100;
    __asm__ volatile("rep movsb" : "+D"(to), "+S"(from), "+c"(n) : : "memory");
    to = out + 1001; from = out + 1000; n = 50; out[1000] = 0x5a; /* a copy over itself repeats the pattern */
    __asm__ volatile("rep movsb" : "+D"(to), "+S"(from), "+c"(n) : : "memory");
    to = out + 2000; n = 33;
    __asm__ volatile("rep stosq" : "+D"(to), "+c"(n) : "a"(seed) : "memory");
    left = 256; end = out;
    __asm__ volatile("repne scasb" : "+D"(end), "+c"(left) : "a"(5) : "cc", "memory");
    to = out + 256; from = out; n = 100;
    __asm__ volatile("repe cmpsb" : "+D"(to), "+S"(from), "+c"(n) : : "cc", "memory");
    to = out + 3000 + 8 * 9; from = out + 8 * 9; u64 m = 10;
    __asm__ volatile("std\n\trep movsq\n\tcld" : "+D"(to), "+S"(from), "+c"(m) : : "cc", "memory");
    return left << 32 | (u64)(end - out) << 16 | n;
}

/* Flags made before a jump and read only where it lands, and a carry that lives through a whole loop */
PROGRAM flags_across_jumps(u64 *out, u64 seed) {
    for (int i = 0; i < 100; i += 5) {
        u64 a[4], b[4], a0 = next(&seed), b0 = next(&seed), r = next(&seed), carry = 0, n = 4, at = 0, t;
        for (int k = 0; k < 4; ++k) { a[k] = next(&seed) | (k & 1 ? 0 : ~0ul << 8); b[k] = i & 1 ? ~a[k] : next(&seed); }
        __asm__ volatile("cmp %2, %1\n\tjs 1f\n\ttest %1, %1\n\tjmp 2f\n1:\tadc %1, %0\n2:" : "+&r"(r) : "r"(a0), "r"(b0) : "cc");
        out[i] = r;
        __asm__ volatile("clc\n1:\tmov (%4,%1,8), %3\n\tadc (%5,%1,8), %3\n\tmov %3, (%6,%1,8)\n\tlea 1(%1), %1\n\tdec %2\n\tjnz 1b\n\tadc $0, %0"
                         : "+&r"(carry), "+&r"(at), "+&r"(n), "=&r"(t) : "r"(a), "r"(b), "r"(a) : "cc", "memory");
        for (int k = 0; k < 4; ++k) out[i + 1 + k] = a[k] + carry;
    }
    return seed;
}

/* Places where the barriers of the translation are easy to get wrong: after a call that reads, and where a path
 * that has just read meets one that has just waited */
KEEP u64 read_one(const volatile u64 *p) { return *p; }
PROGRAM memory_order(volatile u64 *out, u64 seed) {
    u64 sum = 0;
    for (int i = 0; i < 64; ++i) out[i] = next(&seed);
    for (int i = 0; i < 60; ++i) {
        __asm__ volatile("mfence" : : : "memory");
        sum += read_one(&out[i]);
        sum ^= out[i + 1];
        if (sum & 1) sum += out[i + 2]; else __asm__ volatile("mfence" : : : "memory");
        sum ^= out[i + 3];
        if (sum & 1) __asm__ volatile("mfence" : : : "memory"); else sum += out[i + 2];
        sum ^= out[i + 3];
        __asm__ volatile("mfence" : : : "memory");
        if (sum & 1) out[64 + i] = sum;
        out[128 + i] = sum;
    }
    return sum;
}

/* For two threads at the same time (test_order.c). The sender writes the data and then says that it is there, with
 * ordinary stores, as a queue without locks does on x86; each thing in its own cache line. */
typedef struct { volatile u64 ready, unused[15], data[8][16]; } Mailbox;
PROGRAM order_send(Mailbox *box, u64 count) {
    for (u64 i = 1; i <= count; ++i) {
        box->data[i & 7][0] = i;
        box->ready = i;
    }
    return 0;
}
/* How many times the data was older than what was said to be there */
PROGRAM order_receive(Mailbox *box, u64 count) {
    u64 wrong = 0, ready = 0, at = 0;
    while (ready < count) {
        at = (at + 1) & 7;
        ready = box->ready;
        u64 data = box->data[at][0];
        wrong += data + 8 <= ready; /* this one was last written at most 7 messages ago */
    }
    return wrong;
}

/* The same with what order.py calls data: it goes through the vector registers, to two cache lines, and only
 * the sign that it is there is ordinary */
typedef u64 Two __attribute__((vector_size(16)));
PROGRAM order_send_data(Mailbox *box, u64 count) {
    for (u64 i = 1; i <= count; ++i) {
        volatile Two *const to = (volatile Two *)box->data[i & 7];
        to[0] = (Two){i, i};
        to[4] = (Two){i, i}; /* another cache line */
        box->ready = i;
    }
    return 0;
}
PROGRAM order_receive_data(Mailbox *box, u64 count) {
    u64 wrong = 0, ready = 0, at = 0;
    while (ready < count) {
        at = (at + 1) & 7;
        ready = box->ready;
        const volatile Two *const from = (const volatile Two *)box->data[at];
        const Two far = from[4], near = from[0];
        wrong += far[0] + 8 <= ready || near[1] + 8 <= ready;
    }
    return wrong;
}

/* A queue where each item is copied with the vector registers and then counted, with part of the stack given away and
 * more values than registers: what order.py treats in different ways, together */
typedef struct { Two place; float weight, turn; u64 kind; } Item;
__attribute__((noinline)) static void put(Item *queue, u64 *count, const Item *item) {
    queue[*count & 7] = *item;
    *count += 1;
}
PROGRAM data_and_signs(u64 *out, u64 seed) {
    Item *const queue = (Item *)out, item = {0};
    u64 *const count = out + 64, *const kinds = out + 65, sum = 0;
    *count = 0;
    for (int i = 0; i < 8; ++i) queue[i] = item, kinds[i] = 0;
    for (u64 i = 0; i < 100; ++i) {
        const u64 a = next(&seed), b = next(&seed), c = next(&seed), d = next(&seed), e = next(&seed), f = next(&seed);
        item.place += (Two){a, b};
        item.weight = (float)(c & 0xffff) * .5f + queue[a & 7].weight * .25f;
        item.turn = item.weight - (float)(d & 0xff);
        item.kind = e & 7;
        put(queue, count, &item);
        kinds[item.kind] += f >> 40;
        queue[b & 7].turn = queue[c & 7].weight;
        kinds[d & 7] ^= *count;
        sum += (a ^ b) + (c ^ d) * 3 + (e ^ f) * 5;
    }
    return sum;
}

/* Registers that a path changes and another gets from a call, before both meet: the translation keeps them in
 * variables and must not give back an old value. It needs assembly, since C does not rely on what calls leave there. */
__asm__(".text\n"
        ".macro function name\n.globl \\name\n.hidden \\name\n.type \\name, @function\n.p2align 4\n\\name:\n.cfi_startproc\n.endm\n"
        ".macro end name\n.cfi_endproc\n.size \\name, . - \\name\n.endm\n"
        "function leave_in_registers\n lea 5(%rdi, %rdi, 2), %r8\n movq %r8, %xmm9\n vpermilps $0x1b, %xmm9, %xmm9\n"
        " vinsertf128 $1, %xmm9, %ymm9, %ymm9\n ret\nend leave_in_registers\n"
        "function take_from_registers\n vextractf128 $1, %ymm9, %xmm3\n movhlps %xmm3, %xmm3\n movq %xmm9, %rax\n movq %xmm3, %rdx\n"
        " add %r8, %rax\n xor %rdx, %rax\n ret\nend take_from_registers\n"
        "function meeting_paths\n test $1, %dil\n jz 1f\n mov %rdi, %r8\n vmovq %rdi, %xmm9\n jmp 2f\n"
        "1: call leave_in_registers\n2: call take_from_registers\n ret\nend meeting_paths\n"
        /* A jump to another function, with the flags and registers on their way */
        "function carry_on\n setc %al\n movzbl %al, %eax\n add %r9, %rax\n ret\nend carry_on\n"
        "function jump_away\n lea 1(%rsi), %r9\n cmp %rsi, %rdi\n jmp carry_on\nend jump_away\n");
u64 meeting_paths(u64 value), jump_away(u64 a, u64 b);
PROGRAM registers(u64 *out, u64 seed) {
    u64 sum = 0;
    for (int i = 0; i < 64; ++i) {
        u64 a = next(&seed), b = next(&seed);
        out[i] = meeting_paths(a);
        sum += out[64 + i] = jump_away(a >> 1, b >> (a & 1));
    }
    return sum;
}

/* The 80 bits of x87, with what the compiler does around them: arguments on the stack, results in ST(0), the rounding
 * mode changed for a moment, the status word read after a loop */
KEEP long double polynomial(long double x, int n) { return n ? polynomial(x, n - 1) * x + 1 / (long double)n : 1; }
KEEP long double rest(long double a, long double b) {
    __asm__ volatile("1: fprem1\n\tfnstsw %%ax\n\ttestb $4, %%ah\n\tjnz 1b" : "+t"(a) : "u"(b) : "rax", "cc");
    return a;
}
KEEP u64 digits(u8 *out, long double value) { /* as printf does it */
    int exponent = 0;
    while (value >= 10) { value /= 10; ++exponent; }
    while (value < 1) { value *= 10; --exponent; }
    for (int i = 0; i < 19; ++i) { const int digit = (int)value; out[i] = (u8)('0' + digit); value = (value - digit) * 10; }
    return (u64)(s64)exponent;
}
PROGRAM long_doubles(u8 *out, u64 seed) {
    u64 sum = 0; u16 control, up;
    for (int i = 0; i < 60; ++i) {
        u64 v = next(&seed);
        const long double a = (long double)(s64)v / (1 << (v & 15)), b = (long double)(v >> 11) * 0x1p-40L, c = a * b - (double)a;
        long double *const values = (long double *)(out + i * 64);
        values[0] = polynomial(b, 6); values[1] = rest(a, b + 1); values[2] = a < b ? a : c > b ? -c : __builtin_sqrtl(b);
        sum += (u64)(s64)(a / 3) + (u64)(s32)(c / a) + (u64)b + digits(out + i * 64 + 42, b + 1e-9L);
        sum ^= (u64)(a == b) + (u64)(a != a) * 2 + (u64)__builtin_signbitl(a) * 4;
        *(double *)(out + i * 64 + 32) = (double)(a + b);
    }
    __asm__ volatile("fnstcw %0" : "=m"(control));
    up = control | 2 << 10;
    __asm__ volatile("fldcw %0" : : "m"(up));
    volatile long double one = 1, three = 3;
    *(long double *)(out + 3900) = one / three;
    __asm__ volatile("fldcw %0" : : "m"(control));
    *(long double *)(out + 3920) = one / three;
    return sum + control;
}

/* Games have paths that use a null pointer and that never run. The C compiler must neither refuse them nor take from
 * them that the path, or the zero, is impossible. It needs assembly: C would not keep them. */
__asm__("function null_paths\n cmp $5, %rdi\n jne 1f\n xor %eax, %eax\n mov (%rax), %rcx\n mov 24(%rax), %edx\n movzbl 1(%rax), %esi\n"
        " movups 32(%rax), %xmm0\n mov %rdi, (%rax)\n movl $1, 8(%rax)\n lea (%rcx, %rdx), %rax\n ret\n"
        "1: lea 3(%rdi), %rax\n ret\nend null_paths\n");
u64 null_paths(u64 value);
PROGRAM null_addresses(u64 *out, u64 seed) {
    u64 sum = 0;
    for (int i = 0; i < 64; ++i) sum += out[i] = null_paths(next(&seed) | 8);
    return sum;
}

/* What goes from one function to another, for calls.py: results in two registers and halves of YMM, floats of a variable
 * number, values kept during calls of every kind, a stack that grows */
typedef struct { u64 a, b; } Pair; typedef struct { double a, b; } Reals; typedef struct { double a; u64 b; } Mixed;
KEEP Pair pair_of(u64 a, u64 b) { return (Pair){a * 3 + b, a ^ b >> 7}; }
KEEP Reals reals_of(double a, double b) { return (Reals){a + b, a * .5 - b}; }
KEEP Mixed mixed_of(u64 a, double b) { return (Mixed){b + (double)(a & 1023), a * 7}; }
KEEP f8 wide_of(f8 a, f8 b, float c) { return a * b + c; }
KEEP double sum_of(int count, ...) {
    __builtin_va_list list; double sum = 0;
    __builtin_va_start(list, count);
    for (int i = 0; i < count; ++i) sum += i & 1 ? (double)__builtin_va_arg(list, u64) : __builtin_va_arg(list, double);
    __builtin_va_end(list);
    return sum;
}
KEEP u64 busy(u64 a, u64 b, u64 c, u64 (*call)(u64, u64)) { /* more to keep than registers for it, during each call */
    u64 d = a ^ c, e = b + c, f = a * 5, g = b >> 3, h = c << 2, i = a - b, sum = 0;
    for (int k = 0; k < 3; ++k) {
        sum += call(a, b) ^ c; d += call(d, e) + f; e ^= call(f, g) - h;
        f += call(h, i) * 3; g -= d; h ^= e + f; i += pair_of(g, h).b;
    }
    return sum + a + b * 3 + c * 5 + d * 7 + e * 11 + f * 13 + g * 17 + h * 19 + i * 23;
}
KEEP u64 plain_call(u64 a, u64 b) { return a * 31 + b; }
KEEP u64 deep_call(u64 a, u64 b) { return a & 3 ? busy(a >> 2, b, a & 3, plain_call) : b; }
KEEP u64 early(u64 a, u64 *out) { /* most of the times it leaves before it saves anything */
    if (a & 7) return a >> 3;
    const u64 b = plain_call(a, 5), c = plain_call(b, a), d = plain_call(c, b);
    return *out = a + b + c + d;
}
KEEP u64 on_stack(u64 count, u64 seed) {
    u64 *const values = __builtin_alloca((count + 1) * 8), sum = 0;
    for (u64 i = 0; i <= count; ++i) values[i] = next(&seed);
    for (u64 i = 0; i <= count; ++i) sum = plain_call(sum, values[i]);
    return sum;
}
KEEP u64 seven(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f, u64 g, u64 (*call)(u64, u64)) { return call(a + c * 3 + e * 5, b + d * 7 + f + g); }
PROGRAM conventions(u64 *out, u64 seed) {
    static u64 (*const calls[])(u64, u64) = {plain_call, deep_call, on_stack};
    static f8 (*volatile const wide)(f8, f8, float) = wide_of;
    u64 sum = 0;
    f8 lanes = {1, 2, 3, 4, 5, 6, 7, 8};
    for (int i = 0; i < 40; ++i) {
        const u64 a = next(&seed), b = next(&seed), c = next(&seed);
        const double x = (double)(s64)a * 0x1p-50, y = (double)(b & 0xffff);
        const Pair pair = pair_of(a, b); const Reals reals = reals_of(x, y); const Mixed mixed = mixed_of(c, x);
        lanes = wide_of(lanes, (f8){.5f, .25f, .5f, -.5f, .125f, .5f, -.25f, .5f}, (float)(a & 255));
        lanes = wide(lanes, (f8){-.5f, .5f, .25f, .5f, .5f, -.125f, .5f, .25f}, (float)(b & 255));
        *(Pair *)(out + i * 8) = pair; *(Reals *)(out + i * 8 + 2) = reals; *(Mixed *)(out + i * 8 + 4) = mixed;
        *(double *)(out + i * 8 + 6) = sum_of(6, x, c & 0xffff, y, b & 0xff, reals.a, a & 0xf);
        out[i * 8 + 7] = busy(a, b, c, calls[i & 1]) + seven(a, b, c, a, b, c, 9, calls[(i & 1) * 2] == on_stack ? plain_call : calls[1]);
        sum += early(a, out + 400) ^ on_stack(c & 31, b) ^ deep_call(b, c);
    }
    *(f8 *)(out + 408) = lanes;
    return sum;
}

/* The same, where only assembly goes: registers saved in many ways, some of them not given back, some looked at in the
 * stack or used after they are back */
__asm__(
    "function keep_moves\n sub $40, %rsp\n mov %rbx, 8(%rsp)\n mov %r12, 16(%rsp)\n mov %r15, 24(%rsp)\n mov %rdi, %rbx\n mov %rsi, %r12\n"
    " lea (%rdi, %rsi), %r15\n mov %r15, %rdi\n call keep_frame\n add %rbx, %rax\n xor %r12, %rax\n add %r15, %rax\n mov 8(%rsp), %rbx\n"
    " mov 16(%rsp), %r12\n mov 24(%rsp), %r15\n add $40, %rsp\n ret\nend keep_moves\n"
    "function keep_frame\n push %rbp\n mov %rsp, %rbp\n push %rbx\n push %r14\n and $-32, %rsp\n sub $64, %rsp\n mov %rdi, 8(%rsp)\n mov %rsi, %rbx\n"
    " mov %rdi, %r14\n imul $7, %rbx, %rbx\n mov 8(%rsp), %rax\n add %rbx, %rax\n sub %r14, %rax\n lea -16(%rbp), %rsp\n pop %r14\n pop %rbx\n leave\n ret\nend keep_frame\n"
    /* RBX leaves with another value, and R12 as an argument */
    "function lose_one\n lea 3(%rbx, %r12), %rbx\n mov %rbx, %rax\n ret\nend lose_one\n"
    "function lose_through\n push %r13\n mov %rdi, %r13\n call lose_one\n add %r13, %rax\n pop %r13\n ret\nend lose_through\n"
    "function around_losses\n push %rbx\n push %r12\n push %rax\n mov %rdi, %rbx\n mov %rsi, %r12\n call lose_through\n mov %rax, %rdi\n mov %rbx, %rsi\n"
    " call lose_through\n add %rbx, %rax\n add %rsi, %rax\n pop %rcx\n pop %r12\n pop %rbx\n ret\nend around_losses\n"
    /* What is saved is also read and changed where it is, and RBX is used once more after it is back */
    "function look_at_saved\n push %rbx\n push %r14\n lea 1(%rdi), %r14\n mov 8(%rsp), %rax\n add %r14, %rax\n addq $2, (%rsp)\n mov %rsi, %rbx\n"
    " xor %rbx, %rax\n subq $2, (%rsp)\n pop %r14\n pop %rbx\n add %rbx, %rax\n ret\nend look_at_saved\n"
    "function around_saved\n push %rbx\n mov %rdi, %rbx\n shr $5, %rbx\n call look_at_saved\n sub %rbx, %rax\n pop %rbx\n ret\nend around_saved\n"
    /* Saved on one path only; and each one back in the place of the other, twice */
    "function one_path\n mov %rdi, %rax\n test $1, %dil\n jz 1f\n push %r13\n lea 9(%rsi), %r13\n mov %r13, %rdi\n mov %r13, %rsi\n call swap_twice\n add %r13, %rax\n pop %r13\n"
    "1: ret\nend one_path\n"
    "function swap_saved\n push %rbx\n push %rbp\n pop %rbx\n pop %rbp\n ret\nend swap_saved\n"
    "function swap_twice\n push %rbx\n push %rbp\n lea 2(%rdi), %rbx\n lea 7(%rsi, %rsi), %rbp\n call swap_saved\n lea (%rbx, %rbp, 2), %rax\n call swap_saved\n"
    " lea (%rax, %rbx), %rax\n pop %rbp\n pop %rbx\n ret\nend swap_twice\n"
    /* A jump to another function, after giving back what it saved; the other one saves the same */
    "function then_jump\n push %rbx\n push %r12\n sub $8, %rsp\n mov %rsi, %rbx\n lea (%rdi, %rdi, 4), %r12\n mov %r12, %rdi\n call one_path\n lea (%rax, %rbx), %rdi\n mov %r12, %rsi\n"
    " add $8, %rsp\n pop %r12\n pop %rbx\n jmp keep_moves\nend then_jump\n"
    /* A part of a function that the compiler put away from it, with the stack as it was */
    "function hot_part\n push %rbx\n push %r12\n mov %rdi, %rbx\n mov %rsi, %r12\n call lose_one\n test $4, %r12b\n jz cold_part\n lea (%rbx, %r12, 2), %rax\n"
    "2: pop %r12\n pop %rbx\n ret\nend hot_part\n"
    "function cold_part\n lea (%r12, %rax, 4), %rax\n pop %r12\n pop %rbx\n ret\nend cold_part\n"
    /* RAX changed on one path only: on the other it is what who calls had there */
    "function perhaps_result\n test $2, %dil\n jz 1f\n lea 11(%rdi), %rax\n1: ret\nend perhaps_result\n"
    "function around_perhaps\n lea (%rdi, %rsi, 8), %rax\n call perhaps_result\n add $1, %rax\n ret\nend around_perhaps\n");
u64 keep_moves(u64 a, u64 b), around_losses(u64 a, u64 b), around_saved(u64 a, u64 b), one_path(u64 a, u64 b), then_jump(u64 a, u64 b), around_perhaps(u64 a, u64 b), hot_part(u64 a, u64 b);
PROGRAM kept_registers(u64 *out, u64 seed) {
    static u64 (*volatile const calls[])(u64, u64) = {keep_moves, around_losses, around_saved, one_path, then_jump, around_perhaps, hot_part};
    u64 sum = 0;
    for (int i = 0; i < 64; ++i) {
        const u64 a = next(&seed), b = next(&seed), c = next(&seed);
        u64 *const row = out + i * 7;
        row[0] = keep_moves(a, b); row[1] = around_losses(b, c); row[2] = around_saved(c, a); row[3] = one_path(a, c);
        row[4] = then_jump(b, a); row[5] = around_perhaps(c, b); row[6] = hot_part(b, c);
        for (int k = 0; k < 7; ++k) sum = (sum ^ calls[k](a + b, c)) * 3 + row[k];
        sum += a ^ b ^ c;
    }
    return sum;
}
