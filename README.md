# Futebol de Botão VR (APK para Meta Quest)

Protótipo VR imersivo de futebol de botão para Meta Quest 3 (e Quest 2/3S/Pro),
feito para instalar direto no headset pelo modo desenvolvedor (sideload),
**sem publicar na loja, sem servidor externo e sem custos**.

É a conversão do protótipo WebXR (`futebol-botao-vr/`) para **OpenXR nativo
(C++ + OpenGL ES 3)**, reaproveitando a mesma física e os mesmos parâmetros.

## Modos de jogo

No menu dentro do VR, aponte o controle e aperte o gatilho:

1. **Jogar contra a IA** — você é o time azul; a IA joga com o vermelho.
2. **Criar sala (2 jogadores)** — este Quest hospeda a partida na rede local.
3. **Entrar na sala** — este Quest procura a partida criada pelo outro.

### Como jogar de dois (dois Quest na mesma rede Wi-Fi)

1. Conecte os **dois Quest na mesma rede Wi-Fi** (mesma rede, sem isolamento
   de clientes/AP isolation no roteador).
2. Instale o APK nos dois headsets (passos abaixo).
3. No primeiro Quest, abra o jogo e escolha **Criar sala**. A tela mostra
   "aguardando o outro Quest" e o IP dele.
4. No segundo Quest, abra o jogo e escolha **Entrar na sala**. Ele encontra
   a partida sozinho por descoberta na rede local (broadcast UDP, porta
   47777) e entra. Não precisa digitar código nem IP.
5. Quem hospeda joga de **azul** e começa; quem entrou joga de **vermelho**
   e vê a mesa virada, com o time dele perto, igual a sentar do outro lado.
6. Os turnos alternam a cada peteleco. Depois do gol, as peças voltam para
   o lugar e a saída é de quem sofreu o gol.
7. **Grip ou botão A/X**: reinicia a partida (quem entrou pede o reinício
   ao anfitrião). **Botão B/Y**: volta ao menu e desconecta.

A física roda no Quest anfitrião (autoritativa) e o estado (posições,
velocidades, placar, turno) é enviado 30 vezes por segundo para o outro
headset, que só envia a intenção do chute. Se a conexão cair, quem entrou
volta a procurar a sala e o anfitrião volta a anunciar, mantendo o placar.

### Como dar o peteleco

Aponte o raio do controle para um botão do seu time, **segure o gatilho,
puxe para trás e solte**. A seta mostra direção e força (verde → vermelho);
força máxima com ~42 cm de puxada no plano da mesa. Puxada muito curta
(< 3,5 cm) cancela o chute. O controle vibra ao agarrar o botão e no
peteleco, com intensidade proporcional à força; gol vibra nos dois
controles. Desde a v0.6.0 há **som sintetizado** (sem assets): clique de
menu, agarrar, estalo do peteleco proporcional à força, clique das
colisões (bola x botão mais agudo), apito no intervalo/2º tempo, três
apitos no fim, gol com apito + arpejo + torcida e compra na loja.

### A partida (v0.2.0)

- **11x11 de verdade**: 10 botões numerados + **goleiro-bloco** retangular
  por time, em formação 4-4-2, numa tábua maior nas proporções oficiais
  (campo de 1,76 × 2,64 m em VR, mesa a 78 cm, alambrado e áreas marcadas).
- A **bola é o disco achatado** clássico do futebol de botão (amarelo, com
  bisel e faixa branca), deslizando e girando no plano da mesa — não é uma
  esfera.
- **Tempo de jogo**: 2 tempos de 3 minutos com intervalo e fim de jogo com
  resultado, cronômetro no painel; no modo de dois, o tempo é do anfitrião
  e sincroniza para o outro headset. Saída do 2º tempo é do vermelho.
- **Giro ao redor da mesa e zoom (v0.7.0)**: analógico para
  **esquerda/direita** gira a vista ao redor da mesa sem sair do lugar
  (empurrar para a direita move a vista para o lado direito da mesa);
  **cima/baixo** dá zoom. No menu, **Giro da mesa** alterna entre giro
  **suave** e **passos de 45 graus**; **clicar no analógico** volta à
  vista original (giro e zoom). Só a mesa gira — sala, placar, menu e
  loja ficam na frente — e durante a puxada do peteleco o giro congela
  para não atrapalhar a mira. É vista local: no modo dois jogadores cada
  um gira a sua, sem mudar o estado da partida.
- **Menu e HUD (v0.7.0)**: menu principal organizado (jogar, loja, meu
  time, giro da mesa, realidade mista, ajuda) com botões grandes,
  moldura de destaque ao apontar e estado selecionado/indisponível
  visível; tela **Ajuda: controles** em pt-BR. HUD fixa no alto com
  placar, tempo, vez, moedas, mensagem e barra de força na puxada, sem
  tapar a mesa em qualquer zoom ou ângulo.
- **Animações**: confetes e rede balançando no gol, placar pulsando, anéis e
  partículas nos impactos botão-bola e botão-botão.
- **Realidade mista (v0.3.0)**: no menu, alterne entre VR completo e
  realidade mista (passthrough do Quest 3): a mesa virtual fica sobre o
  ambiente real. Se o headset não suportar, o menu avisa e o jogo segue em VR.
- **Progressão de materiais**: comece com botões de **plástico** e desbloqueie
  madeira (150), bronze (400), prata (900), ouro (1.800), platina (3.500),
  diamante (6.500) e titânio (11.000) com moedas ganhas jogando — gol 10,
  vitória 50, empate 20, partida completa 30, não sofrer gol 25, três gols
  30. Sem compra com dinheiro real e sem anúncios. Cada material tem
  atributos (força, precisão, deslize, defesa e efeito) visíveis na aba
  **Botões** da **Loja** do menu, onde você compra e equipa; o visual dos
  botões muda com o material. Moedas e desbloqueios ficam salvos no aparelho.
  Equilíbrio: o efeito máximo é pequeno (titânio chuta ~15% mais forte que
  plástico); contra a IA ela usa o mesmo material que você, e no modo dois
  jogadores a diferença efetiva é limitada a 2 níveis, com o material de cada
  um visível nos botões.
- **Times genéricos e editor (v0.4.0)**: nada de escudos ou marcas de clubes
  reais. No menu **Meu time**, escolha entre 12 times genéricos inspirados em
  combinações clássicas de cores (listras, faixa, metade, liso) com nomes
  fictícios, ou crie o seu: cor principal, cor da faixa, padrão e nome
  digitado por letras no VR, salvo no aparelho e aplicado aos botões. No modo
  dois jogadores o time de cada um aparece para o outro. A arquitetura aceita
  pacotes licenciados no futuro, se um dia houver licença.

### Loja interna (v0.5.0) — só moedas ganhas jogando

No menu **Loja** você gasta as moedas ganhas jogando. **Não há dinheiro
real, anúncios nem caixa surpresa**: todo item é determinístico — você vê o
item exato, o preço e os atributos antes de comprar, e a compra exige
confirmação (primeiro clique arma **"CONFIRMAR COMPRA?"**, o segundo clique
no mesmo item confirma; **B/Y** cancela, ou volta ao menu). Item que você já
tem mostra **POSSUI – EQUIPAR**; o equipado mostra **EQUIPADO**; se faltar
moeda, a loja avisa quantas faltam. Saldo, itens e equipados ficam salvos no
aparelho, e o progresso antigo (moedas, materiais, seu time) é mantido.

**Como ganhar moedas** (economia atual, sem atalhos pagos):

| Ação | Moedas |
|---|---:|
| Gol seu | 10 |
| Vitória | 50 |
| Empate | 20 |
| Partida completa | 30 |
| Não sofrer gol | 25 |
| Três gols na partida (hat-trick) | 30 |

**Catálogo** (preços em moedas; raridade comum/rara/épica/lendária só indica
o prestígio do item, sem efeito escondido):

| Categoria | Itens (preço) | Efeito |
|---|---|---|
| **Botões** | Plástico 0, Madeira 150, Bronze 400, Prata 900, Ouro 1.800, Platina 3.500, Diamante 6.500, Titânio 11.000 | Atributos de força/precisão/deslize/defesa/efeito (desbloqueio sequencial, como antes) |
| **Palhetas** | Clássica 0, Flex 250, Carbono 800, Dourada 2.000, Titânio 5.000 | Bônus pequeno: Flex precisão +1%; Carbono força +1% e precisão +1%; Dourada força +1% e precisão +2%; Titânio força +2% e precisão +2% (total máximo +4%). A palheta aparece atrás do botão na mira, com cor/tamanho por modelo. Contra a IA o bônus é seu; no modo dois jogadores cada um usa a sua palheta (diferença máxima de 4%) |
| **Mesas/campos** | Campo Clássico 0, Listrado Pro 600, Madeira Nobre 1.200, Campo Noturno 2.500, Mesa Ouro 6.000 | Visual da mesa muda de verdade: grama, madeira, alambrado e linhas (o noturno tem linhas brilhantes; a de ouro é dourada). Cada jogador vê a mesa que equipou |
| **Caixas colecionáveis** | Sem Caixa 0, Caixa Bairro 300, Caixa Estádio 1.000, Caixa Lenda 3.000 | Acabamento/borda dos **seus** botões (borda colorida; prata com rebites; ouro com aro violeta e gema). É visual e determinístico: comprar entrega exatamente esse acabamento, **sem sorteio nem conteúdo aleatório** |
| **Efeitos de gol** | Confete Clássico 0, Chuva Dourada 700, Fogos 1.800, Aurora 4.000 | Partículas do **seu** gol mudam de cor e comportamento (chuva dourada caindo, explosões de fogos, luzes de aurora flutuando) |
| **Arenas (v0.8.0)** | Arena Brasil 0, Arena Espacial 1.500, Arena Urbana 2.500 | Entorno temático original modelado por código: estádio brasileiro genérico verde/amarelo/azul sem escudos/marcas, espaço com estrelas/planeta/neon, ou quadra de rua com muro e grafite genérico. Muda entorno, iluminação e cores do alambrado/linhas; **não muda regras, física nem atributos**. Cada jogador vê a arena que equipou |

O código da loja (`app/src/main/cpp/shop.hpp`) já deixa documentado o ponto
de integração de uma eventual monetização futura (pacotes de moedas
consumíveis e itens com ids estáveis), mas **nenhuma cobrança está ativa**:
não há SDK de pagamento, permissão de billing nem caminho para creditar
moedas sem jogar. Ativar isso um dia exige nova decisão e revisão das regras
da loja da plataforma.

## Instalar no Quest (modo desenvolvedor / sideload)

Você precisa de uma conta de desenvolvedor Meta (gratuita) e de um computador.
Nunca passe sua senha para ninguém: o login é feito por você, nos aplicativos
oficiais.

1. **Conta de desenvolvedor**: entre com sua conta Meta no painel de
   desenvolvedor da Meta Horizon, crie uma organização/equipe e conclua a
   verificação da conta, se pedida.
2. **Ligar o modo desenvolvedor**: no celular, abra o aplicativo Meta
   Horizon, toque no ícone do headset, selecione seu Quest, entre em
   *Configurações do headset → Modo desenvolvedor* e ligue a chave.
3. **Conectar no computador**: ligue o Quest ao computador com um cabo USB-C
   de dados. Dentro do headset, aceite a depuração USB ("sempre permitir
   deste computador", se quiser).
4. **Instalar o APK**, de um destes jeitos:
   - **Meta Quest Developer Hub** (Windows/macOS): faça login com sua conta
     de desenvolvedor, confirme que o headset aparece ativo no gerenciador
     de dispositivos e arraste o arquivo `futebol-botao-vr.apk` para ele
     (ou use a opção de adicionar build).
   - **adb** (Android platform-tools): `adb install -r futebol-botao-vr.apk`
5. **Abrir o jogo**: no Quest, abra a biblioteca de aplicativos e filtre por
   **Fontes desconhecidas** (Unknown Sources). O **Futebol de Botao VR**
   aparece lá.
6. **Atualizar**: instale o APK novo por cima (`adb install -r` ou arrastar
   de novo no Developer Hub). A assinatura de protótipo é a mesma, então
   atualiza sem desinstalar.
7. **Desinstalar**: no Quest, em Configurações → Aplicativos, ou pelo
   computador: `adb uninstall com.rtzd.futebolbotao.vr`.

Repita a instalação no segundo Quest para jogar de dois.

Dica de posicionamento: jogue em pé (ou sentado alto), olhando para a
frente ao abrir o jogo — a mesa fica à sua frente, com o seu gol perto de
você. Se a mesa ficar torta ou longe, segure o botão Meta/Oculus do
controle para recentralizar a vista.

## Compilar

Sem Gradle e sem licenças pagas: clang do Android NDK + aapt2 + zipalign +
apksigner.

Pré-requisitos neste ambiente: Android SDK com `platforms/android-34`,
`build-tools/34.0.0` e NDK 23.1.7779620 em `~/workspace/android-sdk`, e JDK 17
em `~/workspace/jdk17` (ajuste `ANDROID_HOME`/`JAVA_HOME` se os seus forem
outros).

```sh
./tools/build-apk.sh   # gera ./futebol-botao-vr.apk assinado e verificado
```

A primeira compilação cria uma chave de assinatura de protótipo em
`signing/` (com a senha em `signing/password.txt`). **Não publique nem
versione essa pasta** — ela está no `.gitignore`. Quem compilar do zero gera
a própria chave; nesse caso, desinstale a versão anterior do Quest antes de
instalar a nova (assinatura diferente não atualiza por cima).

Testes da física (host, sem headset):

```sh
g++ -std=c++17 -O2 -I app/src/main/cpp tests/physics_test.cpp -o /tmp/fbtest && /tmp/fbtest
```

## Estrutura

- `app/src/main/cpp/main.cpp` — OpenXR, cena, entrada dos controles, modos
  de jogo e multiplayer local.
- `app/src/main/cpp/physics.hpp` — física 2D (porte fiel do `physics.js`
  do protótipo WebXR, mesmos parâmetros).
- `app/src/main/cpp/shop.hpp` — loja interna: catálogo (botões, palhetas,
  mesas, caixas visuais, efeitos), carteira/inventário, compra validada e
  persistência compatível com o save antigo; ponto de IAP futuro apenas
  documentado, sem cobrança ativa.
- `app/src/main/cpp/render.hpp` — renderização OpenGL ES 3 mínima e texto.
- `app/src/main/cpp/audio.hpp` — som sintetizado (partituras + mixer sem
  trava); a saída AAudio fica em `main.cpp` e falha de áudio não derruba o jogo.
- `app/src/main/cpp/net.hpp` — UDP local: descoberta e sincronização.
- `app/src/main/AndroidManifest.xml` — manifesto VR do Quest (OpenXR,
  categoria VR, permissões de rede local).
- `third_party/openxr/` — headers e loader OpenXR oficiais do Khronos
  (Apache-2.0/MIT, ver `LICENSE-openxr-loader.txt`), versão 1.1.54.
- `tools/build-apk.sh` — build completo do APK.
- `tests/physics_test.cpp` — testes no host: física, progressão, times,
  loja (catálogo/preços, compra, saldo insuficiente, equipar, persistência)
  e som sintetizado (partituras, mixer limitado, silêncio ao fim).

## Suporte e privacidade

- **Suporte**: dúvidas, problemas ou sugestões, abra uma issue no
  repositório oficial: <https://github.com/rtobiaszd/Buttonsoccer/issues>
- **Política de privacidade**: o jogo não coleta dados pessoais, não tem
  contas, anúncios, compras no app nem analytics; o modo dois jogadores usa
  só a rede Wi-Fi local entre os dois headsets. Detalhes em
  [PRIVACY.md](PRIVACY.md)
  (<https://github.com/rtobiaszd/Buttonsoccer/blob/main/PRIVACY.md>).

## Limites conhecidos deste protótipo

- Ainda não testado num Quest de verdade: altura da mesa (78 cm),
  sensibilidade da puxada e desempenho precisam do teste no headset.
- Sem hand tracking (o gesto é com o controle), sem faltas/lateral.
- Multiplayer só na mesma rede local; roteador com isolamento de clientes
  (comum em rede de convidados) bloqueia a descoberta.
- Não é publicação na loja: é sideload para teste. Canal Alpha privado ou
  loja são passos futuros, com nova decisão.

## Modelos 3D CC0 (v0.9.0)

As arenas usam modelos 3D gratuitos CC0 da Mint (estádio na Arena Brasil,
quarteirão urbano na Urbana, planeta com anel na Espacial e troféu ao lado
da mesa), carregados dos assets do APK com fallback para o visual
procedural. Fonte, licença e arquivos em `CREDITS.md`; conversão com
`tools/convert-models.py`. APK v0.9.0/versionCode 13.

## Direção visual estádio noturno (v0.10.0)

Arena Brasil vira estádio noturno: céu de fim de tarde com nuvens, torcida
low-poly pulando na arquibancada (~180, versão leve viável no Quest),
refletores com feixes e halo (bloom leve sem pós-processo), gramado
sintético levemente molhado com reflexo e microtextura, chuva leve,
botões com jogador em miniatura (uniforme, calção, chuteiras) sobre a
base, sombras translúcidas, rastro no botão rápido e partículas de grama
no chute forte. Sem gotas na lente (atrapalharia a visão).
APK v0.10.0/versionCode 14.

## Passada gráfica forte (v0.11.0)

Shader por pixel com luz principal/preenchimento/ambiente hemisférico,
duas luzes pontuais de refletores e especular por material (plástico,
tecido, grama molhada com microtextura procedural, madeira com veio,
metal), malhas mais suaves e detalhadas (botões, disco-bola, mini
jogadores), oclusão de contato em gradiente, câmera com mola
criticamente amortecida e física com atrito dependente de velocidade,
efeito Magnus e restituição diferenciada. Botão "Realidade Aumentada"
no menu (A/X alterna na partida, entorno virtual oculto no passthrough).
Screenshots da loja regeneradas em store-assets/. APK
v0.11.0/versionCode 15.

## Inércia visual dos mini jogadores (v0.12.0)

Os mini jogadores sobre os botões ganham sensação de peso: tronco e
cabeça atrasam/inclinam contra o movimento do botão (pés firmes na
base), braços balançam com a velocidade e há um balanço leve parado,
dessincronizado por número/time. Só desenho — física, rede e regras
inalteradas, custo desprezível no Quest. APK v0.12.0/versionCode 16.
