// Fisica 2D do futebol de botao — porte fiel de futebol-botao-vr/physics.js
// (mesmos parametros, subpassos e regras). Sem dependencias.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace fb {

struct Field {
  static constexpr float kHalfWidth = 0.80f;
  static constexpr float kHalfLength = 1.20f;
  static constexpr float kGoalHalfWidth = 0.22f;
  static constexpr float kGoalDepth = 0.12f;
  static constexpr float kPostRadius = 0.018f;
};
static constexpr float kDiscR = 0.055f;
static constexpr float kGkR = 0.072f;
static constexpr float kBallR = 0.028f;

enum Team : int { kPlayer = 0, kAi = 1, kBallTeam = 2 };  // kAi = vermelho (IA ou 2o jogador)

struct Body {
  int id = 0;
  int team = kPlayer;
  bool isBall = false;
  bool isGk = false;
  float x = 0, z = 0, vx = 0, vz = 0;
  float r = kDiscR, mass = 2.4f;
  float homeX = 0, homeZ = 0;
};

struct Match {
  std::vector<Body> bodies;  // 6 azuis, 6 vermelhos intercalados + bola por ultimo
  int ballIndex = 12;
  int scorePlayer = 0, scoreAi = 0;
  int lastGoal = -1;  // -1 nenhum, kPlayer/kAi quem marcou
  Body& ball() { return bodies[ballIndex]; }
  const Body& ball() const { return bodies[ballIndex]; }
};

inline Match createMatch() {
  Match m;
  const float shape[6][4] = {
      {0.0f, 1.02f, kGkR, 3.2f},
      {-0.42f, 0.72f, kDiscR, 2.4f}, {0.42f, 0.72f, kDiscR, 2.4f},
      {-0.24f, 0.38f, kDiscR, 2.4f}, {0.24f, 0.38f, kDiscR, 2.4f},
      {0.0f, 0.12f, kDiscR, 2.4f},
  };
  int id = 0;
  for (int i = 0; i < 6; i++) {
    Body p; p.id = id++; p.team = kPlayer; p.isGk = (i == 0);
    p.x = p.homeX = shape[i][0]; p.z = p.homeZ = shape[i][1];
    p.r = shape[i][2]; p.mass = shape[i][3];
    m.bodies.push_back(p);
    Body a; a.id = id++; a.team = kAi; a.isGk = (i == 0);
    a.x = a.homeX = -shape[i][0]; a.z = a.homeZ = -shape[i][1];
    a.r = shape[i][2]; a.mass = shape[i][3];
    m.bodies.push_back(a);
  }
  Body b; b.id = id; b.team = kBallTeam; b.isBall = true;
  b.r = kBallR; b.mass = 0.55f;
  m.ballIndex = (int)m.bodies.size();
  m.bodies.push_back(b);
  return m;
}

inline void resetPositions(Match& m) {
  for (auto& b : m.bodies) { b.x = b.homeX; b.z = b.homeZ; b.vx = 0; b.vz = 0; }
  m.lastGoal = -1;
}

inline float speed(const Body& b) { return std::hypot(b.vx, b.vz); }
inline bool allStopped(const Match& m, float eps = 0.012f) {
  for (auto& b : m.bodies) if (speed(b) >= eps) return false;
  return true;
}
inline void stopAll(Match& m) { for (auto& b : m.bodies) { b.vx = 0; b.vz = 0; } }

// Peteleco: impulso direto no botao. dir normalizada, power 0..1.
inline float flick(Body& b, float dirX, float dirZ, float power) {
  float len = std::hypot(dirX, dirZ);
  if (len == 0) len = 1;
  float v = 0.35f + std::max(0.0f, std::min(1.0f, power)) * 2.55f;
  b.vx = (dirX / len) * v;
  b.vz = (dirZ / len) * v;
  return v;
}

inline bool collidePair(Body& a, Body& b) {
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
  float restitution = (a.isBall || b.isBall) ? 0.88f : 0.82f;
  float j = -(1.0f + restitution) * rel / totalInv;
  a.vx -= j * nx / a.mass; a.vz -= j * nz / a.mass;
  b.vx += j * nx / b.mass; b.vz += j * nz / b.mass;
  return true;
}

inline void collidePost(Body& b, float px, float pz) {
  float dx = b.x - px, dz = b.z - pz;
  float min = b.r + Field::kPostRadius;
  float d2 = dx * dx + dz * dz;
  if (d2 >= min * min || d2 == 0) return;
  float d = std::sqrt(d2), nx = dx / d, nz = dz / d;
  b.x = px + nx * min; b.z = pz + nz * min;
  float vn = b.vx * nx + b.vz * nz;
  if (vn < 0) { b.vx -= 1.85f * vn * nx; b.vz -= 1.85f * vn * nz; }
}

inline void walls(Body& b) {
  const float hw = Field::kHalfWidth, hl = Field::kHalfLength, gw = Field::kGoalHalfWidth;
  if (b.x < -hw + b.r) { b.x = -hw + b.r; b.vx = std::fabs(b.vx) * 0.72f; }
  if (b.x > hw - b.r) { b.x = hw - b.r; b.vx = -std::fabs(b.vx) * 0.72f; }
  for (int s = 0; s < 2; s++) {
    float side = s == 0 ? -1.0f : 1.0f;
    float line = side * hl;
    bool beyond = side > 0 ? b.z > line - b.r : b.z < line + b.r;
    if (!beyond) continue;
    bool inMouth = std::fabs(b.x) < gw - b.r * 0.35f;
    if (b.isBall && inMouth) {
      float net = side * (hl + Field::kGoalDepth - b.r);
      if (side > 0 ? b.z > net : b.z < net) { b.z = net; b.vz = -b.vz * 0.25f; }
      if (std::fabs(b.x) > gw - b.r) {
        b.x = (b.x > 0 ? 1.0f : -1.0f) * (gw - b.r);
        b.vx = -b.vx * 0.4f;
      }
    } else {
      b.z = line - side * b.r;
      b.vz = -b.vz * 0.72f;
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
  int sub = std::max(1, (int)std::ceil(dt / (1.0f / 480.0f)));
  float h = dt / sub;
  float friction = std::exp(-1.15f * h);
  float ballFriction = std::exp(-0.85f * h);
  const float posts[4][2] = {
      {-Field::kGoalHalfWidth, -Field::kHalfLength}, {Field::kGoalHalfWidth, -Field::kHalfLength},
      {-Field::kGoalHalfWidth, Field::kHalfLength}, {Field::kGoalHalfWidth, Field::kHalfLength}};
  for (int s = 0; s < sub; s++) {
    for (auto& b : m.bodies) {
      float f = b.isBall ? ballFriction : friction;
      b.vx *= f; b.vz *= f;
      if (speed(b) < 0.008f) { b.vx = 0; b.vz = 0; }
      b.x += b.vx * h; b.z += b.vz * h;
    }
    for (size_t i = 0; i < m.bodies.size(); i++)
      for (size_t j = i + 1; j < m.bodies.size(); j++)
        collidePair(m.bodies[i], m.bodies[j]);
    for (auto& b : m.bodies) {
      for (auto& p : posts) collidePost(b, p[0], p[1]);
      walls(b);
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

// Jogada simples da IA (mesma logica do physics.js). rng01: [0,1).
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
  float power = std::max(0.18f, std::min(0.92f, 0.22f + dist * 0.55f + dl * 0.12f));
  flick(*disc, rx, rz, power);
  return disc->id;
}

}  // namespace fb
