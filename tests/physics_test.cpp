// Testes da fisica C++ (espelho de futebol-botao-vr/physics.test.js).
// Compilar/rodar no host: g++ -std=c++17 -I app/src/main/cpp tests/physics_test.cpp -o /tmp/fbtest && /tmp/fbtest
#include <cassert>
#include <cmath>
#include <cstdio>
#include <string>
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
// IDs: pares (azul, vermelho) por posicao da formacao 4-4-2;
// goleiro azul = 0, atacantes azuis = 18 e 20, IA id impar.
int main() {
  {  // 1. Peteleco + atrito + ninguem sai da mesa
    Match m = createMatch();
    Body* disc = byId(m, 20);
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
    flick(*byId(m, 18), 0.28f, -0.15f, 0.35f);  // mira na bola-disco
    run(m, 0.6f);
    assert(m.ball().z < -0.05f);
  }
  {  // 3. Gol do jogador
    Match m = createMatch();
    for (auto& b : m.bodies) if (!b.isBall) b.x = b.x < 0 ? -0.7f : 0.7f;
    Body* disc = byId(m, 20);
    disc->x = 0; disc->z = 0.30f;
    flick(*disc, 0, -1, 0.85f);
    assert(run(m, 5) == kPlayer);
    assert(m.scorePlayer == 1);
  }
  {  // 4. Fora da boca rebate, sem gol
    Match m = createMatch();
    m.ball().x = 0.78f; m.ball().z = -0.5f; m.ball().vz = -2.2f;
    assert(run(m, 3) == -1);
    assert(m.ball().z > -Field::kHalfLength);
  }
  {  // 5. Colisao sem ganho de energia
    Match m = createMatch();
    Body* a = byId(m, 10);  // azul meio-campo
    Body* b = byId(m, 12);  // azul meio-campo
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
  {  // 8. 11x11: 10 botoes + goleiro-bloco por time, bola-disco leve
    Match m = createMatch();
    int blue = 0, red = 0, gks = 0;
    for (auto& b : m.bodies) {
      if (b.team == kPlayer) blue++;
      if (b.team == kAi) red++;
      if (b.isGk) { gks++; assert(b.halfW > b.halfD); assert(b.number == 1); }
    }
    assert(blue == 11 && red == 11 && gks == 2);
    assert(m.bodies.size() == 23 && m.ball().isBall);
    assert(m.ball().mass < 0.5f && m.ball().r < kDiscR);
  }
  {  // 9. Goleiro-bloco defende: bola-disco rebate no bloco
    Match m = createMatch();
    for (auto& b : m.bodies) if (!b.isBall && !b.isGk) b.x = b.x < 0 ? -0.8f : 0.8f;
    m.ball().x = 0.05f; m.ball().z = 0.80f; m.ball().vz = 2.4f;
    int goal = run(m, 1.0f);
    assert(goal == -1);
    assert(m.ball().vz < 0.5f);  // rebateu ou parou no bloco
    assert(!m.impacts.empty() || speed(m.ball()) < 2.4f);
  }
  {  // 10. Relogio: 2 tempos, intervalo e fim de jogo
    Clock c;
    assert(c.half == 1 && !c.finished);
    assert(c.advance(Clock::kHalfSeconds - 1) == 0);
    assert(c.advance(2) == 1 && c.inBreak);
    assert(c.advance(Clock::kBreakSeconds - 1) == 0);
    assert(c.advance(2) == 2 && c.half == 2 && !c.inBreak);
    assert(c.advance(Clock::kHalfSeconds + 1) == 3 && c.finished);
    assert(c.advance(10) == 0);
  }
  {  // 11. Zoom limitado e impactos registrados no choque
    assert(clampZoom(0.1f) == kZoomMin);
    assert(clampZoom(9.0f) == kZoomMax);
    assert(clampZoom(1.2f) == 1.2f);
    Match m = createMatch();
    flick(*byId(m, 18), 0.28f, -0.15f, 0.8f);
    bool sawImpact = false;
    for (float t = 0; t < 2.0f; t += 1.0f / 60.0f) {
      step(m, 1.0f / 60.0f);
      if (!m.impacts.empty()) sawImpact = true;
    }
    assert(sawImpact);
  }
  {  // 12. Progressao: ordem, custos crescentes, compra sequencial e equipar
    assert(std::string(kMaterials[0].name) == "PLASTICO");
    assert(std::string(kMaterials[7].name) == "TITANIO");
    for (int i = 1; i < kMaterialCount; i++)
      assert(kMaterials[i].cost > kMaterials[i-1].cost);
    Progression pr;
    assert(pr.coins == 0 && pr.unlocked == 0 && pr.equipped == 0);
    assert(!pr.buyNext());
    pr.earn(kCoinsGoal * 5 + kCoinsWin + kCoinsComplete);  // 130
    assert(!pr.canBuyNext());
    pr.earn(20);  // 150 = madeira
    assert(pr.buyNext() && pr.unlocked == 1 && pr.equipped == 1 && pr.coins == 0);
    assert(!pr.equip(2) && pr.equip(0) && pr.equipped == 0);
  }
  {  // 13. Atributos afetam sem quebrar: titanio chuta mais forte que plastico,
        // mas dentro de ~20%; multiplayer limita diferenca a 2 niveis.
    Body a, b;
    float va = flick(a, 0, -1, 0.8f, 0);
    float vb = flick(b, 0, -1, 0.8f, 7);
    assert(vb > va && vb < va * 1.25f);
    assert(effectiveMaterial(7, 0, true) == 2);
    assert(effectiveMaterial(7, 0, false) == 7);
    assert(effectiveMaterial(1, 7, true) == 1);
  }
  {  // 14. Times genericos: sem marcas, nomes distintos, editor saneia nome
    assert(kKitCount >= 12);
    for (int i = 0; i < kKitCount; i++) {
      assert(std::string(kKits[i].source) == "generico");
      assert(kKits[i].pattern >= 0 && kKits[i].pattern <= 3);
      for (int j = i + 1; j < kKitCount; j++)
        assert(std::string(kKits[i].name) != kKits[j].name);
    }
    assert(sanitizeTeamName("meu time!") == "MEU TIME");
    assert(sanitizeTeamName("  abc 123  ") == "ABC 123");
    assert(sanitizeTeamName("") == "MEU TIME");
    assert(sanitizeTeamName("ABCDEFGHIJKLMNOP") == "ABCDEFGHIJKLMN");
  }
  std::printf("OK: 14 testes de fisica/progressao/times (C++) passaram\n");
  return 0;
}
