# The port's three PES 6 referee rules (runtime/common/referee.c) as PSP code for a CWCheat.
# Data at 0x09E00000: +0 disable mask (1 strict, 2 ball, 4 side bias; 0 = all rules, the default),
# +4 ticket calls, +8 tickets created, +12 resolver calls, +16 calls with the rules applied.
# Arguments ($4-$11) reach the game's function untouched; only $1,$2,$3,$12-$15,$24,$25 are scratch.
    .set noreorder
    .set noat
    .text
    .equ DATA_HI, 0x09E0
    .equ SCENE, 0x089ECF88
    .equ REF, 0x090BAC96
    .equ ITO, 0x089C51A4 + 78 * 0x68 + 0x3E

# $2 = 1 in a match (scene 8 or 15), else 0
.macro MATCH out
    lui   $12, %hi(SCENE)
    lw    $12, %lo(SCENE)($12)
    addiu $13, $12, -8
    sltiu $13, $13, 1
    addiu $12, $12, -15
    sltiu $12, $12, 1
    or    \out, $12, $13
.endm

# Raise the referee bytes to 50 unless he is table entry 78; old values go to \at($sp).
# 24($sp) = 1 if something was saved.
.macro STRICT_IN
    sw    $0, 24($sp)
    lui   $12, DATA_HI
    lw    $12, 0($12)
    andi  $12, $12, 1
    bnez  $12, 9f
    nop
    lui   $12, %hi(REF)
    addiu $12, $12, %lo(REF)
    lui   $13, %hi(ITO)
    addiu $13, $13, %lo(ITO)
    addiu $14, $0, 36
1:  lbu   $15, 0($12)
    lbu   $24, 0($13)
    addiu $12, $12, 1
    addiu $13, $13, 1
    bne   $15, $24, 2f
    addiu $14, $14, -1
    bnez  $14, 1b
    nop
    b     9f
    nop
2:  addiu $14, $0, 1
    sw    $14, 24($sp)
    lui   $12, %hi(REF)
    addiu $12, $12, %lo(REF)
    .set  i, 0
    .irp  off, 0, 1, 3, 4, 5, 14, 15, 16, 17, 18
    lbu   $13, \off($12)
    sb    $13, 28 + i($sp)
    sltiu $14, $13, 50
    addiu $15, $0, 50
    movn  $13, $15, $14
    sb    $13, \off($12)
    .set  i, i + 1
    .endr
9:
.endm

.macro STRICT_OUT
    lw    $12, 24($sp)
    beqz  $12, 8f
    nop
    lui   $12, %hi(REF)
    addiu $12, $12, %lo(REF)
    .set  i, 0
    .irp  off, 0, 1, 3, 4, 5, 14, 15, 16, 17, 18
    lbu   $13, 28 + i($sp)
    sb    $13, \off($12)
    .set  i, i + 1
    .endr
8:
.endm

.macro COUNT off
    lui   $12, DATA_HI
    lw    $13, \off($12)
    addiu $13, $13, 1
    sw    $13, \off($12)
.endm

    .globl ticket_hook
ticket_hook:
    addiu $sp, $sp, -64
    sw    $31, 60($sp)
    COUNT 4
    MATCH $14
    bnez  $14, 1f
    nop
    jal   ticket_orig
    nop
    b     7f
    nop
1:  COUNT 16
    sw    $4, 40($sp)            # p1
    sw    $0, 44($sp)            # ball rule applied
    sw    $0, 52($sp)            # side bias applied
    lui   $12, DATA_HI
    lw    $12, 0($12)
    andi  $12, $12, 4
    bnez  $12, 2f
    nop
    lui   $13, 0x090C
    lbu   $14, -25584($13)       # 0x090B9C10
    sw    $14, 48($sp)
    sb    $0, -25584($13)
    addiu $14, $0, 1
    sw    $14, 52($sp)
2:  lui   $12, DATA_HI
    lw    $12, 0($12)
    andi  $12, $12, 2
    bnez  $12, 3f
    nop
    lui   $13, 0x08A3
    lbu   $14, -2535($13)        # 0x08A2F619: last player to touch the ball
    lbu   $15, 0($4)
    beq   $14, $15, 3f
    nop
    lhu   $14, 20($4)
    sw    $14, 56($sp)
    addiu $14, $0, 2
    sh    $14, 20($4)
    addiu $14, $0, 1
    sw    $14, 44($sp)
3:  STRICT_IN
    jal   ticket_orig
    nop
    STRICT_OUT
    lw    $12, 44($sp)
    beqz  $12, 4f
    lw    $13, 40($sp)
    lw    $14, 56($sp)
    sh    $14, 20($13)
4:  lw    $12, 52($sp)
    beqz  $12, 5f
    lui   $13, 0x090C
    lw    $14, 48($sp)
    sb    $14, -25584($13)
5:  beqz  $2, 7f
    nop
    COUNT 8
7:  lw    $31, 60($sp)
    jr    $31
    addiu $sp, $sp, 64

    .globl resolver_hook
resolver_hook:
    addiu $sp, $sp, -64
    sw    $31, 60($sp)
    COUNT 12
    MATCH $14
    bnez  $14, 1f
    nop
    jal   resolver_orig
    nop
    b     7f
    nop
1:  STRICT_IN
    jal   resolver_orig
    nop
    STRICT_OUT
7:  lw    $31, 60($sp)
    jr    $31
    addiu $sp, $sp, 64

# the two instructions each hook replaces, then back into the game's function
ticket_orig:
    addiu $sp, $sp, -96
    sw    $31, 60($sp)
    j     0x08FAEC88
    nop
resolver_orig:
    addiu $sp, $sp, -208
    sw    $31, 60($sp)
    j     0x08FB0B78
    nop
