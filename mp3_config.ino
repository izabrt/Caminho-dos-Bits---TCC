#include "mp3_config.h"

HardwareSerial mp3Serial(0);
DFRobotDFPlayerMini player;

bool dfplayer_ready = false;

namespace {
    constexpr uint8_t VOLUME_FIXO = 15;
    constexpr unsigned long INTERVALO_MS = 500;

    uint8_t faixa_atual = 0;
    bool faixa_em_repeticao = false;
    bool advert_solicitado = false;
}

void dfplayer_init() {
    mp3Serial.begin(9600, SERIAL_8N1, 3, 1);

    delay(3000);

    dfplayer_ready = player.begin(mp3Serial, false, false);

    if (!dfplayer_ready) return;

    player.outputDevice(DFPLAYER_DEVICE_SD);
    delay(INTERVALO_MS);

    player.volume(VOLUME_FIXO);
    delay(INTERVALO_MS);

    faixa_atual = 0;
    faixa_em_repeticao = false;
    advert_solicitado = false;
}

void dfplayer_play_track(uint8_t track, bool loop) {
    if (!dfplayer_ready || track == 0) return;

    // Mantem a mesma musica durante as fases.
    if (loop && faixa_atual == track && faixa_em_repeticao) {
        return;
    }

    // Encerra uma possivel interrupcao por efeito sonoro.
    if (advert_solicitado) {
        player.stopAdvertise();
        delay(INTERVALO_MS);

        advert_solicitado = false;
    }

    // Encerra completamente a reproducao anterior.
    if (faixa_atual != 0) {
        player.disableLoop();
        delay(INTERVALO_MS);

        player.stop();
        delay(INTERVALO_MS);
    }

    // Inicia a nova musica.
    if (loop) {
        player.loop(track);
    } else {
        player.playMp3Folder(track);
    }

    delay(INTERVALO_MS);

    faixa_atual = track;
    faixa_em_repeticao = loop;
}

void dfplayer_play(uint8_t track) {
    dfplayer_play_track(track, false);
}

void dfplayer_stop() {
    if (!dfplayer_ready) return;

    if (advert_solicitado) {
        player.stopAdvertise();
        delay(INTERVALO_MS);

        advert_solicitado = false;
    }

    player.disableLoop();
    delay(INTERVALO_MS);

    player.stop();
    delay(INTERVALO_MS);

    faixa_atual = 0;
    faixa_em_repeticao = false;
}

void dfplayer_setVolume(uint8_t vol) {
    (void)vol;

    if (!dfplayer_ready) return;

    player.volume(VOLUME_FIXO);
}

void dfplayer_play_advert(uint8_t track) {
    if (!dfplayer_ready || track == 0) return;

    player.advertise(track);

    advert_solicitado = true;
}

bool dfplayer_is_playing() {
    return false;
}

void dfplayer_update(unsigned long now) {
    (void)now;
}