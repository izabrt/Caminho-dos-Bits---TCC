#include "mp3_config.h"

// Baseado no teste isolado que reproduziu /mp3/0001.mp3 corretamente.
// UART0: RX0=GPIO3 (nao usado), TX0=GPIO1 -> 1k -> RX DFPlayer.
// Nao chamar Serial.begin() no projeto: UART0 e compartilhada com USB.
HardwareSerial mp3Serial(0);

namespace {
    struct ComandoMP3 { uint8_t cmd; uint16_t param; };
    constexpr uint8_t TAM_FILA = 16;
    constexpr unsigned long INTERVALO_COMANDOS_MS = 250;
    constexpr unsigned long TEMPO_CARTAO_MS = 2000;
    ComandoMP3 fila[TAM_FILA];
    uint8_t inicio = 0, quantidade = 0;
    bool uart_iniciada = false;
    unsigned long pronto_em = 0;
    unsigned long ultimo_envio = 0;
    bool primeiro_envio = true;

    void adicionar(uint8_t cmd, uint16_t parametro = 0) {
        if (!uart_iniciada || quantidade >= TAM_FILA) return;
        uint8_t pos = (inicio + quantidade) % TAM_FILA;
        fila[pos] = {cmd, parametro};
        ++quantidade;
    }

    void enviarComando(uint8_t comando, uint16_t parametro) {
        // Protocolo de 10 bytes identico ao teste que funcionou.
        uint8_t hi = parametro >> 8;
        uint8_t lo = parametro & 0xFF;
        uint16_t checksum = (uint16_t)(0 - (0xFF + 0x06 + comando + hi + lo));
        uint8_t quadro[10] = {
            0x7E, 0xFF, 0x06, comando, 0x00, hi, lo,
            (uint8_t)(checksum >> 8), (uint8_t)checksum, 0xEF
        };
        mp3Serial.write(quadro, sizeof(quadro));
        // Sem flush(), readState(), player.begin() ou espera de ACK.
    }
}

void dfplayer_init() {
    mp3Serial.begin(9600, SERIAL_8N1, 3, 1);
    uart_iniciada = true;
    pronto_em = millis() + TEMPO_CARTAO_MS;
    inicio = quantidade = 0;
    primeiro_envio = true;
    adicionar(0x09, 2);  // Selecionar microSD TF (como no teste funcional).
    adicionar(0x06, 20); // Volume 20/30 (como no teste funcional).
}

void dfplayer_update(unsigned long now) {
    if (!uart_iniciada || quantidade == 0) return;
    // Comparacoes com sinal permitem a passagem de millis() pelo overflow.
    if ((int32_t)(now - pronto_em) < 0) return;
    if (!primeiro_envio && now - ultimo_envio < INTERVALO_COMANDOS_MS) return;
    ComandoMP3 c = fila[inicio];
    inicio = (inicio + 1) % TAM_FILA;
    --quantidade;
    enviarComando(c.cmd, c.param);
    ultimo_envio = now;
    primeiro_envio = false;
}

void dfplayer_play_track(uint8_t track, bool loop) {
    if (!uart_iniciada) return;
    // Nao interrompe os comandos pendentes de selecionar TF e volume.
    // A selecao de arquivos usa 0x12, comprovado no teste isolado.
    adicionar(0x19, 1);     // Desativa loop anterior.
    adicionar(0x16, 0);     // Para faixa anterior.
    adicionar(0x12, track); // Reproduz /mp3/000N.mp3.
    if (loop) adicionar(0x19, 0); // Solicita repetir a faixa atual.
}

void dfplayer_play(uint8_t track) {
    adicionar(0x12, track);
}

void dfplayer_stop() {
    adicionar(0x19, 1);
    adicionar(0x16, 0);
}

void dfplayer_setVolume(uint8_t vol) {
    adicionar(0x06, vol > 30 ? 30 : vol);
}

void dfplayer_play_advert(uint8_t track) {
    // 0x13 = ADVERT/000N.mp3; musica em andamento pode ser interrompida.
    adicionar(0x13, track);
}

bool dfplayer_is_playing() {
    // Nao e possivel saber sem receber resposta UART ou usar pino BUSY.
    return false;
}
