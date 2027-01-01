# Saturn League

Jogo original de futebol com carros para Sega Saturn. A primeira partida será de um jogador contra um adversário controlado pelo jogo, com câmera atrás do carro. O objetivo do protótipo é conseguir mirar, acertar a bola em movimento e defender o próprio gol usando o controle digital.

## Base técnica

O protótipo de treino usa C11 e CMake com o pacote LibSaturn 0.2 instalado em `build/sdk`. A fonte fica em `../lib-saturn`, no commit `d9c4f287`. O compilador SH-2 está em `../saturn-tools/bin`.

Criar dois alvos. O executável de testes no computador recebe uma sequência de comandos por passo de simulação. O executável para Saturn usa `find_package(LibSaturn 0.2 CONFIG REQUIRED)`, `LibSaturn::Saturn` e `libsaturn_configure_executable`. Ambos compartilham as regras e a física. Só o alvo Saturn depende de vídeo, controle e áudio do console.

Abertura: o disco inicia `src/intro.c` (vídeo da LibSaturn e tela de título com `assets/title/title.png`, convertida por `tools/title_screen.py`), que após START carrega o jogo de `GAME.BIN` com a tela de loading da LibSaturn.

Sons: `src/audio.c` toca o banco `SOUNDS.BIN`, gerado por `tools/make_sounds.py` a partir de `assets/audio` (origem e licenças em `assets/audio/CREDITS.md`).

## 1. Treino jogável

A arena fechada tem 48 × 32 × 16 unidades, dois gols de 10 × 5 com profundidade 3, bola de raio 1 e carro de 3 × 2 unidades. O piso plano ocupa 24 unidades de largura. As curvas laterais de raio 4 ligam o piso às paredes e ao teto. Ajustar a escala após testar a visibilidade da bola e o tempo para atravessar o campo.

- **Direção** — esquerda e direita viram o carro, A freia e engata ré, B acelera, C salta, R ativa o turbo, L reduz a aderência para derrapar e X alterna a câmera. Ler o controle com `sat_input_poll` e distinguir ações contínuas de toques únicos.
- **Condução nas paredes e no teto** — `src/drive.c` calcula a distância de cada roda até a arena, a compressão da suspensão, a força lateral e o torque. A malha do Blender e os planos de contato em `src/arena_profile.h` usam o mesmo perfil de `tools/arena_profile.py`. O teste `tests/drive_test.c` cobre voltas nos dois sentidos, salto do teto, frenagem, derrapagem e perda de aderência. Para a partida, incluir colisões com os gols e ajustar o controle no ar.
- **Memória** — a imagem da cidade fica no disco (`BACKDROP.BIN`) e espera na RAM baixa até ir para o VDP2, passando por um buffer pequeno porque o DMA não alcança essa RAM. Os carros usam uma textura por tom de pintura, no máximo 64 por modelo.
- **Suspensão visível** — `src/sway.c` faz a carroceria balançar sobre as rodas: o nariz levanta ao acelerar e mergulha ao frear, o carro inclina nas curvas e afunda ao saltar e aterrissar. É só desenho, a física não lê esses valores. Vale para os carros com o modelo completo; os distantes e a tela dividida não balançam. Os modelos vêm de `tools/make_cars.py`, que recusa peças da carroceria dentro do espaço das rodas.
- **Movimento** — usar Q16.16 e passos fixos de 1/60 s. Acumular o tempo dos campos de vídeo para manter a mesma duração em PAL e NTSC. Consumir cada toque de salto uma única vez, mesmo quando um quadro exige dois passos.
- **Colisão** — representar o carro por uma caixa orientada e a bola por uma esfera. Testar `sat_sphere3_ccd_step` com paredes, traves e carro em movimento. A orientação da caixa fica fixa durante cada passo. Medir a diferença em curvas fechadas com `sat_sphere3_ccd_step_rotating`. Verificar `remaining`, `exhausted` e, na variante rotativa, `blocked_reason`. Limitar as tentativas de completar o passo e registrar casos incompletos.
- **Gol** — verificar a passagem da esfera inteira pela abertura entre as traves e abaixo do travessão. Usar o trecho percorrido até cada impacto para distinguir um gol de um rebote. Somar um ponto, interromper a jogada e repor carro e bola no centro da disputa.
- **Câmera** — usar o vetor vertical local do carro em `drive_camera` para acompanhar a rotação ao subir as paredes. Suavizar a transição e limitar a distância junto às paredes. No modo bola, mirar entre carro e bola e indicar a direção da bola quando ela sair da tela. Projetar uma sombra sob a bola para facilitar a leitura da altura.

**Protótipo atual** — o disco `build/game/disc/league.cue` inicia com o Raio. B acelera, A freia e engata ré, o direcional vira, L derrapa, C salta e Start reinicia. X coloca o carro no centro apontado para uma lateral. Segurar B nessa posição permite testar o teto. A bola e as regras de gol ainda estão pendentes.

**Entrega** — disco BIN/CUE que inicia no treino em Mednafen. O jogador consegue marcar nos dois lados, defender na linha e reiniciar a jogada. Repetir no computador sequências de chute frontal, toque lateral, salto, colisão em alta velocidade, trave e gol. Conferir a posição da bola e o placar a cada passo.

## 2. Partida completa

Adicionar um segundo carro e um adversário que escolhe entre defender, interceptar e chutar. Para atacar, mirar um ponto atrás da bola na direção do gol adversário. Para defender, voltar para a linha entre a bola e o próprio gol. O adversário usa os mesmos comandos e limites de velocidade do jogador.

Resolver o contato entre os carros com `sat_obb3_contact` e separar os corpos antes do próximo passo. Testar disputas simultâneas pela bola com os dois carros na mesma consulta de colisão. Alternar os lados nos testes para detectar vantagem causada pela ordem dos carros.

O gol explode: os carros a menos de 55 unidades da bola são arremessados para longe, sobem e giram, com mais força quanto mais perto (`blast` em `src/match.c`). A câmera não gira junto, e a faixa de GOAL! fica abaixo do placar para deixar ver.

As regras ficam em `src/match.c`, sem vídeo nem áudio, e `tests/drive_test.c` simula partidas inteiras. A partida dura um minuto (`MATCH_TICKS`), com contagem de três segundos antes de cada saída. O gol para o relógio, explode a bola e comemora por dois segundos e meio. Empate leva à prorrogação, que acaba no primeiro gol. Cada saída dá meio tanque de turbo, de um total de oito segundos, e seis recargas no campo devolvem meio tanque e voltam após seis segundos. O som reage aos eventos de `Match`.

A música é áudio de CD: `tools/build_disc.py` põe a trilha do título e do menu na faixa 2 e as três músicas de partida nas faixas 3 a 5, e `src/music.c` troca de faixa a cada partida ou revanche. Não gasta memória nem processador, mas qualquer leitura do disco a interrompe, então o carregamento é silencioso.

O jogo abre no menu principal, sobre uma partida entre robôs (`demo` em `Match`) filmada por uma câmera que circula o campo. O menu escolhe o modo (1 contra 1, dois jogadores, 2 contra 2 ou treino) e a duração da partida (1, 2, 3 ou 5 minutos). Start abre a pausa, com continuar, reiniciar e voltar ao menu. No fim da partida, Start oferece revanche ou menu. O treino não tem relógio e mantém o tanque cheio.

No 2 contra 2, o jogador e um parceiro enfrentam dois carros da CPU. O jogador é sempre o capitão: o parceiro acompanha atrás da bola e só joga nela se o jogador fica parado ou está bem mais longe da jogada (`mate_plays` em `src/match.c`). Na dupla da CPU, o carro em melhor posição joga a bola e o outro cobre. O robô só sabe atacar para -Z, então o parceiro azul recebe o campo girado em 180 graus. Start no segundo controle assume o parceiro, e a câmera continua no primeiro jogador. Os carros de um time dividem os mesmos modelos. Os que estão fora da tela não são desenhados e, a mais de 70 unidades, cada um vira duas caixas.

Próximo passo: divisões com adversários cada vez mais difíceis.

## 3. Apresentação e desempenho

O protótipo desenha a estrutura com VDP1. O RBG0 do VDP2 mostra dois mapas de 256 cores: o gramado (parâmetros A) e o panorama da cidade e da torcida (parâmetros B). Uma tabela de coeficientes escala o gramado linha a linha, com `sat_vdp2_floor_from_view`, e marca as linhas que mostram a cidade. Durante a compilação, `tools/arena_background.py` converte `assets/stadium/future.png` e as imagens da torcida em `models/arena_art.h` no diretório de build. O mesmo programa gera o campo inteiro em 1024 × 1536 pontos, com faixas, linhas, hexágono central e áreas dos times. O desenho fica em `tools/pitch.py`, também usado nos painéis do VDP1. As células repetidas são compartilhadas para caber na VRAM. Na inicialização, `src/background.c` envia as células e os mapas à VRAM. O gramado do VDP2 exige a câmera nivelada, abaixo de 18 unidades e fora do gol. Por isso `level_camera` ignora a inclinação do carro nas curvas. Nos outros casos, `background_place_turf` devolve 0 e o piso volta a ser desenhado com os painéis do VDP1. A cada quadro, o jogo alterna duas tabelas de rotação no VBlank para acompanhar o giro, a inclinação e a altura da câmera. Uma volta completa passa duas vezes pelo panorama. Os painéis opacos usam a textura inteira. Ao cruzar o plano próximo, são divididos em uma grade de 4 × 4. As paredes distantes usam 2 × 2. Cada célula cortada vira um polígono sólido na própria cor dominante, e `select_arena_detail` descarta antes as células fora da tela. Dividir o gramado em 128 painéis menores ficou mais lento, porque o segundo SH-2 passa a atrasar o quadro. Os modelos `raio_lod` e `brasa_lod`, com cerca de 80 faces, servem para o reflexo e para o adversário a mais de 28 unidades. As linhas do campo já vêm pintadas no gramado do VDP2. Ao longe, as transversais caem entre duas linhas da tela, então `src/field_lines.c` cobre só essas, e o círculo quando está a mais de 28 unidades, com polígonos do VDP1. A malha completa aparece apenas junto com os painéis do VDP1. As sombras dos carros e da bola são octógonos com o padrão quadriculado, sem transparência real. O pintor ordena as faces em degraus grossos de profundidade e, no empate, a última face vence: por isso `tools/make_cars.py` cria a carroceria antes dos acessórios. As placas de vidro saíram do desenho para caber em dois campos. A função `sat_mat4_reflection` da lib-saturn reflete o modelo do carro nas duas paredes laterais e no teto plano. O jogo inverte a ordem dos vértices da cópia e desenha o reflexo escurecido com o padrão quadriculado do VDP1, apenas perto do vidro e fora das curvas.

O jogo roda em 640 × 224. Nesse modo o framebuffer do VDP1 guarda códigos de uma única paleta de 256 cores, montada em `src/palette.c`, sem Gouraud nem transparência. Os textos usam Bungee e Press Start 2P (licença OFL, em `assets/fonts`). `tools/game_fonts.py` gera as letras em `FONTS.BIN`, e `src/text.c` as colore por tabelas de cores. O panorama e o gramado do VDP2 continuam com 320 pontos por linha. O modo 640 × 448 foi testado e descartado: a cena só troca em pares de campos e caiu para cerca de 15 quadros por segundo no Ymir. Manter a meta de 30 quadros por segundo em NTSC e 25 em PAL. Medir entrada, física, preparação da cena e desenho com `saturn/timeline.h` e `saturn/pc_sample.h`. Usar o harness Ymir para reproduzir lances e capturar camadas. Validar o ritmo em hardware real com os dois carros, a bola, o turbo e o placar visíveis. O orçamento de desenho é de dois campos de vídeo por quadro.

Manter a simulação no SH-2 principal. Se a preparação da cena ocupar boa parte do orçamento, testar a transformação da geometria estática no segundo SH-2, com dados de câmera imutáveis por quadro. Comparar os tempos antes e depois.

## 4. Dois jogadores e manobras

Testar dois controles com câmera compartilhada. Só avançar para tela dividida depois de medir duas vistas em uma jogada de pior caso e verificar a legibilidade da bola em cada metade. Para o teste, desenhar os dois pisos com VDP1 e medir o custo de duas projeções independentes.

Depois da partida básica, experimentar rampas nas extremidades, direção no ar e segundo salto. Validar cada manobra com recuperação do carro e câmera estável antes de ampliar o campo ou incluir mais veículos.

## Tela dividida (protótipo)

- Só no modo 2 PLAYERS: uma vista em cima da outra, cada uma com câmera, gramado e turbo próprios, e um placar único na divisa.
- O segundo SH-2 prepara o estádio da vista de baixo enquanto o primeiro desenha a de cima. As duas cenas dividem ao meio a memória da cena única.
- Nesse modo saem a cidade do fundo (fica um céu em degradê), os reflexos, a animação das rodas e as linhas do campo repetidas em polígonos. Os carros usam os modelos simples.
- Medido no Ymir: cerca de 25 fps numa partida inteira entre robôs, 21 com os dois carros virando e 18 com os dois nas paredes. O limite é o SH-2 mestre, não o VDP1.
