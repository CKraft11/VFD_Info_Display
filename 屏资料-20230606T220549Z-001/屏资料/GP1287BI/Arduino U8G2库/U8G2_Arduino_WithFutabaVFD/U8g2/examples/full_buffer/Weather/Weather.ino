#include <U8g2lib.h>
//#include "ArduinoLowPower.h"
#include <Arduino.h>



#include <SPI.h>

#ifdef U8X8_HAVE_HW_I2C
#include <Wire.h>
#endif

#define MOSI  11
#define SCK   13
#define CS    10
#define RESET 9

//The following line will need changing depending on your screen

U8G2_GP1287AI_256X50_F_4W_HW_SPI u8g2(U8G2_R0, CS, U8X8_PIN_NONE, RESET);
//U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, /* reset=*/ U8X8_PIN_NONE);

void setup(void) {
  u8g2.begin();
}

void loop(void) {
  u8g2.clearBuffer();					// clear the internal memory
  u8g2.setFont(u8g2_7Segments_26x42_mn);	// choose a suitable font
  u8g2.drawStr(1,1,"06:15:60");	// write something to the internal memory
  u8g2.sendBuffer();					// transfer internal memory to the display
  delay(1000);  
}