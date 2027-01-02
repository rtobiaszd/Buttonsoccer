// Fisica 2D do futebol de botao — 11x11 (10 botoes + goleiro-bloco),
// mesa maior nas proporcoes oficiais (CBFM) adaptadas ao VR e bola-disco
// achatada com bisel (nao esfera). Sem dependencias.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace fb {

struct Field {
  // Campo jogavel 1,76 x 2,64 m (oficial 1 toque: 1,40 x 2,00; ampliado
  // proporcionalmente para leitura/conforto em VR), altura da mesa 78 cm.
  static constexpr float kHalfWidth = 0.88f;
  static constexpr float kHalfLength = 1.32f;
  static constexpr float kGoalHalfWidth = 0.24f;
  static constexpr float kGoalDepth = 0.14f;
  static constexpr float kPostRadius = 0.018f;
};
static constexpr float kDiscR = 0.050f;    // botao (oficial ate 6 cm; VR le maior)
static constexpr float kGkHalfW = 0.085f;  // goleiro-bloco: 17 x 5,6 cm
static constexpr float kGkHalfD = 0.028f;
static constexpr float kBallR = 0.026f;    // disco-bola (oficial 1 cm; VR le maior)

enum Team : int { kPlayer = 0, kAi = 1, kBallTeam = 2 };  // kAi = vermelho (IA ou 2o jogador)

struct Body {
  int id = 0;
  int team = kPlayer;
  bool isBall = false;
  bool isGk = false;
  int number = 0;  // 1..11 (goleiro = 1)
  float x = 0, z = 0, vx = 0, vz = 0;
  float r = kDiscR, mass = 2.4f;
  float halfW = 0, halfD = 0;  // goleiro-bloco (retangulo alinhado aos eixos)
  float angle = 0, spin = 0;   // rotacao visual do disco-bola/botoes
  float homeX = 0, homeZ = 0;
};

struct Impact {
  float x, z;        // ponto do choque (coords da fisica)
  float strength;    // 0..~1 pela velocidade relativa
  bool ball;         // envolveu a bola-disco
};

struct Match {
  std::vector<Body> bodies;  // 11 azuis, 11 vermelhos intercalados + bola por ultimo
  int ballIndex = 22;
  int scorePlayer = 0, scoreAi = 0;
  int lastGoal = -1;  // -1 nenhum, kPlayer/kAi quem marcou
  int material[2] = {0, 0};  // material equipado por time (progressao)
  int lastTouchTeam = -1;    // ultimo time que tocou na bola (efeito/curva)
  std::vector<Impact> impacts;  // choques do ultimo step (animacao)
  Body& ball() { return bodies[ballIndex]; }
  const Body& ball() const { return bodies[ballIndex]; }
};

// Formacao 4-4-2 do azul (defende z positivo, ataca z negativo).
inline Match createMatch() {
  Match m;
  const float shape[11][2] = {
      {0.0f, 1.16f},                                            // goleiro-bloco
      {-0.62f, 0.90f}, {-0.21f, 0.94f}, {0.21f, 0.94f}, {0.62f, 0.90f},   // defesa
      {-0.62f, 0.50f}, {-0.21f, 0.54f}, {0.21f, 0.54f}, {0.62f, 0.50f},   // meio
      {-0.28f, 0.15f}, {0.28f, 0.15f},                                     // ataque
  };
  int id = 0;
  for (int i = 0; i < 11; i++) {
    for (int t = 0; t < 2; t++) {
      Body b; b.id = id++; b.team = t; b.isGk = (i == 0); b.number = i + 1;
      float s = t == kPlayer ? 1.0f : -1.0f;
      b.x = b.homeX = s * shape[i][0];
      b.z = b.homeZ = s * shape[i][1];
      if (b.isGk) {
        b.r = kGkHalfW; b.halfW = kGkHalfW; b.halfD = kGkHalfD; b.mass = 3.6f;
      } else {
        b.r = kDiscR; b.mass = 2.4f;
      }
      m.bodies.push_back(b);
    }
  }
  Body b; b.id = id; b.team = kBallTeam; b.isBall = true;
  b.r = kBallR; b.mass = 0.35f;  // disco leve de polietileno
  m.ballIndex = (int)m.bodies.size();
  m.bodies.push_back(b);
  return m;
}

inline void resetPositions(Match& m) {
  for (auto& b : m.bodies) {
    b.x = b.homeX; b.z = b.homeZ; b.vx = 0; b.vz = 0; b.spin = 0;
  }
  m.lastGoal = -1;
  m.impacts.clear();
}

inline float speed(const Body& b) { return std::hypot(b.vx, b.vz); }
inline bool allStopped(const Match& m, float eps = 0.012f) {
  for (auto& b : m.bodies) if (speed(b) >= eps) return false;
  return true;
}
inline void stopAll(Match& m) { for (auto& b : m.bodies) { b.vx = 0; b.vz = 0; } }

// ---- progressao de materiais dos botoes ----
// Ranking: plastico -> madeira -> bronze -> prata -> ouro -> platina ->
// diamante -> titanio. Atributos 1..10; efeitos pequenos e equilibrados.
struct Material {
  const char* name;
  int cost;  // moedas para desbloquear (sequencial)
  int power, precision, slide, defense, curve;
};
static constexpr Material kMaterials[8] = {
    {"PLASTICO", 0,     3, 4, 4, 3, 2},
    {"MADEIRA",  150,   4, 5, 4, 4, 3},
    {"BRONZE",   400,   5, 5, 5, 5, 4},
    {"PRATA",    900,   6, 6, 6, 5, 5},
    {"OURO",     1800,  7, 7, 6, 6, 6},
    {"PLATINA",  3500,  7, 8, 7, 7, 7},
    {"DIAMANTE", 6500,  8, 9, 8, 8, 8},
    {"TITANIO",  11000, 9, 9, 8, 9, 9},
};
static constexpr int kMaterialCount = 8;
inline const Material& materialAt(int idx) {
  return kMaterials[std::max(0, std::min(kMaterialCount - 1, idx))];
}
// Multiplayer: diferenca efetiva de material limitada a 2 niveis (equilibrio).
inline int effectiveMaterial(int mine, int opponent, bool multiplayer) {
  mine = std::max(0, std::min(kMaterialCount - 1, mine));
  if (!multiplayer) return mine;
  return std::min(mine, std::max(0, std::min(kMaterialCount - 1, opponent)) + 2);
}

struct Progression {
  int coins = 0;
  int unlocked = 0;   // maior indice desbloqueado
  int equipped = 0;
  void earn(int amount) { if (amount > 0) coins += amount; }
  bool canBuyNext() const {
    return unlocked + 1 < kMaterialCount && coins >= kMaterials[unlocked + 1].cost;
  }
  bool buyNext() {
    if (!canBuyNext()) return false;
    coins -= kMaterials[unlocked + 1].cost;
    unlocked++;
    equipped = unlocked;
    return true;
  }
  bool equip(int idx) {
    if (idx < 0 || idx > unlocked) return false;
    equipped = idx;
    return true;
  }
};
// Recompensas em moedas (sem dinheiro real, sem anuncios).
static constexpr int kCoinsGoal = 10;
static constexpr int kCoinsWin = 50;
static constexpr int kCoinsDraw = 20;
static constexpr int kCoinsComplete = 30;
static constexpr int kCoinsCleanSheet = 25;
static constexpr int kCoinsHatTrick = 30;

// Peteleco: impulso direto no botao. dir normalizada, power 0..1.
// Material afeta forca (ate +12%) e precisao (curva de resposta da puxada).
// Palheta equipada soma bonus pequeno (shop.hpp): powerBonus e fracao de
// forca (max 0.02) e precisionBonus achata a curva de resposta (max 0.02);
// total maximo ~+4%. Sem palheta (IA), os bonus sao zero.
inline float flick(Body& b, float dirX, float dirZ, float power, int materialIdx = 0,
                   float powerBonus = 0.0f, float precisionBonus = 0.0f) {
  float len = std::hypot(dirX, dirZ);
  if (len == 0) len = 1;
  const Material& mat = materialAt(materialIdx);
  float shaped = std::pow(std::max(0.0f, std::min(1.0f, power)),
                          1.18f - mat.precision * 0.035f - precisionBonus);
  float v = (0.35f + shaped * 2.75f) * (0.94f + mat.power * 0.02f) *
            (1.0f + powerBonus);
  b.vx = (dirX / len) * v;
  b.vz = (dirZ / len) * v;
  return v;
}

inline void recordImpact(Match& m, float x, float z, float relSpeed, bool ball) {
  if (relSpeed < 0.25f || m.impacts.size() >= 24) return;
  m.impacts.push_back({x, z, std::min(1.0f, relSpeed / 2.2f), ball});
}

// Restituicao diferenciada e dependente da velocidade do choque: impacto
// fraco devolve mais (acrilico vivo), pancada forte absorve mais.
inline float restitutionFor(const Body& a, const Body& b, float relSpeed) {
  float base = (a.isBall || b.isBall) ? 0.90f : 0.84f;
  float soft = std::min(0.10f, relSpeed * 0.045f);
  return base - soft;
}
// Atrito tangencial do choque: impulso limitado a mu*jn; transfere giro
// (efeito) sem criar energia. tangVel = velocidade tangencial relativa.
inline void applyTangentialFriction(Body& a, Body& b, float nx, float nz,
                                    float normalImpulse, float totalInv) {
  float tx = -nz, tz = nx;
  float tangVel = (b.vx - a.vx) * tx + (b.vz - a.vz) * tz;
  const float mu = 0.16f;
  float jt = -tangVel / totalInv;
  float maxJt = mu * std::fabs(normalImpulse);
  jt = std::max(-maxJt, std::min(maxJt, jt));
  a.vx -= jt * tx / a.mass; a.vz -= jt * tz / a.mass;
  b.vx += jt * tx / b.mass; b.vz += jt * tz / b.mass;
  // Giro pelo atrito na borda (disco-bola gira mais; botao pesado, menos).
  float spinA = a.isBall ? 5.0f : (a.isGk ? 0.8f : 2.2f);
  float spinB = b.isBall ? 5.0f : (b.isGk ? 0.8f : 2.2f);
  a.spin = std::max(-14.0f, std::min(14.0f, a.spin + tangVel * spinA * 0.35f));
  b.spin = std::max(-14.0f, std::min(14.0f, b.spin - tangVel * spinB * 0.35f));
}

inline bool collideCircles(Match& m, Body& a, Body& b) {
  float dx = b.x - a.x, dz = b.z - a.z;
  float min = a.r + b.r;
  float d2 = dx * dx + dz * dz;
  if (d2 >= min * min || d2 == 0) return false;
  float d = std::sqrt(d2), nx = dx / d, nz = dz / d;
  float overlap = min - d;
  float totalInv = 1.0f / a.mass + 1.0f / b.mass;
  a.x -= nx * overlap * (1.0f / a.mass) / totalInv;
  a.z -= nz * overlap * (1.0f / a.mass) / totalInv;
  b.x += nx * overlap * (1.0f / b.mass) / totalInv;
  b.z += nz * overlap * (1.0f / b.mass) / totalInv;
  float rvx = b.vx - a.vx, rvz = b.vz - a.vz;
  float rel = rvx * nx + rvz * nz;
  if (rel >= 0) return true;
  recordImpact(m, (a.x + b.x) * 0.5f, (a.z + b.z) * 0.5f, -rel, a.isBall || b.isBall);
  if (a.isBall && !b.isBall) m.lastTouchTeam = b.team;
  if (b.isBall && !a.isBall) m.lastTouchTeam = a.team;
  float restitution = restitutionFor(a, b, -rel);
  float j = -(1.0f + restitution) * rel / totalInv;
  a.vx -= j * nx / a.mass; a.vz -= j * nz / a.mass;
  b.vx += j * nx / b.mass; b.vz += j * nz / b.mass;
  (void)rvx; (void)rvz;
  applyTangentialFriction(a, b, nx, nz, j, totalInv);
  return true;
}

// Circulo contra o goleiro-bloco (retangulo alinhado aos eixos).
inline bool collideCircleBlock(Match& m, Body& c, Body& gk) {
  float closestX = std::max(gk.x - gk.halfW, std::min(c.x, gk.x + gk.halfW));
  float closestZ = std::max(gk.z - gk.halfD, std::min(c.z, gk.z + gk.halfD));
  float dx = c.x - closestX, dz = c.z - closestZ;
  float d2 = dx * dx + dz * dz;
  if (d2 >= c.r * c.r) return false;
  float nx, nz, overlap;
  if (d2 > 1e-9f) {
    float d = std::sqrt(d2);
    nx = dx / d; nz = dz / d; overlap = c.r - d;
  } else {  // centro dentro do bloco: sai pelo lado mais proximo
    float px = gk.halfW - std::fabs(c.x - gk.x);
    float pz = gk.halfD - std::fabs(c.z - gk.z);
    if (px < pz) { nx = c.x >= gk.x ? 1.0f : -1.0f; nz = 0; overlap = px + c.r; }
    else { nx = 0; nz = c.z >= gk.z ? 1.0f : -1.0f; overlap = pz + c.r; }
  }
  float totalInv = 1.0f / c.mass + 1.0f / gk.mass;
  c.x += nx * overlap * (1.0f / c.mass) / totalInv;
  c.z += nz * overlap * (1.0f / c.mass) / totalInv;
  gk.x -= nx * overlap * (1.0f / gk.mass) / totalInv;
  gk.z -= nz * overlap * (1.0f / gk.mass) / totalInv;
  float rel = (c.vx - gk.vx) * nx + (c.vz - gk.vz) * nz;
  if (rel >= 0) return true;
  recordImpact(m, closestX, closestZ, -rel, c.isBall);
  if (c.isBall) m.lastTouchTeam = gk.team;
  // Goleiro-bloco: mais morto que botao comum (absorve), defesa do material
  // devolve um pouco; pancada forte absorve mais.
  float restitution = (c.isBall ? 0.80f : 0.74f) +
                      materialAt(m.material[gk.team]).defense * 0.012f -
                      std::min(0.08f, -rel * 0.035f);
  restitution = std::max(0.55f, std::min(0.92f, restitution));
  float j = -(1.0f + restitution) * rel / totalInv;
  c.vx += j * nx / c.mass; c.vz += j * nz / c.mass;
  gk.vx -= j * nx / gk.mass; gk.vz -= j * nz / gk.mass;
  // Atrito tangencial na face do bloco (bola sai com efeito).
  float tx = -nz, tz = nx;
  float tangVel = (c.vx - gk.vx) * tx + (c.vz - gk.vz) * tz;
  float jt = std::max(-0.14f * std::fabs(j),
                      std::min(0.14f * std::fabs(j), -tangVel / totalInv));
  c.vx += jt * tx / c.mass; c.vz += jt * tz / c.mass;
  gk.vx -= jt * tx / gk.mass; gk.vz -= jt * tz / gk.mass;
  if (c.isBall)
    c.spin = std::max(-14.0f, std::min(14.0f, c.spin - tangVel * 1.8f));
  return true;
}

inline bool collidePair(Match& m, Body& a, Body& b) {
  if (a.isGk && b.isGk) return collideCircles(m, a, b);  // raro: aproxima por circulo
  if (a.isGk) return collideCircleBlock(m, b, a);
  if (b.isGk) return collideCircleBlock(m, a, b);
  return collideCircles(m, a, b);
}

inline void collidePost(Match& m, Body& b, float px, float pz) {
  float dx = b.x - px, dz = b.z - pz;
  float min = b.r + Field::kPostRadius;
  if (b.isGk) min = b.halfD + Field::kPostRadius;
  float d2 = dx * dx + dz * dz;
  if (d2 >= min * min || d2 == 0) return;
  float d = std::sqrt(d2), nx = dx / d, nz = dz / d;
  b.x = px + nx * min; b.z = pz + nz * min;
  float vn = b.vx * nx + b.vz * nz;
  if (vn < 0) {
    recordImpact(m, px, pz, -vn, b.isBall);
    // Trave de metal: bola rebate viva, botao pesado menos; perda tangencial.
    float rest = (b.isBall ? 0.88f : 0.78f) - std::min(0.08f, -vn * 0.04f);
    float tx = -nz, tz = nx;
    float vt = b.vx * tx + b.vz * tz;
    b.vx -= (1.0f + rest) * vn * nx;
    b.vz -= (1.0f + rest) * vn * nz;
    b.vx -= vt * 0.18f * tx;  // atrito tangencial na trave
    b.vz -= vt * 0.18f * tz;
    b.spin = std::max(-14.0f, std::min(14.0f, b.spin + vt * (b.isBall ? 2.0f : 0.8f)));
  }
}

inline void walls(Match& m, Body& b) {
  const float hw = Field::kHalfWidth, hl = Field::kHalfLength, gw = Field::kGoalHalfWidth;
  float rx = b.isGk ? b.halfW : b.r;
  float rz = b.isGk ? b.halfD : b.r;
  // Alambrado: restituição menor que peça-peça e perda tangencial (o feltro/
  // borracha "segura" a peça ao raspar), com giro induzido pelo raspão.
  auto bounceX = [&](float wallX) {
    if (std::fabs(b.vx) > 0.01f) recordImpact(m, wallX, b.z, std::fabs(b.vx), b.isBall);
    float rest = (b.isBall ? 0.68f : b.isGk ? 0.50f : 0.60f) -
                 std::min(0.08f, std::fabs(b.vx) * 0.04f);
    float tangKeep = b.isBall ? 0.82f : 0.74f;
    b.spin = std::max(-14.0f, std::min(14.0f,
                      b.spin + b.vz * (b.vx > 0 ? -1.0f : 1.0f) *
                                   (b.isBall ? 1.6f : 0.7f)));
    b.vx = -b.vx * rest;
    b.vz *= tangKeep;
  };
  auto bounceZ = [&](float wallZ) {
    if (std::fabs(b.vz) > 0.01f) recordImpact(m, b.x, wallZ, std::fabs(b.vz), b.isBall);
    float rest = (b.isBall ? 0.68f : b.isGk ? 0.50f : 0.60f) -
                 std::min(0.08f, std::fabs(b.vz) * 0.04f);
    float tangKeep = b.isBall ? 0.82f : 0.74f;
    b.spin = std::max(-14.0f, std::min(14.0f,
                      b.spin + b.vx * (b.vz > 0 ? 1.0f : -1.0f) *
                                   (b.isBall ? 1.6f : 0.7f)));
    b.vz = -b.vz * rest;
    b.vx *= tangKeep;
  };
  if (b.x < -hw + rx) { b.x = -hw + rx; if (b.vx < 0) bounceX(-hw); }
  if (b.x > hw - rx) { b.x = hw - rx; if (b.vx > 0) bounceX(hw); }
  for (int sideI = 0; sideI < 2; sideI++) {
    float side = sideI == 0 ? -1.0f : 1.0f;
    float line = side * hl;
    bool beyond = side > 0 ? b.z > line - rz : b.z < line + rz;
    if (!beyond) continue;
    bool inMouth = std::fabs(b.x) < gw - b.r * 0.35f;
    if (b.isBall && inMouth) {
      float net = side * (hl + Field::kGoalDepth - b.r);
      if (side > 0 ? b.z > net : b.z < net) { b.z = net; b.vz = -b.vz * 0.22f; b.vx *= 0.7f; }
      if (std::fabs(b.x) > gw - b.r) {
        b.x = (b.x > 0 ? 1.0f : -1.0f) * (gw - b.r);
        b.vx = -b.vx * 0.38f; b.vz *= 0.85f;
      }
    } else {
      b.z = line - side * rz;
      if ((side > 0 && b.vz > 0) || (side < 0 && b.vz < 0)) bounceZ(line);
    }
  }
}

inline int checkGoal(const Match& m) {
  const Body& ball = m.ball();
  if (std::fabs(ball.x) >= Field::kGoalHalfWidth) return -1;
  if (ball.z < -Field::kHalfLength - ball.r * 0.4f) return kPlayer;
  if (ball.z > Field::kHalfLength + ball.r * 0.4f) return kAi;
  return -1;
}

// Avanca a simulacao. Retorna quem marcou neste passo (kPlayer/kAi) ou -1.
inline int step(Match& m, float dt) {
  m.impacts.clear();
  int sub = std::max(1, (int)std::ceil(dt / (1.0f / 480.0f)));
  float h = dt / sub;
  const float posts[4][2] = {
      {-Field::kGoalHalfWidth, -Field::kHalfLength}, {Field::kGoalHalfWidth, -Field::kHalfLength},
      {-Field::kGoalHalfWidth, Field::kHalfLength}, {Field::kGoalHalfWidth, Field::kHalfLength}};
  for (int s = 0; s < sub; s++) {
    for (auto& b : m.bodies) {
      float slideMul = b.isBall ? 1.0f
                                : 0.82f + materialAt(m.material[b.team]).slide * 0.045f;
      float sp = speed(b);
      if (sp > 0.0f) {
        // Atrito dependente da velocidade: arrasto ~v (feltro/veludo) +
        // termo quadratico leve em alta velocidade + desaceleracao de
        // rolamento constante (para sem "creep" no fim, como peca real).
        float cLin = b.isBall ? 0.40f : 0.58f / slideMul;
        float cQuad = b.isBall ? 0.10f : 0.16f / slideMul;
        float roll = b.isBall ? 0.10f : 0.20f / slideMul;
        float f = std::exp(-(cLin + cQuad * sp) * h);
        b.vx *= f; b.vz *= f;
        float sp2 = speed(b);
        float sp3 = std::max(0.0f, sp2 - roll * h);
        if (sp2 > 0.0f) { b.vx *= sp3 / sp2; b.vz *= sp3 / sp2; }
      }
      if (b.isBall && m.lastTouchTeam >= 0 && std::fabs(b.spin) > 0.05f) {
        // Efeito (Magnus do disco girando): aceleracao perpendicular a
        // velocidade, proporcional a giro x velocidade e ao material.
        float curve = materialAt(m.material[m.lastTouchTeam]).curve * 0.0035f;
        float ax = -b.vz * b.spin * curve;
        float az = b.vx * b.spin * curve;
        b.vx += ax * h; b.vz += az * h;
      }
      if (speed(b) < 0.008f) { b.vx = 0; b.vz = 0; }
      b.x += b.vx * h; b.z += b.vz * h;
      b.angle += b.spin * h;
      // Giro decai: disco-bola mantem efeito mais tempo que botao no feltro.
      b.spin *= std::exp(-(b.isBall ? 1.05f : 2.1f) * h);
      if (std::fabs(b.spin) < 0.01f) b.spin = 0;
    }
    for (size_t i = 0; i < m.bodies.size(); i++)
      for (size_t j = i + 1; j < m.bodies.size(); j++)
        collidePair(m, m.bodies[i], m.bodies[j]);
    for (auto& b : m.bodies) {
      for (auto& p : posts) collidePost(m, b, p[0], p[1]);
      walls(m, b);
    }
    int goal = checkGoal(m);
    if (goal >= 0 && m.lastGoal < 0) {
      m.lastGoal = goal;
      if (goal == kPlayer) m.scorePlayer++; else m.scoreAi++;
      return goal;
    }
  }
  return -1;
}

// Jogada simples da IA. rng01: [0,1).
template <typename Rng>
inline int aiShot(Match& m, Rng&& rng01) {
  const Body& ball = m.ball();
  Body* disc = nullptr;
  float best = 1e9f;
  for (auto& b : m.bodies) {
    if (b.team != kAi || b.isGk) continue;
    float d = std::hypot(b.x - ball.x, b.z - ball.z);
    if (d < best) { best = d; disc = &b; }
  }
  if (!disc) return -1;
  float aimX = (rng01() - 0.5f) * Field::kGoalHalfWidth * 1.1f;
  float dx = aimX - ball.x, dz = Field::kHalfLength - ball.z;
  float dl = std::hypot(dx, dz);
  if (dl == 0) dl = 1;
  float contactX = ball.x - (dx / dl) * (kBallR + kDiscR);
  float contactZ = ball.z - (dz / dl) * (kBallR + kDiscR);
  float sx = contactX - disc->x, sz = contactZ - disc->z;
  float dist = std::hypot(sx, sz);
  float err = (rng01() - 0.5f) * (0.05f + dist * 0.16f);
  float c = std::cos(err), s = std::sin(err);
  float rx = sx * c - sz * s, rz = sx * s + sz * c;
  float power = std::max(0.18f, std::min(0.92f, 0.22f + dist * 0.5f + dl * 0.12f));
  flick(*disc, rx, rz, power, m.material[kAi]);
  return disc->id;
}

// ---- relogio da partida: 2 tempos com intervalo e fim de jogo ----
struct Clock {
  static constexpr float kHalfSeconds = 180.0f;   // 2 x 3 minutos
  static constexpr float kBreakSeconds = 8.0f;    // intervalo
  int half = 1;            // 1 ou 2
  float remaining = kHalfSeconds;
  float breakRemaining = 0;
  bool inBreak = false;
  bool finished = false;
  void reset() {
    half = 1; remaining = kHalfSeconds; breakRemaining = 0;
    inBreak = false; finished = false;
  }
  // Avanca; retorna 1 = fim do 1o tempo (intervalo), 2 = inicio do 2o tempo,
  // 3 = fim de jogo, 0 = nada.
  int advance(float dt) {
    if (finished) return 0;
    if (inBreak) {
      breakRemaining -= dt;
      if (breakRemaining <= 0) {
        inBreak = false; half = 2; remaining = kHalfSeconds;
        return 2;
      }
      return 0;
    }
    remaining -= dt;
    if (remaining > 0) return 0;
    remaining = 0;
    if (half == 1) {
      inBreak = true; breakRemaining = kBreakSeconds;
      return 1;
    }
    finished = true;
    return 3;
  }
};

// ---- zoom da vista da mesa (confortavel, sem enjoo) ----
static constexpr float kZoomMin = 0.72f;
static constexpr float kZoomMax = 1.65f;
inline float clampZoom(float z) {
  return std::max(kZoomMin, std::min(kZoomMax, z));
}

}  // namespace fb

// ---- times genericos (sem marcas reais) ----
// Combinacoes classicas de cores com nomes ficticios. A arquitetura aceita
// pacotes licenciados no futuro: basta acrescentar kits com source
// "licenciado" vindos de um pacote autorizado, sem mudar o resto do jogo.
namespace fb {
struct KitColor { float r, g, b; };
enum KitPattern : int { kSolid = 0, kSash = 1, kStripes = 2, kHalf = 3 };
struct TeamKit {
  const char* name;
  KitColor primary;
  KitColor secondary;
  int pattern;
  const char* source;  // "generico" hoje; "licenciado" em pacotes futuros
};
static constexpr TeamKit kKits[] = {
    {"AZUL CELESTE",   {0.13f,0.36f,0.95f}, {0.96f,0.96f,0.96f}, kSash,    "generico"},
    {"VERMELHO RUBI",  {0.90f,0.16f,0.15f}, {0.96f,0.96f,0.96f}, kSolid,   "generico"},
    {"VERDE ESMERALDA",{0.05f,0.55f,0.25f}, {0.96f,0.96f,0.96f}, kSolid,   "generico"},
    {"ALVINEGRO",      {0.08f,0.08f,0.10f}, {0.96f,0.96f,0.96f}, kStripes, "generico"},
    {"TRICOLOR",       {0.96f,0.96f,0.96f}, {0.85f,0.15f,0.20f}, kSash,    "generico"},
    {"GRENA DO SUL",   {0.45f,0.10f,0.22f}, {0.96f,0.96f,0.96f}, kHalf,    "generico"},
    {"AMARELO CANARIO",{0.98f,0.82f,0.10f}, {0.05f,0.45f,0.25f}, kSolid,   "generico"},
    {"CORAL DO LITORAL",{0.98f,0.45f,0.35f},{0.10f,0.20f,0.45f}, kSash,    "generico"},
    {"VIOLETA",        {0.45f,0.20f,0.75f}, {0.96f,0.96f,0.96f}, kStripes, "generico"},
    {"LARANJA",        {0.98f,0.50f,0.10f}, {0.08f,0.08f,0.10f}, kSolid,   "generico"},
    {"TURQUESA",       {0.10f,0.75f,0.75f}, {0.08f,0.20f,0.45f}, kHalf,    "generico"},
    {"BORRA DE VINHO", {0.35f,0.08f,0.15f}, {0.95f,0.75f,0.18f}, kStripes, "generico"},
};
static constexpr int kKitCount = (int)(sizeof(kKits) / sizeof(kKits[0]));
inline const TeamKit& kitAt(int idx) {
  return kKits[std::max(0, std::min(kKitCount - 1, idx))];
}
// Paleta do editor de time proprio.
static constexpr KitColor kPalette[] = {
    {0.13f,0.36f,0.95f},{0.90f,0.16f,0.15f},{0.05f,0.55f,0.25f},{0.98f,0.82f,0.10f},
    {0.08f,0.08f,0.10f},{0.96f,0.96f,0.96f},{0.98f,0.50f,0.10f},{0.45f,0.20f,0.75f},
    {0.10f,0.75f,0.75f},{0.45f,0.10f,0.22f},{0.98f,0.45f,0.65f},{0.55f,0.36f,0.18f},
};
static constexpr int kPaletteCount = (int)(sizeof(kPalette) / sizeof(kPalette[0]));
// Nome do time proprio: maiusculas, letras/numeros/espaco, ate 14 caracteres.
inline std::string sanitizeTeamName(const std::string& in) {
  std::string out;
  for (char ch : in) {
    if (ch >= 'a' && ch <= 'z') ch = ch - 'a' + 'A';
    bool ok = (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == ' ';
    if (ok && out.size() < 14) out += ch;
  }
  while (!out.empty() && out.back() == ' ') out.pop_back();
  while (!out.empty() && out.front() == ' ') out.erase(out.begin());
  return out.empty() ? std::string("MEU TIME") : out;
}
}  // namespace fb
