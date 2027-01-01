// Giro ao redor da mesa sem sair do lugar (orbita local da vista).
// So a vista local muda: o estado do jogo e o multiplayer nao sao afetados.
// Empurrar o analogico para a direita move a vista para o lado direito da
// mesa (a cena gira no sentido contrario), como andar ao redor dela.
#pragma once
#include <cmath>

namespace orbitcam {

constexpr float kPi = 3.14159265f;
constexpr float kSnapStep = kPi / 4.0f;      // passos de 45 graus
constexpr float kSmoothSpeed = 1.15f;        // rad/s no giro suave (~66 graus/s)
constexpr float kDeadZone = 0.18f;
constexpr float kSnapThreshold = 0.60f;
constexpr float kSnapRelease = 0.30f;

// Angulo equivalente em (-pi, pi].
inline float normalizeAngle(float a) {
  while (a > kPi) a -= 2.0f * kPi;
  while (a <= -kPi) a += 2.0f * kPi;
  return a;
}

struct OrbitCam {
  float yaw = 0.0f;     // angulo aplicado a cena neste quadro
  float target = 0.0f;  // angulo desejado (pode passar de uma volta)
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
      // Proporcional ao quanto empurrou alem da zona morta, velocidade moderada.
      float scaled = (std::fabs(axis) - kDeadZone) / (1.0f - kDeadZone);
      target += (axis > 0 ? -1.0f : 1.0f) * scaled * kSmoothSpeed * dt;
    }
    // Suaviza a chegada (sem rotacao automatica: parado, fica parado).
    float diff = target - yaw;
    yaw += diff * std::min(1.0f, dt * 7.0f);
    if (std::fabs(target - yaw) < 0.0005f) yaw = target;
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
