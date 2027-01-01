# Bilhar VR (APK para Meta Quest)

Segundo jogo do repositório: sinuca/bilhar em realidade virtual para
Meta Quest 3 (e Quest 2/3S/Pro), para instalar direto no headset pelo
modo desenvolvedor (sideload), **sem servidor externo e sem custos**.
Jogo original, inspirado no gênero de bilhar digital (mesa vista em
ângulo, mira com taco, física de bolas); sem assets, nome ou arte de
terceiros.

OpenXR nativo (C++ + OpenGL ES 3), reaproveitando a base do Futebol de
Botão VR: renderização, controles, rede local, háptico, zoom e
realidade mista (passthrough).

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
6. **Coleção de tacos** — progressão de materiais (abaixo).
7. **Modo VR / realidade mista** — alterna entre sala virtual e a mesa
   sobre o ambiente real (passthrough do Quest 3, se disponível).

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

- **Zoom**: analógico para cima/baixo aproxima e afasta a vista da
  mesa; clique no analógico reseta.
- **Grip ou botão A/X**: reinicia a partida.
- **Botão B/Y**: volta ao menu e desconecta.

### Coleção de tacos e moedas

Você começa com taco de **plástico** e desbloqueia, juntando moedas
jogando (encaçapar, ponto de carambola, vitória, partida completa):
**madeira → bronze → prata → ouro → platina → diamante → titânio**.
Cada material melhora força, precisão e efeito de forma equilibrada
(titânio taca ~13% mais forte que plástico) e muda o visual do cabo.
Moedas, desbloqueios e taco equipado ficam salvos no aparelho.
**Sem compra com dinheiro real e sem anúncios** — a ideia futura de
vender itens fica para depois, com carteira compartilhada entre os
jogos do repositório.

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
  IA e progressão de tacos (puro, testável no host).
- `app/src/main/cpp/main.cpp` — jogo, cena, entrada e casca OpenXR.
- `app/src/main/cpp/render.hpp` / `net.hpp` — renderização e rede local
  reaproveitados do futebol de botão (porta UDP própria, 47778).
- `tests/bilhar_test.cpp` — testes de física/regras/progressão.
- `tools/build-apk.sh` — build do APK sem Gradle.

Package `com.rtzd.bilhar.vr`, versão 0.1.0. Ainda não testado num
headset de verdade: altura da mesa, sensação da tacada, zoom,
passthrough e descoberta na rede aguardam o teste nos dois Quest.
