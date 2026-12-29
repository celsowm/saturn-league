# Saturn League

Jogo original de futebol com carros para Sega Saturn. A primeira partida será de um jogador contra um adversário controlado pelo jogo, com câmera atrás do carro. O objetivo do protótipo é conseguir mirar, acertar a bola em movimento e defender o próprio gol usando o controle digital.

## Base técnica

O protótipo de treino usa C11 e CMake com o pacote LibSaturn 0.2 instalado em `build/sdk`. A fonte fica em `../lib-saturn`, no merge `c88601d9` que incorpora `origin/main` em `6bc4da13`. O compilador SH-2 está em `../saturn-tools/bin`.

Criar dois alvos. O executável de testes no computador recebe uma sequência de comandos por passo de simulação. O executável para Saturn usa `find_package(LibSaturn 0.2 CONFIG REQUIRED)`, `LibSaturn::Saturn` e `libsaturn_configure_executable`. Ambos compartilham as regras e a física. Só o alvo Saturn depende de vídeo, controle e áudio do console.

## 1. Treino jogável

A arena fechada tem 48 × 32 × 16 unidades, dois gols de 10 × 5 com profundidade 3, bola de raio 1 e carro de 3 × 2 unidades. O piso plano ocupa 24 unidades de largura. As curvas laterais de raio 4 ligam o piso às paredes e ao teto. Ajustar a escala após testar a visibilidade da bola e o tempo para atravessar o campo.

- **Direção** — esquerda e direita viram o carro, A freia e engata ré, B acelera, C salta, R ativa o turbo, L reduz a aderência para derrapar e X alterna a câmera. Ler o controle com `sat_input_poll` e distinguir ações contínuas de toques únicos.
- **Condução nas paredes e no teto** — `src/drive.c` calcula a distância de cada roda até a arena, a compressão da suspensão, a força lateral e o torque. A malha do Blender e os planos de contato em `src/arena_profile.h` usam o mesmo perfil de `tools/arena_profile.py`. O teste `tests/drive_test.c` cobre voltas nos dois sentidos, salto do teto, frenagem, derrapagem e perda de aderência. Para a partida, incluir colisões com os gols e ajustar o controle no ar.
- **Movimento** — usar Q16.16 e passos fixos de 1/60 s. Acumular o tempo dos campos de vídeo para manter a mesma duração em PAL e NTSC. Consumir cada toque de salto uma única vez, mesmo quando um quadro exige dois passos.
- **Colisão** — representar o carro por uma caixa orientada e a bola por uma esfera. Testar `sat_sphere3_ccd_step` com paredes, traves e carro em movimento. A orientação da caixa fica fixa durante cada passo. Medir a diferença em curvas fechadas com `sat_sphere3_ccd_step_rotating`. Verificar `remaining`, `exhausted` e, na variante rotativa, `blocked_reason`. Limitar as tentativas de completar o passo e registrar casos incompletos.
- **Gol** — verificar a passagem da esfera inteira pela abertura entre as traves e abaixo do travessão. Usar o trecho percorrido até cada impacto para distinguir um gol de um rebote. Somar um ponto, interromper a jogada e repor carro e bola no centro da disputa.
- **Câmera** — usar o vetor vertical local do carro em `drive_camera` para acompanhar a rotação ao subir as paredes. Suavizar a transição e limitar a distância junto às paredes. No modo bola, mirar entre carro e bola e indicar a direção da bola quando ela sair da tela. Projetar uma sombra sob a bola para facilitar a leitura da altura.

**Protótipo atual** — o disco `build/game/disc/league.cue` inicia com o Raio. B acelera, A freia e engata ré, o direcional vira, L derrapa, C salta e Start reinicia. X coloca o carro no centro apontado para uma lateral. Segurar B nessa posição permite testar o teto. A bola e as regras de gol ainda estão pendentes.

**Entrega** — disco BIN/CUE que inicia no treino em Mednafen. O jogador consegue marcar nos dois lados, defender na linha e reiniciar a jogada. Repetir no computador sequências de chute frontal, toque lateral, salto, colisão em alta velocidade, trave e gol. Conferir a posição da bola e o placar a cada passo.

## 2. Partida completa

Adicionar um segundo carro e um adversário que escolhe entre defender, interceptar e chutar. Para atacar, mirar um ponto atrás da bola na direção do gol adversário. Para defender, voltar para a linha entre a bola e o próprio gol. O adversário usa os mesmos comandos e limites de velocidade do jogador.

Resolver o contato entre os carros com `sat_obb3_contact` e separar os corpos antes do próximo passo. Testar disputas simultâneas pela bola com os dois carros na mesma consulta de colisão. Alternar os lados nos testes para detectar vantagem causada pela ordem dos carros.

Implementar três minutos de jogo, pausa, placar, relógio, prorrogação até o primeiro gol e revanche. Acrescentar recarga de turbo em pontos do campo, sons de motor, impacto e gol. Testar a partida inteira com controles gravados e verificar que o relógio para durante a pausa e a reposição.

## 3. Apresentação e desempenho

O protótipo desenha a estrutura, o piso e as placas de vidro com VDP1. A torcida e a cidade formam um panorama de 16 cores no RBG0 do VDP2. O script `tools/arena_background.py` combina as imagens e gera `src/arena_art.h`. Na inicialização, `src/background.c` envia o bitmap de 512 × 512 à VRAM. A cada quadro, o jogo alterna duas tabelas de rotação no VBlank para acompanhar a inclinação e a altura da câmera. O VDP2 mistura os painéis com o fundo usando proporções de cor por sprite. A função `sat_mat4_reflection` da lib-saturn reflete o modelo do carro nas duas paredes laterais e no teto plano. O jogo inverte a ordem dos vértices da cópia e reduz a intensidade do reflexo junto às curvas e longe do vidro. A projeção de `sat_vdp2_floor_from_view` exige uma câmera sem rotação lateral, acima do plano. Para a vista nivelada, testar o RBG0 com `field.bin` e `field.pal`, resolução 512 × 512, densidade 8 e origem (256, 256).

Começar em 320 × 224 com meta de 30 quadros por segundo em NTSC e 25 em PAL. Medir entrada, física, preparação da cena e desenho com `saturn/timeline.h` e `saturn/pc_sample.h`. Usar o harness Ymir para reproduzir lances e capturar camadas. Validar o ritmo em hardware real com os dois carros, a bola, o turbo e o placar visíveis. O orçamento de desenho é de dois campos de vídeo por quadro.

Manter a simulação no SH-2 principal. Se a preparação da cena ocupar boa parte do orçamento, testar a transformação da geometria estática no segundo SH-2, com dados de câmera imutáveis por quadro. Comparar os tempos antes e depois.

## 4. Dois jogadores e manobras

Testar dois controles com câmera compartilhada. Só avançar para tela dividida depois de medir duas vistas em uma jogada de pior caso e verificar a legibilidade da bola em cada metade. Para o teste, desenhar os dois pisos com VDP1 e medir o custo de duas projeções independentes.

Depois da partida básica, experimentar rampas nas extremidades, direção no ar e segundo salto. Validar cada manobra com recuperação do carro e câmera estável antes de ampliar o campo ou incluir mais veículos.
