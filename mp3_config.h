
#pragma once

#include <Arduino.h>
#include "DFRobotDFPlayerMini.h"

extern HardwareSerial mp3Serial;
extern DFRobotDFPlayerMini player;

extern bool dfplayer_ready;

void dfplayer_init();

void dfplayer_play(uint8_t track);

void dfplayer_play_track(uint8_t track, bool loop);

void dfplayer_stop();

void dfplayer_setVolume(uint8_t vol);

void dfplayer_play_advert(uint8_t track);

bool dfplayer_is_playing();

void dfplayer_update(unsigned long now);