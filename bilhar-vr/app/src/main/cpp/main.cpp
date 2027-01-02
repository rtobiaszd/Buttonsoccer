// Bilhar VR — sinuca/bilhar OpenXR nativo para Meta Quest (sideload).
// Modos: sinuca brasileira, pool 8-ball, carambola 3 tabelas e treino,
// contra IA ou dois Quest na mesma rede Wi-Fi, sem servidor externo.
// Jogo original inspirado no genero; sem assets/nome/arte de terceiros.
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
#include "bilhar.hpp"
#include "camera.hpp"
#include "shop.hpp"
#include "net.hpp"
#include "render.hpp"

namespace {

constexpr float kTableY = 0.80f;
constexpr float kTableZ = -1.25f;

double nowSec() {
  using namespace std::chrono;
  return duration_cast<duration<double>>(steady_clock::now().time_since_epoch()).count();
}

enum Screen { kMenu, kPlay, kShop, kHelp };
enum Role { kSolo, kVsAi, kHost, kGuest };
enum Phase { kAim, kMoving, kAiWait, kOver };

struct Ray { Vec3 origin; Vec3 dir; bool valid = false; };

struct Game {
  bv::Match match;
  Screen screen = kMenu;
  Role role = kSolo;
  Phase phase = kAim;
  int gameMode = bv::kSinuca;  // tipo escolhido no menu
  std::string message = "ESCOLHA UM MODO";
  // Mira/tacada
  bool aiming = false;
  int aimHand = -1;
  float aimDx = 0, aimDz = 1;       // direcao da tacada (fisica)
  float aimStartX = 0, aimStartZ = 0, aimCurX = 0, aimCurZ = 0;
  float power = 0, spin = 0;
  float aiTimer = 0;
  // Rede
  bvnet::Udp udp;
  double lastBeacon = 0, lastStateSent = 0, lastPeerPacket = 0;
  int stateSeq = 0, lastSeqSeen = -1;
  bool guestConnected = false;
  std::string localIp;
  int guestMaterial = 0;
  // Animacoes
  struct Particle { float x, y, z, vx, vy, vz, life, maxLife, size; Color color; float grav = 1.0f; };
  struct RingFx { float x, z, age, strength; };
  std::vector<Particle> particles;
  std::vector<RingFx> rings;
  float pocketAnim = 0;
  float fxTime = 0;  // relogio visual (talco no ar, plateia)
  float renderX[16], renderZ[16];
  bool renderActive[16];
  std::mt19937 rng{std::random_device{}()};
  // Carteira/loja (moedas, inventario e equipados; futura carteira
  // compartilhada com o futebol de botao). Ver shop.hpp.
  bv::Wallet prog;
  std::string savePath;
  bool matchAwarded = false;

  struct Pulse { int hand; float amplitude; float durationSec; };
  std::vector<Pulse> pulses;
  void pulse(int hand, float amplitude, float durationSec) {
    pulses.push_back({hand, amplitude, durationSec});
  }
  // Som sintetizado (audio.hpp): eventos pendentes para o XrApp tocar.
  struct SoundEvent { bvaudio::Sound kind; float strength; };
  std::vector<SoundEvent> sounds;
  void sound(bvaudio::Sound kind, float strength = 0.5f) {
    sounds.push_back({kind, strength});
  }
  // Respiro entre cliques/baques e controle das bolas ja ouvidas caindo.
  double lastClackAt = 0, lastCushionAt = 0;
  size_t pocketedHeard = 0;

  bool isGuest() const { return role == kGuest; }
  int myTurnIndex() const { return isGuest() ? 1 : 0; }
  bool myTurn() const {
    if (role == kSolo) return true;
    return match.turn == myTurnIndex();
  }

  // Save compativel: 1a linha e o formato antigo (moedas/desbloqueado/
  // taco); linhas seguintes guardam inventario/equipados da loja.
  // Leitura tolerante a saves antigos e a campos desconhecidos.
  void loadProg() {
    if (savePath.empty()) return;
    FILE* f = fopen(savePath.c_str(), "r");
    if (!f) return;
    std::string text;
    char buf[512];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) text.append(buf, n);
    fclose(f);
    if (!text.empty()) prog.deserialize(text);
  }
  void saveProg() {
    if (savePath.empty()) return;
    FILE* f = fopen(savePath.c_str(), "w");
    if (!f) return;
    std::string text = prog.serialize();
    fwrite(text.data(), 1, text.size(), f);
    fclose(f);
  }

  void startMatch(int mode, Role r) {
    gameMode = mode;
    role = r;
    screen = kPlay;
    match.start(mode);
    phase = kAim;
    aiming = false;
    matchAwarded = false;
    guestConnected = (r != kGuest);
    syncRender(true);
    message = r == kGuest ? "PROCURANDO SALA NA REDE..."
              : r == kHost ? "SALA CRIADA. AGUARDANDO O OUTRO QUEST"
                           : "SUA VEZ. MIRE E TAQUE!";
    if (r == kHost || r == kGuest) {
      udp.open();
      lastBeacon = 0;
      lastPeerPacket = nowSec();
    } else {
      udp.close();
    }
  }
  void toMenu() {
    screen = kMenu;
    role = kSolo;
    aiming = false;
    udp.close();
    message = "ESCOLHA UM MODO";
  }
  void syncRender(bool snap = false) {
    for (size_t i = 0; i < match.table.balls.size() && i < 16; i++) {
      auto& b = match.table.balls[i];
      if (snap || !renderActive[i]) { renderX[i] = b.x; renderZ[i] = b.z; }
      renderActive[i] = b.active;
    }
  }

  void awardCoins(int n, const char* why) {
    if (n <= 0) return;
    prog.award(n);
    saveProg();
    (void)why;
  }

  void spawnImpactFx(float x, float z, float strength) {
    rings.push_back({x, z, 0, strength});
    int n = std::min(14, 4 + (int)(strength * 5));
    std::uniform_real_distribution<float> ang(0, 6.283f), spd(0.15f, 0.55f);
    for (int i = 0; i < n; i++) {
      float a = ang(rng), s = spd(rng) * std::min(1.6f, strength);
      particles.push_back({x, kTableY + 0.03f, z, std::cos(a) * s, 0.55f + s,
                           std::sin(a) * s, 0, 0.45f, 0.008f,
                           i % 2 ? Color{0.80f, 0.88f, 1.0f}   // po de giz
                                  : Color{0.98f, 0.90f, 0.55f}});
    }
  }
  // Efeito de encacapar equipado na loja muda as particulas de verdade:
  // 0 confete classico, 1 brilho dourado (flutua), 2 fogos (explosao
  // maior), 3 aurora (verde/violeta, queda lenta).
  void spawnPocketFx(float x, float z) {
    pocketAnim = 1.0f;
    int variant = prog.equippedVariant(bv::kCatFx);
    std::uniform_real_distribution<float> ang(0, 6.283f), spd(0.2f, 0.8f);
    const Color confete[4] = {{0.98f,0.80f,0.15f},{0.15f,0.75f,0.35f},
                              {0.20f,0.45f,0.95f},{0.92f,0.25f,0.30f}};
    const Color dourado[4] = {{0.99f,0.85f,0.30f},{1.00f,0.96f,0.75f},
                              {0.95f,0.70f,0.20f},{1.00f,0.90f,0.50f}};
    const Color fogos[4] = {{0.98f,0.40f,0.20f},{0.30f,0.80f,0.98f},
                            {0.98f,0.85f,0.25f},{0.95f,0.35f,0.85f}};
    const Color aurora[4] = {{0.25f,0.95f,0.70f},{0.65f,0.35f,0.98f},
                             {0.30f,0.85f,0.95f},{0.55f,0.98f,0.45f}};
    const Color* cols = confete;
    int count = 36;
    float vyBase = 1.1f, life = 0.9f, size = 0.011f, grav = 1.0f, spread = 1.0f;
    if (variant == 1) { cols = dourado; count = 44; vyBase = 0.7f; life = 1.35f; size = 0.009f; grav = 0.42f; }
    if (variant == 2) { cols = fogos; count = 72; vyBase = 1.7f; life = 1.1f; size = 0.010f; grav = 1.25f; spread = 1.5f; }
    if (variant == 3) { cols = aurora; count = 52; vyBase = 0.85f; life = 1.6f; size = 0.012f; grav = 0.28f; spread = 0.8f; }
    if (variant == 2) rings.push_back({x, z, 0, 1.4f});
    for (int i = 0; i < count; i++) {
      float a = ang(rng), s = spd(rng) * spread;
      particles.push_back({x, kTableY + 0.05f, z, std::cos(a) * s, vyBase + s,
                           std::sin(a) * s, 0, life, size, cols[i % 4], grav});
    }
  }

  // Tacada local (solo/IA/host executam; guest envia intencao).
  void localShoot(float dx, float dz, float power_, float spin_, int hand) {
    if (phase != kAim || match.over) return;
    // Giz equipado: bonus pequeno de efeito (teto +5%, ver shop.hpp).
    spin_ = std::max(-1.0f, std::min(1.0f, spin_ * (1.0f + prog.chalkSpinBonus())));
    if (role == kGuest) {
      if (!guestConnected) {
        message = "AGUARDANDO CONEXAO COM A SALA";
        sound(bvaudio::kError);
        return;
      }
      char buf[128];
      snprintf(buf, sizeof(buf), "BVSHOT %.4f %.4f %.3f %.3f", dx, dz, power_, spin_);
      udp.sendPeer(buf);
      phase = kMoving;
      pulse(hand, 0.4f + power_ * 0.5f, 0.08f);
      sound(bvaudio::kCueHit, power_);
      return;
    }
    match.table.shoot(dx, dz, power_, spin_, prog.powerScale());
    phase = kMoving;
    pulse(hand, 0.35f + power_ * 0.6f, 0.07f + power_ * 0.08f);
    sound(bvaudio::kCueHit, power_);
    message = "TACADA!";
  }

  void onShotFinished() {
    int beforeScore = match.score[0] + match.score[1];
    int shooter = match.turn;  // quem tacou (antes de resolver a vez)
    int pocketedObjs = 0;
    for (int n : match.table.ev.pocketed) if (n != 0) pocketedObjs++;
    std::string msg = match.resolveShot();
    message = msg;
    if (pocketedObjs > 0) pulse(-1, 0.8f, 0.16f);
    if (msg.rfind("FALTA", 0) == 0) sound(bvaudio::kFoul);
    // Moedas so pela propria tacada (nao pela da IA/do outro jogador).
    // Guest nao credita aqui: a fisica e do host (limite conhecido).
    bool mine = role != kGuest && shooter == myTurnIndex();
    bool caromPoint = match.table.mode == bv::kCarom &&
                      match.score[shooter] > 0 &&
                      match.score[0] + match.score[1] > beforeScore;
    if (caromPoint && !match.over) sound(bvaudio::kPoint);
    if (mine) {
      int reward = bv::shotReward(pocketedObjs, caromPoint);
      if (reward > 0) {
        awardCoins(reward, "tacada");
        if (pocketedObjs >= 2)
          message = msg + "  +" + std::to_string(reward) + " MOEDAS (TACADA DUPLA)";
      }
    }
    if (match.over) {
      phase = kOver;
      if (!matchAwarded && role != kGuest) {
        matchAwarded = true;
        awardCoins(bv::matchReward(match.winner == 0, match.winner < 0),
                   "partida/vitoria");
      }
      if (match.winner == myTurnIndex()) pulse(-1, 1.0f, 0.35f);
      sound(match.winner < 0 ? bvaudio::kPoint
            : match.winner == myTurnIndex() ? bvaudio::kWin
                                            : bvaudio::kLose);
    } else if (role == kVsAi && match.turn == 1) {
      phase = kAiWait;
      aiTimer = 1.1f;
      message = "VEZ DA IA";
    } else {
      phase = kAim;
      if (role != kSolo)
        message = myTurn() ? "SUA VEZ. MIRE E TAQUE!" : "VEZ DO OUTRO JOGADOR";
    }
    syncRender();
  }

  void aiShoot() {
    std::uniform_real_distribution<float> err(-0.035f, 0.035f);
    bv::AiShot s = bv::aiChooseShot(match, err(rng));
    match.table.shoot(s.dx, s.dz, s.power, 0, 1.0f);
    phase = kMoving;
    sound(bvaudio::kCueHit, s.power);
    message = "IA TAQUOU";
  }

  void requestReset() {
    if (screen != kPlay) return;
    if (role == kGuest) { udp.sendPeer("BVRESET"); return; }
    Role r = role;
    bool wasGuest = guestConnected;
    startMatch(gameMode, r);
    guestConnected = wasGuest;
    message = "PARTIDA REINICIADA";
    if (role == kHost) sendState();
  }

  // ---------- rede local ----------
  void sendState() {
    if (role != kHost || !udp.hasPeer) return;
    std::string s = "BVSTATE ";
    char buf[256];
    snprintf(buf, sizeof(buf), "%d %d %d %d %d %d %d %d %d %d %zu",
             ++stateSeq, match.table.mode, match.turn, match.score[0], match.score[1],
             match.group[0], match.group[1], match.over ? 1 : 0, match.winner,
             prog.equipped, match.table.balls.size());
    s += buf;
    for (auto& b : match.table.balls) {
      snprintf(buf, sizeof(buf), " %d %.4f %.4f %d", b.number, b.x, b.z, b.active ? 1 : 0);
      s += buf;
    }
    s += " |";
    s += message;
    udp.sendPeer(s);
    lastStateSent = nowSec();
  }

  void applyState(const std::string& msg) {
    // BVSTATE seq mode turn s0 s1 g0 g1 over winner material count (num x z ativo)* |mensagem
    const char* p = msg.c_str() + 8;
    int seq, mode, turn, s0, s1, g0, g1, over, winner, material;
    size_t count;
    int used = 0;
    if (sscanf(p, "%d %d %d %d %d %d %d %d %d %d %zu%n", &seq, &mode, &turn, &s0, &s1,
               &g0, &g1, &over, &winner, &material, &count, &used) != 11)
      return;
    if (seq <= lastSeqSeen && lastSeqSeen >= 0 && seq > 0 && lastSeqSeen - seq < 1000) {
      // pacote velho/duplicado: ignora (seq reinicia em nova sala)
      if (guestConnected) return;
    }
    lastSeqSeen = seq;
    bool wasOver = match.over;
    p += used;
    if (match.table.mode != mode || match.table.balls.size() != count)
      match.start(mode);
    gameMode = mode;
    match.turn = turn;
    match.score[0] = s0; match.score[1] = s1;
    match.group[0] = g0; match.group[1] = g1;
    match.over = over != 0;
    match.winner = winner;
    guestMaterial = material;
    for (size_t i = 0; i < count && i < match.table.balls.size(); i++) {
      int num, active; float x, z;
      if (sscanf(p, " %d %f %f %d%n", &num, &x, &z, &active, &used) != 4) break;
      p += used;
      auto& b = match.table.balls[i];
      bool wasActive = b.active;
      b.number = num; b.x = x; b.z = z; b.active = active != 0;
      b.vx = b.vz = 0;
      if (wasActive && !b.active && num != 0) {
        spawnPocketFx(renderX[i], renderZ[i]);
        sound(bvaudio::kPocket, 0.8f);
      }
      if (wasActive && !b.active && num == 0) sound(bvaudio::kPocket, 0.35f);
      if (!wasActive && b.active) { renderX[i] = x; renderZ[i] = z; }
    }
    const char* bar = std::strchr(p, '|');
    if (bar && bar[1]) message = bar + 1;
    if (match.over && !wasOver)
      sound(match.winner < 0 ? bvaudio::kPoint
            : match.winner == myTurnIndex() ? bvaudio::kWin
                                            : bvaudio::kLose);
    bool first = !guestConnected;
    guestConnected = true;
    lastPeerPacket = nowSec();
    if (first) syncRender(true);
    phase = match.over ? kOver : kAim;
  }

  void updateNet(double now) {
    if (role != kHost && role != kGuest) return;
    if (!udp.isOpen()) udp.open();
    std::string msg;
    sockaddr_in from{};
    while (udp.poll(msg, from)) {
      if (role == kHost) {
        if (msg.rfind("BVJOIN", 0) == 0) {
          bool isNew = !udp.hasPeer || !bvnet::sameAddr(from, udp.peer);
          udp.peer = from; udp.hasPeer = true;
          guestConnected = true;
          lastPeerPacket = now;
          int gm = 0;
          sscanf(msg.c_str(), "BVJOIN %d", &gm);
          guestMaterial = gm;
          if (isNew) {
            message = "OUTRO QUEST CONECTOU. SUA VEZ!";
            pulse(-1, 0.7f, 0.15f);
            sound(bvaudio::kPoint);
          }
          sendState();
        } else if (msg.rfind("BVSHOT", 0) == 0 && match.turn == 1 && phase == kAim &&
                   !match.over) {
          float dx, dz, pw, sp;
          if (sscanf(msg.c_str(), "BVSHOT %f %f %f %f", &dx, &dz, &pw, &sp) == 4) {
            match.table.shoot(dx, dz, std::max(0.0f, std::min(1.0f, pw)),
                              std::max(-1.0f, std::min(1.0f, sp)), 1.0f);
            phase = kMoving;
            sound(bvaudio::kCueHit, std::max(0.0f, std::min(1.0f, pw)));
            message = "OUTRO JOGADOR TAQUOU";
            lastPeerPacket = now;
          }
        } else if (msg.rfind("BVRESET", 0) == 0) {
          requestReset();
        }
      } else {  // guest
        if (msg.rfind("BVSTATE", 0) == 0) {
          udp.peer = from; udp.hasPeer = true;
          applyState(msg);
        }
      }
    }
    if (role == kHost) {
      if (!guestConnected && now - lastBeacon > 0.5) {
        char buf[64];
        snprintf(buf, sizeof(buf), "BVHOST %d %d", gameMode, prog.equipped);
        udp.broadcast(buf);
        lastBeacon = now;
      }
      if (guestConnected && now - lastStateSent > 1.0 / 30.0) sendState();
      if (guestConnected && now - lastPeerPacket > 6.0) {
        guestConnected = false;
        udp.hasPeer = false;
        message = "CONEXAO CAIU. AGUARDANDO O OUTRO QUEST";
      }
    } else {
      if (now - lastBeacon > 0.5) {
        char buf[64];
        snprintf(buf, sizeof(buf), "BVJOIN %d", prog.equipped);
        if (udp.hasPeer) udp.sendPeer(buf);
        else udp.broadcast(buf);
        lastBeacon = now;
      }
      if (guestConnected && now - lastPeerPacket > 6.0) {
        guestConnected = false;
        udp.hasPeer = false;
        lastSeqSeen = -1;
        message = "CONEXAO CAIU. PROCURANDO SALA...";
      }
    }
  }

  void update(float dt) {
    double now = nowSec();
    updateNet(now);
    // Animacoes
    fxTime += dt;
    pocketAnim = std::max(0.0f, pocketAnim - dt * 1.4f);
    for (auto& p : particles) {
      p.life += dt;
      p.vy -= 2.6f * p.grav * dt;
      p.x += p.vx * dt; p.y += p.vy * dt; p.z += p.vz * dt;
      if (p.y < kTableY + 0.01f) { p.y = kTableY + 0.01f; p.vy *= -0.35f; }
    }
    particles.erase(std::remove_if(particles.begin(), particles.end(),
                                   [](const Particle& p) { return p.life > p.maxLife; }),
                    particles.end());
    for (auto& r : rings) r.age += dt;
    rings.erase(std::remove_if(rings.begin(), rings.end(),
                               [](const RingFx& r) { return r.age > 0.4f; }),
                rings.end());

    if (screen != kPlay) return;
    if (role == kGuest) {
      // Interpola posicoes recebidas do host.
      float k = std::min(1.0f, dt * 14.0f);
      for (size_t i = 0; i < match.table.balls.size() && i < 16; i++) {
        auto& b = match.table.balls[i];
        float nx = renderX[i] + (b.x - renderX[i]) * k;
        float nz = renderZ[i] + (b.z - renderZ[i]) * k;
        // Guest rola a bola pelo deslocamento renderizado: mesmo
        // rolamento do host sem mudar o protocolo STATE.
        if (b.active) b.rollBy(nx - renderX[i], nz - renderZ[i]);
        renderX[i] = nx; renderZ[i] = nz;
        renderActive[i] = b.active;
      }
      return;
    }
    if (phase == kAiWait) {
      aiTimer -= dt;
      if (aiTimer <= 0) aiShoot();
    }
    if (phase == kMoving) {
      bool finished = match.table.step(dt);
      float strongestClack = 0, strongestCushion = 0;
      for (auto& im : match.table.ev.impacts) {
        spawnImpactFx(im.x, im.z, im.strength);
        strongestClack = std::max(strongestClack, im.strength);
        if (im.strength > 0.8f) pulse(-1, std::min(0.7f, im.strength * 0.22f), 0.05f);
      }
      match.table.ev.impacts.clear();
      for (auto& im : match.table.ev.cushionImpacts)
        strongestCushion = std::max(strongestCushion, im.strength);
      match.table.ev.cushionImpacts.clear();
      // Som do choque mais forte do passo, com respiro p/ nao virar metralhadora.
      if (strongestClack > 0 && now - lastClackAt > 0.055) {
        lastClackAt = now;
        sound(bvaudio::kBallClack, std::min(1.0f, strongestClack / 3.2f));
      }
      if (strongestCushion > 0 && now - lastCushionAt > 0.09) {
        lastCushionAt = now;
        sound(bvaudio::kCushion, std::min(1.0f, strongestCushion / 3.0f));
      }
      // Bola caiu: som na hora (a lista zera a cada tacada).
      if (match.table.ev.pocketed.size() < pocketedHeard)
        pocketedHeard = match.table.ev.pocketed.size();
      while (pocketedHeard < match.table.ev.pocketed.size()) {
        int n = match.table.ev.pocketed[pocketedHeard++];
        sound(bvaudio::kPocket, n == 0 ? 0.35f : 0.85f);
      }
      syncRender(true);
      if (finished) {
        for (int n : match.table.ev.pocketed) {
          if (n == 0) continue;
          for (size_t i = 0; i < match.table.balls.size(); i++)
            if (match.table.balls[i].number == n)
              spawnPocketFx(renderX[i], renderZ[i]);
        }
        onShotFinished();
      }
    } else {
      syncRender(true);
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

struct HandInput {
  Ray ray;
  bool triggerDown = false, triggerPressed = false, triggerReleased = false;
  bool gripPressed = false, primaryPressed = false, secondaryPressed = false;
  bool thumbPressed = false;
  float triggerValue = 0;
  float thumbX = 0, thumbY = 0;  // X gira mesa (efeito na tacada), Y zoom
};

constexpr float kMenuZ = -2.05f;
constexpr float kMenuW = 1.55f, kMenuH = 0.145f;

struct App {
  Game game;
  Renderer renderer;
  // Modelos 3D CC0 (assets/models/*.mesh, ver CREDITS.md); sem asset,
  // a mesa cai para o visual procedural original.
  ModelMesh modelTable, modelTrophy;
  float yOffset = 0;
  int hoverButton = -1;
  // Loja: aba atual, item com compra armada (1o clique) e hover por raio.
  int shopCategory = bv::kCatCue;
  std::string shopConfirmId;
  int hoverShopTab = -1, hoverShopItem = -1;
  orbitcam::ZoomCam zoomCam;          // zoom suave (independente de fps)
  orbitcam::OrbitCam orbit;           // giro ao redor da mesa (vista local)
  Mat4 baseViewProj = matIdentity();  // proj*view do olho, sem zoom/giro
  Vec3 eyePos{0.0f, 1.6f, 0.0f};     // olho deste quadro (especular)
  float spinSmooth = 0.0f;            // efeito filtrado durante a tacada
  bool passthroughAvailable = false;
  // Realidade aumentada (passthrough): mesa e pecas sobre o ambiente
  // real, salao virtual oculto. Alterna sem reiniciar a partida.
  bool augmentedReality = false;
  float zoom() const { return zoomCam.value; }

  struct MenuItem { std::string label; int action; float y; };
  // action: 0..3 modo vs IA/treino, 4 criar, 5 entrar, 6 loja, 7 realidade aumentada, 8 tipo sala, 9 giro, 10 ajuda
  std::vector<MenuItem> menuItems() const {
    std::vector<MenuItem> items;
    float y = 1.84f;
    auto add = [&](const std::string& label, int action) {
      items.push_back({label, action, y});
      y -= 0.155f;
    };
    add("JOGAR: SINUCA BRASILEIRA", 0);
    add("JOGAR: POOL 8-BALL", 1);
    add("JOGAR: CARAMBOLA 3 TABELAS", 2);
    add("JOGAR: TREINO LIVRE", 3);
    add(std::string("SALA 2P: TIPO [") + bv::modeName(game.gameMode) + "]", 8);
    add("SALA 2P: CRIAR SALA", 4);
    add("SALA 2P: ENTRAR NA SALA", 5);
    add("LOJA DE TACOS E ITENS", 6);
    add(orbit.snap ? "GIRO DA MESA: [45 GRAUS]" : "GIRO DA MESA: [SUAVE]", 9);
    add(!passthroughAvailable ? "REALIDADE AUMENTADA: INDISPONIVEL"
        : augmentedReality ? "REALIDADE AUMENTADA: [LIGADA]"
                           : "REALIDADE AUMENTADA: [DESLIGADA]", 7);
    add("AJUDA: CONTROLES", 10);
    return items;
  }

  Vec3 physToWorld(float x, float z, float y) const {
    if (game.isGuest()) { x = -x; z = -z; }
    return {x, y + yOffset, kTableZ + z};
  }
  bool rayToTable(const Ray& ray, float& outX, float& outZ) const {
    if (std::fabs(ray.dir.y) < 1e-6f) return false;
    float t = (kTableY - ray.origin.y) / ray.dir.y;
    if (t < 0) return false;
    float wx = ray.origin.x + ray.dir.x * t;
    float wz = ray.origin.z + ray.dir.z * t;
    float vx, vz;
    orbitcam::screenToTable(orbit.yaw, zoom(), wx, wz - kTableZ, vx, vz);
    if (game.isGuest()) { vx = -vx; vz = -vz; }
    outX = vx; outZ = vz;
    return true;
  }
  bool rayPanel(const Ray& ray, float& outX, float& outY) const {
    if (std::fabs(ray.dir.z) < 1e-6f) return false;
    float t = (kMenuZ - ray.origin.z) / ray.dir.z;
    if (t < 0) return false;
    outX = ray.origin.x + ray.dir.x * t;
    outY = ray.origin.y + ray.dir.y * t;
    return true;
  }

  // Geometria da loja (painel em kMenuZ, coordenadas de rayPanel).
  static float shopTabX(int cat) { return -0.76f + cat * 0.38f; }
  static constexpr float kShopTabY = 1.66f;
  static float shopRowY(int i) { return 1.48f - i * 0.135f; }

  Mat4 tableMatrix() const {
    Vec3 center{0, yOffset + kTableY, kTableZ};
    Mat4 toC = matIdentity(), fromC = matIdentity();
    toC.m[12] = center.x; toC.m[13] = center.y; toC.m[14] = center.z;
    fromC.m[12] = -center.x; fromC.m[13] = -center.y; fromC.m[14] = -center.z;
    float z = zoom();
    Mat4 rotScale = matCompose({0, 0, 0}, orbit.yaw, {z, z, z});
    return matMul(matMul(toC, rotScale), fromC);
  }
  // Paineis/HUD fixos: sem zoom nem giro, nunca tapam a mesa.
  Mat4 panelMatrix() const { return matIdentity(); }
  void fitText(Renderer& r, const std::string& str, Vec3 center, float maxW,
               float charH, Color col) const {
    float w = (float)str.size() * charH * 0.8f;
    if (w > maxW && w > 0) charH *= maxW / w;
    r.text(str, center, charH, col);
  }
  Vec3 tablePointToScreen(Vec3 q) const {
    float sx, sz;
    orbitcam::tableToScreen(orbit.yaw, zoom(), q.x, q.z - kTableZ, sx, sz);
    return {sx, kTableY + yOffset + (q.y - (kTableY + yOffset)) * zoom(),
            kTableZ + sz};
  }
  // Inverso de tableMatrix para pontos/direcoes: leva olho e luminaria
  // do mundo para o espaco em que a mesa e desenhada (antes do giro e
  // do zoom), para o especular/pool ficarem parados no salao enquanto
  // a mesa gira embaixo da luminaria.
  Vec3 tableSpacePoint(Vec3 q) const {
    Vec3 center{0, yOffset + kTableY, kTableZ};
    float rx, rz;
    orbitcam::rotatePoint(-orbit.yaw, q.x - center.x, q.z - center.z, rx, rz);
    float z = zoom();
    return {center.x + rx / z, center.y + (q.y - center.y) / z,
            center.z + rz / z};
  }
  Vec3 tableSpaceDir(Vec3 d) const {
    float rx, rz;
    orbitcam::rotatePoint(-orbit.yaw, d.x, d.z, rx, rz);
    return normalize(Vec3{rx, d.y, rz});
  }
  Vec3 lampPos() const { return {0.0f, 2.27f + yOffset, kTableZ}; }
  // Alterna realidade aumentada sem tocar na partida (menu ou A/X).
  void toggleAugmentedReality() {
    if (!passthroughAvailable) {
      game.message = "REALIDADE AUMENTADA NAO DISPONIVEL NESTE HEADSET";
      game.sound(bvaudio::kError);
      return;
    }
    augmentedReality = !augmentedReality;
    game.message = augmentedReality
        ? "REALIDADE AUMENTADA LIGADA: MESA NO SEU AMBIENTE"
        : "MODO VR: SALAO VIRTUAL";
    game.sound(bvaudio::kClick);
  }

  void handleInput(const HandInput hands[2], float dt) {
    hoverButton = -1;
    hoverShopTab = -1;
    hoverShopItem = -1;
    // Analogico: cima/baixo zoom; esquerda/direita gira ao redor da mesa
    // (durante a tacada, esquerda/direita vira efeito e o giro congela).
    // Clique no analogico volta a vista original.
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
    // Durante a tacada o giro/zoom congela e esquerda/direita vira
    // efeito na branca (spinSmooth abaixo); fora dela, gira e da zoom.
    orbit.update(orbitAxis, dt, game.aiming);
    zoomCam.update(zoomAxis, dt, game.aiming);

    for (int h = 0; h < 2; h++) {
      const HandInput& in = hands[h];
      if (!in.ray.valid) continue;
      if (game.screen == kMenu) {
        float px, py;
        if (!rayPanel(in.ray, px, py)) continue;
        auto items = menuItems();
        for (size_t i = 0; i < items.size(); i++) {
          if (std::fabs(px) <= kMenuW * 0.5f &&
              std::fabs(py - items[i].y) <= kMenuH * 0.5f) {
            hoverButton = (int)i;
            if (in.triggerPressed) {
              game.pulse(h, 0.5f, 0.05f);
              int a = items[i].action;
              game.sound(a == 7 && !passthroughAvailable ? bvaudio::kError
                                                          : bvaudio::kClick);
              game.localIp = localIpAddress();
              if (a >= 0 && a <= 2) game.startMatch(a, kVsAi);
              else if (a == 3) game.startMatch(bv::kFree, kSolo);
              else if (a == 4) game.startMatch(game.gameMode, kHost);
              else if (a == 5) game.startMatch(game.gameMode, kGuest);
              else if (a == 6) { game.screen = kShop; shopConfirmId.clear(); game.message = "LOJA: ESCOLHA UMA ABA"; }
              else if (a == 10) { game.screen = kHelp; game.message = "AJUDA: CONTROLES DO JOGO"; }
              else if (a == 9) {
                orbit.snap = !orbit.snap;
                game.message = orbit.snap ? "GIRO DA MESA: PASSOS DE 45 GRAUS"
                                          : "GIRO DA MESA: SUAVE";
              }
              else if (a == 8) {
                game.gameMode = (game.gameMode + 1) % 4;
                game.message = std::string("TIPO DA SALA: ") + bv::modeName(game.gameMode);
              } else if (a == 7) {
                if (!passthroughAvailable) game.pulse(h, 0.25f, 0.08f);
                toggleAugmentedReality();
              }
              return;
            }
          }
        }
        continue;
      }
      if (game.screen == kHelp) {
        if (in.secondaryPressed || in.triggerPressed) {
          game.screen = kMenu;
          game.message = "ESCOLHA UM MODO";
          game.sound(bvaudio::kClick);
        }
        continue;
      }
      if (game.screen == kShop) {
        // B cancela a confirmacao armada; sem confirmacao, volta ao menu.
        if (in.secondaryPressed) {
          if (!shopConfirmId.empty()) {
            shopConfirmId.clear();
            game.message = "COMPRA CANCELADA";
            game.sound(bvaudio::kClick);
          } else {
            game.screen = kMenu;
            game.message = "ESCOLHA UM MODO";
            game.sound(bvaudio::kClick);
          }
          return;
        }
        float px, py;
        if (rayPanel(in.ray, px, py)) {
          // Abas de categoria
          for (int c = 0; c < bv::kCatCount; c++) {
            if (std::fabs(px - shopTabX(c)) <= 0.18f &&
                std::fabs(py - kShopTabY) <= 0.055f) {
              hoverShopTab = c;
              if (in.triggerPressed) {
                shopCategory = c;
                shopConfirmId.clear();
                game.message = std::string("LOJA: ") + bv::shopCategoryName(c);
                game.pulse(h, 0.4f, 0.04f);
                game.sound(bvaudio::kClick);
                return;
              }
            }
          }
          // Itens da aba
          auto items = bv::shopItemsInCategory(shopCategory);
          for (size_t i = 0; i < items.size(); i++) {
            if (std::fabs(px) > 0.95f ||
                std::fabs(py - shopRowY((int)i)) > 0.062f)
              continue;
            hoverShopItem = (int)i;
            if (!in.triggerPressed) continue;
            const bv::ShopItem& it = *items[i];
            if (game.prog.owns(it.id)) {
              game.prog.equip(it.id);
              game.saveProg();
              shopConfirmId.clear();
              game.message = std::string("EQUIPADO: ") + it.name;
              game.pulse(h, 0.5f, 0.05f);
              game.sound(bvaudio::kClick);
            } else if (it.category == bv::kCatCue &&
                       it.variant > game.prog.unlocked + 1) {
              shopConfirmId.clear();
              game.message = "DESBLOQUEIE O TACO ANTERIOR PRIMEIRO";
              game.pulse(h, 0.25f, 0.08f);
              game.sound(bvaudio::kError);
            } else if (game.prog.coins < it.price) {
              shopConfirmId.clear();
              game.message = "MOEDAS INSUFICIENTES: FALTAM " +
                             std::to_string(it.price - game.prog.coins);
              game.pulse(h, 0.25f, 0.08f);
              game.sound(bvaudio::kError);
            } else if (shopConfirmId != it.id) {
              // 1o clique arma a confirmacao; nada e debitado ainda.
              shopConfirmId = it.id;
              game.message = "CONFIRMAR " + std::string(it.name) + " POR " +
                             std::to_string(it.price) +
                             " MOEDAS? CLIQUE DE NOVO (B CANCELA)";
              game.pulse(h, 0.4f, 0.04f);
              game.sound(bvaudio::kClick);
            } else {
              // 2o clique no mesmo item confirma a compra validada.
              bv::BuyResult res = game.prog.buy(it.id);
              shopConfirmId.clear();
              if (res == bv::kBought) {
                game.saveProg();
                game.message = "COMPRADO E EQUIPADO: " + std::string(it.name) +
                               "  SALDO " + std::to_string(game.prog.coins);
                game.pulse(h, 0.9f, 0.18f);
                game.sound(bvaudio::kBuy);
              } else {
                game.message = "COMPRA NAO REALIZADA";
                game.pulse(h, 0.25f, 0.08f);
                game.sound(bvaudio::kError);
              }
            }
            return;
          }
        }
        continue;
      }
      // Jogando
      if (in.secondaryPressed) { game.toMenu(); return; }
      if (in.gripPressed) game.requestReset();
      if (in.primaryPressed) toggleAugmentedReality();
      bool canAim = game.myTurn() && game.phase == kAim && !game.match.over &&
                    game.match.table.cue().active &&
                    (game.role != kGuest || game.guestConnected) &&
                    (game.role != kHost || true);
      float px, pz;
      if (canAim && rayToTable(in.ray, px, pz)) {
        // Direcao: da branca para o ponto mirado.
        float dx = px - game.match.table.cue().x;
        float dz = pz - game.match.table.cue().z;
        float len = std::hypot(dx, dz);
        if (len > 0.03f && !game.aiming) {
          game.aimDx = dx / len;
          game.aimDz = dz / len;
        }
        if (in.triggerPressed && !game.aiming) {
          game.aiming = true;
          game.aimHand = h;
          game.aimStartX = game.aimCurX = px;
          game.aimStartZ = game.aimCurZ = pz;
          game.power = 0;
          spinSmooth = 0.0f;
          game.spin = 0.0f;
          game.pulse(h, 0.3f, 0.03f);
          game.sound(bvaudio::kChalk);
          game.message = "PUXE O TACO E SOLTE O GATILHO";
        }
      }
      if (game.aiming && game.aimHand == h) {
        if (rayToTable(in.ray, px, pz)) { game.aimCurX = px; game.aimCurZ = pz; }
        // Forca: quanto puxou para tras ao longo da direcao da tacada.
        float pull = (game.aimStartX - game.aimCurX) * game.aimDx +
                     (game.aimStartZ - game.aimCurZ) * game.aimDz;
        game.power = std::max(0.0f, std::min(1.0f, pull / 0.38f));
        // Efeito no analogico durante a tacada: filtro leve anti-tremor
        // (constante de tempo curta, nao atrasa o ajuste fino).
        spinSmooth = orbitcam::damp(spinSmooth, in.thumbX, dt, 22.0f);
        game.spin = std::max(-1.0f, std::min(1.0f, spinSmooth));
        if (in.triggerReleased) {
          float pw = game.power, sp = game.spin;
          float dx = game.aimDx, dz = game.aimDz;
          game.aiming = false;
          game.power = 0;
          if (pw < 0.04f) {
            game.pulse(h, 0.2f, 0.03f);
            game.sound(bvaudio::kError);
            game.message = "TACADA CANCELADA. PUXE MAIS";
          } else {
            game.localShoot(dx, dz, pw, sp, h);
          }
        }
      }
    }
  }

  void drawScene(const HandInput hands[2]) {
    Renderer& r = renderer;
    auto W = [&](float x, float y, float z) { return Vec3{x, y + yOffset, z}; };
    const Vec3 fillDir{-0.55f, 0.50f, 0.80f};
    // Sala fixa no mundo: olho e luminaria nas coordenadas reais.
    r.beginFrame(baseViewProj);
    r.setLighting(eyePos, lampPos(), {0, 0, 1}, fillDir);
    if (!augmentedReality) {
      // Sala de bilhar: piso de madeira em tabuas com veio e verniz,
      // parede com paineis e luminaria de tres cupulas sobre a mesa.
      // Na realidade aumentada tudo isto some: fica so a mesa e as
      // pecas sobre o ambiente real (passthrough).
      Material floorMat = matWoodSatin();
      floorMat.roughness = 0.42f;
      for (int i = 0; i < 28; i++) {
        float tone = 0.85f + 0.3f * std::fabs(std::sin(i * 1.7f));
        r.box(W(-8.1f + i * 0.6f, -0.05f, -0.7f), {0.58f, 0.1f, 10},
              {0.30f * tone, 0.19f * tone, 0.11f * tone}, floorMat);
      }
      Material wallMat = matMatte(0.92f);
      wallMat.noise = 0.10f;
      r.box(W(0, 1.6f, -3.8f), {11, 3.2f, 0.1f}, {0.10f, 0.16f, 0.13f}, wallMat);
      // Paredes laterais e teto com vigas: olhar para o lado nao cai
      // no vazio (o salao fecha ao redor da mesa).
      for (float sx : {-4.9f, 4.9f}) {
        r.box(W(sx, 1.6f, -0.7f), {0.1f, 3.2f, 7.0f}, {0.09f, 0.14f, 0.115f},
              wallMat);
        for (int i = 0; i < 3; i++)
          r.box(W(sx * 0.985f, 1.75f, -3.0f + i * 1.6f),
                {0.04f, 1.55f, 1.15f},
                i % 2 ? Color{0.13f, 0.22f, 0.17f}
                      : Color{0.16f, 0.13f, 0.10f},
                matWoodSatin());
      }
      r.box(W(0, 3.22f, -0.7f), {10.0f, 0.1f, 7.0f}, {0.08f, 0.07f, 0.06f},
            wallMat);
      for (int i = 0; i < 4; i++)
        r.box(W(0, 3.12f, -3.2f + i * 1.35f), {10.0f, 0.12f, 0.18f},
              {0.20f, 0.13f, 0.08f}, matWoodSatin());
      // Rodape e sanca dourada fechando a parede.
      r.box(W(0, 0.07f, -3.73f), {11, 0.14f, 0.05f}, {0.16f, 0.10f, 0.06f},
            matWoodVarnish());
      r.box(W(0, 3.02f, -3.73f), {11, 0.06f, 0.05f}, {0.72f, 0.55f, 0.25f},
            matMetal(0.38f));
      for (int i = 0; i < 5; i++) {  // paineis com moldura dourada
        Material panelMat = matWoodSatin();
        panelMat.grain = 0.35f;
        r.box(W(-2.8f + i * 1.4f, 1.75f, -3.73f), {1.15f, 1.55f, 0.04f},
              i % 2 ? Color{0.13f, 0.22f, 0.17f} : Color{0.16f, 0.13f, 0.10f},
              panelMat);
        r.box(W(-2.8f + i * 1.4f, 2.55f, -3.70f), {1.15f, 0.035f, 0.03f},
              {0.72f, 0.55f, 0.25f}, matMetal(0.38f));
        r.box(W(-2.8f + i * 1.4f, 0.95f, -3.70f), {1.15f, 0.035f, 0.03f},
              {0.72f, 0.55f, 0.25f}, matMetal(0.38f));
      }
      // Luminaria: barra, tres cupulas de esmalte verde com interior
      // quente emissivo, lampadas brilhantes e cabos.
      Material enamel;
      enamel.roughness = 0.30f; enamel.specular = 0.55f;
      enamel.noise = 0.03f; enamel.fresnel = 0.30f;
      Material brass = matMetal(0.32f);
      r.beam(W(0, 3.05f, kTableZ - 0.85f), W(0, 3.05f, kTableZ + 0.85f),
             0.035f, {0.30f, 0.22f, 0.12f}, brass);
      for (float lz : {-0.85f, 0.0f, 0.85f}) {
        r.cyl(W(0, 2.72f, kTableZ + lz), {0.018f, 0.66f, 0.018f},
              {0.12f, 0.10f, 0.08f}, matMatte(0.7f));
        r.disc(W(0, 2.38f, kTableZ + lz), 0.52f, 0.16f, {0.05f, 0.32f, 0.20f},
               enamel);
        r.torus(W(0, 2.315f, kTableZ + lz), 0.50f, 0.30f,
                {0.85f, 0.65f, 0.28f}, brass);
        r.disc(W(0, 2.31f, kTableZ + lz), 0.44f, 0.05f, {0.98f, 0.82f, 0.45f},
               matEmissive({0.55f, 0.38f, 0.16f}));
        r.sphere(W(0, 2.27f, kTableZ + lz), 0.11f, {1.0f, 0.92f, 0.68f},
                 matEmissive({0.85f, 0.62f, 0.30f}, 0.25f));
      }
      // Plateia discreta do salao: fileiras laterais/fundo, tons escuros,
      // balanco leve (baixo poly, sem tapar a mesa).
      {
        const Color kSuit[4] = {{0.16f,0.16f,0.22f},{0.22f,0.18f,0.16f},
                                {0.14f,0.22f,0.20f},{0.28f,0.22f,0.28f}};
        Material cloth = matMatte(0.95f);
        Material skin;
        skin.roughness = 0.55f; skin.specular = 0.18f; skin.noise = 0.03f;
        auto person = [&](float x, float z, float bob, Color suit) {
          // Torso arredondado sentado no banco, cabeca encostada.
          r.ellipsoidRot(W(x, 0.74f + bob, z), {0.24f, 0.46f, 0.17f}, 0.0f,
                         suit, cloth);
          r.sphere(W(x, 1.06f + bob, z), 0.115f, {0.80f, 0.62f, 0.48f},
                   skin);
        };
        r.box(W(0, 0.42f, -3.48f), {6.6f, 0.10f, 0.34f},
              {0.20f, 0.13f, 0.08f}, matWoodSatin());
        for (float sx : {-2.88f, 2.88f})
          r.box(W(sx, 0.42f, -1.65f), {0.34f, 0.10f, 3.0f},
                {0.20f, 0.13f, 0.08f}, matWoodSatin());
        for (int i = 0; i < 26; i++) {
          float x = -3.1f + i * 0.25f;
          if (std::fabs(x) < 1.15f) continue;
          float bob = std::sin(game.fxTime * 1.6f + i * 2.3f) * 0.012f;
          person(x, -3.45f, bob, kSuit[i % 4]);
        }
        for (float sx : {-2.85f, 2.85f})
          for (int i = 0; i < 7; i++) {
            float bob = std::sin(game.fxTime * 1.4f + i * 1.9f + sx) * 0.010f;
            person(sx, -2.9f + i * 0.42f, bob,
                   kSuit[(i + (sx > 0 ? 1 : 0)) % 4]);
          }
      }
      // Feixe suave e halo (bloom leve) da luminaria + talco no ar.
      // Emissivo: nao depende da normal, nao vira mancha chapada.
      Material glow = matEmissive({0.30f, 0.21f, 0.10f}, 1.0f);
      glow.specular = 0.0f; glow.fresnel = 0.0f;
      for (float lz : {-0.85f, 0.0f, 0.85f}) {
        r.alphaSphere(W(0, 2.30f, kTableZ + lz), {0.62f, 0.34f, 0.62f},
                      {1.0f, 0.85f, 0.55f}, 0.08f, true, glow);
        // Cone de luz como elipsoide vertical suave (sem placa).
        r.alphaEllipsoidRot(W(0, 1.55f, kTableZ + lz),
                            {0.78f, 1.55f, 0.78f}, 0.0f,
                            {1.0f, 0.85f, 0.55f}, 0.025f, true, glow);
      }
      Material dust = matEmissive({0.30f, 0.28f, 0.22f}, 1.0f);
      dust.specular = 0.0f;
      for (int i = 0; i < 42; i++) {
        float mx = std::sin(i * 127.1f) * 43758.5453f;
        mx = (mx - std::floor(mx) - 0.5f) * 1.7f;
        float mz = std::sin(i * 311.7f) * 12543.123f;
        mz = kTableZ + (mz - std::floor(mz) - 0.5f) * 2.7f;
        float my = 1.05f + std::fmod(i * 0.37f + game.fxTime * 0.03f, 1.15f);
        r.alphaSphere(W(mx + std::sin(game.fxTime * 0.5f + i) * 0.03f, my, mz),
                      {0.012f, 0.012f, 0.012f}, {0.95f, 0.92f, 0.85f}, 0.32f,
                      true, dust);
      }
      // Trofeu CC0 no canto da sala, ouro metalico com especular real.
      if (modelTrophy.loaded)
        r.drawModel(modelTrophy,
                    matCompose(W(2.35f, 0.0f, -3.15f), -0.35f,
                               {0.55f, 0.55f, 0.55f}),
                    {1, 1, 1}, matMetal(0.24f));
    }
    // Mesa gira/zoom: olho e luminaria convertidos para o espaco da
    // mesa, para luz e especular ficarem fixos no salao (e, na
    // realidade aumentada, a luz virtual continua coerente).
    r.beginFrame(matMul(baseViewProj, tableMatrix()));
    r.setLighting(tableSpacePoint(eyePos), tableSpacePoint(lampPos()),
                  tableSpaceDir({0, 0, 1}), tableSpaceDir(fillDir));
    drawTable(r, W);
    drawBalls(r);
    drawFx(r);
    if (game.screen == kPlay && game.phase == kAim && game.myTurn() &&
        game.match.table.cue().active)
      drawAim(r);
    // Paineis/HUD fixos na frente, sem iluminacao: legiveis tanto no
    // salao quanto sobre o ambiente real da realidade aumentada.
    r.beginFrame(matMul(baseViewProj, panelMatrix()));
    r.setLighting(eyePos, lampPos(), {0, 0, 1}, fillDir);
    r.setLit(false);
    if (game.screen == kPlay || game.screen == kShop) drawPanel(r, W);
    if (game.screen == kMenu) drawMenu(r, W);
    if (game.screen == kShop) drawShop(r, W);
    if (game.screen == kHelp) drawHelp(r, W);
    // Raios dos controles: posicao fisica da mao, fim na mesa girada.
    r.beginFrame(baseViewProj);
    r.setLighting(eyePos, lampPos(), {0, 0, 1}, fillDir);
    r.setLit(false);
    for (int h = 0; h < 2; h++) {
      if (!hands[h].ray.valid) continue;
      Vec3 a = hands[h].ray.origin + Vec3{0, yOffset, 0};
      Vec3 b = a + hands[h].ray.dir * 2.6f;
      float px, pz;
      if (rayToTable(hands[h].ray, px, pz))
        b = tablePointToScreen(physToWorld(px, pz, kTableY + 0.01f));
      Color rayCol = h == 0 ? Color{0.35f, 0.65f, 0.95f}
                            : Color{0.95f, 0.55f, 0.30f};
      r.beam(a, b, 0.004f, rayCol,
             matEmissive({rayCol.r * 0.35f, rayCol.g * 0.35f,
                          rayCol.b * 0.35f}));
      Material handMat;
      handMat.roughness = 0.35f; handMat.specular = 0.45f;
      handMat.fresnel = 0.25f;
      r.setLit(true);
      r.sphere(a, 0.035f, {0.25f, 0.27f, 0.32f}, handMat);
      r.setLit(false);
    }
  }

  template <typename WFn>
  void drawTable(Renderer& r, WFn W) {
    const float railW = 0.11f;
    const float tableW = bv::kHalfW * 2 + railW * 2;
    const float tableL = bv::kHalfL * 2 + railW * 2;
    // Feltro/mesa equipados na loja. Com o Verde Classico (padrao), o
    // pool 8-ball mantem o feltro azul que e a identidade do modo;
    // equipar outro feltro vale para todos os modos.
    const bv::ShopItem* feltItem = game.prog.equippedItem(bv::kCatFelt);
    Color wood{0.36f, 0.21f, 0.11f}, woodDark{0.24f, 0.14f, 0.07f};
    Color felt{0.05f, 0.42f, 0.22f};
    if (feltItem) {
      felt = {feltItem->color.r, feltItem->color.g, feltItem->color.b};
      wood = {feltItem->color2.r, feltItem->color2.g, feltItem->color2.b};
      woodDark = {wood.r * 0.68f, wood.g * 0.68f, wood.b * 0.68f};
      if (feltItem->variant == 0 && game.match.table.mode == bv::kPool8)
        felt = {0.05f, 0.32f, 0.55f};
    }
    // Faixas de corte do feltro bem sutis; a textura de verdade (fiapo,
    // manchas, brilho encerado rasante) vem do material no shader.
    Color feltDark = {felt.r * 0.94f, felt.g * 0.94f, felt.b * 0.94f};
    const Material feltMat = matFelt();
    Material cushionMat = matFelt();
    cushionMat.roughness = 0.90f;
    const Material woodMat = matWoodVarnish();
    const Material woodDarkMat = matWoodSatin();
    const Material brassMat = matMetal(0.30f);
    if (augmentedReality) {
      // Sombra de contato suave sob a mesa sobre o piso real (sem
      // deteccao de plano: blob translucido no nivel do chao virtual
      // ancora a mesa no ambiente).
      Material shadowMat = matMatte(1.0f);
      shadowMat.specular = 0.0f; shadowMat.fresnel = 0.0f;
      r.alphaEllipsoidRot(W(0.04f, 0.012f, kTableZ + 0.04f),
                          {tableW + 0.55f, 0.02f, tableL + 0.55f}, 0.0f,
                          {0.02f, 0.02f, 0.02f}, 0.30f, false, shadowMat);
      r.alphaEllipsoidRot(W(0.02f, 0.016f, kTableZ + 0.02f),
                          {tableW + 0.25f, 0.02f, tableL + 0.25f}, 0.0f,
                          {0.02f, 0.02f, 0.02f}, 0.30f, false, shadowMat);
    } else {
      // Sombra suave da mesa no piso do salao (camadas concentricas).
      for (int i = 0; i < 3; i++) {
        float grow = 0.16f - i * 0.05f;
        float tone = 0.72f + i * 0.10f;
        r.box(W(0.05f, 0.004f + i * 0.002f, kTableZ + 0.05f),
              {tableW + grow, 0.004f, tableL + grow},
              {0.16f * tone, 0.10f * tone, 0.06f * tone}, matMatte(0.95f));
      }
    }
    // Mesa de sinuca CC0 (madeira, pernas torneadas, cacapas com rede),
    // escalada para a area de jogo: eixo longo do modelo vira o Z da mesa
    // e o feltro do modelo fica sob o feltro equipado da loja (desenhado
    // a seguir, na cor do item). Mesmo shader/material da cena: verniz
    // com especular da luminaria sobre a textura. Sem o asset, corpo
    // procedural completo.
    const bool useModel = modelTable.loaded;
    if (useModel) {
      Material modelMat;
      modelMat.roughness = 0.38f; modelMat.specular = 0.45f;
      modelMat.noise = 0.03f; modelMat.noiseScale = 200.0f;
      modelMat.fresnel = 0.22f;
      r.drawModel(modelTable,
                  matCompose(W(0, 0.0f, kTableZ), 1.5707963f,
                             {tableL / 1.883f, kTableY / 0.619f,
                              tableW / 1.109f}),
                  {1, 1, 1}, modelMat);
    }
    if (!useModel) {
    // Corpo com avental, filete dourado e blocos de canto.
    r.box(W(0, kTableY - 0.09f, kTableZ), {tableW, 0.14f, tableL}, woodDark,
          woodDarkMat);
    r.box(W(0, kTableY - 0.045f, kTableZ), {tableW + 0.03f, 0.025f, tableL + 0.03f},
          wood, woodMat);
    r.box(W(0, kTableY - 0.155f, kTableZ), {tableW + 0.015f, 0.018f, tableL + 0.015f},
          {0.85f, 0.65f, 0.28f}, brassMat);
    // Pernas torneadas: pilha de cilindros de raios alternados + pe e travessas.
    for (float sx : {-tableW * 0.42f, tableW * 0.42f})
      for (float sz : {-tableL * 0.42f, tableL * 0.42f}) {
        float lx = sx, lz = kTableZ + sz;
        r.box(W(lx, kTableY - 0.20f, lz), {0.19f, 0.10f, 0.19f}, woodDark,
              woodDarkMat);
        const float kTurn[6][2] = {{0.085f,0.10f},{0.060f,0.09f},{0.078f,0.10f},
                                   {0.055f,0.10f},{0.072f,0.09f},{0.088f,0.08f}};
        float ly = kTableY - 0.25f;
        for (auto& seg : kTurn) {
          ly -= seg[1] * 0.5f;
          r.cyl(W(lx, ly, lz), {seg[0] * 2, seg[1], seg[0] * 2},
                ly > kTableY - 0.45f ? wood : woodDark,
                ly > kTableY - 0.45f ? woodMat : woodDarkMat);
          ly -= seg[1] * 0.5f;
        }
        r.cyl(W(lx, 0.035f, lz), {0.21f, 0.07f, 0.21f}, woodDark, woodDarkMat);
        r.torus(W(lx, 0.075f, lz), 0.20f, 0.45f, {0.85f, 0.65f, 0.28f},
                brassMat);
      }
    for (float sx : {-tableW * 0.42f, tableW * 0.42f})  // travessas laterais
      r.box(W(sx, 0.16f, kTableZ), {0.07f, 0.09f, tableL * 0.84f}, woodDark,
            woodDarkMat);
    for (float sz : {-tableL * 0.42f, tableL * 0.42f})
      r.box(W(0, 0.16f, kTableZ + sz), {tableW * 0.84f, 0.09f, 0.07f}, woodDark,
            woodDarkMat);
    }  // fim do corpo procedural da mesa
    // Feltro: faixas sutis + material com fiapo/ruido e poco de luz
    // quente da luminaria (shader). Sem as 90 caixinhas de "fiapo" de
    // antes: menos draw calls e textura de verdade por pixel.
    for (int i = 0; i < 8; i++) {
      float z0 = -bv::kHalfL + i * (bv::kHalfL * 2 / 8.0f);
      r.box(W(0, kTableY - 0.005f, kTableZ + z0 + bv::kHalfL / 8.0f),
            {bv::kHalfW * 2, 0.02f, bv::kHalfL * 2 / 8.0f + 0.002f},
            i % 2 ? felt : feltDark, feltMat);
    }
    // Tabelas (almofadas) e moldura de madeira envernizada.
    float cushionY = kTableY + 0.022f;
    for (float sx : {-1.0f, 1.0f}) {
      if (!useModel)
        r.box(W(sx * (bv::kHalfW + railW * 0.5f), cushionY, kTableZ),
              {railW, 0.055f, tableL}, wood, woodMat);
      r.box(W(sx * (bv::kHalfW + 0.018f), cushionY, kTableZ),
            {0.036f, 0.045f, bv::kHalfL * 2}, feltDark, cushionMat);
    }
    for (float sz : {-1.0f, 1.0f}) {
      if (!useModel)
        r.box(W(0, cushionY, kTableZ + sz * (bv::kHalfL + railW * 0.5f)),
              {tableW, 0.055f, railW}, wood, woodMat);
      r.box(W(0, cushionY, kTableZ + sz * (bv::kHalfL + 0.018f)),
            {bv::kHalfW * 2, 0.045f, 0.036f}, feltDark, cushionMat);
    }
    // Nariz arredondado da almofada (cilindro ao longo da tabela, onde
    // a bola bate) e bisel da moldura com filete de latao.
    {
      Color nose{std::min(1.0f, felt.r * 1.18f), std::min(1.0f, felt.g * 1.15f),
                 std::min(1.0f, felt.b * 1.10f)};
      for (float sx : {-1.0f, 1.0f}) {
        r.rod(W(sx * (bv::kHalfW + 0.004f), cushionY + 0.016f,
                kTableZ - bv::kHalfL),
              W(sx * (bv::kHalfW + 0.004f), cushionY + 0.016f,
                kTableZ + bv::kHalfL),
              0.011f, nose, cushionMat);
        r.rod(W(sx * (bv::kHalfW + railW - 0.006f), cushionY + 0.028f,
                kTableZ - tableL * 0.5f),
              W(sx * (bv::kHalfW + railW - 0.006f), cushionY + 0.028f,
                kTableZ + tableL * 0.5f),
              0.0045f, {0.85f, 0.65f, 0.28f}, brassMat);
      }
      for (float sz : {-1.0f, 1.0f}) {
        r.rod(W(-bv::kHalfW, cushionY + 0.016f,
                kTableZ + sz * (bv::kHalfL + 0.004f)),
              W(bv::kHalfW, cushionY + 0.016f,
                kTableZ + sz * (bv::kHalfL + 0.004f)),
              0.011f, nose, cushionMat);
        r.rod(W(-tableW * 0.5f, cushionY + 0.028f,
                kTableZ + sz * (bv::kHalfL + railW - 0.006f)),
              W(tableW * 0.5f, cushionY + 0.028f,
                kTableZ + sz * (bv::kHalfL + railW - 0.006f)),
              0.0045f, {0.85f, 0.65f, 0.28f}, brassMat);
      }
    }
    // Bloco de giz equipado sobre a moldura (cor muda com o item),
    // giz poroso fosco com topo gasto.
    if (const bv::ShopItem* chalk = game.prog.equippedItem(bv::kCatChalk)) {
      r.box(W(bv::kHalfW + railW * 0.5f, cushionY + 0.045f, kTableZ - 0.55f),
            {0.045f, 0.030f, 0.045f},
            {chalk->color.r, chalk->color.g, chalk->color.b}, matChalk());
      r.box(W(bv::kHalfW + railW * 0.5f, cushionY + 0.062f, kTableZ - 0.55f),
            {0.036f, 0.006f, 0.036f},
            {chalk->color2.r, chalk->color2.g, chalk->color2.b}, matChalk());
    }
    // Diamantes nas tabelas: aro de latao + incrustacao clara brilhante.
    Material inlayMat;
    inlayMat.roughness = 0.18f; inlayMat.specular = 0.65f;
    inlayMat.noise = 0.01f; inlayMat.fresnel = 0.35f;
    for (int i = -3; i <= 3; i++) {
      if (i == 0) continue;
      for (float sx : {-1.0f, 1.0f}) {
        r.torus(W(sx * (bv::kHalfW + railW * 0.5f), cushionY + 0.030f,
                  kTableZ + i * bv::kHalfL / 4.0f),
                0.028f, 0.35f, {0.85f, 0.65f, 0.28f}, brassMat);
        r.disc(W(sx * (bv::kHalfW + railW * 0.5f), cushionY + 0.032f,
                 kTableZ + i * bv::kHalfL / 4.0f),
               0.018f, 0.005f, {0.97f, 0.95f, 0.88f}, inlayMat);
      }
    }
    for (int i = -1; i <= 1; i++)
      for (float sz : {-1.0f, 1.0f}) {
        r.torus(W(i * bv::kHalfW / 2.0f, cushionY + 0.030f,
                  kTableZ + sz * (bv::kHalfL + railW * 0.5f)),
                0.028f, 0.35f, {0.85f, 0.65f, 0.28f}, brassMat);
        r.disc(W(i * bv::kHalfW / 2.0f, cushionY + 0.032f,
                 kTableZ + sz * (bv::kHalfL + railW * 0.5f)),
               0.018f, 0.005f, {0.97f, 0.95f, 0.88f}, inlayMat);
      }
    // Linha de saida e marcas, pintadas no feltro (fosco).
    Material paintMat = matMatte(0.85f);
    paintMat.noise = 0.12f; paintMat.noiseScale = 320.0f;
    r.box(W(0, kTableY + 0.006f, kTableZ - bv::kHalfL * 0.5f),
          {bv::kHalfW * 2, 0.003f, 0.012f}, {0.92f, 0.94f, 0.95f}, paintMat);
    r.disc(W(0, kTableY + 0.006f, kTableZ), 0.02f, 0.004f,
           {0.92f, 0.94f, 0.95f}, paintMat);
    r.disc(W(0, kTableY + 0.006f, kTableZ + bv::kHalfL * 0.5f), 0.02f, 0.004f,
           {0.92f, 0.94f, 0.95f}, paintMat);
    // Cacapas: aro toroidal de latao, garganta de couro afunilada e
    // rede trancada (aneis + fios) sob a boca.
    if (game.match.table.hasPockets()) {
      const float px[6] = {-bv::kHalfW, bv::kHalfW, -bv::kHalfW,
                           bv::kHalfW, -bv::kHalfW, bv::kHalfW};
      const float pz[6] = {-bv::kHalfL, -bv::kHalfL, 0, 0, bv::kHalfL, bv::kHalfL};
      Material leather;
      leather.roughness = 0.72f; leather.specular = 0.18f;
      leather.noise = 0.14f; leather.noiseScale = 240.0f;
      leather.fresnel = 0.12f;
      Material netMat = matMatte(0.95f);
      netMat.noise = 0.10f;
      for (int i = 0; i < 6; i++) {
        float pulse = 1.0f + game.pocketAnim * 0.18f;
        // Recorte escuro no feltro + garganta de couro descendo.
        r.disc(W(px[i], kTableY + 0.007f, kTableZ + pz[i]),
               bv::kPocketR * 2.05f * pulse, 0.004f, {0.03f, 0.025f, 0.02f},
               leather);
        r.funnel(W(px[i], kTableY - 0.018f, kTableZ + pz[i]),
                 bv::kPocketR * 2.20f * pulse, 0.10f, {0.10f, 0.06f, 0.04f},
                 leather);
        r.disc(W(px[i], kTableY - 0.055f, kTableZ + pz[i]),
               bv::kPocketR * 1.15f, 0.004f, {0.02f, 0.02f, 0.025f},
               matMatte(1.0f));
        // Aro de latao polido e colar de couro sob ele.
        r.torus(W(px[i], kTableY + 0.030f, kTableZ + pz[i]),
                bv::kPocketR * 2.45f * pulse, 0.42f, {0.88f, 0.68f, 0.30f},
                brassMat);
        r.torus(W(px[i], kTableY + 0.012f, kTableZ + pz[i]),
                bv::kPocketR * 2.30f * pulse, 0.55f, {0.16f, 0.09f, 0.05f},
                leather);
        // Rede: aneis que estreitam + fios convergindo.
        for (int lvl = 0; lvl < 3; lvl++) {
          float ny = kTableY - 0.055f - lvl * 0.05f;
          float nd = bv::kPocketR * (1.85f - lvl * 0.34f);
          r.torus(W(px[i], ny, kTableZ + pz[i]), nd, 0.30f,
                  {0.80f, 0.76f, 0.66f}, netMat);
        }
        for (int strand = 0; strand < 8; strand++) {
          float a = strand * 0.785398f;
          float ca = std::cos(a), sa = std::sin(a);
          r.rod(W(px[i] + ca * bv::kPocketR * 0.90f, kTableY - 0.03f,
                  kTableZ + pz[i] + sa * bv::kPocketR * 0.90f),
                W(px[i] + ca * bv::kPocketR * 0.36f, kTableY - 0.185f,
                  kTableZ + pz[i] + sa * bv::kPocketR * 0.36f),
                0.0022f, {0.74f, 0.70f, 0.60f}, netMat);
        }
      }
    }
  }

  void drawBalls(Renderer& r) {
    // Acabamento das bolas equipado na loja muda o material de verdade:
    // classica resina polida, perola acetinada, neon emissiva, ouro metal.
    int finish = game.prog.equippedVariant(bv::kCatBalls);
    Material shadowMat = matMatte(1.0f);
    shadowMat.specular = 0.0f; shadowMat.fresnel = 0.0f; shadowMat.noise = 0.0f;
    for (size_t i = 0; i < game.match.table.balls.size() && i < 16; i++) {
      auto& b = game.match.table.balls[i];
      if (!game.renderActive[i]) continue;
      Vec3 pos = physToWorld(game.renderX[i], game.renderZ[i], kTableY + bv::kBallR);
      bv::RGB c = bv::ballFinishColor(
          bv::ballColor(b.number, game.match.table.mode), finish);
      Color col{c.r, c.g, c.b};
      bv::RGB wc = bv::ballFinishColor({0.96f, 0.95f, 0.92f}, finish);
      Material ballMat = matResin();
      if (finish == 1) {  // perola
        ballMat.roughness = 0.20f; ballMat.specular = 0.55f;
        ballMat.fresnel = 0.50f;
        ballMat.emissive = {0.030f, 0.026f, 0.030f};
      } else if (finish == 2) {  // neon
        ballMat.roughness = 0.28f; ballMat.specular = 0.45f;
        ballMat.emissive = {col.r * 0.30f, col.g * 0.30f, col.b * 0.30f};
      } else if (finish == 3) {  // ouro
        ballMat = matMetal(0.26f);
      }
      // Oclusao de contato: sombra em camadas deslocada para longe do
      // centro da luminaria (luz vem de cima do meio da mesa), nucleo
      // escuro pequeno + penumbra maior. Sem shadow map.
      float shx = game.renderX[i], shz = game.renderZ[i];
      float shLen = std::hypot(shx, shz);
      float shOff = 0.010f + std::min(0.016f, shLen * 0.012f);
      if (shLen > 0.05f) { shx += shx / shLen * shOff; shz += shz / shLen * shOff; }
      r.alphaDisc(physToWorld(shx, shz, kTableY + 0.0065f),
                  bv::kBallR * 2.9f, 0.002f, {0.01f, 0.035f, 0.025f}, 0.20f,
                  false, shadowMat);
      r.alphaDisc(physToWorld(shx, shz, kTableY + 0.0075f),
                  bv::kBallR * 2.25f, 0.002f, {0.01f, 0.03f, 0.02f}, 0.34f,
                  false, shadowMat);
      r.alphaDisc(physToWorld(game.renderX[i], game.renderZ[i],
                              kTableY + 0.0085f),
                  bv::kBallR * 1.55f, 0.002f, {0.0f, 0.02f, 0.015f}, 0.42f,
                  false, shadowMat);
      // Reflexo da bola no feltro encerado: mancha colorida alongada
      // na direcao do olho (reflexao especular do plano do feltro).
      {
        Vec3 eyeT = tableSpacePoint(eyePos);
        float ex = eyeT.x - pos.x, ez = eyeT.z - (kTableZ + game.renderZ[i]);
        float el = std::hypot(ex, ez);
        if (el > 0.05f) {
          float rotY = std::atan2(ex / el, ez / el);
          Material reflMat = matEmissive({col.r * 0.10f, col.g * 0.10f,
                                          col.b * 0.10f}, 0.25f);
          reflMat.specular = 0.0f; reflMat.fresnel = 0.0f;
          r.alphaEllipsoidRot(
              physToWorld(game.renderX[i] + ex / el * 0.016f,
                          game.renderZ[i] + ez / el * 0.016f,
                          kTableY + 0.0095f),
              {bv::kBallR * 1.5f, 0.004f, bv::kBallR * 2.6f}, rotY, col,
              0.15f, true, reflMat);
        }
      }
      // Rastro na bola rapida
      if (b.speed() > 0.7f) {
        float sp = b.speed();
        Vec3 tail = physToWorld(game.renderX[i] - b.vx / sp * 0.14f,
                                game.renderZ[i] - b.vz / sp * 0.14f,
                                kTableY + bv::kBallR);
        Material trailMat = matEmissive({0.16f, 0.16f, 0.16f}, 1.0f);
        trailMat.specular = 0.0f;
        r.alphaBeam(pos, tail, bv::kBallR * 0.9f, {0.95f, 0.95f, 0.95f},
                    std::min(0.22f, sp * 0.06f), true, trailMat);
      }
      // Esfera suave com especular real da luminaria (sem esfera branca
      // falsa de brilho). A bola ROLA de verdade: faixa da listrada,
      // calotas do numero e ponto da branca giram com o quaternion da
      // fisica (guest: giro de 180 graus da mesa virada aplicado).
      float qw = b.qw, qx = b.qx, qy = b.qy, qz = b.qz;
      if (game.isGuest()) { qw = -b.qy; qx = b.qz; qy = b.qw; qz = -b.qx; }
      Vec3 capDir = quatRotate(qw, qx, qy, qz, {0, 1, 0});
      Vec3 capRight = quatRotate(qw, qx, qy, qz, {1, 0, 0});
      Vec3 capDown = quatRotate(qw, qx, qy, qz, {0, 0, 1});
      if (bv::isStripe(b.number) && game.match.table.mode != bv::kCarom) {
        r.sphereQuat(pos, bv::kBallR * 2, {wc.r, wc.g, wc.b}, ballMat,
                     qw, qx, qy, qz);
        r.sphereBandQuat(pos, bv::kBallR * 2.008f, col, ballMat,
                         qw, qx, qy, qz);
      } else {
        r.sphereQuat(pos, bv::kBallR * 2, col, ballMat, qw, qx, qy, qz);
      }
      if (b.number > 0 && game.match.table.mode != bv::kCarom) {
        // Calotas brancas nos dois polos (como bola real) + numero
        // colado em cada calota, girando junto; o de tras some atras
        // da esfera pelo teste de profundidade.
        Material capMat = ballMat;
        capMat.emissive = {0, 0, 0};
        if (finish == 3) capMat = matResin();
        r.sphereCapQuat(pos, bv::kBallR * 2.012f, {0.97f, 0.96f, 0.93f},
                        capMat, qw, qx, qy, qz);
        r.sphereCapQuat(pos, bv::kBallR * 2.012f, {0.97f, 0.96f, 0.93f},
                        capMat, -qx, qw, qz, -qy);
        std::string num = std::to_string(b.number);
        r.textBasis(num, pos + capDir * (bv::kBallR * 1.012f),
                    bv::kBallR * 0.68f, {0.08f, 0.08f, 0.10f},
                    capRight, capDown);
        r.textBasis(num, pos - capDir * (bv::kBallR * 1.012f),
                    bv::kBallR * 0.68f, {0.08f, 0.08f, 0.10f},
                    capRight, capDown * -1.0f);
      }
      if (b.id == 0) {  // halo leve + pontos de treino rolando na branca
        Material haloMat = matEmissive({0.20f, 0.17f, 0.12f}, 1.0f);
        haloMat.specular = 0.0f; haloMat.fresnel = 0.0f;
        r.alphaSphere(pos, {bv::kBallR * 2.9f, bv::kBallR * 2.9f,
                            bv::kBallR * 2.9f},
                      {1.0f, 0.95f, 0.85f}, 0.10f, true, haloMat);
        r.ellipsoidQuat(pos + capDir * (bv::kBallR * 0.97f),
                        {0.009f, 0.004f, 0.009f}, {0.85f, 0.15f, 0.15f},
                        matResin(), qw, qx, qy, qz);
        r.ellipsoidQuat(pos - capDir * (bv::kBallR * 0.97f),
                        {0.009f, 0.004f, 0.009f}, {0.85f, 0.15f, 0.15f},
                        matResin(), qw, qx, qy, qz);
      }
    }
  }

  void drawAim(Renderer& r) {
    auto& cue = game.match.table.cue();
    float dx = game.aimDx, dz = game.aimDz;
    // Mira fisica (bv::aimPreview): a guia para no contato de verdade,
    // com bola fantasma, saida da bola alvo e desvio tangencial da
    // branca. Discos emissivos com contorno escuro translucido por
    // baixo: legivel sobre qualquer feltro e sobre o passthrough (AR).
    bv::AimPreview aim = bv::aimPreview(game.match.table, dx, dz);
    auto aimDisc = [&](float x, float z, float diameter, Color col,
                       float lift) {
      Material glow = matEmissive({col.r * 0.35f, col.g * 0.35f,
                                   col.b * 0.35f}, 0.6f);
      r.alphaDisc(physToWorld(x, z, kTableY + 0.008f + lift),
                  diameter * 1.55f, 0.003f, {0.02f, 0.03f, 0.03f}, 0.38f,
                  false, glow);
      r.disc(physToWorld(x, z, kTableY + 0.010f + lift), diameter, 0.004f,
             col, glow);
    };
    // Tracejado de (x0,z0) por len metros na direcao (ux,uz), com fade
    // suave ate o fim (nunca some de vez).
    auto dashed = [&](float x0, float z0, float ux, float uz, float len,
                      Color col, float diameter, float lift) {
      for (float t = 0.055f; t < len - 0.015f; t += 0.075f) {
        float fade = 1.0f - 0.45f * (len > 0 ? t / len : 0.0f);
        aimDisc(x0 + ux * t, z0 + uz * t, diameter,
                {col.r * fade + 0.12f, col.g * fade + 0.12f,
                 col.b * fade + 0.12f},
                lift);
      }
    };
    // Comprimento maximo de um ramo sem atravessar a tabela.
    auto clampLen = [&](float x, float z, float ux, float uz, float len) {
      const float bx = bv::kHalfW - bv::kBallR;
      const float bz = bv::kHalfL - bv::kBallR;
      if (ux > 1e-6f) len = std::min(len, (bx - x) / ux);
      if (ux < -1e-6f) len = std::min(len, (-bx - x) / ux);
      if (uz > 1e-6f) len = std::min(len, (bz - z) / uz);
      if (uz < -1e-6f) len = std::min(len, (-bz - z) / uz);
      return std::max(0.0f, len);
    };
    if (aim.valid) {
      // Guia principal: da branca ate o fantasma (ou ate a tabela).
      dashed(cue.x, cue.z, dx, dz, aim.distance, {0.98f, 0.86f, 0.32f},
             0.016f, 0.0f);
      if (aim.hitsBall) {
        // Bola fantasma no contato: esfera translucida + anel no feltro
        // do tamanho da pegada da bola.
        Material ghostMat = matEmissive({0.22f, 0.20f, 0.15f}, 1.0f);
        ghostMat.specular = 0.0f; ghostMat.fresnel = 0.0f;
        r.alphaSphere(physToWorld(aim.ghostX, aim.ghostZ,
                                  kTableY + bv::kBallR),
                      {bv::kBallR * 2, bv::kBallR * 2, bv::kBallR * 2},
                      {1.0f, 0.96f, 0.86f}, 0.20f, true, ghostMat);
        Color ringCol{0.98f, 0.90f, 0.55f};
        r.ring(physToWorld(aim.ghostX, aim.ghostZ, kTableY + 0.011f),
               bv::kBallR * 2.15f, ringCol,
               matEmissive({ringCol.r * 0.35f, ringCol.g * 0.35f,
                            ringCol.b * 0.35f}, 0.6f));
        aimDisc(aim.ghostX, aim.ghostZ, 0.012f, ringCol, 0.002f);
        // Saida da bola alvo na cor dela (clareada p/ a preta e as
        // escuras lerem em qualquer feltro), a partir do centro dela.
        const bv::Ball* target = nullptr;
        for (auto& b : game.match.table.balls)
          if (b.id != 0 && b.active && b.number == aim.targetNumber)
            target = &b;
        if (target) {
          bv::RGB tc = bv::ballColor(target->number,
                                     game.match.table.mode);
          Color outCol{tc.r * 0.62f + 0.38f, tc.g * 0.62f + 0.38f,
                       tc.b * 0.62f + 0.38f};
          float len = clampLen(target->x, target->z, aim.targetDirX,
                               aim.targetDirZ, 0.36f);
          dashed(target->x, target->z, aim.targetDirX, aim.targetDirZ,
                 len, outCol, 0.015f, 0.001f);
        }
        // Desvio tangencial da branca (regra dos 90 graus): linha
        // tenue ciano-branca, mais longa quanto mais cortado o golpe;
        // some no impacto frontal, quando a branca para.
        if (aim.tangentScale > 0.08f) {
          float len = clampLen(aim.ghostX, aim.ghostZ, aim.cueDirX,
                               aim.cueDirZ,
                               0.10f + 0.20f * aim.tangentScale);
          dashed(aim.ghostX, aim.ghostZ, aim.cueDirX, aim.cueDirZ, len,
                 {0.55f, 0.85f, 0.95f}, 0.011f, 0.001f);
        }
      } else {
        // Sem bola no caminho: anel pequeno onde a branca encosta na
        // tabela, fechando a guia.
        Color endCol{0.98f, 0.86f, 0.32f};
        r.ring(physToWorld(aim.ghostX, aim.ghostZ, kTableY + 0.011f),
               bv::kBallR * 1.7f, endCol,
               matEmissive({endCol.r * 0.35f, endCol.g * 0.35f,
                            endCol.b * 0.35f}, 0.6f));
      }
    }
    // Taco atras da branca, recua com a forca. Peca torneada afunilada:
    // ponteira de giz, virola de marfim, haste de bordo envernizada com
    // veio, juncao de latao, cabo no material equipado com empunhadura
    // de couro, aneis e soleira.
    float pull = 0.05f + game.power * 0.30f;
    Vec3 tip = physToWorld(cue.x - dx * (bv::kBallR + pull),
                           cue.z - dz * (bv::kBallR + pull), kTableY + bv::kBallR + 0.015f);
    Vec3 butt = physToWorld(cue.x - dx * (bv::kBallR + pull + 1.45f),
                            cue.z - dz * (bv::kBallR + pull + 1.45f),
                            kTableY + bv::kBallR + 0.16f);
    Vec3 dir = normalize(butt - tip);
    auto along = [&](float t) { return tip + dir * t; };
    const float cueLen = 1.45f;
    Vec3 joint = along(cueLen * 0.50f);
    // Sombra coerente do taco no feltro: nucleo + penumbra, deslocada
    // para longe do centro da luminaria.
    {
      Material shadowMat = matMatte(1.0f);
      shadowMat.specular = 0.0f; shadowMat.fresnel = 0.0f;
      shadowMat.noise = 0.0f;
      float ox = cue.x * 0.03f, oz = cue.z * 0.03f;
      Vec3 sTip{tip.x + ox, kTableY + 0.009f + yOffset, tip.z + oz};
      Vec3 sButt{butt.x + ox, kTableY + 0.009f + yOffset, butt.z + oz};
      r.alphaBeam(sTip, sButt, 0.034f, {0.01f, 0.035f, 0.025f}, 0.16f,
                  false, shadowMat);
      r.alphaBeam(sTip, sButt, 0.020f, {0.01f, 0.03f, 0.02f}, 0.30f,
                  false, shadowMat);
    }
    const bv::ShopItem* chalk = game.prog.equippedItem(bv::kCatChalk);
    Color tipCol = chalk ? Color{chalk->color.r, chalk->color.g, chalk->color.b}
                         : Color{0.25f, 0.45f, 0.85f};
    Material shaftMat = matWoodVarnish();
    shaftMat.roughness = 0.28f;
    r.cueShaft(along(0.030f), joint, 0.034f, {0.88f, 0.76f, 0.55f}, shaftMat);
    // Virola de marfim e ponteira de giz poroso na cor equipada.
    Material ivoryMat = matResin();
    ivoryMat.roughness = 0.22f;
    r.rod(along(0.010f), along(0.034f), 0.0062f, {0.96f, 0.94f, 0.88f},
          ivoryMat);
    r.rod(tip, along(0.012f), 0.0060f, tipCol, matChalk());
    // Cabo no material da loja: madeira com veio, metal de verdade nos
    // tiers metalicos, diamante com brilho emissivo leve.
    int tier = game.prog.equipped;
    bv::RGB mc = bv::kCueMaterials[tier].color;
    Color cueCol{mc.r, mc.g, mc.b};
    Material buttMat;
    if (tier == 0) {  // plastico
      buttMat.roughness = 0.38f; buttMat.specular = 0.45f;
      buttMat.noise = 0.03f; buttMat.fresnel = 0.25f;
    } else if (tier == 1) {  // madeira
      buttMat = matWoodVarnish();
    } else if (tier == 6) {  // diamante
      buttMat.roughness = 0.14f; buttMat.specular = 0.75f;
      buttMat.noise = 0.01f; buttMat.fresnel = 0.55f;
      buttMat.emissive = {0.05f, 0.10f, 0.13f};
    } else {  // bronze/prata/ouro/platina/titanio
      buttMat = matMetal(tier == 7 ? 0.38f : 0.26f);
    }
    r.cueButt(joint, butt, 0.036f, cueCol, buttMat);
    // Empunhadura de couro escuro com aneis de latao nas bordas.
    Material gripMat;
    gripMat.roughness = 0.78f; gripMat.specular = 0.14f;
    gripMat.noise = 0.16f; gripMat.noiseScale = 300.0f;
    gripMat.fresnel = 0.10f;
    r.rod(along(cueLen * 0.68f), along(cueLen * 0.90f), 0.0168f,
          {0.13f, 0.09f, 0.07f}, gripMat);
    Material brassMat = matMetal(0.28f);
    for (float t : {0.50f, 0.68f, 0.90f})
      r.rod(along(cueLen * t - 0.008f), along(cueLen * t + 0.008f),
            t == 0.50f ? 0.0124f : 0.0172f, {0.88f, 0.68f, 0.30f}, brassMat);
    // Soleira (bumper) de borracha no fim do cabo.
    r.rod(along(cueLen - 0.020f), butt, 0.0148f, {0.08f, 0.08f, 0.09f},
          matMatte(0.92f));
    // Barra de forca e efeito
    Vec3 base = physToWorld(cue.x, cue.z, kTableY + 0.16f);
    r.box(base, {0.34f, 0.028f, 0.012f}, {0.10f, 0.11f, 0.14f},
          matMatte(0.6f));
    if (game.power > 0.01f) {
      Color pc{0.25f + game.power * 0.75f, 0.85f - game.power * 0.55f, 0.25f};
      Vec3 fill = base;
      fill.x += (game.isGuest() ? 1 : -1) * (0.17f - 0.17f * game.power);
      r.box(fill, {0.34f * game.power, 0.020f, 0.014f}, pc,
            matEmissive({pc.r * 0.35f, pc.g * 0.35f, pc.b * 0.35f}, 0.6f));
    }
    if (std::fabs(game.spin) > 0.05f) {
      std::string s = game.spin < 0 ? "EFEITO ESQ" : "EFEITO DIR";
      r.text(s, Vec3{base.x, base.y + 0.055f, base.z}, 0.035f, {0.95f, 0.85f, 0.40f});
    }
  }

  void drawFx(Renderer& r) {
    for (auto& ring : game.rings) {
      float t = ring.age / 0.4f;
      float d = 0.06f + t * 0.30f * std::min(1.6f, ring.strength);
      Color rc{0.98f, 0.88f - t * 0.4f, 0.45f};
      r.ring(physToWorld(ring.x, ring.z, kTableY + 0.012f), d, rc,
             matEmissive({rc.r * 0.35f, rc.g * 0.35f, rc.b * 0.35f}, 0.6f));
    }
    for (auto& p : game.particles) {
      Vec3 pos = physToWorld(p.x, p.z, p.y);
      r.box(pos, {p.size, p.size, p.size}, p.color,
            matEmissive({p.color.r * 0.30f, p.color.g * 0.30f,
                         p.color.b * 0.30f}, 0.7f),
            p.life * 7.0f);
    }
  }

  template <typename WFn>
  void drawPanel(Renderer& r, WFn W) {
    // HUD limpa no alto, fixa: titulo, placar/turno, moedas, mensagem, forca.
    r.box(W(0, 2.06f, kMenuZ - 0.03f), {1.90f, 0.44f, 0.04f}, {0.07f, 0.09f, 0.13f});
    r.text("BILHAR VR", W(-0.62f, 2.19f, kMenuZ), 0.07f, {0.98f, 0.85f, 0.35f});
    {
      char coins[64];
      snprintf(coins, sizeof(coins), "MOEDAS %d", game.prog.coins);
      r.text(coins, W(0.66f, 2.19f, kMenuZ), 0.062f, {0.98f, 0.85f, 0.15f});
    }
    std::string line2;
    if (game.screen == kPlay) {
      char buf[160];
      const char* turn = game.myTurn() ? "SUA VEZ" : "VEZ DO ADVERSARIO";
      if (game.match.table.mode == bv::kFree) {
        snprintf(buf, sizeof(buf), "TREINO LIVRE   ENCACAPADAS %d   %s",
                 game.match.pocketedCount, turn);
      } else if (game.match.table.mode == bv::kPool8) {
        const char* g0 = game.match.group[0] < 0 ? "ABERTA" : game.match.group[0] == 0 ? "LISAS" : "LISTRADAS";
        const char* g1 = game.match.group[1] < 0 ? "ABERTA" : game.match.group[1] == 0 ? "LISAS" : "LISTRADAS";
        snprintf(buf, sizeof(buf), "POOL 8   VOCE %s X %s %s   %s", g0,
                 game.role == kVsAi ? "IA" : "OUTRO", g1, turn);
      } else {
        snprintf(buf, sizeof(buf), "%s   VOCE %d X %d %s   %s",
                 bv::modeName(game.match.table.mode),
                 game.match.score[game.myTurnIndex()],
                 game.match.score[1 - game.myTurnIndex()],
                 game.role == kVsAi ? "IA" : "OUTRO", turn);
      }
      line2 = buf;
    } else {
      char buf[128];
      snprintf(buf, sizeof(buf), "TACO %s   GIZ E ITENS NA LOJA",
               bv::kCueMaterials[game.prog.equipped].name);
      line2 = buf;
    }
    fitText(r, line2, W(0, 2.07f, kMenuZ), 1.80f, 0.052f, {0.92f, 0.94f, 0.96f});
    fitText(r, game.message, W(0, 1.97f, kMenuZ), 1.80f, 0.048f,
            {0.55f, 0.90f, 0.65f});
    if (game.screen == kPlay && game.aiming) {
      r.box(W(0, 1.875f, kMenuZ - 0.01f), {0.90f, 0.04f, 0.02f}, {0.10f, 0.11f, 0.14f});
      if (game.power > 0.01f) {
        Color pc{0.25f + game.power * 0.75f, 0.85f - game.power * 0.55f, 0.25f};
        r.box(W(-0.45f + 0.45f * game.power, 1.875f, kMenuZ),
             {0.90f * game.power, 0.03f, 0.02f}, pc);
      }
      r.text("FORCA", W(-0.62f, 1.875f, kMenuZ), 0.045f, {0.70f, 0.76f, 0.84f});
    } else if (game.screen == kPlay && game.role == kHost &&
               !game.guestConnected && !game.localIp.empty()) {
      fitText(r, "AGUARDANDO O OUTRO QUEST   IP " + game.localIp,
              W(0, 1.875f, kMenuZ), 1.80f, 0.045f, {0.98f, 0.85f, 0.15f});
    } else if (game.screen == kPlay) {
      fitText(r, "ANALOGICO GIRA/ZOOM   A/X REALIDADE AUMENTADA   B MENU",
              W(0, 1.875f, kMenuZ), 1.80f, 0.042f, {0.55f, 0.62f, 0.72f});
    }
  }

  template <typename WFn>
  void drawMenu(Renderer& r, WFn W) {
    auto items = menuItems();
    r.box(W(0, 1.06f, kMenuZ - 0.03f), {1.90f, 1.86f, 0.03f}, {0.04f, 0.08f, 0.13f});
    r.text("MENU PRINCIPAL", W(0, 1.94f, kMenuZ), 0.08f, {0.97f, 0.98f, 1.0f});
    for (size_t i = 0; i < items.size(); i++) {
      bool hover = hoverButton == (int)i;
      bool disabled = items[i].action == 7 && !passthroughAvailable;
      bool selected = items[i].action == 8 || items[i].action == 9 ||
                      (items[i].action == 7 && augmentedReality);
      if (hover && !disabled)
        r.box(W(0, items[i].y, kMenuZ - 0.012f),
              {kMenuW + 0.07f, kMenuH + 0.028f, 0.02f}, {0.98f, 0.85f, 0.15f});
      Color bg = disabled ? Color{0.10f, 0.11f, 0.13f}
                 : hover ? Color{0.16f, 0.50f, 0.30f}
                 : selected ? Color{0.12f, 0.30f, 0.34f}
                            : Color{0.10f, 0.14f, 0.20f};
      r.box(W(0, items[i].y, kMenuZ), {kMenuW, kMenuH, 0.035f}, bg);
      Color tc = disabled ? Color{0.45f, 0.48f, 0.52f}
                 : hover ? Color{1.0f, 0.95f, 0.70f}
                         : Color{0.92f, 0.94f, 0.96f};
      fitText(r, items[i].label, W(0, items[i].y, kMenuZ + 0.03f),
              kMenuW - 0.10f, 0.068f, tc);
    }
    {
      char foot[128];
      snprintf(foot, sizeof(foot), "MOEDAS %d - GATILHO ESCOLHE - ANALOGICO GIRA/ZOOM",
               game.prog.coins);
      fitText(r, foot, W(0, 0.17f, kMenuZ), 1.80f, 0.045f, {0.70f, 0.76f, 0.84f});
    }
  }

  template <typename WFn>
  void drawHelp(Renderer& r, WFn W) {
    r.box(W(0, 1.10f, kMenuZ - 0.03f), {1.95f, 1.70f, 0.03f}, {0.04f, 0.08f, 0.13f});
    r.text("AJUDA: CONTROLES", W(0, 1.86f, kMenuZ), 0.08f, {0.97f, 0.98f, 1.0f});
    const char* lines[] = {
        "GATILHO: APONTA E ESCOLHE NO MENU",
        "MIRA: APONTA PARA ONDE QUER TACAR",
        "TACADA: SEGURA O GATILHO, PUXA O TACO",
        "PARA TRAS E SOLTA",
        "NA TACADA, ANALOGICO ESQ/DIR: EFEITO",
        "FORA DA TACADA, ESQ/DIR: GIRA A MESA",
        "ANALOGICO CIMA/BAIXO: ZOOM",
        "CLIQUE NO ANALOGICO: VISTA ORIGINAL",
        "GRIP: REINICIA A PARTIDA",
        "A/X: REALIDADE AUMENTADA LIGA/DESLIGA",
        "B/Y: VOLTA AO MENU (PARTIDA FICA)",
        "2 JOGADORES: MESMA REDE WI-FI",
        "SOM SINTETIZADO: TACADA, BOLAS, CACAPA",
        "REALIDADE AUMENTADA: MESA NO SEU AMBIENTE",
        "MODELOS 3D CC0: MINT.GG (CREDITS.MD)",
    };
    for (int i = 0; i < 15; i++)
      fitText(r, lines[i], W(0, 1.70f - i * 0.100f, kMenuZ), 1.80f, 0.055f,
              {0.88f, 0.92f, 0.97f});
    r.text("GATILHO OU B/Y: VOLTAR", W(0, 0.30f, kMenuZ), 0.052f,
           {0.98f, 0.85f, 0.15f});
  }

  template <typename WFn>
  void drawShop(Renderer& r, WFn W) {
    char title[96];
    snprintf(title, sizeof(title), "LOJA   SALDO %d MOEDAS", game.prog.coins);
    r.text(title, W(0, 1.80f, kMenuZ + 0.03f), 0.062f, {0.98f, 0.85f, 0.35f});
    // Abas de categoria
    for (int c = 0; c < bv::kCatCount; c++) {
      bool active = c == shopCategory;
      bool hover = hoverShopTab == c;
      r.box(W(shopTabX(c), kShopTabY, kMenuZ), {0.36f, 0.11f, 0.035f},
            active ? Color{0.16f, 0.45f, 0.28f}
                   : hover ? Color{0.18f, 0.26f, 0.38f}
                           : Color{0.10f, 0.14f, 0.20f});
      r.text(bv::shopCategoryName(c), W(shopTabX(c), kShopTabY, kMenuZ + 0.03f),
             0.042f, active ? Color{1.0f, 0.95f, 0.70f}
                            : Color{0.92f, 0.94f, 0.96f});
    }
    // Itens da aba: nome/preco/estado + raridade/atributos, amostra visual.
    auto items = bv::shopItemsInCategory(shopCategory);
    for (size_t i = 0; i < items.size(); i++) {
      const bv::ShopItem& it = *items[i];
      float y = shopRowY((int)i);
      bool owned = game.prog.owns(it.id);
      const bv::ShopItem* eq = game.prog.equippedItem(it.category);
      bool equipped = eq && std::string(eq->id) == it.id;
      bool confirming = shopConfirmId == it.id;
      bool locked = it.category == bv::kCatCue &&
                    it.variant > game.prog.unlocked + 1;
      bool afford = game.prog.coins >= it.price;
      Color rowCol = confirming ? Color{0.55f, 0.36f, 0.08f}
                     : equipped ? Color{0.16f, 0.45f, 0.28f}
                     : hoverShopItem == (int)i ? Color{0.18f, 0.26f, 0.38f}
                                               : Color{0.10f, 0.14f, 0.20f};
      r.box(W(0, y, kMenuZ), {1.90f, 0.125f, 0.035f}, rowCol);
      // Amostra visual do item, com o material de verdade e luz ligada
      // so nela (o painel em volta segue sem iluminacao, legivel no AR).
      Color c1{it.color.r, it.color.g, it.color.b};
      Color c2{it.color2.r, it.color2.g, it.color2.b};
      r.setLit(true);
      if (it.category == bv::kCatCue) {
        Material cueMat = it.variant == 1 ? matWoodVarnish()
                          : it.variant == 0 ? matMatte(0.38f)
                          : it.variant == 6 ? matEmissive({0.05f, 0.10f, 0.13f}, 0.14f)
                                            : matMetal(0.28f);
        r.cueShaft(W(-0.88f, y, kMenuZ + 0.04f), W(-0.73f, y, kMenuZ + 0.04f),
                   0.030f, {0.88f, 0.76f, 0.55f}, matWoodVarnish());
        r.cueButt(W(-0.73f, y, kMenuZ + 0.04f), W(-0.58f, y, kMenuZ + 0.04f),
                  0.032f, c1, cueMat);
      } else if (it.category == bv::kCatChalk) {
        r.box(W(-0.73f, y, kMenuZ + 0.04f), {0.09f, 0.07f, 0.03f}, c1,
              matChalk());
        r.box(W(-0.73f, y + 0.04f, kMenuZ + 0.04f), {0.07f, 0.015f, 0.03f}, c2,
              matChalk());
      } else if (it.category == bv::kCatFelt) {
        r.box(W(-0.73f, y, kMenuZ + 0.04f), {0.26f, 0.09f, 0.03f}, c2,
              matWoodVarnish());
        r.box(W(-0.73f, y, kMenuZ + 0.055f), {0.20f, 0.06f, 0.03f}, c1,
              matFelt());
      } else if (it.category == bv::kCatBalls) {
        Material ballMat = it.variant == 3 ? matMetal(0.26f) : matResin();
        if (it.variant == 2)
          ballMat.emissive = {c1.r * 0.30f, c1.g * 0.30f, c1.b * 0.30f};
        r.sphere(W(-0.80f, y, kMenuZ + 0.05f), 0.085f, c1, ballMat);
        r.sphere(W(-0.66f, y, kMenuZ + 0.05f), 0.085f, c2, ballMat);
      } else {  // efeitos: tres faixas de particulas
        for (int k = 0; k < 3; k++) {
          Color pc = k % 2 ? c2 : c1;
          r.box(W(-0.84f + k * 0.11f, y + (k % 2 ? 0.025f : -0.025f),
                  kMenuZ + 0.04f),
                {0.045f, 0.045f, 0.03f}, pc,
                matEmissive({pc.r * 0.30f, pc.g * 0.30f, pc.b * 0.30f}, 0.7f),
                k * 0.6f);
        }
      }
      r.setLit(false);
      std::string state;
      if (confirming) state = "CLIQUE DE NOVO P/ CONFIRMAR";
      else if (equipped) state = "EQUIPADO";
      else if (owned) state = "POSSUO - CLIQUE P/ EQUIPAR";
      else if (locked) state = std::to_string(it.price) + " MOEDAS - BLOQUEADO";
      else if (!afford)
        state = std::to_string(it.price) + " MOEDAS - FALTAM " +
                std::to_string(it.price - game.prog.coins);
      else state = std::to_string(it.price) + " MOEDAS";
      std::string line1 = std::string(it.name) + "   " + state;
      std::string line2;
      if (it.category == bv::kCatCue) {
        const auto& m = bv::kCueMaterials[it.variant];
        char buf[128];
        snprintf(buf, sizeof(buf), "%s  FOR %d PRE %d EFE %d",
                 bv::rarityName(it.rarity), (int)(m.power * 100),
                 (int)(m.precision * 100), (int)(m.spin * 100));
        line2 = buf;
      } else {
        line2 = std::string(bv::rarityName(it.rarity)) + "  " + it.desc;
      }
      Color textCol = owned || afford ? Color{0.94f, 0.95f, 0.97f}
                                      : Color{0.62f, 0.66f, 0.72f};
      if (confirming) textCol = {1.0f, 0.92f, 0.60f};
      r.text(line1, W(0.16f, y + 0.028f, kMenuZ + 0.03f), 0.040f, textCol);
      r.text(line2, W(0.16f, y - 0.030f, kMenuZ + 0.03f), 0.034f,
             {0.72f, 0.78f, 0.86f});
    }
    r.text("MOEDAS SO JOGANDO. SEM DINHEIRO REAL. B VOLTA",
           W(0, 0.30f, kMenuZ + 0.03f), 0.036f, {0.70f, 0.76f, 0.84f});
  }
};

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
  bvaudio::Mixer mixer;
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
    std::strncpy(ici.applicationInfo.applicationName, "Bilhar VR",
                 XR_MAX_APPLICATION_NAME_SIZE - 1);
    ici.applicationInfo.applicationVersion = 2;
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
    app.modelTable = app.renderer.loadModel(assets, "models/snooker-table.mesh");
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
    bool usePassthrough = app.augmentedReality && app.passthroughAvailable;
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
          app.baseViewProj = matMul(proj, view);
          app.eyePos = {views[eye].pose.position.x,
                        views[eye].pose.position.y,
                        views[eye].pose.position.z};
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
        std::string(androidApp->activity->internalDataPath) + "/bilhar-progressao.txt";
    xr.app.game.loadProg();
  }
  if (!xr.init(androidApp)) {
    LOGE("Falha ao inicializar OpenXR");
    return;
  }
  LOGI("Bilhar VR iniciado");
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
