/* Board selection: Makefile passes -DBOARD_HEADER='"boards/<board>/board.h"'. */
#ifndef BOARD_SELECT_H
#define BOARD_SELECT_H

#ifndef BOARD_HEADER
#error "BOARD_HEADER is not defined; build through the Makefile with BOARD=<name>"
#endif

#include BOARD_HEADER

#endif /* BOARD_SELECT_H */
