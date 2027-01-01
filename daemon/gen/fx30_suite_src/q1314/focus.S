/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Arcane Lantern <https://github.com/ArcaneLantern>
 *
 * focus.S: the focus system is told that a 3:2 picture is 3:2.
 *
 * Sony's programs for the phase detection have a number for the picture's shape: 0 is 16:9, 1 4:3, 2 3:2, 4 1:1, 6 17:9. It picks the row in their
 * tables that says how much of the sensor's height the picture covers. With it they turn the place you chose, and the boxes of faces and eyes, into a
 * place on the sensor, and the focused place back into a frame on the screen. For photos it is the photo's aspect ratio. In Movie Sony's program writes
 * 0 whatever the photo setting is: its movies are 16:9 (or 17:9). With a 3:2 size in place that is wrong: the middle stays, and towards the top and
 * the bottom edge everything moves to the middle, by up to 8% of the picture's height at the edge.
 *
 * This answers 2 in Movie and leaves everything else as it is: a photo's number is still Sony's own. It is asked in three places, and each gets a
 * word that leads here (build_focus.py). Movie is what Sony's own function asks before it writes its 0: the word at `movie` is 1 or 2.
 *   AREA   the body has the third place, too (not the older programs of the A7S III, FX3, FX3A, FX6): 1 the word there is the load itself, 2 the
 *          word that stores what was loaded
 *   NUMBER where the number stands in the record the focus system was handed (holder + 0xc leads to it)
 */
    .syntax unified
    .thumb
    .text
    .global number
    .thumb_func
number:                                 /* Sony's function that gives the number. Nothing but r0 and the flags is touched */
    movw    r0, #:lower16:movie
    movt    r0, #:upper16:movie
    ldr     r0, [r0]
    subs    r0, #1
    cmp     r0, #2
    bhs     1f
    movs    r0, #2                      /* 3:2 */
    bx      lr
1:  movw    r0, #:lower16:holder        /* not in Movie: what stood here */
    movt    r0, #:upper16:holder
    ldr     r0, [r0, #0xc]
    ldr.w   r0, [r0, #NUMBER]
    bx      lr

    .balign 4
    .global rows
    .thumb_func
rows:                                   /* the function that turns a height in the picture into one of 480 rows loads the number itself, into r1 */
    push    {r0, lr}
    bl      number
    mov     r1, r0
    pop.w   {r0, lr}
    cmp     r1, #6                      /* Sony's next question, whose answer is used right behind the way back */
    b.w     rows_on

#ifdef AREA
    .balign 4
    .global area
    .thumb_func
area:                                   /* the function that hands a chosen area on loads it into r2 */
    push    {r0, lr}
    bl      number
    mov     r2, r0
    pop.w   {r0, lr}
#if AREA == 2
    strd    r2, r1, [sp, #4]            /* what stood here */
#endif
    b.w     area_on
#endif
    .balign 4
