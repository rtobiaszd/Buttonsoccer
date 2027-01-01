// Testes da fisica C++ (espelho de futebol-botao-vr/physics.test.js).
// Compilar/rodar no host: g++ -std=c++17 -I app/src/main/cpp tests/physics_test.cpp -o /tmp/fbtest && /tmp/fbtest
#include <cassert>
#include <cmath>
#include <cstdio>
#include "physics.hpp"

using namespace fb;

static int run(Match& m, float seconds) {
  int goal = -1;
  for (float t = 0; t < seconds; t += 1.0f / 60.0f) {
    int g = step(m, 1.0f / 60.0f);
    if (g >= 0) { goal = g; break; }
  }
  return goal;
}
static Body* byId(Match& m, int id) {
  for (auto& b : m.bodies) if (b.id == id) return &b;
  return nullptr;
}
// IDs: pares (azul, vermelho) por posicao da formacao; atacante azul = 10, IA id impar.
int main() {
  {  // 1. Peteleco + atrito + ninguem sai da mesa
    Match m = createMatch();
    Body* disc = byId(m, 10);
    flick(*disc, 0, -1, 0.5f);
    assert(speed(*disc) > 1);
    run(m, 6);
    assert(allStopped(m));
    for (auto& b : m.bodies) {
      assert(std::fabs(b.x) <= Field::kHalfWidth + 0.001f);
      assert(std::fabs(b.z) <= Field::kHalfLength + Field::kGoalDepth + 0.001f);
    }
  }
  {  // 2. Botao acerta a bola
    Match m = createMatch();
    flick(*byId(m, 10), 0, -1, 0.35f);
    run(m, 0.6f);
    assert(m.ball().z < -0.05f);
  }
  {  // 3. Gol do jogador
    Match m = createMatch();
    for (auto& b : m.bodies) if (!b.isBall) b.x = b.x < 0 ? -0.7f : 0.7f;
    Body* disc = byId(m, 10);
    disc->x = 0; disc->z = 0.30f;
    flick(*disc, 0, -1, 0.85f);
    assert(run(m, 5) == kPlayer);
    assert(m.scorePlayer == 1);
  }
  {  // 4. Fora da boca rebate, sem gol
    Match m = createMatch();
    m.ball().x = 0.6f; m.ball().z = -0.5f; m.ball().vz = -2.2f;
    assert(run(m, 3) == -1);
    assert(m.ball().z > -Field::kHalfLength);
  }
  {  // 5. Colisao sem ganho de energia
    Match m = createMatch();
    Body* a = byId(m, 6);   // azul (-0.24, 0.38)
    Body* b = byId(m, 8);   // azul ( 0.24, 0.38)
    a->x = -0.2f; a->z = 0; b->x = 0.2f; b->z = 0;
    m.ball().x = 0; m.ball().z = 1.0f;
    flick(*a, 1, 0, 0.6f);
    float before = speed(*a);
    run(m, 1.2f);
    assert(speed(*b) > 0.1f);
    assert(speed(*a) + speed(*b) < before * 1.05f);
  }
  {  // 6. IA chuta e a jogada termina
    Match m = createMatch();
    uint32_t seed = 42;
    auto rng = [&]() {
      seed = seed * 1103515245u + 12345u;
      return (seed % 2147483648u) / 2147483648.0f;
    };
    int id = aiShot(m, rng);
    assert(id >= 0 && byId(m, id)->team == kAi);
    assert(speed(*byId(m, id)) > 0);
    run(m, 8);
    assert(allStopped(m) || m.lastGoal >= 0);
  }
  {  // 7. Reposicao
    Match m = createMatch();
    for (auto& b : m.bodies) { b.x += 0.3f; b.vx = 1; }
    resetPositions(m);
    for (auto& b : m.bodies) {
      assert(b.x == b.homeX);
      assert(speed(b) == 0);
    }
  }
  std::printf("OK: 7 testes de fisica (C++) passaram\n");
  return 0;
}
