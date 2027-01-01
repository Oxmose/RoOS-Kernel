#include <IOCTL.h>
#include <stdint.h>
#include <TimerManager.h>

/* 256-entry signed 8.8 fixed-point sine table (-256 to +256) */
static const int16_t skSinTable[256] = {
     0,    6,   13,   19,   25,   31,   38,   44,   50,   56,   62,   68,   74,   80,   86,   92,
    98,  104,  109,  115,  121,  126,  132,  137,  142,  147,  152,  157,  162,  167,  172,  177,
   181,  185,  190,  194,  198,  202,  206,  209,  213,  216,  220,  223,  226,  229,  231,  234,
   237,  239,  241,  243,  245,  247,  248,  250,  251,  252,  253,  254,  255,  255,  256,  256,
   256,  256,  256,  255,  255,  254,  253,  252,  251,  250,  248,  247,  245,  243,  241,  239,
   237,  234,  231,  229,  226,  223,  220,  216,  213,  209,  206,  202,  198,  194,  190,  185,
   181,  177,  172,  167,  162,  157,  152,  147,  142,  137,  132,  126,  121,  115,  109,  104,
    98,   92,   86,   80,   74,   68,   62,   56,   50,   44,   38,   31,   25,   19,  13,    6,
     0,   -6,  -13,  -19,  -25,  -31,  -38,  -44,  -50,  -56,  -62,  -68,  -74,  -80,  -86,  -92,
   -98, -104, -109, -115, -121, -126, -132, -137, -142, -147, -152, -157, -162, -167, -172, -177,
  -181, -185, -190, -194, -198, -202, -206, -209, -213, -216, -220, -223, -226, -229, -231, -234,
  -237, -239, -241, -243, -245, -247, -248, -250, -251, -252, -253, -254, -255, -255, -256, -256,
  -256, -256, -256, -255, -255, -254, -253, -252, -251, -250, -248, -247, -245, -243, -241, -239,
  -237, -234, -231, -229, -226, -223, -220, -216, -213, -209, -206, -202, -198, -194, -190, -185,
  -181, -177, -172, -167, -162, -157, -152, -147, -142, -137, -132, -126, -121, -115, -109, -104,
   -98,  -92,  -86,  -80,  -74,  -68,  -62,  -56,  -50,  -44,  -38,  -31,  -25,  -19,  -13,   -6
};
/* 5x7 HUD Glyph Set (36 entries: 0..9 = digits, 10..35 = A..Z, 36 = ':', 37 = '-', 38 = ' ') */
static const uint8_t skHudFont[39][7] = {
  {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}, /* 0 (0) */
  {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}, /* 1 (1) */
  {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}, /* 2 (2) */
  {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E}, /* 3 (3) */
  {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}, /* 4 (4) */
  {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}, /* 5 (5) */
  {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}, /* 6 (6) */
  {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}, /* 7 (7) */
  {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}, /* 8 (8) */
  {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}, /* 9 (9) */
  {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, /* A (10) */
  {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E}, /* B (11) */
  {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}, /* C (12) */
  {0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C}, /* D (13) */
  {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}, /* E (14) */
  {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10}, /* F (15) */
  {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F}, /* G (16) */
  {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, /* H (17) */
  {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}, /* I (18) */
  {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C}, /* J (19) */
  {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}, /* K (20) */
  {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F}, /* L (21) */
  {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}, /* M (22) */
  {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11}, /* N (23) */
  {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, /* O (24) */
  {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}, /* P (25) */
  {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D}, /* Q (26) */
  {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11}, /* R (27) */
  {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}, /* S (28) */
  {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}, /* T (29) */
  {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, /* U (30) */
  {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04}, /* V (31) */
  {0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11}, /* W (32) */
  {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11}, /* X (33) */
  {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04}, /* Y (34) */
  {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F}, /* Z (35) */
  {0x00, 0x04, 0x04, 0x00, 0x04, 0x04, 0x00}, /* : (36) */
  {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00}, /* - (37) */
  {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}  /* ' ' (38) */
};
/* Subdivided Semi-Transparent Chrome Cube: 6 faces x (12x12) = 864 quads / 1,728 tris */
#define CUBE_SUBDIV       8U   /* Was 8U -> smoother specular & environment reflections */
#define CUBE_FACE_VERTS   ((CUBE_SUBDIV + 1U) * (CUBE_SUBDIV + 1U))
#define CUBE_FACE_QUADS   (CUBE_SUBDIV * CUBE_SUBDIV)
#define CUBE_VERTS        (6U * CUBE_FACE_VERTS)
#define CUBE_QUADS        (6U * CUBE_FACE_QUADS)

/* 2 Nested Gyroscope Rings (Tori): 2 x (48x16) = 1,536 verts / 1,536 quads / 3,072 tris */
#define GYRO_RINGS        2U
#define GYRO_STEPS        48U   /* Was 28U -> major ring segments */
#define GYRO_SIDES        16U   /* Was 8U  -> tube cross-section segments */
#define GYRO_PER_RING     (GYRO_STEPS * GYRO_SIDES)
#define GYRO_VERTS        (GYRO_RINGS * GYRO_PER_RING)

#define TOTAL_SCENE_VERTS (CUBE_VERTS + GYRO_VERTS) /* 934 */
#define TOTAL_SCENE_QUADS (CUBE_QUADS + GYRO_VERTS) /* 832 -> 1664 tris */
#define STAR_COUNT        140U
#define SPARKLINE_LEN     96U

/* Screen Resolution (change to 1280x1024, 1600x1200, or 1920x1080 as supported by VBE) */
#define DEMO_WIDTH        1280U
#define DEMO_HEIGHT       1024U

typedef struct
{
  int32_t x;
  int32_t y;
  int32_t z;
} S_Vec3;

typedef struct
{
  int32_t x;
  int32_t y;
} S_ScreenPt;

typedef struct
{
  int32_t r;
  int32_t g;
  int32_t b;
} S_Rgb;

typedef struct
{
  int32_t x;
  int32_t y;
  int32_t r;
  int32_t g;
  int32_t b;
} S_GouraudVert;

typedef struct
{
  uint16_t v0;
  uint16_t v1;
  uint16_t v2;
  uint16_t v3;
  int32_t  avgZ;
  uint8_t  isGlass;
} S_RenderQuad;

typedef struct
{
  volatile bool     running;
  volatile bool     quitRequested;
  volatile bool     paused;
  volatile bool     reflEnabled;
  volatile uint32_t shaderMode;
  volatile int32_t  warpSpeed;
  volatile int32_t  camYaw;
  volatile int32_t  horizonOffset;
  volatile uint8_t  manualPitch;
  volatile uint8_t  manualYaw;
} S_InputState;

typedef struct
{
  S_Vec3       gyroBaseVerts[GYRO_VERTS];
  S_Vec3       gyroBaseNormals[GYRO_VERTS];
  S_Vec3       rotVerts[TOTAL_SCENE_VERTS];
  S_Vec3       rotNormals[TOTAL_SCENE_VERTS];
  S_ScreenPt   mainProj[TOTAL_SCENE_VERTS];
  S_ScreenPt   reflProj[TOTAL_SCENE_VERTS];
  S_Rgb        vertColors[TOTAL_SCENE_VERTS];
  S_RenderQuad quads[TOTAL_SCENE_QUADS];
  S_RenderQuad quadsScratch[TOTAL_SCENE_QUADS];
  S_Vec3       stars[STAR_COUNT];
  uint8_t      frameHistory[SPARKLINE_LEN];
} S_SceneBuffers;
static uint64_t _ParseDurationSec(const char* kpArgs, uint64_t defaultSec)
{
  uint64_t val   = 0;
  bool     found = false;

  if (kpArgs != NULL)
  {
    while (*kpArgs == ' ' || *kpArgs == '\t')
    {
      ++kpArgs;
    }
    while (*kpArgs >= '0' && *kpArgs <= '9')
    {
      val = (val * 10ULL) + (uint64_t)(*kpArgs - '0');
      found = true;
      ++kpArgs;
    }
  }

  if (found == false || val == 0ULL)
  {
    return defaultSec;
  }
  return val;
}

static uint32_t _ISqrt32(uint32_t num)
{
  uint32_t res = 0;
  uint32_t bit = 1U << 30;
  while (bit > num)
  {
    bit >>= 2;
  }
  while (bit != 0U)
  {
    if (num >= res + bit)
    {
      num -= res + bit;
      res = (res >> 1) + bit;
    }
    else
    {
      res >>= 1;
    }
    bit >>= 2;
  }
  return res;
}

static S_Vec3 _RotateVec3(S_Vec3 v, uint8_t ax, uint8_t ay, uint8_t az)
{
  int32_t sinX = skSinTable[ax];
  int32_t cosX = skSinTable[(ax + 64U) & 0xFFU];
  int32_t sinY = skSinTable[ay];
  int32_t cosY = skSinTable[(ay + 64U) & 0xFFU];
  int32_t sinZ = skSinTable[az];
  int32_t cosZ = skSinTable[(az + 64U) & 0xFFU];

  int32_t y1 = (v.y * cosX - v.z * sinX) >> 8;
  int32_t z1 = (v.y * sinX + v.z * cosX) >> 8;

  int32_t x2 = (v.x * cosY + z1 * sinY) >> 8;
  int32_t z2 = (-v.x * sinY + z1 * cosY) >> 8;

  S_Vec3 out;
  out.x = (x2 * cosZ - y1 * sinZ) >> 8;
  out.y = (x2 * sinZ + y1 * cosZ) >> 8;
  out.z = z2;
  return out;
}

static void _SortQuadsBackToFront(S_RenderQuad* pQuads, S_RenderQuad* pScratch, uint32_t count)
{
  uint16_t hist[256];

  /* Pass 1: Low byte (descending back-to-front) */
  memset(hist, 0, sizeof(hist));
  for (uint32_t i = 0U; i < count; ++i)
  {
    uint16_t key = (uint16_t)(pQuads[i].avgZ + 32768);
    ++hist[key & 0xFFU];
  }
  uint16_t sum = 0U;
  for (int32_t b = 255; b >= 0; --b)
  {
    uint16_t c = hist[b];
    hist[b]    = sum;
    sum        = (uint16_t)(sum + c);
  }
  for (uint32_t i = 0U; i < count; ++i)
  {
    uint16_t key          = (uint16_t)(pQuads[i].avgZ + 32768);
    pScratch[hist[key & 0xFFU]++] = pQuads[i];
  }

  /* Pass 2: High byte (descending back-to-front) */
  memset(hist, 0, sizeof(hist));
  for (uint32_t i = 0U; i < count; ++i)
  {
    uint16_t key = (uint16_t)(pScratch[i].avgZ + 32768);
    ++hist[(key >> 8) & 0xFFU];
  }
  sum = 0U;
  for (int32_t b = 255; b >= 0; --b)
  {
    uint16_t c = hist[b];
    hist[b]    = sum;
    sum        = (uint16_t)(sum + c);
  }
  for (uint32_t i = 0U; i < count; ++i)
  {
    uint16_t key                  = (uint16_t)(pScratch[i].avgZ + 32768);
    pQuads[hist[(key >> 8) & 0xFFU]++] = pScratch[i];
  }
}
static void _FillGouraudTriangleClipped(uint32_t* pBmp, uint32_t w, uint32_t h,
                                        int32_t minY, int32_t maxY, bool isGlass,
                                        S_GouraudVert v0, S_GouraudVert v1, S_GouraudVert v2)
{
  S_GouraudVert tmp;

  if (v0.y > v1.y) { tmp = v0; v0 = v1; v1 = tmp; }
  if (v1.y > v2.y) { tmp = v1; v1 = v2; v2 = tmp; }
  if (v0.y > v1.y) { tmp = v0; v0 = v1; v1 = tmp; }

  int32_t totalHeight = v2.y - v0.y;
  if (totalHeight <= 0)
  {
    return;
  }

  int32_t startY = (v0.y < minY) ? minY : v0.y;
  int32_t endY   = (v2.y > maxY) ? maxY : v2.y;

  for (int32_t y = startY; y <= endY; ++y)
  {
    if ((uint32_t)y >= h)
    {
      continue;
    }

    bool    secondHalf = (y > v1.y) || (v1.y == v0.y);
    int32_t segHeight  = secondHalf ? (v2.y - v1.y) : (v1.y - v0.y);
    if (segHeight <= 0)
    {
      continue;
    }

    int32_t dyTotal = y - v0.y;
    int32_t dySeg   = secondHalf ? (y - v1.y) : (y - v0.y);

    int32_t xa = v0.x + ((v2.x - v0.x) * dyTotal) / totalHeight;
    int32_t ra = v0.r + ((v2.r - v0.r) * dyTotal) / totalHeight;
    int32_t ga = v0.g + ((v2.g - v0.g) * dyTotal) / totalHeight;
    int32_t ba = v0.b + ((v2.b - v0.b) * dyTotal) / totalHeight;

    int32_t xb, rb, gb, bb;
    if (secondHalf)
    {
      xb = v1.x + ((v2.x - v1.x) * dySeg) / segHeight;
      rb = v1.r + ((v2.r - v1.r) * dySeg) / segHeight;
      gb = v1.g + ((v2.g - v1.g) * dySeg) / segHeight;
      bb = v1.b + ((v2.b - v1.b) * dySeg) / segHeight;
    }
    else
    {
      xb = v0.x + ((v1.x - v0.x) * dySeg) / segHeight;
      rb = v0.r + ((v1.r - v0.r) * dySeg) / segHeight;
      gb = v0.g + ((v1.g - v0.g) * dySeg) / segHeight;
      bb = v0.b + ((v1.b - v0.b) * dySeg) / segHeight;
    }
    if (xa > xb)
    {
      int32_t t;
      t = xa; xa = xb; xb = t;
      t = ra; ra = rb; rb = t;
      t = ga; ga = gb; gb = t;
      t = ba; ba = bb; bb = t;
    }

    int32_t span = xb - xa;
    if (span <= 0)
    {
      if ((uint32_t)xa < w)
      {
        pBmp[(uint32_t)y * w + (uint32_t)xa] =
          0xFF000000U | ((uint32_t)ra << 16) | ((uint32_t)ga << 8) | (uint32_t)ba;
      }
      continue;
    }

    int32_t dr = ((rb - ra) << 16) / span;
    int32_t dg = ((gb - ga) << 16) / span;
    int32_t db = ((bb - ba) << 16) / span;

    int32_t curR = ra << 16;
    int32_t curG = ga << 16;
    int32_t curB = ba << 16;

    if (xa < 0)
    {
      curR += dr * (-xa);
      curG += dg * (-xa);
      curB += db * (-xa);
      xa = 0;
    }
    if (xb >= (int32_t)w)
    {
      xb = (int32_t)w - 1;
    }

    uint32_t* rowPtr = &pBmp[(uint32_t)y * w];
    if (isGlass)
    {
      for (int32_t x = xa; x <= xb; ++x)
      {
        uint32_t dst = rowPtr[x];
        uint32_t sr  = ((uint32_t)curR >> 16);
        uint32_t sg  = ((uint32_t)curG >> 16);
        uint32_t sb  = ((uint32_t)curB >> 16);

        uint32_t r = (((dst >> 16) & 0xFFU) >> 1) + ((sr * 155U) >> 8);
        uint32_t g = (((dst >> 8)  & 0xFFU) >> 1) + ((sg * 155U) >> 8);
        uint32_t b = ((dst & 0xFFU) >> 1)         + ((sb * 155U) >> 8);

        if (r > 255U) r = 255U;
        if (g > 255U) g = 255U;
        if (b > 255U) b = 255U;

        rowPtr[x] = 0xFF000000U | (r << 16) | (g << 8) | b;
        curR += dr;
        curG += dg;
        curB += db;
      }
    }
    else
    {
      for (int32_t x = xa; x <= xb; ++x)
      {
        rowPtr[x] = 0xFF000000U |
                    (((uint32_t)curR >> 16) << 16) |
                    (((uint32_t)curG >> 16) << 8)  |
                    ((uint32_t)curB >> 16);
        curR += dr;
        curG += dg;
        curB += db;
      }
    }
  }
}
static void _DrawBmpLine(uint32_t* pBmp, uint32_t w, uint32_t h,
                         int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t color)
{
  int32_t dx  = (x1 > x0) ? (x1 - x0) : (x0 - x1);
  int32_t sx  = (x0 < x1) ? 1 : -1;
  int32_t dy  = (y1 > y0) ? -(y1 - y0) : -(y0 - y1);
  int32_t sy  = (y0 < y1) ? 1 : -1;
  int32_t err = dx + dy;

  while (1)
  {
    if ((uint32_t)x0 < w && (uint32_t)y0 < h)
    {
      pBmp[(uint32_t)y0 * w + (uint32_t)x0] = color;
    }
    if (x0 == x1 && y0 == y1)
    {
      break;
    }
    int32_t e2 = 2 * err;
    if (e2 >= dy)
    {
      err += dy;
      x0 += sx;
    }
    if (e2 <= dx)
    {
      err += dx;
      y0 += sy;
    }
  }
}

static void _DrawSynthSun(uint32_t* pBmp, uint32_t w, uint32_t horizonY,
                          int32_t cx, int32_t cy, int32_t radius)
{
  int32_t r2 = radius * radius;
  int32_t y0 = cy - radius;
  int32_t y1 = (int32_t)horizonY - 1;
  if (y0 < 0) y0 = 0;

  for (int32_t y = y0; y <= y1; ++y)
  {
    int32_t dy = y - cy;
    if (dy > 12 && ((dy % 9) < (dy / 16)))
    {
      continue;
    }

    int32_t rem = r2 - (dy * dy);
    if (rem <= 0)
    {
      continue;
    }

    int32_t halfW = (int32_t)_ISqrt32((uint32_t)rem);
    int32_t x0    = cx - halfW;
    int32_t x1    = cx + halfW;
    if (x0 < 0) x0 = 0;
    if (x1 >= (int32_t)w) x1 = (int32_t)w - 1;

    uint32_t t      = (uint32_t)(((y - (cy - radius)) * 255) / (radius * 2));
    uint32_t sunG   = (t < 210U) ? (210U - t) : 0U;
    uint32_t sunB   = (t > 120U) ? ((t - 120U) * 140U) / 135U : 30U;
    uint32_t sunCol = 0xFF000000U | (255U << 16) | (sunG << 8) | sunB;

    uint32_t* rowPtr = &pBmp[(uint32_t)y * w];
    for (int32_t x = x0; x <= x1; ++x)
    {
      rowPtr[x] = sunCol;
    }
  }
}
static int32_t _SharpRidgeWave(uint32_t phase)
{
  uint32_t p = phase & 0xFFU;
  return (p < 128U) ? (int32_t)(p * 2U) : (int32_t)((255U - p) * 2U);
}

static void _DrawHorizonMountains(uint32_t* pBmp, uint32_t w, uint32_t horizonY,
                                  uint64_t mtnMs, int32_t camYaw)
{
  uint32_t scrollFar  = (uint32_t)((mtnMs * 10ULL) / 1000ULL) + (uint32_t)(camYaw >> 2);
  uint32_t scrollNear = (uint32_t)((mtnMs * 24ULL) / 1000ULL) + (uint32_t)(camYaw >> 1);

  int32_t prevFarX  = 0;
  int32_t prevFarY  = (int32_t)horizonY;
  int32_t prevNearX = 0;
  int32_t prevNearY = (int32_t)horizonY;

  for (uint32_t x = 0; x < w; x += 2U)
  {
    int32_t distCenter = (int32_t)x - ((int32_t)(w / 2U) - (camYaw / 2));
    if (distCenter < 0) distCenter = -distCenter;

    int32_t valleyMask = (distCenter > 110) ? (distCenter - 110) : 0;
    if (valleyMask > 280) valleyMask = 280;

    /* Far range: 4-5 varied peaks across screen + 5 harmonics for craggy ridge detail */
    int32_t fEnv = 160 + (_SharpRidgeWave(((x * 3U) >> 3) + (scrollFar >> 1)) * 96 >> 8);
    int32_t f1   = _SharpRidgeWave(((x * 3U) >> 2) + scrollFar);
    int32_t f2   = _SharpRidgeWave((x * 2U) - scrollFar + 47U);
    int32_t f3   = _SharpRidgeWave((x * 5U) + (scrollFar * 2U));
    int32_t f4   = _SharpRidgeWave((x * 11U) - (scrollFar * 3U));
    int32_t f5   = _SharpRidgeWave((x * 19U) + (scrollFar * 4U));
    int32_t fRaw = ((f1 * 56 + f2 * 26 + f3 * 16 + f4 * 9 + f5 * 5) * fEnv) >> 16;
    int32_t farH = (fRaw * valleyMask) / 280;

    int32_t curFarX = (int32_t)x;
    int32_t curFarY = (int32_t)horizonY - farH;

    for (int32_t fy = curFarY; fy < (int32_t)horizonY; ++fy)
    {
      pBmp[(uint32_t)fy * w + x]      = 0xFF1C0938U;
      pBmp[(uint32_t)fy * w + x + 1U] = 0xFF1C0938U;
    }
    if (x > 0U && farH > 1)
    {
      _DrawBmpLine(pBmp, w, horizonY, prevFarX, prevFarY, curFarX, curFarY, 0xFF8833EEU);
    }
    prevFarX = curFarX;
    prevFarY = curFarY;

    /* Near range: 5 sharper foreground peaks + extra rocky micro-irregularities */
    int32_t nEnv  = 150 + (_SharpRidgeWave((x >> 1) - scrollNear + 91U) * 106 >> 8);
    int32_t n1    = _SharpRidgeWave(((x * 5U) >> 2) + scrollNear);
    int32_t n2    = _SharpRidgeWave((x * 3U) + (scrollNear * 2U) + 29U);
    int32_t n3    = _SharpRidgeWave((x * 7U) - (scrollNear * 3U));
    int32_t n4    = _SharpRidgeWave((x * 13U) + (scrollNear * 4U));
    int32_t n5    = _SharpRidgeWave((x * 23U) - (scrollNear * 5U));
    int32_t nRaw  = ((n1 * 46 + n2 * 24 + n3 * 14 + n4 * 8 + n5 * 5) * nEnv) >> 16;
    int32_t nearH = (nRaw * valleyMask) / 280;

    int32_t curNearX = (int32_t)x;
    int32_t curNearY = (int32_t)horizonY - nearH;

    for (int32_t fy = curNearY; fy < (int32_t)horizonY; ++fy)
    {
      uint32_t depth = (uint32_t)(fy - curNearY);
      uint32_t shade = (depth < 24U) ? (24U - depth) : 0U;
      uint32_t col   = 0xFF000000U | ((14U + shade) << 16) | (4U << 8) | (28U + shade);
      pBmp[(uint32_t)fy * w + x]      = col;
      pBmp[(uint32_t)fy * w + x + 1U] = col;
    }
    if (x > 0U && nearH > 1)
    {
      _DrawBmpLine(pBmp, w, horizonY, prevNearX, prevNearY, curNearX, curNearY, 0xFFFF22AAU);
    }
    prevNearX = curNearX;
    prevNearY = curNearY;
  }
}

static void _DrawAdditiveGlowClipped(uint32_t* pBmp, uint32_t w, uint32_t h,
                                     int32_t minY, int32_t maxY,
                                     int32_t cx, int32_t cy, int32_t radius,
                                     uint32_t glowR, uint32_t glowG, uint32_t glowB)
{
  int32_t r2 = radius * radius;
  int32_t y0 = cy - radius;
  int32_t y1 = cy + radius;
  int32_t x0 = cx - radius;
  int32_t x1 = cx + radius;

  if (y0 < minY) y0 = minY;
  if (y1 > maxY) y1 = maxY;
  if (y0 < 0) y0 = 0;
  if (y1 >= (int32_t)h) y1 = (int32_t)h - 1;
  if (x0 < 0) x0 = 0;
  if (x1 >= (int32_t)w) x1 = (int32_t)w - 1;

  for (int32_t y = y0; y <= y1; ++y)
  {
    int32_t   dy     = y - cy;
    int32_t   dy2    = dy * dy;
    uint32_t* rowPtr = &pBmp[(uint32_t)y * w];

    for (int32_t x = x0; x <= x1; ++x)
    {
      int32_t dx = x - cx;
      int32_t d2 = dx * dx + dy2;
      if (d2 < r2)
      {
        uint32_t falloff = (uint32_t)(((r2 - d2) * 255) / r2);
        falloff = (falloff * falloff) >> 8;

        uint32_t dst = rowPtr[x];
        uint32_t r   = ((dst >> 16) & 0xFFU) + ((glowR * falloff) >> 8);
        uint32_t g   = ((dst >> 8)  & 0xFFU) + ((glowG * falloff) >> 8);
        uint32_t b   = (dst & 0xFFU)         + ((glowB * falloff) >> 8);

        if (r > 255U) r = 255U;
        if (g > 255U) g = 255U;
        if (b > 255U) b = 255U;

        rowPtr[x] = 0xFF000000U | (r << 16) | (g << 8) | b;
      }
    }
  }
}

static uint32_t _CharToGlyphIdx(char c)
{
  if (c >= '0' && c <= '9') return (uint32_t)(c - '0');
  if (c >= 'A' && c <= 'Z') return 10U + (uint32_t)(c - 'A');
  if (c == ':') return 36U;
  if (c == '-') return 37U;
  return 38U;
}

static uint32_t _DrawHudText2x(uint32_t* pBmp, uint32_t w, uint32_t x, uint32_t y,
                               const char* kpStr, uint32_t color)
{
  while (*kpStr != '\0')
  {
    uint32_t glyphIdx = _CharToGlyphIdx(*kpStr);
    for (uint32_t row = 0; row < 7; ++row)
    {
      uint8_t bits = skHudFont[glyphIdx][row];
      for (uint32_t col = 0; col < 5; ++col)
      {
        if (bits & (1U << (4U - col)))
        {
          uint32_t px = x + (col * 2U);
          uint32_t py = y + (row * 2U);
          pBmp[py * w + px]             = color;
          pBmp[py * w + px + 1U]        = color;
          pBmp[(py + 1U) * w + px]      = color;
          pBmp[(py + 1U) * w + px + 1U] = color;
        }
      }
    }
    x += 11U;
    ++kpStr;
  }
  return x;
}

static uint32_t _DrawHudUint2x(uint32_t* pBmp, uint32_t w, uint32_t x, uint32_t y,
                               uint32_t val, uint32_t minDigits, uint32_t color)
{
  char     buf[12];
  uint32_t count = 0;

  do
  {
    buf[count++] = (char)('0' + (val % 10U));
    val /= 10U;
  } while (val > 0U || count < minDigits);

  while (count > 0U)
  {
    char tmp[2] = { buf[--count], '\0' };
    x = _DrawHudText2x(pBmp, w, x, y, tmp, color);
  }
  return x;
}
static void _DrawTelemetryHud(uint32_t* pBmp, uint32_t w, uint32_t h,
                              uint32_t fps, uint32_t avgFps, uint32_t minFps, uint32_t maxFps,
                              uint64_t elapsedMs, uint32_t triCount, const S_InputState* kpInput,
                              const uint8_t* kpSparkline, uint32_t sparkIdx)
{
  /* Top Telemetry Bar */
  for (uint32_t y = 6; y < 36; ++y)
  {
    uint32_t* rowPtr = &pBmp[y * w];
    for (uint32_t x = 8; x < w - 8U; ++x)
    {
      uint32_t dst = rowPtr[x];
      uint32_t r   = ((dst >> 16) & 0xFFU) >> 2;
      uint32_t g   = ((dst >> 8)  & 0xFFU) >> 2;
      uint32_t b   = ((dst & 0xFFU) >> 2) + 18U;
      rowPtr[x]    = 0xFF000000U | (r << 16) | (g << 8) | b;
    }
  }
  for (uint32_t x = 8; x < w - 8U; ++x)
  {
    pBmp[36U * w + x] = 0xFF0099BBU;
  }

  uint32_t cx = 14;
  cx = _DrawHudText2x(pBmp, w, cx, 14, "FPS:", 0xFF00FFAAU);
  cx = _DrawHudUint2x(pBmp, w, cx, 14, fps, 1U, 0xFFFFFFFFU);

  cx += 14U;
  cx = _DrawHudText2x(pBmp, w, cx, 14, "AVG:", 0xFF55EEFFU);
  cx = _DrawHudUint2x(pBmp, w, cx, 14, avgFps, 1U, 0xFFFFFFFFU);

  cx += 14U;
  cx = _DrawHudText2x(pBmp, w, cx, 14, "MIN:", 0xFFFF7766U);
  cx = _DrawHudUint2x(pBmp, w, cx, 14, minFps, 1U, 0xFFFFFFFFU);

  cx += 14U;
  cx = _DrawHudText2x(pBmp, w, cx, 14, "MAX:", 0xFF88FF66U);
  cx = _DrawHudUint2x(pBmp, w, cx, 14, maxFps, 1U, 0xFFFFFFFFU);

  uint32_t totalSec = (uint32_t)(elapsedMs / 1000ULL);
  cx += 14U;
  cx = _DrawHudText2x(pBmp, w, cx, 14, "TIME:", 0xFF00DDFFU);
  cx = _DrawHudUint2x(pBmp, w, cx, 14, (totalSec / 60U) % 100U, 2U, 0xFFFFFFFFU);
  cx = _DrawHudText2x(pBmp, w, cx, 14, ":", 0xFF00DDFFU);
  cx = _DrawHudUint2x(pBmp, w, cx, 14, totalSec % 60U, 2U, 0xFFFFFFFFU);

  cx += 14U;
  cx = _DrawHudText2x(pBmp, w, cx, 14, "TRIS:", 0xFFFF66CCU);
  cx = _DrawHudUint2x(pBmp, w, cx, 14, triCount, 1U, 0xFFFFFFFFU);

  uint32_t graphX = w - SPARKLINE_LEN - 14U;
  for (uint32_t i = 0; i < SPARKLINE_LEN; ++i)
  {
    uint8_t  val  = kpSparkline[(sparkIdx + i) % SPARKLINE_LEN];
    uint32_t barH = (val > 24U) ? 24U : val;
    for (uint32_t dy = 0; dy <= barH; ++dy)
    {
      uint32_t py  = 33U - dy;
      uint32_t col = (dy == barH) ? 0xFF00FFAAU : 0xFF005566U;
      pBmp[py * w + graphX + i] = col;
    }
  }

  /* Bottom Controls Status Strip */
  uint32_t barTop = h - 32U;
  for (uint32_t y = barTop; y < h - 6U; ++y)
  {
    uint32_t* rowPtr = &pBmp[y * w];
    for (uint32_t x = 8; x < w - 8U; ++x)
    {
      uint32_t dst = rowPtr[x];
      uint32_t r   = ((dst >> 16) & 0xFFU) >> 2;
      uint32_t g   = ((dst >> 8)  & 0xFFU) >> 2;
      uint32_t b   = ((dst & 0xFFU) >> 2) + 18U;
      rowPtr[x]    = 0xFF000000U | (r << 16) | (g << 8) | b;
    }
  }
  const char* kpMode = (kpInput->shaderMode == 0U) ? "1:CHROME" :
                       (kpInput->shaderMode == 1U) ? "2:WIRE"   : "3:MATRIX";
  uint32_t bx = 14U;
  bx = _DrawHudText2x(pBmp, w, bx, barTop + 6U, "WASD:FLY  IK:PITCH  ", 0xFF88CCFFU);
  bx = _DrawHudText2x(pBmp, w, bx, barTop + 6U, kpMode, 0xFF00FFAAU);
  bx = _DrawHudText2x(pBmp, w, bx, barTop + 6U, kpInput->reflEnabled ? "  R:REFL-ON" : "  R:REFL-OFF", 0xFFFF88CCU);
  bx = _DrawHudText2x(pBmp, w, bx, barTop + 6U, kpInput->paused ? "  SPC:PAUSED  Q:EXIT" : "  SPC:SPIN  Q:EXIT", 0xFFFFDD66U);
}
static void _BuildSceneGeometry(S_SceneBuffers* pScene, uint64_t elapsedMs,
                                uint8_t angleX, uint8_t angleY, uint8_t angleZ,
                                int32_t torusCenterY, int32_t floorPlaneY,
                                S_Vec3 light1, S_Vec3 light2,
                                uint32_t width, uint32_t horizonY, int32_t camYaw,
                                uint32_t shaderMode)
{
  static const S_Vec3 skFaceNormals[6] = {
    {    0,    0,  256 },
    {    0,    0, -256 },
    {  256,    0,    0 },
    { -256,    0,    0 },
    {    0,  256,    0 },
    {    0, -256,    0 }
  };
  static const S_Vec3 skFaceU[6] = {
    {  1,  0,  0 },
    { -1,  0,  0 },
    {  0,  0, -1 },
    {  0,  0,  1 },
    {  1,  0,  0 },
    {  1,  0,  0 }
  };
  static const S_Vec3 skFaceV[6] = {
    {  0,  1,  0 },
    {  0,  1,  0 },
    {  0,  1,  0 },
    {  0,  1,  0 },
    {  0,  0, -1 },
    {  0,  0,  1 }
  };
  int32_t r;
  int32_t g;
  int32_t b;

  uint8_t pulseAng = (uint8_t)((elapsedMs * 80ULL) / 1000ULL);
  int32_t halfSize = 76 + ((skSinTable[pulseAng] * 8) >> 8);

  /* 1. Build 6 Subdivided Cube Faces (486 verts) */
  for (uint32_t f = 0; f < 6U; ++f)
  {
    S_Vec3 fn   = skFaceNormals[f];
    S_Vec3 fu   = skFaceU[f];
    S_Vec3 fv   = skFaceV[f];
    S_Vec3 rotN = _RotateVec3(fn, angleX, angleY, angleZ);

    for (uint32_t iy = 0; iy <= CUBE_SUBDIV; ++iy)
    {
      int32_t vCoord = -halfSize + (int32_t)((iy * 2U * (uint32_t)halfSize) / CUBE_SUBDIV);
      for (uint32_t ix = 0; ix <= CUBE_SUBDIV; ++ix)
      {
        int32_t uCoord = -halfSize + (int32_t)((ix * 2U * (uint32_t)halfSize) / CUBE_SUBDIV);

        S_Vec3 localV;
        localV.x = ((fn.x * halfSize) >> 8) + fu.x * uCoord + fv.x * vCoord;
        localV.y = ((fn.y * halfSize) >> 8) + fu.y * uCoord + fv.y * vCoord;
        localV.z = ((fn.z * halfSize) >> 8) + fu.z * uCoord + fv.z * vCoord;

        uint32_t idx = f * CUBE_FACE_VERTS + iy * (CUBE_SUBDIV + 1U) + ix;
        pScene->rotVerts[idx]   = _RotateVec3(localV, angleX, angleY, angleZ);
        pScene->rotNormals[idx] = rotN;
      }
    }
  }

  /* 2. Transform 2 Counter-Rotating Nested Gyroscope Rings */
  for (uint32_t g = 0; g < GYRO_RINGS; ++g)
  {
    uint8_t gx = (g == 0U) ? (uint8_t)(angleX * 2U) : (uint8_t)(255U - angleY);
    uint8_t gy = (g == 0U) ? (uint8_t)(255U - angleZ) : (uint8_t)(angleX * 2U);
    uint8_t gz = (g == 0U) ? angleY : (uint8_t)(angleZ * 2U);

    for (uint32_t k = 0; k < GYRO_PER_RING; ++k)
    {
      uint32_t idx = CUBE_VERTS + g * GYRO_PER_RING + k;
      pScene->rotVerts[idx]   = _RotateVec3(pScene->gyroBaseVerts[g * GYRO_PER_RING + k], gx, gy, gz);
      pScene->rotNormals[idx] = _RotateVec3(pScene->gyroBaseNormals[g * GYRO_PER_RING + k], gx, gy, gz);
    }
  }
  /* 3. Chrome-Iridescent Environment Shading + Projection */
  int32_t bobY = (skSinTable[(uint8_t)((elapsedMs * 90ULL) / 1000ULL)] * 22) >> 8;
  for (uint32_t v = 0; v < TOTAL_SCENE_VERTS; ++v)
  {
    int32_t worldY = pScene->rotVerts[v].y + torusCenterY + bobY;
    pScene->rotVerts[v].y = worldY;
    S_Vec3 n = pScene->rotNormals[v];

    int32_t dot1 = (n.x * light1.x + n.y * light1.y + n.z * light1.z) >> 8;
    if (dot1 < 0) dot1 = 0;
    if (dot1 > 256) dot1 = 256;

    int32_t spec2 = (dot1 * dot1) >> 8;
    int32_t spec4 = (spec2 * spec2) >> 8;

    int32_t dot2 = (n.x * light2.x + n.y * light2.y + n.z * light2.z) >> 8;
    if (dot2 < 0) dot2 = 0;
    if (dot2 > 256) dot2 = 256;

    int32_t nDotV = -n.z;
    int32_t reflY = (2 * nDotV * n.y) >> 8;
    int32_t reflX = (2 * nDotV * n.x) >> 8;

    int32_t envR, envG, envB;
    if (reflY < -20)
    {
      int32_t band = 256 + reflY;
      if (band < 0) band = 0;
      envR = 45 + ((band * 175) >> 8);
      envG = 25 + ((band * 95) >> 8);
      envB = 135 + ((band * 115) >> 8);
    }
    else
    {
      int32_t stripe = ((reflX + reflY) >> 4) & 1;
      envR = stripe ? 185 : 55;
      envG = stripe ? 40  : 145;
      envB = stripe ? 165 : 195;
    }
    int32_t matR, matG, matB;
    if (v < CUBE_VERTS)
    {
      uint32_t faceIdx = v / CUBE_FACE_VERTS;
      uint32_t local   = v % CUBE_FACE_VERTS;
      uint32_t ix      = local % (CUBE_SUBDIV + 1U);
      uint32_t iy      = local / (CUBE_SUBDIV + 1U);
      bool     isEdge  = (ix == 0U || ix == CUBE_SUBDIV || iy == 0U || iy == CUBE_SUBDIV);

      uint8_t hueIdx = (uint8_t)((faceIdx * 42U) + ((elapsedMs * 35ULL) / 1000ULL));
      matR = isEdge ? 55  : (95  + ((skSinTable[hueIdx] * 85) >> 8));
      matG = isEdge ? 255 : (175 + ((skSinTable[(hueIdx + 85U) & 0xFFU] * 65) >> 8));
      matB = isEdge ? 255 : (240 + ((skSinTable[(hueIdx + 170U) & 0xFFU] * 15) >> 8));

      int32_t diffR = ((matR * (45 + ((dot1 * 200) >> 8))) >> 8) + ((dot2 * 35) >> 8);
      int32_t diffG = ((matG * (45 + ((dot1 * 195) >> 8))) >> 8) + ((dot2 * 135) >> 8);
      int32_t diffB = ((matB * (55 + ((dot1 * 190) >> 8))) >> 8) + ((dot2 * 185) >> 8);

      r = ((diffR * 145 + envR * 111) >> 8) + spec4;
      g = ((diffG * 145 + envG * 111) >> 8) + ((spec4 * 235) >> 8);
      b = ((diffB * 145 + envB * 111) >> 8) + ((spec4 * 200) >> 8);
    }
    else
    {
      bool outerRing = (v >= (CUBE_VERTS + GYRO_PER_RING));
      /* True view-dependent reflection vector R = V - 2*(N·V)*N */
      int32_t  vx   = pScene->rotVerts[v].x;
      int32_t  vy   = worldY;
      int32_t  vz   = pScene->rotVerts[v].z + 550;
      uint32_t vLen = _ISqrt32((uint32_t)(vx * vx + vy * vy + vz * vz));
      if (vLen == 0U) vLen = 1U;
      int32_t nvx = (vx << 8) / (int32_t)vLen;
      int32_t nvy = (vy << 8) / (int32_t)vLen;
      int32_t nvz = (vz << 8) / (int32_t)vLen;

      int32_t vDotN = (n.x * nvx + n.y * nvy + n.z * nvz) >> 8;
      int32_t rx    = nvx - ((2 * vDotN * n.x) >> 8);
      int32_t ry    = nvy - ((2 * vDotN * n.y) >> 8);

      /* Fresnel rim boost so grazing edges gleam like polished metal */
      int32_t absVDotN = (vDotN < 0) ? -vDotN : vDotN;
      int32_t fresnel  = 256 - absVDotN;
      if (fresnel < 0) fresnel = 0;

      int32_t mEnvR, mEnvG, mEnvB;
      if (ry < -16)
      {
        /* Upper sky mirror reflection: deep indigo -> electric cyan zenith */
        int32_t skyT = -ry - 16;
        if (skyT > 240) skyT = 240;
        mEnvR = 50  + ((skyT * 55)  >> 8);
        mEnvG = 45  + ((skyT * 195) >> 8);
        mEnvB = 140 + ((skyT * 115) >> 8);
      }
      else if (ry <= 16)
      {
        /* Razor-sharp chrome horizon band across curved metal tubes */
        int32_t band = 16 - ((ry < 0) ? -ry : ry);
        mEnvR = 205 + (band * 3);
        mEnvG = 165 + (band * 5);
        mEnvB = 220 + (band * 2);
      }
      else
      {
        /* Lower floor reflection: dark mirror chrome + glowing magenta/cyan grid streaks */
        int32_t flrT     = ry - 16;
        int32_t stripe   = (((rx + (ry * 2)) >> 4) & 7);
        int32_t gridGlow = (stripe == 0) ? 105 : 0;
        mEnvR = 42 + ((flrT * 85)  >> 8) + gridGlow;
        mEnvG = 18 + ((flrT * 30)  >> 8) + (gridGlow >> 2);
        mEnvB = 82 + ((flrT * 110) >> 8) + (gridGlow >> 1);
      }

      /* Subtle cool-silver (outer ring) vs warm-platinum/gold (inner ring) metallic tint */
      int32_t tintR = outerRing ? 235 : 255;
      int32_t tintG = outerRing ? 248 : 240;
      int32_t tintB = outerRing ? 255 : 225;

      int32_t spec2B = (dot2 * dot2) >> 8;
      int32_t spec4B = (spec2B * spec2B) >> 8;

      r = ((mEnvR * tintR) >> 8) + ((fresnel * 60) >> 8) + ((spec4 * 230 + spec4B * 140) >> 8);
      g = ((mEnvG * tintG) >> 8) + ((fresnel * 65) >> 8) + ((spec4 * 225 + spec4B * 155) >> 8);
      b = ((mEnvB * tintB) >> 8) + ((fresnel * 75) >> 8) + ((spec4 * 245 + spec4B * 185) >> 8);
    }

    if (shaderMode == 2U)
    {
      int32_t lum = (r * 77 + g * 150 + b * 29) >> 8;
      r = lum >> 3;
      g = (lum > 255) ? 255 : lum;
      b = lum >> 1;
    }

    pScene->vertColors[v].r = (r > 255) ? 255 : r;
    pScene->vertColors[v].g = (g > 255) ? 255 : g;
    pScene->vertColors[v].b = (b > 255) ? 255 : b;

    int32_t denom = pScene->rotVerts[v].z + 550;
    if (denom < 64) denom = 64;

    pScene->mainProj[v].x = (int32_t)(width / 2U) - camYaw + (pScene->rotVerts[v].x * 550) / denom;
    pScene->mainProj[v].y = (int32_t)horizonY + (worldY * 550) / denom;

    int32_t reflWorldY    = (2 * floorPlaneY) - worldY;
    pScene->reflProj[v].x = pScene->mainProj[v].x;
    pScene->reflProj[v].y = (int32_t)horizonY + (reflWorldY * 550) / denom;
  }
}
static void* _InputThreadRoutine(void* pArg)
{
  S_InputState* pState = (S_InputState*)pArg;
  char          ch     = 0;

  while (pState->running)
  {
    ssize_t n = ConsoleRead(&ch, 1U);
    if (n <= 0)
    {
      continue;
    }

    if (!pState->running)
    {
      break;
    }

    if (ch >= 'a' && ch <= 'z')
    {
      ch = (char)(ch - ('a' - 'A'));
    }

    switch (ch)
    {
      case 'W':
        pState->warpSpeed += 40;
        if (pState->warpSpeed > 800) pState->warpSpeed = 800;
        break;
      case 'S':
        pState->warpSpeed -= 40;
        if (pState->warpSpeed < 0) pState->warpSpeed = 0;
        break;
      case 'A':
        pState->camYaw -= 24;
        if (pState->camYaw < -320) pState->camYaw = -320;
        break;
      case 'D':
        pState->camYaw += 24;
        if (pState->camYaw > 320) pState->camYaw = 320;
        break;
      case 'I':
        pState->horizonOffset -= 14;
        if (pState->horizonOffset < -140) pState->horizonOffset = -140;
        break;
      case 'K':
        pState->horizonOffset += 14;
        if (pState->horizonOffset > 140) pState->horizonOffset = 140;
        break;

      case '1':
        pState->shaderMode = 0U;
        break;
      case '2':
        pState->shaderMode = 1U;
        break;
      case '3':
        pState->shaderMode = 2U;
        break;
      case 'R':
        pState->reflEnabled = !pState->reflEnabled;
        break;
      case ' ':
        pState->paused = !pState->paused;
        break;
      case 'J':
        pState->manualYaw = (uint8_t)(pState->manualYaw - 10U);
        break;
      case 'L':
        pState->manualYaw = (uint8_t)(pState->manualYaw + 10U);
        break;
      case 'U':
        pState->manualPitch = (uint8_t)(pState->manualPitch - 10U);
        break;
      case 'O':
        pState->manualPitch = (uint8_t)(pState->manualPitch + 10U);
        break;
      case 'Q':
      case 0x1B:
        pState->quitRequested = true;
        pState->running       = false;
        break;
      default:
        break;
    }
  }

  return NULL;
}

static void _ShellDrawTest(const char* kpArgs)
{
  int32_t         vesaFd;
  const uint32_t  width        = DEMO_WIDTH;
  const uint32_t  height       = DEMO_HEIGHT;
  const uint32_t  baseHorizonY = (height * 465U) / 768U;
  const uint64_t  durationSec  = _ParseDurationSec(kpArgs, 30ULL);
  const uint64_t  durationNs   = durationSec * 1000000000ULL;

  uint32_t*       bitmap;
  S_SceneBuffers* pScene;
  S_InputState    inputState;
  S_KernelThread* pInputThread  = NULL;
  bool            threadStarted = false;

  uint64_t        startTime;
  uint64_t        fpsLastTime;
  uint64_t        prevFrameTime;
  uint32_t        frameCount      = 0;
  uint64_t        totalFrameCount = 0;
  uint32_t        currentFps      = 0;
  uint32_t        avgFps          = 0;
  uint32_t        minFps          = 0xFFFFFFFFU;
  uint32_t        maxFps          = 0;
  uint32_t        sparkIdx        = 0;

  bitmap = KMalloc(sizeof(uint32_t) * width * height);
  pScene = KMalloc(sizeof(S_SceneBuffers));
  if (bitmap == NULL || pScene == NULL)
  {
    KFree(bitmap);
    KFree(pScene);
    KPrintf("Failed to allocate framebuffer memory.\n");
    return;
  }

  vesaFd = VFSOpen("/dev/vesa", O_RDWR, 0);
  if (vesaFd < 0)
  {
    KFree(pScene);
    KFree(bitmap);
    KPrintf("Failed to open graphic card device.\n");
    return;
  }

  S_IOCTLSetModeArguments modeArgs = {
    .width       = (uint16_t)width,
    .height      = (uint16_t)height,
    .bpp         = 32U,
    .refreshRate = 60U
  };
  if (VFSIOCTL(vesaFd, VFS_IOCTL_GRAPH_SET_VIDEOMODE, &modeArgs) < 0)
  {
    KFree(pScene);
    KFree(bitmap);
    VFSClose(vesaFd);
    KPrintf("Unsupported VESA mode %ux%u@32bpp.\n", width, height);
    return;
  }

  memset(&inputState, 0, sizeof(inputState));
  inputState.running       = true;
  inputState.quitRequested = false;
  inputState.paused        = false;
  inputState.reflEnabled   = true;
  inputState.shaderMode    = 0U;
  inputState.warpSpeed     = 200;
  inputState.camYaw        = 0;
  inputState.horizonOffset = 0;

  S_CPUMask cpuMask;
  CPU_MASK_RESET(cpuMask);
  CPU_MASK_SET(cpuMask, 0ULL);

  static const char name[32] = "DrawInput";

  if (CreateThread(&pInputThread, true, 1U, name, 16384U,
                   cpuMask, _InputThreadRoutine, &inputState, NULL) == NO_ERROR)
  {
    threadStarted = true;
  }

  /* Precompute 2 Nested Gyroscope Ring Meshes */
  for (uint32_t g = 0; g < GYRO_RINGS; ++g)
  {
    int32_t majorR = (g == 0U) ? 182 : 216;
    int32_t minorR = (g == 0U) ? 10  : 11;

    for (uint32_t r = 0; r < GYRO_STEPS; ++r)
    {
      uint8_t theta    = (uint8_t)((r * 256U) / GYRO_STEPS);
      int32_t cosTheta = skSinTable[(theta + 64U) & 0xFFU];
      int32_t sinTheta = skSinTable[theta];

      for (uint32_t s = 0; s < GYRO_SIDES; ++s)
      {
        uint8_t phi    = (uint8_t)((s * 256U) / GYRO_SIDES);
        int32_t cosPhi = skSinTable[(phi + 64U) & 0xFFU];
        int32_t sinPhi = skSinTable[phi];

        int32_t  tubeR = majorR + ((minorR * cosPhi) >> 8);
        uint32_t idx   = g * GYRO_PER_RING + r * GYRO_SIDES + s;

        pScene->gyroBaseVerts[idx].x = (tubeR * cosTheta) >> 8;
        pScene->gyroBaseVerts[idx].y = (tubeR * sinTheta) >> 8;
        pScene->gyroBaseVerts[idx].z = (minorR * sinPhi) >> 8;

        pScene->gyroBaseNormals[idx].x = (cosTheta * cosPhi) >> 8;
        pScene->gyroBaseNormals[idx].y = (sinTheta * cosPhi) >> 8;
        pScene->gyroBaseNormals[idx].z = sinPhi;
      }
    }
  }

  /* Seed Starfield & Sparkline */
  uint32_t seed = 0x1337C0DEU;
  for (uint32_t i = 0; i < STAR_COUNT; ++i)
  {
    seed               = seed * 1664525U + 1013904223U;
    pScene->stars[i].x = ((int32_t)(seed >> 16) % 1200) - 600;
    seed               = seed * 1664525U + 1013904223U;
    pScene->stars[i].y = ((int32_t)(seed >> 16) % 520) - 465;
    pScene->stars[i].z = (int32_t)((i * 3U) + 32U);
  }
  volatile uint8_t* pHist = pScene->frameHistory;
  for (uint32_t i = 0; i < SPARKLINE_LEN; ++i)
  {
    pHist[i] = 4U;
  }

  VFSIOCTL(vesaFd, VFS_IOCTL_CONS_CLEAR, NULL);

  S_IOCTLDrawBitmapArguments bmpArgs = {
    .x      = 0,
    .y      = 0,
    .width  = width,
    .height = height,
    .kpData = bitmap
  };

  uint64_t starAccumNs = 0ULL;
  uint64_t gridAccumNs = 0ULL;
  uint64_t mtnAccumNs  = 0ULL;
  uint64_t animAccumNs = 0ULL;

  startTime     = TimeGetUptime();
  fpsLastTime   = startTime;
  prevFrameTime = startTime;

  while (1)
  {
    uint64_t now       = TimeGetUptime();
    uint64_t elapsedNs = now - startTime;
    if (elapsedNs >= durationNs || inputState.quitRequested)
    {
      break;
    }

    uint64_t frameDeltaNs = now - prevFrameTime;
    prevFrameTime         = now;
    uint32_t frameUs      = (uint32_t)(frameDeltaNs / 1000ULL);
    uint8_t  barVal       = (uint8_t)(frameUs / 120U);
    pScene->frameHistory[sparkIdx] = (barVal < 2U) ? 2U : barVal;
    sparkIdx = (sparkIdx + 1U) % SPARKLINE_LEN;

    uint64_t elapsedMs = elapsedNs / 1000000ULL;

    int32_t  warp     = inputState.warpSpeed;
    int32_t  camYaw   = inputState.camYaw;
    uint32_t horizonY = (uint32_t)((int32_t)baseHorizonY + inputState.horizonOffset);
    uint32_t minHorizon = height / 3U;
    uint32_t maxHorizon = (height * 4U) / 5U;
    if (horizonY < minHorizon) horizonY = minHorizon;
    if (horizonY > maxHorizon) horizonY = maxHorizon;

    starAccumNs += (frameDeltaNs * (uint64_t)warp) / 100ULL;
    gridAccumNs += (frameDeltaNs * (uint64_t)warp) / 100ULL;
    mtnAccumNs  += (frameDeltaNs * (uint64_t)warp) / 200ULL;
    if (!inputState.paused)
    {
      animAccumNs += frameDeltaNs;
    }

    uint64_t starAccum   = starAccumNs / 1000000ULL;
    uint64_t gridAccum   = gridAccumNs / 1000000ULL;
    uint64_t mtnAccum    = mtnAccumNs  / 1000000ULL;
    uint64_t animAccumMs = animAccumNs / 1000000ULL;

    /* 1. Sky & Floor Gradients (64-bit stores = 2 pixels per write, zero extra RAM) */
    const uint32_t halfWidth = width >> 1;
    for (uint32_t y = 0; y < horizonY; ++y)
    {
      uint8_t   r        = (uint8_t)(6U + (y * 46U) / horizonY);
      uint8_t   g        = (uint8_t)(4U + (y * 12U) / horizonY);
      uint8_t   b        = (uint8_t)(18U + (y * 68U) / horizonY);
      uint32_t  skyCol   = 0xFF000000U | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
      uint64_t  skyCol64 = ((uint64_t)skyCol << 32) | (uint64_t)skyCol;
      uint64_t* rowPtr64 = (uint64_t*)&bitmap[y * width];
      for (uint32_t x = 0; x < halfWidth; ++x)
      {
        rowPtr64[x] = skyCol64;
      }
    }
    for (uint32_t y = horizonY; y < height; ++y)
    {
      uint32_t  dy       = y - horizonY;
      uint8_t   r        = (uint8_t)(18U - (dy * 12U) / (height - horizonY));
      uint8_t   b        = (uint8_t)(38U - (dy * 22U) / (height - horizonY));
      uint32_t  flrCol   = 0xFF000000U | ((uint32_t)r << 16) | b;
      uint64_t  flrCol64 = ((uint64_t)flrCol << 32) | (uint64_t)flrCol;
      uint64_t* rowPtr64 = (uint64_t*)&bitmap[y * width];
      for (uint32_t x = 0; x < halfWidth; ++x)
      {
        rowPtr64[x] = flrCol64;
      }
    }
    /* 2. Horizon Sun Glow, Retro Sun & High-Res Jagged Mountains */
    int32_t sunCenterX = (int32_t)(width / 2U) - (camYaw / 2);
    _DrawAdditiveGlowClipped(bitmap, width, height, 0, (int32_t)horizonY - 1,
                             sunCenterX, (int32_t)horizonY - 10, 210, 150, 35, 190);
    _DrawSynthSun(bitmap, width, horizonY, sunCenterX, (int32_t)horizonY - 38, 105);
    _DrawHorizonMountains(bitmap, width, horizonY, mtnAccum, camYaw);

    /* 3. 3D Warp Starfield */
    int32_t starShift = (int32_t)((starAccum * 240ULL) / 1000ULL);
    for (uint32_t i = 0; i < STAR_COUNT; ++i)
    {
      int32_t z  = 512 - ((pScene->stars[i].z + starShift) % 496);
      int32_t sx = (int32_t)(width / 2U) - camYaw + (pScene->stars[i].x * 380) / z;
      int32_t sy = (int32_t)horizonY + (pScene->stars[i].y * 380) / z;

      if ((uint32_t)sx < (width - 2U) && (uint32_t)sy < (horizonY - 2U))
      {
        uint8_t  shade = (uint8_t)(255 - ((z * 210) / 512));
        uint32_t col   = 0xFF000000U | ((uint32_t)shade << 16) | ((uint32_t)shade << 8) | 0xFFU;
        bitmap[(uint32_t)sy * width + (uint32_t)sx] = col;
      }
    }

    /* 4. Subdivided Glass Cube + Nested Gyroscope Geometry */
    uint8_t lightAng = (uint8_t)((animAccumMs * 95ULL) / 1000ULL);
    S_Vec3  light1   = {
      (skSinTable[(lightAng + 64U) & 0xFFU] * 181) >> 8,
      -140,
      (skSinTable[lightAng] * 181) >> 8
    };
    S_Vec3  light2   = {
      -(skSinTable[(lightAng + 64U) & 0xFFU] * 170) >> 8,
      130,
      -140
    };

    uint8_t angleX = (uint8_t)(((animAccumMs * 65ULL)  / 1000ULL) + inputState.manualPitch);
    uint8_t angleY = (uint8_t)(((animAccumMs * 105ULL) / 1000ULL) + inputState.manualYaw);
    uint8_t angleZ = (uint8_t)((animAccumMs * 45ULL)   / 1000ULL);

    const int32_t torusCenterY = -185;
    const int32_t floorPlaneY  = 115;

    _BuildSceneGeometry(pScene, animAccumMs, angleX, angleY, angleZ,
                        torusCenterY, floorPlaneY, light1, light2,
                        width, horizonY, camYaw, inputState.shaderMode);

    /* Assemble & Z-sort all 832 Quads */
    uint32_t qIdx = 0;
    for (uint32_t f = 0; f < 6U; ++f)
    {
      uint32_t fBase = f * CUBE_FACE_VERTS;
      for (uint32_t iy = 0; iy < CUBE_SUBDIV; ++iy)
      {
        for (uint32_t ix = 0; ix < CUBE_SUBDIV; ++ix)
        {
          uint16_t i0 = (uint16_t)(fBase + iy * (CUBE_SUBDIV + 1U) + ix);
          uint16_t i1 = (uint16_t)(fBase + iy * (CUBE_SUBDIV + 1U) + (ix + 1U));
          uint16_t i2 = (uint16_t)(fBase + (iy + 1U) * (CUBE_SUBDIV + 1U) + (ix + 1U));
          uint16_t i3 = (uint16_t)(fBase + (iy + 1U) * (CUBE_SUBDIV + 1U) + ix);

          pScene->quads[qIdx].v0      = i0;
          pScene->quads[qIdx].v1      = i1;
          pScene->quads[qIdx].v2      = i2;
          pScene->quads[qIdx].v3      = i3;
          pScene->quads[qIdx].avgZ    = (pScene->rotVerts[i0].z + pScene->rotVerts[i1].z +
                                         pScene->rotVerts[i2].z + pScene->rotVerts[i3].z) >> 2;
          pScene->quads[qIdx].isGlass = 1U;
          ++qIdx;
        }
      }
    }
    for (uint32_t g = 0; g < GYRO_RINGS; ++g)
    {
      uint32_t base = CUBE_VERTS + g * GYRO_PER_RING;
      for (uint32_t r = 0; r < GYRO_STEPS; ++r)
      {
        uint32_t rNext = (r + 1U) % GYRO_STEPS;
        for (uint32_t s = 0; s < GYRO_SIDES; ++s)
        {
          uint32_t sNext = (s + 1U) % GYRO_SIDES;
          uint16_t i0    = (uint16_t)(base + r * GYRO_SIDES + s);
          uint16_t i1    = (uint16_t)(base + rNext * GYRO_SIDES + s);
          uint16_t i2    = (uint16_t)(base + rNext * GYRO_SIDES + sNext);
          uint16_t i3    = (uint16_t)(base + r * GYRO_SIDES + sNext);

          pScene->quads[qIdx].v0      = i0;
          pScene->quads[qIdx].v1      = i1;
          pScene->quads[qIdx].v2      = i2;
          pScene->quads[qIdx].v3      = i3;
          pScene->quads[qIdx].avgZ    = (pScene->rotVerts[i0].z + pScene->rotVerts[i1].z +
                                         pScene->rotVerts[i2].z + pScene->rotVerts[i3].z) >> 2;
          pScene->quads[qIdx].isGlass = 0U;
          ++qIdx;
        }
      }
    }
    _SortQuadsBackToFront(pScene->quads, pScene->quadsScratch, TOTAL_SCENE_QUADS);

    /* 5. Floor Reflection Pass (Toggleable via 'R') */
    if (inputState.reflEnabled)
    {
      for (uint32_t q = 0; q < TOTAL_SCENE_QUADS; ++q)
      {
        uint16_t i0 = pScene->quads[q].v0;
        uint16_t i1 = pScene->quads[q].v1;
        uint16_t i2 = pScene->quads[q].v2;
        uint16_t i3 = pScene->quads[q].v3;

        int32_t fnx = pScene->rotNormals[i0].x + pScene->rotNormals[i1].x +
                      pScene->rotNormals[i2].x + pScene->rotNormals[i3].x;
        int32_t fny = -(pScene->rotNormals[i0].y + pScene->rotNormals[i1].y +
                        pScene->rotNormals[i2].y + pScene->rotNormals[i3].y);
        int32_t fnz = pScene->rotNormals[i0].z + pScene->rotNormals[i1].z +
                      pScene->rotNormals[i2].z + pScene->rotNormals[i3].z;

        int32_t vx = pScene->rotVerts[i0].x;
        int32_t vy = (2 * floorPlaneY) - pScene->rotVerts[i0].y;
        int32_t vz = pScene->rotVerts[i0].z + 550;

        bool isGlass = (pScene->quads[q].isGlass != 0U);
        if (isGlass || (fnx * vx + fny * vy + fnz * vz) < 0)
        {
          if (inputState.shaderMode == 1U)
          {
            uint32_t wireCol = isGlass ? 0xFF006688U : 0xFF883366U;
            _DrawBmpLine(bitmap, width, height, pScene->reflProj[i0].x, pScene->reflProj[i0].y,
                         pScene->reflProj[i1].x, pScene->reflProj[i1].y, wireCol);
            _DrawBmpLine(bitmap, width, height, pScene->reflProj[i1].x, pScene->reflProj[i1].y,
                         pScene->reflProj[i2].x, pScene->reflProj[i2].y, wireCol);
          }
          else
          {
            S_GouraudVert rv0 = { pScene->reflProj[i0].x, pScene->reflProj[i0].y,
                                  (pScene->vertColors[i0].r * 85) >> 8,
                                  (pScene->vertColors[i0].g * 75) >> 8,
                                  (pScene->vertColors[i0].b * 125) >> 8 };
            S_GouraudVert rv1 = { pScene->reflProj[i1].x, pScene->reflProj[i1].y,
                                  (pScene->vertColors[i1].r * 85) >> 8,
                                  (pScene->vertColors[i1].g * 75) >> 8,
                                  (pScene->vertColors[i1].b * 125) >> 8 };
            S_GouraudVert rv2 = { pScene->reflProj[i2].x, pScene->reflProj[i2].y,
                                  (pScene->vertColors[i2].r * 85) >> 8,
                                  (pScene->vertColors[i2].g * 75) >> 8,
                                  (pScene->vertColors[i2].b * 125) >> 8 };
            S_GouraudVert rv3 = { pScene->reflProj[i3].x, pScene->reflProj[i3].y,
                                  (pScene->vertColors[i3].r * 85) >> 8,
                                  (pScene->vertColors[i3].g * 75) >> 8,
                                  (pScene->vertColors[i3].b * 125) >> 8 };

            _FillGouraudTriangleClipped(bitmap, width, height, (int32_t)horizonY, (int32_t)height - 1, isGlass, rv0, rv3, rv2);
            _FillGouraudTriangleClipped(bitmap, width, height, (int32_t)horizonY, (int32_t)height - 1, isGlass, rv0, rv2, rv1);
          }
        }
      }
    }

    /* 6. Scrolling 3D Cyber-Grid */
    int32_t gridScroll = (int32_t)((gridAccum * 160ULL) / 1000ULL) % 80;
    for (int32_t gz = 80 - gridScroll; gz < 960; gz += 80)
    {
      int32_t py = (int32_t)horizonY + (floorPlaneY * 550) / (gz + 200);
      if ((uint32_t)py >= horizonY && (uint32_t)py < height)
      {
        uint8_t   fade   = (uint8_t)(240 - ((gz * 190) / 960));
        uint32_t  gCol   = (inputState.shaderMode == 2U)
                           ? (0xFF000000U | ((uint32_t)fade << 8))
                           : (0xFF000000U | ((uint32_t)fade << 8) | fade);
        uint32_t* rowPtr = &bitmap[(uint32_t)py * width];
        for (uint32_t x = 0; x < width; ++x)
        {
          rowPtr[x] = gCol;
        }
      }
    }
    uint32_t radCol = (inputState.shaderMode == 2U) ? 0xFF009944U : 0xFFCC0099U;
    for (int32_t gx = -1260; gx <= 1260; gx += 160)
    {
      int32_t xNear = (int32_t)(width / 2U) - camYaw + (gx * 550) / 200;
      int32_t yNear = (int32_t)horizonY + (floorPlaneY * 550) / 200;
      int32_t xFar  = (int32_t)(width / 2U) - camYaw + (gx * 550) / 1200;
      int32_t yFar  = (int32_t)horizonY + (floorPlaneY * 550) / 1200;
      _DrawBmpLine(bitmap, width, height, xNear, yNear, xFar, yFar, radCol);
    }

    /* 7. Main Mesh Pass (Gouraud / Wireframe X-Ray / Matrix) */
    for (uint32_t q = 0; q < TOTAL_SCENE_QUADS; ++q)
    {
      uint16_t i0 = pScene->quads[q].v0;
      uint16_t i1 = pScene->quads[q].v1;
      uint16_t i2 = pScene->quads[q].v2;
      uint16_t i3 = pScene->quads[q].v3;

      int32_t fnx = pScene->rotNormals[i0].x + pScene->rotNormals[i1].x +
                    pScene->rotNormals[i2].x + pScene->rotNormals[i3].x;
      int32_t fny = pScene->rotNormals[i0].y + pScene->rotNormals[i1].y +
                    pScene->rotNormals[i2].y + pScene->rotNormals[i3].y;
      int32_t fnz = pScene->rotNormals[i0].z + pScene->rotNormals[i1].z +
                    pScene->rotNormals[i2].z + pScene->rotNormals[i3].z;

      int32_t vx = pScene->rotVerts[i0].x;
      int32_t vy = pScene->rotVerts[i0].y;
      int32_t vz = pScene->rotVerts[i0].z + 550;

      bool isGlass = (pScene->quads[q].isGlass != 0U);
      if (isGlass || (fnx * vx + fny * vy + fnz * vz) < 0)
      {
        if (inputState.shaderMode == 1U)
        {
          uint32_t edgeCol = isGlass ? 0xFF00FFFFU : 0xFFFF44CCU;
          _DrawBmpLine(bitmap, width, height, pScene->mainProj[i0].x, pScene->mainProj[i0].y,
                       pScene->mainProj[i1].x, pScene->mainProj[i1].y, edgeCol);
          _DrawBmpLine(bitmap, width, height, pScene->mainProj[i1].x, pScene->mainProj[i1].y,
                       pScene->mainProj[i2].x, pScene->mainProj[i2].y, edgeCol);
          _DrawBmpLine(bitmap, width, height, pScene->mainProj[i2].x, pScene->mainProj[i2].y,
                       pScene->mainProj[i3].x, pScene->mainProj[i3].y, edgeCol);
          _DrawBmpLine(bitmap, width, height, pScene->mainProj[i3].x, pScene->mainProj[i3].y,
                       pScene->mainProj[i0].x, pScene->mainProj[i0].y, edgeCol);
        }
        else
        {
          S_GouraudVert gv0 = { pScene->mainProj[i0].x, pScene->mainProj[i0].y,
                                pScene->vertColors[i0].r, pScene->vertColors[i0].g, pScene->vertColors[i0].b };
          S_GouraudVert gv1 = { pScene->mainProj[i1].x, pScene->mainProj[i1].y,
                                pScene->vertColors[i1].r, pScene->vertColors[i1].g, pScene->vertColors[i1].b };
          S_GouraudVert gv2 = { pScene->mainProj[i2].x, pScene->mainProj[i2].y,
                                pScene->vertColors[i2].r, pScene->vertColors[i2].g, pScene->vertColors[i2].b };
          S_GouraudVert gv3 = { pScene->mainProj[i3].x, pScene->mainProj[i3].y,
                                pScene->vertColors[i3].r, pScene->vertColors[i3].g, pScene->vertColors[i3].b };

          _FillGouraudTriangleClipped(bitmap, width, height, 0, (int32_t)height - 1, isGlass, gv0, gv3, gv2);
          _FillGouraudTriangleClipped(bitmap, width, height, 0, (int32_t)height - 1, isGlass, gv0, gv2, gv1);
        }
      }
    }

    /* 8. FPS Stats (Current / Avg / Min / Max) + HUD + Blit */
    ++frameCount;
    ++totalFrameCount;
    if ((now - fpsLastTime) >= 1000000000ULL)
    {
      currentFps = (uint32_t)((frameCount * 1000000000ULL) / (now - fpsLastTime));
      if (currentFps < minFps) minFps = currentFps;
      if (currentFps > maxFps) maxFps = currentFps;
      frameCount  = 0;
      fpsLastTime = now;
    }
    if (elapsedNs > 0ULL)
    {
      avgFps = (uint32_t)((totalFrameCount * 1000000000ULL) / elapsedNs);
    }

    uint32_t displayMinFps = (minFps == 0xFFFFFFFFU) ? currentFps : minFps;
    _DrawTelemetryHud(bitmap, width, height, currentFps, avgFps, displayMinFps, maxFps,
                      elapsedMs, TOTAL_SCENE_QUADS * 2U, &inputState,
                      pScene->frameHistory, sparkIdx);

    VFSIOCTL(vesaFd, VFS_IOCTL_GRAPH_DRAWBITMAP, &bmpArgs);
  }

  /* 9. Show Exit Banner on Screen & Wait for Keypress Before Clearing */
  if (threadStarted)
  {
    if (inputState.running)
    {
      inputState.running = false;

      for (uint32_t y = (height / 2U) - 24U; y < (height / 2U) + 24U; ++y)
      {
        uint32_t* rowPtr = &bitmap[y * width];
        for (uint32_t x = (width / 2U) - 210U; x < (width / 2U) + 210U; ++x)
        {
          rowPtr[x] = 0xFF140828U;
        }
      }
      _DrawHudText2x(bitmap, width, (width / 2U) - 170U, (height / 2U) - 7U,
                     "DEMO COMPLETE - PRESS ANY KEY", 0xFF00FFAAU);
      VFSIOCTL(vesaFd, VFS_IOCTL_GRAPH_DRAWBITMAP, &bmpArgs);
    }

    JoinThread(pInputThread, NULL);
  }

  S_IOCTLSetModeArguments restoreMode = {
    .width       = CONFIG_VESA_RESOLUTION_X,
    .height      = CONFIG_VESA_RESOLUTION_Y,
    .bpp         = CONFIG_VESA_DEPTH,
    .refreshRate = CONFIG_VESA_REFRESH_RATE
  };
  VFSIOCTL(vesaFd, VFS_IOCTL_GRAPH_SET_VIDEOMODE, &restoreMode);

  VFSIOCTL(vesaFd, VFS_IOCTL_CONS_CLEAR, NULL);
  VFSIOCTL(vesaFd, VFS_IOCTL_CONS_FLUSH, NULL);
  VFSClose(vesaFd);

  KPrintf("DrawTest Summary -> AVG: %u FPS | MIN: %u FPS | MAX: %u FPS\n",
          avgFps, (minFps == 0xFFFFFFFFU) ? currentFps : minFps, maxFps);

  KFree(pScene);
  KFree(bitmap);
}
