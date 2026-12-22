// Pin map of the lamp: a Seeed XIAO MG24 Sense (EFR32MG24B220F1536IM48) wired to the lamp's LED board.
// Sources: Seeed's schematic v1.1 (XIAO_MGM240S_KICAD_Prj.pdf) and RESEARCH.md.
#ifndef LAMP_BOARD_H
#define LAMP_BOARD_H

#include "em_gpio.h"

// LED transistor gates (XIAO pads D2 and D3). High = LEDs on. No pull-downs on the board.
#define LAMP_WHITE_PORT     gpioPortC
#define LAMP_WHITE_PIN      2
#define LAMP_AMBER_PORT     gpioPortC
#define LAMP_AMBER_PIN      3

// Yellow user LED, from 3.3 V through 1.5 kOhm: lit when the pin is low.
#define LAMP_USERLED_PORT   gpioPortA
#define LAMP_USERLED_PIN    7

// Battery voltage: a load switch (enable, active high) feeds a 10k/10k divider read by the ADC.
#define LAMP_VBAT_EN_PORT   gpioPortD
#define LAMP_VBAT_EN_PIN    3
#define LAMP_VBAT_ADC_PORT  gpioPortD
#define LAMP_VBAT_ADC_PIN   4

// Motion sensor LSM6DS3TR-C: powered straight from a pin, I2C address 0x6A, pull-ups to its supply.
// Its interrupt outputs are not connected to anything.
#define LAMP_IMU_PWR_PORT   gpioPortD
#define LAMP_IMU_PWR_PIN    5
#define LAMP_IMU_SDA_PORT   gpioPortB
#define LAMP_IMU_SDA_PIN    2
#define LAMP_IMU_SCL_PORT   gpioPortB
#define LAMP_IMU_SCL_PIN    3
#define LAMP_IMU_I2C_ADDR   0x6A

// Antenna switch FM8625H: powered from one pin; select low = onboard ceramic antenna, high = U.FL.
#define LAMP_RFSW_PWR_PORT  gpioPortB
#define LAMP_RFSW_PWR_PIN   5
#define LAMP_RFSW_SEL_PORT  gpioPortB
#define LAMP_RFSW_SEL_PIN   4

// External SPI flash P25Q32SH (unused by the lamp; put into deep power-down at start).
#define LAMP_FLASH_CS_PORT   gpioPortA
#define LAMP_FLASH_CS_PIN    6
#define LAMP_FLASH_CLK_PORT  gpioPortA
#define LAMP_FLASH_CLK_PIN   0
#define LAMP_FLASH_MOSI_PORT gpioPortB
#define LAMP_FLASH_MOSI_PIN  0
#define LAMP_FLASH_MISO_PORT gpioPortB
#define LAMP_FLASH_MISO_PIN  1

// Serial console to the USB bridge chip (USART0). That chip is only powered from USB.
#define LAMP_CONSOLE_TX_PORT gpioPortA
#define LAMP_CONSOLE_TX_PIN  8
#define LAMP_CONSOLE_RX_PORT gpioPortA
#define LAMP_CONSOLE_RX_PIN  9

// Microphone supply enable (pulled down on the board, so off unless driven high).
#define LAMP_MIC_EN_PORT    gpioPortC
#define LAMP_MIC_EN_PIN     8

#endif
