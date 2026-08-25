/* theme.h — palette, metrics and font ids for the Hermes console.
 *
 * Visual target: Green phosphor CRT monochrome aesthetic with amber highlights.
 * Near-black dark green ground, bright glowing green phosphor typography and chrome,
 * warm amber accent for tooling/status. */
#ifndef HERMES_THEME_H
#define HERMES_THEME_H

#include "../vendor/clay.h"

#define RGB8(r, g, b)      ((Clay_Color) { (float)(r), (float)(g), (float)(b), 255.0f })
#define RGBA8(r, g, b, a)  ((Clay_Color) { (float)(r), (float)(g), (float)(b), (float)(a) })

/* -- ground ------------------------------------------------------------- */
#define C_VOID        RGB8(  4,  12,   6)   /* near-black dark green CRT ground */
#define C_PANEL       RGB8(  8,  24,  12)   /* dark green panel fill            */
#define C_PANEL_HI    RGB8( 14,  40,  20)   /* raised / hovered panel           */
#define C_WELL        RGB8(  6,  18,   9)   /* sunken input well                */
#define C_LINE        RGB8( 20,  60,  30)   /* green hairline divider           */
#define C_LINE_SOFT   RGB8( 12,  36,  18)

/* -- green phosphor ----------------------------------------------------- */
#define C_GREEN       RGB8( 57, 255, 136)   /* bright phosphor green primary accent */
#define C_GREEN_DIM   RGB8( 28, 140,  75)
#define C_AMBER       RGB8(255, 176,  32)   /* warm orange/amber active accent     */
#define C_CYAN        RGB8( 57, 255, 136)   /* remapped to bright phosphor green   */
#define C_CYAN_DIM    RGB8( 28, 140,  75)
#define C_MAGENTA     RGB8( 57, 255, 136)   /* remapped to bright phosphor green   */
#define C_MAGENTA_DIM RGB8( 28, 140,  75)
#define C_VIOLET      RGB8( 57, 255, 136)   /* remapped to bright phosphor green   */
#define C_RED         RGB8(255,  70,  70)

/* -- type --------------------------------------------------------------- */
#define C_TEXT        RGB8(180, 255, 200)   /* glowing phosphor text               */
#define C_TEXT_MUTE   RGB8( 90, 180, 110)
#define C_TEXT_FAINT  RGB8( 45, 110,  60)

/* Font slots — index into the HFONT array handed to the GDI renderer. */
enum {
    F_BODY = 0,     /* 15px  transcript body                */
    F_BOLD,         /* 15px  bold — speaker names           */
    F_SMALL,        /* 12px  labels, metadata               */
    F_SMALL_BOLD,   /* 12px  bold — section headers         */
    F_TITLE,        /* 22px  wordmark                       */
    F_MONO,         /* 13px  tool output, code              */
    F_COUNT
};

/* -- metrics ------------------------------------------------------------ */
#define M_SIDEBAR_W    248
#define M_RAIL_W       260
#define M_HEADER_H      52
#define M_SUBHEADER_H   26
#define M_TABS_H        30
#define M_COMPOSER_H   104
#define M_BOTTOMBAR_H   30
#define M_QUEUE_H       24
#define M_GUTTER        12
#define M_PAD           14
#define M_RADIUS         6

#define R_ALL(n)  ((Clay_CornerRadius) { (float)(n), (float)(n), (float)(n), (float)(n) })

#endif /* HERMES_THEME_H */
