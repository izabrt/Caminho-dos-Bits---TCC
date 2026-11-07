# Repetição das músicas - Caminho dos Bits

Base: Caminho_dos_Bits_boot_revisado.

Alteração: todos os momentos musicais (menu, tutoriais AND, OR, NOT e gameplay) agora chamam playGameMusic(..., true).

O módulo mp3_config.ino permanece inalterado. Ele envia 0x12 para tocar /mp3/000N.mp3 e 0x19 parâmetro 0 para repetir a faixa corrente; executa a fila pelo dfplayer_update(now) no loop, sem consulta bloqueante ao estado.

Não foram alterados os GPIOs, display nem arquivos ADVERT.

Para testar: reproduza uma música até o fim e confirme que a mesma faixa reinicia. O comando de loop depende da versão do DFPlayer; sem feedback RX/BUSY não há confirmação do estado.
