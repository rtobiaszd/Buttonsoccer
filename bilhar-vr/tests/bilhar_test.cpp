// Testes de fisica/regras do Bilhar VR no host: g++ -std=c++17 -I app/src/main/cpp tests/bilhar_test.cpp -o /tmp/bilhar_test && /tmp/bilhar_test
#include <cassert>
#include <cmath>
#include <cstdio>
#include "audio.hpp"
#include "bilhar.hpp"
#include "camera.hpp"
#include "shop.hpp"

using namespace bv;

static Ball& byNumber(Table& t, int n) {
  for (auto& b : t.balls) if (b.number == n) return b;
  return t.balls[0];
}
static void runUntilStop(Table& t, float maxSec = 30.0f) {
  for (float s = 0; s < maxSec; s += 1.0f / 60.0f)
    if (t.step(1.0f / 60.0f)) return;
}

int main() {
  int passed = 0;
  auto check = [&](bool cond, const char* name) {
    if (!cond) { std::printf("FALHOU: %s\n", name); return 1; }
    std::printf("ok: %s\n", name);
    passed++;
    return 0;
  };
  int fails = 0;

  // 1. Setup dos modos
  {
    Match m; m.start(kPool8);
    fails += check(m.table.balls.size() == 16, "pool: 16 bolas");
    m.start(kSinuca);
    fails += check(m.table.balls.size() == 16 && m.table.hasPockets(), "sinuca: 15 + branca com cacapas");
    m.start(kCarom);
    fails += check(m.table.balls.size() == 3 && !m.table.hasPockets(), "carambola: 3 bolas sem cacapa");
    m.start(kFree);
    fails += check(m.table.activeObjects() == 15, "treino: 15 bolas");
  }

  // 2. Tacada move a branca e para pelo atrito
  {
    Match m; m.start(kFree);
    float z0 = m.table.cue().z;
    m.table.shoot(0, 1, 0.4f, 0);
    runUntilStop(m.table);
    fails += check(m.table.cue().z > z0 + 0.2f || !m.table.cue().active,
                   "tacada desloca a branca");
    fails += check(m.table.allStopped(), "bolas param pelo atrito");
  }

  // 3. Colisao transfere momento
  {
    Table t; t.setup(kFree);
    for (auto& b : t.balls) if (b.number > 1) b.active = false;
    t.balls[1].x = 0; t.balls[1].z = 0;
    t.cue().x = 0; t.cue().z = -0.5f;
    t.shoot(0, 1, 0.5f, 0);
    float maxZ = 0;
    for (int i = 0; i < 1800; i++) {
      maxZ = std::max(maxZ, t.balls[1].z);
      if (t.step(1.0f / 60.0f)) break;
    }
    fails += check(maxZ > 0.5f, "colisao empurra a bola alvo");
    fails += check(t.ev.firstContact == 1, "primeiro contato registrado");
  }

  // 4. Cacapa captura e regra da sinuca pontua pelo numero
  {
    Match m; m.start(kSinuca);
    for (auto& b : m.table.balls) if (b.number != 0 && b.number != 7) b.active = false;
    Ball& seven = byNumber(m.table, 7);
    seven.x = kHalfW - 0.10f; seven.z = kHalfL - 0.10f;
    m.table.cue().x = seven.x - 0.45f; m.table.cue().z = seven.z - 0.45f;
    m.table.shoot(1, 1, 0.55f, 0);
    runUntilStop(m.table);
    std::string msg = m.resolveShot();
    fails += check(!seven.active && m.score[0] == 7 && m.turn == 0,
                   "sinuca: encaçapar a 7 vale 7 e mantem a vez");
    (void)msg;
  }

  // 5. Falta: branca encaçapada na sinuca tira 4 e repoe
  {
    Match m; m.start(kSinuca);
    m.score[0] = 10;
    m.table.cue().x = kHalfW - 0.25f; m.table.cue().z = kHalfL - 0.25f;
    m.table.shoot(1, 1, 0.6f, 0);
    runUntilStop(m.table);
    m.resolveShot();
    fails += check(m.score[0] == 6 && m.table.cue().active && m.turn == 1,
                   "sinuca: falta da branca -4, repoe e passa a vez");
  }

  // 6. Pool: grupo definido e bola 8 antes da hora perde
  {
    Match m; m.start(kPool8);
    for (auto& b : m.table.balls) if (b.number != 0 && b.number != 3 && b.number != 8) b.active = false;
    Ball& three = byNumber(m.table, 3);
    three.x = kHalfW - 0.10f; three.z = kHalfL - 0.10f;
    m.table.cue().x = three.x - 0.45f; m.table.cue().z = three.z - 0.45f;
    m.table.shoot(1, 1, 0.55f, 0);
    runUntilStop(m.table);
    m.resolveShot();
    fails += check(m.group[0] == 0 && m.group[1] == 1 && m.turn == 0,
                   "pool: grupo lisa definido e continua");
    // Agora encaçapa a 8 com bola do grupo ainda na mesa? Nao ha: resta so a 8.
    Ball& eight = byNumber(m.table, 8);
    eight.x = kHalfW - 0.10f; eight.z = kHalfL - 0.10f;
    m.table.cue().x = eight.x - 0.45f; m.table.cue().z = eight.z - 0.45f;
    m.table.shoot(1, 1, 0.55f, 0);
    runUntilStop(m.table);
    m.resolveShot();
    fails += check(m.over && m.winner == 0, "pool: bola 8 no fim vence");
  }
  {
    Match m; m.start(kPool8);
    Ball& eight = byNumber(m.table, 8);
    eight.x = kHalfW - 0.10f; eight.z = kHalfL - 0.10f;
    m.table.cue().x = eight.x - 0.45f; m.table.cue().z = eight.z - 0.45f;
    m.table.shoot(1, 1, 0.55f, 0);
    runUntilStop(m.table);
    m.resolveShot();
    fails += check(m.over && m.winner == 1, "pool: bola 8 antes da hora perde");
  }

  // 7. Carambola: ponto exige 3 tabelas antes da segunda bola
  {
    Match m; m.start(kCarom);
    m.table.ev.hitRed = m.table.ev.hitYellow = true;
    m.table.ev.cushionsBeforeSecond = 3;
    m.resolveShot();
    fails += check(m.score[0] == 1 && m.turn == 0, "carambola: ponto com 3 tabelas");
    Match m2; m2.start(kCarom);
    m2.table.ev.hitRed = m2.table.ev.hitYellow = true;
    m2.table.ev.cushionsBeforeSecond = 2;
    m2.resolveShot();
    fails += check(m2.score[0] == 0 && m2.turn == 1, "carambola: sem 3 tabelas nao pontua");
  }

  // 8. Tabela rebate e efeito curva a trajetoria
  {
    Table t; t.setup(kCarom);
    t.cue().x = 0; t.cue().z = 0;
    t.balls[1].active = t.balls[2].active = false;
    t.shoot(1, 0, 0.5f, 0);
    runUntilStop(t);
    fails += check(t.ev.cushions >= 1, "tabela rebate a branca");
    Table t2; t2.setup(kCarom);
    t2.cue().x = 0; t2.cue().z = -1.0f;
    t2.balls[1].active = t2.balls[2].active = false;
    t2.shoot(0, 1, 0.45f, 1.0f);
    for (int i = 0; i < 40; i++) t2.step(1.0f / 60.0f);
    fails += check(std::fabs(t2.cue().x) > 0.01f, "efeito lateral curva a branca");
  }

  // 9. IA escolhe tacada valida
  {
    Match m; m.start(kPool8);
    m.turn = 1;
    AiShot s = aiChooseShot(m, 0.01f);
    fails += check(s.valid && s.power > 0 && s.power <= 1.0f, "IA escolhe tacada");
    Match c; c.start(kCarom); c.turn = 1;
    fails += check(aiChooseShot(c, 0).valid, "IA carambola escolhe tacada");
  }

  // 10. Progressao de tacos: compra sequencial e atributos
  {
    Progression p;
    fails += check(!p.buyNext(), "sem moedas nao desbloqueia");
    p.award(150);
    fails += check(p.buyNext() && p.unlocked == 1 && p.coins == 0, "madeira por 150 moedas");
    fails += check(p.powerScale() > 1.0f && p.aimErrorScale() < 1.15f,
                   "atributos melhoram com material");
    fails += check(!p.equip(5) && p.equip(0), "equipar so desbloqueado");
  }


  // 11. Loja: catalogo completo, ids unicos/estaveis e precos pedidos
  {
    auto& cat = shopCatalog();
    fails += check(cat.size() == 25, "loja: 25 itens (8 tacos+5 giz+4 feltros+4 bolas+4 efeitos)");
    bool unique = true;
    for (size_t i = 0; i < cat.size(); i++)
      for (size_t j = i + 1; j < cat.size(); j++)
        if (std::string(cat[i].id) == cat[j].id) unique = false;
    fails += check(unique, "loja: ids unicos");
    auto price = [&](const char* id) {
      const ShopItem* it = shopItemById(id);
      return it ? it->price : -1;
    };
    fails += check(price("chalk_azul_classico") == 0 && price("chalk_verde") == 200 &&
                   price("chalk_vermelho") == 600 && price("chalk_dourado") == 1500 &&
                   price("chalk_diamante") == 4000, "loja: precos do giz");
    fails += check(price("felt_verde_classico") == 0 && price("felt_azul_pro") == 600 &&
                   price("felt_vermelho") == 1200 && price("felt_preto_ouro") == 3000,
                   "loja: precos dos feltros");
    fails += check(price("balls_classicas") == 0 && price("balls_perola") == 900 &&
                   price("balls_neon") == 2000 && price("balls_ouro") == 5000,
                   "loja: precos das bolas");
    fails += check(price("fx_confete_classico") == 0 && price("fx_brilho_dourado") == 700 &&
                   price("fx_fogos") == 1800 && price("fx_aurora") == 4000,
                   "loja: precos dos efeitos");
    fails += check(price("cue_plastico") == 0 && price("cue_madeira") == 150 &&
                   price("cue_titanio") == 11000, "loja: tacos mantem custos");
    bool cats = shopItemsInCategory(kCatCue).size() == 8 &&
                shopItemsInCategory(kCatChalk).size() == 5 &&
                shopItemsInCategory(kCatFelt).size() == 4 &&
                shopItemsInCategory(kCatBalls).size() == 4 &&
                shopItemsInCategory(kCatFx).size() == 4;
    fails += check(cats, "loja: itens por categoria");
    bool fields = true;
    for (auto& it : cat)
      if (!it.id[0] || !it.name[0] || !it.desc[0] || it.price < 0 ||
          it.rarity < kCommon || it.rarity > kLegendary)
        fields = false;
    fails += check(fields, "loja: id/categoria/nome/preco/desc/raridade presentes");
  }

  // 12. Carteira: padroes, compra validada, equipar por categoria
  {
    Wallet w;
    fails += check(w.coins == 0 && w.owns("cue_plastico") && w.owns("chalk_azul_classico") &&
                   w.owns("felt_verde_classico") && w.owns("balls_classicas") &&
                   w.owns("fx_confete_classico"), "carteira: itens iniciais possuidos");
    fails += check(w.equippedVariant(kCatCue) == 0 && w.equippedVariant(kCatFx) == 0 &&
                   w.chalkSpinBonus() == 0.0f, "carteira: equipados padrao");
    fails += check(w.buy("chalk_verde") == kInsufficientCoins && w.coins == 0 &&
                   !w.owns("chalk_verde"), "compra: saldo insuficiente nao debita");
    fails += check(w.buy("nao_existe") == kUnknownItem, "compra: item desconhecido");
    fails += check(w.buy("cue_ouro") == kLockedPrerequisite,
                   "compra: taco fora da escada bloqueado");
    w.award(1000);
    fails += check(w.buy("chalk_verde") == kBought && w.coins == 800 &&
                   w.owns("chalk_verde") && w.equippedVariant(kCatChalk) == 1,
                   "compra: giz verde debita e equipa");
    fails += check(w.buy("chalk_verde") == kAlreadyOwned && w.coins == 800,
                   "compra: ja possuido nao debita de novo");
    fails += check(w.equip("chalk_azul_classico") && w.equippedVariant(kCatChalk) == 0 &&
                   w.equip("chalk_verde") && !w.equip("chalk_diamante"),
                   "equipar: so item possuido");
    fails += check(w.buy("cue_madeira") == kBought && w.unlocked == 1 &&
                   w.equipped == 1 && w.coins == 650,
                   "compra: taco de madeira avanca a escada");
    fails += check(w.equip("cue_plastico") && w.equipped == 0 &&
                   w.powerScale() == 1.0f, "equipar: voltar ao plastico");
    fails += check(w.buy("felt_azul_pro") == kBought && w.coins == 50 &&
                   w.equippedVariant(kCatFelt) == 1, "compra: feltro azul pro");
    // Bonus de giz com teto de +5%
    Wallet w2; w2.award(10000);
    w2.buy("chalk_diamante");
    fails += check(std::fabs(w2.chalkSpinBonus() - 0.05f) < 1e-6f,
                   "giz diamante: bonus de efeito +5% (teto)");
  }

  // 13. Persistencia: roundtrip, save antigo e leitura tolerante
  {
    Wallet w; w.award(5000);
    w.buy("cue_madeira"); w.buy("chalk_vermelho"); w.buy("balls_neon");
    w.buy("fx_fogos"); w.equip("chalk_azul_classico");
    std::string saved = w.serialize();
    Wallet r; r.deserialize(saved);
    fails += check(r.coins == w.coins && r.unlocked == 1 && r.equipped == 1 &&
                   r.owns("balls_neon") && r.owns("fx_fogos") &&
                   r.equippedVariant(kCatBalls) == 2 &&
                   r.equippedVariant(kCatChalk) == 0,
                   "save: roundtrip da loja");
    // Save antigo (so a 1a linha): moedas/tacos continuam.
    Wallet old; old.deserialize("1234 3 2\n");
    fails += check(old.coins == 1234 && old.unlocked == 3 && old.equipped == 2 &&
                   old.owns("cue_prata") && old.owns("chalk_azul_classico") &&
                   old.equippedVariant(kCatFelt) == 0,
                   "save antigo: moedas e tacos preservados");
    // Campos desconhecidos/corrompidos nao quebram nem inventam itens.
    Wallet tol;
    tol.deserialize("500 1 1\nowned item_futuro_x\nequip 9 chalk_verde\nlixo\n"
                    "equip 1 chalk_diamante\nowned chalk_verde\nequip 1 chalk_verde\n");
    fails += check(tol.coins == 500 && tol.owns("chalk_verde") &&
                   !tol.owns("item_futuro_x") &&
                   tol.equippedVariant(kCatChalk) == 1,
                   "save: leitura tolerante a campos novos/desconhecidos");
    Wallet empty; empty.deserialize("");
    fails += check(empty.coins == 0 && empty.owns("cue_plastico"),
                   "save vazio: padroes");
  }

  // 14. Economia e visuais puros
  {
    fails += check(shotReward(1, false) == 10 && shotReward(2, false) == 40 &&
                   shotReward(0, true) == 20 && shotReward(0, false) == 0,
                   "economia: encaçapar/dupla/carambola");
    fails += check(matchReward(true, false) == 150 &&
                   matchReward(false, true) == 90 &&
                   matchReward(false, false) == 50,
                   "economia: partida/vitoria/empate");
    // Vitoria tipica (8 bolas) compra o giz verde; feltro azul em ~3.
    int typicalWin = 8 * kRewardPocket + matchReward(true, false);
    fails += check(typicalWin == 230 && typicalWin >= 200 && typicalWin * 3 >= 600,
                   "economia: ritmo coerente com os precos");
    RGB base{0.85f, 0.10f, 0.12f};
    RGB pearl = ballFinishColor(base, 1);
    RGB neon = ballFinishColor(base, 2);
    RGB gold = ballFinishColor(base, 3);
    fails += check(pearl.r > base.r && pearl.g > base.g, "bolas perola: clareia");
    fails += check(std::fabs(neon.r - 1.0f) < 1e-6f, "bolas neon: satura");
    fails += check(gold.g > base.g && gold.b > base.b, "bolas ouro: doura");
    fails += check(ballFinishColor(base, 0).r == base.r, "bolas classicas: iguais");
    fails += check(!kIapEnabled && std::string(kFutureCoinPacks[0].productId) == "coins_500",
                   "IAP futuro documentado e desligado");
  }


  // ---- Giro ao redor da mesa (camera.hpp) ----
  {
    using namespace orbitcam;
    bool roundTrip = true;
    for (float yaw : {0.0f, 0.7f, -1.57f, 3.14f, 5.5f})
      for (float zoom : {0.65f, 1.0f, 1.7f}) {
        float sx, sz, bx, bz;
        tableToScreen(yaw, zoom, -0.42f, 0.66f, sx, sz);
        screenToTable(yaw, zoom, sx, sz, bx, bz);
        if (std::fabs(bx + 0.42f) > 1e-5f || std::fabs(bz - 0.66f) > 1e-5f)
          roundTrip = false;
      }
    fails += check(roundTrip, "giro: mira ida e volta em angulos/zooms");
    OrbitCam cam;
    for (int i = 0; i < 60; i++) cam.update(1.0f, 1.0f / 60.0f, false);
    fails += check(cam.target < -0.9f && cam.target > -1.3f,
                   "giro suave: direita move vista p/ direita ~66 graus/s");
    float held = cam.target;
    for (int i = 0; i < 60; i++) cam.update(0.0f, 1.0f / 60.0f, false);
    fails += check(cam.target == held && std::fabs(cam.yaw - cam.target) < 0.01f,
                   "giro: soltar para e assenta");
    OrbitCam blocked;
    blocked.update(1.0f, 1.0f, true);
    fails += check(blocked.target == 0.0f && blocked.yaw == 0.0f,
                   "giro: congela durante a tacada");
    OrbitCam snap;
    snap.snap = true;
    for (int i = 0; i < 120; i++) snap.update(1.0f, 1.0f / 60.0f, false);
    bool oneStep = std::fabs(snap.target + kSnapStep) < 1e-6f;
    snap.update(0.0f, 1.0f / 60.0f, false);
    snap.update(-1.0f, 1.0f / 60.0f, false);
    fails += check(oneStep && std::fabs(snap.target) < 1e-6f,
                   "giro: passos de 45 graus com trava");
    OrbitCam cam3;
    cam3.yaw = cam3.target = 3.0f * kPi;
    cam3.reset();
    fails += check(std::fabs(normalizeAngle(cam3.target)) < 1e-6f &&
                       std::fabs(cam3.target - cam3.yaw) <= kPi + 1e-6f,
                   "giro: reset pelo caminho curto");
  }
  // ---- Som sintetizado (audio.hpp) + eventos de tabela ----
  {
    using namespace bvaudio;
    const Sound all[] = {kClick, kChalk, kCueHit, kBallClack, kCushion,
                         kPocket, kPoint, kFoul, kWin, kLose, kBuy, kError};
    bool scoresOk = true;
    for (Sound snd : all) {
      auto notes = scoreFor(snd, 1.0f);
      if (notes.empty()) scoresOk = false;
      for (const Note& n : notes)
        if (!(n.freq > 0 && n.freqEnd > 0 && n.duration > 0 &&
              n.amplitude > 0 && n.amplitude <= 0.65f && n.delay >= 0 &&
              n.delay + n.duration < 2.0f))
          scoresOk = false;
    }
    fails += check(scoresOk, "som: partituras validas e curtas");
    fails += check(scoreFor(kCueHit, 1.0f)[0].amplitude >
                       scoreFor(kCueHit, 0.0f)[0].amplitude &&
                       scoreFor(kCueHit, 9.0f)[0].amplitude ==
                           scoreFor(kCueHit, 1.0f)[0].amplitude,
                   "som: tacada mais forte = mais alta, forca grampeada");
    fails += check(scoreFor(kBallClack, 0.8f)[0].freq >
                       scoreFor(kCushion, 0.8f)[0].freq * 5,
                   "som: clique bola-bola bem mais agudo que o baque da tabela");
    fails += check(scoreFor(kPocket, 0.8f).size() >= 3 &&
                       scoreFor(kPocket, 0.8f).back().delay > 0,
                   "som: cacapa tem clique + baques atrasados");
    // Mixer: silencio antes, som durante, limitado a +-1, silencio depois.
    Mixer mixer;
    float buf[480 * 2];
    mixer.render(buf, 480, 2, 48000);
    bool silent = true;
    for (float v : buf) if (v != 0.0f) silent = false;
    fails += check(silent, "som: mixer em silencio sem eventos");
    mixer.play(kBallClack, 1.0f);
    mixer.play(kPocket, 1.0f);
    mixer.play(kWin);
    float peak = 0;
    for (int chunk = 0; chunk < 200; chunk++) {
      mixer.render(buf, 480, 2, 48000);
      for (float v : buf) peak = std::max(peak, std::fabs(v));
    }
    fails += check(peak > 0.1f && peak <= 1.0f,
                   "som: mixer audivel e limitado a +-1");
    mixer.render(buf, 480, 2, 48000);
    silent = true;
    for (float v : buf) if (v != 0.0f) silent = false;
    fails += check(silent, "som: mixer volta ao silencio");
    // Tabela gera evento com forca (para o baque) sem quebrar a contagem
    // de tabelas da branca usada na carambola.
    Match m; m.start(kCarom);
    m.table.shoot(-1, 0.15f, 0.9f, 0);  // branca na tabela lateral livre
    bool sawCushionImpact = false;
    for (int i = 0; i < 60 * 10 && !sawCushionImpact; i++) {
      m.table.step(1.0f / 60.0f);
      if (!m.table.ev.cushionImpacts.empty() &&
          m.table.ev.cushionImpacts[0].strength > 0.3f)
        sawCushionImpact = true;
      m.table.ev.cushionImpacts.clear();
      m.table.ev.impacts.clear();
    }
    fails += check(sawCushionImpact && m.table.ev.cushions >= 1,
                   "tabela: evento de impacto com forca + contagem da branca");
  }

  // ---- Fisica realista: arrasto, efeito, tabela e colisao ----
  {
    // Arrasto: desaceleracao cresce com a velocidade (rolamento+quadratico)
    fails += check(rollDecel(4.0f) > rollDecel(1.0f) &&
                   rollDecel(1.0f) > rollDecel(0.1f) &&
                   rollDecel(0.1f) > 0.30f,
                   "fisica: arrasto cresce com a velocidade");
    fails += check(cushionRestitution(0.2f) > cushionRestitution(3.5f) &&
                   ballRestitution(0.2f) > ballRestitution(3.5f) &&
                   ballRestitution(3.5f) > 0.85f,
                   "fisica: restituicao cai na pancada forte");
    // Bola lenta rola longe; bola rapida para em distancia finita e
    // menor que o dobro da lenta (arrasto quadratico morde).
    auto rollDistance = [](float speed) {
      Table t; t.setup(kCarom);
      t.balls[1].active = t.balls[2].active = false;
      t.cue().x = -0.6f; t.cue().z = 0; t.cue().vx = speed; t.cue().vz = 0;
      t.shotActive = true;
      float dist = 0, px = t.cue().x, pz = t.cue().z;
      for (int i = 0; i < 60 * 30; i++) {
        bool done = t.step(1.0f / 60.0f);
        dist += std::hypot(t.cue().x - px, t.cue().z - pz);
        px = t.cue().x; pz = t.cue().z;
        if (done) break;
      }
      return dist;
    };
    float dSlow = rollDistance(0.8f), dFast = rollDistance(3.2f);
    fails += check(dSlow > 0.5f && dFast > dSlow && dFast < dSlow * 9.0f,
                   "fisica: rolamento para e arrasto limita a tacada forte");
    // Efeito persiste ate a tabela e empurra ao longo dela: spins
    // opostos saem para lados opostos apos o quique.
    auto cushionKick = [](float spin) {
      Table t; t.setup(kCarom);
      t.balls[1].active = t.balls[2].active = false;
      t.cue().x = 0.45f; t.cue().z = 0;
      t.cue().vx = 1.6f; t.cue().vz = 0.0f; t.cue().spin = spin;
      t.shotActive = true;
      for (int i = 0; i < 60 * 3; i++) {
        t.step(1.0f / 60.0f);
        if (t.cue().vx < 0) break;  // acabou de quicar
      }
      return t.cue().vz;
    };
    float kickPos = cushionKick(1.0f), kickNeg = cushionKick(-1.0f);
    float kickNone = cushionKick(0.0f);
    fails += check(std::fabs(kickNone) < 0.02f &&
                   kickPos * kickNeg < 0 &&
                   std::fabs(kickPos) > 0.05f,
                   "fisica: efeito morde na tabela (lados opostos)");
    // Perda tangencial: diagonal na tabela sai com menos velocidade
    // ao longo dela do que entrou (atrito da borracha).
    {
      Table t; t.setup(kCarom);
      t.balls[1].active = t.balls[2].active = false;
      t.cue().x = 0.45f; t.cue().z = -0.6f;
      t.cue().vx = 1.4f; t.cue().vz = 1.4f;
      t.shotActive = true;
      float vzAfter = 0;
      for (int i = 0; i < 60 * 3; i++) {
        t.step(1.0f / 60.0f);
        if (t.cue().vx < 0) { vzAfter = t.cue().vz; break; }
      }
      fails += check(vzAfter > 0.8f && vzAfter < 1.32f,
                     "fisica: tabela rouba velocidade tangencial");
    }
    // Colisao de frente: alvo sai quase com a velocidade da branca,
    // branca segue um pouco (restituicao < 1) e o momento se conserva
    // aproximadamente; efeito transfere um pouco para a bola alvo.
    {
      Table t; t.setup(kFree);
      for (auto& b : t.balls) if (b.number > 1) b.active = false;
      t.balls[1].x = 0; t.balls[1].z = 0.20f;
      t.cue().x = 0; t.cue().z = -0.20f;
      t.cue().vx = 0; t.cue().vz = 2.0f; t.cue().spin = 1.0f;
      t.shotActive = true;
      float cueVz = 0, objVz = 0, objSpin = 0;
      for (int i = 0; i < 120; i++) {
        t.step(1.0f / 240.0f);
        if (t.balls[1].vz > 0.5f) {
          cueVz = t.cue().vz; objVz = t.balls[1].vz;
          objSpin = t.balls[1].spin;
          break;
        }
      }
      fails += check(objVz > 1.7f && objVz < 2.05f && cueVz > -0.05f &&
                     cueVz < 0.25f &&
                     std::fabs((cueVz + objVz) - 2.0f) < 0.12f,
                     "fisica: colisao transfere momento com restituicao");
      fails += check(objSpin > 0.02f,
                     "fisica: efeito transfere leve p/ bola alvo");
    }
    // Efeito decai com o tempo mas nao some de uma vez.
    {
      Table t; t.setup(kCarom);
      t.balls[1].active = t.balls[2].active = false;
      t.cue().x = 0; t.cue().z = -1.0f;
      t.shoot(0, 1, 0.45f, 1.0f);
      for (int i = 0; i < 30; i++) t.step(1.0f / 60.0f);  // 0,5 s
      float spinHalf = t.cue().spin;
      for (int i = 0; i < 90; i++) t.step(1.0f / 60.0f);  // +1,5 s
      fails += check(spinHalf > 0.4f && spinHalf < 0.95f &&
                     t.cue().spin < spinHalf,
                     "fisica: efeito decai gradualmente");
    }
  }
  // ---- Camera: suavizacao igual em qualquer fps, sem tremor ----
  {
    using namespace orbitcam;
    auto orbitAtFps = [](float fps) {
      OrbitCam cam;
      int frames = (int)(fps * 1.0f);
      for (int i = 0; i < frames; i++) cam.update(1.0f, 1.0f / fps, false);
      return cam;
    };
    OrbitCam a30 = orbitAtFps(30), a72 = orbitAtFps(72), a144 = orbitAtFps(144);
    fails += check(std::fabs(a30.target - a144.target) < 0.03f &&
                   std::fabs(a30.yaw - a144.yaw) < 0.03f &&
                   std::fabs(a72.yaw - a144.yaw) < 0.02f,
                   "camera: giro igual a 30/72/144 fps");
    auto zoomAtFps = [](float fps) {
      ZoomCam z;
      int frames = (int)(fps * 0.8f);
      for (int i = 0; i < frames; i++) z.update(1.0f, 1.0f / fps, false);
      return z;
    };
    ZoomCam z30 = zoomAtFps(30), z120 = zoomAtFps(120);
    fails += check(std::fabs(z30.target - z120.target) < 0.03f &&
                   std::fabs(z30.value - z120.value) < 0.03f &&
                   z120.value > 1.2f,
                   "camera: zoom igual em qualquer fps");
    // Tremor do analogico ao redor do centro nao gira a vista.
    OrbitCam tremor;
    for (int i = 0; i < 240; i++)
      tremor.update(i % 2 ? 0.12f : -0.12f, 1.0f / 72.0f, false);
    fails += check(std::fabs(tremor.target) < 0.001f &&
                   std::fabs(tremor.yaw) < 0.001f,
                   "camera: tremor na zona morta nao gira");
    // Bloqueado (tacada): nem giro nem zoom se mexem; efeito e do jogo.
    ZoomCam zb;
    zb.value = zb.target = 1.3f;
    for (int i = 0; i < 72; i++) zb.update(1.0f, 1.0f / 72.0f, true);
    fails += check(zb.target == 1.3f && zb.value == 1.3f,
                   "camera: zoom congela durante a tacada");
    fails += check(std::fabs(damp(0.0f, 1.0f, 0.5f, 5.0f) -
                            damp(damp(0.0f, 1.0f, 0.25f, 5.0f), 1.0f,
                                 0.25f, 5.0f)) < 1e-6f,
                   "camera: amortecimento exponencial exato");
  }

  // ---- Rolamento visual: numero/faixa giram com a bola ----
  {
    Ball b;  // polo do numero para cima
    float ox, oy, oz; b.capDir(ox, oy, oz);
    fails += check(std::fabs(oy - 1.0f) < 1e-6f, "rolamento: calota comeca no topo");
    // Rolar meia volta para +z: calota vai para a frente (+z).
    b.rollBy(0, kBallR * 3.14159265f * 0.5f);
    b.capDir(ox, oy, oz);
    fails += check(oz > 0.99f && std::fabs(oy) < 0.01f,
                   "rolamento: meia volta p/ +z leva numero p/ frente");
    // Mais meia volta: calota embaixo. Volta completa: topo de novo.
    b.rollBy(0, kBallR * 3.14159265f * 0.5f);
    b.capDir(ox, oy, oz);
    fails += check(oy < -0.99f, "rolamento: volta inteira poe numero embaixo");
    b.rollBy(0, kBallR * 3.14159265f);
    b.capDir(ox, oy, oz);
    fails += check(oy > 0.99f, "rolamento: duas voltas voltam ao topo");
    // Rolar para +x inclina a calota para +x (eixo -z).
    Ball c; c.rollBy(kBallR * 3.14159265f * 0.5f, 0);
    c.capDir(ox, oy, oz);
    fails += check(ox > 0.99f && std::fabs(oy) < 0.01f,
                   "rolamento: meia volta p/ +x leva numero p/ lado");
    // Quaternion continua unitario apos muitas tacadas simuladas.
    Table t; t.setup(kFree);
    t.shoot(0.3f, 1, 0.8f, 0.7f);
    runUntilStop(t);
    bool unit = true, moved = false;
    for (auto& bb : t.balls) {
      float n = bb.qw*bb.qw + bb.qx*bb.qx + bb.qy*bb.qy + bb.qz*bb.qz;
      if (std::fabs(n - 1.0f) > 1e-4f) unit = false;
      if (bb.roll > 0.5f) moved = true;
    }
    fails += check(unit && moved, "rolamento: quaternion unitario apos tacada com efeito");
    // Setup: orientacoes variadas, numeros ainda legiveis (polo p/ cima).
    Table s; s.setup(kPool8);
    bool varied = false, readable = true;
    for (size_t i = 1; i < s.balls.size(); i++) {
      if (std::fabs(s.balls[i].qx - s.balls[1].qx) > 0.01f) varied = true;
      s.balls[i].capDir(ox, oy, oz);
      if (oy < 0.9f) readable = false;
    }
    fails += check(varied && readable, "rolamento: triangulo variado mas legivel");
  }

  // ---- Mira fisica (aimPreview): fantasma, alvo e tangente ----
  {
    auto makeTable = [](float cueX, float cueZ) {
      Table t; t.mode = kFree;
      Ball cue; cue.id = 0; cue.number = 0; cue.x = cueX; cue.z = cueZ;
      t.balls.push_back(cue);
      return t;
    };
    auto addBall = [](Table& t, int number, float x, float z,
                      bool active = true) {
      Ball b; b.id = (int)t.balls.size(); b.number = number;
      b.x = x; b.z = z; b.active = active;
      t.balls.push_back(b);
    };
    const float contact = 2.0f * kBallR;
    // Impacto frontal: alvo segue a mira, branca para (tangente ~0),
    // fantasma a 2R do alvo. Direcao nao unitaria e normalizada.
    {
      Table t = makeTable(0, -0.5f);
      addBall(t, 3, 0, 0);
      AimPreview a = aimPreview(t, 0, 5.0f);
      fails += check(a.valid && a.hitsBall && a.targetNumber == 3 &&
                     std::fabs(a.distance - (0.5f - contact)) < 1e-5f &&
                     std::fabs(std::hypot(a.ghostX, a.ghostZ) - contact) < 1e-5f &&
                     std::fabs(a.targetDirX) < 1e-5f &&
                     std::fabs(a.targetDirZ - 1.0f) < 1e-5f &&
                     a.tangentScale < 1e-5f &&
                     a.cueDirX == 0 && a.cueDirZ == 0,
                     "mira: frontal alvo segue a mira e branca para");
    }
    // Impacto cortado a 45 graus: alvo e tangente perpendiculares,
    // fantasma a 2R do alvo, normal a 45 graus da mira.
    {
      Table t = makeTable(0, -0.5f);
      float off = contact * 0.70710678f;  // sin(45) * 2R
      addBall(t, 5, off, 0);
      AimPreview a = aimPreview(t, 0, 1);
      float dot = a.targetDirX * a.cueDirX + a.targetDirZ * a.cueDirZ;
      fails += check(a.hitsBall && a.targetNumber == 5 &&
                     std::fabs(std::hypot(a.ghostX - off, a.ghostZ) - contact) < 1e-5f &&
                     std::fabs(a.targetDirX - 0.70710678f) < 1e-4f &&
                     std::fabs(a.targetDirZ - 0.70710678f) < 1e-4f &&
                     std::fabs(dot) < 1e-5f &&
                     std::fabs(std::hypot(a.cueDirX, a.cueDirZ) - 1.0f) < 1e-5f &&
                     std::fabs(a.tangentScale - 0.70710678f) < 1e-4f,
                     "mira: cortado alvo/tangente perpendiculares (90 graus)");
    }
    // Sem bola no caminho: para na tabela (centro a kHalfL-kBallR).
    {
      Table t = makeTable(0, -0.5f);
      AimPreview a = aimPreview(t, 0, 1);
      AimPreview side = aimPreview(t, 1, 0);
      fails += check(a.valid && !a.hitsBall && a.targetNumber == -1 &&
                     std::fabs(a.ghostZ - (kHalfL - kBallR)) < 1e-5f &&
                     std::fabs(a.distance - (kHalfL - kBallR + 0.5f)) < 1e-5f &&
                     std::fabs(side.ghostX - (kHalfW - kBallR)) < 1e-5f,
                     "mira: sem bola para na tabela");
    }
    // Bola atras ignorada, inativa ignorada, primeira e a mais proxima.
    {
      Table t = makeTable(0, 0);
      addBall(t, 7, 0, -0.4f);          // atras da mira
      addBall(t, 9, 0, 0.15f, false);   // inativa, seria a primeira
      addBall(t, 4, 0, 0.6f);           // mais longe
      addBall(t, 2, 0, 0.3f);           // primeira de verdade
      AimPreview a = aimPreview(t, 0, 1);
      fails += check(a.hitsBall && a.targetNumber == 2 &&
                     std::fabs(a.distance - (0.3f - contact)) < 1e-5f,
                     "mira: atras/inativa ignoradas, vale a mais proxima");
      // So bola atras: cai na tabela.
      Table t2 = makeTable(0, 0);
      addBall(t2, 7, 0, -0.4f);
      fails += check(!aimPreview(t2, 0, 1).hitsBall,
                     "mira: so bola atras nao conta como contato");
    }
  }

  std::printf("%s: %d testes passaram, %d falhas\n", fails ? "FALHA" : "OK", passed, fails);
  return fails ? 1 : 0;
}
