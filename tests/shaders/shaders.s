# SPDX-License-Identifier: GPL-2.0-or-later
# Shaders written for test_shaders.c, in the code of the PS4's video card (GCN, Sea Islands). Nothing here is of a game.
# The file starts with where each one is, and each one with where its header is (shadPS4 looks for it there). The
# header, "OrbShdr", is what Sony's compiler leaves at the end.

.macro begin name
    .p2align 8
\name:
    s_mov_b32 vcc_hi, (\name\()_header - \name) / 8 - 1
.endm
.macro finish name, kind, number
    s_endpgm
\name\()_end:
    .p2align 3
\name\()_header:
    .ascii "OrbShdr"
    .byte 1
    .long \kind << 2 | (\name\()_end - \name) << 8
    .byte 0, 0, 0, 0
    .quad 0x1c70120000000000 + \number
    .long 0
.endm

base:
    .long sums - base, steps - base, groups - base, corner - base, fetch - base, plain - base, picture - base, light - base, half - base, bones - base, far - base

# sums: out[i] = a few kinds of arithmetic of in[i]. s[0:3] in, s[4:7] out, s8 the group; groups of 64.
begin sums
    s_lshl_b32 s8, s8, 6
    v_add_i32 v0, vcc, s8, v0
    buffer_load_dword v1, v0, s[0:3], 0 idxen
    s_waitcnt 0
    v_mul_lo_i32 v2, v1, v1
    v_xor_b32 v2, 0x5bd1e995, v2
    v_alignbit_b32 v2, v2, v2, 13
    v_bfe_u32 v3, v1, 4, 9
    v_mad_u32_u24 v2, v3, 61, v2
    v_cvt_f32_u32 v4, v3
    v_mad_f32 v4, v4, 0.5, 2.0
    v_add_f32 v2, v4, v4
    v_cvt_u32_f32 v2, v2
    s_mov_b32 s9, 0x10001
    v_mul_hi_u32 v5, v1, s9
    v_add_i32 v2, vcc, v2, v5
    v_mul_lo_i32 v6, v1, v1
    v_xor_b32 v6, 0x5bd1e995, v6
    v_alignbit_b32 v6, v6, v6, 13
    v_addc_u32 v2, vcc, v2, v6, vcc
    v_cmp_gt_i32 vcc, 0, v1
    v_cndmask_b32 v3, v2, v3, vcc
    v_add_i32 v2, vcc, v2, v3
    # The larger of two doubles made of pairs of registers: the same pair with the sign turned over (as games use it to
    # turn over one float), kept even when it is tiny (exponent 0), and two different ones
    v_mov_b32 v4, v1
    v_and_b32 v5, 0x800fffff, v1
    v_max_f64 v[6:7], -v[4:5], -v[4:5]
    v_xor_b32 v6, v6, v7
    v_add_i32 v2, vcc, v2, v6
    s_mov_b32 s9, 0x2545f491
    v_mul_lo_i32 v12, v1, s9
    v_and_b32 v9, 0x8fffffff, v1
    v_or_b32 v9, 0x30000000, v9
    v_mov_b32 v8, v12
    v_and_b32 v11, 0x8fffffff, v12
    v_or_b32 v11, 0x30000000, v11
    v_mov_b32 v10, v1
    v_max_f64 v[12:13], v[8:9], v[10:11]
    v_xor_b32 v12, v12, v13
    v_add_i32 v2, vcc, v2, v12
    buffer_store_dword v2, v0, s[4:7], 0 idxen
finish sums, 4, 1

# steps: how many steps each number takes to reach 1 (halved if even, 3n + 1 if odd): each thread leaves the loop alone.
# Only the low 16 bits, which never go past 32 on the way.
begin steps
    s_lshl_b32 s8, s8, 6
    v_add_i32 v0, vcc, s8, v0
    buffer_load_dword v1, v0, s[0:3], 0 idxen
    v_mov_b32 v2, 0
    s_waitcnt 0
    v_bfe_u32 v1, v1, 0, 16
    s_mov_b64 s[10:11], exec
steps_loop:
    v_cmp_lt_u32 vcc, 1, v1
    s_and_b64 exec, exec, vcc
    s_cbranch_execz steps_out
    v_and_b32 v3, 1, v1
    v_lshrrev_b32 v4, 1, v1
    v_mul_lo_i32 v5, v1, 3
    v_add_i32 v5, vcc, 1, v5
    v_cmp_eq_u32 vcc, 1, v3
    v_cndmask_b32 v1, v4, v5, vcc
    v_add_i32 v2, vcc, 1, v2
    s_branch steps_loop
steps_out:
    s_mov_b64 exec, s[10:11]
    buffer_store_dword v2, v0, s[4:7], 0 idxen
finish steps, 4, 2

# groups: each thread leaves its number in the memory of the group, and takes the one that the thread 63 - i left. And the
# product where zero wins, with a number from 0 to 7: by infinity or not a number when it is zero, and by 2; and with a
# sum; and by less than nothing, when the zero has no sign
begin groups
    s_mov_b32 m0, -1
    s_lshl_b32 s8, s8, 6
    v_add_i32 v1, vcc, s8, v0
    buffer_load_dword v2, v1, s[0:3], 0 idxen
    v_lshlrev_b32 v3, 2, v0
    s_waitcnt 0
    ds_write_b32 v3, v2
    s_waitcnt 0
    s_barrier
    v_sub_i32 v4, vcc, 63, v0
    v_lshlrev_b32 v4, 2, v4
    ds_read_b32 v5, v4
    s_waitcnt 0
    v_sub_i32 v5, vcc, v5, v2
    v_and_b32 v6, 7, v2
    v_cvt_f32_u32 v6, v6
    v_mov_b32 v7, 0x7f800000
    v_mov_b32 v8, 0x7fc00000
    v_mov_b32 v9, 2.0
    v_cmp_eq_f32 vcc, 0, v6
    v_cndmask_b32 v10, v9, v7, vcc
    v_cndmask_b32 v11, v9, v8, vcc
    v_cndmask_b32 v12, v7, v9, vcc
    v_sub_f32 v13, 1.0, v10
    v_mul_legacy_f32 v10, v10, v6
    v_mul_legacy_f32 v11, v11, v6
    v_mul_legacy_f32 v12, v12, v6
    v_mul_legacy_f32 v13, v13, v6
    v_add_f32 v11, 3.0, v11
    v_add_i32 v5, vcc, v5, v10
    v_add_i32 v5, vcc, v5, v11
    v_add_i32 v5, vcc, v5, v12
    v_add_i32 v5, vcc, v5, v13
    buffer_store_dword v5, v1, s[4:7], 0 idxen
finish groups, 4, 3

# corner: a position and a color from a vertex buffer, moved by what is in a constant buffer. s[0:1] the fetch shader,
# s[2:3] the table of vertex buffers, s[4:7] the constants.
begin corner
    s_swappc_b64 s[0:1], s[0:1]
    s_buffer_load_dwordx4 s[8:11], s[4:7], 0
    s_waitcnt 0
    # The larger of a number and itself: games have it, and it changes nothing
    v_max_f32 v0, v4, v4
    v_mul_f32 v0, s8, v0
    v_mul_f32 v1, s9, v5
    v_add_f32 v0, s10, v0
    v_add_f32 v1, s11, v1
    v_mov_b32 v2, 0.5
    v_mov_b32 v3, 1.0
    exp pos0 v0, v1, v2, v3 done
    exp param0 v8, v9, v10, v11
    exp param1 v4, v5, v2, v3
finish corner, 1, 4

# fetch: what the system writes for the vertex buffers of corner
    .p2align 8
fetch:
    s_load_dwordx4 s[8:11], s[2:3], 0
    s_load_dwordx4 s[12:15], s[2:3], 4
    s_waitcnt 0
    buffer_load_format_xy v[4:5], v0, s[8:11], 0 idxen
    buffer_load_format_xyzw v[8:11], v0, s[12:15], 0 idxen
    s_waitcnt 0
    s_setpc_b64 s[0:1]

# plain: the color that came from the corners. s0 is where the corners are kept (M0), v[0:1] where in the triangle
begin plain
    s_mov_b32 m0, s0
    v_interp_p1_f32 v2, v0, attr0.x
    v_interp_p2_f32 v2, v1, attr0.x
    v_interp_p1_f32 v3, v0, attr0.y
    v_interp_p2_f32 v3, v1, attr0.y
    v_interp_p1_f32 v4, v0, attr0.z
    v_interp_p2_f32 v4, v1, attr0.z
    v_interp_p1_f32 v5, v0, attr0.w
    v_interp_p2_f32 v5, v1, attr0.w
    exp mrt0 v2, v3, v4, v5 done vm
finish plain, 0, 5

# picture: a texture times the color, without what is almost transparent. s[0:7] texture, s[8:11] sampler, s12 M0
begin picture
    s_mov_b32 m0, s12
    s_wqm_b64 exec, exec
    v_interp_p1_f32 v2, v0, attr1.x
    v_interp_p2_f32 v2, v1, attr1.x
    v_interp_p1_f32 v3, v0, attr1.y
    v_interp_p2_f32 v3, v1, attr1.y
    image_sample v[4:7], v[2:3], s[0:7], s[8:11] dmask:0xf
    v_interp_p1_f32 v8, v0, attr0.x
    v_interp_p2_f32 v8, v1, attr0.x
    s_waitcnt 0
    v_mul_f32 v4, v4, v8
    v_mul_f32 v5, v5, v8
    v_mul_f32 v6, v6, v8
    v_cmp_gt_f32 vcc, 0.25, v7
    s_andn2_b64 exec, exec, vcc
    v_cvt_pkrtz_f16_f32 v4, v4, v5
    v_cvt_pkrtz_f16_f32 v6, v6, v7
    exp mrt0 v4, v4, v6, v6 done compr vm
finish picture, 0, 6

# light: how a game corrects the brightness: (texture * a) to the power of b, over c; and the square root of the alpha.
# s[0:7] texture, s[8:11] sampler, s[12:13] a table with where the constants are, s14 M0
begin light
    s_mov_b32 m0, s14
    s_wqm_b64 exec, exec
    s_load_dwordx4 s[16:19], s[12:13], 4
    s_waitcnt 0
    s_buffer_load_dwordx4 s[20:23], s[16:19], 0
    v_interp_p1_f32 v2, v0, attr1.x
    v_interp_p2_f32 v2, v1, attr1.x
    v_interp_p1_f32 v3, v0, attr1.y
    v_interp_p2_f32 v3, v1, attr1.y
    image_sample v[4:7], v[2:3], s[0:7], s[8:11] dmask:0xf
    s_waitcnt 0
    v_rcp_f32 v8, s22
    v_mul_f32 v4, s20, v4
    v_mul_f32 v5, s20, v5
    v_mul_f32 v6, s20, v6
    v_log_f32 v4, v4
    v_log_f32 v5, v5
    v_log_f32 v6, v6
    v_mul_legacy_f32 v4, s21, v4
    v_mul_legacy_f32 v5, s21, v5
    v_mul_legacy_f32 v6, s21, v6
    v_exp_f32 v4, v4
    v_exp_f32 v5, v5
    v_exp_f32 v6, v6
    v_mul_f32 v4, v4, v8
    v_mul_f32 v5, v5, v8
    v_mul_f32 v6, v6, v8
    v_sqrt_f32 v7, v7
    exp mrt0 v4, v5, v6, v7 done vm
finish light, 0, 7

# half: corners for a draw: each number of the first buffer, over 2. s[0:3] in, s[4:7] out, s8 the group; groups of 64.
begin half
    s_lshl_b32 s8, s8, 6
    v_add_i32 v0, vcc, s8, v0
    buffer_load_dword v1, v0, s[0:3], 0 idxen
    s_waitcnt 0
    v_mul_f32 v1, 0.5, v1
    buffer_store_dword v1, v0, s[4:7], 0 idxen
finish half, 4, 8

# bones: what a game does to move a character: each corner is mixed with what four places of a buffer say, 64 bytes from each
# one, in rows of 16. With whole numbers, to compare them. s[0:3] in, s[4:7] out, s8 the group; groups of 64.
begin bones
    s_lshl_b32 s8, s8, 6
    v_add_i32 v0, vcc, s8, v0
    buffer_load_format_xyzw v[1:4], v0, s[0:3], 0 idxen
    s_waitcnt 0
    v_mov_b32 v5, v1
    v_mov_b32 v6, v2
    v_mov_b32 v7, v3
    v_mov_b32 v8, v4
    s_mov_b32 s9, 0
bones_again:
    v_lshrrev_b32 v9, s9, v1
    v_and_b32 v9, 15, v9
    v_lshlrev_b32 v9, 2, v9
    buffer_load_format_xyzw v[10:13], v9, s[0:3], 0 idxen
    buffer_load_format_xyzw v[14:17], v9, s[0:3], 0 idxen offset:16
    buffer_load_format_xyzw v[18:21], v9, s[0:3], 0 idxen offset:32
    buffer_load_format_xyzw v[22:25], v9, s[0:3], 0 idxen offset:48
    s_waitcnt 0
    v_add_i32 v5, vcc, v5, v10
    v_xor_b32 v5, v5, v14
    v_add_i32 v5, vcc, v5, v18
    v_xor_b32 v5, v5, v22
    v_add_i32 v6, vcc, v6, v11
    v_xor_b32 v6, v6, v15
    v_add_i32 v6, vcc, v6, v19
    v_xor_b32 v6, v6, v23
    v_add_i32 v7, vcc, v7, v12
    v_xor_b32 v7, v7, v16
    v_add_i32 v7, vcc, v7, v20
    v_xor_b32 v7, v7, v24
    v_add_i32 v8, vcc, v8, v13
    v_xor_b32 v8, v8, v17
    v_add_i32 v8, vcc, v8, v21
    s_add_i32 s9, s9, 4
    s_cmp_lt_i32 s9, 16
    s_cbranch_scc1 bones_again
    buffer_store_format_xyzw v[5:8], v0, s[4:7], 0 idxen
finish bones, 4, 9

# far: out[i] = in[in[i] >> i % 32], and most of those places are past the end of the buffer, up to 4 GiB away. s[0:3] in,
# s[4:7] out, s8 the group; groups of 64.
begin far
    s_lshl_b32 s8, s8, 6
    v_add_i32 v0, vcc, s8, v0
    buffer_load_dword v1, v0, s[0:3], 0 idxen
    s_waitcnt 0
    v_lshrrev_b32 v1, v0, v1
    buffer_load_dword v1, v1, s[0:3], 0 idxen
    s_waitcnt 0
    buffer_store_dword v1, v0, s[4:7], 0 idxen
finish far, 4, 10
