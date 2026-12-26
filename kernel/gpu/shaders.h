#ifndef VIBEOS_GPU_SHADERS_H
#define VIBEOS_GPU_SHADERS_H

#include "constants.h"

/* VirGL takes NUL-terminated TGSI text and compiles it in the rendering
 * context. Vertex IDs 0, 1, 2 yield UVs (0,0), (2,0), (0,2). This oversized
 * triangle covers the viewport without a diagonal seam or a vertex buffer.
 * The sampler and color attachment both have their Y origin at top.
 *
 * Rotate a planar desktop around its Y axis with perspective foreshortening.
 * Compute the inverse map at the three vertices, saving the divide until
 * after interpolation. For screen NDC (x,y), rotation cosine c, sine scaled
 * by focal length k, and camera distance d, the desktop coordinates are
 * (x*d, y*c*d)/(c - k*x). This also covers the revealed backdrop in one draw.
 */
static const char virgl_vs[] =
    "VERT\n"
    "DCL SV[0], VERTEXID\n"
    "DCL OUT[0], POSITION\n"
    "DCL OUT[1], GENERIC[0]\n"
    "DCL CONST[0..1]\n"
    "DCL TEMP[0..3]\n"
    "IMM[0] UINT32 {1, 2, 0, 0}\n"
    "IMM[1] FLT32 {2.0, 1.0, 0.0, 0.0}\n"
    "IMM[2] FLT32 {-1.0, -1.0, 0.0, 1.0}\n"
    "IMM[3] FLT32 {0.68, 0.36, 0.32, 0.5}\n"
    "AND TEMP[0], SV[0].xxxx, IMM[0]\n"
    "U2F TEMP[0], TEMP[0]\n"
    "MUL TEMP[0], TEMP[0], IMM[1]\n"
    "MAD TEMP[1], TEMP[0], IMM[1].xxxx, IMM[2]\n"
    "MOV OUT[0], TEMP[1]\n"
    "MUL TEMP[2].x, CONST[1].xxxx, IMM[3].xxxx\n"
    "COS TEMP[2].y, TEMP[2].xxxx\n"
    "SIN TEMP[2].z, TEMP[2].xxxx\n"
    "MUL TEMP[2].z, TEMP[2].zzzz, IMM[3].yyyy\n"
    "MAD TEMP[2].w, |CONST[1].xxxx|, IMM[3].zzzz, IMM[1].yyyy\n"
    "MAD TEMP[3].z, -TEMP[2].zzzz, TEMP[1].xxxx, TEMP[2].yyyy\n"
    "MUL TEMP[3].xy, TEMP[1], TEMP[2].wwww\n"
    "MUL TEMP[3].y, TEMP[3].yyyy, TEMP[2].yyyy\n"
    "ADD TEMP[3].xy, TEMP[3], TEMP[3].zzzz\n"
    "MUL OUT[1].xy, TEMP[3], IMM[3].wwww\n"
    "MOV OUT[1].z, TEMP[3].zzzz\n"
    "MOV OUT[1].w, IMM[1].zzzz\n"
    "END\n";

/* The layer pass uses the same triangle, without tilt, and a destination
 * scissor. CONST[0].xy supplies the inverse translation in texture units.
 * A flat desktop has a glass marker but no transparency. Windows carry
 * premultiplied RGB and inverse alpha tags, with 0 and 255 both opaque
 * and 254 reserved for a hole. Discard holes to retain the color AND mask
 * below them. Separate blend factors replace the mask with the top layer's
 * opacity while compositing its color over the previous layers. */
static const char virgl_fs_layer[] =
    "FRAG\n"
    "DCL IN[0], GENERIC[0], PERSPECTIVE\n"
    "DCL OUT[0], COLOR\n"
    "DCL SAMP[0]\n"
    "DCL SVIEW[0], 2D, FLOAT\n"
    "DCL CONST[0]\n"
    "DCL TEMP[0..1]\n"
    "IMM[0] FLT32 {1.0, 0.99607843, 0.50196078, 0.00196}\n"
    "ADD TEMP[0].xy, IN[0], CONST[0]\n"
    "TEX TEMP[1], TEMP[0], SAMP[0], 2D\n"
    "IF CONST[0].zzzz\n"
    "ADD TEMP[0].x, TEMP[1].wwww, -IMM[0].zzzz\n"
    "FSLT TEMP[0].x, |TEMP[0].xxxx|, IMM[0].wwww\n"
    "UCMP TEMP[1].w, TEMP[0].xxxx, IMM[0].zzzz, IMM[0].xxxx\n"
    "ELSE\n"
    "ADD TEMP[0].x, TEMP[1].wwww, -IMM[0].yyyy\n"
    "ADD TEMP[0].x, |TEMP[0].xxxx|, -IMM[0].wwww\n"
    "KILL_IF TEMP[0].xxxx\n"
    "ADD TEMP[0].x, IMM[0].xxxx, -TEMP[1].wwww\n"
    "FSLT TEMP[0].y, TEMP[0].xxxx, IMM[0].wwww\n"
    "UCMP TEMP[1].w, TEMP[0].yyyy, IMM[0].xxxx, TEMP[0].xxxx\n"
    "ENDIF\n"
    "MOV OUT[0], TEMP[1]\n"
    "END\n";

/* Replace a tap hitting another tag (glyph, icon, cursor, edge) with the
 * center texel to keep text sharp. Explicit LOD keeps conditional sampling
 * independent of derivatives. Bilinear taps at ±1.5 pixels combine adjacent
 * samples. Each axial tap contributes two pixels and each corner four, so
 * eight taps plus the center produce a 5x5 box filter on uniform glass.
 * IMM[0].zw is 128/255 and just under half a tag step for roundoff. */
#define GLASS_TAP(pair, weight) \
    "MAD TEMP[3].xy, CONST[0], IMM[1]." #pair #pair ", TEMP[1]\n" \
    "TXL TEMP[4], TEMP[3], SAMP[1], 2D\n" \
    "ADD TEMP[5].x, TEMP[4].wwww, -TEMP[0].wwww\n" \
    "FSLT TEMP[5].x, |TEMP[5].xxxx|, IMM[0].wwww\n" \
    "UCMP TEMP[4].xyz, TEMP[5].xxxx, TEMP[4], TEMP[0]\n" \
    "MAD TEMP[2].xyz, TEMP[4], IMM[2]." #weight ", TEMP[2]\n"

static const char virgl_fs[] =
    "FRAG\n"
    "DCL IN[0], GENERIC[0], PERSPECTIVE\n"
    "DCL OUT[0], COLOR\n"
    "DCL SAMP[0]\n"
    "DCL SAMP[1]\n"
    "DCL SVIEW[0], 2D, FLOAT\n"
    "DCL SVIEW[1], 2D, FLOAT\n"
    "DCL CONST[0..1]\n"
    "DCL TEMP[0..5]\n"
    "IMM[0] FLT32 {0.0, 0.5, 0.5019608, 0.00196}\n"
    "IMM[1] FLT32 {-1.5, 0.0, 1.5, 0.498}\n"
    "IMM[2] FLT32 {0.04, 4.0, 2.0, 1.0}\n"
    "IMM[3] FLT32 {3.5, 2.5, -2.1, 0.0}\n"
    "IMM[4] FLT32 {0.0470588, 0.0862745, 0.1490196, 1.0}\n"
    "RCP TEMP[1].z, IN[0].zzzz\n"
    "MUL TEMP[1].xy, IN[0], TEMP[1].zzzz\n"
    /* Keep tags discrete even when the projected content is filtered. */
    "MOV TEMP[1].w, IMM[0].xxxx\n"
    "TEX TEMP[0], TEMP[1], SAMP[0], 2D\n"
    "IF CONST[1].xxxx\n"
    "TXL TEMP[4], TEMP[1], SAMP[1], 2D\n"
    "MOV TEMP[0].xyz, TEMP[4]\n"
    "ENDIF\n"
    /* The layer pass stores opacity. Reject coverage edges of antialiased
     * glyphs and shadows before applying glass effects. Derivatives operate
     * on the nearest tag, even while colors use bilinear filtering. */
    "IF CONST[1].yyyy\n"
    "ADD TEMP[2].x, TEMP[0].wwww, -IMM[0].yyyy\n"
    "FSLT TEMP[2].x, |TEMP[2].xxxx|, IMM[1].wwww\n"
    "DDX TEMP[3].x, TEMP[0].wwww\n"
    "DDY TEMP[3].y, TEMP[0].wwww\n"
    "MAX TEMP[3].x, |TEMP[3].xxxx|, |TEMP[3].yyyy|\n"
    "FSLT TEMP[3].x, TEMP[3].xxxx, IMM[0].wwww\n"
    "AND TEMP[2].x, TEMP[2].xxxx, TEMP[3].xxxx\n"
    "ELSE\n"
    /* Direct frames use only the 0x80 marker. */
    "ADD TEMP[2].x, TEMP[0].wwww, -IMM[0].zzzz\n"
    "FSLT TEMP[2].x, |TEMP[2].xxxx|, IMM[0].wwww\n"
    "ENDIF\n"
    "UIF TEMP[2].xxxx\n"
    "MOV TEMP[2].xyz, TEMP[0]\n"
    "MOV TEMP[3].zw, IMM[0].xxxx\n"
    GLASS_TAP(xx, yyyy) GLASS_TAP(yx, zzzz) GLASS_TAP(zx, yyyy)
    GLASS_TAP(xy, zzzz)                     GLASS_TAP(zy, zzzz)
    GLASS_TAP(xz, yyyy) GLASS_TAP(yz, zzzz) GLASS_TAP(zz, yyyy)
    "MUL TEMP[2].xyz, TEMP[2], IMM[2].xxxx\n"
    "LRP TEMP[0].xyz, CONST[0].zzzz, TEMP[2], TEMP[0]\n"
    /* The specular band sweeps across the glass as it turns. */
    "DP2 TEMP[3].x, TEMP[1], IMM[3]\n"
    "ADD TEMP[3].x, TEMP[3].xxxx, IMM[3].zzzz\n"
    "MAD TEMP[3].x, CONST[1].xxxx, IMM[0].yyyy, TEMP[3].xxxx\n"
    "MAD_SAT TEMP[3].x, -TEMP[3].xxxx, TEMP[3].xxxx, IMM[2].wwww\n"
    "MUL TEMP[3].x, TEMP[3].xxxx, TEMP[3].xxxx\n"
    "MAD_SAT TEMP[0].xyz, TEMP[3].xxxx, CONST[0].wwww, TEMP[0]\n"
    "ENDIF\n"
    /* Blend one screen pixel across the tilted silhouette. The UV
     * derivatives account for perspective shrinking the far side. */
    "IF CONST[1].xxxx\n"
    "DDX TEMP[2].xy, TEMP[1]\n"
    "DDY TEMP[3].xy, TEMP[1]\n"
    "MAX TEMP[2].xy, |TEMP[2]|, |TEMP[3]|\n"
    "ADD TEMP[3].xy, TEMP[1], -IMM[0].yyyy\n"
    "ADD TEMP[3].xy, IMM[0].yyyy, -|TEMP[3]|\n"
    "DIV TEMP[3].xy, TEMP[3], TEMP[2]\n"
    "ADD_SAT TEMP[3].xy, TEMP[3], IMM[0].yyyy\n"
    "MUL TEMP[3].x, TEMP[3].xxxx, TEMP[3].yyyy\n"
    "LRP TEMP[0].xyz, TEMP[3].xxxx, TEMP[0], IMM[4]\n"
    "ENDIF\n"
    "MOV OUT[0].xyz, TEMP[0]\n"
    "MOV OUT[0].w, IMM[4].wwww\n"
    "END\n";

#undef GLASS_TAP
#endif
