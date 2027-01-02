// Futebol de Botao VR — APK OpenXR nativo para Meta Quest (sideload).
// Modos: contra IA, hospedar partida (host) e entrar em partida (guest)
// na mesma rede Wi-Fi, sem servidor externo. Fisica em physics.hpp
// (porte do prototipo WebXR), renderizacao em render.hpp, rede em net.hpp.
#define XR_USE_PLATFORM_ANDROID
#define XR_USE_GRAPHICS_API_OPENGL_ES
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <aaudio/AAudio.h>
#include <android/window.h>
#include <android_native_app_glue.h>
#include <ifaddrs.h>
#include <jni.h>
#include <net/if.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#include "audio.hpp"
#include "camera.hpp"
#include "net.hpp"
#include "physics.hpp"
#include "shop.hpp"
#include "render.hpp"

namespace {

constexpr float kTableY = 0.78f;
constexpr float kTableZ = -1.18f;

double nowSec() {
  using namespace std::chrono;
  return duration_cast<duration<double>>(steady_clock::now().time_since_epoch()).count();
}

enum Mode { kMenu, kVsAi, kHostWait, kHostPlay, kGuestSearch, kGuestPlay, kShop, kTeamSelect, kHelp };
enum Phase { kAim = 0, kMoving = 1, kGoalPause = 2, kAiWait = 3, kHalfBreak = 4, kFullTime = 5 };

struct Ray { Vec3 origin; Vec3 dir; bool valid = false; };

struct Game {
  fb::Match match = fb::createMatch();
  Mode mode = kMenu;
  Phase phase = kAim;
  int turn = fb::kPlayer;      // quem chuta (0 azul/host, 1 vermelho/IA/guest)
  float phaseTimer = 0;
  std::string message = "ESCOLHA UM MODO";
  // Mira (peteleco)
  bool aiming = false;
  int aimHand = -1;
  int aimDiscId = -1;
  float aimStartX = 0, aimStartZ = 0, aimCurX = 0, aimCurZ = 0;  // coords da fisica
  // Rede
  fbnet::Udp udp;
  double lastBeacon = 0, lastStateSent = 0, lastPeerPacket = 0, lastStateRecv = 0;
  int stateSeq = 0;
  bool guestConnected = false;
  std::string localIp;
  // Relogio da partida (2 x 3 min) e animacoes
  fb::Clock clock;
  float goalAnim = 0;       // 1 -> 0 apos o gol
  int goalSide = 0;         // time que sofreu (rede que balanca)
  float scorePulse = 0;
  float fxTime = 0;  // relogio visual (torcida, chuva, brilhos)
  struct Particle { float x, y, z, vx, vy, vz, life, maxLife, size; Color color; float grav = 1.0f; };
  struct RingFx { float x, z, age, strength; };
  std::vector<Particle> particles;
  std::vector<RingFx> rings;
  // Posicoes suavizadas para render (guest interpola pacotes)
  float renderX[32], renderZ[32];
  std::mt19937 rng{std::random_device{}()};
  // Progressao local (moedas, desbloqueios, material equipado)
  fb::Progression prog;
  // Loja: carteira/inventario (moedas espelhadas em prog.coins p/ save antigo)
  fb::shop::Wallet wallet;
  std::string savePath;
  int guestMaterial = 0;   // material do outro jogador (multiplayer)
  int guestPalheta = 0;    // palheta do outro jogador (bonus, multiplayer)
  int palhetaTier() const { return wallet.equippedVariant(fb::shop::kPaddles); }
  int tableTier() const { return wallet.equippedVariant(fb::shop::kTables); }
  int boxTier() const { return wallet.equippedVariant(fb::shop::kBoxes); }
  int effectTier() const { return wallet.equippedVariant(fb::shop::kEffects); }
  int arenaTier() const { return wallet.equippedVariant(fb::shop::kArenas); }
  // Bonus da palheta (fracoes; total maximo ~+4%, ver shop.hpp)
  void palhetaBonus(int tier, float& powerBonus, float& precisionBonus) const {
    powerBonus = 0; precisionBonus = 0;
    for (const fb::shop::Item& item : fb::shop::catalog())
      if (item.category == fb::shop::kPaddles && item.variant == tier) {
        powerBonus = item.powerPct / 100.0f;
        precisionBonus = item.precisionPct / 100.0f;
      }
  }
  // Reconcilia loja com a progressao (botoes desbloqueados/equipado e saldo)
  void syncWalletFromProg() {
    wallet.coins = prog.coins;
    for (const fb::shop::Item& item : fb::shop::catalog())
      if (item.category == fb::shop::kButtons && item.variant <= prog.unlocked)
        wallet.grant(item.id);
    for (const fb::shop::Item& item : fb::shop::catalog())
      if (item.category == fb::shop::kButtons && item.variant == prog.equipped)
        wallet.equip(item.id);
    wallet.ensureDefaults();
  }
  void syncProgFromWallet() { prog.coins = wallet.coins; }
  // Time generico / editor de time proprio (sem marcas reais)
  int myKit = 0;           // indice em fb::kKits, ou -1 = time proprio
  int customPrim = 0, customSec = 5, customPattern = fb::kSash;
  std::string customName = "MEU TIME";
  int oppKit = 1, oppPrim = 1, oppSec = 5, oppPattern = fb::kSolid;
  struct ResolvedKit { Color prim, sec; int pattern; std::string name; };
  ResolvedKit myResolvedKit() const {
    if (myKit >= 0) {
      const fb::TeamKit& k = fb::kitAt(myKit);
      return {{k.primary.r,k.primary.g,k.primary.b},
              {k.secondary.r,k.secondary.g,k.secondary.b}, k.pattern, k.name};
    }
    fb::KitColor a = fb::kPalette[customPrim], b = fb::kPalette[customSec];
    return {{a.r,a.g,a.b}, {b.r,b.g,b.b}, customPattern, customName};
  }
  ResolvedKit oppResolvedKit() const {
    if (mode == kVsAi || mode == kMenu || mode == kShop || mode == kTeamSelect) {
      int idx = myKit == 1 ? 0 : 1;
      const fb::TeamKit& k = fb::kitAt(idx);
      return {{k.primary.r,k.primary.g,k.primary.b},
              {k.secondary.r,k.secondary.g,k.secondary.b}, k.pattern, k.name};
    }
    if (oppKit >= 0) {
      const fb::TeamKit& k = fb::kitAt(oppKit);
      return {{k.primary.r,k.primary.g,k.primary.b},
              {k.secondary.r,k.secondary.g,k.secondary.b}, k.pattern, k.name};
    }
    fb::KitColor a = fb::kPalette[oppPrim], b = fb::kPalette[oppSec];
    return {{a.r,a.g,a.b}, {b.r,b.g,b.b}, oppPattern, "OUTRO TIME"};
  }
  ResolvedKit kitForTeam(int team) const {
    return team == myTeam() ? myResolvedKit() : oppResolvedKit();
  }
  int coinsThisMatch = 0;
  bool hatTrickAwarded = false;
  void loadProg() {
    if (savePath.empty()) return;
    FILE* f = fopen(savePath.c_str(), "r");
    if (!f) return;
    int c = 0, u = 0, e = 0;
    if (fscanf(f, "%d %d %d", &c, &u, &e) == 3) {
      prog.coins = std::max(0, c);
      prog.unlocked = std::max(0, std::min(fb::kMaterialCount - 1, u));
      prog.equipped = std::max(0, std::min(prog.unlocked, e));
      int kit = 0, cp = 0, cs = 5, pat = fb::kSash;
      if (fscanf(f, "%d %d %d %d", &kit, &cp, &cs, &pat) == 4) {
        myKit = std::max(-1, std::min(fb::kKitCount - 1, kit));
        customPrim = std::max(0, std::min(fb::kPaletteCount - 1, cp));
        customSec = std::max(0, std::min(fb::kPaletteCount - 1, cs));
        customPattern = std::max(0, std::min(3, pat));
        char nameBuf[64] = {0};
        if (fscanf(f, " %63[^\n]", nameBuf) == 1)
          customName = fb::sanitizeTeamName(nameBuf);
      }
      // Linha da loja (v0.5.0+): save antigo nao tem e e lido igual.
      char lineBuf[1024];
      while (fgets(lineBuf, sizeof(lineBuf), f)) {
        std::string line(lineBuf);
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r'))
          line.pop_back();
        if (wallet.fromSaveLine(line)) break;
      }
    }
    fclose(f);
    // Progresso antigo manda nos botoes/saldo; loja guarda o resto.
    syncWalletFromProg();
  }
  void saveProg() const {
    if (savePath.empty()) return;
    FILE* f = fopen(savePath.c_str(), "w");
    if (!f) return;
    // Primeiras linhas identicas ao save antigo (compatibilidade);
    // a linha SHOP1 acrescenta inventario/equipados da loja.
    fprintf(f, "%d %d %d\n%d %d %d %d %s\n%s\n", prog.coins, prog.unlocked,
            prog.equipped, myKit, customPrim, customSec, customPattern,
            customName.c_str(), wallet.toSaveLine().c_str());
    fclose(f);
  }
  void earnCoins(int amount, const char* why) {
    prog.earn(amount);
    wallet.coins = prog.coins;  // espelho do saldo na carteira da loja
    coinsThisMatch += amount;
    saveProg();
    (void)why;
  }
  // Aplica materiais efetivos da partida (IA espelha o jogador; 2P limita a 2 niveis).
  void applyMaterials() {
    if (mode == kVsAi) {
      match.material[fb::kPlayer] = prog.equipped;
      match.material[fb::kAi] = prog.equipped;
    } else if (mode == kHostPlay || mode == kHostWait) {
      match.material[fb::kPlayer] = fb::effectiveMaterial(prog.equipped, guestMaterial, true);
      match.material[fb::kAi] = fb::effectiveMaterial(guestMaterial, prog.equipped, true);
    } else if (isGuest()) {
      match.material[fb::kAi] = fb::effectiveMaterial(prog.equipped, guestMaterial, true);
      // material do anfitriao vem no STATE
    }
  }
  // Feedback haptico: pulsos pendentes para o XrApp aplicar nos controles.
  // hand: 0 esquerda, 1 direita, -1 as duas.
  struct Pulse { int hand; float amplitude; float durationSec; };
  std::vector<Pulse> pulses;
  void pulse(int hand, float amplitude, float durationSec) {
    pulses.push_back({hand, amplitude, durationSec});
  }
  // Som sintetizado (audio.hpp): eventos pendentes para o XrApp tocar.
  struct SoundEvent { fbaudio::Sound kind; float strength; };
  std::vector<SoundEvent> sounds;
  float impactSoundCooldown = 0;  // evita metralhadora de cliques
  void sound(fbaudio::Sound kind, float strength = 0.5f) {
    sounds.push_back({kind, strength});
  }

  Game() { syncRender(); }
  bool isGuest() const { return mode == kGuestPlay || mode == kGuestSearch; }
  bool authoritative() const { return mode == kVsAi || mode == kHostPlay || mode == kHostWait; }
  int myTeam() const { return isGuest() ? fb::kAi : fb::kPlayer; }
  bool myTurn() const {
    if (mode == kVsAi || mode == kHostPlay) return turn == fb::kPlayer;
    if (mode == kGuestPlay) return turn == fb::kAi;
    return false;
  }
  void syncRender() {
    for (size_t i = 0; i < match.bodies.size() && i < 32; i++) {
      renderX[i] = match.bodies[i].x;
      renderZ[i] = match.bodies[i].z;
    }
  }
  void resetMatch(const char* msg) {
    match.scorePlayer = 0;
    match.scoreAi = 0;
    clock.reset();
    particles.clear(); rings.clear(); goalAnim = 0; scorePulse = 0;
    coinsThisMatch = 0; hatTrickAwarded = false;
    applyMaterials();
    fb::resetPositions(match);
    phase = kAim;
    turn = fb::kPlayer;
    aiming = false;
    message = msg;
    syncRender();
  }
  std::string turnMessage() const {
    if (mode == kVsAi) return "SUA VEZ: PUXE E SOLTE UM BOTAO AZUL";
    if (mode == kHostPlay)
      return turn == fb::kPlayer ? "SUA VEZ (AZUL): PUXE E SOLTE" : "VEZ DO OUTRO JOGADOR (VERMELHO)";
    if (mode == kGuestPlay)
      return turn == fb::kAi ? "SUA VEZ (VERMELHO): PUXE E SOLTE" : "VEZ DO ANFITRIAO (AZUL)";
    return message;
  }

  // Efeito de gol equipado na loja (so celebra o SEU gol com ele; gol do
  // adversario usa o confete classico). Cor e comportamento mudam de verdade.
  void spawnGoalFx(int scorer) {
    goalAnim = 1.0f; scorePulse = 1.0f;
    goalSide = scorer == fb::kPlayer ? fb::kAi : fb::kPlayer;
    float gz = goalSide == fb::kPlayer ? fb::Field::kHalfLength : -fb::Field::kHalfLength;
    float inward = -gz / fb::Field::kHalfLength;  // para dentro do campo
    int effect = scorer == myTeam() ? effectTier() : 0;
    std::uniform_real_distribution<float> u(-1.0f, 1.0f), up(0.4f, 1.4f);
    auto push = [&](Particle pt) { particles.push_back(pt); };
    if (effect == 1) {  // CHUVA DOURADA: cai devagar sobre o gol
      const Color cols[3] = {{0.98f,0.80f,0.15f},{0.95f,0.65f,0.10f},{1.0f,0.92f,0.45f}};
      for (int i = 0; i < 120; i++) {
        Particle pt;
        pt.x = u(rng) * 0.55f; pt.z = gz + inward * std::fabs(u(rng)) * 0.35f;
        pt.y = 0.55f + std::fabs(u(rng)) * 0.45f;
        pt.vx = u(rng) * 0.12f; pt.vz = inward * std::fabs(u(rng)) * 0.10f;
        pt.vy = -0.05f - std::fabs(u(rng)) * 0.15f;
        pt.grav = 0.30f;
        pt.maxLife = pt.life = 1.7f + std::fabs(u(rng)) * 0.9f;
        pt.size = 0.010f + std::fabs(u(rng)) * 0.010f;
        pt.color = cols[i % 3];
        push(pt);
      }
    } else if (effect == 2) {  // FOGOS: tres explosoes radiais
      const Color cols[5] = {{0.98f,0.30f,0.25f},{0.98f,0.85f,0.15f},{0.25f,0.85f,0.95f},
                             {0.55f,0.95f,0.35f},{0.95f,0.45f,0.90f}};
      for (int burst = 0; burst < 3; burst++) {
        float cx = (burst - 1) * 0.30f, cy = 0.48f + burst * 0.10f;
        for (int i = 0; i < 42; i++) {
          float a = u(rng) * 3.14159f, sp = 0.55f + std::fabs(u(rng)) * 0.85f;
          Particle pt;
          pt.x = cx; pt.z = gz + inward * 0.08f; pt.y = cy;
          pt.vx = std::cos(a) * sp; pt.vy = std::sin(a) * sp;
          pt.vz = inward * std::fabs(u(rng)) * 0.35f;
          pt.grav = 0.55f;
          pt.maxLife = pt.life = 0.9f + std::fabs(u(rng)) * 0.6f;
          pt.size = 0.011f + std::fabs(u(rng)) * 0.010f;
          pt.color = cols[(burst + i) % 5];
          push(pt);
        }
      }
    } else if (effect == 3) {  // AURORA: luzes que flutuam e sobem
      const Color cols[4] = {{0.20f,0.95f,0.75f},{0.35f,0.95f,0.45f},
                             {0.55f,0.45f,0.98f},{0.25f,0.75f,0.98f}};
      for (int i = 0; i < 100; i++) {
        Particle pt;
        pt.x = u(rng) * 0.65f; pt.z = gz + inward * std::fabs(u(rng)) * 0.45f;
        pt.y = 0.12f + std::fabs(u(rng)) * 0.40f;
        pt.vx = u(rng) * 0.18f; pt.vz = inward * (0.05f + std::fabs(u(rng)) * 0.12f);
        pt.vy = 0.22f + std::fabs(u(rng)) * 0.25f;
        pt.grav = -0.06f;  // flutua para cima
        pt.maxLife = pt.life = 1.9f + std::fabs(u(rng)) * 0.9f;
        pt.size = 0.014f + std::fabs(u(rng)) * 0.014f;
        pt.color = cols[i % 4];
        push(pt);
      }
    } else {  // CONFETE CLASSICO
      const Color cols[4] = {{0.98f,0.85f,0.15f},{0.2f,0.85f,0.9f},{0.95f,0.4f,0.75f},{0.45f,0.95f,0.4f}};
      for (int i = 0; i < 90; i++) {
        Particle pt;
        pt.x = u(rng) * fb::Field::kGoalHalfWidth; pt.z = gz; pt.y = 0.10f;
        pt.vx = u(rng) * 0.9f; pt.vz = inward * (0.4f + std::fabs(u(rng)));
        pt.vy = up(rng) * 1.5f;
        pt.maxLife = pt.life = 1.1f + std::fabs(u(rng)) * 0.9f;
        pt.size = 0.016f + std::fabs(u(rng)) * 0.014f;
        pt.color = cols[i % 4];
        push(pt);
      }
    }
  }
  void spawnImpactFx() {
    // Clique do choque mais forte do passo (com respiro entre cliques).
    if (!match.impacts.empty() && impactSoundCooldown <= 0) {
      const fb::Impact* strongest = &match.impacts[0];
      for (auto& im : match.impacts)
        if (im.strength > strongest->strength) strongest = &im;
      sound(strongest->ball ? fbaudio::kBallImpact : fbaudio::kImpact,
            strongest->strength);
      impactSoundCooldown = 0.07f;
    }
    std::uniform_real_distribution<float> u(-1.0f, 1.0f);
    for (auto& im : match.impacts) {
      rings.push_back({im.x, im.z, 0.0f, im.strength});
      int n = 3 + (int)(im.strength * 7);
      for (int i = 0; i < n; i++) {
        Particle pt;
        pt.x = im.x; pt.z = im.z; pt.y = 0.03f;
        float a = u(rng) * 3.14159f, sp = (0.25f + std::fabs(u(rng)) * 0.7f) * (0.4f + im.strength);
        pt.vx = std::cos(a) * sp; pt.vz = std::sin(a) * sp;
        pt.vy = 0.5f + std::fabs(u(rng)) * (0.6f + im.strength);
        pt.maxLife = pt.life = 0.35f + std::fabs(u(rng)) * 0.3f;
        pt.size = 0.008f + im.strength * 0.008f;
        pt.color = im.strength > 0.55f && i % 2 == 0
                       ? Color{0.25f,0.75f,0.30f}  // grama arrancada no chute forte
                       : im.ball ? Color{0.98f,0.85f,0.2f} : Color{0.9f,0.93f,0.97f};
        particles.push_back(pt);
      }
    }
    if (particles.size() > 420) particles.erase(particles.begin(), particles.begin() + (particles.size() - 420));
  }
  void updateFx(float dt) {
    fxTime += dt;
    if (goalAnim > 0) goalAnim = std::max(0.0f, goalAnim - dt / 1.7f);
    if (scorePulse > 0) scorePulse = std::max(0.0f, scorePulse - dt / 0.9f);
    if (impactSoundCooldown > 0) impactSoundCooldown -= dt;
    for (auto& pt : particles) {
      pt.life -= dt; pt.vy -= 2.6f * pt.grav * dt;
      pt.x += pt.vx * dt; pt.y += pt.vy * dt; pt.z += pt.vz * dt;
      if (pt.y < 0.012f) { pt.y = 0.012f; pt.vy = std::fabs(pt.vy) * 0.35f; }
    }
    particles.erase(std::remove_if(particles.begin(), particles.end(),
                                   [](const Particle& pt) { return pt.life <= 0; }),
                    particles.end());
    for (auto& r : rings) r.age += dt;
    rings.erase(std::remove_if(rings.begin(), rings.end(),
                               [](const RingFx& r) { return r.age > 0.45f; }),
                rings.end());
  }
  std::string clockText() const {
    if (clock.finished) return "FIM DE JOGO";
    if (clock.inBreak) return "INTERVALO";
    int sec = (int)std::ceil(clock.remaining);
    char buf[32];
    snprintf(buf, sizeof(buf), "%dT %02d:%02d", clock.half, sec / 60, sec % 60);
    return buf;
  }

  // ---- rede ----
  std::string statePacket() {
    char buf[4096];
    int n = snprintf(buf, sizeof(buf), "FBVR1 STATE %d %d %d %d %d",
                     ++stateSeq, turn, (int)phase, match.scorePlayer, match.scoreAi);
    for (auto& b : match.bodies)
      n += snprintf(buf + n, sizeof(buf) - n, " %.4f %.4f %.4f %.4f", b.x, b.z, b.vx, b.vz);
    n += snprintf(buf + n, sizeof(buf) - n, " C %d %d %d %d M %d %d", clock.half,
                  (int)std::lround(clock.remaining * 10), clock.inBreak ? 1 : 0,
                  clock.finished ? 1 : 0, match.material[0], match.material[1]);
    n += snprintf(buf + n, sizeof(buf) - n, " K %d %d %d %d", myKit, customPrim,
                  customSec, customPattern);
    return std::string(buf, n);
  }
  void sendState() {
    if (mode == kHostPlay && udp.hasPeer) {
      udp.sendPeer(statePacket());
      lastStateSent = nowSec();
    }
  }
  void applyState(const std::string& msg) {
    // FBVR1 STATE seq turn phase scoreP scoreAi x z vx vz ...
    const char* p = msg.c_str() + 12;  // pula "FBVR1 STATE "
    char* end = nullptr;
    auto nextInt = [&]() { long v = strtol(p, &end, 10); p = end; return (int)v; };
    auto nextFloat = [&]() { float v = strtof(p, &end); p = end; return v; };
    (void)nextInt();  // seq
    int newTurn = nextInt();
    int newPhase = nextInt();
    int sp = nextInt(), sa = nextInt();
    if (sp != match.scorePlayer || sa != match.scoreAi) {
      if (sa > match.scoreAi) { message = "GOOOL! VOCE MARCOU!"; pulse(-1, 1.0f, 0.35f); sound(fbaudio::kGoalFor); spawnGoalFx(fb::kAi); earnCoins(fb::kCoinsGoal, "gol"); }
      else if (sp > match.scorePlayer) { message = "GOL DO ANFITRIAO"; pulse(-1, 0.55f, 0.18f); sound(fbaudio::kGoalAgainst); spawnGoalFx(fb::kPlayer); }
    }
    turn = newTurn;
    phase = (Phase)newPhase;
    match.scorePlayer = sp;
    match.scoreAi = sa;
    for (auto& b : match.bodies) {
      b.x = nextFloat(); b.z = nextFloat(); b.vx = nextFloat(); b.vz = nextFloat();
    }
    while (*p == ' ') p++;
    if (*p == 'C') {
      p++;
      clock.half = nextInt();
      clock.remaining = nextInt() / 10.0f;
      clock.inBreak = nextInt() != 0;
      clock.finished = nextInt() != 0;
      while (*p == ' ') p++;
      if (*p == 'M') {
        p++;
        match.material[0] = nextInt();
        match.material[1] = nextInt();
        guestMaterial = match.material[0];
        while (*p == ' ') p++;
        if (*p == 'K') {
          p++;
          oppKit = std::max(-1, std::min(fb::kKitCount - 1, nextInt()));
          oppPrim = std::max(0, std::min(fb::kPaletteCount - 1, nextInt()));
          oppSec = std::max(0, std::min(fb::kPaletteCount - 1, nextInt()));
          oppPattern = std::max(0, std::min(3, nextInt()));
        }
      }
    }
    if (clock.finished) {
      message = match.scoreAi > match.scorePlayer ? "FIM DE JOGO: VOCE VENCEU!"
              : match.scoreAi < match.scorePlayer ? "FIM DE JOGO: ANFITRIAO VENCEU"
                                                  : "FIM DE JOGO: EMPATE";
    } else if (clock.inBreak) {
      message = "INTERVALO. JA VOLTA O 2O TEMPO";
    }
    if (!guestConnected) {
      guestConnected = true;
      syncRender();
    }
    if (phase == kAim) message = turnMessage();
    lastStateRecv = nowSec();
  }

  void startMode(Mode m) {
    udp.close();
    guestConnected = false;
    aiming = false;
    mode = m;
    if (m == kVsAi) {
      resetMatch("SUA VEZ: PUXE E SOLTE UM BOTAO AZUL");
    } else if (m == kHostWait) {
      resetMatch("AGUARDANDO O OUTRO QUEST");
      if (!udp.open()) { message = "ERRO AO ABRIR A REDE LOCAL"; mode = kMenu; }
      lastBeacon = 0;
    } else if (m == kGuestSearch) {
      resetMatch("PROCURANDO PARTIDA NA REDE");
      if (!udp.open()) { message = "ERRO AO ABRIR A REDE LOCAL"; mode = kMenu; }
      lastBeacon = 0;
    } else if (m == kMenu) {
      message = "ESCOLHA UM MODO";
    } else if (m == kShop) {
      message = "LOJA: MOEDAS GANHAS JOGANDO";
    } else if (m == kTeamSelect) {
      message = "ESCOLHA OU CRIE SEU TIME";
    } else if (m == kHelp) {
      message = "AJUDA: CONTROLES DO JOGO";
    }
  }

  void pollNet() {
    if (!udp.isOpen()) return;
    std::string msg;
    sockaddr_in from{};
    while (udp.poll(msg, from)) {
      if (msg.rfind("FBVR1 ", 0) != 0) continue;
      std::string cmd = msg.substr(6, msg.find(' ', 6) - 6);
      if (mode == kHostWait || mode == kHostPlay) {
        if (cmd == "SEARCH") {
          udp.sendTo(from, "FBVR1 BEACON");
        } else if (cmd == "JOIN") {
          int gm = 0, gk = 1, gp = 1, gs = 5, gpat = fb::kSolid, gpal = 0;
          if (sscanf(msg.c_str(), "FBVR1 JOIN %d %d %d %d %d %d", &gm, &gk, &gp, &gs, &gpat, &gpal) >= 1) {
            guestPalheta = std::max(0, std::min(4, gpal));
            guestMaterial = std::max(0, std::min(fb::kMaterialCount - 1, gm));
            oppKit = std::max(-1, std::min(fb::kKitCount - 1, gk));
            oppPrim = std::max(0, std::min(fb::kPaletteCount - 1, gp));
            oppSec = std::max(0, std::min(fb::kPaletteCount - 1, gs));
            oppPattern = std::max(0, std::min(3, gpat));
          }
          bool wasWaiting = (mode == kHostWait);
          udp.peer = from;
          udp.hasPeer = true;
          lastPeerPacket = nowSec();
          if (wasWaiting) {
            mode = kHostPlay;
            resetMatch("OUTRO JOGADOR ENTROU. SUA VEZ (AZUL)");
          }
          sendState();
        } else if (cmd == "FLICK" && mode == kHostPlay && udp.hasPeer &&
                   fbnet::sameAddr(from, udp.peer)) {
          lastPeerPacket = nowSec();
          int discId; float dx, dz, power;
          if (sscanf(msg.c_str(), "FBVR1 FLICK %d %f %f %f", &discId, &dx, &dz, &power) == 4 &&
              turn == fb::kAi && phase == kAim) {
            for (auto& b : match.bodies)
              if (b.id == discId && b.team == fb::kAi && !b.isBall) {
                float pb, prb; palhetaBonus(guestPalheta, pb, prb);
                fb::flick(b, dx, dz, power, match.material[fb::kAi], pb, prb);
                phase = kMoving;
                turn = fb::kPlayer;  // proximo turno e do anfitriao
                message = "PETELECO DO OUTRO JOGADOR!";
                sound(fbaudio::kFlick, power);
                sendState();
                break;
              }
          }
        } else if (cmd == "RESET" && mode == kHostPlay && udp.hasPeer &&
                   fbnet::sameAddr(from, udp.peer)) {
          lastPeerPacket = nowSec();
          resetMatch("PARTIDA REINICIADA. SUA VEZ (AZUL)");
          sendState();
        } else if (cmd == "PING" && udp.hasPeer && fbnet::sameAddr(from, udp.peer)) {
          lastPeerPacket = nowSec();
        }
      } else if (mode == kGuestSearch) {
        if (cmd == "BEACON") {
          udp.peer = from;
          udp.hasPeer = true;
          char joinBuf[96];
          snprintf(joinBuf, sizeof(joinBuf), "FBVR1 JOIN %d %d %d %d %d %d",
                   prog.equipped, myKit, customPrim, customSec, customPattern,
                   palhetaTier());
          udp.sendPeer(joinBuf);
          mode = kGuestPlay;
          guestConnected = false;
          lastStateRecv = nowSec();
          message = "CONECTANDO AO ANFITRIAO...";
        }
      } else if (mode == kGuestPlay) {
        if (cmd == "STATE" && udp.hasPeer && fbnet::sameAddr(from, udp.peer)) {
          applyState(msg);
        }
      }
    }
  }

  void update(float dt) {
    updateFx(dt);
    pollNet();
    double t = nowSec();
    if (mode == kHostWait && t - lastBeacon > 0.5) {
      udp.broadcast("FBVR1 BEACON");
      lastBeacon = t;
    }
    if (mode == kGuestSearch && t - lastBeacon > 0.5) {
      udp.broadcast("FBVR1 SEARCH");
      lastBeacon = t;
    }
    if (mode == kGuestPlay) {
      // Mantem o host ciente e detecta queda de conexao.
      if (t - lastBeacon > 1.0) { udp.sendPeer("FBVR1 PING"); lastBeacon = t; }
      if (guestConnected && t - lastStateRecv > 4.0) {
        guestConnected = false;
        udp.hasPeer = false;
        mode = kGuestSearch;
        message = "CONEXAO PERDIDA. PROCURANDO DE NOVO";
      } else if (!guestConnected && t - lastStateRecv > 3.0) {
        // Host nao respondeu: volta a procurar (pode ter caido).
        udp.hasPeer = false;
        mode = kGuestSearch;
        message = "PROCURANDO PARTIDA NA REDE";
      }
      // Suaviza posicoes renderizadas em direcao ao estado do host.
      float k = std::min(1.0f, dt * 16.0f);
      for (size_t i = 0; i < match.bodies.size() && i < 32; i++) {
        float dx = match.bodies[i].x - renderX[i];
        float dz = match.bodies[i].z - renderZ[i];
        if (dx * dx + dz * dz > 0.25f) { renderX[i] = match.bodies[i].x; renderZ[i] = match.bodies[i].z; }
        else { renderX[i] += dx * k; renderZ[i] += dz * k; }
      }
      return;
    }
    if (!authoritative() || mode == kHostWait) return;

    // Relogio da partida (host/IA e o dono do tempo; guest recebe no STATE).
    if (mode == kVsAi || mode == kHostPlay) {
      int ev = clock.advance(dt);
      if (ev == 1) {
        phase = kHalfBreak; phaseTimer = fb::Clock::kBreakSeconds;
        fb::stopAll(match); aiming = false;
        message = "FIM DO 1O TEMPO. INTERVALO";
        pulse(-1, 0.6f, 0.25f); sound(fbaudio::kWhistle); sendState();
      } else if (ev == 3) {
        phase = kFullTime; fb::stopAll(match); aiming = false;
        earnCoins(fb::kCoinsComplete, "partida completa");
        if (match.scorePlayer > match.scoreAi) earnCoins(fb::kCoinsWin, "vitoria");
        else if (match.scorePlayer == match.scoreAi) earnCoins(fb::kCoinsDraw, "empate");
        if (match.scoreAi == 0) earnCoins(fb::kCoinsCleanSheet, "sem sofrer gol");
        message = match.scorePlayer > match.scoreAi ? "FIM DE JOGO: AZUL VENCEU!"
                : match.scorePlayer < match.scoreAi ? "FIM DE JOGO: VERMELHO VENCEU"
                                                    : "FIM DE JOGO: EMPATE";
        pulse(-1, 0.9f, 0.4f); sound(fbaudio::kWhistleEnd); sendState();
      }
    }
    if (phase == kHalfBreak) {
      phaseTimer -= dt;
      if (phaseTimer <= 0 && clock.half == 2 && !clock.inBreak) {
        fb::resetPositions(match); syncRender();
        turn = fb::kAi;  // saida do vermelho no 2o tempo
        sound(fbaudio::kWhistle);
        if (mode == kVsAi) { phase = kAiWait; phaseTimer = 0.9f; message = "2O TEMPO: SAIDA DA IA"; }
        else { phase = kAim; message = "2O TEMPO: SAIDA DO VERMELHO"; }
        sendState();
      }
      syncRender();
      if (mode == kHostPlay && t - lastStateSent > 1.0 / 30.0) sendState();
      return;
    }
    if (phase == kFullTime) {
      syncRender();
      if (mode == kHostPlay && t - lastStateSent > 1.0 / 30.0) sendState();
      return;
    }

    if (phase == kMoving) {
      int goal = fb::step(match, dt);
      spawnImpactFx();
      if (goal >= 0) {
        phase = kGoalPause;
        phaseTimer = 1.7f;
        turn = (goal == fb::kPlayer) ? fb::kAi : fb::kPlayer;  // saida de quem sofreu
        if (mode == kVsAi)
          message = goal == fb::kPlayer ? "GOOOL! VOCE MARCOU!" : "GOL DA IA. BOLA NO CENTRO";
        else
          message = goal == fb::kPlayer ? "GOOOL! VOCE MARCOU!" : "GOL DO OUTRO JOGADOR";
        pulse(-1, goal == fb::kPlayer ? 1.0f : 0.55f, goal == fb::kPlayer ? 0.35f : 0.18f);
        sound(goal == fb::kPlayer ? fbaudio::kGoalFor : fbaudio::kGoalAgainst);
        spawnGoalFx(goal);
        if (goal == fb::kPlayer) {
          earnCoins(fb::kCoinsGoal, "gol");
          if (match.scorePlayer >= 3 && !hatTrickAwarded) {
            hatTrickAwarded = true;
            earnCoins(fb::kCoinsHatTrick, "hat-trick");
          }
        }
        sendState();
      } else if (fb::allStopped(match)) {
        fb::stopAll(match);
        if (mode == kVsAi && turn == fb::kAi) {
          phase = kAiWait; phaseTimer = 0.9f; message = "VEZ DA IA...";
        } else {
          // No multiplayer o turno ja foi definido por quem chutou (turn alterna no chute).
          phase = kAim;
          message = turnMessage();
        }
        sendState();
      }
    } else if (phase == kAiWait) {
      phaseTimer -= dt;
      if (phaseTimer <= 0) {
        std::uniform_real_distribution<float> dist(0.0f, 1.0f);
        fb::aiShot(match, [&]() { return dist(rng); });
        phase = kMoving;
        turn = fb::kPlayer;
        message = "A IA DEU O PETELECO!";
        sound(fbaudio::kFlick, 0.6f);
      }
    } else if (phase == kGoalPause) {
      fb::step(match, dt);
      spawnImpactFx();
      phaseTimer -= dt;
      if (phaseTimer <= 0) {
        fb::resetPositions(match);
        syncRender();
        if (mode == kVsAi && turn == fb::kAi) {
          phase = kAiWait; phaseTimer = 0.9f; message = "SAIDA DA IA...";
        } else {
          phase = kAim;
          message = turnMessage();
        }
        sendState();
      }
    }
    syncRender();
    if (mode == kHostPlay && t - lastStateSent > 1.0 / 30.0) sendState();
    if (mode == kHostPlay && udp.hasPeer && t - lastPeerPacket > 8.0) {
      // Guest sumiu: volta a anunciar, mantendo o placar para reconexao.
      udp.hasPeer = false;
      mode = kHostWait;
      message = "OUTRO JOGADOR SAIU. AGUARDANDO RECONEXAO";
    }
  }

  // Chute do jogador local (host/IA ou guest). dir em coords da fisica.
  void localFlick(int discId, float dx, float dz, float power, int hand) {
    pulse(hand, 0.35f + 0.65f * power, 0.05f + 0.09f * power);
    sound(fbaudio::kFlick, power);
    if (mode == kGuestPlay) {
      char buf[128];
      snprintf(buf, sizeof(buf), "FBVR1 FLICK %d %.4f %.4f %.4f", discId, dx, dz, power);
      udp.sendPeer(buf);
      phase = kMoving;  // otimista; o estado do host confirma
      message = "PETELECO!";
      return;
    }
    for (auto& b : match.bodies)
      if (b.id == discId) {
        float pb, prb; palhetaBonus(palhetaTier(), pb, prb);
        fb::flick(b, dx, dz, power, match.material[myTeam()], pb, prb);
        break;
      }
    phase = kMoving;
    turn = (myTeam() == fb::kPlayer) ? fb::kAi : fb::kPlayer;
    char buf[64];
    snprintf(buf, sizeof(buf), "PETELECO! FORCA %d%%", (int)std::lround(power * 100));
    message = buf;
    sendState();
  }

  void requestReset() {
    if (mode == kGuestPlay) {
      udp.sendPeer("FBVR1 RESET");
      message = "PEDIDO DE REINICIO ENVIADO";
    } else if (mode == kVsAi || mode == kHostPlay) {
      resetMatch(mode == kVsAi ? "PARTIDA REINICIADA. SUA VEZ!"
                               : "PARTIDA REINICIADA. SUA VEZ (AZUL)");
      sendState();
    }
  }
};

std::string localIpAddress() {
  ifaddrs* ifs = nullptr;
  std::string result;
  if (getifaddrs(&ifs) == 0) {
    for (ifaddrs* i = ifs; i; i = i->ifa_next) {
      if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET) continue;
      if (i->ifa_flags & IFF_LOOPBACK) continue;
      char buf[INET_ADDRSTRLEN];
      auto* sin = (sockaddr_in*)i->ifa_addr;
      if (inet_ntop(AF_INET, &sin->sin_addr, buf, sizeof(buf))) {
        result = buf;
        if (std::string(i->ifa_name).find("wlan") != std::string::npos) break;
      }
    }
    freeifaddrs(ifs);
  }
  return result;
}

}  // namespace

namespace {

// ---------- cena ----------
struct MenuButton { const char* label; Mode mode; float y; };
constexpr float kMenuZ = -2.05f;
constexpr float kMenuW = 1.55f, kMenuH = 0.145f;
constexpr int kButtonCount = 8;
const MenuButton kButtons[kButtonCount] = {
    {"JOGAR: CONTRA A IA", kVsAi, 1.82f},
    {"JOGAR: CRIAR SALA (2P)", kHostWait, 1.665f},
    {"JOGAR: ENTRAR NA SALA (2P)", kGuestSearch, 1.51f},
    {"LOJA DE BOTOES E ITENS", kShop, 1.355f},
    {"MEU TIME", kTeamSelect, 1.20f},
    {"GIRO DA MESA", kMenu, 1.045f},               // suave / passos de 45 graus
    {"REALIDADE AUMENTADA", kMenu, 0.89f},         // alterna passthrough (RA)
    {"AJUDA: CONTROLES", kHelp, 0.735f},
};

struct HandInput {
  Ray ray;
  bool triggerDown = false, triggerPressed = false, triggerReleased = false;
  bool gripPressed = false, primaryPressed = false, secondaryPressed = false;
  bool thumbPressed = false;
  float triggerValue = 0;
  float thumbX = 0, thumbY = 0;  // analogico: X gira ao redor da mesa, Y zoom
};

// Layout da tela da loja (painel em kMenuZ, coordenadas de design).
constexpr float kShopTabY = 1.63f;
constexpr float kShopRowY0 = 1.43f, kShopRowStep = 0.132f, kShopRowH = 0.118f;
inline float shopTabX(int c) { return -1.00f + c * 0.40f; }
inline float shopRowY(int i) { return kShopRowY0 - i * kShopRowStep; }
// Cor principal de previa/uso de cada item da loja, por categoria e variante.
inline Color shopItemColor(int category, int variant) {
  static const Color kMat[8] = {
      {0.20f,0.45f,0.95f},{0.55f,0.36f,0.18f},{0.72f,0.45f,0.20f},{0.78f,0.80f,0.84f},
      {0.95f,0.75f,0.18f},{0.88f,0.90f,0.94f},{0.55f,0.90f,0.98f},{0.42f,0.45f,0.50f}};
  static const Color kPalheta[5] = {
      {0.55f,0.36f,0.18f},{0.10f,0.75f,0.70f},{0.16f,0.17f,0.20f},
      {0.95f,0.75f,0.18f},{0.55f,0.62f,0.72f}};
  static const Color kMesa[5] = {
      {0.07f,0.47f,0.20f},{0.10f,0.62f,0.24f},{0.04f,0.38f,0.18f},
      {0.03f,0.22f,0.28f},{0.05f,0.50f,0.28f}};
  static const Color kCaixa[4] = {
      {0.35f,0.38f,0.42f},{0.98f,0.45f,0.35f},{0.80f,0.83f,0.88f},{0.95f,0.75f,0.18f}};
  static const Color kEfeito[4] = {
      {0.95f,0.40f,0.75f},{0.98f,0.80f,0.15f},{0.98f,0.30f,0.25f},{0.20f,0.95f,0.75f}};
  static const Color kArena[3] = {
      {0.05f,0.65f,0.25f},{0.35f,0.20f,0.85f},{0.98f,0.45f,0.15f}};
  auto pick = [](const Color* table, int count, int idx) {
    return table[std::max(0, std::min(count - 1, idx))];
  };
  switch (category) {
    case fb::shop::kButtons: return pick(kMat, 8, variant);
    case fb::shop::kPaddles: return pick(kPalheta, 5, variant);
    case fb::shop::kTables: return pick(kMesa, 5, variant);
    case fb::shop::kBoxes: return pick(kCaixa, 4, variant);
    case fb::shop::kArenas: return pick(kArena, 3, variant);
    default: return pick(kEfeito, 4, variant);
  }
}

struct App {
  Game game;
  Renderer renderer;
  // Modelos 3D CC0 (assets/models/*.mesh, ver CREDITS.md); sem asset,
  // cada arena cai para o visual procedural original.
  ModelMesh modelStadium, modelCity, modelPlanet, modelTrophy;
  float yOffset = 0;  // deslocamento render (espaco LOCAL sem chao)
  int hoverButton = -1;
  orbitcam::ZoomCam zoomCam;             // zoom suave (mola amortecida)
  float zoom = 1.0f;                     // zoom aplicado (espelho p/ mira/render)
  orbitcam::OrbitCam orbit;              // giro ao redor da mesa (vista local)
  Mat4 baseViewProj = matIdentity();     // proj*view do olho, sem zoom/giro
  bool passthroughAvailable = false;     // XR_FB_passthrough presente
  bool mixedReality = false;             // RA: mesa/pecas sobre o ambiente real (passthrough)
  int hoverRow = -1;                     // linha da loja sob o raio
  int hoverTab = -1;                     // aba da loja sob o raio
  int shopTab = fb::shop::kButtons;      // categoria aberta na loja
  std::string pendingBuyId;              // compra armada aguardando confirmacao

  // fisica -> mundo (com virada de 180 graus para o guest ver o time dele perto)
  Vec3 physToWorld(float x, float z, float y) const {
    if (game.isGuest()) { x = -x; z = -z; }
    return {x, y + yOffset, kTableZ + z};
  }
  // raio (coords de design, chao y=0) -> ponto na mesa em coords da fisica
  bool rayToTable(const Ray& ray, float& outX, float& outZ) const {
    if (std::fabs(ray.dir.y) < 1e-6f) return false;
    float t = (kTableY - ray.origin.y) / ray.dir.y;
    if (t < 0) return false;
    float wx = ray.origin.x + ray.dir.x * t;
    float wz = ray.origin.z + ray.dir.z * t;
    // Desfaz giro e zoom em torno do centro da mesa.
    float vx, vz;
    orbitcam::screenToTable(orbit.yaw, zoom, wx, wz - kTableZ, vx, vz);
    if (game.isGuest()) { vx = -vx; vz = -vz; }
    outX = vx; outZ = vz;
    return true;
  }
  int rayMenuButton(const Ray& ray) const {
    if (std::fabs(ray.dir.z) < 1e-6f) return -1;
    float t = (kMenuZ - ray.origin.z) / ray.dir.z;
    if (t < 0) return -1;
    float x = ray.origin.x + ray.dir.x * t;
    float y = ray.origin.y + ray.dir.y * t;
    if (std::fabs(x) > kMenuW * 0.5f) return -1;
    for (int i = 0; i < kButtonCount; i++)
      if (std::fabs(y - kButtons[i].y) <= kMenuH * 0.5f) return i;
    return -1;
  }

  // Matriz da mesa: zoom + giro em torno do centro (so a mesa gira;
  // sala, placar, menu e loja ficam na frente do jogador).
  Mat4 tableMatrix() const {
    Vec3 center{0, yOffset + kTableY, kTableZ};
    Mat4 toC = matIdentity(), fromC = matIdentity();
    toC.m[12] = center.x; toC.m[13] = center.y; toC.m[14] = center.z;
    fromC.m[12] = -center.x; fromC.m[13] = -center.y; fromC.m[14] = -center.z;
    Mat4 rotScale = matCompose({0, 0, 0}, orbit.yaw, {zoom, zoom, zoom});
    return matMul(matMul(toC, rotScale), fromC);
  }
  // Paineis/HUD fixos na frente: sem zoom nem giro, nunca tapam a mesa
  // nem sobrepoem texto em qualquer vista.
  Mat4 panelMatrix() const { return matIdentity(); }
  // Texto que encolhe para caber na largura maxima (sem estourar o painel).
  void fitText(Renderer& r, const std::string& str, Vec3 center, float maxW,
               float charH, Color col) const {
    float w = (float)str.size() * charH * 0.8f;
    if (w > maxW && w > 0) charH *= maxW / w;
    r.text(str, center, charH, col);
  }
  // Ponto da mesa (coords de desenho) -> onde ele aparece com giro/zoom.
  Vec3 tablePointToScreen(Vec3 q) const {
    float sx, sz;
    orbitcam::tableToScreen(orbit.yaw, zoom, q.x, q.z - kTableZ, sx, sz);
    return {sx, kTableY + yOffset + (q.y - (kTableY + yOffset)) * zoom,
            kTableZ + sz};
  }

  void handleInput(const HandInput hands[2], float dt) {
    hoverButton = -1; hoverRow = -1; hoverTab = -1;
    // Analogico de qualquer controle: cima/baixo = zoom, esquerda/direita
    // = girar ao redor da mesa sem sair do lugar. Clique volta a vista
    // original (zoom e giro). Durante a puxada o giro congela.
    float orbitAxis = 0, zoomAxis = 0;
    for (int h = 0; h < 2; h++) {
      if (std::fabs(hands[h].thumbY) > std::fabs(zoomAxis))
        zoomAxis = hands[h].thumbY;
      if (std::fabs(hands[h].thumbX) > std::fabs(orbitAxis))
        orbitAxis = hands[h].thumbX;
      if (hands[h].thumbPressed) {
        zoomCam.reset();
        orbit.reset();
        game.message = "VISTA ORIGINAL";
      }
    }
    orbit.update(orbitAxis, dt, game.aiming);
    zoomCam.update(zoomAxis, dt, game.aiming, fb::kZoomMin, fb::kZoomMax);
    zoom = zoomCam.value;
    for (int h = 0; h < 2; h++) {
      const HandInput& in = hands[h];
      if (!in.ray.valid) continue;
      if (game.mode == kMenu) {
        int b = rayMenuButton(in.ray);
        if (b >= 0) {
          hoverButton = b;
          if (in.triggerPressed) {
            game.pulse(h, 0.5f, 0.05f);
            game.sound(fbaudio::kClick);
            if (b == kButtonCount - 3) {  // giro suave / passos de 45 graus
              orbit.snap = !orbit.snap;
              game.message = orbit.snap ? "GIRO DA MESA: PASSOS DE 45 GRAUS"
                                        : "GIRO DA MESA: SUAVE";
              return;
            }
            if (b == kButtonCount - 2) {  // alterna VR / realidade aumentada
              if (passthroughAvailable) {
                mixedReality = !mixedReality;
                game.message = mixedReality ? "REALIDADE AUMENTADA LIGADA: MESA NO SEU AMBIENTE" : "MODO VR COMPLETO";
              } else {
                game.message = "REALIDADE AUMENTADA NAO SUPORTADA NESTE HEADSET";
                game.pulse(h, 0.25f, 0.08f);
              }
              return;
            }
            game.localIp = localIpAddress();
            game.startMode(kButtons[b].mode);
            return;
          }
        }
        continue;
      }
      if (game.mode == kHelp) {
        if (in.secondaryPressed || in.triggerPressed) game.startMode(kMenu);
        continue;
      }
      if (game.mode == kShop) {
        // B/Y: cancela a compra armada; sem compra armada, volta ao menu.
        if (in.secondaryPressed) {
          if (!pendingBuyId.empty()) {
            pendingBuyId.clear();
            game.message = "COMPRA CANCELADA";
            game.pulse(h, 0.3f, 0.05f);
          } else {
            game.startMode(kMenu);
          }
          return;
        }
        float t = std::fabs(in.ray.dir.z) > 1e-6f ? (kMenuZ - in.ray.origin.z) / in.ray.dir.z : -1;
        if (t > 0) {
          float x = in.ray.origin.x + in.ray.dir.x * t;
          float y = in.ray.origin.y + in.ray.dir.y * t;
          // Abas de categoria
          for (int c = 0; c < fb::shop::kCategoryCount; c++) {
            if (std::fabs(x - shopTabX(c)) <= 0.19f && std::fabs(y - kShopTabY) <= 0.065f) {
              hoverTab = c;
              if (in.triggerPressed && c != shopTab) {
                shopTab = c;
                pendingBuyId.clear();
                game.message = std::string("LOJA: ") + fb::shop::categoryName(c);
                game.pulse(h, 0.4f, 0.04f);
              }
            }
          }
          // Itens da categoria aberta
          std::vector<const fb::shop::Item*> items = fb::shop::itemsInCategory(shopTab);
          if (std::fabs(x) < 1.15f) {
            for (int i = 0; i < (int)items.size(); i++) {
              if (std::fabs(y - shopRowY(i)) > kShopRowH * 0.5f) continue;
              hoverRow = i;
              if (!in.triggerPressed) continue;
              const fb::shop::Item& item = *items[i];
              fb::shop::Wallet& wallet = game.wallet;
              if (wallet.isEquipped(item.id)) {
                pendingBuyId.clear();
                game.message = "JA EQUIPADO: " + item.name;
                game.pulse(h, 0.3f, 0.04f);
              } else if (wallet.owns(item.id)) {
                pendingBuyId.clear();
                wallet.equip(item.id);
                if (item.category == fb::shop::kButtons)
                  game.prog.equipped = item.variant;
                game.syncProgFromWallet();
                game.saveProg();
                game.message = "EQUIPADO: " + item.name;
                game.pulse(h, 0.5f, 0.05f);
              } else if (!wallet.prerequisiteMet(item)) {
                pendingBuyId.clear();
                game.message = "DESBLOQUEIE O MATERIAL ANTERIOR PRIMEIRO";
                game.pulse(h, 0.25f, 0.08f);
              } else if (!wallet.canAfford(item)) {
                pendingBuyId.clear();
                char buf[96];
                snprintf(buf, sizeof(buf), "SALDO INSUFICIENTE: FALTAM %d MOEDAS",
                         item.price - wallet.coins);
                game.message = buf;
                game.pulse(h, 0.25f, 0.08f);
                game.sound(fbaudio::kError);
              } else if (pendingBuyId != item.id) {
                // Primeiro clique arma a confirmacao (nada e cobrado ainda).
                pendingBuyId = item.id;
                char buf[128];
                snprintf(buf, sizeof(buf), "CONFIRMAR COMPRA? %s POR %d MOEDAS",
                         item.name.c_str(), item.price);
                game.message = buf;
                game.pulse(h, 0.45f, 0.05f);
              } else {
                // Segundo clique no mesmo item confirma a compra.
                pendingBuyId.clear();
                fb::shop::BuyResult result = wallet.buy(item.id);
                if (result == fb::shop::kBought) {
                  wallet.equip(item.id);
                  if (item.category == fb::shop::kButtons) {
                    game.prog.unlocked = std::max(game.prog.unlocked, item.variant);
                    game.prog.equipped = item.variant;
                  }
                  game.syncProgFromWallet();
                  game.saveProg();
                  game.message = "COMPRADO E EQUIPADO: " + item.name;
                  game.pulse(h, 0.9f, 0.18f);
                  game.sound(fbaudio::kBuy);
                } else if (result == fb::shop::kInsufficientCoins) {
                  game.message = "SALDO INSUFICIENTE. JOGUE PARA GANHAR MOEDAS";
                  game.pulse(h, 0.25f, 0.08f);
                } else {
                  game.message = "NAO FOI POSSIVEL COMPRAR AGORA";
                  game.pulse(h, 0.25f, 0.08f);
                }
              }
            }
          }
        }
        continue;
      }
      if (game.mode == kTeamSelect) {
        if (in.secondaryPressed) { game.startMode(kMenu); return; }
        float t = std::fabs(in.ray.dir.z) > 1e-6f ? (kMenuZ - in.ray.origin.z) / in.ray.dir.z : -1;
        if (t > 0 && in.triggerPressed) {
          float x = in.ray.origin.x + in.ray.dir.x * t;
          float y = in.ray.origin.y + in.ray.dir.y * t;
          auto hit = [&](float cx, float cy, float w, float h) {
            return std::fabs(x - cx) <= w / 2 && std::fabs(y - cy) <= h / 2;
          };
          // Grade de times genericos (4 x 3)
          for (int i = 0; i < fb::kKitCount; i++) {
            float cx = -0.72f + (i % 4) * 0.48f;
            float cy = 1.52f - (i / 4) * 0.20f;
            if (hit(cx, cy, 0.44f, 0.17f)) {
              game.myKit = i;
              game.saveProg();
              game.message = std::string("TIME: ") + fb::kKits[i].name;
              game.pulse(h, 0.5f, 0.05f);
            }
          }
          // Editor: cores e padrao (cicla ao tocar)
          if (hit(-0.62f, 0.82f, 0.55f, 0.15f)) {
            game.customPrim = (game.customPrim + 1) % fb::kPaletteCount;
            game.myKit = -1; game.saveProg(); game.pulse(h, 0.4f, 0.04f);
          }
          if (hit(0.0f, 0.82f, 0.55f, 0.15f)) {
            game.customSec = (game.customSec + 1) % fb::kPaletteCount;
            game.myKit = -1; game.saveProg(); game.pulse(h, 0.4f, 0.04f);
          }
          if (hit(0.62f, 0.82f, 0.55f, 0.15f)) {
            game.customPattern = (game.customPattern + 1) % 4;
            game.myKit = -1; game.saveProg(); game.pulse(h, 0.4f, 0.04f);
          }
          // Teclado de letras A-Z + espaco (2 linhas de 14)
          const char* keys = "ABCDEFGHIJKLMNOPQRSTUVWXYZ ";
          for (int i = 0; i < 27; i++) {
            float cx = -0.845f + (i % 14) * 0.13f;
            float cy = 0.56f - (i / 14) * 0.15f;
            if (hit(cx, cy, 0.12f, 0.13f)) {
              if (game.customName == "MEU TIME") game.customName = "";
              if (game.customName.size() < 14) game.customName += keys[i];
              game.customName = fb::sanitizeTeamName(
                  game.customName.empty() ? " " : game.customName);
              if (game.customName == "MEU TIME" && keys[i] != ' ')
                game.customName = std::string(1, keys[i]);
              game.myKit = -1; game.saveProg(); game.pulse(h, 0.3f, 0.03f);
            }
          }
          if (hit(-0.45f, 0.18f, 0.55f, 0.15f)) {  // apagar letra
            if (!game.customName.empty()) game.customName.pop_back();
            if (game.customName.empty()) game.customName = "MEU TIME";
            game.myKit = -1; game.saveProg(); game.pulse(h, 0.3f, 0.03f);
          }
          if (hit(0.45f, 0.18f, 0.75f, 0.15f)) {  // usar meu time
            game.myKit = -1;
            game.customName = fb::sanitizeTeamName(game.customName);
            game.saveProg();
            game.message = std::string("SEU TIME: ") + game.customName;
            game.pulse(h, 0.8f, 0.15f);
          }
        }
        continue;
      }
      if (in.secondaryPressed) {  // B/Y: voltar ao menu
        game.startMode(kMenu);
        return;
      }
      if (in.primaryPressed) {  // A/X: realidade aumentada sem reiniciar
        if (passthroughAvailable) {
          mixedReality = !mixedReality;
          game.message = mixedReality
              ? "REALIDADE AUMENTADA LIGADA: MESA NO SEU AMBIENTE"
              : "MODO VR COMPLETO";
          game.pulse(h, 0.4f, 0.05f);
        } else {
          game.message = "REALIDADE AUMENTADA NAO SUPORTADA NESTE HEADSET";
          game.pulse(h, 0.25f, 0.08f);
        }
        continue;
      }
      if (in.gripPressed) game.requestReset();
      bool canAim = game.myTurn() && game.phase == kAim &&
                    (game.mode == kVsAi || game.mode == kHostPlay ||
                     (game.mode == kGuestPlay && game.guestConnected));
      float px, pz;
      if (in.triggerPressed && canAim && !game.aiming && rayToTable(in.ray, px, pz)) {
        // Botao proprio mais perto do ponto mirado (raio generoso, como no WebXR).
        float bestD = 0.24f;
        int bestId = -1;
        for (auto& b : game.match.bodies) {
          if (b.team != game.myTeam() || b.isBall) continue;
          float d = std::hypot(b.x - px, b.z - pz);
          if (d < bestD) { bestD = d; bestId = b.id; }
        }
        if (bestId >= 0) {
          game.aiming = true;
          game.aimHand = h;
          game.aimDiscId = bestId;
          game.aimStartX = game.aimCurX = px;
          game.aimStartZ = game.aimCurZ = pz;
          game.pulse(h, 0.3f, 0.03f);
          game.sound(fbaudio::kGrab);
          game.message = "PUXE PARA TRAS E SOLTE O GATILHO!";
        }
      }
      if (game.aiming && game.aimHand == h) {
        if (rayToTable(in.ray, px, pz)) { game.aimCurX = px; game.aimCurZ = pz; }
        if (in.triggerReleased) {
          float dx = game.aimStartX - game.aimCurX;
          float dz = game.aimStartZ - game.aimCurZ;
          float len = std::hypot(dx, dz);
          int discId = game.aimDiscId;
          game.aiming = false;
          if (len < 0.035f) {
            game.pulse(h, 0.2f, 0.03f);
            game.sound(fbaudio::kError);
            game.message = "PUXADA MUITO CURTA. TENTE DE NOVO";
          } else {
            float power = std::min(1.0f, len / 0.42f);
            game.localFlick(discId, dx, dz, power, h);
          }
        }
      }
    }
  }

  // Arenas tematicas originais (entorno modelado por codigo; sem assets,
  // sem escudos/marcas). So visual: nao muda regras nem fisica.
  // Luz coerente por arena (e neutra na RA, sem saber a luz do comodo).
  static Lighting arenaLighting(int arena, bool augmented) {
    Lighting l;
    if (augmented) {  // RA: luz de comodo neutra, refletores desligados
      l.keyDir = {0.30f, 0.90f, 0.35f};
      l.keyColor = {0.82f, 0.80f, 0.76f};
      l.fillColor = {0.22f, 0.23f, 0.26f};
      l.skyColor = {0.34f, 0.36f, 0.40f};
      l.groundColor = {0.22f, 0.20f, 0.17f};
      l.pointColor[0] = l.pointColor[1] = {0.10f, 0.10f, 0.10f};
      return l;
    }
    if (arena == 1) {  // espacial: azul neon, pontos ciano/magenta
      l.keyDir = {-0.40f, 0.80f, 0.30f};
      l.keyColor = {0.55f, 0.70f, 1.0f};
      l.fillDir = {0.60f, 0.25f, -0.40f};
      l.fillColor = {0.35f, 0.15f, 0.45f};
      l.skyColor = {0.10f, 0.14f, 0.30f};
      l.groundColor = {0.05f, 0.05f, 0.12f};
      l.pointPos[0] = {-2.6f, 2.4f, -3.0f}; l.pointColor[0] = {0.20f, 0.75f, 0.85f};
      l.pointPos[1] = {2.6f, 2.4f, -3.0f};  l.pointColor[1] = {0.80f, 0.25f, 0.70f};
    } else if (arena == 2) {  // urbana: fim de tarde quente, poste
      l.keyDir = {0.65f, 0.55f, 0.35f};
      l.keyColor = {1.0f, 0.78f, 0.55f};
      l.fillColor = {0.20f, 0.24f, 0.36f};
      l.skyColor = {0.36f, 0.34f, 0.44f};
      l.groundColor = {0.20f, 0.17f, 0.14f};
      l.pointPos[0] = {2.2f, 2.7f, -2.9f}; l.pointColor[0] = {0.85f, 0.70f, 0.40f};
      l.pointPos[1] = {-2.6f, 2.2f, -3.2f}; l.pointColor[1] = {0.25f, 0.30f, 0.45f};
    } else {  // brasil: estadio noturno, refletores fortes nos cantos
      l.keyDir = {0.35f, 0.85f, 0.40f};
      l.keyColor = {0.80f, 0.78f, 0.72f};
      l.fillColor = {0.18f, 0.24f, 0.40f};
      l.skyColor = {0.22f, 0.27f, 0.42f};
      l.groundColor = {0.08f, 0.18f, 0.10f};
      l.pointPos[0] = {-3.0f, 3.0f, -3.2f}; l.pointColor[0] = {0.65f, 0.62f, 0.50f};
      l.pointPos[1] = {3.0f, 3.0f, -3.2f};  l.pointColor[1] = {0.65f, 0.62f, 0.50f};
    }
    return l;
  }

  template <typename WFn>
  void drawArena(Renderer& r, WFn W, int arena) {
    r.setLighting(arenaLighting(arena, false));
    auto pseudo = [](int i) {  // deterministico, sem estado
      float v = std::sin(i * 127.1f) * 43758.5453f;
      return v - std::floor(v);
    };
    if (arena == 1) {  // ESPACIAL: estrelas, planeta, neon
      r.box(W(0, -0.05f, -1.2f), {8, 0.1f, 8}, {0.03f, 0.03f, 0.08f});
      r.box(W(0, 1.7f, -3.8f), {8, 3.4f, 0.1f}, {0.02f, 0.02f, 0.07f});
      for (int i = 0; i < 140; i++) {
        float x = -3.4f + pseudo(i) * 6.8f;
        float y = 0.25f + pseudo(i + 500) * 2.9f;
        float s = 0.012f + pseudo(i + 900) * 0.02f;
        Color c = i % 5 == 0 ? Color{0.55f, 0.90f, 1.0f}
                  : i % 7 == 0 ? Color{1.0f, 0.85f, 0.55f}
                               : Color{0.92f, 0.94f, 1.0f};
        r.setMaterial(kMatEmissive);
        r.sphereLow(W(x, y, -3.68f), s, c);
        r.setMaterial(kMatDefault);
      }
      // Planeta com anel (modelo CC0) no canto e lua menor
      if (modelPlanet.loaded) {
        r.drawModel(modelPlanet,
                    matCompose(W(-2.35f, 1.85f, -3.55f), 0.4f,
                               {1.15f, 1.15f, 1.15f}),
                    {1, 1, 1}, Material{0.55f, 0.30f, 40.0f, 0.04f, 0.06f, 6.0f});
      } else {
        r.sphere(W(-2.35f, 2.35f, -3.55f), 0.72f, {0.30f, 0.45f, 0.85f});
        r.sphere(W(-2.48f, 2.48f, -3.48f), 0.30f, {0.20f, 0.70f, 0.55f});
        r.ring(W(-2.35f, 2.32f, -3.50f), 1.15f, {0.75f, 0.80f, 0.95f});
      }
      r.sphere(W(2.55f, 2.65f, -3.60f), 0.30f, {0.82f, 0.84f, 0.88f});
      // Moldura neon e pilares de luz (emissivos)
      r.setMaterial(kMatEmissive);
      r.beam(W(-2.6f, 0.02f, -3.2f), W(-2.6f, 2.6f, -3.2f), 0.035f, {0.15f, 0.90f, 0.98f});
      r.beam(W(2.6f, 0.02f, -3.2f), W(2.6f, 2.6f, -3.2f), 0.035f, {0.95f, 0.25f, 0.85f});
      r.beam(W(-2.6f, 2.6f, -3.2f), W(2.6f, 2.6f, -3.2f), 0.03f, {0.45f, 0.35f, 0.98f});
      r.setMaterial(Material{0.95f, 0.03f, 90.0f, 0.22f, 0.0f, 6.0f});  // rocha
      for (int i = 0; i < 8; i++) {  // rochas flutuantes
        float x = -2.9f + pseudo(i + 31) * 5.8f;
        float y = 0.5f + pseudo(i + 77) * 1.9f;
        r.box(W(x, y, -3.35f), {0.14f, 0.10f, 0.10f}, {0.28f, 0.26f, 0.34f},
              pseudo(i + 3) * 3.14f);
      }
      // Grade luminosa no piso
      for (int i = -3; i <= 3; i++)
        r.box(W(i * 0.85f, 0.006f, -1.6f), {0.025f, 0.006f, 3.4f}, {0.08f, 0.35f, 0.55f});
    } else if (arena == 2) {  // URBANA: quadra de rua, muro e grafite generico
      r.setMaterial(Material{0.88f, 0.10f, 140.0f, 0.30f, 0.0f, 6.0f});  // asfalto
      r.box(W(0, -0.05f, -1.2f), {8, 0.1f, 8}, {0.23f, 0.23f, 0.25f});
      r.setMaterial(kMatDefault);
      for (int i = 0; i < 6; i++)  // faixas e rachaduras do asfalto
        r.box(W(-2.5f + i, 0.004f, -0.4f - (i % 3) * 0.7f),
              {0.55f, 0.005f, 0.07f}, i % 2 ? Color{0.85f, 0.80f, 0.35f}
                                            : Color{0.16f, 0.16f, 0.18f});
      if (modelCity.loaded) {
        // Quarteirao urbano CC0 ao fundo (predios, arvores, ruas)
        r.drawModel(modelCity,
                    matCompose(W(0, -0.02f, -6.55f), 0.0f,
                               {3.4f, 3.4f, 3.4f}),
                    {1, 1, 1}, Material{0.80f, 0.12f, 30.0f, 0.05f, 0.0f, 6.0f});
      } else {
      // Muro de tijolos (fileiras desencontradas)
      for (int row = 0; row < 9; row++) {
        float y = 0.18f + row * 0.24f;
        float off = row % 2 ? 0.31f : 0.0f;
        for (int i = 0; i < 11; i++) {
          float tone = 0.85f + pseudo(row * 17 + i) * 0.3f;
          r.box(W(-3.1f + off + i * 0.62f, y, -3.55f), {0.58f, 0.20f, 0.10f},
                {0.52f * tone, 0.30f * tone, 0.24f * tone});
        }
      }
      // Grafite generico original: formas e cores, sem arte copiada
      const Color kGraffiti[5] = {{0.98f,0.35f,0.55f},{0.15f,0.85f,0.85f},
          {0.98f,0.80f,0.15f},{0.55f,0.35f,0.98f},{0.35f,0.95f,0.45f}};
      for (int i = 0; i < 5; i++) {
        float x = -2.2f + i * 1.1f;
        r.disc(W(x, 1.35f + (i % 2) * 0.35f, -3.47f), 0.62f, 0.03f, kGraffiti[i]);
        r.disc(W(x, 1.35f + (i % 2) * 0.35f, -3.45f), 0.40f, 0.03f,
               kGraffiti[(i + 2) % 5]);
        r.box(W(x + 0.25f, 0.95f + (i % 2) * 0.3f, -3.46f),
              {0.55f, 0.14f, 0.03f}, kGraffiti[(i + 1) % 5], 0.5f - i * 0.22f);
      }
      // Predios ao fundo com janelas acesas
      for (int b = 0; b < 5; b++) {
        float bx = -3.0f + b * 1.5f, bh = 1.1f + pseudo(b + 9) * 0.9f;
        r.box(W(bx, 2.35f + bh * 0.5f, -3.75f), {1.25f, bh, 0.1f},
              {0.16f, 0.17f, 0.22f});
        for (int wy = 0; wy < 4; wy++)
          for (int wx = 0; wx < 3; wx++)
            if (pseudo(b * 31 + wy * 7 + wx) > 0.45f)
              r.box(W(bx - 0.38f + wx * 0.38f, 2.55f + wy * 0.34f, -3.68f),
                    {0.16f, 0.20f, 0.03f}, {0.98f, 0.85f, 0.45f});
      }
      }  // fim do fundo urbano procedural
      // Poste de luz da quadra
      r.setMaterial(kMatMetal);
      r.cyl(W(2.75f, 1.35f, -2.9f), {0.07f, 2.7f, 0.07f}, {0.25f, 0.27f, 0.30f});
      r.beam(W(2.75f, 2.68f, -2.9f), W(2.25f, 2.78f, -2.9f), 0.045f,
             {0.25f, 0.27f, 0.30f});
      r.setMaterial(kMatEmissive);
      r.sphere(W(2.18f, 2.74f, -2.9f), 0.16f, {1.0f, 0.92f, 0.65f});
      r.setMaterial(kMatDefault);
    } else {  // BRASIL: estadio generico verde/amarelo/azul, sem escudos
      // Estadio noturno: ceu de fim de tarde em faixas (laranja -> roxo),
      // nuvens translucidas e lua; refletores acesos com feixe e bloom leve
      // (halo aditivo, sem pos-processo p/ manter o frame rate do Quest).
      r.box(W(0, -0.05f, -1.2f), {8, 0.1f, 8}, {0.03f, 0.16f, 0.08f});
      r.box(W(0, 1.15f, -3.90f), {9, 0.7f, 0.1f}, {0.85f, 0.42f, 0.18f});
      r.box(W(0, 1.85f, -3.92f), {9, 0.75f, 0.1f}, {0.45f, 0.25f, 0.45f});
      r.box(W(0, 2.65f, -3.94f), {9, 0.9f, 0.1f}, {0.10f, 0.12f, 0.35f});
      r.alphaSphere(W(-2.55f, 2.75f, -3.80f), {0.30f, 0.30f, 0.10f},
                    {0.95f, 0.93f, 0.85f}, 0.85f);
      for (int i = 0; i < 6; i++)  // nuvens do entardecer
        r.alphaSphere(W(-3.0f + i * 1.2f, 2.30f + (i % 2) * 0.28f, -3.78f),
                      {0.85f, 0.20f, 0.12f},
                      i % 2 ? Color{0.98f, 0.62f, 0.45f}
                            : Color{0.55f, 0.42f, 0.62f},
                      0.45f, false);
      // Torcida low-poly na arquibancada (anel eliptico, ~180 torcedores
      // pulando; versao leve do "instanciado" viavel no Quest).
      {
        const Color kCrowd[6] = {{0.95f,0.80f,0.12f},{0.10f,0.55f,0.25f},
            {0.12f,0.35f,0.85f},{0.95f,0.95f,0.95f},{0.85f,0.25f,0.20f},
            {0.20f,0.75f,0.75f}};
        for (int row = 0; row < 3; row++)
          for (int i = 0; i < 72; i++) {
            float a = i / 72.0f * 6.28318f;
            float x = std::cos(a) * (2.95f + row * 0.30f);
            float z = kTableZ + std::sin(a) * (2.10f + row * 0.26f);
            if (z > 0.30f) continue;  // nao tapa a vista do jogador
            float bob = std::fabs(std::sin(game.fxTime * 3.2f + i * 1.7f +
                                           row)) * 0.035f;
            Color c = kCrowd[(i + row * 2) % 6];
            r.setMaterial(kMatFabric);
            r.box(W(x, 0.82f + row * 0.36f + bob, z), {0.085f, 0.13f, 0.06f}, c);
            r.setMaterial(kMatSkin);
            r.sphereLow(W(x, 0.93f + row * 0.36f + bob, z), 0.055f,
                        {0.85f, 0.65f, 0.50f});
            r.setMaterial(kMatDefault);
          }
      }
      // Refletores nos cantos: torre, halo (bloom leve) e feixe ate a mesa
      for (float sx : {-3.35f, 3.35f})
        for (float sz : {-3.55f, 0.75f}) {
          r.setMaterial(kMatMetal);
          r.cyl(W(sx, 1.45f, sz), {0.07f, 2.9f, 0.07f}, {0.22f, 0.24f, 0.28f});
          r.box(W(sx, 2.98f, sz), {0.55f, 0.30f, 0.08f}, {0.12f, 0.13f, 0.16f});
          r.setMaterial(kMatEmissive);
          for (int lx = 0; lx < 3; lx++)
            r.sphereLow(W(sx - 0.16f + lx * 0.16f, 2.98f, sz + (sz < kTableZ ? 0.06f : -0.06f)),
                        0.085f, {1.0f, 0.96f, 0.82f});
          r.setMaterial(kMatDefault);
          r.alphaSphere(W(sx, 2.98f, sz), {0.85f, 0.55f, 0.30f},
                        {1.0f, 0.92f, 0.65f}, 0.20f);
          r.alphaBeam(W(sx, 2.95f, sz),
                      W(sx * 0.22f, kTableY, kTableZ + (sz - kTableZ) * 0.25f),
                      0.55f, {1.0f, 0.93f, 0.70f}, 0.035f);
        }
      // Chuva leve opcional da arena (fios translucidos, sem gotas na lente)
      for (int i = 0; i < 70; i++) {
        float x = -2.6f + pseudo(i + 2100) * 5.2f;
        float z = -3.2f + pseudo(i + 2200) * 3.6f;
        float y = 2.9f - std::fmod(game.fxTime * 1.9f + pseudo(i + 2300) * 2.9f, 2.9f);
        r.alphaBeam(W(x, y, z), W(x + 0.02f, y - 0.14f, z),
                    0.004f, {0.75f, 0.85f, 1.0f}, 0.28f, false);
      }
      if (modelStadium.loaded) {
        // Estadio CC0 ao redor da mesa: gramado no piso, arquibancadas
        // e refletores do modelo. Base abaixo do piso p/ gramado em y=0.
        r.drawModel(modelStadium,
                    matCompose(W(0, -0.26f, kTableZ), 0.0f,
                               {4.4f, 4.4f, 4.4f}),
                    {1, 1, 1}, Material{0.62f, 0.28f, 36.0f, 0.05f, 0.0f, 6.0f});
      } else {
      // Arquibancada em degraus com torcida (pontos coloridos)
      const Color kTier[4] = {{0.05f,0.55f,0.25f},{0.98f,0.82f,0.12f},
                              {0.08f,0.32f,0.80f},{0.05f,0.65f,0.32f}};
      for (int tier = 0; tier < 4; tier++) {
        float y = 0.42f + tier * 0.34f;
        float z = -3.05f - tier * 0.17f;
        r.box(W(0, y - 0.15f, z), {6.4f, 0.32f, 0.22f}, kTier[tier]);
        for (int i = 0; i < 42; i++) {
          float x = -3.05f + i * 0.148f;
          Color c = kTier[(i + tier) % 4];
          if (i % 6 == 0) c = {0.96f, 0.96f, 0.96f};
          r.sphere(W(x, y + 0.05f + pseudo(tier * 51 + i) * 0.05f, z + 0.10f),
                   0.085f, c);
        }
      }
      // Faixas/bandeiras genericas nas cores (sem simbolos nem marcas)
      for (int i = 0; i < 6; i++) {
        float x = -2.65f + i * 1.06f;
        r.cyl(W(x, 2.05f, -3.45f), {0.035f, 0.85f, 0.035f}, {0.85f, 0.87f, 0.90f});
        r.box(W(x + 0.24f, 2.32f, -3.45f), {0.46f, 0.30f, 0.02f}, kTier[i % 4]);
        r.disc(W(x + 0.24f, 2.32f, -3.43f), 0.16f, 0.02f,
               i % 2 ? Color{0.08f, 0.32f, 0.80f} : Color{0.98f, 0.82f, 0.12f});
      }
      // Refletores do estadio
      for (float sx : {-2.95f, 2.95f}) {
        r.cyl(W(sx, 1.35f, -3.15f), {0.08f, 2.7f, 0.08f}, {0.35f, 0.38f, 0.42f});
        r.box(W(sx, 2.82f, -3.15f), {0.62f, 0.34f, 0.08f}, {0.16f, 0.18f, 0.22f});
        for (int lx = 0; lx < 3; lx++)
          for (int ly = 0; ly < 2; ly++)
            r.sphere(W(sx - 0.18f + lx * 0.18f, 2.74f + ly * 0.16f, -3.09f),
                     0.085f, {1.0f, 0.97f, 0.85f});
      }
      }  // fim do estadio procedural
    }
    // Trofeu CC0 ao lado da mesa em todas as arenas
    if (modelTrophy.loaded)
      r.drawModel(modelTrophy,
                  matCompose(W(2.15f, 0.0f, -2.75f), -0.35f,
                             {0.5f, 0.5f, 0.5f}),
                  {1.05f, 0.98f, 0.82f},
                  Material{0.20f, 1.0f, 500.0f, 0.05f, 0.05f, 4.0f});  // metal polido
  }

  void drawScene(const HandInput hands[2]) {
    Renderer& r = renderer;
    r.beginFrame(baseViewProj);  // sala fixa
    auto W = [&](float x, float y, float z) { return Vec3{x, y + yOffset, z}; };
    // Arena equipada. Na realidade aumentada o entorno virtual (estadio,
    // ceu, chao, torcida, trofeu) some por completo: ficam mesa, pecas,
    // HUD/menu legiveis sobre o ambiente real (passthrough).
    if (!mixedReality) drawArena(r, W, game.arenaTier());
    else r.setLighting(arenaLighting(game.arenaTier(), true));
    r.beginFrame(matMul(baseViewProj, tableMatrix()));  // mesa gira/zoom
    // Mesa maior (tabua oficial ampliada p/ VR). O estilo vem da mesa/campo
    // equipado na loja: madeira, grama, alambrado e linhas mudam de verdade.
    struct TableStyle { Color wood, woodAlt, grassA, grassB, rail, railTop, line; };
    static const TableStyle kTableStyles[5] = {
        // CAMPO CLASSICO
        {{0.34f,0.20f,0.11f},{0.42f,0.27f,0.15f},{0.07f,0.47f,0.20f},{0.05f,0.40f,0.17f},
         {0.16f,0.34f,0.30f},{0.85f,0.88f,0.90f},{0.95f,0.97f,0.98f}},
        // LISTRADO PRO: faixas fortes, alambrado azul
        {{0.30f,0.18f,0.10f},{0.38f,0.24f,0.13f},{0.12f,0.65f,0.26f},{0.03f,0.34f,0.14f},
         {0.10f,0.25f,0.55f},{0.95f,0.97f,0.98f},{0.97f,0.98f,1.0f}},
        // MADEIRA NOBRE: madeira escura, filete dourado
        {{0.24f,0.12f,0.05f},{0.34f,0.18f,0.08f},{0.05f,0.42f,0.19f},{0.04f,0.35f,0.16f},
         {0.20f,0.12f,0.06f},{0.85f,0.65f,0.20f},{0.96f,0.93f,0.85f}},
        // CAMPO NOTURNO: noite azulada, linhas brilhantes
        {{0.07f,0.09f,0.20f},{0.10f,0.13f,0.28f},{0.03f,0.26f,0.30f},{0.02f,0.19f,0.24f},
         {0.05f,0.12f,0.25f},{0.35f,0.95f,0.98f},{0.45f,0.98f,1.0f}},
        // MESA OURO: mesa dourada, grama esmeralda
        {{0.72f,0.52f,0.12f},{0.88f,0.68f,0.18f},{0.05f,0.52f,0.28f},{0.04f,0.42f,0.23f},
         {0.62f,0.45f,0.10f},{0.98f,0.85f,0.25f},{0.98f,0.95f,0.82f}},
    };
    TableStyle ts = kTableStyles[std::max(0, std::min(4, game.tableTier()))];
    // A arena tinge alambrado/linhas (visual; mesa da loja continua valendo).
    if (game.arenaTier() == 0) { ts.railTop = {0.98f, 0.85f, 0.12f}; }
    if (game.arenaTier() == 1) {
      ts.rail = {0.10f, 0.08f, 0.30f}; ts.railTop = {0.20f, 0.95f, 0.98f};
      ts.line = {0.55f, 0.95f, 1.0f};
    }
    if (game.arenaTier() == 2) {
      ts.rail = {0.30f, 0.28f, 0.30f}; ts.railTop = {0.98f, 0.45f, 0.15f};
    }
    const float tableW = fb::Field::kHalfWidth * 2 + 0.42f;
    const float tableL = fb::Field::kHalfLength * 2 + 0.62f;
    int tableTier = std::max(0, std::min(4, game.tableTier()));
    // Madeira com veio procedural (mesa ouro = metal polido; noturna, verniz)
    r.setMaterial(tableTier == 4 ? Material{0.24f, 0.95f, 500.0f, 0.06f, 0.0f, 4.0f}
                  : tableTier == 3 ? Material{0.30f, 0.70f, 26.0f, 0.22f, 0.0f, 2.0f}
                                   : kMatWood);
    r.box(W(0, kTableY - 0.04f, kTableZ), {tableW, 0.08f, tableL}, ts.wood);
    for (int i = 0; i < 14; i++) {  // veios da madeira nas bordas
      float x = -tableW * 0.5f + (i + 0.5f) * tableW / 14.0f;
      float tone = 0.5f + 0.5f * std::fabs(std::sin(i * 2.7f));
      Color vein{ts.wood.r + (ts.woodAlt.r - ts.wood.r) * tone,
                 ts.wood.g + (ts.woodAlt.g - ts.wood.g) * tone,
                 ts.wood.b + (ts.woodAlt.b - ts.wood.b) * tone};
      r.box(W(x, kTableY + 0.001f, kTableZ), {tableW / 14.0f - 0.004f, 0.004f, tableL}, vein);
    }
    // Campo com faixas de grama alternadas; grama sintetica levemente
    // molhada: microtextura procedural + especular dos refletores.
    r.setMaterial(kMatGrassWet);
    for (int i = 0; i < 10; i++) {
      float z0 = -fb::Field::kHalfLength + i * (fb::Field::kHalfLength * 2 / 10.0f);
      Color grass = i % 2 ? ts.grassB : ts.grassA;
      r.box(W(0, kTableY + 0.004f, kTableZ + z0 + fb::Field::kHalfLength / 10.0f),
            {fb::Field::kHalfWidth * 2 + 0.10f, 0.010f, fb::Field::kHalfLength * 2 / 10.0f + 0.002f},
            grass);
    }
    // Gramado sintetico levemente molhado: brilho dos refletores em faixas
    // translucidas + microtextura de fios (pontos deterministicos leves).
    r.alphaBox(W(0, kTableY + 0.0105f, kTableZ),
               {fb::Field::kHalfWidth * 2 + 0.08f, 0.002f,
                fb::Field::kHalfLength * 2 + 0.08f},
               {0.45f, 0.62f, 0.72f}, 0.05f);
    // Reflexo alongado dos refletores no gramado molhado (elipses suaves
    // com gradiente radial, nao retangulos chapados).
    for (float sx : {-0.55f, 0.55f})
      r.glowEllipse(W(sx, kTableY + 0.0115f, kTableZ), 0.42f, 2.30f,
                    {1.0f, 0.93f, 0.70f}, 0.15f);
    r.setMaterial(kMatGrassWet);
    for (int i = 0; i < 40; i++) {  // fios em relevo esparsos (resto e shader)
      float gx = -fb::Field::kHalfWidth +
                 std::fmod(std::sin(i * 127.1f) * 43758.5453f, 1.0f) *
                     fb::Field::kHalfWidth * 2;
      float gz = -fb::Field::kHalfLength +
                 std::fmod(std::sin(i * 311.7f) * 12543.123f, 1.0f) *
                     fb::Field::kHalfLength * 2;
      if (gx < -fb::Field::kHalfWidth) gx += fb::Field::kHalfWidth * 2;
      if (gz < -fb::Field::kHalfLength) gz += fb::Field::kHalfLength * 2;
      r.box(W(gx, kTableY + 0.011f, kTableZ + gz), {0.012f, 0.003f, 0.012f},
            i % 2 ? Color{0.16f, 0.62f, 0.28f} : Color{0.03f, 0.32f, 0.14f});
    }
    r.setMaterial(kMatWood);
    for (float sx : {-tableW * 0.42f, tableW * 0.42f})
      for (float sz : {-tableL * 0.42f, tableL * 0.42f})
        r.box(W(sx, kTableY / 2 - 0.04f, kTableZ + sz), {0.10f, kTableY - 0.08f, 0.10f},
              {ts.wood.r * 0.7f, ts.wood.g * 0.7f, ts.wood.b * 0.7f});
    // Alambrado baixo em volta do campo (metal pintado + filete brilhante)
    r.setMaterial(Material{0.42f, 0.55f, 400.0f, 0.08f, 0.0f, 4.0f});
    for (float sx : {-fb::Field::kHalfWidth - 0.045f, fb::Field::kHalfWidth + 0.045f}) {
      r.box(W(sx, kTableY + 0.035f, kTableZ), {0.02f, 0.07f, fb::Field::kHalfLength * 2 + 0.1f}, ts.rail);
      r.box(W(sx, kTableY + 0.075f, kTableZ), {0.03f, 0.015f, fb::Field::kHalfLength * 2 + 0.1f},
            ts.railTop);
    }
    // Linhas do campo (cor do estilo equipado; traves seguem brancas)
    float lineY = kTableY + 0.011f;
    Color white{0.95f, 0.97f, 0.98f};
    r.setMaterial(kMatPaint);  // tinta das linhas/traves, semi-brilhante
    auto line = [&](float x, float z, float w, float d) {
      r.box(W(x, lineY, kTableZ + z), {w, 0.004f, d}, ts.line);
    };
    line(0, 0, fb::Field::kHalfWidth * 2, 0.022f);
    line(-fb::Field::kHalfWidth, 0, 0.022f, fb::Field::kHalfLength * 2);
    line(fb::Field::kHalfWidth, 0, 0.022f, fb::Field::kHalfLength * 2);
    line(0, -fb::Field::kHalfLength, fb::Field::kHalfWidth * 2, 0.022f);
    line(0, fb::Field::kHalfLength, fb::Field::kHalfWidth * 2, 0.022f);
    r.ring(W(0, lineY, kTableZ), 0.86f, ts.line);
    r.disc(W(0, lineY, kTableZ), 0.05f, 0.006f, ts.line);
    for (float side : {-1.0f, 1.0f}) {
      // Area grande e pequena + marca do penalti
      line(0, side * (fb::Field::kHalfLength - 0.42f), 1.10f, 0.022f);
      line(-0.55f, side * (fb::Field::kHalfLength - 0.21f), 0.022f, 0.42f);
      line(0.55f, side * (fb::Field::kHalfLength - 0.21f), 0.022f, 0.42f);
      line(0, side * (fb::Field::kHalfLength - 0.18f), 0.62f, 0.022f);
      line(-0.31f, side * (fb::Field::kHalfLength - 0.09f), 0.022f, 0.18f);
      line(0.31f, side * (fb::Field::kHalfLength - 0.09f), 0.022f, 0.18f);
      r.disc(W(0, lineY, kTableZ + side * (fb::Field::kHalfLength - 0.30f)), 0.035f, 0.006f, ts.line);
      // Traves, travessao e rede (balanca no gol)
      float gz = kTableZ + side * fb::Field::kHalfLength;
      float shake = 0;
      int sideTeam = side > 0 ? fb::kPlayer : fb::kAi;
      if (game.goalAnim > 0 && game.goalSide == sideTeam)
        shake = std::sin(game.goalAnim * 28.0f) * 0.02f * game.goalAnim;
      float backZ = kTableZ + side * (fb::Field::kHalfLength + fb::Field::kGoalDepth) + shake * side;
      const float goalH = 0.17f;
      for (float sx : {-fb::Field::kGoalHalfWidth, fb::Field::kGoalHalfWidth}) {
        r.cyl(W(sx, kTableY + goalH / 2, gz),
              {fb::Field::kPostRadius * 2, goalH, fb::Field::kPostRadius * 2}, white);
        r.beam(W(sx, kTableY + goalH, gz), W(sx, kTableY + goalH, backZ), 0.012f, {0.78f, 0.84f, 0.90f});
        r.beam(W(sx, kTableY + 0.012f, gz), W(sx, kTableY + 0.012f, backZ), 0.008f, {0.78f, 0.84f, 0.90f});
        r.cyl(W(sx, kTableY + goalH / 2, backZ), {0.02f, goalH, 0.02f}, {0.78f, 0.84f, 0.90f});
        // Grade lateral da rede
        for (int gi = 1; gi < 4; gi++) {
          float t = gi / 4.0f;
          float zz = gz + (backZ - gz) * t;
          r.beam(W(sx, kTableY + 0.01f, zz), W(sx, kTableY + goalH, zz), 0.004f, {0.62f, 0.68f, 0.75f});
        }
      }
      r.box(W(0, kTableY + goalH, gz), {fb::Field::kGoalHalfWidth * 2 + 0.045f, 0.032f, 0.032f}, white);
      // Grade do fundo da rede
      for (int gi = 0; gi <= 8; gi++) {
        float x = -fb::Field::kGoalHalfWidth + gi * (fb::Field::kGoalHalfWidth * 2 / 8.0f);
        r.beam(W(x, kTableY + 0.01f, backZ), W(x, kTableY + goalH, backZ), 0.004f, {0.62f, 0.68f, 0.75f});
      }
      for (int gi = 1; gi < 4; gi++) {
        float y = kTableY + gi * goalH / 4.0f;
        r.beam(W(-fb::Field::kGoalHalfWidth, y, backZ), W(fb::Field::kGoalHalfWidth, y, backZ),
               0.004f, {0.62f, 0.68f, 0.75f});
      }
    }
    // Botoes 11x11, goleiro-bloco e bola-disco
    for (size_t i = 0; i < game.match.bodies.size(); i++) {
      const fb::Body& b = game.match.bodies[i];
      Vec3 p = physToWorld(game.renderX[i], game.renderZ[i], kTableY);
      // Oclusao de contato suave (gradiente radial) + sombra deslocada
      // contra a direcao da luz principal da arena (sem shadow map).
      {
        Vec3 kd = normalize(r.lighting().keyDir);
        float hgt = b.isBall ? 0.020f : 0.055f;
        float ox = -kd.x / std::max(kd.y, 0.25f) * hgt;
        float oz = -kd.z / std::max(kd.y, 0.25f) * hgt;
        if (b.isGk) {
          r.shadow({p.x + ox, p.y + 0.010f, p.z + oz},
                   fb::kGkHalfW * 2.55f, fb::kGkHalfD * 3.4f, 0.50f,
                   game.isGuest() ? 3.14159f : 0.0f);
          r.shadow({p.x + ox * 0.4f, p.y + 0.0105f, p.z + oz * 0.4f},
                   fb::kGkHalfW * 2.15f, fb::kGkHalfD * 2.5f, 0.38f,
                   game.isGuest() ? 3.14159f : 0.0f);
        } else {
          r.shadow({p.x + ox, p.y + 0.010f, p.z + oz}, b.r * 2.85f,
                   b.r * 2.85f, b.isBall ? 0.42f : 0.50f);
          r.shadow({p.x + ox * 0.35f, p.y + 0.0105f, p.z + oz * 0.35f},
                   b.r * 2.15f, b.r * 2.15f, 0.40f);
        }
      }
      // Rastro de movimento no botao/bola rapido (feixe translucido atras)
      {
        float sp = std::hypot(b.vx, b.vz);
        if (sp > 0.55f) {
          Vec3 tail = physToWorld(game.renderX[i] - b.vx / sp * 0.16f,
                                  game.renderZ[i] - b.vz / sp * 0.16f,
                                  kTableY + 0.030f);
          r.alphaBeam({p.x, p.y + 0.030f, p.z}, tail, b.r * 0.9f,
                      b.isBall ? Color{0.98f, 0.85f, 0.25f}
                               : Color{0.85f, 0.90f, 1.0f},
                      std::min(0.30f, sp * 0.10f));
        }
      }
      if (b.isBall) {
        // Disco achatado amarelo com bisel e faixa branca (gira no plano)
        r.setMaterial(kMatPlastic);
        r.disc({p.x, p.y + 0.016f, p.z}, b.r * 2, 0.014f, {0.98f, 0.80f, 0.10f}, b.angle);
        float ca = std::cos(b.angle), sa = std::sin(b.angle);
        r.box({p.x, p.y + 0.024f, p.z}, {b.r * 1.7f, 0.004f, b.r * 0.5f},
              {0.97f, 0.97f, 0.97f}, -b.angle);
        r.disc({p.x + ca * b.r * 0.55f, p.y + 0.025f, p.z - sa * b.r * 0.55f},
               b.r * 0.5f, 0.004f, {0.15f, 0.15f, 0.18f});
        continue;
      }
      auto kit = game.kitForTeam(b.team);
      Color teamCol = kit.prim;
      static const Color kMatCol[8] = {
          {0.13f,0.36f,0.95f},  // plastico: cor do time
          {0.55f,0.36f,0.18f},  // madeira
          {0.72f,0.45f,0.20f},  // bronze
          {0.78f,0.80f,0.84f},  // prata
          {0.95f,0.75f,0.18f},  // ouro
          {0.88f,0.90f,0.94f},  // platina
          {0.55f,0.90f,0.98f},  // diamante
          {0.42f,0.45f,0.50f},  // titanio
      };
      int matIdx = game.match.material[b.team];
      Color matCol = matIdx == 0 ? teamCol : kMatCol[matIdx];
      float mixAmt = matIdx == 0 ? 0.0f : 0.55f;
      Color main{teamCol.r + (matCol.r - teamCol.r) * mixAmt,
                 teamCol.g + (matCol.g - teamCol.g) * mixAmt,
                 teamCol.b + (matCol.b - teamCol.b) * mixAmt};
      Color dark{main.r * 0.55f, main.g * 0.55f, main.b * 0.55f};
      Color trim = b.isGk ? Color{0.98f, 0.80f, 0.12f}
                          : (matIdx == 0 ? kit.sec : matCol);
      float flip = game.isGuest() ? 3.14159f : 0.0f;
      // Material fisico do tier equipado (plastico brilhante -> titanio).
      static const Material kTierMat[8] = {
          kMatPlastic,                                        // plastico
          Material{0.55f, 0.35f, 30.0f, 0.32f, 0.0f, 2.0f},  // madeira
          Material{0.38f, 0.85f, 500.0f, 0.08f, 0.0f, 4.0f}, // bronze
          Material{0.26f, 0.95f, 600.0f, 0.05f, 0.0f, 4.0f}, // prata
          Material{0.22f, 1.00f, 600.0f, 0.05f, 0.03f, 4.0f},// ouro
          Material{0.18f, 1.00f, 700.0f, 0.04f, 0.02f, 4.0f},// platina
          Material{0.10f, 1.00f, 800.0f, 0.10f, 0.14f, 0.0f},// diamante
          Material{0.34f, 0.90f, 650.0f, 0.09f, 0.0f, 4.0f}, // titanio
      };
      Material tierMat = kTierMat[std::max(0, std::min(7, matIdx))];
      // Caixa colecionavel equipada: acabamento/borda nos botoes do seu time.
      int box = b.team == game.myTeam() ? game.boxTier() : 0;
      Color boxCol = shopItemColor(fb::shop::kBoxes, box);
      r.setMaterial(box >= 2 ? kMatMetal : kMatPlastic);
      if (b.isGk) {
        if (box > 0)  // moldura da caixa sob o bloco do goleiro
          r.box({p.x, p.y + 0.012f, p.z},
                {fb::kGkHalfW * 2.14f, 0.010f, fb::kGkHalfD * 2.35f}, boxCol, flip);
        // Goleiro: bloco retangular com faixa e numero
        r.setMaterial(tierMat);
        r.box({p.x, p.y + 0.030f, p.z}, {fb::kGkHalfW * 2, 0.042f, fb::kGkHalfD * 2}, main, flip);
        r.box({p.x, p.y + 0.053f, p.z}, {fb::kGkHalfW * 2.02f, 0.008f, fb::kGkHalfD * 1.2f}, trim, flip);
        r.box({p.x, p.y + 0.030f, p.z}, {fb::kGkHalfW * 0.35f, 0.044f, fb::kGkHalfD * 2.05f}, dark, flip);
        r.textFlat("1", {p.x, p.y + 0.058f, p.z}, 0.045f, {0.10f, 0.10f, 0.12f}, flip);
        {  // goleiro em miniatura sobre o bloco, bracos abertos c/ luvas
          float by = p.y + 0.058f;
          r.setMaterial(kMatFabric);
          r.box({p.x, by + 0.034f, p.z}, {0.062f, 0.046f, 0.034f}, kit.prim);
          r.box({p.x, by + 0.012f, p.z}, {0.050f, 0.014f, 0.030f}, kit.sec);
          for (float lx : {-0.062f, 0.062f}) {
            r.beam({p.x + lx * 0.45f, by + 0.050f, p.z},
                   {p.x + lx * 0.78f, by + 0.040f, p.z}, 0.014f, kit.prim);  // manga
            r.setMaterial(kMatSkin);
            r.beam({p.x + lx * 0.78f, by + 0.040f, p.z},
                   {p.x + lx, by + 0.030f, p.z}, 0.010f, {0.88f, 0.68f, 0.52f});
            r.setMaterial(kMatPlastic);
            r.sphere({p.x + lx, by + 0.028f, p.z}, 0.018f, {0.96f, 0.80f, 0.15f});  // luva
            r.setMaterial(kMatFabric);
          }
          r.setMaterial(kMatSkin);
          r.cyl({p.x, by + 0.058f, p.z}, {0.014f, 0.012f, 0.014f}, {0.88f, 0.68f, 0.52f});
          r.ellipsoid({p.x, by + 0.074f, p.z}, {0.034f, 0.040f, 0.034f}, {0.88f, 0.68f, 0.52f});
          r.setMaterial(kMatHair);
          r.ellipsoid({p.x, by + 0.086f, p.z}, {0.037f, 0.024f, 0.037f}, {0.12f, 0.09f, 0.07f});
        }
      } else {
        if (box == 1) {  // CAIXA BAIRRO: borda colorida grossa
          r.disc({p.x, p.y + 0.011f, p.z}, b.r * 2.22f, 0.010f, boxCol);
          r.disc({p.x, p.y + 0.017f, p.z}, b.r * 2.06f, 0.006f,
                 {0.10f, 0.75f, 0.70f});
        } else if (box == 2) {  // CAIXA ESTADIO: borda prata com rebites
          r.disc({p.x, p.y + 0.011f, p.z}, b.r * 2.24f, 0.011f, boxCol);
          r.ring({p.x, p.y + 0.018f, p.z}, b.r * 2.12f, {0.45f, 0.48f, 0.52f});
          for (int k = 0; k < 8; k++) {
            float a = k * 0.785398f;
            r.sphere({p.x + std::cos(a) * b.r * 1.06f, p.y + 0.020f,
                      p.z + std::sin(a) * b.r * 1.06f},
                     0.011f, {0.92f, 0.94f, 0.97f});
          }
        } else if (box == 3) {  // CAIXA LENDA: borda ouro, aro violeta e gema
          r.disc({p.x, p.y + 0.011f, p.z}, b.r * 2.30f, 0.012f, boxCol);
          r.ring({p.x, p.y + 0.019f, p.z}, b.r * 2.16f, {0.45f, 0.20f, 0.75f});
          for (int k = 0; k < 8; k++) {
            float a = k * 0.785398f + 0.392699f;
            r.sphere({p.x + std::cos(a) * b.r * 1.10f, p.y + 0.021f,
                      p.z + std::sin(a) * b.r * 1.10f},
                     0.012f, {0.98f, 0.85f, 0.20f});
          }
        }
        // Botao tronco-conico de acrilico: base, faixa e numero
        r.setMaterial(tierMat);
        r.button({p.x, p.y + 0.026f, p.z}, b.r * 2, 0.034f, main, b.angle);
        r.disc({p.x, p.y + 0.044f, p.z}, b.r * 1.28f, 0.005f, trim);
        r.disc({p.x, p.y + 0.047f, p.z}, b.r * 1.02f, 0.005f, dark);
        // Padrao do time sobre o botao (faixa/listras/metade, sem marcas)
        if (kit.pattern == fb::kSash) {
          r.box({p.x, p.y + 0.050f, p.z}, {b.r * 1.55f, 0.004f, b.r * 0.42f}, kit.sec, flip + 0.6f);
        } else if (kit.pattern == fb::kStripes) {
          for (float off : {-0.55f, 0.0f, 0.55f})
            r.box({p.x + off * b.r, p.y + 0.050f, p.z}, {b.r * 0.34f, 0.004f, b.r * 1.35f}, kit.sec, flip);
        } else if (kit.pattern == fb::kHalf) {
          r.box({p.x + b.r * 0.42f, p.y + 0.050f, p.z}, {b.r * 0.85f, 0.004f, b.r * 1.45f}, kit.sec, flip);
        }
        char num[4];
        snprintf(num, sizeof(num), "%d", b.number);
        r.textFlat(num, {p.x, p.y + 0.051f, p.z}, b.number >= 10 ? 0.034f : 0.042f,
                   {0.97f, 0.97f, 0.97f}, flip);
        // Jogador em miniatura sobre a base: chuteira, meiao, coxa, calcao,
        // camisa de tecido fosco com manga, antebraco, pescoco, cabeca e
        // cabelo. Proporcoes levemente estilizadas p/ leitura em VR.
        {
          float face = b.team == fb::kPlayer ? 1.0f : -1.0f;
          if (game.isGuest()) face = -face;
          // Inercia visual: tronco/cabeca atrasam contra o movimento do
          // botao (pes ficam na base), bracos balancam com a velocidade e
          // ha um balanco leve parado, dessincronizado por numero/time.
          // So desenho: fisica, rede e regras nao mudam.
          float wvx = game.isGuest() ? -b.vx : b.vx;
          float wvz = game.isGuest() ? -b.vz : b.vz;
          float spd = std::hypot(wvx, wvz);
          float leanK = std::min(1.0f, spd / 1.6f);
          float leanX = spd > 0.01f ? -wvx / spd * 0.020f * leanK : 0.0f;
          float leanZ = spd > 0.01f ? -wvz / spd * 0.020f * leanK : 0.0f;
          float idle = std::sin(game.fxTime * 2.1f + b.number * 1.37f +
                                b.team * 2.9f) * 0.0016f;
          float swing = std::sin(game.fxTime * (4.0f + spd * 5.0f) +
                                 b.number * 1.37f) *
                        std::min(0.016f, spd * 0.010f);
          float by = p.y + 0.052f + idle;
          Color skin{0.88f, 0.68f, 0.52f};
          for (float lx : {-0.015f, 0.015f}) {
            r.setMaterial(kMatPlastic);
            r.box({p.x + lx, by + 0.004f, p.z + face * 0.011f},
                  {0.016f, 0.008f, 0.036f}, {0.08f, 0.08f, 0.10f});  // chuteira
            r.setMaterial(kMatFabric);
            r.box({p.x + lx, by + 0.017f, p.z}, {0.014f, 0.020f, 0.015f},
                  kit.sec);  // meiao
            r.setMaterial(kMatSkin);
            r.box({p.x + lx, by + 0.031f, p.z}, {0.015f, 0.010f, 0.016f},
                  skin);  // coxa
          }
          r.setMaterial(kMatFabric);
          r.box({p.x + leanX * 0.30f, by + 0.042f, p.z + leanZ * 0.30f}, {0.052f, 0.018f, 0.030f},
                kit.sec);  // calcao
          r.box({p.x + leanX * 0.65f, by + 0.070f, p.z + leanZ * 0.65f}, {0.056f, 0.042f, 0.031f},
                kit.prim);  // camisa (tecido fosco)
          r.box({p.x + leanX * 0.85f, by + 0.088f, p.z + leanZ * 0.85f}, {0.060f, 0.010f, 0.033f},
                kit.prim);  // ombros
          for (float lx : {-0.041f, 0.041f}) {
            r.setMaterial(kMatFabric);
            r.beam({p.x + leanX * 0.85f + lx * 0.68f, by + 0.086f,
                    p.z + leanZ * 0.85f},
                   {p.x + leanX * 0.9f + lx * 0.88f, by + 0.068f,
                    p.z + leanZ * 0.9f + face * 0.004f + swing * (lx > 0 ? 1 : -1)},
                   0.015f, kit.prim);  // manga curta
            r.setMaterial(kMatSkin);
            r.beam({p.x + leanX * 0.9f + lx * 0.88f, by + 0.068f,
                    p.z + leanZ * 0.9f + face * 0.004f + swing * (lx > 0 ? 1 : -1)},
                   {p.x + leanX + lx, by + 0.046f,
                    p.z + leanZ + face * 0.009f + swing * 1.6f * (lx > 0 ? 1 : -1)},
                   0.010f, skin);  // antebraco/mao
          }
          r.setMaterial(kMatSkin);
          r.cyl({p.x + leanX, by + 0.094f, p.z + leanZ}, {0.013f, 0.010f, 0.013f}, skin);
          r.ellipsoid({p.x + leanX, by + 0.110f, p.z + leanZ}, {0.033f, 0.040f, 0.033f}, skin);
          r.setMaterial(kMatHair);
          r.ellipsoid({p.x + leanX, by + 0.122f, p.z + leanZ - face * 0.003f},
                      {0.036f, 0.024f, 0.036f}, {0.12f, 0.09f, 0.07f});  // cabelo
        }
        if (box == 3)  // selo/gema da caixa lenda
          r.sphere({p.x + b.r * 0.62f, p.y + 0.052f, p.z - b.r * 0.62f}, 0.016f,
                   {0.75f, 0.35f, 0.98f});
      }
    }
    // Aneis de impacto e particulas (emissivos leves)
    r.setMaterial(kMatEmissive);
    for (auto& ring : game.rings) {
      float t = ring.age / 0.45f;
      Vec3 p = physToWorld(ring.x, ring.z, kTableY + 0.014f);
      float d = 0.08f + t * (0.30f + ring.strength * 0.35f);
      float fade = 1.0f - t;
      r.ring(p, d, {0.55f + 0.45f * fade, 0.75f * fade + 0.2f, 0.25f * fade});
    }
    for (auto& pt : game.particles) {
      Vec3 p = physToWorld(pt.x, pt.z, kTableY + pt.y);
      float s = pt.size * std::min(1.0f, pt.life / 0.25f);
      r.box(p, {s, s, s}, pt.color, pt.life * 7.0f);
    }
    // Mira: anel no botao + palheta equipada atras dele + seta de forca.
    // A palheta muda de cor/tamanho por tier (classica a titanio).
    if (game.aiming) {
      int palTier = game.palhetaTier();
      Color palCol = shopItemColor(fb::shop::kPaddles, palTier);
      for (size_t i = 0; i < game.match.bodies.size(); i++) {
        const fb::Body& b = game.match.bodies[i];
        if (b.id != game.aimDiscId) continue;
        Vec3 p = physToWorld(game.renderX[i], game.renderZ[i], kTableY + 0.012f);
        r.setMaterial(kMatEmissive);
        r.ring(p, b.r * 2.7f, palTier == 0 ? Color{0.98f, 0.85f, 0.15f} : palCol);
        float dx = game.aimStartX - game.aimCurX;
        float dz = game.aimStartZ - game.aimCurZ;
        float len = std::hypot(dx, dz);
        if (len > 0.01f) {
          float power = std::min(1.0f, len / 0.42f);
          float arrowLen = 0.16f + power * 0.62f;
          float tipX = b.x + dx / len * arrowLen;
          float tipZ = b.z + dz / len * arrowLen;
          Vec3 tip = physToWorld(tipX, tipZ, kTableY + 0.045f);
          Color col{0.2f + power * 0.8f, 0.9f - power * 0.55f, 0.25f};
          r.beam({p.x, kTableY + 0.045f + yOffset, p.z}, tip, 0.018f + power * 0.02f, col);
          r.sphere(tip, 0.05f, col);
          // Palheta: lamina atras do botao, perpendicular a direcao do chute,
          // com cabo; carbono/dourada/titanio ganham filete claro na lamina.
          Vec3 dirW = normalize(Vec3{tip.x - p.x, 0, tip.z - p.z});
          Vec3 back = p - dirW * (b.r + 0.045f + power * 0.05f);
          float rotY = std::atan2(-dirW.x, -dirW.z);
          float bladeW = 0.13f + palTier * 0.012f;
          r.setMaterial(palTier == 0 ? kMatWood
                        : palTier >= 3 ? kMatMetal : kMatPlastic);
          r.box({back.x, kTableY + 0.030f + yOffset, back.z},
                {bladeW, 0.016f + palTier * 0.002f, 0.030f}, palCol, rotY);
          if (palTier >= 2)
            r.box({back.x, kTableY + 0.042f + yOffset, back.z},
                  {bladeW * 0.92f, 0.006f, 0.010f},
                  palTier >= 3 ? Color{0.98f, 0.90f, 0.45f}
                               : Color{0.75f, 0.80f, 0.85f},
                  rotY);
          Vec3 grip = back - dirW * 0.055f;
          r.box({grip.x, kTableY + 0.026f + yOffset, grip.z},
                {0.035f, 0.020f, 0.085f},
                {palCol.r * 0.55f, palCol.g * 0.55f, palCol.b * 0.55f}, rotY);
        }
      }
    }
    r.beginFrame(matMul(baseViewProj, panelMatrix()));  // paineis na frente
    r.setMaterial(kMatMatte);  // painel fosco: sem brilho lavando o texto
    // HUD limpa no alto, fixa (fora do menu/ajuda, que tem painel proprio).
    if (game.mode != kMenu && game.mode != kHelp) {
    r.alphaBox(W(0, 2.04f, -3.33f), {2.55f, 0.68f, 0.02f},
               {0.25f, 0.75f, 0.85f}, 0.14f);  // bloom leve do placar
    r.box(W(0, 2.04f, -3.30f), {2.30f, 0.52f, 0.04f}, {0.04f, 0.08f, 0.13f});
    r.text("FUTEBOL DE BOTAO VR", W(-0.62f, 2.20f, -3.27f), 0.075f, {0.18f, 0.83f, 0.75f});
    {
      char coins[64];
      snprintf(coins, sizeof(coins), "MOEDAS %d", game.prog.coins);
      r.text(coins, W(0.78f, 2.20f, -3.27f), 0.07f, {0.98f, 0.85f, 0.15f});
    }
    char score[64];
    snprintf(score, sizeof(score), "AZUL %d X %d VERM", game.match.scorePlayer, game.match.scoreAi);
    float pulse = 1.0f + 0.35f * game.scorePulse * std::sin(game.scorePulse * 12.0f);
    r.text(score, W(-0.45f, 2.03f, -3.27f), 0.14f * pulse, {0.97f, 0.98f, 1.0f});
    Color clockCol = game.clock.finished ? Color{0.98f, 0.85f, 0.15f}
                     : game.clock.remaining < 30 && !game.clock.inBreak
                         ? Color{0.98f, 0.45f, 0.35f}
                         : Color{0.18f, 0.83f, 0.75f};
    r.text(game.clockText(), W(0.72f, 2.03f, -3.27f), 0.13f, clockCol);
    float msgBounce = game.goalAnim > 0 ? std::fabs(std::sin(game.goalAnim * 9.0f)) * 0.04f * game.goalAnim : 0;
    fitText(r, game.message, W(0, 1.87f + msgBounce, -3.27f), 2.15f,
            0.065f * (1.0f + 0.4f * game.goalAnim), {0.85f, 0.90f, 0.95f});
    if (game.aiming) {
      // Barra de forca da puxada, na HUD (nao tapa a mesa).
      float dx = game.aimStartX - game.aimCurX, dz = game.aimStartZ - game.aimCurZ;
      float power = std::min(1.0f, std::hypot(dx, dz) / 0.42f);
      r.box(W(0, 1.76f, -3.28f), {0.90f, 0.045f, 0.02f}, {0.10f, 0.11f, 0.14f});
      if (power > 0.01f) {
        Color pc{0.25f + power * 0.75f, 0.85f - power * 0.55f, 0.25f};
        r.box(W(-0.45f + 0.45f * power, 1.76f, -3.27f), {0.90f * power, 0.034f, 0.02f}, pc);
      }
      r.text("FORCA", W(-0.62f, 1.76f, -3.27f), 0.05f, {0.70f, 0.76f, 0.84f});
    } else if (game.mode == kHostWait || game.mode == kGuestSearch) {
      std::string info = game.mode == kHostWait
          ? "NO OUTRO QUEST: ENTRAR NA SALA"
          : "O OUTRO QUEST PRECISA CRIAR A SALA";
      if (!game.localIp.empty()) info += "  IP " + game.localIp;
      fitText(r, info, W(0, 1.76f, -3.27f), 2.15f, 0.055f, {0.98f, 0.85f, 0.15f});
    } else if (game.mode != kMenu && game.mode != kHelp) {
      const char* turn = game.myTurn() ? "SUA VEZ" : "VEZ DO ADVERSARIO";
      fitText(r, std::string(turn) + "   ANALOGICO GIRA/ZOOM   B/Y MENU",
              W(0, 1.76f, -3.27f), 2.15f, 0.05f, {0.55f, 0.62f, 0.72f});
    }
    }
    // Menu principal: painel organizado, botoes grandes, destaque ao
    // apontar, estado selecionado/desabilitado visivel.
    if (game.mode == kMenu) {
      r.box(W(0, 1.20f, kMenuZ - 0.03f), {1.85f, 1.56f, 0.03f}, {0.04f, 0.08f, 0.13f});
      r.text("MENU PRINCIPAL", W(0, 1.93f, kMenuZ), 0.085f, {0.97f, 0.98f, 1.0f});
      for (int i = 0; i < kButtonCount; i++) {
        bool hover = hoverButton == i;
        bool disabled = i == kButtonCount - 2 && !passthroughAvailable;
        bool selected = (i == kButtonCount - 3) ||
                        (i == kButtonCount - 2 && mixedReality);
        if (hover && !disabled)  // moldura de destaque
          r.box(W(0, kButtons[i].y, kMenuZ - 0.012f),
                {kMenuW + 0.07f, kMenuH + 0.028f, 0.02f}, {0.98f, 0.85f, 0.15f});
        Color bg = disabled ? Color{0.10f, 0.11f, 0.13f}
                   : hover ? Color{0.10f, 0.50f, 0.45f}
                   : selected ? Color{0.12f, 0.30f, 0.34f}
                              : Color{0.08f, 0.16f, 0.24f};
        r.box(W(0, kButtons[i].y, kMenuZ), {kMenuW, kMenuH, 0.03f}, bg);
        std::string label = kButtons[i].label;
        if (i == kButtonCount - 3)
          label = orbit.snap ? "GIRO DA MESA: [45 GRAUS]" : "GIRO DA MESA: [SUAVE]";
        if (i == kButtonCount - 2)
          label = !passthroughAvailable ? "REALIDADE AUMENTADA: NAO SUPORTADA"
                  : mixedReality ? "REALIDADE AUMENTADA: [LIGADA]"
                                 : "REALIDADE AUMENTADA: [DESLIGADA]";
        Color tc = disabled ? Color{0.45f, 0.48f, 0.52f}
                   : hover ? Color{1.0f, 0.95f, 0.70f}
                           : Color{0.97f, 0.98f, 1.0f};
        fitText(r, label, W(0, kButtons[i].y, kMenuZ + 0.02f), kMenuW - 0.10f,
                0.072f, tc);
      }
      char info[96];
      snprintf(info, sizeof(info), "MOEDAS %d - BOTOES DE %s", game.prog.coins,
               fb::kMaterials[game.prog.equipped].name);
      fitText(r, info, W(0, 0.60f, kMenuZ), 1.75f, 0.058f, {0.98f, 0.85f, 0.15f});
      fitText(r, "GATILHO ESCOLHE - ANALOGICO GIRA A MESA E DA ZOOM",
              W(0, 0.50f, kMenuZ), 1.75f, 0.05f, {0.65f, 0.72f, 0.80f});
    }
    if (game.mode == kHelp) {
      r.box(W(0, 1.25f, kMenuZ - 0.03f), {1.95f, 1.45f, 0.03f}, {0.04f, 0.08f, 0.13f});
      r.text("AJUDA: CONTROLES", W(0, 1.88f, kMenuZ), 0.085f, {0.97f, 0.98f, 1.0f});
      const char* lines[] = {
          "GATILHO: APONTA E ESCOLHE NO MENU",
          "PETELECO: SEGURA O GATILHO NUM BOTAO,",
          "PUXA PARA TRAS E SOLTA",
          "ANALOGICO ESQ/DIR: GIRA AO REDOR DA MESA",
          "ANALOGICO CIMA/BAIXO: ZOOM",
          "CLIQUE NO ANALOGICO: VISTA ORIGINAL",
          "GRIP: REINICIA A PARTIDA",
          "A/X: REALIDADE AUMENTADA (MESA NO",
          "SEU AMBIENTE, SEM REINICIAR) OU NO MENU",
          "B/Y: VOLTA AO MENU",
          "2 JOGADORES: MESMA REDE WI-FI,",
          "UM CRIA A SALA E O OUTRO ENTRA",
          "MODELOS 3D CC0: MINT.GG (CREDITS.MD)",
      };
      for (int i = 0; i < (int)(sizeof(lines) / sizeof(lines[0])); i++)
        fitText(r, lines[i], W(0, 1.74f - i * 0.102f, kMenuZ), 1.80f, 0.054f,
                {0.88f, 0.92f, 0.97f});
      r.text("GATILHO OU B/Y: VOLTAR", W(0, 0.48f, kMenuZ), 0.055f,
             {0.98f, 0.85f, 0.15f});
    }
    if (game.mode == kShop) {
      r.box(W(0, 1.03f, kMenuZ - 0.03f), {2.45f, 1.80f, 0.03f}, {0.04f, 0.08f, 0.13f});
      char title[96];
      snprintf(title, sizeof(title), "LOJA - MOEDAS %d", game.wallet.coins);
      r.text(title, W(0, 1.83f, kMenuZ), 0.095f, {0.98f, 0.85f, 0.15f});
      // Abas de categoria
      for (int c = 0; c < fb::shop::kCategoryCount; c++) {
        Color bg = c == shopTab ? Color{0.10f, 0.50f, 0.45f}
                   : c == hoverTab ? Color{0.12f, 0.32f, 0.38f}
                                   : Color{0.08f, 0.16f, 0.24f};
        r.box(W(shopTabX(c), kShopTabY, kMenuZ), {0.38f, 0.13f, 0.02f}, bg);
        fitText(r, fb::shop::categoryName(c), W(shopTabX(c), kShopTabY, kMenuZ + 0.02f),
                0.34f, 0.055f, {0.97f, 0.98f, 1.0f});
      }
      auto textLeft = [&](const std::string& str, float x, float y, float charH,
                          Color col) {
        float w = (float)str.size() * charH * 0.8f - charH / 5.0f;
        r.text(str, W(x + w * 0.5f, y, kMenuZ + 0.02f), charH, col);
      };
      static const Color kRarityCol[4] = {
          {0.65f,0.72f,0.80f},{0.35f,0.75f,0.98f},{0.75f,0.50f,0.98f},{0.98f,0.85f,0.15f}};
      std::vector<const fb::shop::Item*> items = fb::shop::itemsInCategory(shopTab);
      for (int i = 0; i < (int)items.size(); i++) {
        const fb::shop::Item& item = *items[i];
        float rowY = shopRowY(i);
        bool owned = game.wallet.owns(item.id);
        bool equipped = game.wallet.isEquipped(item.id);
        bool pending = pendingBuyId == item.id;
        bool locked = !owned && !game.wallet.prerequisiteMet(item);
        bool afford = game.wallet.canAfford(item);
        Color bg = pending ? Color{0.45f, 0.32f, 0.08f}
                   : i == hoverRow ? Color{0.10f, 0.45f, 0.42f}
                   : equipped ? Color{0.16f, 0.32f, 0.18f}
                   : owned ? Color{0.10f, 0.20f, 0.32f}
                           : Color{0.08f, 0.16f, 0.24f};
        r.box(W(0, rowY, kMenuZ), {2.30f, kShopRowH, 0.02f}, bg);
        // Previa visual do item
        Color col = shopItemColor(item.category, item.variant);
        if (!owned && !afford && !locked) col = {col.r * 0.55f, col.g * 0.55f, col.b * 0.55f};
        float px = -1.02f;
        r.setMaterial(kMatPlastic);
        if (item.category == fb::shop::kButtons) {
          r.button(W(px, rowY, kMenuZ + 0.05f), 0.105f, 0.035f, col);
        } else if (item.category == fb::shop::kBoxes) {
          r.disc(W(px, rowY, kMenuZ + 0.04f), 0.115f, 0.012f, col);
          r.button(W(px, rowY, kMenuZ + 0.055f), 0.09f, 0.032f, {0.20f, 0.45f, 0.95f});
        } else if (item.category == fb::shop::kPaddles) {
          r.box(W(px, rowY + 0.018f, kMenuZ + 0.04f), {0.17f, 0.040f, 0.025f}, col);
          r.box(W(px, rowY - 0.032f, kMenuZ + 0.04f), {0.045f, 0.065f, 0.025f},
                {col.r * 0.6f, col.g * 0.6f, col.b * 0.6f});
        } else if (item.category == fb::shop::kTables) {
          Color wood = item.variant == 4 ? Color{0.85f, 0.65f, 0.15f}
                       : item.variant == 3 ? Color{0.08f, 0.10f, 0.22f}
                       : item.variant == 2 ? Color{0.28f, 0.14f, 0.06f}
                                           : Color{0.38f, 0.24f, 0.13f};
          r.box(W(px, rowY, kMenuZ + 0.035f), {0.19f, 0.105f, 0.02f}, wood);
          r.box(W(px, rowY, kMenuZ + 0.045f), {0.155f, 0.080f, 0.02f}, col);
          r.box(W(px, rowY, kMenuZ + 0.055f), {0.012f, 0.080f, 0.01f},
                item.variant == 3 ? Color{0.35f, 0.95f, 0.98f} : Color{0.95f, 0.97f, 0.98f});
        } else if (item.category == fb::shop::kArenas) {
          // Previa da arena: fundo tematico + mesa miniatura.
          Color bg2 = item.variant == 0 ? Color{0.04f,0.35f,0.55f}
                      : item.variant == 1 ? Color{0.03f,0.03f,0.16f}
                                          : Color{0.30f,0.22f,0.20f};
          r.box(W(px, rowY, kMenuZ + 0.035f), {0.19f, 0.105f, 0.02f}, bg2);
          r.box(W(px, rowY - 0.018f, kMenuZ + 0.045f), {0.155f, 0.055f, 0.02f}, col);
          r.box(W(px, rowY + 0.032f, kMenuZ + 0.045f), {0.155f, 0.016f, 0.02f},
                item.variant == 0 ? Color{0.98f,0.85f,0.10f}
                : item.variant == 1 ? Color{0.20f,0.95f,0.98f}
                                    : Color{0.98f,0.30f,0.65f});
        } else {  // efeitos: tres esferas nas cores do efeito
          r.sphere(W(px - 0.045f, rowY + 0.015f, kMenuZ + 0.05f), 0.045f, col);
          r.sphere(W(px + 0.005f, rowY - 0.028f, kMenuZ + 0.05f), 0.038f,
                   {0.98f, 0.85f, 0.15f});
          r.sphere(W(px + 0.05f, rowY + 0.022f, kMenuZ + 0.05f), 0.034f,
                   item.variant == 3 ? Color{0.55f, 0.45f, 0.98f}
                                     : Color{0.25f, 0.85f, 0.95f});
        }
        r.setMaterial(kMatMatte);
        textLeft(item.name, -0.88f, rowY + 0.027f, 0.058f,
                 locked ? Color{0.55f, 0.60f, 0.68f} : Color{0.97f, 0.98f, 1.0f});
        std::string sub = std::string(fb::shop::rarityName(item.rarity)) + " - " +
                          item.description;
        textLeft(sub, -0.88f, rowY - 0.033f, 0.042f, kRarityCol[item.rarity]);
        // Estado/preco a direita
        std::string state;
        Color stateCol;
        if (pending) { state = "CONFIRMAR COMPRA?"; stateCol = {0.98f, 0.85f, 0.15f}; }
        else if (equipped) { state = "EQUIPADO"; stateCol = {0.45f, 0.95f, 0.45f}; }
        else if (owned) { state = "POSSUI - EQUIPAR"; stateCol = {0.85f, 0.92f, 0.98f}; }
        else if (locked) { state = "BLOQUEADO"; stateCol = {0.55f, 0.60f, 0.68f}; }
        else {
          char buf[48];
          snprintf(buf, sizeof(buf), "%d MOEDAS", item.price);
          state = buf;
          stateCol = afford ? Color{0.98f, 0.85f, 0.15f} : Color{0.98f, 0.50f, 0.40f};
        }
        r.text(state, W(0.82f, rowY, kMenuZ + 0.02f), pending ? 0.047f : 0.052f, stateCol);
      }
      r.text(game.message, W(0, 0.39f, kMenuZ), 0.05f, {0.98f, 0.85f, 0.15f});
      r.text("GATILHO: COMPRAR (2 CLIQUES CONFIRMA) OU EQUIPAR", W(0, 0.28f, kMenuZ),
             0.044f, {0.65f, 0.72f, 0.80f});
      r.text("B/Y: CANCELAR/VOLTAR - MOEDAS SO JOGANDO, SEM DINHEIRO REAL",
             W(0, 0.19f, kMenuZ), 0.044f, {0.65f, 0.72f, 0.80f});
    }
    if (game.mode == kTeamSelect) {
      r.box(W(0, 1.02f, kMenuZ - 0.03f), {2.15f, 1.95f, 0.03f}, {0.04f, 0.08f, 0.13f});
      r.text("MEU TIME", W(0, 1.90f, kMenuZ), 0.10f, {0.18f, 0.83f, 0.75f});
      for (int i = 0; i < fb::kKitCount; i++) {
        float cx = -0.72f + (i % 4) * 0.48f;
        float cy = 1.52f - (i / 4) * 0.20f;
        Color bg = i == game.myKit ? Color{0.16f, 0.35f, 0.20f} : Color{0.08f, 0.16f, 0.24f};
        r.box(W(cx, cy, kMenuZ), {0.44f, 0.17f, 0.02f}, bg);
        const fb::TeamKit& k = fb::kKits[i];
        r.setMaterial(kMatPlastic);
        r.button(W(cx - 0.14f, cy, kMenuZ + 0.05f), 0.12f, 0.04f,
                 {k.primary.r, k.primary.g, k.primary.b});
        r.disc(W(cx - 0.14f, cy + 0.022f, kMenuZ + 0.05f), 0.075f, 0.006f,
               {k.secondary.r, k.secondary.g, k.secondary.b});
        r.setMaterial(kMatMatte);
        r.text(k.name, W(cx + 0.07f, cy, kMenuZ + 0.02f), 0.042f, {0.97f, 0.98f, 1.0f});
      }
      // Editor do time proprio
      auto kit = game.myResolvedKit();
      r.button(W(-0.88f, 1.02f, kMenuZ + 0.06f), 0.20f, 0.06f, kit.prim);
      r.disc(W(-0.88f, 1.055f, kMenuZ + 0.06f), 0.13f, 0.008f, kit.sec);
      r.text("CRIE O SEU: " + game.customName, W(0.12f, 1.02f, kMenuZ), 0.065f,
             {0.98f, 0.85f, 0.15f});
      const char* patNames[4] = {"LISO", "FAIXA", "LISTRAS", "METADE"};
      struct EdBtn { float x; const char* label; };
      const EdBtn ed[3] = {{-0.62f, "COR 1 >"}, {0.0f, "COR 2 >"}, {0.62f, patNames[game.customPattern]}};
      for (auto& b : ed) {
        r.box(W(b.x, 0.82f, kMenuZ), {0.55f, 0.15f, 0.02f}, {0.08f, 0.16f, 0.24f});
        r.text(b.label, W(b.x, 0.82f, kMenuZ + 0.02f), 0.06f, {0.97f, 0.98f, 1.0f});
      }
      fb::KitColor cp = fb::kPalette[game.customPrim], cs = fb::kPalette[game.customSec];
      r.disc(W(-0.62f, 0.70f, kMenuZ + 0.03f), 0.07f, 0.01f, {cp.r, cp.g, cp.b});
      r.disc(W(0.0f, 0.70f, kMenuZ + 0.03f), 0.07f, 0.01f, {cs.r, cs.g, cs.b});
      const char* keys = "ABCDEFGHIJKLMNOPQRSTUVWXYZ ";
      for (int i = 0; i < 27; i++) {
        float cx = -0.845f + (i % 14) * 0.13f;
        float cy = 0.56f - (i / 14) * 0.15f;
        r.box(W(cx, cy, kMenuZ), {0.12f, 0.13f, 0.02f}, {0.08f, 0.16f, 0.24f});
        r.text(std::string(1, keys[i] == ' ' ? '_' : keys[i]),
               W(cx, cy, kMenuZ + 0.02f), 0.06f, {0.97f, 0.98f, 1.0f});
      }
      r.box(W(-0.45f, 0.18f, kMenuZ), {0.55f, 0.15f, 0.02f}, {0.24f, 0.12f, 0.12f});
      r.text("APAGAR", W(-0.45f, 0.18f, kMenuZ + 0.02f), 0.06f, {0.97f, 0.98f, 1.0f});
      r.box(W(0.45f, 0.18f, kMenuZ), {0.75f, 0.15f, 0.02f}, {0.10f, 0.40f, 0.22f});
      r.text("USAR MEU TIME", W(0.45f, 0.18f, kMenuZ + 0.02f), 0.06f, {0.97f, 0.98f, 1.0f});
      r.text("B/Y: VOLTAR", W(0, 0.02f, kMenuZ), 0.05f, {0.65f, 0.72f, 0.80f});
    }
    // Raios dos controles: na posicao fisica da mao (sem giro/zoom),
    // terminando onde a mesa girada aparece.
    r.beginFrame(baseViewProj);
    r.setMaterial(kMatEmissive);
    for (int h = 0; h < 2; h++) {
      if (!hands[h].ray.valid) continue;
      Vec3 o = hands[h].ray.origin;
      o.y += yOffset;
      Vec3 end = o + hands[h].ray.dir * 3.0f;
      float px, pz;
      if (rayToTable(hands[h].ray, px, pz))
        end = tablePointToScreen(physToWorld(px, pz, kTableY + 0.01f));
      r.beam(o, end, 0.006f, {0.35f, 0.9f, 1.0f});
      r.sphere(end, 0.03f, {0.35f, 0.9f, 1.0f});
    }
  }
};

}  // namespace

namespace {

// ---------- OpenXR ----------
bool xrOk(XrResult r, const char* what) {
  if (XR_SUCCEEDED(r)) return true;
  LOGE("OpenXR %s falhou: %d", what, (int)r);
  return false;
}

Mat4 projectionFromFov(XrFovf fov, float nearZ, float farZ) {
  float tanL = std::tan(fov.angleLeft), tanR = std::tan(fov.angleRight);
  float tanU = std::tan(fov.angleUp), tanD = std::tan(fov.angleDown);
  Mat4 m{};
  m.m[0] = 2.0f / (tanR - tanL);
  m.m[5] = 2.0f / (tanU - tanD);
  m.m[8] = (tanR + tanL) / (tanR - tanL);
  m.m[9] = (tanU + tanD) / (tanU - tanD);
  m.m[10] = -(farZ + nearZ) / (farZ - nearZ);
  m.m[11] = -1.0f;
  m.m[14] = -2.0f * farZ * nearZ / (farZ - nearZ);
  return m;
}

Mat4 viewFromPose(const XrPosef& pose) {
  float x = pose.orientation.x, y = pose.orientation.y, z = pose.orientation.z,
        w = pose.orientation.w;
  // Colunas da rotacao (eixos da camera no mundo)
  Vec3 cx{1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w)};
  Vec3 cy{2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)};
  Vec3 cz{2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)};
  Vec3 t{pose.position.x, pose.position.y, pose.position.z};
  Mat4 m = matIdentity();
  m.m[0] = cx.x; m.m[1] = cy.x; m.m[2] = cz.x;
  m.m[4] = cx.y; m.m[5] = cy.y; m.m[6] = cz.y;
  m.m[8] = cx.z; m.m[9] = cy.z; m.m[10] = cz.z;
  m.m[12] = -dot(cx, t); m.m[13] = -dot(cy, t); m.m[14] = -dot(cz, t);
  return m;
}

Vec3 quatRotate(const XrQuaternionf& q, Vec3 v) {
  Vec3 u{q.x, q.y, q.z};
  Vec3 t = cross(u, v) * 2.0f;
  return v + t * q.w + cross(u, t);
}

struct Swapchain {
  XrSwapchain handle = XR_NULL_HANDLE;
  int32_t width = 0, height = 0;
  std::vector<XrSwapchainImageOpenGLESKHR> images;
  GLuint depthRb = 0;
};

// Saida de audio AAudio (48 kHz estereo float). Falha aqui nao derruba o
// jogo: sem stream, os sons sao apenas descartados.
struct AudioPlayer {
  fbaudio::Mixer mixer;
  AAudioStream* stream = nullptr;
  static aaudio_data_callback_result_t onData(AAudioStream* stream, void* user,
                                              void* data, int32_t frames) {
    auto* self = (AudioPlayer*)user;
    int channels = AAudioStream_getChannelCount(stream);
    int rate = AAudioStream_getSampleRate(stream);
    self->mixer.render((float*)data, frames, channels, rate);
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
  }
  bool start() {
    AAudioStreamBuilder* builder = nullptr;
    if (AAudio_createStreamBuilder(&builder) != AAUDIO_OK || !builder) return false;
    AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_OUTPUT);
    AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    AAudioStreamBuilder_setSharingMode(builder, AAUDIO_SHARING_MODE_SHARED);
    AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_FLOAT);
    AAudioStreamBuilder_setChannelCount(builder, 2);
    AAudioStreamBuilder_setSampleRate(builder, 48000);
    AAudioStreamBuilder_setDataCallback(builder, onData, this);
    aaudio_result_t r = AAudioStreamBuilder_openStream(builder, &stream);
    AAudioStreamBuilder_delete(builder);
    if (r != AAUDIO_OK || !stream) { stream = nullptr; return false; }
    if (AAudioStream_requestStart(stream) != AAUDIO_OK) {
      AAudioStream_close(stream); stream = nullptr; return false;
    }
    return true;
  }
  void stop() {
    if (!stream) return;
    AAudioStream_requestStop(stream);
    AAudioStream_close(stream);
    stream = nullptr;
  }
};

struct XrApp {
  App app;
  AudioPlayer audio;
  XrInstance instance = XR_NULL_HANDLE;
  XrSystemId system = XR_NULL_SYSTEM_ID;
  XrSession session = XR_NULL_HANDLE;
  XrSpace refSpace = XR_NULL_HANDLE;
  XrActionSet actionSet = XR_NULL_HANDLE;
  XrAction aimAction = XR_NULL_HANDLE, triggerAction = XR_NULL_HANDLE,
           squeezeAction = XR_NULL_HANDLE, primaryAction = XR_NULL_HANDLE,
           secondaryAction = XR_NULL_HANDLE, hapticAction = XR_NULL_HANDLE,
           thumbAction = XR_NULL_HANDLE, thumbClickAction = XR_NULL_HANDLE;
  XrPath handPaths[2] = {XR_NULL_PATH, XR_NULL_PATH};
  XrSpace handSpaces[2] = {XR_NULL_HANDLE, XR_NULL_HANDLE};
  Swapchain swapchains[2];
  XrViewConfigurationView viewConfigs[2]{};
  EGLDisplay display = EGL_NO_DISPLAY;
  EGLContext context = EGL_NO_CONTEXT;
  EGLConfig config = nullptr;
  EGLSurface pbuffer = EGL_NO_SURFACE;
  GLuint framebuffer = 0;
  bool sessionRunning = false;
  bool focused = false;
  bool quit = false;
  XrTime lastTime = 0;
  bool prevTrigger[2] = {false, false};
  bool prevGrip[2] = {false, false};
  bool prevPrimary[2] = {false, false};
  bool prevSecondary[2] = {false, false};
  bool prevThumb[2] = {false, false};
  // Passthrough (realidade aumentada)
  XrPassthroughFB passthrough = XR_NULL_HANDLE;
  XrPassthroughLayerFB passthroughLayer = XR_NULL_HANDLE;
  PFN_xrCreatePassthroughFB createPassthrough = nullptr;
  PFN_xrDestroyPassthroughFB destroyPassthrough = nullptr;
  PFN_xrCreatePassthroughLayerFB createPassthroughLayer = nullptr;
  PFN_xrDestroyPassthroughLayerFB destroyPassthroughLayer = nullptr;

  bool initEgl() {
    display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (display == EGL_NO_DISPLAY || !eglInitialize(display, nullptr, nullptr)) return false;
    const EGLint configAttribs[] = {
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
        EGL_DEPTH_SIZE, 24, EGL_NONE};
    EGLint num = 0;
    if (!eglChooseConfig(display, configAttribs, &config, 1, &num) || num == 0) return false;
    const EGLint ctxAttribs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    context = eglCreateContext(display, config, EGL_NO_CONTEXT, ctxAttribs);
    if (context == EGL_NO_CONTEXT) return false;
    if (!eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context)) {
      const EGLint pbAttribs[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
      pbuffer = eglCreatePbufferSurface(display, config, pbAttribs);
      if (pbuffer == EGL_NO_SURFACE ||
          !eglMakeCurrent(display, pbuffer, pbuffer, context))
        return false;
    }
    LOGI("EGL ok: %s", glGetString(GL_VERSION));
    return true;
  }

  bool init(android_app* androidApp) {
    // Loader Android precisa da VM e do contexto da activity.
    PFN_xrInitializeLoaderKHR initLoader = nullptr;
    xrGetInstanceProcAddr(XR_NULL_HANDLE, "xrInitializeLoaderKHR",
                          (PFN_xrVoidFunction*)&initLoader);
    if (initLoader) {
      XrLoaderInitInfoAndroidKHR info{XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR, nullptr,
                                      androidApp->activity->vm,
                                      androidApp->activity->clazz};
      xrOk(initLoader((const XrLoaderInitInfoBaseHeaderKHR*)&info), "xrInitializeLoaderKHR");
    }
    uint32_t extCount = 0;
    xrEnumerateInstanceExtensionProperties(nullptr, 0, &extCount, nullptr);
    std::vector<XrExtensionProperties> exts(extCount, {XR_TYPE_EXTENSION_PROPERTIES});
    xrEnumerateInstanceExtensionProperties(nullptr, extCount, &extCount, exts.data());
    bool hasGles = false, hasLocalFloor = false, hasPassthrough = false;
    for (auto& e : exts) {
      if (std::strcmp(e.extensionName, XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME) == 0) hasGles = true;
      if (std::strcmp(e.extensionName, XR_EXT_LOCAL_FLOOR_EXTENSION_NAME) == 0) hasLocalFloor = true;
      if (std::strcmp(e.extensionName, XR_FB_PASSTHROUGH_EXTENSION_NAME) == 0) hasPassthrough = true;
    }
    if (!hasGles) { LOGE("XR_KHR_opengl_es_enable ausente"); return false; }
    std::vector<const char*> enabled = {XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME};
    if (hasLocalFloor) enabled.push_back(XR_EXT_LOCAL_FLOOR_EXTENSION_NAME);
    if (hasPassthrough) enabled.push_back(XR_FB_PASSTHROUGH_EXTENSION_NAME);

    XrInstanceCreateInfo ici{XR_TYPE_INSTANCE_CREATE_INFO};
    std::strncpy(ici.applicationInfo.applicationName, "Futebol de Botao VR",
                 XR_MAX_APPLICATION_NAME_SIZE - 1);
    ici.applicationInfo.applicationVersion = 1;
    std::strncpy(ici.applicationInfo.engineName, "OpenXR nativo",
                 XR_MAX_ENGINE_NAME_SIZE - 1);
    ici.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
    ici.enabledExtensionCount = (uint32_t)enabled.size();
    ici.enabledExtensionNames = enabled.data();
    if (!xrOk(xrCreateInstance(&ici, &instance), "xrCreateInstance")) return false;

    XrSystemGetInfo sgi{XR_TYPE_SYSTEM_GET_INFO};
    sgi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    if (!xrOk(xrGetSystem(instance, &sgi, &system), "xrGetSystem")) return false;

    PFN_xrGetOpenGLESGraphicsRequirementsKHR getReq = nullptr;
    xrGetInstanceProcAddr(instance, "xrGetOpenGLESGraphicsRequirementsKHR",
                          (PFN_xrVoidFunction*)&getReq);
    if (getReq) {
      XrGraphicsRequirementsOpenGLESKHR req{XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_ES_KHR};
      xrOk(getReq(instance, system, &req), "xrGetOpenGLESGraphicsRequirementsKHR");
    }
    if (!initEgl()) { LOGE("EGL falhou"); return false; }
    if (!app.renderer.init()) { LOGE("Renderer falhou"); return false; }
    AAssetManager* assets = androidApp->activity->assetManager;
    app.modelStadium = app.renderer.loadModel(assets, "models/stadium.mesh");
    app.modelCity = app.renderer.loadModel(assets, "models/city.mesh");
    app.modelPlanet = app.renderer.loadModel(assets, "models/planet.mesh");
    app.modelTrophy = app.renderer.loadModel(assets, "models/trophy.mesh");

    XrGraphicsBindingOpenGLESAndroidKHR binding{XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR,
                                                nullptr, display, config, context};
    XrSessionCreateInfo sci{XR_TYPE_SESSION_CREATE_INFO};
    sci.next = &binding;
    sci.systemId = system;
    if (!xrOk(xrCreateSession(instance, &sci, &session), "xrCreateSession")) return false;

    // Espaco de referencia: chao local (preferido), senao LOCAL com ajuste de altura.
    uint32_t spaceCount = 0;
    xrEnumerateReferenceSpaces(session, 0, &spaceCount, nullptr);
    std::vector<XrReferenceSpaceType> spaces(spaceCount);
    xrEnumerateReferenceSpaces(session, spaceCount, &spaceCount, spaces.data());
    auto hasSpace = [&](XrReferenceSpaceType t) {
      for (auto s : spaces) if (s == t) return true;
      return false;
    };
    XrReferenceSpaceType chosen = XR_REFERENCE_SPACE_TYPE_LOCAL;
    app.yOffset = -1.55f;
    if (hasSpace(XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR)) {
      chosen = XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR;
      app.yOffset = 0;
    } else if (hasSpace(XR_REFERENCE_SPACE_TYPE_STAGE)) {
      chosen = XR_REFERENCE_SPACE_TYPE_STAGE;
      app.yOffset = 0;
    }
    XrReferenceSpaceCreateInfo rsci{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    rsci.referenceSpaceType = chosen;
    rsci.poseInReferenceSpace.orientation.w = 1.0f;
    if (!xrOk(xrCreateReferenceSpace(session, &rsci, &refSpace), "xrCreateReferenceSpace"))
      return false;
    LOGI("Reference space %d, yOffset %.2f", (int)chosen, app.yOffset);

    if (!createActions()) return false;
    if (!createSwapchains()) return false;
    if (hasPassthrough) initPassthrough();
    glGenFramebuffers(1, &framebuffer);
    app.game.localIp = localIpAddress();
    if (!audio.start()) LOGE("Audio indisponivel; seguindo sem som");
    return true;
  }

  void initPassthrough() {
    XrSystemPassthroughPropertiesFB props{XR_TYPE_SYSTEM_PASSTHROUGH_PROPERTIES_FB};
    XrSystemProperties sysProps{XR_TYPE_SYSTEM_PROPERTIES};
    sysProps.next = &props;
    if (!XR_SUCCEEDED(xrGetSystemProperties(instance, system, &sysProps)) ||
        !props.supportsPassthrough) {
      LOGI("Passthrough nao suportado neste headset");
      return;
    }
    xrGetInstanceProcAddr(instance, "xrCreatePassthroughFB",
                          (PFN_xrVoidFunction*)&createPassthrough);
    xrGetInstanceProcAddr(instance, "xrDestroyPassthroughFB",
                          (PFN_xrVoidFunction*)&destroyPassthrough);
    xrGetInstanceProcAddr(instance, "xrCreatePassthroughLayerFB",
                          (PFN_xrVoidFunction*)&createPassthroughLayer);
    xrGetInstanceProcAddr(instance, "xrDestroyPassthroughLayerFB",
                          (PFN_xrVoidFunction*)&destroyPassthroughLayer);
    if (!createPassthrough || !createPassthroughLayer) return;
    XrPassthroughCreateInfoFB ci{XR_TYPE_PASSTHROUGH_CREATE_INFO_FB};
    ci.flags = XR_PASSTHROUGH_IS_RUNNING_AT_CREATION_BIT_FB;
    if (!xrOk(createPassthrough(session, &ci, &passthrough), "xrCreatePassthroughFB")) return;
    XrPassthroughLayerCreateInfoFB li{XR_TYPE_PASSTHROUGH_LAYER_CREATE_INFO_FB};
    li.passthrough = passthrough;
    li.purpose = XR_PASSTHROUGH_LAYER_PURPOSE_RECONSTRUCTION_FB;
    if (!xrOk(createPassthroughLayer(session, &li, &passthroughLayer),
              "xrCreatePassthroughLayerFB"))
      return;
    app.passthroughAvailable = true;
    LOGI("Passthrough disponivel (realidade aumentada)");
  }

  bool createActions() {
    XrActionSetCreateInfo asci{XR_TYPE_ACTION_SET_CREATE_INFO};
    std::strncpy(asci.actionSetName, "gameplay", XR_MAX_ACTION_SET_NAME_SIZE - 1);
    std::strncpy(asci.localizedActionSetName, "Gameplay",
                 XR_MAX_LOCALIZED_ACTION_SET_NAME_SIZE - 1);
    if (!xrOk(xrCreateActionSet(instance, &asci, &actionSet), "xrCreateActionSet")) return false;
    xrStringToPath(instance, "/user/hand/left", &handPaths[0]);
    xrStringToPath(instance, "/user/hand/right", &handPaths[1]);
    auto makeAction = [&](const char* name, XrActionType type, XrAction& out) {
      XrActionCreateInfo aci{XR_TYPE_ACTION_CREATE_INFO};
      std::strncpy(aci.actionName, name, XR_MAX_ACTION_NAME_SIZE - 1);
      std::strncpy(aci.localizedActionName, name, XR_MAX_LOCALIZED_ACTION_NAME_SIZE - 1);
      aci.actionType = type;
      aci.countSubactionPaths = 2;
      aci.subactionPaths = handPaths;
      return xrOk(xrCreateAction(actionSet, &aci, &out), "xrCreateAction");
    };
    if (!makeAction("aim", XR_ACTION_TYPE_POSE_INPUT, aimAction)) return false;
    if (!makeAction("trigger", XR_ACTION_TYPE_FLOAT_INPUT, triggerAction)) return false;
    if (!makeAction("squeeze", XR_ACTION_TYPE_FLOAT_INPUT, squeezeAction)) return false;
    if (!makeAction("primary", XR_ACTION_TYPE_BOOLEAN_INPUT, primaryAction)) return false;
    if (!makeAction("secondary", XR_ACTION_TYPE_BOOLEAN_INPUT, secondaryAction)) return false;
    if (!makeAction("haptic", XR_ACTION_TYPE_VIBRATION_OUTPUT, hapticAction)) return false;
    if (!makeAction("thumbstick", XR_ACTION_TYPE_VECTOR2F_INPUT, thumbAction)) return false;
    if (!makeAction("thumbclick", XR_ACTION_TYPE_BOOLEAN_INPUT, thumbClickAction)) return false;

    XrPath profile;
    xrStringToPath(instance, "/interaction_profiles/oculus/touch_controller", &profile);
    std::vector<XrActionSuggestedBinding> bindings;
    auto bind = [&](XrAction action, const char* path) {
      XrPath p;
      xrStringToPath(instance, path, &p);
      bindings.push_back({action, p});
    };
    bind(aimAction, "/user/hand/left/input/aim/pose");
    bind(aimAction, "/user/hand/right/input/aim/pose");
    bind(triggerAction, "/user/hand/left/input/trigger/value");
    bind(triggerAction, "/user/hand/right/input/trigger/value");
    bind(squeezeAction, "/user/hand/left/input/squeeze/value");
    bind(squeezeAction, "/user/hand/right/input/squeeze/value");
    bind(primaryAction, "/user/hand/left/input/x/click");
    bind(primaryAction, "/user/hand/right/input/a/click");
    bind(secondaryAction, "/user/hand/left/input/y/click");
    bind(secondaryAction, "/user/hand/right/input/b/click");
    bind(hapticAction, "/user/hand/left/output/haptic");
    bind(hapticAction, "/user/hand/right/output/haptic");
    bind(thumbAction, "/user/hand/left/input/thumbstick");
    bind(thumbAction, "/user/hand/right/input/thumbstick");
    bind(thumbClickAction, "/user/hand/left/input/thumbstick/click");
    bind(thumbClickAction, "/user/hand/right/input/thumbstick/click");
    XrInteractionProfileSuggestedBinding sugg{
        XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING, nullptr, profile,
        (uint32_t)bindings.size(), bindings.data()};
    xrOk(xrSuggestInteractionProfileBindings(instance, &sugg), "xrSuggestBindings");

    XrSessionActionSetsAttachInfo attach{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
    attach.countActionSets = 1;
    attach.actionSets = &actionSet;
    if (!xrOk(xrAttachSessionActionSets(session, &attach), "xrAttachSessionActionSets"))
      return false;
    for (int h = 0; h < 2; h++) {
      XrActionSpaceCreateInfo asci2{XR_TYPE_ACTION_SPACE_CREATE_INFO};
      asci2.action = aimAction;
      asci2.subactionPath = handPaths[h];
      asci2.poseInActionSpace.orientation.w = 1.0f;
      if (!xrOk(xrCreateActionSpace(session, &asci2, &handSpaces[h]), "xrCreateActionSpace"))
        return false;
    }
    return true;
  }

  bool createSwapchains() {
    uint32_t viewCount = 0;
    xrEnumerateViewConfigurationViews(instance, system,
                                      XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 0,
                                      &viewCount, nullptr);
    if (viewCount != 2) { LOGE("viewCount=%u", viewCount); return false; }
    for (auto& vc : viewConfigs) vc.type = XR_TYPE_VIEW_CONFIGURATION_VIEW;
    xrEnumerateViewConfigurationViews(instance, system,
                                      XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 2,
                                      &viewCount, viewConfigs);
    uint32_t fmtCount = 0;
    xrEnumerateSwapchainFormats(session, 0, &fmtCount, nullptr);
    std::vector<int64_t> formats(fmtCount);
    xrEnumerateSwapchainFormats(session, fmtCount, &fmtCount, formats.data());
    int64_t chosen = formats.empty() ? GL_RGBA8 : formats[0];
    for (int64_t want : {(int64_t)GL_SRGB8_ALPHA8, (int64_t)GL_RGBA8}) {
      bool found = false;
      for (int64_t f : formats) if (f == want) found = true;
      if (found) { chosen = want; break; }
    }
    app.renderer.setGamma(chosen == GL_SRGB8_ALPHA8 ? 0.4545f : 1.0f);
    LOGI("Swapchain format 0x%llx", (long long)chosen);
    for (int eye = 0; eye < 2; eye++) {
      Swapchain& sc = swapchains[eye];
      sc.width = (int32_t)viewConfigs[eye].recommendedImageRectWidth;
      sc.height = (int32_t)viewConfigs[eye].recommendedImageRectHeight;
      XrSwapchainCreateInfo sci{XR_TYPE_SWAPCHAIN_CREATE_INFO};
      sci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;
      sci.format = chosen;
      sci.sampleCount = 1;
      sci.width = sc.width;
      sci.height = sc.height;
      sci.faceCount = 1;
      sci.arraySize = 1;
      sci.mipCount = 1;
      if (!xrOk(xrCreateSwapchain(session, &sci, &sc.handle), "xrCreateSwapchain"))
        return false;
      uint32_t imgCount = 0;
      xrEnumerateSwapchainImages(sc.handle, 0, &imgCount, nullptr);
      sc.images.assign(imgCount, {XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR});
      xrEnumerateSwapchainImages(
          sc.handle, imgCount, &imgCount,
          (XrSwapchainImageBaseHeader*)sc.images.data());
      glGenRenderbuffers(1, &sc.depthRb);
      glBindRenderbuffer(GL_RENDERBUFFER, sc.depthRb);
      glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, sc.width, sc.height);
      LOGI("Eye %d: %dx%d, %u imagens", eye, sc.width, sc.height, imgCount);
    }
    return true;
  }

  void pollEvents() {
    XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};
    while (xrPollEvent(instance, &event) == XR_SUCCESS) {
      if (event.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
        auto* e = (XrEventDataSessionStateChanged*)&event;
        LOGI("Session state %d", (int)e->state);
        switch (e->state) {
          case XR_SESSION_STATE_READY: {
            XrSessionBeginInfo begin{XR_TYPE_SESSION_BEGIN_INFO};
            begin.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
            if (xrOk(xrBeginSession(session, &begin), "xrBeginSession")) sessionRunning = true;
            break;
          }
          case XR_SESSION_STATE_STOPPING:
            xrEndSession(session);
            sessionRunning = false;
            break;
          case XR_SESSION_STATE_EXITING:
          case XR_SESSION_STATE_LOSS_PENDING:
            quit = true;
            break;
          case XR_SESSION_STATE_FOCUSED:
            focused = true;
            break;
          case XR_SESSION_STATE_VISIBLE:
          case XR_SESSION_STATE_SYNCHRONIZED:
            focused = false;
            break;
          default:
            break;
        }
      }
      event = {XR_TYPE_EVENT_DATA_BUFFER};
    }
  }

  void readHands(XrTime time, HandInput hands[2]) {
    if (focused) {
      XrActiveActionSet active{actionSet, XR_NULL_PATH};
      XrActionsSyncInfo sync{XR_TYPE_ACTIONS_SYNC_INFO};
      sync.countActiveActionSets = 1;
      sync.activeActionSets = &active;
      xrSyncActions(session, &sync);
    }
    for (int h = 0; h < 2; h++) {
      HandInput& in = hands[h];
      XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
      if (XR_SUCCEEDED(xrLocateSpace(handSpaces[h], refSpace, time, &loc)) &&
          (loc.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) &&
          (loc.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT)) {
        in.ray.valid = true;
        in.ray.origin = {loc.pose.position.x, loc.pose.position.y - app.yOffset,
                         loc.pose.position.z};
        in.ray.dir = normalize(quatRotate(loc.pose.orientation, {0, 0, -1}));
      }
      auto floatState = [&](XrAction action) {
        XrActionStateGetInfo info{XR_TYPE_ACTION_STATE_GET_INFO};
        info.action = action;
        info.subactionPath = handPaths[h];
        XrActionStateFloat state{XR_TYPE_ACTION_STATE_FLOAT};
        if (XR_SUCCEEDED(xrGetActionStateFloat(session, &info, &state)) && state.isActive)
          return state.currentState;
        return 0.0f;
      };
      auto boolState = [&](XrAction action) {
        XrActionStateGetInfo info{XR_TYPE_ACTION_STATE_GET_INFO};
        info.action = action;
        info.subactionPath = handPaths[h];
        XrActionStateBoolean state{XR_TYPE_ACTION_STATE_BOOLEAN};
        return XR_SUCCEEDED(xrGetActionStateBoolean(session, &info, &state)) &&
               state.isActive && state.currentState;
      };
      in.triggerValue = floatState(triggerAction);
      bool down = prevTrigger[h] ? in.triggerValue > 0.35f : in.triggerValue > 0.55f;
      in.triggerPressed = down && !prevTrigger[h];
      in.triggerReleased = !down && prevTrigger[h];
      in.triggerDown = down;
      prevTrigger[h] = down;
      bool grip = floatState(squeezeAction) > 0.55f;
      in.gripPressed = grip && !prevGrip[h];
      prevGrip[h] = grip;
      bool prim = boolState(primaryAction);
      in.primaryPressed = prim && !prevPrimary[h];
      prevPrimary[h] = prim;
      bool sec = boolState(secondaryAction);
      in.secondaryPressed = sec && !prevSecondary[h];
      prevSecondary[h] = sec;
      {
        XrActionStateGetInfo info{XR_TYPE_ACTION_STATE_GET_INFO};
        info.action = thumbAction;
        info.subactionPath = handPaths[h];
        XrActionStateVector2f state{XR_TYPE_ACTION_STATE_VECTOR2F};
        if (XR_SUCCEEDED(xrGetActionStateVector2f(session, &info, &state)) && state.isActive) {
          in.thumbX = state.currentState.x;
          in.thumbY = state.currentState.y;
        }
      }
      bool thumb = boolState(thumbClickAction);
      in.thumbPressed = thumb && !prevThumb[h];
      prevThumb[h] = thumb;
    }
  }

  void renderFrame() {
    XrFrameWaitInfo waitInfo{XR_TYPE_FRAME_WAIT_INFO};
    XrFrameState frameState{XR_TYPE_FRAME_STATE};
    if (!xrOk(xrWaitFrame(session, &waitInfo, &frameState), "xrWaitFrame")) return;
    XrFrameBeginInfo beginInfo{XR_TYPE_FRAME_BEGIN_INFO};
    xrBeginFrame(session, &beginInfo);

    float dt = lastTime ? (frameState.predictedDisplayTime - lastTime) / 1e9f : 0.016f;
    lastTime = frameState.predictedDisplayTime;
    dt = std::max(0.001f, std::min(0.05f, dt));

    HandInput hands[2];
    readHands(frameState.predictedDisplayTime, hands);
    app.handleInput(hands, dt);
    app.game.update(dt);
    for (auto& pulse : app.game.pulses) {
      for (int h = 0; h < 2; h++) {
        if (pulse.hand >= 0 && pulse.hand != h) continue;
        XrHapticActionInfo info{XR_TYPE_HAPTIC_ACTION_INFO};
        info.action = hapticAction;
        info.subactionPath = handPaths[h];
        XrHapticVibration vibration{XR_TYPE_HAPTIC_VIBRATION};
        vibration.duration = (XrDuration)(pulse.durationSec * 1e9f);
        vibration.frequency = XR_FREQUENCY_UNSPECIFIED;
        vibration.amplitude = pulse.amplitude;
        xrApplyHapticFeedback(session, &info, (const XrHapticBaseHeader*)&vibration);
      }
    }
    app.game.pulses.clear();
    for (auto& ev : app.game.sounds) audio.mixer.play(ev.kind, ev.strength);
    app.game.sounds.clear();

    XrCompositionLayerProjection layer{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    XrCompositionLayerProjectionView layerViews[2]{};
    XrCompositionLayerPassthroughFB ptLayer{XR_TYPE_COMPOSITION_LAYER_PASSTHROUGH_FB};
    ptLayer.space = refSpace;
    ptLayer.layerHandle = passthroughLayer;
    bool usePassthrough = app.mixedReality && app.passthroughAvailable;
    const XrCompositionLayerBaseHeader* layers[2] = {
        (const XrCompositionLayerBaseHeader*)&ptLayer,
        (const XrCompositionLayerBaseHeader*)&layer};
    bool haveLayer = false;

    if (frameState.shouldRender) {
      XrViewLocateInfo locateInfo{XR_TYPE_VIEW_LOCATE_INFO};
      locateInfo.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
      locateInfo.displayTime = frameState.predictedDisplayTime;
      locateInfo.space = refSpace;
      XrViewState viewState{XR_TYPE_VIEW_STATE};
      uint32_t viewCount = 0;
      XrView views[2]{{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};
      if (XR_SUCCEEDED(xrLocateViews(session, &locateInfo, &viewState, 2, &viewCount,
                                     views)) &&
          viewCount == 2) {
        haveLayer = true;
        layer.space = refSpace;
        layer.viewCount = 2;
        layer.views = layerViews;
        for (int eye = 0; eye < 2; eye++) {
          Swapchain& sc = swapchains[eye];
          uint32_t imgIndex = 0;
          XrSwapchainImageAcquireInfo acq{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
          xrAcquireSwapchainImage(sc.handle, &acq, &imgIndex);
          XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
          wait.timeout = XR_INFINITE_DURATION;
          xrWaitSwapchainImage(sc.handle, &wait);

          glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
          glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                                 sc.images[imgIndex].image, 0);
          glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER,
                                    sc.depthRb);
          glViewport(0, 0, sc.width, sc.height);
          if (usePassthrough) glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
          else glClearColor(0.05f, 0.06f, 0.09f, 1.0f);
          glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

          Mat4 proj = projectionFromFov(views[eye].fov, 0.05f, 50.0f);
          Mat4 view = viewFromPose(views[eye].pose);
          // drawScene aplica zoom/giro so na mesa e zoom nos paineis.
          app.baseViewProj = matMul(proj, view);
          app.renderer.setEyePos({views[eye].pose.position.x,
                                  views[eye].pose.position.y,
                                  views[eye].pose.position.z});
          app.drawScene(hands);

          glBindFramebuffer(GL_FRAMEBUFFER, 0);
          XrSwapchainImageReleaseInfo rel{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
          xrReleaseSwapchainImage(sc.handle, &rel);

          layerViews[eye].type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
          layerViews[eye].pose = views[eye].pose;
          layerViews[eye].fov = views[eye].fov;
          layerViews[eye].subImage.swapchain = sc.handle;
          layerViews[eye].subImage.imageRect.offset = {0, 0};
          layerViews[eye].subImage.imageRect.extent = {sc.width, sc.height};
        }
      }
    }
    XrFrameEndInfo endInfo{XR_TYPE_FRAME_END_INFO};
    endInfo.displayTime = frameState.predictedDisplayTime;
    endInfo.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    endInfo.layerCount = haveLayer ? (usePassthrough ? 2 : 1) : 0;
    endInfo.layers = haveLayer ? (usePassthrough ? layers : &layers[1]) : nullptr;
    xrEndFrame(session, &endInfo);
  }

  void shutdown() {
    audio.stop();
    app.game.udp.close();
    if (passthroughLayer != XR_NULL_HANDLE && destroyPassthroughLayer)
      destroyPassthroughLayer(passthroughLayer);
    if (passthrough != XR_NULL_HANDLE && destroyPassthrough)
      destroyPassthrough(passthrough);
    if (session != XR_NULL_HANDLE) xrDestroySession(session);
    if (instance != XR_NULL_HANDLE) xrDestroyInstance(instance);
  }
};

bool gDestroy = false;
void onAppCmd(android_app* app, int32_t cmd) {
  if (cmd == APP_CMD_DESTROY) gDestroy = true;
  (void)app;
}

}  // namespace

void android_main(android_app* androidApp) {
  androidApp->onAppCmd = onAppCmd;
  ANativeActivity_setWindowFlags(androidApp->activity, AWINDOW_FLAG_KEEP_SCREEN_ON, 0);
  XrApp xr;
  if (androidApp->activity->internalDataPath) {
    xr.app.game.savePath =
        std::string(androidApp->activity->internalDataPath) + "/progressao.txt";
    xr.app.game.loadProg();
  }
  if (!xr.init(androidApp)) {
    LOGE("Falha ao inicializar OpenXR");
    return;
  }
  LOGI("Futebol de Botao VR iniciado");
  while (!gDestroy && !xr.quit) {
    int events = 0;
    android_poll_source* source = nullptr;
    int timeout = xr.sessionRunning ? 0 : 100;
    while (ALooper_pollAll(timeout, nullptr, &events, (void**)&source) >= 0) {
      if (source) source->process(androidApp, source);
      if (gDestroy) break;
      timeout = 0;
    }
    xr.pollEvents();
    if (xr.sessionRunning) xr.renderFrame();
  }
  xr.shutdown();
}
