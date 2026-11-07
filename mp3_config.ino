#include "mp3_config.h"

// Mesma UART e mesmo protocolo do teste isolado que funcionou.
// DFPlayer TX deve permanecer desconectado do GPIO3.
HardwareSerial mp3Serial(0);

namespace {
  struct ComandoMP3 { uint8_t cmd; uint16_t param; };
  constexpr uint8_t TAM_FILA = 16;
  constexpr unsigned long INTERVALO_COMANDOS_MS = 300;
  constexpr unsigned long TEMPO_CARTAO_MS = 2000;
  constexpr uint8_t VOLUME_FIXO = 10; // 0 a 30, altere aqui
  ComandoMP3 fila[TAM_FILA];
  uint8_t inicio = 0, quantidade = 0;
  bool uart_iniciada = false;
  bool primeiro_envio = true;
  bool faixa_em_repeticao = false;
  unsigned long pronto_em = 0, ultimo_envio = 0;

  void adicionar(uint8_t cmd, uint16_t parametro = 0) {
    if (!uart_iniciada || quantidade >= TAM_FILA) return;
    fila[(inicio + quantidade) % TAM_FILA] = {cmd, parametro};
    ++quantidade;
  }

  void enviarComando(uint8_t comando, uint16_t parametro) {
    uint8_t hi = parametro >> 8;
    uint8_t lo = parametro & 0xFF;
    uint16_t checksum = (uint16_t)(0 - (0xFF + 0x06 + comando + hi + lo));
    uint8_t quadro[10] = {
      0x7E, 0xFF, 0x06, comando, 0x00, hi, lo,
      (uint8_t)(checksum >> 8), (uint8_t)checksum, 0xEF
    };
    mp3Serial.write(quadro, sizeof(quadro));
  }
}

void dfplayer_init() {
  mp3Serial.begin(9600, SERIAL_8N1, 3, 1);
  uart_iniciada = true;
  pronto_em = millis() + TEMPO_CARTAO_MS;
  inicio = quantidade = 0;
  primeiro_envio = true;
  faixa_em_repeticao = false;
  // Sequencia de inicializacao IDENTICA ao teste isolado:
  adicionar(0x09, 2);   // Seleciona microSD
  adicionar(0x06, VOLUME_FIXO);  // Volume fixo na inicializacao
}

void dfplayer_update(unsigned long now) {
  if (!uart_iniciada || quantidade == 0) return;
  if ((int32_t)(now - pronto_em) < 0) return;
  if (!primeiro_envio && (now - ultimo_envio) < INTERVALO_COMANDOS_MS) return;
  ComandoMP3 c = fila[inicio];
  inicio = (inicio + 1) % TAM_FILA;
  --quantidade;
  enviarComando(c.cmd, c.param);
  ultimo_envio = now;
  primeiro_envio = false;
}

void dfplayer_play_track(uint8_t track, bool loop) {
  if (!uart_iniciada) return;
  // Nao envia STOP antes da primeira musica: reproduz com o comando 0x12
  // que funcionou no teste isolado. Uma nova faixa substitui a anterior.
  if (faixa_em_repeticao) adicionar(0x19, 1);  // Desliga loop anterior
  adicionar(0x12, track);                      // /mp3/000N.mp3
  if (loop) adicionar(0x19, 0);               // Repete a faixa atual
  adicionar(0x06, VOLUME_FIXO);                // Reafirma volume ao trocar faixa
  faixa_em_repeticao = loop;
}

void dfplayer_play(uint8_t track) {
  dfplayer_play_track(track, false);
}

void dfplayer_stop() {
  if (!uart_iniciada) return;
  adicionar(0x16, 0);
  faixa_em_repeticao = false;
}

void dfplayer_setVolume(uint8_t vol) {
  adicionar(0x06, vol > 30 ? 30 : vol);
}

void dfplayer_play_advert(uint8_t track) {
  // Reproduz /ADVERT/000N.mp3, retomando musica apos o efeito
  adicionar(0x13, track);
  adicionar(0x06, VOLUME_FIXO); // Mantem o volume apos o efeito
}

bool dfplayer_is_playing() {
  // Sem pino BUSY e sem comunicacao RX nao e possivel consultar o estado.
  return false;
}
