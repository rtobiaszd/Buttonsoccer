// Bilhar VR — fisica e regras puras (sem OpenXR/Android), testaveis no host.
// Modos: sinuca brasileira, pool 8-ball, carambola 3 tabelas e treino livre.
// Jogo original; regras simplificadas mas coerentes por modo.
#pragma once
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace bv {

constexpr float kHalfW = 0.71f;    // meia largura da area de jogo (m)
constexpr float kHalfL = 1.42f;    // meia comprimento
constexpr float kBallR = 0.0286f;  // raio da bola (57 mm de diametro)
constexpr float kPocketR = 0.062f; // raio de captura da cacapa
constexpr float kCushionRest = 0.72f;
constexpr float kBallRest = 0.96f;
constexpr float kRollDecel = 0.55f;  // m/s^2 de atrito de rolamento
constexpr float kStopSpeed = 0.012f;
constexpr float kMaxShotSpeed = 4.2f;

enum Mode { kSinuca = 0, kPool8 = 1, kCarom = 2, kFree = 3 };
inline const char* modeName(int m) {
  switch (m) {
    case kSinuca: return "SINUCA BRASILEIRA";
    case kPool8: return "POOL 8-BALL";
    case kCarom: return "CARAMBOLA 3 TABELAS";
    default: return "TREINO LIVRE";
  }
}

struct Ball {
  int id = 0;        // 0 = branca (tacadeira)
  int number = 0;    // numero impresso (0 branca)
  float x = 0, z = 0, vx = 0, vz = 0;
  float spin = 0;    // efeito lateral (-1..1), curva a trajetoria
  float roll = 0;    // rotacao visual acumulada
  bool active = true;
  float speed() const { return std::hypot(vx, vz); }
};

// Cores classicas por numero (genericas, sem marcas).
struct RGB { float r, g, b; };
inline RGB ballColor(int number, int mode) {
  if (mode == kCarom) {
    if (number == 0) return {0.96f, 0.95f, 0.92f};  // branca
    if (number == 1) return {0.98f, 0.82f, 0.15f};  // amarela
    return {0.80f, 0.08f, 0.10f};                    // vermelha
  }
  static const RGB kColors[16] = {
      {0.96f,0.95f,0.92f}, // 0 branca
      {0.98f,0.80f,0.10f}, // 1 amarela
      {0.10f,0.25f,0.85f}, // 2 azul
      {0.85f,0.10f,0.12f}, // 3 vermelha
      {0.45f,0.15f,0.65f}, // 4 roxa
      {0.95f,0.45f,0.08f}, // 5 laranja
      {0.08f,0.50f,0.25f}, // 6 verde
      {0.55f,0.12f,0.18f}, // 7 bordo
      {0.08f,0.08f,0.09f}, // 8 preta
      {0.98f,0.80f,0.10f}, {0.10f,0.25f,0.85f}, {0.85f,0.10f,0.12f},
      {0.45f,0.15f,0.65f}, {0.95f,0.45f,0.08f}, {0.08f,0.50f,0.25f},
      {0.55f,0.12f,0.18f}};
  return kColors[std::max(0, std::min(15, number))];
}
inline bool isStripe(int number) { return number >= 9 && number <= 15; }

// Eventos de uma tacada (para regras, animacoes e som/haptico futuros).
struct ShotEvents {
  std::vector<int> pocketed;      // numeros encaçapados (0 = branca)
  int firstContact = -1;          // primeira bola tocada pela branca
  bool hitRed = false, hitYellow = false;  // carambola
  int cushions = 0;               // tabelas da branca na tacada
  int cushionsBeforeSecond = -1;  // tabelas antes do 2o contato (carambola)
  float maxImpact = 0;            // maior impacto bola-bola (m/s relativo)
  struct Impact { float x, z, strength; };
  std::vector<Impact> impacts;         // bola-bola (limpos a cada passo)
  std::vector<Impact> cushionImpacts;  // bola-tabela idem, p/ som/haptico
  void clear() { *this = ShotEvents(); }
};

struct Table {
  int mode = kSinuca;
  std::vector<Ball> balls;
  ShotEvents ev;
  bool shotActive = false;
  int caromContacts = 0;

  bool hasPockets() const { return mode != kCarom; }
  Ball& cue() { return balls[0]; }
  const Ball& cue() const { return balls[0]; }
  int activeObjects() const {
    int n = 0;
    for (auto& b : balls) if (b.id != 0 && b.active) n++;
    return n;
  }
  bool allStopped() const {
    for (auto& b : balls) if (b.active && b.speed() > 0.001f) return false;
    return true;
  }

  void setup(int m) {
    mode = m;
    balls.clear();
    ev.clear();
    shotActive = false;
    auto add = [&](int number, float x, float z) {
      Ball b; b.id = (int)balls.size(); b.number = number; b.x = x; b.z = z;
      balls.push_back(b);
    };
    if (mode == kCarom) {
      add(0, -0.35f, -0.71f);   // branca
      add(1, 0.35f, -0.71f);    // amarela
      add(2, 0.0f, 0.71f);      // vermelha
      return;
    }
    add(0, 0.0f, -kHalfL * 0.5f);  // branca na saida
    // Triangulo no fundo oposto (15 bolas; sinuca usa as mesmas 15 numeradas).
    const int order[15] = {1, 9, 2, 8, 10, 3, 11, 4, 12, 5, 13, 6, 14, 7, 15};
    float apexZ = kHalfL * 0.5f;
    float dx = kBallR * 2.02f, dz = kBallR * 1.76f;
    int idx = 0;
    for (int row = 0; row < 5; row++)
      for (int i = 0; i <= row; i++) {
        float x = (i - row * 0.5f) * dx;
        float z = apexZ + row * dz;
        add(order[idx++], x, z);
      }
  }

  // Tacada: direcao unitaria (dx,dz), forca 0..1, efeito lateral -1..1.
  void shoot(float dx, float dz, float power, float spin, float powerScale = 1.0f) {
    float len = std::hypot(dx, dz);
    if (len < 1e-6f || !cue().active) return;
    float speed = (0.35f + power * (kMaxShotSpeed - 0.35f)) * powerScale;
    cue().vx = dx / len * speed;
    cue().vz = dz / len * speed;
    cue().spin = std::max(-1.0f, std::min(1.0f, spin));
    ev.clear();
    caromContacts = 0;
    shotActive = true;
  }

  void respotCue() {
    cue().active = true;
    cue().vx = cue().vz = cue().spin = 0;
    cue().x = 0; cue().z = -kHalfL * 0.5f;
    // Se houver bola no ponto, desloca para o lado ate liberar.
    for (int tries = 0; tries < 20; tries++) {
      bool blocked = false;
      for (auto& b : balls) {
        if (b.id == 0 || !b.active) continue;
        if (std::hypot(b.x - cue().x, b.z - cue().z) < kBallR * 2.2f) blocked = true;
      }
      if (!blocked) break;
      cue().x += kBallR * 2.4f;
      if (cue().x > kHalfW - kBallR) cue().x = -kHalfW + kBallR;
    }
  }

  static bool nearPocket(float x, float z) {
    const float px[6] = {-kHalfW, kHalfW, -kHalfW, kHalfW, -kHalfW, kHalfW};
    const float pz[6] = {-kHalfL, -kHalfL, 0, 0, kHalfL, kHalfL};
    for (int i = 0; i < 6; i++)
      if (std::hypot(x - px[i], z - pz[i]) < kPocketR) return true;
    return false;
  }

  // Avanca a fisica; retorna true quando a tacada termina (tudo parado).
  bool step(float dt) {
    int sub = std::max(1, (int)std::ceil(dt / (1.0f / 480.0f)));
    float h = dt / sub;
    for (int s = 0; s < sub; s++) substep(h);
    if (shotActive && allStopped()) {
      shotActive = false;
      for (auto& b : balls) { b.vx = b.vz = b.spin = 0; }
      return true;
    }
    return false;
  }

  void substep(float h) {
    for (auto& b : balls) {
      if (!b.active) continue;
      float sp = b.speed();
      if (sp > 0) {
        // Efeito lateral: acelera perpendicular ao movimento, decaindo.
        if (b.spin != 0) {
          float px = -b.vz / sp, pz = b.vx / sp;
          float curve = b.spin * 0.55f;
          b.vx += px * curve * h;
          b.vz += pz * curve * h;
          b.spin *= std::max(0.0f, 1.0f - h * 0.9f);
        }
        float ns = std::max(0.0f, sp - kRollDecel * h);
        if (ns < kStopSpeed) ns = 0;
        float scale = sp > 0 ? ns / sp : 0;
        b.vx *= scale; b.vz *= scale;
        b.x += b.vx * h;
        b.z += b.vz * h;
        b.roll += ns * h / kBallR;
      }
      // Cacapas
      if (hasPockets() && nearPocket(b.x, b.z)) {
        b.active = false;
        b.vx = b.vz = 0;
        if (shotActive) ev.pocketed.push_back(b.number);
        continue;
      }
      // Tabelas (com boca das cacapas liberada nos cantos/meio)
      // Retorna a velocidade de chegada na tabela (0 = nao bateu).
      auto cushion = [&](float& pos, float& vel, float limit) {
        if (pos < -limit) { pos = -limit; if (vel < 0) { float s = -vel; vel = s * kCushionRest; return s; } }
        if (pos > limit) { pos = limit; if (vel > 0) { float s = vel; vel = -s * kCushionRest; return s; } }
        return 0.0f;
      };
      float cushionSpeed = std::max(cushion(b.x, b.vx, kHalfW - kBallR),
                                    cushion(b.z, b.vz, kHalfL - kBallR));
      if (cushionSpeed > 0) {
        if (b.id == 0 && shotActive) ev.cushions++;
        if (shotActive && cushionSpeed > 0.30f)
          ev.cushionImpacts.push_back({b.x, b.z, cushionSpeed});
      }
    }
    // Colisoes bola-bola (massas iguais, elasticas com restituicao)
    for (size_t i = 0; i < balls.size(); i++) {
      if (!balls[i].active) continue;
      for (size_t j = i + 1; j < balls.size(); j++) {
        if (!balls[j].active) continue;
        Ball& a = balls[i]; Ball& c = balls[j];
        float dx = c.x - a.x, dz = c.z - a.z;
        float d2 = dx * dx + dz * dz;
        float minD = kBallR * 2;
        if (d2 >= minD * minD || d2 < 1e-12f) continue;
        float d = std::sqrt(d2);
        float nx = dx / d, nz = dz / d;
        float overlap = (minD - d) * 0.5f;
        a.x -= nx * overlap; a.z -= nz * overlap;
        c.x += nx * overlap; c.z += nz * overlap;
        float rvx = c.vx - a.vx, rvz = c.vz - a.vz;
        float vn = rvx * nx + rvz * nz;
        if (vn >= 0) continue;
        float impulse = -(1.0f + kBallRest) * vn * 0.5f;
        a.vx -= impulse * nx; a.vz -= impulse * nz;
        c.vx += impulse * nx; c.vz += impulse * nz;
        if (shotActive) {
          float strength = -vn;
          ev.maxImpact = std::max(ev.maxImpact, strength);
          if (strength > 0.25f)
            ev.impacts.push_back({(a.x + c.x) * 0.5f, (a.z + c.z) * 0.5f, strength});
          // Contatos da branca
          int other = -1;
          if (a.id == 0) other = c.number;
          if (c.id == 0) other = a.number;
          if (other >= 0) {
            if (ev.firstContact < 0) ev.firstContact = other;
            if (mode == kCarom) {
              bool isNew = (other == 1 && !ev.hitYellow) || (other == 2 && !ev.hitRed);
              if (other == 1) ev.hitYellow = true;
              if (other == 2) ev.hitRed = true;
              if (isNew) {
                caromContacts++;
                if (caromContacts == 2) ev.cushionsBeforeSecond = ev.cushions;
              }
            }
          }
        }
      }
    }
  }
};

// ---------- Regras por modo ----------
struct Match {
  Table table;
  int turn = 0;            // 0 = jogador/host, 1 = IA/guest
  int score[2] = {0, 0};
  int group[2] = {-1, -1}; // pool: 0 lisas, 1 listradas
  bool over = false;
  int winner = -1;
  std::string message;
  int pocketedCount = 0;   // treino livre

  void start(int mode) {
    table.setup(mode);
    turn = 0; score[0] = score[1] = 0;
    group[0] = group[1] = -1;
    over = false; winner = -1; pocketedCount = 0;
    message = "SUA VEZ. MIRE E TAQUE!";
  }

  // Resolve o fim da tacada; retorna texto do resultado.
  std::string resolveShot() {
    const ShotEvents& ev = table.ev;
    int me = turn, opp = 1 - turn;
    bool scratch = false;
    std::vector<int> objs;
    for (int n : ev.pocketed) {
      if (n == 0) scratch = true;
      else objs.push_back(n);
    }
    std::string msg;
    bool keepTurn = false;

    if (table.mode == kFree) {
      pocketedCount += (int)objs.size();
      if (scratch) table.respotCue();
      if (table.activeObjects() == 0) {
        table.setup(kFree);
        msg = "MESA LIMPA! BOLAS REPOSTAS";
      } else {
        msg = objs.empty() ? "TREINO LIVRE" : "ENCACAPOU!";
      }
      message = msg;
      return msg;
    }

    if (table.mode == kCarom) {
      bool point = ev.hitRed && ev.hitYellow && ev.cushionsBeforeSecond >= 3;
      if (point) {
        score[me]++;
        keepTurn = true;
        msg = "CARAMBOLA! PONTO SEU";
        if (score[me] >= 5) { over = true; winner = me; msg = "FIM: VITORIA NA CARAMBOLA!"; }
      } else if (ev.hitRed && ev.hitYellow) {
        msg = "FALTOU TABELA (3 ANTES DA 2A BOLA)";
      } else {
        msg = "SEM PONTO";
      }
      // Branca/amarela trocam de papel visualmente: mantem a branca como tacadeira.
      if (!keepTurn && !over) turn = opp;
      message = msg;
      return msg;
    }

    if (table.mode == kSinuca) {
      int pts = 0;
      for (int n : objs) pts += n;  // pontos pelo numero da bola
      if (scratch) {
        score[me] = std::max(0, score[me] - 4);
        table.respotCue();
        msg = "FALTA: BRANCA ENCACAPADA (-4)";
      } else if (pts > 0) {
        score[me] += pts;
        keepTurn = true;
        msg = "ENCACAPOU! +" + std::to_string(pts) + " PONTOS";
      } else if (ev.firstContact < 0) {
        score[me] = std::max(0, score[me] - 4);
        msg = "FALTA: NAO TOCOU EM BOLA (-4)";
      } else {
        msg = "SEM ENCACAPAR";
      }
      if (table.activeObjects() == 0) {
        over = true;
        winner = score[0] == score[1] ? -1 : (score[0] > score[1] ? 0 : 1);
        msg = winner < 0 ? "FIM: EMPATE!" : "FIM DE JOGO!";
      } else if (!keepTurn) {
        turn = opp;
      }
      message = msg;
      return msg;
    }

    // Pool 8-ball
    bool pocketed8 = false;
    for (int n : objs) if (n == 8) pocketed8 = true;
    int myRemaining = 0;
    if (group[me] >= 0) {
      for (auto& b : table.balls) {
        if (!b.active || b.number == 0 || b.number == 8) continue;
        if ((isStripe(b.number) ? 1 : 0) == group[me]) myRemaining++;
      }
    }
    if (pocketed8) {
      bool legal = group[me] >= 0 && myRemaining == 0 && !scratch;
      over = true;
      winner = legal ? me : opp;
      msg = legal ? "BOLA 8! VITORIA!" : "BOLA 8 ANTES DA HORA. DERROTA";
      message = msg;
      return msg;
    }
    // Define grupos na primeira bola encaçapada (mesa aberta ate la)
    if (group[me] < 0 && !objs.empty() && !scratch) {
      group[me] = isStripe(objs[0]) ? 1 : 0;
      group[opp] = 1 - group[me];
    }
    bool ownPocketed = false;
    for (int n : objs) {
      if (group[me] < 0 || (isStripe(n) ? 1 : 0) == group[me]) ownPocketed = true;
    }
    if (scratch) {
      table.respotCue();
      msg = "FALTA: BRANCA ENCACAPADA";
    } else if (ev.firstContact < 0) {
      msg = "FALTA: NAO TOCOU EM BOLA";
    } else if (group[me] >= 0 && ev.firstContact != 8 &&
               (isStripe(ev.firstContact) ? 1 : 0) != group[me] && myRemaining > 0) {
      msg = "FALTA: TOCOU NA BOLA DO OUTRO";
    } else if (ownPocketed) {
      keepTurn = true;
      msg = "ENCACAPOU! CONTINUE";
    } else {
      msg = objs.empty() ? "SEM ENCACAPAR" : "ENCACAPOU A DO OUTRO";
    }
    if (!keepTurn) turn = opp;
    message = msg;
    return msg;
  }
};

// ---------- IA simples: mira na cacapa mais viavel ----------
struct AiShot { float dx, dz, power; bool valid = false; };
inline AiShot aiChooseShot(const Match& m, float errorRad) {
  AiShot best;
  const Ball& cue = m.table.cue();
  float bestScore = -1e9f;
  const float px[6] = {-kHalfW, kHalfW, -kHalfW, kHalfW, -kHalfW, kHalfW};
  const float pz[6] = {-kHalfL, -kHalfL, 0, 0, kHalfL, kHalfL};
  for (auto& b : m.table.balls) {
    if (!b.active || b.id == 0) continue;
    if (m.table.mode == kPool8 && m.group[1] >= 0) {
      bool mine = b.number == 8
          ? true
          : (isStripe(b.number) ? 1 : 0) == m.group[1];
      // So mira na 8 se nao restar bola do grupo
      if (b.number == 8) {
        for (auto& o : m.table.balls)
          if (o.active && o.number != 0 && o.number != 8 &&
              (isStripe(o.number) ? 1 : 0) == m.group[1]) mine = false;
      }
      if (!mine) continue;
    }
    if (m.table.mode == kCarom) {
      // Mira direto na vermelha com forca media (carambola da IA e simples).
      float dx = b.x - cue.x, dz = b.z - cue.z;
      float d = std::hypot(dx, dz);
      if (b.number != 2 || d < 1e-6f) continue;
      float ang = std::atan2(dz, dx) + errorRad;
      best = {std::cos(ang), std::sin(ang), 0.55f, true};
      return best;
    }
    for (int p = 0; p < 6; p++) {
      // Ponto fantasma: branca deve tocar a bola na linha bola->cacapa.
      float bx = b.x - px[p], bz = b.z - pz[p];
      float bd = std::hypot(bx, bz);
      if (bd < 1e-6f) continue;
      float gx = b.x + bx / bd * kBallR * 2;
      float gz = b.z + bz / bd * kBallR * 2;
      float dx = gx - cue.x, dz = gz - cue.z;
      float d = std::hypot(dx, dz);
      if (d < 1e-6f) continue;
      // Angulo de corte: quanto mais reto, melhor.
      float cut = (dx / d) * (-bx / bd) + (dz / d) * (-bz / bd);
      float score = cut * 2.0f - d * 0.35f - bd * 0.45f;
      if (score > bestScore) {
        bestScore = score;
        float ang = std::atan2(dz, dx) + errorRad;
        float power = std::max(0.25f, std::min(0.85f, 0.25f + (d + bd) * 0.22f));
        best = {std::cos(ang), std::sin(ang), power, true};
      }
    }
  }
  if (!best.valid) {  // sem alvo: tacada fraca para frente
    best = {0, 1, 0.35f, true};
  }
  return best;
}

// ---------- Progressao compartilhada (moedas e materiais de taco) ----------
// Mesma escada do futebol de botao, pensando em carteira unica futura.
// Sem compra com dinheiro real: moedas so jogando.
struct CueMaterial {
  const char* name;
  int cost;
  float power, precision, spin;  // 0..1 atributos exibidos
  RGB color;
};
inline const CueMaterial kCueMaterials[8] = {
    {"PLASTICO", 0,     0.30f, 0.35f, 0.25f, {0.75f, 0.78f, 0.82f}},
    {"MADEIRA",  150,   0.40f, 0.45f, 0.35f, {0.62f, 0.42f, 0.24f}},
    {"BRONZE",   400,   0.50f, 0.52f, 0.45f, {0.72f, 0.45f, 0.25f}},
    {"PRATA",    900,   0.58f, 0.62f, 0.55f, {0.85f, 0.87f, 0.90f}},
    {"OURO",     1800,  0.66f, 0.70f, 0.65f, {0.95f, 0.76f, 0.25f}},
    {"PLATINA",  3500,  0.74f, 0.78f, 0.74f, {0.80f, 0.88f, 0.92f}},
    {"DIAMANTE", 6500,  0.84f, 0.88f, 0.84f, {0.65f, 0.90f, 0.98f}},
    {"TITANIO",  11000, 0.95f, 0.96f, 0.95f, {0.55f, 0.58f, 0.65f}},
};
constexpr int kCueMaterialCount = 8;

struct Progression {
  int coins = 0;
  int unlocked = 0;
  int equipped = 0;
  void award(int n) { coins += std::max(0, n); }
  bool buyNext() {
    if (unlocked + 1 >= kCueMaterialCount) return false;
    int cost = kCueMaterials[unlocked + 1].cost;
    if (coins < cost) return false;
    coins -= cost;
    unlocked++;
    equipped = unlocked;
    return true;
  }
  bool equip(int i) {
    if (i < 0 || i > unlocked) return false;
    equipped = i;
    return true;
  }
  // Escala de forca da tacada: plastico 1.00 -> titanio ~1.13 (equilibrado).
  float powerScale() const {
    return 1.0f + (kCueMaterials[equipped].power - 0.30f) * 0.20f;
  }
  // Erro de mira da IA/humano assistido: precisao maior, menos desvio.
  float aimErrorScale() const {
    return 1.15f - kCueMaterials[equipped].precision * 0.35f;
  }
};

inline float clampZoom(float z) { return std::max(0.65f, std::min(1.7f, z)); }

}  // namespace bv
