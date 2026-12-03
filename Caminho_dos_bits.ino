// NeoPixel controla a fita de LEDs. Os cabeçalhos GFX, OLED, SPI e de fontes dão suporte ao desenho do painel.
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
// game_mode seleciona instruções ou jogo. current_screen é o índice da tela de instruções, começando em 0.
extern GameMode game_mode;
extern int      current_screen;
// reading_next e reading_prev avançam ou voltam nas instruções. reading_show_current desenha a página selecionada.
extern void     reading_next();
extern void     reading_prev(); 
extern void     reading_show_current();
// desenharFaseAtual redesenha o circuito. alterar_cor_joystick alterna a demonstração visual do botão.
extern void     desenharFaseAtual();
extern void     alterar_cor_joystick();
// exibir_resultado controla a revelação da saída. estado_joystick_painel guarda o estado da demonstração.
extern bool     exibir_resultado;
extern bool     estado_joystick_painel;
// hueToRGB565 recebe o matiz hue em graus e devolve a cor compactada em 16 bits.
extern uint16_t hueToRGB565(int hue);

// logic_gate_game_v6.ino
// 10 fases de portas lógicas — ESP32
// Versao: cinco botoes + audio via UART0 dedicada (GPIO 3 RX0 / GPIO 1 TX0)

// ── Cinco botoes digitais (todos acionam ao conectar ao GND) ────────────────
// UART0 reservada ao DFPlayer: sem Monitor Serial USB durante a execucao.
// GPIO 32, 33 e 21: pull-up INTERNO.
// GPIO 34 e 35: SOMENTE ENTRADA, sem pull-up interno; requerem resistor
// EXTERNO de 10 kOhms entre o GPIO e o 3V3 (nao usar 5V).
// Mapa usado neste código. Direita usa GPIO32, esquerda GPIO33, cima GPIO34, baixo GPIO35 e clique GPIO0.
// O pull-up mantém o nível HIGH em repouso e o botão ligado ao GND produz LOW ao pressionar.
#define BTN_DIREITA  32
#define BTN_ESQUERDA 33
#define BTN_CIMA     34
#define BTN_BAIXO    35
#define BTN_CLIQUE   0
// Janela de estabilidade de 35 ms para filtrar oscilações mecânicas. A configuração das telas indica cinco páginas.
#define BTN_DEBOUNCE_MS 35
#define BTN_NUM_SCREENS 5  // Quantidade de telas do modo de instrucoes

// ── Dimensões máximas ─────────────────────────────────────────────────────────

// Fase 10 tem 18 nós — MAX_N=20 dá margem para novas fases
// Reserva espaço para até 20 nós do circuito e seis entradas controláveis.
#define MAX_N      20
#define MAX_INPUTS  6

// Animação da borda
// Borda de um painel de 64 × 32 pixels com 188 posições. SNAKE_LENGTH vale 16 neste código.
// BORDER_SPEED_MS representa o intervalo configurado de 60 ms por passo.
#define PERIMETER       188      // número de pixels na borda externa (2*(64+32)-4)
#define SNAKE_LENGTH    16          // comprimento da cobrinha (8 pixels)
#define BORDER_SPEED_MS 60       // intervalo entre cada movimento da cobrinha (ms)

// Saídas digitais dos canais vermelho e verde do LED indicador, respectivamente.
#define RGB_R 22
#define RGB_G 2

// Número de pixels da fita e GPIO que envia os dados de cor.
#define NUMERO_LEDS 6
#define PIN_DATA_LEDS 18
// Objeto de controle da fita de LEDs
Adafruit_NeoPixel fita_LED(NUMERO_LEDS, PIN_DATA_LEDS);

// Liga o canal verde e desliga o vermelho para indicar saída 1 após a verificação.
void rgb_verde()    { digitalWrite(RGB_R, LOW);  digitalWrite(RGB_G, HIGH); }
// Liga o canal vermelho e desliga o verde para indicar saída 0 após a verificação.
void rgb_vermelho() { digitalWrite(RGB_R, HIGH); digitalWrite(RGB_G, LOW);  }
// Liga ambos os canais para produzir amarelo enquanto o resultado está oculto.
void rgb_neutro()   { digitalWrite(RGB_R, HIGH); digitalWrite(RGB_G, HIGH); } // Mistura = Amarelo

// ── Tipos de porta ────────────────────────────────────────────────────────────

// Cada nó tem um tipo. BUFFER preserva o valor que recebe, AND exige todas as entradas em 1,
// OR exige pelo menos uma em 1 e NOT inverte sua entrada. As entradas do jogador são tratadas à parte.
typedef enum {
    GATE_BUFFER, // f(x) = x  (entradas e saída)
    GATE_AND,    // f = true se TODOS os predecessores forem true
    GATE_OR,     // f = true se ALGUM predecessor for true
    GATE_NOT     // f = !predecessor
} GateKind;

// Enum semântico para as faixas — evita números mágicos espalhados
// Os valores de 1 a 5 são os números de faixa do menu, dos três tutoriais e das fases principais.
enum class GameTrack : uint8_t {
  MENU         = 1,
  TUTORIAL_AND = 2,
  TUTORIAL_OR  = 3,
  TUTORIAL_NOT = 4,
  GAMEPLAY     = 5,
};

// Estado de áudio — controle de loop sem blocking
// current_track e audio_looping registram a faixa solicitada e a opção de repetição.
// last_audio_check e AUDIO_POLL_MS são declarados para consulta periódica, que o loop atual não executa.
static GameTrack current_track   = GameTrack::MENU;
static bool      audio_looping   = false;
// Instante reservado para a consulta de áudio. Nenhum trecho deste arquivo atualiza esse contador.
static unsigned long last_audio_check = 0;
#define AUDIO_POLL_MS 500  // intervalo de polling para reloop (ms)

// Solicita a faixa track ao DFPlayer. O parâmetro loop indica repetição e vale false por padrão.
// A função guarda a solicitação e converte o identificador da faixa para o número aceito pelo módulo.
void playGameMusic(GameTrack track, bool loop = false) {
    current_track  = track;
    audio_looping  = loop;
    
    // Intertravamento físico: limpa o buffer do decodificador MP3
    dfplayer_play_track(static_cast<uint8_t>(track), loop);
}

// Ao iniciar o jogo a partir das instruções, solicita a música do tutorial AND em repetição.
void onGameStart() {
    // Quando sai do modo de leitura e entra no jogo (Fase 1)
    playGameMusic(GameTrack::TUTORIAL_AND, true);
}

// void onGameOver() {
//   dfplayer_setVolume(20);
//   playGameMusic(GameTrack::GAMEOVER);
// }

// ── Estado global do circuito ─────────────────────────────────────────────────

// Cada nó representa uma entrada, uma porta ou a saída S. values guarda o bit atual, kinds guarda a operação,
// e input_ids e input_labels associam a posição de seleção ao nó e à letra exibida na interface.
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
// Esses índices identificam cada botão nas tabelas. BTN_TOTAL é a quantidade de botões.
enum ButtonIndex : uint8_t { DIR = 0, ESQ, CIMA, BAIXO, CLIQUE, BTN_TOTAL };
// Pinos na mesma ordem dos índices de ButtonIndex.
const uint8_t button_pins[BTN_TOTAL] = {
    BTN_DIREITA, BTN_ESQUERDA, BTN_CIMA, BTN_BAIXO, BTN_CLIQUE
};
// Nomes legíveis dos botões. Esta tabela é declarada, mas não é consultada pela leitura neste arquivo.
const char* const button_names[BTN_TOTAL] = {
    "DIREITA", "ESQUERDA", "CIMA", "BAIXO", "CLIQUE"
};
// button_stable guarda o estado confirmado e button_last_raw guarda a última leitura bruta.
// button_change_at registra, em milissegundos, quando a leitura bruta mudou pela última vez.
bool button_stable[BTN_TOTAL] = {false};
bool button_last_raw[BTN_TOTAL] = {false};
unsigned long button_change_at[BTN_TOTAL] = {0};

// prev_game_mode guarda o modo anterior previsto e não é consultado neste arquivo.
// NUM_PHASES define o total jogável. result_timer_start registra o momento da última verificação.
static GameMode prev_game_mode = MODE_READING;
const int NUM_PHASES = 10; //LEMBRAR DE AUMENTAR PARA 13 FASES
static unsigned long result_timer_start = 0;

bool display_dirty = true;  // true = precisa redesenhar

// ── Globais para o timer de celebração ───────────────────────────────────────
// victory_timer_start é declarado, mas o código usa result_timer_start para medir ambos os resultados.
// As duas flags impedem novos comandos enquanto a mensagem de acerto ou erro está visível.
static unsigned long victory_timer_start = 0;
static bool          victory_pending     = false;  // aguardando avançar fase
static bool          defeat_pending      = false;  // aguardando resetar

// ── Temporização do Efeito Pisca (Blink) ──────────────────────────────────
// last_blink_time marca a última alternância. A cada 300 ms inverte-se a visibilidade da seleção.
// Um ciclo completo com as duas metades dura 600 ms.
unsigned long last_blink_time = 0;
const unsigned long BLINK_INTERVAL = 300; // Tempo em milissegundos (f = 1Hz)
bool blink_state = true;                  // true = renderiza entrada, false = oculta

// No topo do arquivo, junto com as outras globais
// Cor do texto em RGB565, instante da última atualização e intervalo entre redesenhos nas instruções.
uint16_t rainbow_text_color = 0;      // cor atual para os textos
unsigned long last_rainbow_update = 0;
const unsigned long RAINBOW_INTERVAL = 80; // ms entre cada mudança de cor

// Dados da animação de borda. snake_head e snake_body guardam posições, last_snake_move marca o último passo
// e snake_initialized identifica a inicialização. O laço deste arquivo não movimenta esses segmentos.
int       snake_head = 0;             // posição atual da cabeça (0..187)
int       snake_body[SNAKE_LENGTH];   // armazena as posições de cada segmento
unsigned long last_snake_move = 0;
bool      snake_initialized = false;

// ── Estado do jogo ────────────────────────────────────────────────────────────

// current_phase começa em 1. selected_input é um índice em input_ids, começando em 0.
// phase_won registra o acerto. O avanço automático é comandado por victory_pending.
int  current_phase  = 1;
int  selected_input = 0;
bool phase_won      = false; // true após S=1; BTN_CYCLE avança fase

// A partida começa com três vidas e zero pontos.
int vidas = 3;
int pontos = 0;

// Marca a última atualização periódica da fita. O intervalo de 50 ms é usado nas telas de instruções.
unsigned long last_led_update = 0;
#define LED_UPDATE_MS 50  // atualiza a fita a 20Hz, independente do display

// ── Fórmulas para exibição ────────────────────────────────────────────────────

// Textos das fórmulas, em ordem de fase jogável. A justaposição indica AND, + indica OR e ~ indica NOT.
// A avaliação real usa kinds e adjacency. As linhas comentadas não fazem parte da tabela.
const char* phase_formulas[NUM_PHASES] = {
    "A B (AND)",           // Fase 1 (Tutorial)
    "A + B (OR)",          // Fase 2 (Tutorial)
    "~A (NOT)",            // Fase 3 (Tutorial)
    "(A~E)+(~AE)",         // Fase 4 (Antiga Fase 1)
    "(A~B)+(BF)",          // Fase 5
    "(~AC)+(~A~E)",        // Fase 6
    "(AB)+((D+E)~F)",      // Fase 7
    "((~AB)(~C~D))(EF)",   // Fase 8
    // "(((~AB)((C+D)~(CD)))E)~F", // Fase 9
    "(~(~AB))(~CD)(~EF)",  // Fase 9 - antiga 10
    "((AB)(~(CD)))(E+F)",  // Fase 10 - antiga 11
    // "(~A+(BC))(~A+(F(DE)))"// Fase 12
    // "(((A~B)C)+(~C(~AB)))+((DE)F)" // Fase 13
};

// ── Debounce ──────────────────────────────────────────────────────────────────

// Constante, instantes e estados dos controles de ciclo e alternância antigos.
// A leitura dos cinco botões abaixo usa BTN_DEBOUNCE_MS e os vetores próprios.
#define DEBOUNCE_MS 50
unsigned long last_cycle_press  = 0;
unsigned long last_toggle_press = 0;
bool prev_cycle  = HIGH;
bool prev_toggle = HIGH;

// ── Helpers de construção do circuito ────────────────────────────────────────

// As funções deste grupo alteram os vetores globais do circuito e não devolvem valor.
// Limpa todos os arrays e reseta o estado da interface
// Zera valores e conexões, restaura BUFFER como tipo padrão e limpa o cadastro das entradas.
// Também seleciona a primeira entrada e apaga a marca de vitória antes de montar outra fase.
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
// Registra uma ligação de from (índice do nó de origem) para to (índice do nó de destino).
// A linha da matriz identifica quem envia o sinal e a coluna identifica quem recebe.
void edge(int from, int to) {
    adjacency[from][to] = true;
}

// ── Inicializadores de cada fase ──────────────────────────────────────────────

// Cada inicializador preenche a contagem de nós e entradas, o índice da saída, o mapa de letras,
// os tipos das portas e as ligações. Os nós são numerados a partir de zero, em ordem de avaliação.
// Tutorial AND, fase jogável 1. A e B alimentam a porta do nó 2, cujo resultado chega à saída 3.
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

// Tutorial OR, fase jogável 2. A e B alimentam a porta do nó 2, cujo resultado chega à saída 3.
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

// Tutorial NOT, fase jogável 3. O nó 1 inverte A e encaminha o valor à saída 2.
void init_fase_tutorial_not() {
    num_nos = 3; 
    num_inputs = 1; 
    output_id = 2;
    
    input_ids[0] = 0; input_labels[0] = 'A';

    kinds[1] = GATE_NOT;
    
    edge(0, 1); 
    edge(1, 2); 
}

// Fase jogável 4. Inverte A e E, monta os termos A AND NOT E e NOT A AND E,
// e reúne os termos em uma OR antes da saída.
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

// Fase jogável 5. Inverte B, calcula A AND NOT B e B AND F, depois combina ambos por OR.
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

// Fase jogável 6. Inverte A e E. As portas AND geram NOT A AND C e NOT A AND NOT E,
// e a OR reúne os dois termos na saída.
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

// Fase jogável 7. Combina A AND B com um segundo termo, (D OR E) AND NOT F, usando OR.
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

// Fase jogável 8. Inverte A, C e D, depois combina NOT A AND B, NOT C AND NOT D e E AND F.
// A saída vale 1 somente quando os três termos valem 1.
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

// Monta o circuito que exige NOT A AND B, C ou D (um deles apenas), E e NOT F.
// A exclusividade de C e D vem de (C OR D) AND NOT (C AND D). load_phase não seleciona este inicializador.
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

// Fase jogável 9. A saída combina por AND os termos NOT (NOT A AND B), NOT C AND D e NOT E AND F.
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

// Fase jogável 10. Exige A AND B, a negação de C AND D e pelo menos um valor 1 entre E e F.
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

// Monta duas portas OR que compartilham NOT A, uma com B AND C e outra com D AND E AND F.
// A saída é a AND dessas duas portas. load_phase não seleciona este inicializador.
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

// Monta um circuito em que os termos (A AND NOT B) AND C, (NOT A AND B) AND NOT C,
// e D AND E AND F são reunidos por OR. load_phase não seleciona este inicializador.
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

// Carrega o circuito da fase jogável phase, numerada de 1 a 10. Limpa o estado anterior,
// monta as conexões, solicita a trilha em modo jogo e atualiza os LEDs.
void load_phase(int phase) {
    clear_circuit();
    exibir_resultado = false;

    // As fases 1 a 3 são tutoriais. As demais seguem a sequência indicada pelos casos, que salta init_fase_6.
    switch (phase) {
        case 1:
            init_fase_tutorial_and();
            break;

        case 2:
            init_fase_tutorial_or();
            break;

        case 3:
            init_fase_tutorial_not();
            break;

        case 4:
            init_fase_1();
            break;

        case 5:
            init_fase_2();
            break;

        case 6:
            init_fase_3();
            break;

        case 7:
            init_fase_4();
            break;

        case 8:
            init_fase_5();
            break;

        case 9:
            init_fase_7();
            break;

        case 10:
            init_fase_8();
            break;
    }

    // Cada tutorial tem uma faixa própria. As fases principais compartilham GAMEPLAY em repetição.
    // Gerenciamento centralizado das musicas.
    if (game_mode == MODE_PLAYING) {

        switch (phase) {
            case 1:
                playGameMusic(GameTrack::TUTORIAL_AND, true);
                break;

            case 2:
                playGameMusic(GameTrack::TUTORIAL_OR, true);
                break;

            case 3:
                playGameMusic(GameTrack::TUTORIAL_NOT, true);
                break;

            default:
                if (phase >= 4 && phase <= NUM_PHASES) {
                    playGameMusic(GameTrack::GAMEPLAY, true);
                }
                break;
        }
    }

    atualizar_rgb();
    atualizar_fita_led();
}

// ── Lógica do circuito ────────────────────────────────────────────────────────

// Retorna true quando node é um dos índices em input_ids das entradas ativas da fase.
bool is_input(int node) {
    for (int i = 0; i < num_inputs; i++) {
        if (input_ids[i] == node) return true;
    }
    return false;
}

// Recalcula os nós em ordem crescente de índice. Cada predecessor deve ter sido calculado antes do nó que o recebe.
// Preserva os valores fornecidos pelo jogador e deixa intactos os nós sem sinal de entrada.
void propagate() {
    for (int node = 0; node < num_nos; node++) {
        if (is_input(node)) continue;

        // Coleta predecessores consultando a coluna `node` da matriz
        // inputs guarda os valores recebidos pelo nó atual. n_in conta quantos valores foram coletados.
        bool inputs[MAX_N];
        int  n_in = 0;
        for (int i = 0; i < num_nos; i++) {
            if (adjacency[i][node]) inputs[n_in++] = values[i];
        }
        if (n_in == 0) continue;

        // AND parte de true até encontrar um 0. OR parte de false até encontrar um 1.
        // NOT e BUFFER usam o primeiro predecessor coletado. r guarda o resultado temporário.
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
// input_index é a posição da entrada na lista. node_id é o nó do circuito associado a ela.
// Alterna o bit, esconde o resultado anterior e recalcula o circuito e sua representação visual.
void toggle_input(int input_index) {
    int node_id = input_ids[input_index];
    values[node_id] = !values[node_id];
    
    exibir_resultado = false; // <-- Esconde as cores ao fazer um novo movimento
    
    propagate();
    atualizar_rgb();
    atualizar_fita_led();
    display_dirty = true;
}

// Avança current_phase e recalcula o circuito. Após a última fase, current_phase fica em NUM_PHASES + 1,
// que sinaliza a tela final. Nesse caso, remove as entradas ativas e apaga a fita.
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

// Verifica a saída do circuito, mostra o resultado e inicia a espera medida por millis().
// Saída 1 soma dez pontos e agenda o avanço. Saída 0 tira uma vida e até cinco pontos, com mínimo de zero.
void check_victory() {
    exibir_resultado = true;
    display_dirty    = true;
    result_timer_start = millis();

    if (values[output_id]) {
        phase_won            = true;
        victory_pending      = true;
        pontos += 10;
        
        // Dispara a interrupção de hardware para o som de ACERTO (ADVERT/0002.mp3)
        // A música GAMEPLAY pausa sozinha e retorna automaticamente ao fim do efeito.
        // O parâmetro 2 identifica o efeito de acerto na pasta de anúncios do DFPlayer.
        dfplayer_play_advert(2); 
        
        atualizar_rgb();
        atualizar_fita_led();
    } else {
        vidas--;
        pontos -= 5;

        if (pontos <= 0) {
            pontos = 0;
        }
        
        defeat_pending       = true;
        
        // Dispara a interrupção de hardware para o som de ERRO (ADVERT/0001.mp3)
        // O parâmetro 1 identifica o efeito de erro na pasta de anúncios do DFPlayer.
        dfplayer_play_advert(1);
        
        atualizar_rgb();
        atualizar_fita_led();
    }
}

// Volta uma fase, respeitando o limite da primeira. Recalcula o circuito se recuar e solicita redesenho.
// O controlador atual dos botões não chama esta função.
void previous_phase() {
    if (current_phase > 1) {
        current_phase--;
        load_phase(current_phase);
        propagate();
    }
    display_dirty = true;
}

// Move a seleção pelo deslocamento direction. O resto da divisão faz a seleção circular.
// O chamador usa +1 ou -1 durante uma fase com pelo menos uma entrada.
void cycle_selected_input(int direction) {
    selected_input = (selected_input + direction + num_inputs) % num_inputs;
    atualizar_fita_led();
    display_dirty = true;
}

// ── Leitura e debounce dos cinco botoes ──────────────────────────────────────
// INPUT_PULLUP ou pull-up externo: LOW = PRESSIONADO, HIGH = SOLTO.
// Retorna true uma vez, quando o pressionamento fica estavel por 35 ms.
// id é o índice do botão e now é o instante da leitura em milissegundos.
// Retorna true no instante em que confirma um novo pressionamento. Confirma a soltura sem gerar evento.
bool button_pressed_event(uint8_t id, unsigned long now) {
    bool raw_pressed = (digitalRead(button_pins[id]) == LOW);
    if (raw_pressed != button_last_raw[id]) {
        button_last_raw[id] = raw_pressed;
        button_change_at[id] = now;
    // O instante da mudança é atualizado sempre que a leitura oscila, reiniciando a janela de estabilidade.
    }
    if (raw_pressed != button_stable[id] &&
        now - button_change_at[id] >= BTN_DEBOUNCE_MS) {
        button_stable[id] = raw_pressed;
        return raw_pressed;
    }
    return false;
}

// Recebe now em milissegundos e preenche event com os novos pressionamentos.
// A função distribui os comandos conforme o modo, a tela e a fase atuais.
void handle_buttons(unsigned long now) {
    bool event[BTN_TOTAL];
    for (int i = 0; i < BTN_TOTAL; ++i) {
        event[i] = button_pressed_event((uint8_t)i, now);
    }

    if (game_mode == MODE_READING) {
        // Primeira tela (bem-vindo): qualquer botao avanca
        if (current_screen == 0) {
            if (event[DIR] || event[ESQ] || event[CIMA] || event[BAIXO] || event[CLIQUE]) {
                reading_next();
            }
            return;
        }

        // Demais telas de instrucoes
        if (event[DIR]) {
            reading_next();
        } else if (event[ESQ]) {
            reading_prev();
        }
        if (event[CLIQUE] && (current_screen == 3 || current_screen == 4)) {
            alterar_cor_joystick();
        }
        // CIMA e BAIXO sao ignorados nas demais telas de instrucoes.
        return;
    }

    // Na tela final, somente o botão direito é tratado. Ele retorna à tela de boas-vindas.
    if (current_phase > NUM_PHASES) {
        if (event[DIR]) reiniciar_para_bem_vindo();
        return;
    }

    // O clique alterna o bit selecionado independentemente dos demais eventos.
    // Entre baixo, cima e direita, o encadeamento dá prioridade nessa ordem à seleção e à verificação.
    if (event[CLIQUE]) toggle_input(selected_input);
    if (event[BAIXO]) {
        cycle_selected_input(1);
    } else if (event[CIMA]) {
        cycle_selected_input(-1);
    } else if (event[DIR]) {
        check_victory();
    }
    // ESQUERDA permanece sem acao no modo jogo.
}

// ── Setup e Loop ──────────────────────────────────────────────────────────────

// Configura os cinco pinos e guarda os níveis lidos na inicialização como referência do filtro.
void setup_buttons() {
    pinMode(BTN_DIREITA, INPUT_PULLUP);
    pinMode(BTN_ESQUERDA, INPUT_PULLUP);
    pinMode(BTN_CLIQUE, INPUT_PULLUP);
    // GPIO34 e GPIO35: pull-up externo de 10 kOhm para 3V3.
    pinMode(BTN_CIMA, INPUT);
    pinMode(BTN_BAIXO, INPUT);
    for (int i = 0; i < BTN_TOTAL; i++) {
        // O índice i percorre a mesma posição nas tabelas de pinos e de estados dos botões.
        button_stable[i] = button_last_raw[i] = (digitalRead(button_pins[i]) == LOW);
        button_change_at[i] = millis();
    }
}

// Atualiza o LED indicador. Com o resultado visível, verde indica 1 e vermelho indica 0.
// Enquanto o circuito é manipulado, o LED fica amarelo.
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

// Retorna a posição física do LED correspondente a cada entrada lógica
// Recebe indice_entrada (posição na lista da fase) e devolve o índice físico do pixel, a partir de 0.
// O retorno -1 sinaliza entrada sem mapeamento nos casos que o preveem.
int obter_indice_led(int indice_entrada) {

    // Mapas por fase jogável. Fase 4 usa 0 e 5. Fases 5 e 6 usam 0, 2 e 4.
    // A fase 7 usa 0, 1, 3, 4 e 5 para suas cinco entradas, deixando livre o índice físico 2.
    switch (current_phase) {

        case 4:
            if (indice_entrada == 0) return 0;
            if (indice_entrada == 1) return 5;
            return -1;

        case 5:
            if (indice_entrada == 0) return 0;
            if (indice_entrada == 1) return 2;
            if (indice_entrada == 2) return 4;
            return -1;

        case 6:
            if (indice_entrada == 0) return 0;
            if (indice_entrada == 1) return 2;
            if (indice_entrada == 2) return 4;
            return -1;

        case 7:
            // Pula o LED físico de índice 4
            if (indice_entrada == 2) return 3;
            if (indice_entrada == 3) return 4;
            if (indice_entrada == 4) return 5;
            return indice_entrada;

        default:
            // Sem regra específica para a fase, o índice da entrada é usado diretamente como índice físico.
            return indice_entrada;
    }
}


// Sincroniza a fita de LEDs com o estado lógico e a interface do usuário
// Limpa a memória de cores, pinta apenas os LEDs associados a entradas válidas e envia tudo à fita.
// Estado 1 fica verde e estado 0 fica vermelho. A seleção usa intensidade maior e alterna com apagado.
void atualizar_fita_led() {
    fita_LED.clear();

    // Percorre as entradas lógicas existentes na fase atual
    for (int i = 0; i < num_inputs; i++) {

        // Descobre qual LED físico representa esta entrada
        int led_index = obter_indice_led(i);

        // Ignora posições inválidas ou fora dos limites da fita
        if (led_index < 0 || led_index >= NUMERO_LEDS) {
            continue;
        }

        // node_id liga a posição da entrada ao seu valor booleano no vetor values.
        int node_id = input_ids[i];

        if (i == selected_input) {

            // Entrada selecionada: pisca conforme o estado lógico
            if (blink_state) {
                if (values[node_id]) {
                    fita_LED.setPixelColor(
                        led_index, fita_LED.Color(0, 255, 0)
                    );
                } else {
                    fita_LED.setPixelColor(
                        led_index, fita_LED.Color(255, 0, 0)
                    );
                }
            } else {
                fita_LED.setPixelColor(
                    led_index, fita_LED.Color(0, 0, 0)
                );
            }

        } else {

            // Demais entradas: intensidade reduzida
            if (values[node_id]) {
                fita_LED.setPixelColor(
                    led_index, fita_LED.Color(0, 30, 0)
                );
            } else {
                fita_LED.setPixelColor(
                    led_index, fita_LED.Color(30, 0, 0)
                );
            }
        }
    }

    fita_LED.show();
}

// Gera um arco-íris móvel. now desloca o matiz com o tempo e i separa os pixels em 60 graus.
// cor565 guarda a cor compactada. r, g e b extraem e expandem os canais para uso na fita.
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

// Executada uma vez ao ligar ou reiniciar a placa. Prepara os botões, os LEDs, o circuito e o painel.
// O DFPlayer é inicializado após o desenho da tela de boas-vindas e recebe a trilha do menu.
void setup() {
    // Serial.begin() NAO deve ser chamado: UART0 (GPIO 3/1) pertence ao DFPlayer.
    // Pausa inicial de 500 ms antes da configuração dos periféricos. A UART0 segue reservada ao áudio.
    delay(500); // dá tempo do monitor serial conectar

    setup_buttons();
    pinMode(RGB_R, OUTPUT);
    pinMode(RGB_G, OUTPUT);
    rgb_vermelho();

    fita_LED.begin();
    fita_LED.show();


    // Primeiro inicializa e desenha o painel, INDEPENDENTE do MP3.
    load_phase(current_phase);
    propagate();
    inicializar_display();
    iniciarCoresFase();
    reading_show_current();

    // So depois ativa a UART do DFPlayer. Nao aguarda ACK nem reset.
    dfplayer_init();
    playGameMusic(GameTrack::MENU, true);
}

// Reinicia vidas, pontos, número de fase e navegação. Prepara o tutorial AND em modo de instruções,
// solicita a música do menu em repetição e desenha a tela 0.
void reiniciar_para_bem_vindo() {
    vidas          = 3;
    pontos         = 0;
    current_phase  = 1;
    game_mode      = MODE_READING;
    current_screen = 0;
    
    // Prepara a fase 1 em background (sem tocar a música de gameplay ainda)
    load_phase(current_phase); 
    
    // Força o retorno do áudio e da tela inicial
    playGameMusic(GameTrack::MENU, true);
    reading_show_current(); 
}

// Executada continuamente pelo Arduino. Usa now como referência em milissegundos para leitura e animações.
// Cuida dos botões, dos efeitos de luz, do desenho e das esperas de acerto e erro.
void loop() {
    unsigned long now = millis();

    // Chama a rotina de manutenção do áudio. Durante acerto ou erro pendente, mantém os botões suspensos.
    dfplayer_update(now);

    if (!victory_pending && !defeat_pending) {
        handle_buttons(now);
    }

    // Sem polling de estado do DFPlayer: evita esperar resposta serial.

    // A cada 50 ms, atualiza a fita no modo instruções. A tela 3 mostra a cor da demonstração em todos os pixels.
    // As demais telas de instruções recebem o arco-íris. cor_sw é a cor única aplicada à demonstração.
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

    // Nas instruções, recalcula a cor do texto e redesenha a página a cada 80 ms.
    if (game_mode == MODE_READING) {
        if (now - last_rainbow_update >= RAINBOW_INTERVAL) {
            last_rainbow_update = now;
            updateRainbowColor();               // calcula nova cor
            reading_show_current();             // redesenha a tela atual
        }
    }

    // 3. Máquina de Estados: Modo Jogo (Atualização de Lógica/Timers)
    // No jogo, alterna a visibilidade da entrada selecionada em intervalos de 300 ms.
    // O pisca altera a apresentação. O valor lógico continua armazenado em values.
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
    // display_dirty é um pedido de redesenho. O pedido é consumido ao atualizar o painel no modo jogo.
    if (game_mode == MODE_PLAYING && display_dirty) {
        display_dirty = false;
        desenharFaseAtual();
    }

    // Timer de vitória: avança fase após 1s sem bloquear
    // Após um acerto, espera 1.000 ms antes de liberar os comandos e avançar.
    if (victory_pending && (millis() - result_timer_start >= 1000)) {
        victory_pending = false;
        advance_phase();
    }

    // Timer de derrota: aguarda 1.5s antes de continuar
    // Após um erro, espera 1.500 ms antes de ocultar o resultado. Se acabaram as vidas,
    // usa a fase virtual final e desativa os LEDs correspondentes às entradas.
    if (defeat_pending && (millis() - result_timer_start >= 1500)) {
        defeat_pending = false;
        exibir_resultado = false;
        display_dirty = true;

        if (vidas <= 0) {
            // Entra na cena final do jogo
            current_phase = NUM_PHASES + 1;

            // Desativa as entradas e apaga a fita de LEDs
            num_inputs = 0;
            fita_LED.clear();
            fita_LED.show();
        }
    }
}
