// Estado visual demonstrativo do botao CLIQUE nas instrucoes.
// Nome preservado para compatibilidade com Caminho_dos_Bits.ino.
bool estado_joystick_painel = false;

void alterar_cor_joystick() {
    estado_joystick_painel = !estado_joystick_painel;
    // UART0 reservada para o DFPlayer; nao escrever logs nela.
}

// Converte um índice de 0 a PERIMETER-1 em coordenadas (x, y) na borda
void getBorderCoords(int pos, int &x, int &y) {
    if (pos < 64) {               // topo: esquerda → direita
        x = pos;
        y = 0;
    } else if (pos < 64 + 31) {   // direita: topo → baixo (exclui canto superior)
        x = 63;
        y = pos - 64 + 1;
    } else if (pos < 64 + 31 + 63) { // fundo: direita → esquerda
        x = 63 - (pos - (64 + 31));
        y = 31;
    } else {                      // esquerda: fundo → topo (exclui cantos)
        x = 0;
        y = 31 - (pos - (64 + 31 + 63));
    }
}

// Desenha um ponto brilhante na posição atual da borda, com cor arco-íris
// void initSnake() {
//     for (int i = 0; i < SNAKE_LENGTH; i++) {
//         snake_body[i] = (PERIMETER - SNAKE_LENGTH + i) % PERIMETER;
//     }
//     snake_head = 0;
//     snake_initialized = true;
// }

// Desenha a cobrinha na borda – cada segmento com uma cor do arco-íris
// void drawSnake() {
//     for (int i = 0; i < SNAKE_LENGTH; i++) {
//         int x, y;
//         getBorderCoords(snake_body[i], x, y);
        
//         // Cor gradiente: cabeça mais brilhante, cauda mais escura
//         int hue = (millis() / 10 + i * 15) % 360;
//         uint16_t color = hueToRGB565(hue);
        
//         // Pixels maiores (2x2) para mais destaque (opcional)
//         // display->fillRect(x, y, 1, 1, color);  // 1x1 normal
//         display->drawPixel(x, y, color);          // descomente se quiser 1x1
//     }
// }

// void clearSnake() {
//     for (int i = 0; i < SNAKE_LENGTH; i++) {
//         int x, y;
//         getBorderCoords(snake_body[i], x, y);
//         display->drawPixel(x, y, COR_FUNDO);  // apaga com a cor de fundo
//     }
// }

// void advanceSnake() {
//     unsigned long now = millis();
//     if (now - last_snake_move >= BORDER_SPEED_MS) {
//         last_snake_move = now;
        
//         // Apaga a cobrinha atual
//         clearSnake();
        
//         // Move todos os segmentos: corpo vira cauda, cabeça avança
//         for (int i = SNAKE_LENGTH - 1; i > 0; i--) {
//             snake_body[i] = snake_body[i - 1];
//         }
//         snake_body[0] = snake_head;  // a cabeça ocupa a posição atual
        
//         // Avança a cabeça para a próxima posição
//         snake_head = (snake_head + 1) % PERIMETER;
        
//         // Redesenha a cobrinha na nova posição
//         drawSnake();
//     }
// }

// Converte HSV (Hue de 0 a 359) para RGB e depois para cor 565
uint16_t hueToRGB565(int hue) {
    hue = hue % 360;
    float h = hue / 60.0;
    int sector = (int)h;
    float f = h - sector;
    uint8_t p = 0;
    uint8_t q = (uint8_t)(255 * (1 - f));
    uint8_t t = (uint8_t)(255 * f);
    uint8_t r, g, b;
    switch(sector) {
        case 0: r = 255; g = t;   b = 0;   break;
        case 1: r = q;   g = 255; b = 0;   break;
        case 2: r = 0;   g = 255; b = t;   break;
        case 3: r = 0;   g = q;   b = 255; break;
        case 4: r = t;   g = 0;   b = 255; break;
        default: r = 255; g = 0;   b = q;   break;
    }
    return display->color565(r, g, b);
}

void updateRainbowColor() {
    unsigned long now = millis();
    int hue = (now / 10) % 360;   // muda completamente a cada 3,6 segundos
    rainbow_text_color = hueToRGB565(hue);
}

// ── 1. BEM-VINDO ────────────────────────────────────────────────────────────────────
void bem_vindo() {
    // Atualiza o background dinâmico do Matrix Rain (O Pintor: Camada de Fundo)
    drawMatrixBackground();
    
    // Ativa TomThumb (glifos de 3x5 px)
    display->setFont(&TomThumb);
    display->setTextSize(1);
    display->setTextWrap(false);
    display->setTextColor(rainbow_text_color);
    
    const char* linhas[] = { "CAMINHO", "DOS", "BITS" };
    const int num_linhas = 3;
    
    // ── Constantes Geométricas da Fonte TomThumb ─────────────────────────
    const int ADVANCE_X = 4;       // Passo horizontal (3px do glifo + 1px de espaço)
    const int CHAR_H_LOCAL = 6;    // Altura da caixa do caractere
    const int BASELINE_OFFSET = 5; // Distância do topo até a linha de base tipográfica
    const int LINE_SPACING = 2;    // Respiro vertical entre as linhas
    
    // Altura total do bloco de texto = n*h + (n-1)*espaço
    int block_h = num_linhas * CHAR_H_LOCAL + (num_linhas - 1) * LINE_SPACING;
    int y_start = (PANEL_HEIGHT - block_h) / 2;
    
    for (int i = 0; i < num_linhas; i++) {
        int len = strlen(linhas[i]);
        int text_width = len * ADVANCE_X;
        
        // Coordenadas absolutas do Bounding Box (canto superior esquerdo)
        int x_box = (PANEL_WIDTH - text_width) / 2;
        int y_box = y_start + i * (CHAR_H_LOCAL + LINE_SPACING);

        // 1. Aplica a máscara de apagamento (Z-buffer via software)
        // Expandimos 1 pixel em todas as direções (+2 na largura/altura) para margem
        display->fillRect(x_box - 1, y_box - 1, text_width + 2, CHAR_H_LOCAL + 2, 0x0000);
        
        // 2. Renderiza o texto compensando a translação da baseline
        display->setCursor(x_box, y_box + BASELINE_OFFSET);
        display->print(linhas[i]);
    }
}

// ── 2. INSTRUÇÕES: EIXO X (Avançar/Voltar) ──────────────────────────────────
// ── 2. INSTRUCOES: BOTOES ESQUERDA / DIREITA ───────────────────────────────
void instrucoes_eixo_x() {
    display->clearScreen();
    drawMatrixBackground();

    uint16_t branco  = display->color565(255, 255, 255);
    uint16_t verde   = display->color565(0, 210, 70);
    uint16_t amarelo = display->color565(255, 210, 0);

    display->setFont(&TomThumb);
    display->setTextSize(1);
    display->setTextWrap(false);
    display->setTextColor(branco);

    // Titulo centralizado conforme a largura real dos glifos TomThumb.
    const char* titulo = "CLIQUE PARA";
    int16_t x1, y1;
    uint16_t largura, altura;
    display->getTextBounds(titulo, 0, 8, &x1, &y1, &largura, &altura);
    display->fillRect(3, 1, 58, 9, 0);
    display->setCursor((PANEL_WIDTH - largura) / 2 - x1, 8);
    display->print(titulo);

    // Botoes sem setas: VOLTAR verde e SEGUIR amarelo.
    display->fillRoundRect(8, 12, 18, 11, 2, verde);
    display->fillRoundRect(38, 12, 18, 11, 2, amarelo);

    display->fillRect(1, 24, 62, 8, 0);
    display->setTextColor(branco);
    display->setCursor(4, 30);
    display->print("VOLTAR");
    display->setCursor(39, 30);
    display->print("SEGUIR");
    display->setFont(NULL);
}

// ── 3. INSTRUÇÕES: EIXO Y (Selecionar Entrada) ──────────────────────────────
// ── 3. INSTRUCOES: BOTOES CIMA / BAIXO ────────────────────────────────────
void instrucoes_eixo_y() {
    display->clearScreen();
    drawMatrixBackground();

    uint16_t branco   = display->color565(255, 255, 255);
    uint16_t vermelho = display->color565(230, 35, 35);
    uint16_t azul     = display->color565(0, 100, 240);

    display->setFont(&TomThumb);
    display->setTextSize(1);
    display->setTextWrap(false);
    display->setTextColor(branco);

    // Mesmo titulo e centralizacao da segunda tela.
    const char* titulo = "CLIQUE PARA";
    int16_t x1, y1;
    uint16_t largura, altura;
    display->getTextBounds(titulo, 0, 8, &x1, &y1, &largura, &altura);
    display->fillRect(3, 1, 58, 9, 0);
    display->setCursor((PANEL_WIDTH - largura) / 2 - x1, 8);
    display->print(titulo);

    // Mesmas posicoes e dimensoes dos botoes VOLTAR/SEGUIR da tela 2.
    // Nenhuma seta desenhada dentro dos botoes.
    display->fillRoundRect(8, 12, 18, 11, 2, vermelho);  // SUBIR
    display->fillRoundRect(38, 12, 18, 11, 2, azul);     // DESCER

    display->fillRect(1, 24, 62, 8, 0);
    display->setTextColor(branco);
    display->setCursor(7, 30);
    display->print("SUBIR");
    display->setCursor(38, 30);
    display->print("DESCER");
    display->setFont(NULL);
}

// ── 4. INSTRUÇÕES: BOTÃO SW (Clicar/Pressionar) ─────────────────────────────
// ── 4. INSTRUCOES: BOTAO CLIQUE ───────────────────────────────────────────
void instrucoes_botao_sw() {
    display->clearScreen();
    drawMatrixBackground();
    uint16_t branco = display->color565(255, 255, 255);
    uint16_t verde = display->color565(0, 220, 0);
    uint16_t vermelho = display->color565(220, 0, 0);
    uint16_t cor = estado_joystick_painel ? verde : vermelho;

    display->setFont(&TomThumb);
    display->setTextSize(1);
    display->setTextWrap(false);
    display->setTextColor(branco);
    // Titulo centralizado de acordo com a largura real da fonte TomThumb.
    const char* titulo = "APERTE O BRANCO";
    int16_t tituloX, tituloY;
    uint16_t tituloLargura, tituloAltura;
    display->getTextBounds(titulo, 0, 7, &tituloX, &tituloY, &tituloLargura, &tituloAltura);
    display->fillRect(0, 0, PANEL_WIDTH, 9, 0);
    display->setCursor((PANEL_WIDTH - tituloLargura) / 2 - tituloX, 7);
    display->print(titulo);

    // Exibe um botao digital e o estado visual alternado a cada clique.
    display->fillRect(16, 10, 32, 14, 0);
    display->fillRoundRect(24, 11, 16, 12, 3, cor);
    display->drawRoundRect(23, 10, 18, 14, 3, branco);
    // Centraliza os dois estados sem deslocamento ao pressionar o botao.
    const char* estado = estado_joystick_painel ? "LIGADO" : "DESLIGADO";
    int16_t estadoX, estadoY;
    uint16_t estadoLargura, estadoAltura;
    display->getTextBounds(estado, 0, 30, &estadoX, &estadoY, &estadoLargura, &estadoAltura);
    display->fillRect(0, 24, PANEL_WIDTH, 8, 0);
    display->setCursor((PANEL_WIDTH - estadoLargura) / 2 - estadoX, 30);
    display->print(estado);
    display->setFont(NULL);
}

// ── 5. INSTRUÇÕES: LEGENDA DE CORES (Estados Lógicos) ───────────────────────
void instrucoes_cores() {
    // 1. Renderiza o background estocástico dinâmico (Camada de Fundo)
    display->clearScreen();
    drawMatrixBackground();

    uint16_t branco   = display->color565(255, 255, 255);
    uint16_t vermelho = display->color565(220, 0, 0);
    uint16_t verde    = display->color565(0, 220, 0);

    // ── BORDA FIXA DISCRETA ──
    display->drawRect(0, 0, PANEL_WIDTH, PANEL_HEIGHT, display->color565(20, 20, 20));

    // ── Hardware In-The-Loop: Fita de LEDs Física ─────────────────────────────
    // Responde instantaneamente ao estado real do hardware (acionado via interrupção/polling)
    // fita_LED.clear();
    // for (int i = 0; i < NUMERO_LEDS; i++) {
    //     if (estado_joystick_painel) {
    //         fita_LED.setPixelColor(i, fita_LED.Color(0, 220, 0)); // LIGADO (Verde)
    //     } else {
    //         fita_LED.setPixelColor(i, fita_LED.Color(220, 0, 0)); // DESLIGADO (Vermelho)
    //     }
    // }
    // fita_LED.show();

    // ── Configuração Tipográfica ──────────────────────────────────────────────
    display->setFont(&TomThumb);
    display->setTextSize(1);
    display->setTextWrap(false);

    const int ADVANCE_X = 4;
    const int CHAR_H = 6;
    const int BASELINE_OFFSET = 5;

    // Cálculo estrutural para design tabular (Alinhamento em bloco)
    const char* txt_off = "DESLIGADO"; // Maior string (9 chars)
    int len_off = strlen(txt_off);
    int w_max = 4 + 2 + (len_off * ADVANCE_X); // Ícone(4px) + Espaço(2px) + Texto(36px) = 42px
    int x_base = (PANEL_WIDTH - w_max) / 2;    // Centraliza o bloco inteiro na tela

    // ── Linha 1: Estado LOW (Vermelho) ──
    int y1 = 8;
    // Aplica a máscara negativa no tamanho máximo do bloco para apagar a matriz de fundo
    display->fillRect(x_base - 1, y1 - 1, w_max + 2, CHAR_H + 2, 0x0000);
    
    // Renderiza a legenda (Ícone + Texto)
    display->fillRect(x_base, y1 + 1, 4, 4, vermelho);
    display->setTextColor(branco);
    display->setCursor(x_base + 6, y1 + BASELINE_OFFSET);
    display->print(txt_off);

    // ── Linha 2: Estado HIGH (Verde) ──
    int y2 = 18;
    // Oculta o espaço necessário reutilizando a constante w_max para manter simetria
    display->fillRect(x_base - 1, y2 - 1, w_max + 2, CHAR_H + 2, 0x0000);
    
    // Renderiza a legenda (Ícone + Texto)
    display->fillRect(x_base, y2 + 1, 4, 4, verde);
    display->setCursor(x_base + 6, y2 + BASELINE_OFFSET);
    display->print("LIGADO");

    display->setFont(NULL); // Libera o ponteiro de fonte
}

// ── 6. CENA FINAL DO JOGO ───────────────────────────────────────────────────
void cena_final_jogo() {
    // Renderiza o background estocástico dinâmico (Camada de Fundo)
    display->clearScreen();
    drawMatrixBackground();

    uint16_t branco = display->color565(255, 255, 255);
    uint16_t ouro   = display->color565(255, 215, 0); // Destaque para o "PARABENS"

    display->setFont(&TomThumb);
    display->setTextSize(1);
    display->setTextWrap(false);

    const int ADVANCE_X = 4;
    const int CHAR_H_LOCAL = 6;
    const int BASELINE_OFFSET = 5;
    const int LINE_SPACING = 2;

    // Quebra do texto para respeitar a largura máxima de 64px
    const char* linha1 = (vidas <= 0) ? "FIM DE JOGO" : "PARABENS";
    const char* linha2 = (vidas <= 0) ? "VOCE PERDEU" : "VOCE CHEGOU";
    const char* linha3 = (vidas <= 0) ? "AS 3 VIDAS" : "AO FINAL";
    
    // Formata a string dinâmica com a variável de movimentos externa
    char linha4[20];
    snprintf(linha4, sizeof(linha4), "PONTOS: %d|100", pontos);

    const char* linhas[] = { linha1, linha2, linha3, linha4 };
    const int num_linhas = 4;

    // Centralização vertical do bloco de 4 linhas
    int block_h = num_linhas * CHAR_H_LOCAL + (num_linhas - 1) * LINE_SPACING;
    int y_start = (PANEL_HEIGHT - block_h) / 2;

    for (int i = 0; i < num_linhas; i++) {
        int len = strlen(linhas[i]);
        int text_width = len * ADVANCE_X;
        
        int x_box = (PANEL_WIDTH - text_width) / 2;
        int y_box = y_start + i * (CHAR_H_LOCAL + LINE_SPACING);

        // Aplica a máscara de apagamento (Z-buffer via software)
        display->fillRect(x_box - 1, y_box - 1, text_width + 2, CHAR_H_LOCAL + 2, 0x0000);
        
        // Define a cor: Ouro para a primeira linha, Branco para o resto
        display->setTextColor((i == 0) ? ouro : branco);
        
        // Renderiza o texto compensando a translação da baseline
        display->setCursor(x_box, y_box + BASELINE_OFFSET);
        display->print(linhas[i]);
    }
    
    display->setFont(NULL); // Libera o ponteiro de fonte
}