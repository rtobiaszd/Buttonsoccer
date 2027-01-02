# Bilhar VR (APK para Meta Quest)

Segundo jogo do repositório: sinuca/bilhar em realidade virtual para
Meta Quest 3 (e Quest 2/3S/Pro), para instalar direto no headset pelo
modo desenvolvedor (sideload), **sem servidor externo e sem custos**.
Jogo original, inspirado no gênero de bilhar digital (mesa vista em
ângulo, mira com taco, física de bolas); sem assets, nome ou arte de
terceiros.

OpenXR nativo (C++ + OpenGL ES 3), reaproveitando a base do Futebol de
Botão VR: renderização, controles, rede local, háptico, zoom e
realidade aumentada (passthrough).

## Modos de jogo

No menu dentro do VR, aponte o controle e aperte o gatilho:

1. **Sinuca brasileira vs IA** — 15 bolas numeradas; pontos pelo número
   da bola encaçapada, continua jogando enquanto encaçapar; falta
   (branca encaçapada ou não tocar em bola) tira 4 pontos e passa a vez.
2. **Pool 8-ball vs IA** — mesa aberta até a primeira bola definir os
   grupos (lisas x listradas); bola 8 só no fim, antes da hora perde.
3. **Carambola 3 tabelas vs IA** — mesa sem caçapas, 3 bolas; ponto
   quando a branca toca as outras duas com pelo menos 3 tabelas antes
   do segundo contato; primeiro a 5 pontos vence.
4. **Treino livre** — sem turnos nem faltas; encaçape à vontade, a mesa
   é reposta quando limpar.
5. **Criar sala / Entrar na sala** — dois jogadores, cada um no seu
   Quest, na mesma rede Wi-Fi. O **tipo da sala** (sinuca, pool,
   carambola ou treino) é escolhido no menu antes de criar.
6. **Loja** — tacos, giz, feltros, bolas e efeitos com moedas ganhas
   jogando (abaixo).
7. **Giro da mesa** — suave ou passos de 45 graus (abaixo).
8. **Ajuda: controles** — resumo dos controles em pt-BR.
9. **Realidade aumentada** — alterna entre o salão virtual e a mesa e
   as peças sobre o seu ambiente real (passthrough, se o headset
   suportar; se não suportar, o botão avisa). Salão, piso e paredes
   virtuais somem nesse modo; HUD e menu continuam legíveis. Dá para
   alternar no menu ou com **A/X durante a partida**, sem reiniciar.

### Como jogar de dois (dois Quest na mesma rede Wi-Fi)

1. Conecte os **dois Quest na mesma rede Wi-Fi** (sem isolamento de
   clientes/AP isolation no roteador).
2. Instale o APK nos dois headsets (passos abaixo).
3. No menu, escolha o **tipo da sala** e, no primeiro Quest, **Criar
   sala**. A tela mostra o IP dele enquanto aguarda.
4. No segundo Quest, escolha **Entrar na sala**. Ele encontra a partida
   sozinho por descoberta na rede local (broadcast UDP, porta 47778) e
   entra, sem digitar código nem IP.
5. Quem hospeda começa e a física roda no Quest dele (autoritativa); o
   estado é enviado 30 vezes por segundo e quem entrou só envia a
   intenção da tacada. Quem entrou vê a mesa virada, como sentado do
   outro lado. Se a conexão cair, os dois voltam a se procurar.

### Como dar a tacada

Aponte o raio do controle para onde quer mirar: a linha guia mostra a
direção a partir da bola branca e o taco aparece atrás dela. **Segure
o gatilho, puxe o controle para trás** (a barra mostra a força, verde
→ vermelho) **e solte** para tacar. Puxada muito curta cancela.
Enquanto mira, o **analógico para os lados** aplica efeito (spin) na
branca, que curva a trajetória. O controle vibra na tacada e nos
impactos, proporcional à força.

- **Giro ao redor da mesa e zoom (v0.3.0)**: fora da tacada, analógico
  para **esquerda/direita** gira a vista ao redor da mesa sem sair do
  lugar; **cima/baixo** dá zoom; **clicar no analógico** volta à vista
  original. No menu, **Giro da mesa** alterna **suave** ou **passos de
  45 graus**. Durante a tacada, esquerda/direita continua sendo o
  **efeito** e o giro congela. Só a mesa gira (painéis ficam na frente)
  e é vista local: no modo dois jogadores cada um gira a sua.
- **Som sintetizado (v0.4.0)**: nenhum asset nem custo — estalo da
  tacada proporcional à força (sua, da IA e do outro jogador), clique
  fenolico bola-bola e baque grave da tabela pelo choque mais forte de
  cada passo (com respiro para não virar metralhadora na saída), bola
  caindo na caçapa na hora (clique + baques), giz ao puxar o taco,
  ponto de carambola, falta, vitória/derrota, clique de menu, compra e
  erro na loja. Quem entra como convidado ouve a caçapa e o fim de jogo
  pelo estado do host. Saída AAudio 48 kHz; se o áudio falhar, o jogo
  segue sem som.
- **Mesa profissional (v0.5.0)**: visual refeito por código, sem assets:
  madeira nobre com veio e bisel brilhante nas molduras, nariz das
  almofadas, caçapas com aro de latão e rede trançada, pernas torneadas
  com travessas, diamantes incrustados com aro dourado, feltro com
  textura procedural e poço de luz quente, sala com piso de madeira,
  painéis e luminária de três cúpulas sobre a mesa, sombra suave no
  piso.
- **Passada gráfica e física**: iluminação por pixel (três cúpulas
  quentes da luminária + preenchimento frio + ambiente), materiais com
  rugosidade/especular/ruído/veio — resina brilhante nas bolas com
  faixa e número em calota esférica, feltro fosco com fiapo e brilho
  encerado rasante, madeira envernizada com veio, latão metálico nas
  caçapas, taco torneado afunilado com virola, ponteira de giz,
  empunhadura e anéis —, oclusão de contato sob as bolas, reflexo no
  feltro, sombra coerente do taco e o mesmo tratamento no modelo CC0
  da mesa. Giro/zoom com suavização independente de fps e sem tremor
  (na tacada, o analógico continua sendo o efeito). Física com atrito
  de rolamento + arrasto, efeito que decai e morde na tabela, perda
  tangencial no quique e restituição dependente da pancada, sem mudar
  regras, modos, multiplayer nem loja.
- **Menu e HUD (v0.3.0)**: menu principal organizado (jogar, sala 2P,
  loja, giro da mesa, realidade aumentada, ajuda) com botões grandes,
  destaque ao apontar e estado selecionado/indisponível visível; tela
  **Ajuda: controles**. HUD fixa no alto com placar/turno, moedas,
  mensagem e barra de força na tacada, sem tapar a mesa.
- **Grip**: reinicia a partida.
- **Botão A/X**: liga/desliga a realidade aumentada sem reiniciar.
- **Botão B/Y**: volta ao menu e desconecta.

### Loja interna e moedas

No menu, **LOJA** abre a loja com abas por categoria (aponte o raio e
aperte o gatilho): **TACOS, GIZ, FELTROS, BOLAS, EFEITOS**. A tela
mostra o saldo, preço, raridade, atributos e estado de cada item
(equipado / possuo / preço / faltam moedas / bloqueado). Comprar pede
**confirmação em dois cliques**: o primeiro arma a compra, o segundo
no mesmo item confirma e equipa; **B cancela** a confirmação (sem
confirmação armada, B volta ao menu). Item já possuído equipa com um
clique. Tudo fica salvo no aparelho (saldo, inventário e equipado por
categoria), compatível com o save anterior de moedas/tacos.

**Moedas só jogando: sem dinheiro real, sem anúncios e sem caixa
surpresa/aleatória** — cada item é comprado direto pelo preço exibido.
No futuro, a ideia é vender pacotes de moedas consumíveis pela loja da
plataforma (ex.: `coins_500`); o ponto de integração está documentado
em `shop.hpp`, **desligado** — hoje nada cobra nada. A carteira é
pensada para ser compartilhada com o futebol de botão (mesma escada de
materiais e preços conceituais).

#### Catálogo (preços em moedas)

| Categoria | Itens |
|---|---|
| **Tacos** (força/precisão/efeito sobem; compra em ordem) | Plástico 0 · Madeira 150 · Bronze 400 · Prata 900 · Ouro 1.800 · Platina 3.500 · Diamante 6.500 · Titânio 11.000 |
| **Giz** (cor da ponteira e do bloco na mesa + bônus de efeito) | Azul Clássico 0 (+0%) · Verde 200 (+1%) · Vermelho 600 (+2%) · Dourado 1.500 (+3%) · Diamante 4.000 (+5%) |
| **Feltros/mesas** (feltro e moldura mudam de verdade) | Verde Clássico 0 · Azul Pro 600 · Vermelho 1.200 · Preto Ouro 3.000 |
| **Bolas** (acabamento visual) | Clássicas 0 · Pérola 900 · Neon 2.000 · Ouro 5.000 |
| **Efeitos de encaçapar** (partículas) | Confete Clássico 0 · Brilho Dourado 700 · Fogos 1.800 · Aurora 4.000 |

Detalhes: com o feltro **Verde Clássico** equipado, o pool 8-ball
mantém o feltro azul que é a identidade do modo; equipar qualquer
outro feltro vale para todos os modos. O bônus do giz é pequeno de
propósito (teto +5% de efeito) e o titânio taca ~13% mais forte que o
plástico — progressão sem quebrar o equilíbrio. Raridades exibidas:
comum, incomum, raro, épico e lendário.

#### Economia (recompensas)

| Feito | Moedas |
|---|---|
| Bola encaçapada (na sua tacada) | +10 por bola |
| Feito: 2+ bolas na mesma tacada | +20 extra |
| Ponto de carambola 3 tabelas | +20 |
| Partida completa | +50 |
| Vitória / empate | +100 / +40 (além da partida) |

Uma vitória típica (8 bolas encaçapadas) rende ~230 moedas: madeira
(150) e giz verde (200) saem em 1–2 partidas, o feltro azul (600) em
~3, e os itens de topo (bolas de ouro 5.000, titânio 11.000) são metas
de longo prazo (~22 e ~48 vitórias). Treino livre rende só por bola
encaçapada. Moedas creditam pela tacada do jogador local (solo, vs IA
e host); quem entra como convidado ainda não credita moedas na partida
em rede (a física é do host) — limite conhecido.

## Como instalar no Quest (sideload)

1. Conta de desenvolvedor Meta gratuita com organização criada e
   verificação feita.
2. No app Meta Horizon do celular: headset → Configurações do headset
   → **Modo desenvolvedor** ligado (nos dois headsets).
3. Conecte o Quest ao computador com cabo USB-C de dados e aceite a
   depuração USB dentro do headset.
4. Instale arrastando `bilhar-vr.apk` para o **Meta Quest Developer
   Hub** ou com `adb install -r bilhar-vr.apk`.
5. No Quest: Biblioteca → **Fontes desconhecidas** → Bilhar VR.
   Repita no segundo headset para jogar de dois.

## Como compilar

Requer `~/workspace/android-sdk` (platforms/android-34,
build-tools/34.0.0, NDK 23.1.7779620) e `~/workspace/jdk17`, como o
projeto pai. O loader OpenXR e a chave de protótipo são reaproveitados
do projeto pai (`../third_party` e `../signing`, fora do repositório):

```bash
./tools/build-apk.sh
```

Testes de física e regras no host:

```bash
g++ -std=c++17 -I app/src/main/cpp tests/bilhar_test.cpp -o /tmp/bilhar_test
/tmp/bilhar_test
```

## Estrutura

- `app/src/main/cpp/bilhar.hpp` — física das bolas, regras dos 4 modos,
  IA e materiais de taco (puro, testável no host).
- `app/src/main/cpp/audio.hpp` — som sintetizado (partituras + mixer
  SPSC sem trava, puro e testável); saída AAudio em `main.cpp`.
- `app/src/main/cpp/shop.hpp` — catálogo da loja, carteira/inventário,
  compra validada, economia, save compatível e o ponto de integração
  futuro de pacotes de moedas (desligado).
- `app/src/main/cpp/main.cpp` — jogo, cena, entrada e casca OpenXR.
- `app/src/main/cpp/render.hpp` / `net.hpp` — renderização e rede local
  reaproveitados do futebol de botão (porta UDP própria, 47778).
- `tests/bilhar_test.cpp` — testes de física/regras/loja/economia/save.
- `tools/build-apk.sh` — build do APK sem Gradle.

Package `com.rtzd.bilhar.vr`, versão 0.5.0 (versionCode 6), com loja
interna, giro ao redor da mesa, menu/HUD, som sintetizado e mesa
profissional detalhada. Ainda não
testado num headset de verdade: altura da mesa, sensação da tacada,
volume/timbre do som, zoom, realidade aumentada (passthrough) e descoberta na rede aguardam
o teste nos dois Quest.

## Modelos 3D CC0 (v0.6.0)

A mesa usa o modelo gratuito CC0 "Snooker Table" da Mint (madeira, pernas
torneadas e caçapas com rede), escalado para a área de jogo com o feltro
equipado da loja por cima, e há um troféu CC0 no canto da sala. Sem o
asset, a mesa procedural original é usada (fallback). Fonte, licença e
arquivos em `CREDITS.md`; conversão com `tools/convert-models.py`.
APK v0.6.0/versionCode 7.

## Direção visual salão luz quente (v0.7.0)

Plateia discreta no salão, feixe suave e halo (bloom leve) da luminária,
talco flutuando no ar, feltro levemente encerado com reflexo das bolas,
brilho especular e micro imperfeições nas bolas, sombra do taco, anéis no
cabo, pó de giz no impacto, rastro na bola rápida e bloom leve na branca.
Sem distorção de lente (conforto no headset). APK v0.7.0/versionCode 8.

## Rolamento real das bolas (v0.8.0)

As bolas rolam de verdade: orientação por quaternion integrada na
física (deslocamento/raio em torno do eixo perpendicular ao rumo, mais
giro vertical do efeito lateral), então faixa da listrada, calotas do
número (nos dois polos, como bola real) e pontos da branca giram junto
em vez de ficarem sempre no topo enquanto a bola desliza. Orientação
inicial do triângulo variada mas legível; guest rola pelo deslocamento
renderizado, sem mudar o protocolo de rede. APK v0.8.0/versionCode 9.

## Passada gráfica forte (v0.8.0)

Shader por pixel com luminária quente de três cúpulas, poço de luz
sobre a mesa e especular por material (resina das bolas, feltro com
microtextura e brilho encerado, madeira envernizada com veio, latão),
bolas/taco/caçapas mais suaves e detalhados, oclusão de contato e
reflexo no feltro, salão fechado, câmera amortecida independente de
fps e física com arrasto, spin persistente e quique com perda
tangencial. Botão "Realidade Aumentada" no menu (A/X alterna na
partida, salão oculto no passthrough). Screenshots regeneradas em
store-assets/. APK v0.8.0/versionCode 9.

## Mira física legível (v0.9.0)

A linha guia deixou de ser só discos retos ignorando contato:
`bv::aimPreview` (pura e testada no host) calcula onde a branca para
de verdade — primeiro contato com outra bola ativa (raio contra
círculo de 2R) ou a tabela — e a mira desenha a guia tracejada até
esse ponto, a bola fantasma translúcida com anel no contato, a saída
da bola alvo tracejada na cor dela (clareada, legível até para a
preta) e o desvio tangencial da branca (regra dos 90°, some no
impacto frontal). Contorno escuro sob cada disco mantém a leitura em
qualquer feltro e no passthrough. A previsão é reta: o efeito lateral
continua curvando a bola de verdade depois da tacada. Sem mudar
regras, física, rede ou loja. APK v0.9.0/versionCode 10.
