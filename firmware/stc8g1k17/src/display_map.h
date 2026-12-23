#ifndef HU058_DISPLAY_MAP_H
#define HU058_DISPLAY_MAP_H

#include <stdint.h>
#include "protocol.h"

extern const uint8_t IS_WIRE[16];
extern const uint8_t COM_SEQ[4];

typedef struct {
  uint8_t units;
  uint8_t cs;
  uint16_t ss0;
  uint16_t ss1;
} BamStep;

typedef struct {
  BamStep step[12];
  uint8_t count;
  uint8_t is_wire;
} ScanSchedule;

uint8_t hu058_glyph(uint8_t ch);
void hu058_render_schedule(const Hu058Cmd *cmd, ScanSchedule *out);

#endif
