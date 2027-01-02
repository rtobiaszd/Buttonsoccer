// Giro ao redor da mesa sem sair do lugar (orbita local da vista).
// So a vista local muda: o estado do jogo e o multiplayer nao sao afetados.
// Empurrar o analogico para a direita move a vista para o lado direito da
// mesa (a cena gira no sentido contrario), como andar ao redor dela.
//
// Conforto: toda suavizacao e exponencial no tempo (1 - exp(-dt/tau)),
// ou seja, o resultado em 1 segundo e o mesmo a 30, 72 ou 120 fps, sem
// overshoot nem tremor de analogico. O eixo tambem passa por um filtro
// leve para nao transmitir ruido da mao, sem atrasar a resposta.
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
constexpr float kZoomMin = 0.65f;
constexpr float kZoomMax = 1.7f;
constexpr float kZoomDeadZone = 0.22f;
constexpr float kZoomSpeed = 0.85f;          // unidades de zoom/s no maximo

// Fator de amortecimento independente de fps: apos `dt` segundos, a
// fracao `dampFactor(dt, rate)` do caminho ate o alvo foi percorrida.
inline float dampFactor(float dt, float rate) {
  if (dt <= 0.0f) return 0.0f;
  return 1.0f - std::exp(-dt * rate);
}
inline float damp(float current, float target, float dt, float rate) {
  return current + (target - current) * dampFactor(dt, rate);
}
// Zona morta com reescala: 0 dentro da zona, 0..1 fora dela (sem salto).
// Media exata do eixo filtrado ao longo de dt (filtro exponencial de
// constante 1/rate): integrar o giro/zoom com a media, e nao com o
// valor do fim do quadro, deixa o resultado igual em qualquer fps.
inline float filteredAxisAverage(float& state, float axis, float dt,
                                 float rate) {
  if (dt <= 0.0f) return state;
  float decay = std::exp(-dt * rate);
  float avg = axis + (state - axis) * (1.0f - decay) / (rate * dt);
  state = axis + (state - axis) * decay;
  return avg;
}
inline float rescaleAxis(float axis, float deadZone) {
  float a = std::fabs(axis);
  if (a <= deadZone) return 0.0f;
  float scaled = std::min(1.0f, (a - deadZone) / (1.0f - deadZone));
  return axis > 0 ? scaled : -scaled;
}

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
  float axisSmooth = 0.0f;  // eixo filtrado (anti-tremor)

  // Volta a posicao original pelo caminho mais curto.
  void reset() { target = yaw - normalizeAngle(yaw); }

  // axis: analogico esquerda(-)/direita(+). blocked: durante a puxada do
  // chute/tacada o giro congela para nao atrapalhar a mira (o eixo vira
  // efeito na branca; ver main.cpp).
  void update(float axis, float dt, bool blocked) {
    dt = std::max(0.0f, std::min(dt, 0.1f));
    if (blocked) {
      axisSmooth = 0.0f;
      return;  // congela yaw e target: a mira nao se mexe na tacada
    }
    // Filtro leve do eixo (~45 ms): tira tremor sem sensacao de atraso.
    // Soltou o analogico (zona morta): o giro para na hora, sem inercia
    // do filtro empurrando a vista depois.
    float axisAvg = filteredAxisAverage(axisSmooth, axis, dt, 22.0f);
    if (std::fabs(axis) <= kDeadZone) axisAvg = 0.0f;
    if (snap) {
      // Passo usa o eixo cru (a trava ja evita repeticao por tremor).
      if (std::fabs(axis) > kSnapThreshold && !latch) {
        target += axis > 0 ? -kSnapStep : kSnapStep;
        latch = true;
      }
      if (std::fabs(axis) < kSnapRelease) latch = false;
    } else {
      float scaled = rescaleAxis(axisAvg, kDeadZone);
      if (scaled != 0.0f)
        target += -scaled * kSmoothSpeed * dt;
    }
    // Chegada exponencial sem overshoot, igual em qualquer fps.
    yaw = damp(yaw, target, dt, 7.0f);
    if (std::fabs(target - yaw) < 0.0005f) yaw = target;
  }
};

// Zoom suave com o mesmo amortecimento independente de fps.
struct ZoomCam {
  float value = 1.0f;   // zoom aplicado neste quadro
  float target = 1.0f;  // zoom desejado
  float axisSmooth = 0.0f;

  void reset() { target = 1.0f; }
  void update(float axis, float dt, bool blocked) {
    dt = std::max(0.0f, std::min(dt, 0.1f));
    if (blocked) {
      axisSmooth = 0.0f;
    } else {
      float axisAvg = filteredAxisAverage(axisSmooth, axis, dt, 22.0f);
      if (std::fabs(axis) <= kZoomDeadZone) axisAvg = 0.0f;
      float scaled = rescaleAxis(axisAvg, kZoomDeadZone);
      if (scaled != 0.0f)
        target = std::max(kZoomMin,
                          std::min(kZoomMax, target + scaled * kZoomSpeed * dt));
    }
    value = damp(value, target, dt, 5.0f);
    if (std::fabs(target - value) < 0.0005f) value = target;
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
