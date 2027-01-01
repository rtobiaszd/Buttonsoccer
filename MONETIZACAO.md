# Monetização — Futebol de Botão VR + Bilhar VR

Objetivo do Roberto: rentabilizar os jogos vendendo itens (botões, tacos,
giz, palhetas, mesas, efeitos etc.). Hoje a loja interna funciona só com
**moedas ganhas jogando** — sem dinheiro real, sem anúncios e sem caixa
surpresa paga/aleatória.

## Modelo

- Jogos gratuitos para baixar (mais jogadores = mais compradores depois).
- Itens vendidos direto, com preço claro em moedas: materiais
  (plástico → madeira → bronze → prata → ouro → platina → diamante →
  titânio), palhetas, giz, mesas/campos/feltros, bolas e caixas
  colecionáveis visuais, efeitos de gol/encaçapar.
- Moedas ganhas jogando (gol/encaçapar, vitória, partida completa,
  feitos) para quem não paga; no futuro, pacotes de moedas comprados
  para quem quer acelerar.
- Equilíbrio: item melhor = vantagem pequena de atributo + visual bonito.
  Nada de pay-to-win: no multiplayer local a diferença efetiva de
  material continua limitada, e a IA espelha o nível do jogador.
- Sem loot box paga: caixas colecionáveis são conjuntos visuais
  determinísticos, o jogador sabe exatamente o que está comprando.

## Arquitetura atual

- Cada jogo tem uma camada de catálogo (`shop.hpp`): itens com id
  estável, categoria, preço em moedas, atributos e raridade;
  carteira/inventário com saldo, itens possuídos e equipados.
- Preços e lógica são os mesmos nos dois jogos (carteira compartilhada
  conceitual); a persistência hoje é local em cada app.
- Ponto de integração futuro documentado no código: produtos de compra
  dentro do app da Meta Horizon (ex.: pacotes consumíveis de moedas
  `coins_500`, `coins_1500`, `coins_5000` e itens não consumíveis),
  creditando moedas na mesma carteira. Nada de cobrança real ativada.

## Para ativar cobrança real depois

1. Conta de desenvolvedor Meta verificada e app aprovado na loja.
2. Cadastrar os produtos de compra dentro do app no painel da Meta
   (ids iguais aos do catálogo) e definir preços em moeda real.
3. Integrar o SDK de compras da Meta Horizon, validar recibos e
   creditar moedas/inventário; testar em canal Alpha fechado.
4. Atualizar política de privacidade e classificação de conteúdo
   (compras dentro do app) antes de enviar para revisão.
