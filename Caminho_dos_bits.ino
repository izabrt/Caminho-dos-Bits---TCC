 #include <Adafruit_NeoPixel.h>
#include <Adafruit_GFX.h>
#include <Adafruit_GrayOLED.h>
#include <Adafruit_SPITFT.h>
#include <Adafruit_SPITFT_Macros.h>
#include <gfxfont.h>
#include "game_types.h"
#include <Fonts/TomThumb.h>
#include "mp3_config.h"

// ── Variáveis externas declaradas em Display.ino ──────────────────────────────
extern GameMode game_mode;
extern int      current_screen;
extern void     reading_next();
extern void     reading_prev(); 
extern void     reading_show_current();
extern void     desenharFaseAtual();
extern void     alterar_cor_joystick();
extern bool     exibir_resultado;
extern bool     estado_joystick_painel;
extern uint16_t hueToRGB565(int hue);

// logic_gate_game_v6.ino
// 10 fases de portas lógicas — ESP32
// Base: v3 (dois botões + serial em paralelo, vitória sem travar)
//
// Hardware:
//   Cinco botoes digitais: DIREITA, ESQUERDA, CIMA, BAIXO, CLIQUE
//   Consulte a tabela de pinos abaixo. Todos os contatos vao ao GND.

// ── Cinco botoes digitais (todos acionam ao conectar ao GND) ────────────────
// GPIO 32, 33 e 21: pull-up INTERNO.
// GPIO 34 e 35: SOMENTE ENTRADA, sem pull-up interno; requerem resistor
// EXTERNO de 10 kOhms entre o GPIO e o 3V3 (nao usar 5V).
#define BTN_DIREITA  32
#define BTN_ESQUERDA 33
#define BTN_CIMA     34
#define BTN_BAIXO    35
#define BTN_CLIQUE   21
#define BTN_DEBOUNCE_MS 35
#define BTN_DEBUG_INTERVAL_MS 1000
#define BTN_NUM_SCREENS 5  // Quantidade de telas do modo de instrucoes

// ── Dimensões máximas ─────────────────────────────────────────────────────────

// Fase 10 tem 18 nós — MAX_N=20 dá margem para novas fases
#define MAX_N      20
#define MAX_INPUTS  6

// Animação da borda
#define PERIMETER       188      // número de pixels na borda externa (2*(64+32)-4)
#define SNAKE_LENGTH    16          // comprimento da cobrinha (8 pixels)
#define BORDER_SPEED_MS 60       // intervalo entre cada movimento da cobrinha (ms)

#define RGB_R 22
#define RGB_G 2

#define NUMERO_LEDS 6
#define PIN_DATA_LEDS 18
// Objeto de controle da fita de LEDs
Adafruit_NeoPixel fita_LED(NUMERO_LEDS, PIN_DATA_LEDS);

void rgb_verde()    { digitalWrite(RGB_R, LOW);  digitalWrite(RGB_G, HIGH); }
void rgb_vermelho() { digitalWrite(RGB_R, HIGH); digitalWrite(RGB_G, LOW);  }
void rgb_neutro()   { digitalWrite(RGB_R, HIGH); digitalWrite(RGB_G, HIGH); } // Mistura = Amarelo

// ── Tipos de porta ────────────────────────────────────────────────────────────

typedef enum {
    GATE_BUFFER, // f(x) = x  (entradas e saída)
    GATE_AND,    // f = true se TODOS os predecessores forem true
    GATE_OR,     // f = true se ALGUM predecessor for true
    GATE_NOT     // f = !predecessor
} GateKind;

// Enum semântico para as faixas — evita números mágicos espalhados
enum class GameTrack : uint8_t {
  MENU         = 1,
  GAMEPLAY     = 2,
  TUTORIAL_AND = 3,
  TUTORIAL_OR  = 4,
  TUTORIAL_NOT = 5,
};

// Estado de áudio — controle de loop sem blocking
static GameTrack current_track   = GameTrack::MENU;
static bool      audio_looping   = false;
static unsigned long last_audio_check = 0;
#define AUDIO_POLL_MS 500  // intervalo de polling para reloop (ms)

void playGameMusic(GameTrack track, bool loop = false) {
    current_track  = track;
    audio_looping  = loop;
    
    // Intertravamento físico: limpa o buffer do decodificador MP3
    dfplayer_stop(); 
    delay(30); // Tempo de assentamento (30ms) exigido pelo chip UART do módulo
    
    dfplayer_play(static_cast<uint8_t>(track));
}

void onGameStart() {
    // Quando sai do modo de leitura e entra no jogo (Fase 1)
    playGameMusic(GameTrack::TUTORIAL_AND, false);
}

// void onGameOver() {
//   dfplayer_setVolume(20);
//   playGameMusic(GameTrack::GAMEOVER);
// }

// ── Estado global do circuito ─────────────────────────────────────────────────

// Matriz de adjacência MAX_N×MAX_N — topologia do circuito atual
// adjacency[i][j]=true → aresta de i para j (j depende de i)
// Resetada e recarregada a cada troca de fase por load_phase()
bool     adjacency[MAX_N][MAX_N];
bool     values[MAX_N];     // valor lógico atual de cada nó
GateKind kinds[MAX_N];      // tipo funcional de cada nó
int      input_ids[MAX_INPUTS];    // índices dos nós de entrada
char     input_labels[MAX_INPUTS]; // letra de cada entrada ('A'..'F')
int      num_nos;      // total de nós da fase atual
int      num_inputs;   // total de entradas da fase atual
int      output_id;    // índice do nó de saída S

// Cada botao executa uma acao por pressionamento (sem repeticao ao segurar).
enum ButtonIndex : uint8_t { DIR = 0, ESQ, CIMA, BAIXO, CLIQUE, BTN_TOTAL };
const uint8_t button_pins[BTN_TOTAL] = {
    BTN_DIREITA, BTN_ESQUERDA, BTN_CIMA, BTN_BAIXO, BTN_CLIQUE
};
const char* const button_names[BTN_TOTAL] = {
    "DIREITA", "ESQUERDA", "CIMA", "BAIXO", "CLIQUE"
};
bool button_stable[BTN_TOTAL] = {false};
bool button_last_raw[BTN_TOTAL] = {false};
unsigned long button_change_at[BTN_TOTAL] = {0};
unsigned long last_button_debug = 0;

static GameMode prev_game_mode = MODE_READING;
const int NUM_PHASES = 13;
static unsigned long result_timer_start = 0;

bool display_dirty = true;  // true = precisa redesenhar

// ── Globais para o timer de celebração ───────────────────────────────────────
static unsigned long victory_timer_start = 0;
static bool          victory_pending     = false;  // aguardando avançar fase
static bool          defeat_pending      = false;  // aguardando resetar

// ── Temporização do Efeito Pisca (Blink) ──────────────────────────────────
unsigned long last_blink_time = 0;
const unsigned long BLINK_INTERVAL = 300; // Tempo em milissegundos (f = 1Hz)
bool blink_state = true;                  // true = renderiza entrada, false = oculta

// No topo do arquivo, junto com as outras globais
uint16_t rainbow_text_color = 0;      // cor atual para os textos
unsigned long last_rainbow_update = 0;
const unsigned long RAINBOW_INTERVAL = 80; // ms entre cada mudança de cor

int       snake_head = 0;             // posição atual da cabeça (0..187)
int       snake_body[SNAKE_LENGTH];   // armazena as posições de cada segmento
unsigned long last_snake_move = 0;
bool      snake_initialized = false;

// ── Estado do jogo ────────────────────────────────────────────────────────────

int  current_phase  = 1;
int  selected_input = 0;
bool phase_won      = false; // true após S=1; BTN_CYCLE avança fase

int vidas = 3;
int movimentos = 0;

unsigned long last_led_update = 0;
#define LED_UPDATE_MS 50  // atualiza a fita a 20Hz, independente do display

// ── Fórmulas para exibição ────────────────────────────────────────────────────

const char* phase_formulas[NUM_PHASES] = {
    "A B (AND)",           // Fase 1 (Tutorial)
    "A + B (OR)",          // Fase 2 (Tutorial)
    "~A (NOT)",            // Fase 3 (Tutorial)
    "(A~E)+(~AE)",         // Fase 4 (Antiga Fase 1)
    "(A~B)+(BF)",          // Fase 5
    "(~AC)+(~A~E)",        // Fase 6
    "(AB)+((D+E)~F)",      // Fase 7
    "((~AB)(~C~D))(EF)",   // Fase 8
    "(((~AB)((C+D)~(CD)))E)~F", // Fase 9
    "(~(~AB))(~CD)(~EF)",  // Fase 10
    "((AB)(~(CD)))(E+F)",  // Fase 11
    "(~A+(BC))(~A+(F(DE)))",// Fase 12
    "(((A~B)C)+(~C(~AB)))+((DE)F)" // Fase 13
};

// ── Debounce ──────────────────────────────────────────────────────────────────

#define DEBOUNCE_MS 50
unsigned long last_cycle_press  = 0;
unsigned long last_toggle_press = 0;
bool prev_cycle  = HIGH;
bool prev_toggle = HIGH;

// ── Helpers de construção do circuito ────────────────────────────────────────

// Limpa todos os arrays e reseta o estado da interface
void clear_circuit() {
    for (int i = 0; i < MAX_N; i++) {
        values[i] = false;
        kinds[i]  = GATE_BUFFER;
        for (int j = 0; j < MAX_N; j++) adjacency[i][j] = false;
    }
    for (int i = 0; i < MAX_INPUTS; i++) {
        input_ids[i]    = 0;
        input_labels[i] = '?';
    }
    selected_input = 0;
    phase_won      = false;
}

// Atalho para definir uma aresta na matriz de adjacência
void edge(int from, int to) {
    adjacency[from][to] = true;
}

// ── Inicializadores de cada fase ──────────────────────────────────────────────

void init_fase_tutorial_and() {
    num_nos = 4; 
    num_inputs = 2; 
    output_id = 3;
    
    input_ids[0] = 0; input_labels[0] = 'A';
    input_ids[1] = 1; input_labels[1] = 'B';

    kinds[2] = GATE_AND;
    
    edge(0, 2); 
    edge(1, 2); 
    edge(2, 3); 
}

void init_fase_tutorial_or() {
    num_nos = 4; 
    num_inputs = 2; 
    output_id = 3;
    
    input_ids[0] = 0; input_labels[0] = 'A';
    input_ids[1] = 1; input_labels[1] = 'B';

    kinds[2] = GATE_OR;
    
    edge(0, 2); 
    edge(1, 2); 
    edge(2, 3); 
}

void init_fase_tutorial_not() {
    num_nos = 3; 
    num_inputs = 1; 
    output_id = 2;
    
    input_ids[0] = 0; input_labels[0] = 'A';

    kinds[1] = GATE_NOT;
    
    edge(0, 1); 
    edge(1, 2); 
}

void init_fase_1() {
    num_nos = 8; num_inputs = 2; output_id = 7;
    input_ids[0]=0; input_labels[0]='A';
    input_ids[1]=1; input_labels[1]='E';

    kinds[2]=GATE_NOT; kinds[3]=GATE_NOT;
    kinds[4]=GATE_AND; kinds[5]=GATE_AND;
    kinds[6]=GATE_OR;

    edge(0,2);            
    edge(1,3);            
    edge(0,4); edge(3,4); 
    edge(2,5); edge(1,5); 
    edge(4,6); edge(5,6); 
    edge(6,7);            
}

void init_fase_2() {
    num_nos = 8; num_inputs = 3; output_id = 7;
    input_ids[0]=0; input_labels[0]='A';
    input_ids[1]=1; input_labels[1]='B';
    input_ids[2]=2; input_labels[2]='F';

    kinds[3]=GATE_NOT;
    kinds[4]=GATE_AND; kinds[5]=GATE_AND;
    kinds[6]=GATE_OR;

    edge(1,3);            
    edge(0,4); edge(3,4); 
    edge(1,5); edge(2,5); 
    edge(4,6); edge(5,6); 
    edge(6,7);
}

void init_fase_3() {
    num_nos = 9; num_inputs = 3; output_id = 8;
    input_ids[0]=0; input_labels[0]='A';
    input_ids[1]=1; input_labels[1]='C';
    input_ids[2]=2; input_labels[2]='E';

    kinds[3]=GATE_NOT; kinds[4]=GATE_NOT;
    kinds[5]=GATE_AND; kinds[6]=GATE_AND;
    kinds[7]=GATE_OR;

    edge(0,3);            
    edge(2,4);            
    edge(3,5); edge(1,5); 
    edge(3,6); edge(4,6); 
    edge(5,7); edge(6,7); 
    edge(7,8);
}

void init_fase_4() {
    num_nos = 11; num_inputs = 5; output_id = 10;
    input_ids[0]=0; input_labels[0]='A';
    input_ids[1]=1; input_labels[1]='B';
    input_ids[2]=2; input_labels[2]='D';
    input_ids[3]=3; input_labels[3]='E';
    input_ids[4]=4; input_labels[4]='F';

    kinds[5]=GATE_AND; kinds[6]=GATE_OR; kinds[7]=GATE_NOT;
    kinds[8]=GATE_AND; kinds[9]=GATE_OR;

    edge(0,5); edge(1,5); 
    edge(2,6); edge(3,6); 
    edge(4,7);            
    edge(6,8); edge(7,8); 
    edge(5,9); edge(8,9); 
    edge(9,10);
}

void init_fase_5() {
    num_nos = 15; num_inputs = 6; output_id = 14;
    input_ids[0]=0; input_labels[0]='A';
    input_ids[1]=1; input_labels[1]='B';
    input_ids[2]=2; input_labels[2]='C';
    input_ids[3]=3; input_labels[3]='D';
    input_ids[4]=4; input_labels[4]='E';
    input_ids[5]=5; input_labels[5]='F';

    kinds[6]=GATE_NOT; kinds[7]=GATE_NOT; kinds[8]=GATE_NOT;
    kinds[9]=GATE_AND; kinds[10]=GATE_AND; kinds[11]=GATE_AND;
    kinds[12]=GATE_AND; kinds[13]=GATE_AND;

    edge(0,6);              
    edge(2,7);              
    edge(3,8);              
    edge(6,9);  edge(1,9);  
    edge(7,10); edge(8,10); 
    edge(4,11); edge(5,11); 
    edge(9,12); edge(10,12);
    edge(12,13);edge(11,13);
    edge(13,14);
}

void init_fase_6() {
    num_nos = 17; num_inputs = 6; output_id = 16;
    input_ids[0]=0; input_labels[0]='A';
    input_ids[1]=1; input_labels[1]='B';
    input_ids[2]=2; input_labels[2]='C';
    input_ids[3]=3; input_labels[3]='D';
    input_ids[4]=4; input_labels[4]='E';
    input_ids[5]=5; input_labels[5]='F';

    kinds[6]=GATE_NOT;  kinds[7]=GATE_NOT;
    kinds[8]=GATE_AND;
    kinds[9]=GATE_OR;   kinds[10]=GATE_AND; kinds[11]=GATE_NOT;
    kinds[12]=GATE_AND;
    kinds[13]=GATE_AND; kinds[14]=GATE_AND; kinds[15]=GATE_AND;

    edge(0,6);              
    edge(5,7);              
    edge(6,8);  edge(1,8);  
    edge(2,9);  edge(3,9);  
    edge(2,10); edge(3,10); 
    edge(10,11);            
    edge(9,12); edge(11,12);
    edge(8,13); edge(12,13);
    edge(13,14);edge(4,14); 
    edge(14,15);edge(7,15); 
    edge(15,16);
}

void init_fase_7() {
    num_nos = 16; num_inputs = 6; output_id = 15;
    input_ids[0]=0; input_labels[0]='A';
    input_ids[1]=1; input_labels[1]='B';
    input_ids[2]=2; input_labels[2]='C';
    input_ids[3]=3; input_labels[3]='D';
    input_ids[4]=4; input_labels[4]='E';
    input_ids[5]=5; input_labels[5]='F';

    kinds[6]=GATE_NOT; kinds[7]=GATE_NOT; kinds[8]=GATE_NOT;
    kinds[9]=GATE_AND; kinds[10]=GATE_NOT;
    kinds[11]=GATE_AND; kinds[12]=GATE_AND;
    kinds[13]=GATE_AND; kinds[14]=GATE_AND;

    edge(0,6);              
    edge(2,7);              
    edge(4,8);              
    edge(6,9);  edge(1,9);  
    edge(9,10);             
    edge(7,11); edge(3,11); 
    edge(8,12); edge(5,12); 
    edge(10,13);edge(11,13);
    edge(13,14);edge(12,14);
    edge(14,15);
}

void init_fase_8() {
    num_nos = 13; num_inputs = 6; output_id = 12;
    input_ids[0]=0; input_labels[0]='A';
    input_ids[1]=1; input_labels[1]='B';
    input_ids[2]=2; input_labels[2]='C';
    input_ids[3]=3; input_labels[3]='D';
    input_ids[4]=4; input_labels[4]='E';
    input_ids[5]=5; input_labels[5]='F';

    kinds[6]=GATE_AND; kinds[7]=GATE_AND; kinds[8]=GATE_NOT;
    kinds[9]=GATE_OR;
    kinds[10]=GATE_AND; kinds[11]=GATE_AND;

    edge(0,6);  edge(1,6);  
    edge(2,7);  edge(3,7);  
    edge(7,8);              
    edge(4,9);  edge(5,9);  
    edge(6,10); edge(8,10); 
    edge(10,11);edge(9,11); 
    edge(11,12);
}

void init_fase_9() {
    num_nos = 14; num_inputs = 6; output_id = 13;
    input_ids[0]=0; input_labels[0]='A';
    input_ids[1]=1; input_labels[1]='B';
    input_ids[2]=2; input_labels[2]='C';
    input_ids[3]=3; input_labels[3]='D';
    input_ids[4]=4; input_labels[4]='E';
    input_ids[5]=5; input_labels[5]='F';

    kinds[6]=GATE_NOT;
    kinds[7]=GATE_AND; kinds[8]=GATE_AND; kinds[9]=GATE_AND;
    kinds[10]=GATE_OR; kinds[11]=GATE_OR;
    kinds[12]=GATE_AND;

    edge(0,6);              
    edge(1,7);  edge(2,7);  
    edge(3,8);  edge(4,8);  
    edge(5,9);  edge(8,9);  
    edge(6,10); edge(7,10); 
    edge(6,11); edge(9,11); 
    edge(10,12);edge(11,12);
    edge(12,13);
}

void init_fase_10() {
    num_nos = 18; num_inputs = 6; output_id = 17;
    input_ids[0]=0; input_labels[0]='A';
    input_ids[1]=1; input_labels[1]='B';
    input_ids[2]=2; input_labels[2]='C';
    input_ids[3]=3; input_labels[3]='D';
    input_ids[4]=4; input_labels[4]='E';
    input_ids[5]=5; input_labels[5]='F';

    kinds[6]=GATE_NOT; kinds[7]=GATE_NOT; kinds[8]=GATE_NOT;
    kinds[9]=GATE_AND; kinds[10]=GATE_AND;
    kinds[11]=GATE_AND; kinds[12]=GATE_AND;
    kinds[13]=GATE_AND; kinds[14]=GATE_AND;
    kinds[15]=GATE_OR;  kinds[16]=GATE_OR;

    edge(0,6);              
    edge(1,7);              
    edge(2,8);              
    edge(0,9);  edge(7,9);  
    edge(6,10); edge(1,10); 
    edge(9,11); edge(2,11); 
    edge(8,12); edge(10,12);
    edge(3,13); edge(4,13); 
    edge(13,14);edge(5,14); 
    edge(11,15);edge(12,15);
    edge(15,16);edge(14,16);
    edge(16,17);
}

// ── Dispatcher de fases ───────────────────────────────────────────────────────

void load_phase(int phase) {
    clear_circuit();
    exibir_resultado = false;

    switch (phase) {
        case 1:
            init_fase_tutorial_and();
            if (game_mode == MODE_PLAYING) {
                playGameMusic(GameTrack::TUTORIAL_AND, false);
            }
            break;
        case 2:
            init_fase_tutorial_or();
            playGameMusic(GameTrack::TUTORIAL_OR, false); // toca uma vez
            break;
        case 3:
            init_fase_tutorial_not();
            playGameMusic(GameTrack::TUTORIAL_NOT, false);
            break;
        case 4:
            init_fase_1();
            playGameMusic(GameTrack::GAMEPLAY, true);     // GAMEPLAY em loop a partir daqui
            break;
        case 5:  init_fase_2();  break;
        case 6:  init_fase_3();  break;
        case 7:  init_fase_4();  break;
        case 8:  init_fase_5();  break;
        case 9:  init_fase_6();  break;
        case 10: init_fase_7();  break;
        case 11: init_fase_8();  break;
        case 12: init_fase_9();  break;
        case 13: init_fase_10(); break;
    }

    atualizar_rgb();
    atualizar_fita_led();
}

// ── Lógica do circuito ────────────────────────────────────────────────────────

bool is_input(int node) {
    for (int i = 0; i < num_inputs; i++) {
        if (input_ids[i] == node) return true;
    }
    return false;
}

void propagate() {
    for (int node = 0; node < num_nos; node++) {
        if (is_input(node)) continue;

        // Coleta predecessores consultando a coluna `node` da matriz
        bool inputs[MAX_N];
        int  n_in = 0;
        for (int i = 0; i < num_nos; i++) {
            if (adjacency[i][node]) inputs[n_in++] = values[i];
        }
        if (n_in == 0) continue;

        switch (kinds[node]) {
            case GATE_AND: {
                bool r = true;
                for (int k = 0; k < n_in; k++) if (!inputs[k]) { r=false; break; }
                values[node] = r; break;
            }
            case GATE_OR: {
                bool r = false;
                for (int k = 0; k < n_in; k++) if (inputs[k])  { r=true;  break; }
                values[node] = r; break;
            }
            case GATE_NOT:    values[node] = !inputs[0]; break;
            case GATE_BUFFER: values[node] =  inputs[0]; break;
        }
    }
}

// Alterna entrada pelo índice em input_ids[] e repropaga
void toggle_input(int input_index) {
    int node_id = input_ids[input_index];
    values[node_id] = !values[node_id];
    movimentos++;
    
    exibir_resultado = false; // <-- Esconde as cores ao fazer um novo movimento
    
    propagate();
    atualizar_rgb();
    atualizar_fita_led();
    display_dirty = true;
}

void advance_phase() {
    if (current_phase <= NUM_PHASES) {
        current_phase++;
        
        if (current_phase <= NUM_PHASES) {
            load_phase(current_phase);
            propagate();
        } else {
            // Atingiu o fim do jogo (Fase Virtual 14)
            num_inputs = 0; // Desarma o laço de atualização do Blink IHM
            fita_LED.clear();
            fita_LED.show();
        }
    }
    display_dirty = true;
}

void check_victory() {
    exibir_resultado = true;
    display_dirty    = true;
    result_timer_start = millis();

    if (values[output_id]) {
        phase_won            = true;
        victory_pending      = true;
        
        // Dispara a interrupção de hardware para o som de ACERTO (ADVERT/0002.mp3)
        // A música GAMEPLAY pausa sozinha e retorna automaticamente ao fim do efeito.
        dfplayer_play_advert(2); 
        
        atualizar_rgb();
        atualizar_fita_led();
    } else {
        vidas--;
        defeat_pending       = true;
        
        // Dispara a interrupção de hardware para o som de ERRO (ADVERT/0001.mp3)
        dfplayer_play_advert(1);
        
        atualizar_rgb();
        atualizar_fita_led();
    }
}

void previous_phase() {
    if (current_phase > 1) {
        current_phase--;
        load_phase(current_phase);
        propagate();
    }
    display_dirty = true;
}

void cycle_selected_input(int direction) {
    selected_input = (selected_input + direction + num_inputs) % num_inputs;
    atualizar_fita_led();
    display_dirty = true;
}

// ── Leitura e debounce dos cinco botoes ──────────────────────────────────────
// INPUT_PULLUP ou pull-up externo: LOW = PRESSIONADO, HIGH = SOLTO.
// Retorna true uma vez, quando o pressionamento fica estavel por 35 ms.
bool button_pressed_event(uint8_t id, unsigned long now) {
    bool raw_pressed = (digitalRead(button_pins[id]) == LOW);
    if (raw_pressed != button_last_raw[id]) {
        button_last_raw[id] = raw_pressed;
        button_change_at[id] = now;
    }
    if (raw_pressed != button_stable[id] &&
        now - button_change_at[id] >= BTN_DEBOUNCE_MS) {
        button_stable[id] = raw_pressed;
        Serial.printf("[BOTAO] %s | GPIO=%u | %s | modo=%s | tela=%d/%d | fase=%d\n",
            button_names[id], button_pins[id],
            raw_pressed ? "PRESSIONADO" : "SOLTO",
            game_mode == MODE_READING ? "INSTRUCOES" : "JOGO",
            current_screen + 1, BTN_NUM_SCREENS, current_phase);
        return raw_pressed;
    }
    return false;
}

void handle_buttons(unsigned long now) {
    // Faz a leitura de TODOS os botoes, inclusive os ignorados neste modo.
    // Cada evento relata se houve acao ou se foi ignorado.
    bool event[BTN_TOTAL];
    for (int i = 0; i < BTN_TOTAL; ++i)
        event[i] = button_pressed_event((uint8_t)i, now);

    // Estado periodico: ajuda a detectar fio solto, GPIO preso em LOW, etc.
    if (now - last_button_debug >= BTN_DEBUG_INTERVAL_MS) {
        last_button_debug = now;
        Serial.printf("[ESTADO] modo=%s | tela=%d/%d | fase=%d/%d | D=%d E=%d C=%d B=%d SW=%d (1=pressionado)\n",
            game_mode == MODE_READING ? "INSTRUCOES" : "JOGO",
            current_screen + 1, BTN_NUM_SCREENS, current_phase, NUM_PHASES,
            button_stable[DIR], button_stable[ESQ],
            button_stable[CIMA], button_stable[BAIXO], button_stable[CLIQUE]);
    }

    if (game_mode == MODE_READING) {
        if (event[DIR]) {
            int anterior = current_screen;
            Serial.printf("[NAV] DIREITA | tela anterior=%d/%d\n", anterior + 1, BTN_NUM_SCREENS);
            reading_next();
            Serial.printf("[NAV] RESULTADO | modo=%s | tela=%d/%d | fase=%d\n",
                game_mode == MODE_READING ? "INSTRUCOES" : "JOGO",
                current_screen + 1, BTN_NUM_SCREENS, current_phase);
        } else if (event[ESQ]) {
            int anterior = current_screen;
            Serial.printf("[NAV] ESQUERDA | tela anterior=%d/%d\n", anterior + 1, BTN_NUM_SCREENS);
            reading_prev();
            Serial.printf("[NAV] RESULTADO | tela=%d/%d (antes=%d/%d)\n",
                current_screen + 1, BTN_NUM_SCREENS, anterior + 1, BTN_NUM_SCREENS);
        }
        if (event[CLIQUE]) {
            if (current_screen == 3 || current_screen == 4) {
                alterar_cor_joystick();
                Serial.printf("[SW] Acao OK: alternou estado visual | tela=%d/%d\n",
                    current_screen + 1, BTN_NUM_SCREENS);
            } else {
                Serial.printf("[SW] Ignorado nesta tela: %d/%d\n", current_screen + 1, BTN_NUM_SCREENS);
            }
        }
        if (event[CIMA] || event[BAIXO])
            Serial.println("[NAV] CIMA/BAIXO ignorados nas instrucoes (navegacao = DIREITA/ESQUERDA)");
        return;
    }

    if (current_phase > NUM_PHASES) {
        if (event[DIR]) {
            Serial.println("[FINAL] DIREITA: reiniciando o jogo");
            reiniciar_para_bem_vindo();
        }
        return;
    }

    if (event[CLIQUE]) {
        Serial.printf("[JOGO] CLIQUE: alternando entrada %d | fase=%d\n",
            selected_input + 1, current_phase);
        toggle_input(selected_input);
    }
    // Mantem a prioridade original de Y (cima/baixo) antes de X (direita).
    if (event[BAIXO]) {
        cycle_selected_input(1);
        Serial.printf("[JOGO] BAIXO: entrada selecionada=%d/%d | fase=%d\n",
            selected_input + 1, num_inputs, current_phase);
    } else if (event[CIMA]) {
        cycle_selected_input(-1);
        Serial.printf("[JOGO] CIMA: entrada selecionada=%d/%d | fase=%d\n",
            selected_input + 1, num_inputs, current_phase);
    } else if (event[DIR]) {
        Serial.printf("[JOGO] DIREITA: verificar resultado da fase %d\n", current_phase);
        check_victory();
    }
    if (event[ESQ])
        Serial.println("[JOGO] ESQUERDA: sem acao associada (como no controle original)");
}

// ── Setup e Loop ──────────────────────────────────────────────────────────────

void setup_buttons() {
    pinMode(BTN_DIREITA, INPUT_PULLUP);
    pinMode(BTN_ESQUERDA, INPUT_PULLUP);
    pinMode(BTN_CLIQUE, INPUT_PULLUP);
    // 34 e 35 NAO oferecem INPUT_PULLUP no ESP32 classico.
    pinMode(BTN_CIMA, INPUT);
    pinMode(BTN_BAIXO, INPUT);
    for (int i = 0; i < BTN_TOTAL; i++) {
        button_stable[i] = button_last_raw[i] = (digitalRead(button_pins[i]) == LOW);
        button_change_at[i] = millis();
        Serial.printf("[BOOT BOTAO] %-8s GPIO=%u | inicial=%s\n",
            button_names[i], button_pins[i],
            button_stable[i] ? "PRESSIONADO (verifique ligacao)" : "SOLTO");
    }
    Serial.println("[BOOT] Botoes ativos: 32/33/21 pull-up interno; 34/35 pull-up externo 10k ao 3V3; todos fecham no GND.");
}

void atualizar_rgb() {
    if (exibir_resultado) {
        // Revela o resultado lógico real apenas após o jogador "prosseguir" (verificar)
        if (values[output_id]) {
            rgb_verde();
        } else {
            rgb_vermelho();
        }
    } else {
        // Mantém a cor de trabalho/mistura enquanto o jogador estiver operando as chaves
        rgb_neutro();
    }
}

// Sincroniza a fita de LEDs com o estado lógico e a interface do usuário
void atualizar_fita_led() {
    fita_LED.clear(); // Apaga o buffer anterior
    
    // Iteramos apenas até o número de entradas ativas na fase atual
    for (int i = 0; i < num_inputs; i++) {
        int node_id = input_ids[i];
        
        if (i == selected_input) {
            // A entrada sob o cursor pisca na cor correspondente ao nível lógico real
            if (blink_state) {
                if (values[node_id]) {
                    fita_LED.setPixelColor(i, fita_LED.Color(0, 255, 0));   // Verde Vivo (HIGH)
                } else {
                    fita_LED.setPixelColor(i, fita_LED.Color(255, 0, 0));   // Vermelho Vivo (LOW)
                }
            } else {
                fita_LED.setPixelColor(i, fita_LED.Color(0, 0, 0));         // Apagado no ciclo de oscilação
            }
        } else {
            // As outras entradas mantêm a sinalização em modo tênue (planta de monitoramento)
            if (values[node_id]) {
                fita_LED.setPixelColor(i, fita_LED.Color(0, 30, 0));        // Estado HIGH tênue
            } else {
                fita_LED.setPixelColor(i, fita_LED.Color(30, 0, 0));        // Estado LOW tênue
            }
        }
    }
    fita_LED.show(); // Dispara o sinal via periférico RMT do ESP32
}

void atualizar_fita_rainbow() {
    unsigned long now = millis();
    for (int i = 0; i < NUMERO_LEDS; i++) {
        int hue = ((now / 10) + (i * 60)) % 360;
        uint16_t cor565 = hueToRGB565(hue);
        // Converte 565 de volta para RGB888 para o NeoPixel
        uint8_t r = ((cor565 >> 11) & 0x1F) << 3;
        uint8_t g = ((cor565 >> 5)  & 0x3F) << 2;
        uint8_t b = ( cor565        & 0x1F) << 3;
        fita_LED.setPixelColor(i, fita_LED.Color(r, g, b));
    }
    fita_LED.show();
}

void setup() {
    Serial.begin(115200);
    Serial.println("\n[BOOT] Iniciando Caminho dos Bits - debug cinco botoes");
    delay(500); // dá tempo do monitor serial conectar

    setup_buttons();
    pinMode(RGB_R, OUTPUT);
    pinMode(RGB_G, OUTPUT);
    rgb_vermelho();

    fita_LED.begin();
    fita_LED.show();


    dfplayer_init();

    load_phase(current_phase);
    
    playGameMusic(GameTrack::MENU, true);

    propagate();

    inicializar_display();
    
    iniciarCoresFase();
    reading_show_current();
    Serial.printf("[BOOT] Tela de instrucoes %d/%d pronta. Pressione DIREITA para avancar.\n", current_screen + 1, 5);
}

void reiniciar_para_bem_vindo() {
    vidas          = 3;
    movimentos     = 0;
    current_phase  = 1;
    game_mode      = MODE_READING;
    current_screen = 0;
    
    // Prepara a fase 1 em background (sem tocar a música de gameplay ainda)
    load_phase(current_phase); 
    
    // Força o retorno do áudio e da tela inicial
    playGameMusic(GameTrack::MENU, true);
    reading_show_current(); 
}

void loop() {
    unsigned long now = millis();

    if (!victory_pending && !defeat_pending) {
        handle_buttons(now);
    }

    // ── Polling de reloop de áudio (substitui EQ/busy pin) ───────────────
    if (audio_looping && (now - last_audio_check >= AUDIO_POLL_MS)) {
        last_audio_check = now;
        if (!dfplayer_is_playing()) {
            dfplayer_play(static_cast<uint8_t>(current_track));
        }
    }

    if (now - last_led_update >= LED_UPDATE_MS) {
        last_led_update = now;
        if (game_mode == MODE_READING) {
            
            // Se estiver na cena "PRESSIONE" (Índice 3 do array reading_screens)
            if (current_screen == 3) {
                fita_LED.clear();
                // Verde se estado for true, Vermelho se for false
                uint32_t cor_sw = estado_joystick_painel ? fita_LED.Color(0, 220, 0) : fita_LED.Color(220, 0, 0);
                
                for (int i = 0; i < NUMERO_LEDS; i++) {
                    fita_LED.setPixelColor(i, cor_sw);
                }
                fita_LED.show();
            } 
            // Para as outras telas de leitura, mantém o arco-íris dinâmico
            else {
                atualizar_fita_rainbow();
            }
        }
    }

    if (game_mode == MODE_READING) {
        if (now - last_rainbow_update >= RAINBOW_INTERVAL) {
            last_rainbow_update = now;
            updateRainbowColor();               // calcula nova cor
            reading_show_current();             // redesenha a tela atual
        }
    }

    // 3. Máquina de Estados: Modo Jogo (Atualização de Lógica/Timers)
    if (game_mode == MODE_PLAYING) {
        // Oscilador não-bloqueante para a entrada selecionada
        if (now - last_blink_time >= BLINK_INTERVAL) {
            last_blink_time = now;
            blink_state = !blink_state; // Alterna o estado do bit (0/1)
            display_dirty = true;       // Aciona o gatilho para atualizar a IHM

            // Força a atualização do barramento periférico da fita de LED a cada transição do clock de pisca
            atualizar_fita_led();
        }
    }

    // ── Redesenha o circuito apenas quando necessário ──
    if (game_mode == MODE_PLAYING && display_dirty) {
        display_dirty = false;
        desenharFaseAtual();
    }

    // Timer de vitória: avança fase após 1s sem bloquear
    if (victory_pending && (millis() - result_timer_start >= 1000)) {
        victory_pending = false;
        advance_phase();
    }

    // Timer de derrota: reseta ou volta fase após 1.5s sem bloquear    
    if (defeat_pending && (millis() - result_timer_start >= 1500)) {
        defeat_pending = false;
        exibir_resultado = false; // <-- RESET: Retorna o display para as cores neutras
        display_dirty = true;     // <-- FORÇA REDESENHO: Avisa o renderizador da mudança
        
        if (vidas <= 0) {
            reiniciar_para_bem_vindo();
        }
    }
}
