// Loja interna do Futebol de Botao VR — catalogo, carteira e inventario.
//
// Economia atual: SOMENTE moedas ganhas jogando (gol, vitoria, empate,
// partida completa, nao sofrer gol, hat-trick — ver physics.hpp). Nao ha
// dinheiro real, anuncios nem caixa surpresa: todo item e deterministico,
// o jogador ve exatamente o que compra e o preco em moedas antes de
// confirmar. As "caixas colecionaveis" sao acabamentos visuais fixos
// (borda/finish dos botoes), sem sorteio e sem conteudo aleatorio.
//
// ---- Ponto de integracao futuro de IAP (DESATIVADO) ----
// Se um dia a monetizacao com dinheiro real for aprovada, o caminho e:
//   1. Criar os produtos na loja da plataforma (Meta Horizon) com os ids
//      de kFutureIapProducts abaixo: pacotes de moedas CONSUMIVEIS
//      (coins_500, coins_1500, coins_4000) e, opcionalmente, itens
//      NAO-consumiveis usando o proprio id estavel do catalogo
//      (ex.: "mesa_ouro") como id do produto.
//   2. Implementar IapProvider chamando o SDK de billing da plataforma,
//      validando o recibo/entitlement no cliente (e, idealmente, num
//      servidor) ANTES de creditar qualquer coisa.
//   3. So apos a validacao: moedas entram via Wallet::earn() e itens via
//      Wallet::grant(id) + equip(); depois saveProg() persiste.
// Hoje NAO existe implementacao de IapProvider, nenhuma permissao de
// billing no manifesto e nenhum caminho de codigo credita moedas ou
// itens sem ser jogando/comprando com moedas. Nao ativar cobranca sem
// nova decisao do Roberto e revisao das regras da loja (precos em moeda
// local, reembolso, controle parental, politica de privacidade).
#pragma once
#include <algorithm>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

#include "physics.hpp"

namespace fb {
namespace shop {

enum Category : int {
  kButtons = 0,   // materiais dos botoes (progressao existente)
  kPaddles = 1,   // palhetas (bonus pequeno de precisao/forca)
  kTables = 2,    // mesas/campos (visual)
  kBoxes = 3,     // caixas colecionaveis visuais deterministicas
  kEffects = 4,   // efeitos de gol (particulas)
  kArenas = 5,    // arenas tematicas (entorno/iluminacao, sem efeito no jogo)
  kCategoryCount = 6,
};
inline const char* categoryName(int category) {
  static const char* kNames[kCategoryCount] = {"BOTOES", "PALHETAS", "MESAS",
                                               "CAIXAS", "EFEITOS", "ARENAS"};
  return (category >= 0 && category < kCategoryCount) ? kNames[category] : "?";
}

enum Rarity : int { kCommon = 0, kRare = 1, kEpic = 2, kLegendary = 3 };
inline const char* rarityName(int rarity) {
  static const char* kNames[4] = {"COMUM", "RARO", "EPICO", "LENDARIO"};
  return (rarity >= 0 && rarity < 4) ? kNames[rarity] : "?";
}

struct Item {
  std::string id;           // estavel: nunca renomear (save/IAP futuro)
  int category = kButtons;
  std::string name;         // exibicao (ASCII maiusculo, fonte 3x5)
  int price = 0;            // moedas
  int rarity = kCommon;
  std::string description;  // atributos/efeito, curto e legivel em VR
  int variant = 0;          // indice dentro da categoria (material, tier...)
  int powerPct = 0;         // palhetas: bonus de forca em % (0..2)
  int precisionPct = 0;     // palhetas: bonus de precisao em % (0..2)
};

// Catalogo completo. Botoes vem de kMaterials (physics.hpp) para manter
// custos/atributos atuais sem duplicar numeros.
inline const std::vector<Item>& catalog() {
  static const std::vector<Item> kCatalog = [] {
    std::vector<Item> items;
    const char* kButtonIds[kMaterialCount] = {
        "botao_plastico", "botao_madeira", "botao_bronze", "botao_prata",
        "botao_ouro",     "botao_platina", "botao_diamante", "botao_titanio"};
    const int kButtonRarity[kMaterialCount] = {kCommon, kCommon, kRare, kRare,
                                               kEpic,   kEpic,   kLegendary, kLegendary};
    for (int i = 0; i < kMaterialCount; i++) {
      const Material& m = kMaterials[i];
      char desc[80];
      std::snprintf(desc, sizeof(desc), "FOR %d PRE %d DES %d DEF %d EFE %d",
                    m.power, m.precision, m.slide, m.defense, m.curve);
      items.push_back({kButtonIds[i], kButtons, std::string("BOTOES DE ") + m.name,
                       m.cost, kButtonRarity[i], desc, i, 0, 0});
    }
    // Palhetas: bonus total maximo +4% (forca + precisao), visual distinto.
    items.push_back({"palheta_classica", kPaddles, "PALHETA CLASSICA", 0, kCommon,
                     "SEM BONUS", 0, 0, 0});
    items.push_back({"palheta_flex", kPaddles, "PALHETA FLEX", 250, kCommon,
                     "PRECISAO +1%", 1, 0, 1});
    items.push_back({"palheta_carbono", kPaddles, "PALHETA CARBONO", 800, kRare,
                     "FORCA +1% PRECISAO +1%", 2, 1, 1});
    items.push_back({"palheta_dourada", kPaddles, "PALHETA DOURADA", 2000, kEpic,
                     "FORCA +1% PRECISAO +2%", 3, 1, 2});
    items.push_back({"palheta_titanio", kPaddles, "PALHETA TITANIO", 5000, kLegendary,
                     "FORCA +2% PRECISAO +2%", 4, 2, 2});
    // Mesas/campos: visual do campo e da mesa muda de verdade.
    items.push_back({"campo_classico", kTables, "CAMPO CLASSICO", 0, kCommon,
                     "GRAMA E MADEIRA CLASSICAS", 0, 0, 0});
    items.push_back({"campo_listrado_pro", kTables, "LISTRADO PRO", 600, kRare,
                     "FAIXAS FORTES DE GRAMA", 1, 0, 0});
    items.push_back({"mesa_madeira_nobre", kTables, "MADEIRA NOBRE", 1200, kRare,
                     "MADEIRA ESCURA E FILETE OURO", 2, 0, 0});
    items.push_back({"campo_noturno", kTables, "CAMPO NOTURNO", 2500, kEpic,
                     "NOITE COM LINHAS BRILHANTES", 3, 0, 0});
    items.push_back({"mesa_ouro", kTables, "MESA OURO", 6000, kLegendary,
                     "MESA DOURADA DE GALA", 4, 0, 0});
    // Caixas colecionaveis VISUAIS e deterministicas (sem aleatoriedade):
    // comprar entrega exatamente este acabamento/borda nos seus botoes.
    items.push_back({"caixa_simples", kBoxes, "SEM CAIXA", 0, kCommon,
                     "ACABAMENTO PADRAO", 0, 0, 0});
    items.push_back({"caixa_bairro", kBoxes, "CAIXA BAIRRO", 300, kCommon,
                     "BORDA COLORIDA DE BAIRRO", 1, 0, 0});
    items.push_back({"caixa_estadio", kBoxes, "CAIXA ESTADIO", 1000, kRare,
                     "BORDA PRATA COM REBITES", 2, 0, 0});
    items.push_back({"caixa_lenda", kBoxes, "CAIXA LENDA", 3000, kLegendary,
                     "BORDA OURO COM GEMA", 3, 0, 0});
    // Efeitos de gol: cor/comportamento das particulas.
    items.push_back({"efeito_confete_classico", kEffects, "CONFETE CLASSICO", 0,
                     kCommon, "CONFETES COLORIDOS", 0, 0, 0});
    items.push_back({"efeito_chuva_dourada", kEffects, "CHUVA DOURADA", 700, kRare,
                     "CHUVA DE OURO SOBRE O GOL", 1, 0, 0});
    items.push_back({"efeito_fogos", kEffects, "FOGOS", 1800, kEpic,
                     "EXPLOSOES DE FOGOS", 2, 0, 0});
    items.push_back({"efeito_aurora", kEffects, "AURORA", 4000, kLegendary,
                     "LUZES VERDE E VIOLETA", 3, 0, 0});
    // Arenas tematicas originais: so entorno, iluminacao e cores da mesa/
    // alambrado. Nao mudam regras, fisica nem atributos (sem pay-to-win).
    items.push_back({"arena_brasil", kArenas, "ARENA BRASIL", 0, kCommon,
                     "ESTADIO VERDE AMARELO E AZUL", 0, 0, 0});
    items.push_back({"arena_espacial", kArenas, "ARENA ESPACIAL", 1500, kEpic,
                     "ESTRELAS E NEON NO ESPACO", 1, 0, 0});
    items.push_back({"arena_urbana", kArenas, "ARENA URBANA", 2500, kLegendary,
                     "QUADRA DE RUA COM GRAFITE", 2, 0, 0});
    return items;
  }();
  return kCatalog;
}

inline const Item* findItem(const std::string& id) {
  for (const Item& item : catalog())
    if (item.id == id) return &item;
  return nullptr;
}
inline std::vector<const Item*> itemsInCategory(int category) {
  std::vector<const Item*> out;
  for (const Item& item : catalog())
    if (item.category == category) out.push_back(&item);
  std::sort(out.begin(), out.end(),
            [](const Item* a, const Item* b) { return a->variant < b->variant; });
  return out;
}
// Item padrao (gratis) de cada categoria: variant 0.
inline const Item* defaultItem(int category) {
  for (const Item& item : catalog())
    if (item.category == category && item.variant == 0) return &item;
  return nullptr;
}

enum BuyResult : int {
  kBought = 0,
  kAlreadyOwned = 1,
  kInsufficientCoins = 2,
  kLockedPrerequisite = 3,  // botoes: desbloqueio sequencial por material
  kUnknownItem = 4,
};

// Carteira + inventario. `coins` e o saldo; o jogo mantem o espelho em
// Progression::coins para compatibilidade com o save antigo.
struct Wallet {
  int coins = 0;
  std::set<std::string> owned;                 // ids possuidos
  std::string equipped[kCategoryCount];        // id equipado por categoria

  Wallet() { ensureDefaults(); }

  // Garante itens gratis possuidos e um equipado valido por categoria.
  void ensureDefaults() {
    for (int c = 0; c < kCategoryCount; c++) {
      const Item* def = defaultItem(c);
      if (!def) continue;
      owned.insert(def->id);
      const Item* eq = findItem(equipped[c]);
      if (!eq || eq->category != c || !owns(eq->id)) equipped[c] = def->id;
    }
  }
  bool owns(const std::string& id) const { return owned.count(id) > 0; }
  bool isEquipped(const std::string& id) const {
    const Item* item = findItem(id);
    return item && equipped[item->category] == id;
  }
  const Item* equippedItem(int category) const {
    if (category < 0 || category >= kCategoryCount) return nullptr;
    const Item* item = findItem(equipped[category]);
    return item ? item : defaultItem(category);
  }
  int equippedVariant(int category) const {
    const Item* item = equippedItem(category);
    return item ? item->variant : 0;
  }
  void earn(int amount) {
    if (amount > 0) coins += amount;
  }
  // Pre-requisito sequencial dos botoes: material N exige o N-1 possuído.
  bool prerequisiteMet(const Item& item) const {
    if (item.category != kButtons || item.variant == 0) return true;
    for (const Item& other : catalog())
      if (other.category == kButtons && other.variant == item.variant - 1)
        return owns(other.id);
    return false;
  }
  bool canAfford(const Item& item) const { return coins >= item.price; }

  // Compra validada (a confirmacao em dois cliques e responsabilidade da
  // UI; aqui so saldo/posse/pre-requisito). Nao equipa automaticamente:
  // quem chama decide (a loja equipa ao comprar, por conveniencia).
  BuyResult buy(const std::string& id) {
    const Item* item = findItem(id);
    if (!item) return kUnknownItem;
    if (owns(id)) return kAlreadyOwned;
    if (!prerequisiteMet(*item)) return kLockedPrerequisite;
    if (!canAfford(*item)) return kInsufficientCoins;
    coins -= item->price;
    owned.insert(id);
    return kBought;
  }
  // Concede sem cobrar (migracao de save antigo e, no futuro, entitlement
  // de IAP ja validado). Nao usar para compra com moedas.
  bool grant(const std::string& id) {
    if (!findItem(id)) return false;
    owned.insert(id);
    return true;
  }
  bool equip(const std::string& id) {
    const Item* item = findItem(id);
    if (!item || !owns(id)) return false;
    equipped[item->category] = id;
    return true;
  }

  // ---- persistencia (linha extra no save, tolerante a save antigo) ----
  // Formato: SHOP1 owned=id1,id2 equipped=idBotao,idPalheta,idMesa,idCaixa,idEfeito,idArena
  std::string toSaveLine() const {
    std::string out = "SHOP1 owned=";
    bool first = true;
    for (const Item& item : catalog()) {  // ordem do catalogo: deterministico
      if (!owns(item.id)) continue;
      if (!first) out += ",";
      out += item.id;
      first = false;
    }
    out += " equipped=";
    for (int c = 0; c < kCategoryCount; c++) {
      if (c) out += ",";
      const Item* item = equippedItem(c);
      out += item ? item->id : "";
    }
    return out;
  }
  // Le a linha SHOP1 ignorando ids desconhecidos/malformados. Retorna
  // false se a linha nao for da loja (save antigo simplesmente nao tem).
  bool fromSaveLine(const std::string& line) {
    if (line.rfind("SHOP1 ", 0) != 0) return false;
    auto field = [&](const char* key) {
      std::string pat = std::string(key) + "=";
      size_t pos = line.find(pat);
      if (pos == std::string::npos) return std::string();
      pos += pat.size();
      size_t end = line.find(' ', pos);
      return line.substr(pos, end == std::string::npos ? end : end - pos);
    };
    auto split = [](const std::string& s) {
      std::vector<std::string> parts;
      size_t pos = 0;
      while (pos <= s.size()) {
        size_t comma = s.find(',', pos);
        parts.push_back(s.substr(pos, comma == std::string::npos
                                          ? comma
                                          : comma - pos));
        if (comma == std::string::npos) break;
        pos = comma + 1;
      }
      return parts;
    };
    for (const std::string& id : split(field("owned")))
      if (findItem(id)) owned.insert(id);
    std::vector<std::string> eq = split(field("equipped"));
    for (int c = 0; c < kCategoryCount && c < (int)eq.size(); c++) {
      const Item* item = findItem(eq[c]);
      if (item && item->category == c && owns(item->id)) equipped[c] = item->id;
    }
    ensureDefaults();
    return true;
  }
};

// ---- IAP futuro (documentado, desativado — ver cabecalho do arquivo) ----
struct IapProduct {
  const char* id;       // id do produto na loja da plataforma
  const char* kind;     // "consumivel" (moedas) ou "item" (nao-consumivel)
  int coins;            // moedas creditadas (consumiveis); 0 para itens
  const char* itemId;   // id do catalogo (itens); "" para moedas
};
static constexpr IapProduct kFutureIapProducts[] = {
    {"coins_500", "consumivel", 500, ""},
    {"coins_1500", "consumivel", 1500, ""},
    {"coins_4000", "consumivel", 4000, ""},
    // Itens nao-consumiveis usariam o proprio id estavel do catalogo,
    // ex.: {"mesa_ouro", "item", 0, "mesa_ouro"} — nao listados aqui para
    // nao sugerir que ja estao a venda.
};
// Interface que uma integracao futura implementaria com o SDK de billing
// da plataforma. Sem implementacao hoje: nada cobra, nada credita.
struct IapProvider {
  virtual ~IapProvider() = default;
  // Deve validar recibo/entitlement antes de retornar true; so entao o
  // jogo credita via Wallet::earn()/grant() e salva.
  virtual bool purchase(const char* productId) = 0;
};

}  // namespace shop
}  // namespace fb
