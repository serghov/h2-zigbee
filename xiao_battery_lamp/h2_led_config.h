// The shared safe-mode code blinks "the red LED of the top button". On the lamp that is the
// XIAO's yellow user LED (lit when the pin is low).
#ifndef H2_LED_CONFIG_H
#define H2_LED_CONFIG_H

#include "lamp_board.h"
#define H2_LED_UP_R_PORT  LAMP_USERLED_PORT
#define H2_LED_UP_R_PIN   LAMP_USERLED_PIN

#endif
