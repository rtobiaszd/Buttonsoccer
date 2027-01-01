// Bilhar VR — loja interna, carteira e inventario (puro, testavel no host).
//
// Economia de hoje: moedas ganhas SOMENTE jogando. Sem dinheiro real, sem
// anuncios e sem caixa surpresa/aleatoria: todo item e comprado direto pelo
// preco exibido, com confirmacao em dois cliques na tela da loja.
//
// Futuro (NAO ativado): monetizacao vendendo pacotes de moedas consumiveis
// via loja da plataforma (Meta Horizon Store / Google Play Billing), ex.
// productIds "coins_500", "coins_1500", "coins_5000" (kFutureCoinPacks).
// Ponto de integracao: quando existir SDK de loja, o fluxo sera
//   1) listar produtos consumiveis pelos productIds abaixo (preco real vem
//      da loja, nunca hardcoded aqui);
//   2) apos compra aprovada E recibo verificado, chamar Wallet::award(coins)
//      uma unica vez por transacao (idempotente pelo transactionId);
//   3) consumir/confirmar a transacao na loja so depois de creditar e salvar.
// Itens da loja continuam custando moedas (nunca dinheiro direto), os ids
// de item sao estaveis e a carteira e pensada para ser compartilhada com o
// futebol de botao (mesma escada de materiais e mesmos precos conceituais).
// Nada disso cobra nada hoje: kIapEnabled e false e nao ha SDK de loja.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "bilhar.hpp"

namespace bv {

constexpr bool kIapEnabled = false;  // ver comentario no topo: futuro, desligado.

enum ShopCategory {
  kCatCue = 0,   // tacos (materiais plastico -> titanio)
  kCatChalk = 1, // giz
  kCatFelt = 2,  // feltros/mesas
  kCatBalls = 3, // acabamento visual das bolas
  kCatFx = 4,    // efeitos de encacapar
  kCatCount = 5
};

inline const char* shopCategoryName(int cat) {
  switch (cat) {
    case kCatCue: return "TACOS";
    case kCatChalk: return "GIZ";
    case kCatFelt: return "FELTROS";
    case kCatBalls: return "BOLAS";
    case kCatFx: return "EFEITOS";
    default: return "?";
  }
}

enum Rarity { kCommon = 0, kUncommon = 1, kRare = 2, kEpic = 3, kLegendary = 4 };

inline const char* rarityName(int r) {
  switch (r) {
    case kCommon: return "COMUM";
    case kUncommon: return "INCOMUM";
    case kRare: return "RARO";
    case kEpic: return "EPICO";
    default: return "LENDARIO";
  }
}

// Item do catalogo. `id` e estavel (nunca renomear: vai para o save e, no
// futuro, para a carteira compartilhada). `variant` e o indice dentro da
// categoria, usado pelo render (cor do feltro, acabamento, efeito...).
// `color`/`color2` sao as cores principais/secundarias do visual do item.
// `spinBonus` so vale para giz: fracao extra de efeito (0.05 = +5%, teto).
struct ShopItem {
  const char* id;
  int category;
  const char* name;
  int price;  // moedas; 0 = item inicial, ja possuido
  const char* desc;
  int rarity;
  RGB color;
  RGB color2;
  float spinBonus;
  int variant;
};

// Catalogo completo. Tacos reaproveitam custos/atributos/cores de
// kCueMaterials (bilhar.hpp), mesma escada do futebol de botao.
inline const std::vector<ShopItem>& shopCatalog() {
  static const std::vector<ShopItem> kCatalog = [] {
    std::vector<ShopItem> v;
    const char* cueIds[kCueMaterialCount] = {
        "cue_plastico", "cue_madeira", "cue_bronze", "cue_prata",
        "cue_ouro", "cue_platina", "cue_diamante", "cue_titanio"};
    const int cueRarity[kCueMaterialCount] = {kCommon, kCommon, kUncommon, kRare,
                                              kRare, kEpic, kEpic, kLegendary};
    for (int i = 0; i < kCueMaterialCount; i++) {
      const CueMaterial& m = kCueMaterials[i];
      v.push_back({cueIds[i], kCatCue, m.name, m.cost,
                   "FORCA/PRECISAO/EFEITO DO MATERIAL", cueRarity[i],
                   m.color, {0.88f, 0.76f, 0.55f}, 0.0f, i});
    }
    // Giz: cor da ponteira + bonus pequeno de efeito (teto +5%).
    v.push_back({"chalk_azul_classico", kCatChalk, "AZUL CLASSICO", 0,
                 "EFEITO +0%", kCommon, {0.25f, 0.45f, 0.85f},
                 {0.15f, 0.30f, 0.65f}, 0.00f, 0});
    v.push_back({"chalk_verde", kCatChalk, "VERDE", 200,
                 "EFEITO +1%", kUncommon, {0.15f, 0.75f, 0.35f},
                 {0.08f, 0.50f, 0.22f}, 0.01f, 1});
    v.push_back({"chalk_vermelho", kCatChalk, "VERMELHO", 600,
                 "EFEITO +2%", kRare, {0.88f, 0.16f, 0.20f},
                 {0.60f, 0.08f, 0.12f}, 0.02f, 2});
    v.push_back({"chalk_dourado", kCatChalk, "DOURADO", 1500,
                 "EFEITO +3%", kEpic, {0.98f, 0.80f, 0.22f},
                 {0.80f, 0.58f, 0.12f}, 0.03f, 3});
    v.push_back({"chalk_diamante", kCatChalk, "DIAMANTE", 4000,
                 "EFEITO +5%", kLegendary, {0.65f, 0.92f, 0.99f},
                 {0.95f, 0.99f, 1.00f}, 0.05f, 4});
    // Feltros/mesas: color = feltro, color2 = moldura/tabela.
    // O Verde Classico e o padrao; no pool 8-ball a mesa continua azul
    // (identidade do modo) enquanto o feltro equipado for o classico.
    // Equipar qualquer outro feltro vale para todos os modos.
    v.push_back({"felt_verde_classico", kCatFelt, "VERDE CLASSICO", 0,
                 "MESA VERDE TRADICIONAL", kCommon, {0.05f, 0.42f, 0.22f},
                 {0.36f, 0.21f, 0.11f}, 0.0f, 0});
    v.push_back({"felt_azul_pro", kCatFelt, "AZUL PRO", 600,
                 "FELTRO AZUL DE TORNEIO", kRare, {0.05f, 0.32f, 0.55f},
                 {0.16f, 0.20f, 0.28f}, 0.0f, 1});
    v.push_back({"felt_vermelho", kCatFelt, "VERMELHO", 1200,
                 "FELTRO VERMELHO VIVO", kRare, {0.55f, 0.08f, 0.12f},
                 {0.30f, 0.16f, 0.10f}, 0.0f, 2});
    v.push_back({"felt_preto_ouro", kCatFelt, "PRETO OURO", 3000,
                 "FELTRO PRETO, MOLDURA DOURADA", kEpic, {0.06f, 0.06f, 0.08f},
                 {0.85f, 0.65f, 0.20f}, 0.0f, 3});
    // Bolas visuais: acabamento aplicado sobre as cores classicas.
    v.push_back({"balls_classicas", kCatBalls, "CLASSICAS", 0,
                 "CORES CLASSICAS", kCommon, {0.96f, 0.95f, 0.92f},
                 {0.85f, 0.10f, 0.12f}, 0.0f, 0});
    v.push_back({"balls_perola", kCatBalls, "PEROLA", 900,
                 "BRILHO PEROLADO SUAVE", kRare, {0.97f, 0.94f, 0.90f},
                 {0.88f, 0.80f, 0.86f}, 0.0f, 1});
    v.push_back({"balls_neon", kCatBalls, "NEON", 2000,
                 "CORES NEON ACESAS", kEpic, {0.20f, 0.98f, 0.85f},
                 {0.98f, 0.25f, 0.85f}, 0.0f, 2});
    v.push_back({"balls_ouro", kCatBalls, "OURO", 5000,
                 "ACABAMENTO DOURADO", kLegendary, {0.98f, 0.80f, 0.25f},
                 {0.80f, 0.58f, 0.12f}, 0.0f, 3});
    // Efeitos de encacapar: particulas ao cair a bola.
    v.push_back({"fx_confete_classico", kCatFx, "CONFETE CLASSICO", 0,
                 "CONFETE COLORIDO", kCommon, {0.98f, 0.80f, 0.15f},
                 {0.20f, 0.45f, 0.95f}, 0.0f, 0});
    v.push_back({"fx_brilho_dourado", kCatFx, "BRILHO DOURADO", 700,
                 "POEIRA DE OURO FLUTUANTE", kRare, {0.99f, 0.85f, 0.30f},
                 {1.00f, 0.96f, 0.75f}, 0.0f, 1});
    v.push_back({"fx_fogos", kCatFx, "FOGOS", 1800,
                 "EXPLOSAO DE FOGOS", kEpic, {0.98f, 0.40f, 0.20f},
                 {0.30f, 0.80f, 0.98f}, 0.0f, 2});
    v.push_back({"fx_aurora", kCatFx, "AURORA", 4000,
                 "LUZES VERDES E VIOLETAS", kLegendary, {0.25f, 0.95f, 0.70f},
                 {0.65f, 0.35f, 0.98f}, 0.0f, 3});
    return v;
  }();
  return kCatalog;
}

inline const ShopItem* shopItemById(const std::string& id) {
  for (const auto& it : shopCatalog())
    if (id == it.id) return &it;
  return nullptr;
}

inline std::vector<const ShopItem*> shopItemsInCategory(int cat) {
  std::vector<const ShopItem*> out;
  for (const auto& it : shopCatalog())
    if (it.category == cat) out.push_back(&it);
  return out;
}

// Pacotes de moedas FUTUROS (consumiveis de loja). Nao ativados: sem preco
// real aqui, sem SDK, sem cobranca. Ver comentario no topo do arquivo.
struct CoinPack { const char* productId; int coins; };
inline const CoinPack kFutureCoinPacks[3] = {
    {"coins_500", 500}, {"coins_1500", 1500}, {"coins_5000", 5000}};

// ---------- Economia: recompensas em moedas (so jogando) ----------
// Revisadas para casar com os precos: uma vitoria tipica (8 bolas +
// partida + vitoria) rende ~230 moedas; itens iniciais (madeira 150,
// giz verde 200) saem em 1-2 partidas, feltro azul (600) em ~3, e os
// itens de topo (bolas de ouro 5000, titanio 11000) sao metas de longo
// prazo (~22 e ~48 vitorias). Treino rende so por bola encaçapada.
constexpr int kRewardPocket = 10;       // por bola encaçapada (jogador local)
constexpr int kRewardMultiBall = 20;    // feito: 2+ bolas na mesma tacada
constexpr int kRewardCaromPoint = 20;   // ponto de carambola 3 tabelas
constexpr int kRewardMatch = 50;        // partida completa
constexpr int kRewardWin = 100;         // vitoria (alem da partida)
constexpr int kRewardDraw = 40;         // empate (alem da partida)

inline int shotReward(int pocketedObjs, bool caromPoint) {
  int n = std::max(0, pocketedObjs) * kRewardPocket;
  if (pocketedObjs >= 2) n += kRewardMultiBall;
  if (caromPoint) n += kRewardCaromPoint;
  return n;
}
inline int matchReward(bool won, bool draw) {
  return kRewardMatch + (won ? kRewardWin : draw ? kRewardDraw : 0);
}

// Acabamento das bolas: transforma a cor classica conforme a variante
// equipada (0 classicas, 1 perola, 2 neon, 3 ouro). Puro/testavel.
inline RGB ballFinishColor(RGB base, int variant) {
  auto clamp01 = [](float v) { return std::max(0.0f, std::min(1.0f, v)); };
  auto mix = [&](RGB to, float t) {
    return RGB{clamp01(base.r + (to.r - base.r) * t),
               clamp01(base.g + (to.g - base.g) * t),
               clamp01(base.b + (to.b - base.b) * t)};
  };
  switch (variant) {
    case 1: return mix({0.97f, 0.94f, 0.90f}, 0.45f);          // perola
    case 2: {                                                    // neon
      float mx = std::max(base.r, std::max(base.g, base.b));
      float boost = mx > 0.01f ? 1.0f / mx : 1.0f;
      return {clamp01(base.r * boost), clamp01(base.g * boost),
              clamp01(base.b * boost)};
    }
    case 3: return mix({0.98f, 0.80f, 0.25f}, 0.55f);          // ouro
    default: return base;                                       // classicas
  }
}

enum BuyResult {
  kBought = 0,
  kAlreadyOwned,
  kInsufficientCoins,
  kLockedPrerequisite,  // taco fora da ordem da escada de materiais
  kUnknownItem
};

// Carteira + inventario. Mantem os campos da progressao antiga
// (coins/unlocked/equipped = taco) para o save e o resto do jogo
// continuarem compativeis; `owned`/`equippedId` cobrem todas as categorias.
struct Wallet {
  int coins = 0;
  int unlocked = 0;   // maior indice de material de taco desbloqueado
  int equipped = 0;   // indice do taco equipado (espelha equippedId[kCatCue])
  std::vector<std::string> owned;
  std::string equippedId[kCatCount];

  Wallet() { resetDefaults(); }

  void resetDefaults() {
    coins = 0;
    unlocked = 0;
    equipped = 0;
    owned.clear();
    for (int c = 0; c < kCatCount; c++) equippedId[c].clear();
    // Itens de preco 0 ja vem possuidos e equipados.
    for (const auto& it : shopCatalog()) {
      if (it.price == 0 && it.variant == 0) {
        owned.push_back(it.id);
        equippedId[it.category] = it.id;
      }
    }
  }

  void award(int n) { coins += std::max(0, n); }

  bool owns(const std::string& id) const {
    return std::find(owned.begin(), owned.end(), id) != owned.end();
  }
  const ShopItem* equippedItem(int cat) const {
    if (cat < 0 || cat >= kCatCount) return nullptr;
    const ShopItem* it = shopItemById(equippedId[cat]);
    if (it && it->category == cat) return it;
    auto items = shopItemsInCategory(cat);
    return items.empty() ? nullptr : items[0];
  }
  int equippedVariant(int cat) const {
    const ShopItem* it = equippedItem(cat);
    return it ? it->variant : 0;
  }
  float chalkSpinBonus() const {
    const ShopItem* it = equippedItem(kCatChalk);
    return it ? std::min(0.05f, std::max(0.0f, it->spinBonus)) : 0.0f;
  }

  // Compra validada: item existe, nao possuido, saldo suficiente e, para
  // tacos, proximo da escada (progressao sequencial como antes).
  // Em sucesso debita, adiciona ao inventario e equipa.
  BuyResult buy(const std::string& id) {
    const ShopItem* it = shopItemById(id);
    if (!it) return kUnknownItem;
    if (owns(id)) return kAlreadyOwned;
    if (it->category == kCatCue && it->variant != unlocked + 1)
      return kLockedPrerequisite;
    if (coins < it->price) return kInsufficientCoins;
    coins -= it->price;
    owned.push_back(it->id);
    if (it->category == kCatCue) {
      unlocked = it->variant;
      equipped = it->variant;
    }
    equippedId[it->category] = it->id;
    return kBought;
  }

  bool equip(const std::string& id) {
    const ShopItem* it = shopItemById(id);
    if (!it || !owns(id)) return false;
    equippedId[it->category] = it->id;
    if (it->category == kCatCue) equipped = it->variant;
    return true;
  }

  // Atributos do taco equipado (mesmas formulas da progressao antiga).
  float powerScale() const {
    return 1.0f + (kCueMaterials[equipped].power - 0.30f) * 0.20f;
  }
  float aimErrorScale() const {
    return 1.15f - kCueMaterials[equipped].precision * 0.35f;
  }

  // Save: 1a linha no formato antigo "<moedas> <desbloqueado> <taco>"
  // (versoes antigas leem o comeco; saves antigos nao tem o resto e a
  // leitura tolera a ausencia). Depois, linhas "owned <id>" e
  // "equip <categoria> <id>". Ids desconhecidos sao ignorados.
  std::string serialize() const {
    char buf[128];
    std::snprintf(buf, sizeof(buf), "%d %d %d\n", coins, unlocked, equipped);
    std::string out = buf;
    for (const auto& id : owned) out += "owned " + id + "\n";
    for (int c = 0; c < kCatCount; c++)
      if (!equippedId[c].empty()) {
        std::snprintf(buf, sizeof(buf), "equip %d ", c);
        out += buf;
        out += equippedId[c];
        out += "\n";
      }
    return out;
  }

  void deserialize(const std::string& text) {
    resetDefaults();
    // Linha 1 (formato antigo): moedas, taco desbloqueado, taco equipado.
    int c = 0, u = 0, e = 0;
    if (std::sscanf(text.c_str(), "%d %d %d", &c, &u, &e) == 3) {
      coins = std::max(0, c);
      unlocked = std::max(0, std::min(kCueMaterialCount - 1, u));
      equipped = std::max(0, std::min(unlocked, e));
    }
    // Linhas seguintes (novas): inventario e equipados por categoria.
    bool cueEquipFromSave = false;
    size_t pos = text.find('\n');
    while (pos != std::string::npos) {
      size_t next = text.find('\n', pos + 1);
      std::string line = text.substr(
          pos + 1, next == std::string::npos ? std::string::npos : next - pos - 1);
      pos = next;
      char id[96];
      int cat = -1;
      if (std::sscanf(line.c_str(), "owned %95s", id) == 1) {
        const ShopItem* it = shopItemById(id);
        if (it && !owns(it->id)) owned.push_back(it->id);
      } else if (std::sscanf(line.c_str(), "equip %d %95s", &cat, id) == 2) {
        const ShopItem* it = shopItemById(id);
        if (it && cat >= 0 && cat < kCatCount && it->category == cat) {
          equippedId[cat] = it->id;
          if (cat == kCatCue) cueEquipFromSave = true;
        }
      }
      // Linhas desconhecidas/corrompidas: ignoradas (leitura tolerante).
    }
    // Coerencia: tacos ate `unlocked` sao possuidos (save antigo nao lista
    // inventario) e equipado sempre aponta para item possuido da categoria.
    for (const auto& it : shopCatalog()) {
      if (it.category == kCatCue && it.variant <= unlocked && !owns(it.id))
        owned.push_back(it.id);
      if (it.price == 0 && it.variant == 0 && !owns(it.id))
        owned.push_back(it.id);
    }
    const ShopItem* cueEq = shopItemById(equippedId[kCatCue]);
    if (!cueEquipFromSave || !cueEq || cueEq->variant > unlocked ||
        !owns(cueEq->id)) {
      // Sem equipado valido no save novo: vale o indice antigo.
      for (const auto& it : shopCatalog())
        if (it.category == kCatCue && it.variant == equipped)
          equippedId[kCatCue] = it.id;
    } else {
      equipped = cueEq->variant;
    }
    for (int cat = 0; cat < kCatCount; cat++) {
      const ShopItem* it = shopItemById(equippedId[cat]);
      if (!it || it->category != cat || !owns(it->id)) {
        auto items = shopItemsInCategory(cat);
        if (!items.empty()) equippedId[cat] = items[0]->id;
      }
    }
  }
};

}  // namespace bv
