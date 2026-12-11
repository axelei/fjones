/*
 * The inner drawing loops of r_draw.c in x86 assembly, for DOS (32 bit) and
 * for x86-64 with GCC or Clang. The C versions there are the reference: they
 * say what these do, other processors use them, and "fjones -drawtest"
 * checks that both draw exactly the same pixels. Change one, change both.
 *
 * Both word sizes share the loops. The differences are the names below: how a
 * global is reached, how wide a pointer is, how a byte is loaded, and where
 * the values that don't change inside a loop live (spare registers on x86-64,
 * memory on 386, which has none to spare).
 *
 * The loops draw two pixels a turn, an odd one first, and are ordered so that
 * a 486 doesn't wait for a register it has only just written before using it
 * as an address, where that can be helped.
 *
 * Registers inside a loop (e.. or r.. as the word size is):
 *
 *            columns                        spans
 *   eax      the pixel (upper bits zero)    the pixel, or half of the index
 *   ecx      frac, 16.16                    index into the flat
 *   edx      index into the column          position, x and y packed
 *   ebx      colormap                       colormap
 *   ebp      frac step                      position step
 *   esi      the column's pixels            the flat's pixels
 *   edi      where to draw                  where to draw
 */

#define PASTE_(a, b) a##b
#define PASTE(a, b) PASTE_(a, b)
#define SYM(name) PASTE(__USER_LABEL_PREFIX__, name)

#define SCREEN_W 320

#ifdef __x86_64__

#define VAR(name) SYM(name)(%rip)
#define MOVP movq
#define ADDP addq
#define CMPP cmpq
#define PDEST %rdi
#define PSRC %rsi
#define PMAP %rbx
#define XAX %rax
#define XCX %rcx
#define XDX %rdx
#define MASK %r8d
#define END %r10
/* A byte into eax. A modern processor makes each write of al alone wait for
   the last one, which would draw the pixels one at a time. */
#define LOAD(from) movzbl from, %eax

#else

#define VAR(name) SYM(name)
#define MOVP movl
#define ADDP addl
#define CMPP cmpl
#define PDEST %edi
#define PSRC %esi
#define PMAP %ebx
#define XAX %eax
#define XCX %ecx
#define XDX %edx
#define MASK draw_mask
#define END draw_end
/* A byte into al; the rest of eax is already zero. A 486 takes three times
   as long to clear it as part of the load. */
#define LOAD(from) movb from, %al

        .section .bss
        .p2align 2
draw_mask:  .space 4
draw_end:   .space 4
draw_pitch: .space 4

#endif

        .text

/* Entry and exit. The registers saved are those either 64-bit calling
   convention, or the 32-bit one, wants kept. Windows also wants to be told,
   so that a crash report can walk up the stack. */
.macro ENTER name
        .p2align 4
        .globl \name
#if defined(__x86_64__) && defined(_WIN32)
        .seh_proc \name
\name:
        pushq %rbp
        .seh_pushreg %rbp
        pushq %rbx
        .seh_pushreg %rbx
        pushq %rsi
        .seh_pushreg %rsi
        pushq %rdi
        .seh_pushreg %rdi
        .seh_endprologue
#elif defined(__x86_64__)
\name:
        pushq %rbp
        pushq %rbx
        pushq %rsi
        pushq %rdi
#else
\name:
        pushl %ebp
        pushl %ebx
        pushl %esi
        pushl %edi
#endif
.endm

.macro LEAVE
#ifdef __x86_64__
        popq %rdi
        popq %rsi
        popq %rbx
        popq %rbp
#else
        popl %edi
        popl %esi
        popl %ebx
        popl %ebp
#endif
        ret
#if defined(__x86_64__) && defined(_WIN32)
        .seh_endproc
#endif
.endm

/* PDEST = ylookup[eax] + columnofs[edx]. They are arrays on DOS and pointers
   to arrays elsewhere (see VIEW_TABLE in r_local.h). Uses esi and edx. */
.macro DEST_ADDRESS
#if defined(FJ_PLATFORM_DOS)
        movl SYM(ylookup)(,%eax,4), %edi
        addl SYM(columnofs)(,%edx,4), %edi
#elif defined(__x86_64__)
        movq VAR(ylookup), %rdi
        movq (%rdi,%rax,8), %rdi
        movq VAR(columnofs), %rsi
        movslq (%rsi,%rdx,4), %rdx
        addq %rdx, %rdi
#else
#error "32-bit x86 other than DOS is not supported: build with -DFJ_ASM=OFF"
#endif
.endm

/* END = PDEST + eax */
.macro SET_END
#ifdef __x86_64__
        leaq (%rdi,%rax), END
#else
        addl %edi, %eax
        movl %eax, END
#endif
.endm

/* Writes the pixel in al `width` times, from PDEST + at. */
.macro STORE width, at
        movb %al, \at(PDEST)
        .if \width >= 2
        movb %al, \at+1(PDEST)
        .endif
        .if \width == 4
        movb %al, \at+2(PDEST)
        movb %al, \at+3(PDEST)
        .endif
.endm

/* Down a row, when the rows are not SCREEN_W apart. */
.macro NEXT_ROW
#ifdef __x86_64__
        addq %r9, %rdi
#else
        addl draw_pitch, %edi
#endif
.endm

/*
 * A column: dc_yl..dc_yh of screen column dc_x, `width` pixels wide (the
 * detail level). fixed: the rows are SCREEN_W bytes apart, else r_pitch.
 *
 *     do { pixel = colormap[source[(frac >> 16) & mask]]; frac += step; }
 */
.macro COLUMN name, width, fixed
        ENTER \name
        movl VAR(dc_yh), %ecx
        movl VAR(dc_yl), %eax
        subl %eax, %ecx
        js 9f
        incl %ecx                       /* pixels to draw */
        movl %ecx, %ebp
        movl VAR(dc_x), %edx
        DEST_ADDRESS

        /* end = dest + pixels * pitch */
        .if \fixed
        imull $SCREEN_W, %ebp, %edx
        .else
#ifdef __x86_64__
        movslq VAR(r_pitch), %r9
        movl %r9d, %edx
#else
        movl VAR(r_pitch), %edx
        movl %edx, draw_pitch
#endif
        imull %ebp, %edx
        .endif
        movl VAR(dc_mask), %ecx
        movl %ecx, MASK

        /* frac = texturemid + (yl - centery) * iscale */
        subl VAR(centery), %eax
        imull VAR(dc_iscale), %eax
        addl VAR(dc_texturemid), %eax
        movl %eax, %ecx
        movl %edx, %eax
        SET_END

        testl $1, %ebp                  /* mov doesn't touch the flags */
        movl VAR(dc_iscale), %ebp
        MOVP VAR(dc_source), PSRC
        MOVP VAR(dc_colormap), PMAP
        movl $0, %eax
        jz 1f

        /* the odd pixel */
        movl %ecx, %edx
        shrl $16, %edx
        andl MASK, %edx
        addl %ebp, %ecx
        LOAD((PSRC,XDX))
        LOAD((PMAP,XAX))
        STORE \width, 0
        .if \fixed
        ADDP $SCREEN_W, PDEST
        .else
        NEXT_ROW
        .endif
        CMPP END, PDEST
        je 9f

        .p2align 4
1:      movl %ecx, %edx
        addl %ebp, %ecx
        shrl $16, %edx
        andl MASK, %edx
        LOAD((PSRC,XDX))
        movl %ecx, %edx
        addl %ebp, %ecx
        LOAD((PMAP,XAX))
        shrl $16, %edx
        STORE \width, 0
        andl MASK, %edx
        .if \fixed
        LOAD((PSRC,XDX))
        ADDP $2*SCREEN_W, PDEST
        LOAD((PMAP,XAX))
        STORE \width, -SCREEN_W
        .else
        NEXT_ROW
        LOAD((PSRC,XDX))
        LOAD((PMAP,XAX))
        STORE \width, 0
        NEXT_ROW
        .endif
        CMPP END, PDEST
        jne 1b
9:      LEAVE
.endm

/* The flat coordinates packed in one register: x in the top 6 bits (with 10
   of fraction), y in the low 16. As SPAN_SETUP. Uses eax. */
.macro PACK xvar, yvar, into
        movl \xvar, \into
        shll $10, \into
        andl $0xffff0000, \into
        movl \yvar, %eax
        sarl $6, %eax
        andl $0xffff, %eax
        orl %eax, \into
.endm

/*
 * A span: columns ds_x1..ds_x2 of screen row ds_y, `width` pixels each.
 *
 *     do { spot = ((position >> 4) & 0x0fc0) | (position >> 26);
 *          pixel = colormap[source[spot]]; position += step; }
 */
.macro SPAN name, width
        ENTER \name
        movl VAR(ds_y), %eax
        movl VAR(ds_x1), %edx
        DEST_ADDRESS
        movl VAR(ds_x2), %ecx
        subl VAR(ds_x1), %ecx
        incl %ecx                       /* pixels to draw */
        imull $\width, %ecx, %eax
        SET_END

        PACK VAR(ds_xfrac), VAR(ds_yfrac), %edx
        PACK VAR(ds_xstep), VAR(ds_ystep), %ebp

        testl $1, %ecx                  /* mov doesn't touch the flags */
        MOVP VAR(ds_source), PSRC
        MOVP VAR(ds_colormap), PMAP
        jz 1f

        /* the odd pixel */
        movl %edx, %ecx
        movl %edx, %eax
        shrl $4, %ecx
        shrl $26, %eax                  /* leaves the upper bits zero */
        andl $0x0fc0, %ecx
        addl %ebp, %edx
        orl %eax, %ecx
        LOAD((PSRC,XCX))
        LOAD((PMAP,XAX))
        STORE \width, 0
        ADDP $\width, PDEST
        CMPP END, PDEST
        je 9f

        .p2align 4
1:      movl %edx, %ecx
        movl %edx, %eax
        shrl $4, %ecx
        shrl $26, %eax
        andl $0x0fc0, %ecx
        addl %ebp, %edx
        orl %eax, %ecx
        ADDP $2*\width, PDEST
        LOAD((PSRC,XCX))
        movl %edx, %ecx
        LOAD((PMAP,XAX))
        shrl $4, %ecx
        STORE \width, -2*\width
        movl %edx, %eax
        shrl $26, %eax
        andl $0x0fc0, %ecx
        addl %ebp, %edx
        orl %eax, %ecx
        LOAD((PSRC,XCX))
        CMPP END, PDEST                 /* the movs keep the flags for jne */
        LOAD((PMAP,XAX))
        STORE \width, -\width
        jne 1b
9:      LEAVE
.endm

        COLUMN SYM(asm_column_high), 1, 1
        COLUMN SYM(asm_column_low), 2, 1
        COLUMN SYM(asm_column_potato), 4, 1
        COLUMN SYM(asm_column_high_any), 1, 0
        COLUMN SYM(asm_column_low_any), 2, 0
        COLUMN SYM(asm_column_potato_any), 4, 0

        SPAN SYM(asm_span_high), 1
        SPAN SYM(asm_span_low), 2
        SPAN SYM(asm_span_potato), 4

#if defined(__linux__) && defined(__ELF__)
        .section .note.GNU-stack, "", @progbits
#endif
