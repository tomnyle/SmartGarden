#ifndef BOARD_IO_H
#define BOARD_IO_H

#include <stdint.h>

void boardIOBegin();
void boardWriteRelayMask(uint8_t activeMask);
uint8_t boardReadInputMask();

#endif // BOARD_IO_H
