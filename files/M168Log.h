#ifndef M168_LOG_H_
#define M168_LOG_H_
// RAM-кольцо: не чистится между тёплыми перезагрузками
#define M168_RING_BASE   0xCDF00000UL
#define M168_RING_SIZE   0x00100000UL
#define M168_RING_MAGIC  0x384D4752U   // "RGM8"
#define M168_RING_DATA   (M168_RING_SIZE - 512)
typedef struct { UINT32 Magic; UINT32 Cursor; UINT32 Wrapped; UINT32 Boots; } M168_RING;
#define M168_FB          0x9E000000UL
#define M168_FB_W        720

// квадрат 40x40 в правом верхнем углу, Slot считается справа налево
static inline void M168Square (UINT32 Slot, UINT32 Color)
{
#ifdef M168_SCREEN_DEBUG
  UINT32 x, y;
  for (y = 4; y < 44; y++) {
    for (x = M168_FB_W - 48 - Slot * 48; x < M168_FB_W - 8 - Slot * 48; x++) {
      ((volatile UINT32 *)M168_FB)[y * M168_FB_W + x] = Color;
    }
  }
#else
  (VOID)Slot; (VOID)Color;   // квадраты выключены
#endif
}
#endif
