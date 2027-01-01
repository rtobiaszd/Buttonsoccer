// Futebol de Botao VR — APK OpenXR nativo para Meta Quest (sideload).
// Modos: contra IA, hospedar partida (host) e entrar em partida (guest)
// na mesma rede Wi-Fi, sem servidor externo. Fisica em physics.hpp
// (porte do prototipo WebXR), renderizacao em render.hpp, rede em net.hpp.
#define XR_USE_PLATFORM_ANDROID
#define XR_USE_GRAPHICS_API_OPENGL_ES
#include <EGL/egl.h>
#include <GLES3/gl3.h>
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

#include "net.hpp"
#include "physics.hpp"
#include "render.hpp"

namespace {

constexpr float kTableY = 0.78f;
constexpr float kTableZ = -1.18f;

double nowSec() {
  using namespace std::chrono;
  return duration_cast<duration<double>>(steady_clock::now().time_since_epoch()).count();
}

enum Mode { kMenu, kVsAi, kHostWait, kHostPlay, kGuestSearch, kGuestPlay };
enum Phase { kAim = 0, kMoving = 1, kGoalPause = 2, kAiWait = 3 };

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
  // Posicoes suavizadas para render (guest interpola pacotes)
  float renderX[13], renderZ[13];
  std::mt19937 rng{std::random_device{}()};
  // Feedback haptico: pulsos pendentes para o XrApp aplicar nos controles.
  // hand: 0 esquerda, 1 direita, -1 as duas.
  struct Pulse { int hand; float amplitude; float durationSec; };
  std::vector<Pulse> pulses;
  void pulse(int hand, float amplitude, float durationSec) {
    pulses.push_back({hand, amplitude, durationSec});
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
    for (size_t i = 0; i < match.bodies.size() && i < 13; i++) {
      renderX[i] = match.bodies[i].x;
      renderZ[i] = match.bodies[i].z;
    }
  }
  void resetMatch(const char* msg) {
    match.scorePlayer = 0;
    match.scoreAi = 0;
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

  // ---- rede ----
  std::string statePacket() {
    char buf[2048];
    int n = snprintf(buf, sizeof(buf), "FBVR1 STATE %d %d %d %d %d",
                     ++stateSeq, turn, (int)phase, match.scorePlayer, match.scoreAi);
    for (auto& b : match.bodies)
      n += snprintf(buf + n, sizeof(buf) - n, " %.4f %.4f %.4f %.4f", b.x, b.z, b.vx, b.vz);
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
      if (sa > match.scoreAi) { message = "GOOOL! VOCE MARCOU!"; pulse(-1, 1.0f, 0.35f); }
      else if (sp > match.scorePlayer) { message = "GOL DO ANFITRIAO"; pulse(-1, 0.55f, 0.18f); }
    }
    turn = newTurn;
    phase = (Phase)newPhase;
    match.scorePlayer = sp;
    match.scoreAi = sa;
    for (auto& b : match.bodies) {
      b.x = nextFloat(); b.z = nextFloat(); b.vx = nextFloat(); b.vz = nextFloat();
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
                fb::flick(b, dx, dz, power);
                phase = kMoving;
                turn = fb::kPlayer;  // proximo turno e do anfitriao
                message = "PETELECO DO OUTRO JOGADOR!";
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
          udp.sendPeer("FBVR1 JOIN");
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
      for (size_t i = 0; i < match.bodies.size() && i < 13; i++) {
        float dx = match.bodies[i].x - renderX[i];
        float dz = match.bodies[i].z - renderZ[i];
        if (dx * dx + dz * dz > 0.25f) { renderX[i] = match.bodies[i].x; renderZ[i] = match.bodies[i].z; }
        else { renderX[i] += dx * k; renderZ[i] += dz * k; }
      }
      return;
    }
    if (!authoritative() || mode == kHostWait) return;

    if (phase == kMoving) {
      int goal = fb::step(match, dt);
      if (goal >= 0) {
        phase = kGoalPause;
        phaseTimer = 1.7f;
        turn = (goal == fb::kPlayer) ? fb::kAi : fb::kPlayer;  // saida de quem sofreu
        if (mode == kVsAi)
          message = goal == fb::kPlayer ? "GOOOL! VOCE MARCOU!" : "GOL DA IA. BOLA NO CENTRO";
        else
          message = goal == fb::kPlayer ? "GOOOL! VOCE MARCOU!" : "GOL DO OUTRO JOGADOR";
        pulse(-1, goal == fb::kPlayer ? 1.0f : 0.55f, goal == fb::kPlayer ? 0.35f : 0.18f);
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
      }
    } else if (phase == kGoalPause) {
      fb::step(match, dt);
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
        fb::flick(b, dx, dz, power);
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
constexpr float kMenuW = 1.25f, kMenuH = 0.20f;
const MenuButton kButtons[3] = {
    {"JOGAR CONTRA A IA", kVsAi, 1.52f},
    {"CRIAR SALA (2 JOGADORES)", kHostWait, 1.28f},
    {"ENTRAR NA SALA", kGuestSearch, 1.04f},
};

struct HandInput {
  Ray ray;
  bool triggerDown = false, triggerPressed = false, triggerReleased = false;
  bool gripPressed = false, primaryPressed = false, secondaryPressed = false;
  float triggerValue = 0;
};

struct App {
  Game game;
  Renderer renderer;
  float yOffset = 0;  // deslocamento render (espaco LOCAL sem chao)
  int hoverButton = -1;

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
    float vx = wx, vz = wz - kTableZ;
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
    for (int i = 0; i < 3; i++)
      if (std::fabs(y - kButtons[i].y) <= kMenuH * 0.5f) return i;
    return -1;
  }

  void handleInput(const HandInput hands[2]) {
    hoverButton = -1;
    for (int h = 0; h < 2; h++) {
      const HandInput& in = hands[h];
      if (!in.ray.valid) continue;
      if (game.mode == kMenu) {
        int b = rayMenuButton(in.ray);
        if (b >= 0) {
          hoverButton = b;
          if (in.triggerPressed) {
            game.pulse(h, 0.5f, 0.05f);
            game.localIp = localIpAddress();
            game.startMode(kButtons[b].mode);
            return;
          }
        }
        continue;
      }
      if (in.secondaryPressed) {  // B/Y: voltar ao menu
        game.startMode(kMenu);
        return;
      }
      if (in.gripPressed || in.primaryPressed) game.requestReset();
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
            game.message = "PUXADA MUITO CURTA. TENTE DE NOVO";
          } else {
            float power = std::min(1.0f, len / 0.42f);
            game.localFlick(discId, dx, dz, power, h);
          }
        }
      }
    }
  }

  void drawScene(const HandInput hands[2]) {
    Renderer& r = renderer;
    auto W = [&](float x, float y, float z) { return Vec3{x, y + yOffset, z}; };
    // Sala simples
    r.box(W(0, -0.05f, -1.2f), {7, 0.1f, 7}, {0.13f, 0.14f, 0.17f});
    r.box(W(0, 1.6f, -3.6f), {7, 3.2f, 0.1f}, {0.10f, 0.12f, 0.16f});
    // Mesa
    r.box(W(0, kTableY - 0.035f, kTableZ), {2.05f, 0.07f, 3.05f}, {0.36f, 0.22f, 0.12f});
    r.box(W(0, kTableY + 0.002f, kTableZ), {fb::Field::kHalfWidth * 2 + 0.06f, 0.012f,
                                             fb::Field::kHalfLength * 2 + 0.30f},
          {0.05f, 0.42f, 0.18f});
    for (float sx : {-0.9f, 0.9f})
      for (float sz : {-1.35f, 1.35f})
        r.box(W(sx, kTableY / 2 - 0.03f, kTableZ + sz), {0.09f, kTableY - 0.06f, 0.09f},
              {0.24f, 0.15f, 0.09f});
    // Linhas do campo (em coords de visao: simetricas, nao precisam virar)
    float lineY = kTableY + 0.010f;
    Color white{0.95f, 0.97f, 0.98f};
    auto line = [&](float x, float z, float w, float d) {
      r.box(W(x, lineY, kTableZ + z), {w, 0.004f, d}, white);
    };
    line(0, 0, fb::Field::kHalfWidth * 2, 0.02f);
    line(-fb::Field::kHalfWidth, 0, 0.02f, fb::Field::kHalfLength * 2);
    line(fb::Field::kHalfWidth, 0, 0.02f, fb::Field::kHalfLength * 2);
    line(0, -fb::Field::kHalfLength, fb::Field::kHalfWidth * 2, 0.02f);
    line(0, fb::Field::kHalfLength, fb::Field::kHalfWidth * 2, 0.02f);
    r.ring(W(0, lineY, kTableZ), 0.62f, white);
    for (float side : {-1.0f, 1.0f}) {
      line(0, side * (fb::Field::kHalfLength - 0.34f), 0.84f, 0.02f);
      line(-0.42f, side * (fb::Field::kHalfLength - 0.17f), 0.02f, 0.34f);
      line(0.42f, side * (fb::Field::kHalfLength - 0.17f), 0.02f, 0.34f);
      // Traves, travessao e rede
      float gz = kTableZ + side * fb::Field::kHalfLength;
      float backZ = kTableZ + side * (fb::Field::kHalfLength + fb::Field::kGoalDepth);
      for (float sx : {-fb::Field::kGoalHalfWidth, fb::Field::kGoalHalfWidth}) {
        r.cyl(W(sx, kTableY + 0.09f, gz), {fb::Field::kPostRadius * 2, 0.18f, fb::Field::kPostRadius * 2}, white);
        r.beam(W(sx, kTableY + 0.18f, gz), W(sx, kTableY + 0.18f, backZ), 0.012f, {0.75f, 0.82f, 0.88f});
        r.beam(W(sx, kTableY + 0.01f, gz), W(sx, kTableY + 0.01f, backZ), 0.008f, {0.75f, 0.82f, 0.88f});
        r.cyl(W(sx, kTableY + 0.09f, backZ), {0.02f, 0.18f, 0.02f}, {0.75f, 0.82f, 0.88f});
      }
      r.box(W(0, kTableY + 0.18f, gz), {fb::Field::kGoalHalfWidth * 2 + 0.04f, 0.03f, 0.03f}, white);
      r.box(W(0, kTableY + 0.09f, backZ), {fb::Field::kGoalHalfWidth * 2, 0.18f, 0.012f},
            {0.55f, 0.62f, 0.70f});
    }
    // Botoes e bola
    for (size_t i = 0; i < game.match.bodies.size(); i++) {
      const fb::Body& b = game.match.bodies[i];
      Vec3 p = physToWorld(game.renderX[i], game.renderZ[i], kTableY);
      if (b.isBall) {
        r.sphere({p.x, p.y + b.r + 0.006f, p.z}, b.r * 2, {0.98f, 0.98f, 0.98f});
        r.sphere({p.x, p.y + b.r + 0.010f, p.z}, b.r * 1.15f, {0.08f, 0.08f, 0.10f});
        continue;
      }
      Color main = b.team == fb::kPlayer ? Color{0.15f, 0.38f, 0.95f} : Color{0.90f, 0.18f, 0.16f};
      Color trim = b.isGk ? Color{0.98f, 0.80f, 0.12f} : Color{0.95f, 0.95f, 0.95f};
      r.cyl({p.x, p.y + 0.020f, p.z}, {b.r * 2, 0.026f, b.r * 2}, main);
      r.cyl({p.x, p.y + 0.035f, p.z}, {b.r * 1.45f, 0.006f, b.r * 1.45f}, trim);
      r.cyl({p.x, p.y + 0.039f, p.z}, {b.r * 0.55f, 0.006f, b.r * 0.55f}, main);
    }
    // Mira: anel no botao + seta de direcao/forca
    if (game.aiming) {
      for (size_t i = 0; i < game.match.bodies.size(); i++) {
        const fb::Body& b = game.match.bodies[i];
        if (b.id != game.aimDiscId) continue;
        Vec3 p = physToWorld(game.renderX[i], game.renderZ[i], kTableY + 0.012f);
        r.ring(p, b.r * 2.7f, {0.98f, 0.85f, 0.15f});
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
        }
      }
    }
    // Placar / painel de mensagens
    r.box(W(0, 1.86f, -3.30f), {2.30f, 0.78f, 0.04f}, {0.04f, 0.08f, 0.13f});
    r.text("FUTEBOL DE BOTAO VR", W(0, 2.13f, -3.27f), 0.11f, {0.18f, 0.83f, 0.75f});
    char score[64];
    snprintf(score, sizeof(score), "AZUL %d X %d VERM", game.match.scorePlayer, game.match.scoreAi);
    r.text(score, W(0, 1.92f, -3.27f), 0.17f, {0.97f, 0.98f, 1.0f});
    r.text(game.message, W(0, 1.66f, -3.27f), 0.075f, {0.85f, 0.90f, 0.95f});
    if (game.mode == kHostWait || game.mode == kGuestSearch) {
      std::string info = game.mode == kHostWait
          ? "NO OUTRO QUEST: ENTRAR NA SALA"
          : "O OUTRO QUEST PRECISA CRIAR A SALA";
      r.text(info, W(0, 1.53f, -3.27f), 0.065f, {0.98f, 0.85f, 0.15f});
      if (!game.localIp.empty())
        r.text("SEU IP: " + game.localIp, W(0, 1.42f, -3.27f), 0.06f, {0.65f, 0.72f, 0.80f});
    } else if (game.mode != kMenu) {
      r.text("GRIP/A: REINICIAR   B/Y: MENU", W(0, 1.53f, -3.27f), 0.055f, {0.55f, 0.62f, 0.72f});
    }
    // Menu
    if (game.mode == kMenu) {
      r.text("ESCOLHA COM O GATILHO", W(0, 1.78f, kMenuZ), 0.09f, {0.97f, 0.98f, 1.0f});
      for (int i = 0; i < 3; i++) {
        Color bg = i == hoverButton ? Color{0.10f, 0.45f, 0.42f} : Color{0.08f, 0.16f, 0.24f};
        r.box(W(0, kButtons[i].y, kMenuZ), {kMenuW, kMenuH, 0.03f}, bg);
        r.text(kButtons[i].label, W(0, kButtons[i].y, kMenuZ + 0.02f), 0.085f,
               {0.97f, 0.98f, 1.0f});
      }
      r.text("DOIS JOGADORES: MESMA REDE WI-FI", W(0, 0.84f, kMenuZ), 0.06f,
             {0.65f, 0.72f, 0.80f});
    }
    // Raios dos controles
    for (int h = 0; h < 2; h++) {
      if (!hands[h].ray.valid) continue;
      Vec3 o = hands[h].ray.origin;
      o.y += yOffset;
      Vec3 end = o + hands[h].ray.dir * 3.0f;
      float px, pz;
      if (rayToTable(hands[h].ray, px, pz)) {
        Vec3 tp = physToWorld(px, pz, kTableY + 0.01f);
        end = tp;
      }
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

struct XrApp {
  App app;
  XrInstance instance = XR_NULL_HANDLE;
  XrSystemId system = XR_NULL_SYSTEM_ID;
  XrSession session = XR_NULL_HANDLE;
  XrSpace refSpace = XR_NULL_HANDLE;
  XrActionSet actionSet = XR_NULL_HANDLE;
  XrAction aimAction = XR_NULL_HANDLE, triggerAction = XR_NULL_HANDLE,
           squeezeAction = XR_NULL_HANDLE, primaryAction = XR_NULL_HANDLE,
           secondaryAction = XR_NULL_HANDLE, hapticAction = XR_NULL_HANDLE;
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
    bool hasGles = false, hasLocalFloor = false;
    for (auto& e : exts) {
      if (std::strcmp(e.extensionName, XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME) == 0) hasGles = true;
      if (std::strcmp(e.extensionName, XR_EXT_LOCAL_FLOOR_EXTENSION_NAME) == 0) hasLocalFloor = true;
    }
    if (!hasGles) { LOGE("XR_KHR_opengl_es_enable ausente"); return false; }
    std::vector<const char*> enabled = {XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME};
    if (hasLocalFloor) enabled.push_back(XR_EXT_LOCAL_FLOOR_EXTENSION_NAME);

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
    glGenFramebuffers(1, &framebuffer);
    app.game.localIp = localIpAddress();
    return true;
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
    app.handleInput(hands);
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

    XrCompositionLayerProjection layer{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    XrCompositionLayerProjectionView layerViews[2]{};
    const XrCompositionLayerBaseHeader* layers[1] = {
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
          glClearColor(0.05f, 0.06f, 0.09f, 1.0f);
          glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

          Mat4 proj = projectionFromFov(views[eye].fov, 0.05f, 50.0f);
          Mat4 view = viewFromPose(views[eye].pose);
          app.renderer.beginFrame(matMul(proj, view));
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
    endInfo.layerCount = haveLayer ? 1 : 0;
    endInfo.layers = haveLayer ? layers : nullptr;
    xrEndFrame(session, &endInfo);
  }

  void shutdown() {
    app.game.udp.close();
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
