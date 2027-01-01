/* The settings of TJpgDec for MicroSmalltalk. tjpgd.c and tjpgd.h are not changed; their license is at the top of tjpgd.c. */
#pragma once
#define JD_SZBUF 512
#define JD_FORMAT 0    /* 24 bits for each pixel; prims_draw.c makes them 16 */
#define JD_USE_SCALE 0
#define JD_TBLCLIP 0
#define JD_FASTDECODE 1
#define JD_DEFAULT_HUFFMAN 0
/* Our other code is checked for this. prims_draw.c turns the check on again. */
#pragma GCC diagnostic ignored "-Wshadow"
