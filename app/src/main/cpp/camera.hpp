// Giro ao redor da mesa sem sair do lugar (orbita local da vista).
// So a vista local muda: o estado do jogo e o multiplayer nao sao afetados.
// Empurrar o analogico para a direita move a vista para o lado direito da
// mesa (a cena gira no sentido contrario), como andar ao redor dela.
#pragma once
#include <algorithm>
#include <cmath>

namespace orbitcam {

constexpr float kPi = 3.14159265f;
constexpr float kSnapStep = kPi / 4.0f;      // passos de 45 graus
constexpr float kSmoothSpeed = 1.15f;        // rad/s no giro suave (~66 graus/s)
constexpr float kDeadZone = 0.18f;
constexpr float kSnapThreshold = 0.60f;
constexpr float kSnapRelease = 0.30f;
constexpr float kYawSmoothTime = 0.16f;   // amortecimento critico do giro
constexpr float kYawMaxSpeed = 2.4f;      // rad/s (conforto, sem tranco)
constexpr float kZoomSmoothTime = 0.18f;
constexpr float kZoomMaxSpeed = 1.6f;     // unidades de zoom/s
constexpr float kZoomDeadZone = 0.18f;
constexpr float kZoomRate = 0.85f;        // zoom/s com analogico no fundo

// Mola criticamente amortecida (SmoothDamp): independente de fps, sem
// overshoot nem tremor; velocidade limitada p/ conforto em VR.
inline float smoothDamp(float current, float target, float& velocity,
                        float smoothTime, float dt, float maxSpeed) {
  if (dt <= 0.0f) return current;
  smoothTime = std::max(0.0001f, smoothTime);
  float omega = 2.0f / smoothTime;
  float x = omega * dt;
  float expF = 1.0f / (1.0f + x + 0.48f * x * x + 0.235f * x * x * x);
  float change = current - target;
  float maxChange = maxSpeed * smoothTime;
  if (change > maxChange) change = maxChange;
  if (change < -maxChange) change = -maxChange;
  float goal = current - change;
  float temp = (velocity + omega * change) * dt;
  velocity = (velocity - omega * temp) * expF;
  float out = goal + (change + temp) * expF;
  if ((target - current > 0.0f) == (out > target)) {  // nao passa do alvo
    out = target;
    velocity = 0.0f;
  }
  return out;
}

// Zoom suave da mesa com a mesma mola (valor aplicado + alvo + velocidade).
struct ZoomCam {
  float value = 1.0f;
  float target = 1.0f;
  float velocity = 0.0f;
  void reset() { target = 1.0f; }
  // axis: analogico cima(+)/baixo(-); blocked congela (puxada do chute).
  void update(float axis, float dt, bool blocked, float lo, float hi) {
    if (!blocked && std::fabs(axis) > kZoomDeadZone) {
      float scaled = (std::fabs(axis) - kZoomDeadZone) / (1.0f - kZoomDeadZone);
      // Resposta suave perto do centro (menos tremor de dedo).
      scaled = scaled * scaled * (3.0f - 2.0f * scaled);
      target += (axis > 0 ? 1.0f : -1.0f) * scaled * kZoomRate * dt;
      target = std::max(lo, std::min(hi, target));
    }
    value = smoothDamp(value, target, velocity, kZoomSmoothTime, dt,
                       kZoomMaxSpeed);
    if (std::fabs(target - value) < 0.0005f &&
        std::fabs(velocity) < 0.002f) {
      value = target;
      velocity = 0.0f;
    }
  }
};

// Angulo equivalente em (-pi, pi].
inline float normalizeAngle(float a) {
  while (a > kPi) a -= 2.0f * kPi;
  while (a <= -kPi) a += 2.0f * kPi;
  return a;
}

struct OrbitCam {
  float yaw = 0.0f;     // angulo aplicado a cena neste quadro
  float target = 0.0f;  // angulo desejado (pode passar de uma volta)
  float yawVel = 0.0f;  // velocidade da mola de amortecimento
  bool snap = false;    // false = giro suave, true = passos de 45 graus
  bool latch = false;   // trava do passo ate o analogico voltar ao centro

  // Volta a posicao original pelo caminho mais curto.
  void reset() { target = yaw - normalizeAngle(yaw); }

  // axis: analogico esquerda(-)/direita(+). blocked: durante a puxada do
  // chute/tacada o giro congela para nao atrapalhar a mira.
  void update(float axis, float dt, bool blocked) {
    if (blocked) return;
    if (snap) {
      if (std::fabs(axis) > kSnapThreshold && !latch) {
        target += axis > 0 ? -kSnapStep : kSnapStep;
        latch = true;
      }
      if (std::fabs(axis) < kSnapRelease) latch = false;
    } else if (std::fabs(axis) > kDeadZone) {
      // Proporcional ao quanto empurrou alem da zona morta, com resposta
      // suave perto do centro (deadzone + curva) e velocidade moderada.
      float scaled = (std::fabs(axis) - kDeadZone) / (1.0f - kDeadZone);
      scaled = scaled * scaled * (3.0f - 2.0f * scaled);
      // scaled=1 (fundo) => kSmoothSpeed; perto do centro, bem mais lento.
      target += (axis > 0 ? -1.0f : 1.0f) * scaled * kSmoothSpeed * dt;
    }
    // Chegada com mola criticamente amortecida: independente de fps,
    // sem overshoot/tremor e com teto de velocidade angular.
    yaw = smoothDamp(yaw, target, yawVel, kYawSmoothTime, dt, kYawMaxSpeed);
    if (std::fabs(target - yaw) < 0.0005f && std::fabs(yawVel) < 0.002f) {
      yaw = target;
      yawVel = 0.0f;
    }
  }
};

// Gira um ponto (x,z) relativo ao centro da mesa pelo angulo da cena.
// Convencao igual a matCompose (rotacao Y): x' = cos*x + sin*z,
// z' = -sin*x + cos*z.
inline void rotatePoint(float yaw, float x, float z, float& outX, float& outZ) {
  float c = std::cos(yaw), s = std::sin(yaw);
  outX = c * x + s * z;
  outZ = -s * x + c * z;
}

// Inverso: ponto visto na tela -> coordenadas da mesa (desfaz giro e zoom).
// (wx, wz) relativos ao centro da mesa; resultado relativo ao centro.
inline void screenToTable(float yaw, float zoom, float wx, float wz,
                          float& outX, float& outZ) {
  float rx, rz;
  rotatePoint(-yaw, wx, wz, rx, rz);
  outX = rx / zoom;
  outZ = rz / zoom;
}

// Direto: coordenadas da mesa -> ponto na tela (aplica zoom e giro).
inline void tableToScreen(float yaw, float zoom, float x, float z,
                          float& outX, float& outZ) {
  rotatePoint(yaw, x * zoom, z * zoom, outX, outZ);
}

}  // namespace orbitcam
