// Testes da fisica C++ (espelho de futebol-botao-vr/physics.test.js).
// Compilar/rodar no host: g++ -std=c++17 -I app/src/main/cpp tests/physics_test.cpp -o /tmp/fbtest && /tmp/fbtest
#include <cassert>
#include <cmath>
#include <cstdio>
#include <string>
#include "audio.hpp"
#include "camera.hpp"
#include "physics.hpp"
#include "shop.hpp"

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
  {  // 15. Loja: catalogo completo, ids unicos/estaveis e precos do desenho
    using namespace fb::shop;
    assert((int)catalog().size() == 29);  // 8 botoes+5 palhetas+5 mesas+4 caixas+4 efeitos+3 arenas
    for (size_t i = 0; i < catalog().size(); i++) {
      assert(!catalog()[i].id.empty() && catalog()[i].price >= 0);
      assert(catalog()[i].rarity >= kCommon && catalog()[i].rarity <= kLegendary);
      for (size_t j = i + 1; j < catalog().size(); j++)
        assert(catalog()[i].id != catalog()[j].id);
    }
    // Botoes integrados: mesmos custos/atributos da progressao existente
    auto buttons = itemsInCategory(kButtons);
    assert(buttons.size() == 8);
    const int costs[8] = {0, 150, 400, 900, 1800, 3500, 6500, 11000};
    for (int i = 0; i < 8; i++) {
      assert(buttons[i]->price == costs[i] && buttons[i]->price == kMaterials[i].cost);
      assert(buttons[i]->variant == i);
    }
    auto priceOf = [](const char* id) {
      const Item* item = findItem(id);
      assert(item != nullptr);
      return item->price;
    };
    assert(priceOf("palheta_classica") == 0 && priceOf("palheta_flex") == 250);
    assert(priceOf("palheta_carbono") == 800 && priceOf("palheta_dourada") == 2000);
    assert(priceOf("palheta_titanio") == 5000);
    assert(priceOf("campo_classico") == 0 && priceOf("campo_listrado_pro") == 600);
    assert(priceOf("mesa_madeira_nobre") == 1200 && priceOf("campo_noturno") == 2500);
    assert(priceOf("mesa_ouro") == 6000);
    assert(priceOf("caixa_bairro") == 300 && priceOf("caixa_estadio") == 1000);
    assert(priceOf("caixa_lenda") == 3000);
    assert(priceOf("efeito_confete_classico") == 0);
    assert(priceOf("efeito_chuva_dourada") == 700 && priceOf("efeito_fogos") == 1800);
    assert(priceOf("efeito_aurora") == 4000);
    assert(priceOf("arena_brasil") == 0 && priceOf("arena_espacial") == 1500);
    assert(priceOf("arena_urbana") == 2500);
    // Arenas sao so visual: sem bonus de forca/precisao
    for (const Item* item : itemsInCategory(kArenas))
      assert(item->powerPct == 0 && item->precisionPct == 0);
    // Palhetas: bonus crescente, total maximo +4%
    int prevTotal = -1;
    for (const Item* item : itemsInCategory(kPaddles)) {
      int total = item->powerPct + item->precisionPct;
      assert(total > prevTotal && total <= 4);
      prevTotal = total;
    }
    // Recompensas da economia inalteradas
    assert(kCoinsGoal == 10 && kCoinsWin == 50 && kCoinsDraw == 20);
    assert(kCoinsComplete == 30 && kCoinsCleanSheet == 25 && kCoinsHatTrick == 30);
  }
  {  // 16. Loja: compra, saldo insuficiente, ja possui, pre-requisito, equipar
    using namespace fb::shop;
    Wallet w;
    assert(w.coins == 0);
    for (int c = 0; c < kCategoryCount; c++) {  // padroes gratis equipados
      assert(w.equippedItem(c) != nullptr && w.equippedItem(c)->price == 0);
      assert(w.owns(w.equippedItem(c)->id));
    }
    assert(w.buy("palheta_flex") == kInsufficientCoins && w.coins == 0);
    assert(w.buy("item_que_nao_existe") == kUnknownItem);
    assert(w.buy("botao_bronze") == kLockedPrerequisite);  // sequencial
    w.earn(1000);
    assert(w.buy("palheta_flex") == kBought && w.coins == 750);
    assert(w.owns("palheta_flex") && !w.isEquipped("palheta_flex"));  // UI equipa
    assert(w.buy("palheta_flex") == kAlreadyOwned && w.coins == 750);
    assert(w.equip("palheta_flex") && w.equippedVariant(kPaddles) == 1);
    assert(!w.equip("palheta_titanio"));  // nao possui
    assert(w.buy("botao_madeira") == kBought && w.coins == 600);
    assert(w.buy("botao_bronze") == kBought && w.coins == 200);
    assert(w.equip("botao_bronze") && w.equippedVariant(kButtons) == 2);
    assert(w.equip("botao_plastico") && w.equippedVariant(kButtons) == 0);
    w.earn(-50);  // ganho negativo e ignorado
    assert(w.coins == 200);
  }
  {  // 17. Loja: persistencia da linha SHOP1 e tolerancia a save antigo
    using namespace fb::shop;
    Wallet w;
    w.earn(5000);
    assert(w.buy("mesa_madeira_nobre") == kBought);
    assert(w.buy("caixa_estadio") == kBought);
    assert(w.buy("efeito_fogos") == kBought);
    w.equip("mesa_madeira_nobre"); w.equip("caixa_estadio"); w.equip("efeito_fogos");
    w.earn(1000);
    assert(w.buy("arena_espacial") == kBought);
    w.equip("arena_espacial");
    std::string line = w.toSaveLine();
    Wallet restored;
    assert(restored.fromSaveLine(line));
    assert(restored.owns("mesa_madeira_nobre") && restored.owns("caixa_estadio"));
    assert(restored.equippedVariant(kTables) == 2);
    assert(restored.equippedVariant(kBoxes) == 2);
    assert(restored.equippedVariant(kEffects) == 2);
    assert(restored.equippedVariant(kArenas) == 1);
    // Save antigo (sem linha da loja): nao quebra, padroes valem
    Wallet old;
    assert(!old.fromSaveLine(""));
    assert(!old.fromSaveLine("123 2 1"));
    assert(old.equippedVariant(kTables) == 0 && old.owns("campo_classico"));
    // Linha com ids desconhecidos/malformados: ignora e mantem o valido
    Wallet tolerant;
    assert(tolerant.fromSaveLine(
        "SHOP1 owned=lixo,mesa_ouro,, equipped=botao_plastico,xxx,mesa_ouro"));
    assert(tolerant.owns("mesa_ouro") && tolerant.equippedVariant(kTables) == 4);
    assert(tolerant.equippedVariant(kPaddles) == 0);  // invalido -> padrao
  }
  {  // 18. Palheta afeta o peteleco no maximo ~+4%; IAP futuro so documentado
    Body a, b;
    float va = flick(a, 0, -1, 0.8f, 0);
    float vb = flick(b, 0, -1, 0.8f, 0, 0.02f, 0.02f);  // palheta titanio
    assert(vb > va && vb < va * 1.045f);
    bool sawCoins500 = false;
    for (const auto& product : fb::shop::kFutureIapProducts)
      if (std::string(product.id) == "coins_500") {
        sawCoins500 = true;
        assert(product.coins == 500);
        assert(std::string(product.kind) == "consumivel");
      }
    assert(sawCoins500);
  }
  {  // 19. Som sintetizado: partituras validas e mixer limitado
    using namespace fbaudio;
    const Sound all[] = {kClick, kGrab, kFlick, kImpact, kBallImpact,
                         kGoalFor, kGoalAgainst, kWhistle, kWhistleEnd,
                         kBuy, kError};
    for (Sound snd : all) {
      auto notes = scoreFor(snd, 1.0f);
      assert(!notes.empty());
      for (const Note& n : notes) {
        assert(n.freq > 0 && n.freqEnd > 0 && n.duration > 0);
        assert(n.amplitude > 0 && n.amplitude <= 0.65f);
        assert(n.delay >= 0 && n.delay + n.duration < 2.0f);
      }
    }
    // Forca maior = peteleco mais alto e mais longo; fora da faixa e grampeada
    assert(scoreFor(kFlick, 1.0f)[0].amplitude > scoreFor(kFlick, 0.0f)[0].amplitude);
    assert(scoreFor(kFlick, 9.0f)[0].amplitude == scoreFor(kFlick, 1.0f)[0].amplitude);
    assert(scoreFor(kGoalFor, 0.5f).size() > scoreFor(kGoalAgainst, 0.5f).size());
    // Mixer: silencio sem eventos, som audivel e sempre dentro de +-1
    Mixer mixer;
    float buf[4800 * 2];
    mixer.render(buf, 4800, 2, 48000);
    for (float v : buf) assert(v == 0.0f);
    mixer.play(kGoalFor);
    mixer.play(kFlick, 1.0f);
    assert(mixer.queuedForTest() > 0);
    float peak = 0;
    for (int chunk = 0; chunk < 20; chunk++) {
      mixer.render(buf, 4800, 2, 48000);
      for (float v : buf) {
        assert(v >= -1.0f && v <= 1.0f);
        peak = std::max(peak, std::fabs(v));
      }
    }
    assert(peak > 0.05f);  // tocou de verdade
    // Depois de ~2 s volta ao silencio (vozes encerram)
    mixer.render(buf, 4800, 2, 48000);
    float tail = 0;
    for (float v : buf) tail = std::max(tail, std::fabs(v));
    assert(tail < 0.001f);
  }

  // ---- Giro ao redor da mesa (camera.hpp) ----
  {
    using namespace orbitcam;
    // Ida e volta mira: mesa -> tela -> mesa em varios angulos/zooms
    for (float yaw : {0.0f, 0.7f, -1.57f, 3.14f, 5.5f})
      for (float zoom : {0.72f, 1.0f, 1.65f}) {
        float sx, sz, bx, bz;
        tableToScreen(yaw, zoom, 0.31f, -0.83f, sx, sz);
        screenToTable(yaw, zoom, sx, sz, bx, bz);
        assert(std::fabs(bx - 0.31f) < 1e-5f && std::fabs(bz + 0.83f) < 1e-5f);
      }
    // Empurrar para a direita move a vista para o lado direito (yaw cai)
    OrbitCam cam;
    for (int i = 0; i < 60; i++) cam.update(1.0f, 1.0f / 60.0f, false);
    assert(cam.target < -0.9f && cam.target > -1.3f);  // ~66 graus em 1 s
    float held = cam.target;
    for (int i = 0; i < 60; i++) cam.update(0.0f, 1.0f / 60.0f, false);
    assert(cam.target == held);                        // solta: para
    assert(std::fabs(cam.yaw - cam.target) < 0.01f);  // assentou
    // Zona morta nao gira; bloqueado (puxada) congela
    OrbitCam cam2;
    cam2.update(0.1f, 1.0f, false);
    assert(cam2.target == 0.0f);
    cam2.update(1.0f, 1.0f, true);
    assert(cam2.target == 0.0f && cam2.yaw == 0.0f);
    // Passos de 45 graus com trava: segurar nao repete
    OrbitCam snap;
    snap.snap = true;
    for (int i = 0; i < 120; i++) snap.update(1.0f, 1.0f / 60.0f, false);
    assert(std::fabs(snap.target + kSnapStep) < 1e-6f);
    snap.update(0.0f, 1.0f / 60.0f, false);            // volta ao centro
    snap.update(-1.0f, 1.0f / 60.0f, false);           // passo de volta
    assert(std::fabs(snap.target) < 1e-6f);
    // Reset volta pelo caminho curto mesmo apos mais de uma volta
    OrbitCam cam3;
    cam3.yaw = cam3.target = 3.0f * kPi;               // 540 graus
    cam3.reset();
    assert(std::fabs(normalizeAngle(cam3.target)) < 1e-6f);
    assert(std::fabs(cam3.target - cam3.yaw) <= kPi + 1e-6f);
  }
  {  // 21. Fisica realista: atrito por velocidade, alambrado, efeito
    // Restituicao diferenciada: bola viva, botao menos, pancada absorve
    Body ball; ball.isBall = true;
    Body disc; Body disc2;
    assert(restitutionFor(ball, disc, 0.3f) > restitutionFor(disc, disc2, 0.3f));
    assert(restitutionFor(ball, disc, 2.5f) < restitutionFor(ball, disc, 0.3f));
    // Atrito: peca lenta para de vez (rolamento), rapida desliza longe
    Match m = createMatch();
    for (auto& b : m.bodies) if (!b.isBall) { b.x = b.x < 0 ? -0.8f : 0.8f; }
    m.ball().x = 0; m.ball().z = 0.6f; m.ball().vz = -0.25f;
    run(m, 3);
    assert(speed(m.ball()) == 0.0f);            // parou, sem creep
    assert(m.ball().z > -0.2f);                 // e nao foi longe
    Match m2 = createMatch();
    for (auto& b : m2.bodies) if (!b.isBall) { b.x = b.x < 0 ? -0.8f : 0.8f; }
    m2.ball().x = 0; m2.ball().z = 0.9f; m2.ball().vz = -2.6f;
    float z0 = m2.ball().z;
    run(m2, 0.7f);
    assert(z0 - m2.ball().z > 0.9f);            // rapida desliza bem
    // Alambrado: rebate com perda normal E tangencial + giro induzido
    Match m3 = createMatch();
    for (auto& b : m3.bodies) if (!b.isBall) { b.x = 0; b.z = 1.1f; }
    m3.ball().x = 0.70f; m3.ball().z = 0; m3.ball().vx = 1.6f; m3.ball().vz = 0.9f;
    bool bounced = false;
    for (float t = 0; t < 1.0f; t += 1.0f / 60.0f) {
      step(m3, 1.0f / 60.0f);
      if (m3.ball().vx < 0) { bounced = true; break; }
    }
    assert(bounced);
    assert(std::fabs(m3.ball().vx) < 1.6f * 0.75f);   // perda normal
    assert(std::fabs(m3.ball().vz) < 0.9f * 0.92f);   // perda tangencial
    assert(std::fabs(m3.ball().spin) > 0.05f);        // raspao gera giro
    // Efeito/curva: bola girando desvia para o lado do giro
    Match m4 = createMatch();
    for (auto& b : m4.bodies) if (!b.isBall) { b.x = b.x < 0 ? -0.8f : 0.8f; }
    m4.ball().x = 0; m4.ball().z = 0.7f; m4.ball().vz = -1.4f;
    m4.ball().spin = 9.0f; m4.lastTouchTeam = kPlayer;
    run(m4, 0.8f);
    assert(m4.ball().x > 0.015f);               // curvou (Magnus)
    Match m5 = createMatch();
    for (auto& b : m5.bodies) if (!b.isBall) { b.x = b.x < 0 ? -0.8f : 0.8f; }
    m5.ball().x = 0; m5.ball().z = 0.7f; m5.ball().vz = -1.4f;
    run(m5, 0.8f);
    assert(std::fabs(m5.ball().x) < 0.002f);    // sem giro, vai reto
    // Choque descentralizado transfere giro p/ bola e botao (atrito tang.)
    Match m6 = createMatch();
    Body* a = byId(m6, 18);
    a->x = -0.10f; a->z = 0.10f;
    m6.ball().x = 0.0f; m6.ball().z = 0.0f;
    for (auto& b : m6.bodies)
      if (!b.isBall && b.id != 18) { b.x = b.x < 0 ? -0.8f : 0.8f; b.z = 1.1f; }
    flick(*a, 0.75f, -0.65f, 0.55f);
    run(m6, 0.8f);
    assert(std::fabs(m6.ball().spin) > 0.05f || std::fabs(a->spin) > 0.02f);
  }
  {  // 22. Camera: mola independente de fps, sem overshoot, zoom suave
    using namespace orbitcam;
    auto simulate = [](float hz) {
      float v = 0, vel = 0;
      for (float t = 0; t < 0.5f; t += 1.0f / hz)
        v = smoothDamp(v, 1.0f, vel, kYawSmoothTime, 1.0f / hz, kYawMaxSpeed);
      return v;
    };
    float at30 = simulate(30.0f), at120 = simulate(120.0f);
    assert(std::fabs(at30 - at120) < 0.03f);    // mesmo resultado, fps diverso
    assert(at30 > 0.85f && at30 <= 1.0f);       // chegou sem passar do alvo
    // Giro em passos: velocidade angular limitada (conforto)
    OrbitCam snap; snap.snap = true;
    snap.update(1.0f, 1.0f / 60.0f, false);
    float prev = snap.yaw, maxRate = 0;
    for (int i = 0; i < 180; i++) {
      snap.update(0.0f, 1.0f / 60.0f, false);
      maxRate = std::max(maxRate, std::fabs(snap.yaw - prev) * 60.0f);
      prev = snap.yaw;
    }
    assert(maxRate <= kYawMaxSpeed * 1.15f);
    assert(std::fabs(snap.yaw - snap.target) < 0.001f);  // assentou exato
    // Zoom: zona morta, limites, bloqueio e assentamento
    ZoomCam z;
    z.update(0.1f, 1.0f, false, 0.72f, 1.65f);
    assert(z.target == 1.0f);
    for (int i = 0; i < 240; i++) z.update(1.0f, 1.0f / 60.0f, false, 0.72f, 1.65f);
    assert(z.target <= 1.65f && z.value > 1.55f && z.value <= 1.65f);
    float heldTarget = z.target;
    z.update(-1.0f, 1.0f, true, 0.72f, 1.65f);  // bloqueado na puxada
    assert(z.target == heldTarget);
    z.reset();
    for (int i = 0; i < 240; i++) z.update(0.0f, 1.0f / 60.0f, false, 0.72f, 1.65f);
    assert(std::fabs(z.value - 1.0f) < 0.001f);
  }
  std::printf("OK: 22 testes de fisica/progressao/times/loja/som/giro (C++) passaram\n");
  return 0;
}
